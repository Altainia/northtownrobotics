#pragma once

namespace auth
{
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
