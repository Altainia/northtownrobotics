#pragma once

#include <Wt/Dbo/Session.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "asset.hpp"

class media_db
{
public:
	explicit media_db(const std::string& db_path);

	// Insert, or update in place when the key already exists. Keys are stable
	// identifiers referenced from tier 1 fixtures, so re-provisioning the media
	// store must never duplicate a row.
	void upsert_asset(const asset_entry& e);
	void upsert_media_item(const media_item_entry& e);
	void upsert_alumni(const alumni_entry& e);
	void upsert_staff(const staff_entry& e);

	// Remove tier-2 rows whose identity is absent from `keep`. Called only
	// after a clean scan; see the guard in media::scan. Each returns the
	// number of rows removed.
	int prune_assets(const std::vector<std::string>& keep_keys);
	int prune_staff(const std::vector<std::pair<std::string, std::string>>& keep_name_role);
	int prune_alumni(const std::vector<std::pair<std::string, int>>& keep_name_year);
	int prune_media_items(const std::vector<std::string>& keep_asset_keys);

	std::optional<asset_entry>    find_asset(const std::string& key);
	std::vector<media_item_entry> load_album(const std::string& album);
	std::vector<std::string>      load_album_names(); // newest year first
	// Every asset's path, in no particular order. Backs the orphan-file
	// report: a file under img/ that appears in none of these is served by
	// nothing and named by nothing.
	std::vector<std::string> load_asset_paths();
	std::vector<alumni_entry>     load_alumni(bool published_only);
	std::vector<staff_entry>      load_staff(bool published_only); // ordered by ordinal, name

private:
	Wt::Dbo::Session m_dbo;
};
