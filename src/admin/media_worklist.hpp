#pragma once

#include <chrono>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "admin/editor_anchors.hpp"
#include "content/content_db.hpp"
#include "display/date_format.hpp"
#include "media/asset.hpp"
#include "media/manifest_document.hpp"

struct render_context; // widgets/render_context.hpp

namespace admin
{
	// The dashboard's image worklists: what refers to an image, which of those
	// references name nothing, and which images nothing refers to. The third
	// list, files no entry names, is media::find_unlisted_files
	// (media/media_store.hpp): it is a question about the media store alone,
	// and the admin-only preview in the media layer asks it too.
	//
	// Pure computations over values a caller has already read, so the rules
	// are testable without a widget — all but current_missing_images, which
	// reads the manifest and the content database a render_context holds,
	// and repoint_references, the one function here that writes (it is
	// defined in media_repoint.cpp, so the targets that link this file for
	// the URL builder need not link the editors). Keys,
	// labels and alt text are tier 2 the moment a manifest-held kind is
	// involved (an alumni photo's key can name a person): nothing here logs.

	enum class reference_kind
	{
		section,
		robot,
		sponsor,
		gallery_entry,
		alumni,
		staff_photo,
		// A saved draft (admin/draft_worklists.hpp): what it will show once
		// published. Never re-pointed (repoint_references leaves it alone):
		// a draft is changed in its own editor.
		draft,
	};

	// One place that shows an album: a page's gallery section or a robot.
	struct album_home
	{
		// "Page: Events, section 2", "Robot: Tim (2016)".
		std::string label;
		std::string edit_path;
		std::string view_path;
		// The gallery's block in that editor (editor_anchors.hpp).
		std::string anchor;
	};

	// One place an image key is used, and where to go to see it.
	struct image_reference
	{
		reference_kind kind;
		// The asset key referred to.
		std::string key;
		// "Robot: Unnamed Robot (2025)", "Page: FRC, section 2",
		// "Sponsor: Alpha Inc", "Album 2024" (or "Album 2024 (not on any
		// page)" when no page or robot shows it), "Alumni photo", "Staff
		// photo". A person's photo is not labelled with their name: the
		// label is the one string a later task puts in a summary, and the
		// people screen is where a name belongs.
		std::string label;
		// The public path when the thing is published (a page, a robot's
		// page, the page that lists sponsors), else its admin editor;
		// a gallery entry's is the page or robot showing its album, as
		// edit_path, or /admin/media when none does; /admin/media/people
		// for an alumni or staff photo.
		std::string view_path;
		// Where this place is edited, whether or not it is on the site: a
		// section's page editor, a robot's or sponsor's own editor, the
		// editor of the first page (else robot) showing a gallery entry's
		// album, empty when none shows it, and People for an alumnus or a
		// coach; a draft's editor for a draft. Missing descriptions links
		// here.
		std::string edit_path{};
		// The section, robot or sponsor id; the page id for a draft; 0 for
		// the manifest-held kinds.
		long long owner_id{0};
		// A draft's item title ("FRC"), for a sentence naming the draft;
		// empty for every other kind.
		std::string draft_of{};
		// A `draft` reference that is someone's working copy rather than a
		// saved draft (working-copy spec): nobody but its owner can change
		// it, so advice never says to edit it and a person-photo takedown
		// overrides it.
		bool unsaved_copy{false};
		// What this place says about the image (alt text per use): a page
		// section's, robot's or sponsor's from the manifest's "places" (only
		// when written for this image; otherwise none, which is undescribed),
		// and a gallery entry's, alumnus's or coach's from its own entry.
		// Nullopt for a draft, whose words are its placements.
		std::optional<media::place_words> words{};
		// A gallery entry's every home: each gallery section (in page order)
		// and robot showing its album; empty for every other kind, and for
		// an album nobody shows. edit_path and view_path are the first's.
		std::vector<album_home> homes{};
		// A staff or alumni photo's index in the manifest's array, for the
		// person's card; nullopt for every other kind.
		std::optional<std::size_t> person_index{};
	};

