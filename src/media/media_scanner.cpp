#include "media_scanner.hpp"

#include <algorithm>
#include <ranges>
#include <set>
#include <utility>

#include "manifest_document.hpp"
#include "small_copy.hpp"
#include "text.hpp"

namespace media
{
	scan_result scan(media_db& db, const std::filesystem::path& media_dir)
	{
		scan_result result;

		const auto manifest_path = media_dir / manifest_filename;
		// The non-error_code overload of exists() can throw on an OS-level
		// error such as a permission denial on a parent directory.
		std::error_code ec;
		if(!std::filesystem::exists(manifest_path, ec) || ec)
		{
			result.errors.push_back("media: no " + std::string{manifest_filename} + " in " + media_dir.string());
			return result;
		}

		// value_or(""): a manifest that cannot be opened and one that is empty
		// both reach parse_manifest, which reports the same thing about each.
		const auto text = text::read_file(manifest_path).value_or(std::string{});

		auto parsed   = parse_manifest(text, manifest_path.string());
		result.errors = std::move(parsed.errors);

		// The same validator manifest_writer runs against a candidate document
		// before it writes one. That is the whole reason this is a shared
		// function rather than logic inlined here: a CMS that could write a
		// manifest this scan then refuses would silently disable takedowns for
		// every category at once.
		manifest_document accepted;
		for(auto& error: validate_manifest(parsed.document, media_dir, accepted))
		{
			result.errors.push_back(std::move(error));
		}

		// Identities actually upserted. Reconciliation below prunes anything in
		// the store whose identity is not in these lists — but only when the
		// whole scan came back with zero errors.
		std::vector<std::string> seen_asset_keys;
		// (asset_key, album), not asset_key alone: one photo can appear in
		// several albums, and reconciliation has to be able to withdraw it
		// from one without withdrawing it from all of them.
		std::vector<std::pair<std::string, std::string>> seen_media_item_keys;
		std::vector<std::pair<std::string, int>>         seen_alumni;
		std::vector<std::pair<std::string, std::string>> seen_staff;
		std::vector<place_key>                           seen_places;

		// Every upsert and the prune after them in ONE transaction: one lock
		// and one commit for the whole list, rather than one per row (each
		// row's own transaction took the write lock and synced the file).
		// The upserts write only what changed (media_db), so a rescan of an
		// unchanged list writes nothing at all.
		// Spellings the list names, so a copy-shaped path that is another
		// entry's own file is never taken for this one's copy (a canonical
		// comparison per entry per scan would be quadratic).
		std::set<std::string> listed_paths;
		for(const auto& e: accepted.assets)
		{
			listed_paths.insert(e.path);
		}
		db.in_one_write([&] {
			for(auto e: accepted.assets)
			{
				// Its smaller copy is offered only while it is on disk: a
				// copy not made yet, or one left over from a larger photo
				// replaced by a smaller one, is never named in a srcset.
				e.small_copy = false;
				if(const auto copy = small_copy_path(e.path);
				   copy.has_value() && wants_small_copy(e.width, e.height) && !listed_paths.contains(*copy))
				{
					std::error_code ec;
					e.small_copy = std::filesystem::is_regular_file(media_dir / *copy, ec) && !ec;
				}
				db.upsert_asset(e);
				++result.assets_upserted;
				seen_asset_keys.push_back(e.key);
			}
			for(const auto& e: accepted.media_items)
			{
				db.upsert_media_item(e);
				++result.media_items_upserted;
				seen_media_item_keys.emplace_back(e.asset_key, e.album);
			}
			for(std::size_t i = 0; i < accepted.alumni.size(); ++i)
			{
				// Each alumnus's place in the array is their order within
				// their year (alumni_entry::ordinal).
				auto e    = accepted.alumni[i];
				e.ordinal = static_cast<int>(i);
				db.upsert_alumni(e);
				++result.alumni_upserted;
				seen_alumni.emplace_back(e.name, e.grad_year);
			}
			for(const auto& e: accepted.staff)
			{
				db.upsert_staff(e);
				++result.staff_upserted;
				seen_staff.emplace_back(e.name, e.role);
			}
			for(const auto& e: accepted.places)
			{
				db.upsert_place(e);
				++result.places_upserted;
				seen_places.push_back(e.key);
			}

			// Reconcile: the manifest is the source of truth, so an entry removed
			// from it must disappear from the site. This is how a takedown request
			// is honoured.
			//
			// ONLY when the scan was clean. A manifest that failed to parse, or one
			// file among several that did, would otherwise look like "everything
			// was removed" and wipe the store — turning a typo into a data-loss
			// event.
			if(result.errors.empty())
			{
				result.assets_removed      = db.prune_assets(seen_asset_keys);
				result.staff_removed       = db.prune_staff(seen_staff);
				result.alumni_removed      = db.prune_alumni(seen_alumni);
				result.media_items_removed = db.prune_media_items(seen_media_item_keys);
				result.places_removed      = db.prune_places(seen_places);
			}
			else
			{
				result.reconciliation_skipped = true;
			}
		});

		return result;
	}

	std::vector<std::string> find_unresolved(media_db& db, const std::vector<std::string>& referenced_keys)
	{
		std::vector<std::string> missing;
		for(const auto& key: referenced_keys)
		{
			if(!key.empty() && !db.find_asset(key).has_value())
			{
				missing.push_back(key);
			}
		}
		std::ranges::sort(missing);
		missing.erase(std::ranges::unique(missing).begin(), missing.end());
		return missing;
	}
} // namespace media
