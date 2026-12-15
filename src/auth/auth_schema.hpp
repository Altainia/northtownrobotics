#pragma once

namespace auth
{
	// The auth domain's schema version: 2 since a parent stopped holding the
	// drafting grant (user_db.cpp's auth_migrations()).
	inline constexpr int auth_schema_version = 2;

	// The unique index on auth_user.display_name_key, which user_db's
	// constructor builds: createTables() makes the table with no index.
	inline constexpr const char* display_name_key_index = "idx_auth_user_display_name_key";

	// The unique index on auth_user.google_sub, over the linked rows only
	// (one Google account, one site account), built by user_db's
	// constructor with this one statement.
	inline constexpr const char* google_sub_index = "idx_auth_user_google_sub";
	inline constexpr const char* google_sub_index_sql =
	  "create unique index if not exists \"idx_auth_user_google_sub\" on auth_user (google_sub) "
	  "where google_sub is not null";
} // namespace auth