	// The id in `use`'s editor that a "Used in" link lands on
	// (editor_anchors.hpp): a section's block, a robot's hero, a sponsor's
	// logo, a person's card. Empty for a draft (its editor's top) and for a
	// gallery entry, whose homes carry one each.
	std::string use_anchor(const image_reference& use);

	// "Decorative", the alt text, or "No description": how a review or a
	// list says what a place's words are.
	std::string words_summary(const media::place_words& words);

	// Every image reference on the site: page sections whose type shows an
	// image (content::section_asset_key_is_image — never a gallery section,
	// whose asset_key is an ALBUM name), robot heroes and sponsor logos from
	// the database, and gallery entries and alumni and staff photos (published
	// or not) from `doc`. Empty keys are skipped. Sorted by key, then by label.
	std::vector<image_reference> collect_image_references(content_db& content, const media::manifest_document& doc);

	// The same, plus every saved draft's references
	// (admin::collect_draft_references), sorted as above: what the worklists,
	// the takedowns and the deletes ask, because a key a draft uses is still
	// in use. Defined in draft_worklists.cpp, so the targets that link this
	// file for the URL builder need not link the draft store.
	std::vector<image_reference> collect_image_references(const render_context&           ctx,
	                                                      const media::manifest_document& doc);

	// What a visitor can see today, and nothing else (drafts spec §4: the
	// listed images a drafter may see are those whose alt text is already in
	// public HTML). An image section on a page visitors reach
	// (content::is_for_visitors); a Live robot's hero, unless its name is a
	// NEEDS-INPUT marker (is_for_visitors again); a Live sponsor's logo when
	// a page visitors reach has a sponsors section; and a gallery entry whose
	// album a gallery section on such a page names, or a robot's page shows
	// (the album named by its slug). Never a staff or alumni photo. Each
	// label is the PLACE, for "Also shown on: Home, FRC": the page's title, or
	// "<robot name> (<year>)". Sorted by key, then label.
	std::vector<image_reference> collect_published_image_references(content_db&                     content,
	                                                                const media::manifest_document& doc);

	// Whether a person's photo `key` is used by nothing else: exactly one
	// reference in `refs` names it, which is the person's own row. References
	// carry no person identity, so two rows naming the key — even two rows
	// for the same person — count as used elsewhere. Zero is false too: then
	// not even the person's row names it. The people screen asks it twice: when it
	// asks the Delete question, to offer "Also delete their photo", and again at the
	// click, against a fresh read, before anything is deleted.
	bool photo_used_only_by_its_person(const std::vector<image_reference>& refs, const std::string& key);

	// A key something refers to with no image-list entry, and every use of it.
	// One key used in two places is one row naming both.
	struct missing_image
	{
		std::string                  key;
		std::vector<image_reference> uses;
	};

	// Sorted by key; each row's uses in `refs` order. Someone's working copy
	// is never a use here: only its owner can change what it names, and
	// nobody else may see it, so a key only a copy names is not Missing (it
	// still counts as a use everywhere an image is protected from deletion).
	std::vector<missing_image> find_missing_images(const std::vector<image_reference>& refs,
	                                               const media::manifest_document&     doc);

	// find_missing_images over a fresh read of the manifest and the content
	// and drafts that refer to it: the keys a key_chooser offers. Defined in
	// draft_worklists.cpp. Empty when the manifest
	// will not parse — "Another key…" still works then, and the adopt
	// itself says what is wrong.
	std::vector<missing_image> current_missing_images(const render_context& ctx);

	// Where a missing key is used, in one line: the uses' labels, joined with
	// "; " ("Page: FRC, section 2; Robot: Tim (2025)"). The dashboard's rows
	// list the same labels one to a line; a select option has room for one.
	std::string describe_uses(const std::vector<image_reference>& uses);

