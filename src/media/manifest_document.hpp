#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "asset.hpp"

namespace media
{
	// media/manifest.json as an in-memory value.
	//
	// Split out of media_scanner so there is exactly ONE implementation of
	// "is this manifest acceptable", usable both at startup (scan) and against
	// a candidate document the CMS has not written yet (manifest_writer).
	//
	// This matters more than it sounds. A single error anywhere in the manifest
	// disables reconciliation for EVERY category — so a CMS able to write a
	// manifest that startup then refuses would be a CMS able to silently
	// disable takedowns. The only way the two can be guaranteed to agree is if
	// they run the same code, which is why nothing in this file touches a
	// database or writes a file.
	struct manifest_document
	{
		std::vector<asset_entry>      assets;
		std::vector<media_item_entry> media_items;
		std::vector<alumni_entry>     alumni;
		std::vector<staff_entry>      staff;
		// Each content place's words (a page section's image, a robot's main
		// photo, a sponsor's logo): the top-level "places" array. Album
		// photos, coaches and alumni carry theirs on their own entries.
		std::vector<place_entry> places;
		// True when the JSON had a "places" key, even an empty one: the mark
		// of a manifest the alt-text-per-use migration has already run on.
		// serialise_manifest writes "places" when this is set (or any place
		// is), so a manifest without one stays unmigrated through a save; and
		// until then it writes each image's own alt and credit as read, the
		// words the migration copies onto every place. Once set, no image
		// writes either.
		bool has_places_section{false};
	};

	struct parse_result
	{
		manifest_document        document;
		std::vector<std::string> errors;
	};

	// Structure only: is this JSON, is each declared array an array, is each
	// element an object, and is no top-level key (assets/media_items/
	// alumni/staff/places) repeated — Wt::Json silently keeps only the last
	// occurrence of a duplicated key, which would otherwise drop a whole
	// category with no error at all. Field-level rules are validate_manifest's
	// job.
	//
	// The one field rule here: a "places" entry whose key does not read
	// (media::parse_place_key) is left out and named, since a place_entry
	// cannot hold it.
	//
	// Never throws. Wt::Json's conversion operators throw TypeException on a
	// type mismatch, and this runs at server startup where one typo'd manifest
	// must not stop the site from booting, and inside a Wt event handler where
	// an escaping exception is a 500 rather than a message.
	//
	// `source_name` appears in error text so a reader knows which document
	// failed — a file path at startup, something like "the form you just
	// submitted" from the CMS.
	parse_result parse_manifest(const std::string& text, const std::string& source_name);

	// The one rule for what an asset's `path` may be: "img/<...>" or
	// "pending/<...>", where every segment after the directory is non-empty,
	// is neither "." nor "..", and holds no backslash. validate_manifest
	// refuses anything else, and media::store_file (which every copy, rename
	// and delete of an image goes through) applies the same function, so the
	// two can never disagree about which file a path names.
	bool is_store_relative_path(std::string_view relative_path);

	// Field-level rules, in the order scan() has always applied them: assets,
	// then media items, then alumni, then staff, then places. An image needs
	// no alt text: the words are each place's. A place in "places" must be
	// described (place_words::described) and listed once; an album item, a
	// coach or an alumnus with no words is undescribed and accepted, since
	// dropping the entry would take the photo or the person off the site.
	//
	// Entries that pass are appended to `accepted`; entries that fail are named
	// in the returned errors and left out. A caller that requires a clean
	// document (the CMS) checks that the result is empty. A caller that
	// tolerates a dirty one (startup) upserts `accepted` and skips
	// reconciliation — which is what keeps a typo from being mistaken for
	// "everything was removed".
	//
	// `media_dir` is consulted only to check that each asset's file exists.
	std::vector<std::string> validate_manifest(const manifest_document&     candidate,
	                                           const std::filesystem::path& media_dir,
	                                           manifest_document&           accepted);

	// The document as JSON, pretty-printed with stable key ordering so that
	// hand-diffing a backup against the live file stays readable.
	//
	// HAND-APPLIED FORMATTING IS LOST when the CMS saves. That is the accepted
	// cost of letting the CMS own writes; README.md says so.
	std::string serialise_manifest(const manifest_document& document);

} // namespace media
