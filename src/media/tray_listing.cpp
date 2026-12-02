#include "tray_listing.hpp"

#include <algorithm>
#include <system_error>

#include "media/media_store.hpp"
#include "media/resolve_within.hpp"
#include "text.hpp"

namespace media
{
	namespace
	{
		bool has_entry(const manifest_document& doc, const std::string& key)
		{
			return std::ranges::any_of(doc.assets, [&key](const asset_entry& a) { return a.key == key; });
		}

		bool on_disk(const std::filesystem::path& p)
		{
			std::error_code ec;
			return std::filesystem::exists(std::filesystem::symlink_status(p, ec));
		}

		// `from` appears at `to` in one rename. Across filesystems (a tray
		// mounted apart from img/) a rename refuses, so the fallback copies
		// to a temporary beside `to`, renames that into place, and only then
		// removes `from`: at no moment is the photo in neither place.
		bool move_file(const std::filesystem::path& from, const std::filesystem::path& to)
		{
			std::error_code ec;
			std::filesystem::rename(from, to, ec);
			if(!ec)
			{
				return true;
			}
			auto temporary = to;
			temporary += ".moving";
			ec.clear();
			std::filesystem::copy_file(from, temporary, std::filesystem::copy_options::overwrite_existing, ec);
			if(!ec)
			{
				std::filesystem::rename(temporary, to, ec);
			}
			if(ec)
			{
				std::error_code ignored;
				std::filesystem::remove(temporary, ignored);
				return false;
			}
			std::filesystem::remove(from, ec);
			return true;
		}

		// `from` also at `to` (a hard link, else a copy), by way of a
		// temporary renamed into place.
		bool copy_file_to(const std::filesystem::path& from, const std::filesystem::path& to)
		{
			auto temporary = to;
			temporary += ".restoring";
			std::error_code ec;
			std::filesystem::remove(temporary, ec);
			ec.clear();
			std::filesystem::create_hard_link(from, temporary, ec);
			if(ec)
			{
				ec.clear();
				std::filesystem::copy_file(from, temporary, std::filesystem::copy_options::overwrite_existing, ec);
			}
			if(!ec)
			{
				std::filesystem::rename(temporary, to, ec);
			}
			if(ec)
			{
				std::error_code ignored;
				std::filesystem::remove(temporary, ignored);
				return false;
			}
			return true;
		}
	} // namespace

	std::string list_tray_photo(manifest_writer&             writer,
	                            const std::filesystem::path& media_dir,
	                            tray_db&                     tray,
	                            const tray_photo&            photo,
	                            const std::string&           alt_text,
	                            const std::string&           credit)
	{
		// Key-free sentences: a tray key is neutral, but these reach a log
		// beside messages that are not.
		if(text::is_blank(alt_text))
		{
			return "A photo from the tray has no alt text, so it was not put on the site.";
		}

		// From the first read to the last save: no other CMS write lands in
		// between, so the checks below hold when the entry is written.
		const auto held = writer.hold_writes();

		const auto row = tray.find_by_key(photo.key);
		if(!row.has_value() || row->file != photo.file)
		{
			return "A photo this draft places is no longer in the tray (someone deleted it), so nothing was "
			       "published.";
		}
		const auto source =
		  resolve_within(media_dir, tray_dirname, std::string{tray_dirname} + "/" + photo.file);
		if(!source.has_value())
		{
			return "A photo this draft places has lost its file in the tray, so nothing was published.";
		}

		auto loaded = writer.load();
		if(!loaded.errors.empty())
		{
			return loaded.parse_failed
			         ? "The image list (media/manifest.json) could not be read, so nothing was published."
			         : "The image list has errors, and no change to it can be saved until they are fixed on the "
			           "Media screen, so nothing was published.";
		}
		if(has_entry(loaded.document, photo.key))
		{
			return "A photo from the tray is already in the image list, so it was not listed again.";
		}

		const auto staged_relative    = std::string{pending_dirname} + "/" + photo.file;
		const auto published_relative = "img/" + photo.file;
		// A file already under either name would be overwritten by the moves
		// below, whether an entry names it or nobody does.
		if(on_disk(media_dir / staged_relative) || on_disk(media_dir / published_relative) ||
		   entry_naming(loaded.document, media_dir, staged_relative).has_value() ||
		   entry_naming(loaded.document, media_dir, published_relative).has_value())
		{
			return "A file with the same name as a photo from the tray is already in the image directory, so "
			       "nothing was published. Review it under Unlisted first.";
		}

		std::error_code ec;
		std::filesystem::create_directories(media_dir / pending_dirname, ec);
		if(ec || !move_file(*source, media_dir / staged_relative))
		{
			return "A photo from the tray could not be moved into the image directory, so nothing was published.";
		}
		const auto tray_file = media_dir / tray_dirname / photo.file;
		const auto put_back  = [&] { move_file(media_dir / staged_relative, tray_file); };

		// Step 2 of media_store.hpp's sequence: the entry, naming pending/,
		// which nothing serves.
		asset_entry entry;
		entry.key      = photo.key;
		entry.path     = staged_relative;
		entry.alt_text = std::string{text::trim(alt_text)};
		entry.credit   = std::string{text::trim(credit)};
		entry.width    = photo.width;
		entry.height   = photo.height;
		loaded.document.assets.push_back(entry);
		const auto saved = writer.save(loaded.document, loaded.on_disk_text);
		if(!saved.ok)
		{
			put_back();
			return "The image list was not updated, so nothing was published.";
		}

		// Steps 3 to 5: into img/, the entry flipped, the staged copy gone.
		const auto unfinished = finish_pending_upload(writer, media_dir, photo.key);
		if(unfinished.empty())
		{
			return {};
		}
		// Past the flip, the message is about the staged copy or the rescan:
		// the photo is listed and served. Before it, undo the whole listing.
		const auto now = writer.load();
		const auto it  = std::ranges::find(now.document.assets, photo.key, &asset_entry::key);
		if(now.errors.empty() && it != now.document.assets.end() && !is_pending_path(it->path))
		{
			return {};
		}
		unlist_tray_photo(writer, media_dir, photo);
		return "A photo from the tray could not be put on the site (" + unfinished + "), so nothing was published.";
	}

