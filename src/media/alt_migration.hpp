#pragma once

#include <functional>
#include <string>
#include <vector>

#include "content/content_db.hpp"
#include "manifest_writer.hpp"

namespace media
{
	struct alt_migration_result
	{
		// True when the manifest needed migrating (it exists and has no
		// "places"), whether or not the save then succeeded.
		bool                     ran{false};
		// True when the migrated manifest was written.
		bool                     saved{false};
		// The content places written ("places" entries); 0 when the save
		// failed.
		int                      places_written{0};
		// The album items, coaches and alumni given their image's old words;
		// 0 when the save failed.
		int                      entries_written{0};
		std::vector<std::string> errors;
	};

	// The alt-text-per-use migration, run once at startup (main, after the
	// content and media domains are open and before the scan).
	//
	// An old manifest's image carried one description for every place it
	// was shown. This copies that image's alt text and credit onto each
	// place that uses it: a "places" entry for every page section whose
	// asset key names an image (content::section_asset_key_is_image; a
	// gallery's album name is not one), every robot's main photo and every
	// sponsor's logo, keyed by the content row's id; and the words of every
	// album item, coach and alumnus with a photo. An image with no old alt
	// text gives its places nothing (undescribed), never a blank entry.
	//
	// It runs only when the manifest exists and has no "places" key, and it
	// saves with "places" present (empty when nothing uses an image), which
	// is what marks it done; once "places" is written no image writes its
	// own alt or credit (serialise_manifest). The save is the writer's
	// compare-and-set save, so it takes a backup, and a refusal (the file
	// changed on disk, or unreadable) leaves the file as it was, with the old
	// words intact, reported in `errors`; the next boot tries again. Until it
	// succeeds no image is shown on the site. A validation error the file on
	// disk already has (an image's file gone, a duplicated row) does not
	// refuse it (save_mode::alt_migration): the scan reports and drops that
	// entry as before. One the migration would add is still refused.
	// `errors` holds only the migration's own refusal: the rescan after a
	// successful save is not repeated there, because the startup scan that
	// follows reports the same errors.
	//
	// `before_save` is a test seam only: it runs between the load and the
	// save, so a test can change the file in that window.
	alt_migration_result migrate_alt_to_places(manifest_writer&             writer,
	                                           content_db&                  content,
	                                           const std::function<void()>& before_save = {});
} // namespace media