	// Missing descriptions (alt text per use): every reference in `refs`
	// whose image is in the image list (`doc`) and whose words are not
	// described() — a content place with no "places" entry for this image, an
	// album photo, alumnus or coach with blank words and Decorative unticked.
	// A key the image list lacks is Missing, never this; a draft or working
	// copy (words nullopt) is never this either: its words are its
	// placements, which Submit for review and Publish already ask for. In `refs`
	// order, each carrying its edit_path.
	std::vector<image_reference> find_undescribed_places(const std::vector<image_reference>& refs,
	                                                     const media::manifest_document&     doc);

	// Image-list entries nothing in `refs` names, sorted by key. A gallery
	// entry or a person's photo IS a use: an image only the gallery shows is
	// published, not forgotten.
	std::vector<asset_entry> find_unused_images(const std::vector<image_reference>& refs,
	                                            const media::manifest_document&     doc);

	// What repoint_references did, reference by reference, so the person
	// who confirmed it is told exactly what changed and what did not.
	struct repoint_outcome
	{
		std::vector<image_reference> changed;
		// No longer naming the missing key when re-read (someone changed or
		// removed it meanwhile): left alone, never overwritten.
		std::vector<image_reference> skipped;
		// Gallery entries: changed on /admin/media, never re-pointed here.
		std::vector<image_reference> not_editable;
		// A refusal (nothing changed) or a database or manifest failure part
		// way through (`changed` is then what had already been changed, and
		// stays changed). Empty otherwise. Never names a key or a filename.
		std::string error;
	};

	// "Use an existing image instead" for a missing key: every reference in
	// `missing.uses` — the ones the person was shown and confirmed — is
	// pointed at `chosen_key` instead of `missing.key`.
	//
	// Each reference is re-read at this moment and changed only if it STILL
	// names `missing.key`: content rows carry no version column, so that
	// compare-and-set is the concurrency check, and a row someone else
	// changed after the summary was drawn is skipped rather than overwritten.
	// A reference that started using the key after the summary was drawn is
	// not touched: it is not one of "these".
	//
	// A page section, robot or sponsor is changed through content_db's own
	// update, and records one revision per page, robot or sponsor, with the
	// summary its editor would write for the same change by hand ("Changed
	// section content", "Changed hero image", "Changed logo") — never the
	// keys, which are tier 2. Alumni photos are one manifest_writer save,
	// and staff photos another, with no revision (tier 2 has none); being
	// indistinguishable to the person who confirmed them, every alumni or
	// staff entry still naming the missing key is changed. Gallery entries
	// go into not_editable.
	//
	// Refused, changing nothing, when `chosen_key` is `missing.key` itself or
	// is not in the image list as it is on disk now.
	repoint_outcome repoint_references(const render_context& ctx, const missing_image& missing,
	                                   const std::string& chosen_key, long long actor_user_id);

	// The admin-only preview's address for an unlisted file
	// (media/unlisted_resource.hpp): paths::unlisted_prefix, then
	// `relative_path` ("img/<...>" or "pending/<...>", forward slashes) with
	// each path component percent-encoded on its own. Every byte outside
	// RFC 3986's unreserved set is encoded — a space, '+', '#', '?', '%' and
	// every non-ASCII byte — so a filename read off disk cannot end the path
	// early or be read back as something else; the '/' between components is
	// kept, because the resource splits on it again after decoding.
	std::string unlisted_preview_url(const std::string& relative_path);

	// When an unlisted file was last written, in the reader's format and
	// `zone` (UTC when null) — display::short_date_time — or "date unknown"
	// for the default-constructed time find_unlisted_files records when the
	// file's time could not be read.
	std::string format_modified(std::filesystem::file_time_type modified, const display::date_format& formats,
	                            const std::chrono::time_zone* zone);
} // namespace admin