	std::string unlist_tray_photo(manifest_writer&             writer,
	                              const std::filesystem::path& media_dir,
	                              const tray_photo&            photo)
	{
		const auto held   = writer.hold_writes();
		auto       loaded = writer.load();
		if(loaded.parse_failed)
		{
			return "The image list could not be read, so a photo could not be put back in the tray.";
		}
		auto& assets = loaded.document.assets;
		const auto entry = std::ranges::find(assets, photo.key, &asset_entry::key);
		const auto tray_dir = media_dir / tray_dirname;
		std::error_code ec;
		std::filesystem::create_directories(tray_dir, ec);

		if(entry == assets.end())
		{
			// Not listed. The file may still sit in pending/ (a listing that
			// failed between its move and its save): back to the tray.
			const auto staged = media_dir / pending_dirname / photo.file;
			if(on_disk(staged) && !on_disk(tray_dir / photo.file))
			{
				move_file(staged, tray_dir / photo.file);
			}
			return {};
		}

		const auto named = store_file(media_dir, entry->path);
		if(!named.has_value())
		{
			return "A photo's entry names a file outside the media directory, so it could not be put back in the "
			       "tray.";
		}
		// The tray copy first, so the entry never names a missing file and
		// the photo is never in neither place.
		if(!on_disk(tray_dir / photo.file) && !copy_file_to(*named, tray_dir / photo.file))
		{
			return "A photo could not be copied back into the tray, so it was left in the image list.";
		}

		const auto path = entry->path;
		assets.erase(entry);
		std::erase_if(loaded.document.media_items,
		              [&photo](const media_item_entry& item) { return item.asset_key == photo.key; });
		const auto saved = writer.save(loaded.document, loaded.on_disk_text);
		if(!saved.ok)
		{
			return "The image list could not be saved, so a photo was left in it as well as in the tray.";
		}

		// Then the served copy, unless another entry names it, and an
		// unfinished upload's published twin with it.
		if(!path_named_by_other_entry(loaded.document, media_dir, path, photo.key))
		{
			std::filesystem::remove(*named, ec);
		}
		if(is_pending_path(path))
		{
			const auto twin = "img/" + photo.file;
			if(!path_named_by_other_entry(loaded.document, media_dir, twin, photo.key))
			{
				std::filesystem::remove(media_dir / twin, ec);
			}
		}
		return {};
	}
} // namespace media
