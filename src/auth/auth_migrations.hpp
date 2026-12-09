#pragma once

#include <vector>

#include "db/migrator.hpp"

namespace auth
{
	// The auth domain's migrations. Empty until Part B: every auth database in
	// existence got its schema from createTables() and none had ever been
	// upgraded.
	//
	// The upgrade path is the one that matters. northtown.db holds every
	// account, the whole task board and every contact submission, and
	// CLAUDE.md forbids deleting it to re-seed — so a live database can only
	// reach the new schema through here.
	std::vector<db::migrator::migration> part_b_migrations();

	// The unique index on auth_user.display_name_key. Version 7 builds it on
	// an upgraded database, and user_db's constructor on a fresh one (which
	// createTables() makes, with no index), under this one name.
	inline constexpr const char* display_name_key_index = "idx_auth_user_display_name_key";

	// The unique index on auth_user.google_sub, over the linked rows only
	// (one Google account, one site account). Version 8 builds it on an
	// upgraded database, and user_db's constructor on a fresh one, with this
	// one statement.
	inline constexpr const char* google_sub_index = "idx_auth_user_google_sub";
	inline constexpr const char* google_sub_index_sql =
	  "create unique index if not exists \"idx_auth_user_google_sub\" on auth_user (google_sub) "
	  "where google_sub is not null";
} // namespace auth
