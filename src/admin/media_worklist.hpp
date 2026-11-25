#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "content/content_db.hpp"
#include "media/asset.hpp"
#include "media/manifest_document.hpp"

namespace admin
{
	// The dashboard's image worklists: what refers to an image, which of those
	// references name nothing, and which images nothing refers to. The third
	// list, files no entry names, is media::find_unlisted_files
	// (media/media_store.hpp): it is a question about the media store alone,
	// and the admin-only preview in the media layer asks it too.
	//
	// Pure computations over values a caller has already read, so the rules
	// are testable without a widget, and none of this writes anything. Keys,
	// labels and alt text are tier 2 the moment a manifest-held kind is
	// involved (an alumni photo's key can name a person): nothing here logs.

	enum class reference_kind
	{
		section,
		robot,
		sponsor,
		gallery_entry,
		alumni,
	};

	// One place an image key is used, and where to go to see it.
	struct image_reference
	{
		reference_kind kind;
		// The asset key referred to.
		std::string key;
		// "Robot: Unnamed Robot (2025)", "Page: FRC, section 2",
		// "Sponsor: Alpha Inc", "Gallery: 2024", "Alumni photo". An alumni
		// photo is not labelled with the person's name: the label is the one
		// string a later task puts in a summary, and the people screen is
		// where a name belongs.
		std::string label;
		// The public path when the thing is published (a page, a robot's
		// page, the page that lists sponsors), else its admin editor;
		// /admin/media for a gallery entry and /admin/media/people for an
		// alumni photo.
		std::string view_path;
		// The section, robot or sponsor id; 0 for the manifest-held kinds.
		long long owner_id{0};
	};

	// Every image reference on the site: page sections whose type shows an
	// image (content::section_asset_key_is_image — never a gallery section,
	// whose asset_key is an ALBUM name), robot heroes and sponsor logos from
	// the database, and gallery entries and alumni photos from `doc`. Empty
	// keys are skipped. Sorted by key, then by label.
	std::vector<image_reference> collect_image_references(content_db& content, const media::manifest_document& doc);

	// A key something refers to with no image-list entry, and every use of it.
	// One key used in two places is one row naming both.
	struct missing_image
	{
		std::string                  key;
		std::vector<image_reference> uses;
	};

	// Sorted by key; each row's uses in `refs` order.
	std::vector<missing_image> find_missing_images(const std::vector<image_reference>& refs,
	                                               const media::manifest_document&     doc);

	// Image-list entries nothing in `refs` names, sorted by key. A gallery
	// entry or an alumni photo IS a use: an image only the gallery shows is
	// published, not forgotten.
	std::vector<asset_entry> find_unused_images(const std::vector<image_reference>& refs,
	                                            const media::manifest_document&     doc);

	// The admin-only preview's address for an unlisted file
	// (media/unlisted_resource.hpp): paths::unlisted_prefix, then
	// `relative_path` ("img/<...>" or "pending/<...>", forward slashes) with
	// each path component percent-encoded on its own. Every byte outside
	// RFC 3986's unreserved set is encoded — a space, '+', '#', '?', '%' and
	// every non-ASCII byte — so a filename read off disk cannot end the path
	// early or be read back as something else; the '/' between components is
	// kept, because the resource splits on it again after decoding.
	std::string unlisted_preview_url(const std::string& relative_path);

	// When an unlisted file was last written, to the minute, in UTC, or
	// "date unknown" for the default-constructed time find_unlisted_files
	// records when the file's time could not be read.
	std::string format_modified(std::filesystem::file_time_type modified);
} // namespace admin
