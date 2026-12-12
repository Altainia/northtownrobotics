#pragma once

#include <Wt/Dbo/Session.h>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "asset.hpp"
#include "db/immediate_sqlite3.hpp"
#include "db/migrator.hpp"
#include "db/shared_connection.hpp"

namespace media
{
	// The media domain's schema version: 2 since alumni.ordinal.
	inline constexpr int media_schema_version = 2;

	// The media domain's migrations, in order.
	std::vector<db::migrator::migration> media_migrations();
} // namespace media

class media_db
{
public:
	explicit media_db(const std::string& db_path);

	// Runs `writes` (upserts and prunes) in ONE write transaction, taken
	// with the write lock first: media::scan writes the whole image list
	// through this, so a scan is one lock and one commit however many rows
	// the list has, never one each. Each upsert and prune inside rides it.
	// An exception rolls every write back and is rethrown.
	void in_one_write(const std::function<void()>& writes);

	// Outermost transactions opened on this store's connection (tests: a
	// scan is one).
	long long transactions_opened() const;

	// Every upsert below writes a row only when it differs from what is
	// stored: a rescan of an unchanged image list writes nothing.

	// Insert, or update in place when the key already exists. Keys are stable
	// identifiers referenced from tier 1 fixtures, so re-provisioning the media
	// store must never duplicate a row.
	void upsert_asset(const asset_entry& e);
	// Identified by (asset_key, album), so one photo can appear in several
	// albums — teams reuse a good picture across years. Keyed on asset_key
	// alone, the second album silently OVERWROTE the first: no error, no
	// warning, one album quietly missing a picture.
	//
	// `year` is deliberately NOT part of the identity. load_album_names()'s own
	// comment records that an album can span two years, and load_album() fetches
	// by album name alone — so the year describes an appearance rather than
	// identifying one, and correcting it edits the row in place. Including it
	// would let the same photo appear twice in one gallery, which is a visual
	// duplicate rather than a feature.
	//
	// Mirrors upsert_alumni's (name, grad_year) and upsert_staff's (name, role).
	void upsert_media_item(const media_item_entry& e);
	void upsert_alumni(const alumni_entry& e);
	void upsert_staff(const staff_entry& e);
	// A content place's words, identified by its key: replaced whole, so a
	// place's words are exactly what the manifest says now.
	void upsert_place(const media::place_entry& e);

	// Remove tier-2 rows whose identity is absent from `keep`. Called only
	// after a clean scan; see the guard in media::scan. Each returns the
	// number of rows removed.
	int prune_assets(const std::vector<std::string>& keep_keys);
	int prune_staff(const std::vector<std::pair<std::string, std::string>>& keep_name_role);
	int prune_alumni(const std::vector<std::pair<std::string, int>>& keep_name_year);
	// Keyed on (asset_key, album), the same pair upsert_media_item identifies a
	// row by — and they MUST agree: keyed on asset_key alone, keeping one
	// album's appearance kept every other album's too, so a photo withdrawn
	// from one gallery stayed on the site.
	int prune_media_items(const std::vector<std::pair<std::string, std::string>>& keep_asset_key_album);
	int prune_places(const std::vector<media::place_key>& keep_places);

	std::optional<asset_entry> find_asset(const std::string& key);
	// A content place's words, or nullopt when the manifest has none for it
	// (an undescribed place).
	std::optional<media::place_entry> find_place(const media::place_key& key);
	std::vector<media_item_entry>     load_album(const std::string& album);
	std::vector<std::string>          load_album_names(); // newest year first
	// Every asset's path, in no particular order. Backs the orphan-file
	// report: a file under img/ that appears in none of these is served by
	// nothing and named by nothing.
	std::vector<std::string> load_asset_paths();
	// Newest year first (no year, 0, last as the smallest), then each
	// year in the manifest's order (alumni_entry::ordinal), then by name.
	std::vector<alumni_entry> load_alumni(bool published_only);
	std::vector<staff_entry>  load_staff(bool published_only); // ordered by ordinal, name

private:
	// This thread's connection for the media domain, shared with every other
	// media_db on the same file (db/shared_connection.hpp); this object opens
	// nothing of its own. Guarded writes ask it for BEGIN IMMEDIATE
	// (db::read_then_write) before their transaction opens.
	db::shared_domain m_shared;

	Wt::Dbo::Session&      dbo() const { return m_shared.dbo(); }
	db::immediate_sqlite3& conn() const { return m_shared.conn(); }
};
