#include "alt_migration.hpp"

#include <algorithm>
#include <optional>
#include <utility>

#include "content/section_types.hpp"
#include "text.hpp"

namespace media
{
	namespace
	{
		// The words an image carried for every place, or nullopt when it
		// had none to give (no entry, or blank alt text): such a place stays
		// undescribed rather than getting a blank entry.
		std::optional<place_words> old_words_of(const manifest_document& doc, const std::string& key)
		{
			if(key.empty())
			{
				return std::nullopt;
			}
			const auto found = std::ranges::find(doc.assets, key, &asset_entry::key);
			if(found == doc.assets.end() || text::is_blank(found->alt_text))
			{
				return std::nullopt;
			}
			return place_words{.alt_text = found->alt_text, .credit = found->credit, .decorative = false};
		}

		// The number of entries given words.
		template<class Entry>
		int copy_onto(const manifest_document& doc, std::vector<Entry>& entries)
		{
			int copied = 0;
			for(auto& entry: entries)
			{
				// Words already on the entry were written for it (a gallery
				// row or a person's row saves them whatever the manifest's
				// state): the image's old words never overwrite them.
				if(entry.words.described())
				{
					continue;
				}
				if(const auto words = old_words_of(doc, entry.asset_key))
				{
					entry.words = *words;
					++copied;
				}
			}
			return copied;
		}

		std::string refusal_of(const save_result& saved)
		{
			const std::string lead = "media: the alt text migration was not saved, so images are not shown on the site "
			                         "until it succeeds. It runs again at the next start: ";
			if(saved.changed_on_disk)
			{
				return lead + "media/manifest.json changed on disk while it ran.";
			}
			if(saved.unreadable_on_disk)
			{
				return lead + "media/manifest.json cannot be read. Fix it by hand first.";
			}
			return lead + "the manifest was refused.";
		}
	} // namespace

	alt_migration_result migrate_alt_to_places(manifest_writer&             writer,
	                                           content_db&                  content,
	                                           const std::function<void()>& before_save)
	{
		alt_migration_result result;

		const auto hold   = writer.hold_writes();
		const auto loaded = writer.load();
		if(!loaded.exists || loaded.document.has_places_section)
		{
			return result;
		}
		result.ran = true;
		if(loaded.parse_failed)
		{
			result.errors.push_back("media: the alt text migration did not run, so images are not shown on the site "
			                        "until it succeeds. It runs again at the next start: media/manifest.json cannot "
			                        "be read. Fix it by hand first.");
			result.errors.insert(result.errors.end(), loaded.errors.begin(), loaded.errors.end());
			return result;
		}

		const auto& old = loaded.document;
		auto        migrated = old;

		std::vector<place_entry> places;
		const auto add_place = [&old, &places](place_kind kind, long long id, const std::string& image_key) {
			if(const auto words = old_words_of(old, image_key))
			{
				places.push_back({.key = {kind, id}, .image_key = image_key, .words = *words});
			}
		};

		for(const auto& page: content.load_pages(false))
		{
			for(const auto& section: content.load_sections(page.id))
			{
				if(content::section_asset_key_is_image(section.type))
				{
					add_place(place_kind::section, section.id, section.asset_key);
				}
			}
		}
		for(const auto& robot: content.load_robots())
		{
			add_place(place_kind::robot, robot.id, robot.hero_asset_key);
		}
		for(const auto& sponsor: content.load_sponsors_all())
		{
			add_place(place_kind::sponsor, sponsor.id, sponsor.logo_asset_key);
		}

		const int entries_copied = copy_onto(old, migrated.media_items) + copy_onto(old, migrated.staff) +
		                           copy_onto(old, migrated.alumni);

		// Words first, then the mark: with "places" present the serialiser
		// writes no image's alt or credit, so these copies are now the only
		// ones.
		migrated.places             = std::move(places);
		migrated.has_places_section = true;
		for(auto& asset: migrated.assets)
		{
			asset.alt_text.clear();
			asset.credit.clear();
		}

		if(before_save)
		{
			before_save();
		}
		const auto saved = writer.save(migrated, loaded.on_disk_text, save_mode::alt_migration);
		if(!saved.ok)
		{
			result.errors.push_back(refusal_of(saved));
			result.errors.insert(result.errors.end(), saved.errors.begin(), saved.errors.end());
			return result;
		}
		result.saved          = true;
		result.places_written = static_cast<int>(migrated.places.size());
		result.entries_written = entries_copied;
		// The rescan's errors are not repeated here: the scan main runs next
		// reports them, once (an entry the file already had wrong is one).
		return result;
	}
} // namespace media
