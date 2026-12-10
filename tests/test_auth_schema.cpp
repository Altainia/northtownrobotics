#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>
#include <set>
#include <string>

#include "auth/auth_schema.hpp"
#include "auth/user_db.hpp"
#include "db/migrator.hpp"
#include "temp_path.hpp"

// The auth schema a fresh database gets: every table from createTables(),
// over the mapped records, and the unique indexes user_db's constructor
// builds. The site has never been deployed, so there is no older schema to
// carry forward.
namespace
{
	struct reader
	{
		Wt::Dbo::Session session;

		explicit reader(const std::string& path)
		{
			session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		}

		std::set<std::string> columns(const std::string& table)
		{
			std::set<std::string> out;
			Wt::Dbo::Transaction  t{session};
			for(const auto& name:
			    session.query<std::string>("select name from pragma_table_info('" + table + "')").resultList())
			{
				out.insert(name);
			}
			return out;
		}

		std::string type_of(const std::string& table, const std::string& column)
		{
			Wt::Dbo::Transaction t{session};
			const auto           rows =
			  session.query<std::string>("select type from pragma_table_info('" + table + "') where name = ?")
			    .bind(column)
			    .resultList();
			REQUIRE(!rows.empty());
			return *rows.begin();
		}

		bool has(const std::string& type, const std::string& name)
		{
			Wt::Dbo::Transaction t{session};
			return session.query<int>("select count(*) from sqlite_master where type = ? and name = ?")
			         .bind(type)
			         .bind(name)
			         .resultValue() == 1;
		}

		bool index_is_unique(const std::string& table, const std::string& index)
		{
			Wt::Dbo::Transaction t{session};
			return session.query<int>("select \"unique\" from pragma_index_list('" + table + "') where name = ?")
			         .bind(index)
			         .resultValue() == 1;
		}
	};
} // namespace

TEST_CASE("a fresh auth database is stamped at the baseline")
{
	const auto path = test_support::unique_temp_path("auth-fresh");
	auth::user_db db{path.string()};
	CHECK(db.schema_version() == db::migrator::baseline_version);
}

TEST_CASE("a fresh auth database has every auth table")
{
	const auto path = test_support::unique_temp_path("auth-tables");
	{
		auth::user_db db{path.string()};
	}
	reader r{path.string()};
	for(const char* table: {"auth_user", "auth_session_token", "auth_claim_token", "auth_event",
	                        "auth_verification_token", "auth_display_name_change"})
	{
		INFO(table);
		CHECK(r.has("table", table));
	}
}

TEST_CASE("a fresh auth_user has every column the account record writes")
{
	const auto path = test_support::unique_temp_path("auth-user-columns");
	{
		auth::user_db db{path.string()};
	}
	reader     r{path.string()};
	const auto columns = r.columns("auth_user");
	for(const char* column: {"username", "display_name", "password_hash", "role_name", "created_at", "email",
	                         "email_verified_at", "attendance_editor", "photo_uploader", "content_drafter",
	                         "clock_24h", "date_order", "display_name_key", "name_self_service", "task_creator",
	                         "google_sub", "google_email"})
	{
		INFO(column);
		CHECK(columns.contains(column));
	}
	CHECK(r.columns("auth_session_token").contains("browser_id"));
	CHECK(r.columns("auth_claim_token").contains("purpose"));
}

TEST_CASE("a fresh auth database has the three unique indexes on auth_user")
{
	const auto path = test_support::unique_temp_path("auth-indexes");
	{
		auth::user_db db{path.string()};
	}
	reader r{path.string()};
	CHECK(r.index_is_unique("auth_user", "idx_auth_user_username"));
	CHECK(r.index_is_unique("auth_user", auth::display_name_key_index));
	CHECK(r.index_is_unique("auth_user", auth::google_sub_index));
}

TEST_CASE("reopening an auth database keeps its version and indexes")
{
	const auto path = test_support::unique_temp_path("auth-reopen");
	{
		auth::user_db db{path.string()};
	}
	auth::user_db again{path.string()};
	CHECK(again.schema_version() == db::migrator::baseline_version);
	reader r{path.string()};
	CHECK(r.index_is_unique("auth_user", auth::display_name_key_index));
	CHECK(r.index_is_unique("auth_user", auth::google_sub_index));
}

TEST_CASE("the verification-token table matches the claim token's generated shape")
{
	// claim_token_record is the table this one mirrors: token_hash, user_id,
	// expires_at, plus Wt::Dbo's own id and version.
	const auto path = test_support::unique_temp_path("auth-token-shape");
	{
		auth::user_db db{path.string()};
	}
	reader r{path.string()};
	for(const char* column: {"token_hash", "user_id", "expires_at", "id", "version"})
	{
		INFO(column);
		CHECK(r.type_of("auth_verification_token", column) == r.type_of("auth_claim_token", column));
	}
	CHECK(r.type_of("auth_verification_token", "address") == r.type_of("auth_user", "username"));
}
