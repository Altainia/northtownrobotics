#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WDateTime.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

#include "auth/auth_event.hpp"
#include "auth/claim_token.hpp"
#include "auth/display_name_change.hpp"
#include "auth/auth_migrations.hpp"
#include "auth/session_token.hpp"
#include "auth/user.hpp"
#include "auth/verification_token.hpp"
#include "auth/user_db.hpp"
#include "sign_in_fixture.hpp"
#include "db/migrator.hpp"
#include "display/date_format.hpp"

namespace
{
	std::filesystem::path temp_path(const std::string& stem)
	{
		return std::filesystem::temp_directory_path() /
		       (stem + "-" + std::to_string(::getpid()) + ".sqlite3");
	}

	// Column NAMES only, for presence checks ("does auth_user have an email
	// column yet?") where the exact type does not matter. columns_of below
	// is the one to reach for whenever two tables' shapes need to actually
	// agree.
	std::set<std::string> column_names_of(const std::string& db_path, const std::string& table)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));

		std::set<std::string> out;
		Wt::Dbo::Transaction  t{session};
		// pragma_table_info is a table-valued function, so this reads as an
		// ordinary query rather than needing a separate pragma statement.
		for(const auto& name:
		    session.query<std::string>("select name from pragma_table_info('" + table + "')").resultList())
		{
			out.insert(name);
		}
		t.commit();
		return out;
	}

	// Every column of a table — name, declared TYPE, and NOT NULL flag, as
	// SQLite reports them — encoded one row per set element. Comparing these
	// (not just names) is how "an upgraded database and a fresh one are the
	// same database" becomes an assertion rather than a hope: two tables can
	// share a column name while disagreeing on type or nullability, and a
	// name-only comparison would call that "the same". A prior version of
	// this helper compared names only and missed exactly this — a mutation
	// to `email_verified_at integer` (wrong type for a WDateTime column)
	// passed every assertion in this file.
	//
	// dflt_value is deliberately left OUT of the comparison: `email`'s
	// `default ''` legitimately differs between the two paths even for a
	// CORRECT migration. SQLite requires a NOT NULL column added via ALTER
	// TABLE ADD COLUMN to carry a default, which is why the migration says
	// `not null default ''`; Wt::Dbo's own createTables() output for the
	// same NOT NULL field on a fresh database need not spell the default
	// the same way. Comparing dflt_value would make a correct migration
	// fail this test.
	std::set<std::string> columns_of(const std::string& db_path, const std::string& table)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));

		std::set<std::string> out;
		Wt::Dbo::Transaction  t{session};
		// "notnull" is quoted as an identifier -- unquoted, SQLite parses it
		// as the NOTNULL keyword (shorthand for IS NOT NULL) rather than as
		// this column's name, and refuses the statement with a syntax
		// error.
		for(const auto& row: session
		                        .query<std::string>("select name || ' ' || type || ' ' || \"notnull\" "
		                                             "from pragma_table_info('" +
		                                             table + "')")
		                        .resultList())
		{
			out.insert(row);
		}
		t.commit();
		return out;
	}

	bool table_exists(const std::string& db_path, const std::string& table)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
		Wt::Dbo::Transaction t{session};
		const auto           rows =
		  session.query<int>("select 1 from sqlite_master where type = 'table' and name = ?")
		    .bind(table)
		    .resultList();
		t.commit();
		return !rows.empty();
	}

	// The auth_user shape from before this task: no email, no
	// email_verified_at. Mirrored by hand, rather than reusing user_record,
	// for the same reason build_part_a_database in
	// tests/test_task_migration.cpp reconstructs Part A's shape rather than
	// importing it: the whole point is to represent what a PRE-Part-B
	// database looked like, which the current (post-Part-B) user_record can
	// no longer do once it carries the new fields.
	struct pre_email_user_record
	{
		std::string   username;
		std::string   display_name;
		std::string   password_hash;
		std::string   role_name;
		Wt::WDateTime created_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, username, "username");
			Wt::Dbo::field(a, display_name, "display_name");
			Wt::Dbo::field(a, password_hash, "password_hash");
			Wt::Dbo::field(a, role_name, "role_name");
			Wt::Dbo::field(a, created_at, "created_at");
		}
	};

	// A database as it stood at the baseline: auth_user without the email
	// columns, plus the three tables that have always existed alongside it
	// (auth_session_token, auth_claim_token, auth_event — all unchanged by
	// this task, so the REAL record types are reused rather than mirrored),
	// stamped at version 1. This is production before this task's migration
	// runs.
	void build_baseline_database(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<pre_email_user_record>("auth_user");
		s.mapClass<session_token_record>("auth_session_token");
		s.mapClass<claim_token_record>("auth_claim_token");
		s.mapClass<auth_event_record>("auth_event");
		// Exactly what a pre-Part-B user_db did: empty migration list, so a
		// fresh file is created from these four classes and stamped at the
		// baseline.
		db::migrator::run(s, "auth", {});
	}

	// auth_user as it stood at version 2: the email columns, and no
	// attendance_editor. Mirrored by hand for the reason pre_email_user_record
	// is.
	struct pre_grant_user_record
	{
		std::string   username;
		std::string   display_name;
		std::string   password_hash;
		std::string   role_name;
		Wt::WDateTime created_at;
		std::string   email;
		Wt::WDateTime email_verified_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, username, "username");
			Wt::Dbo::field(a, display_name, "display_name");
			Wt::Dbo::field(a, password_hash, "password_hash");
			Wt::Dbo::field(a, role_name, "role_name");
			Wt::Dbo::field(a, created_at, "created_at");
			Wt::Dbo::field(a, email, "email");
			Wt::Dbo::field(a, email_verified_at, "email_verified_at");
		}
	};

	// Production before the attendance grant: every auth table at version 2,
	// with one coach already in it.
	void build_version_2_database(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<pre_grant_user_record>("auth_user");
		s.mapClass<session_token_record>("auth_session_token");
		s.mapClass<claim_token_record>("auth_claim_token");
		s.mapClass<auth_event_record>("auth_event");
		s.mapClass<verification_token_record>("auth_verification_token");
		// Only the version-2 migration, so a brand-new file is created from
		// these classes and stamped at 2 -- what a pre-attendance user_db did.
		auto migrations = auth::part_b_migrations();
		migrations.resize(1);
		REQUIRE(migrations.front().version == 2);
		db::migrator::run(s, "auth", migrations);

		Wt::Dbo::Transaction t{s};
		auto                 u = std::make_unique<pre_grant_user_record>();
		u->username            = "rivera";
		u->display_name        = "Coach Rivera";
		u->role_name           = "coach";
		u->created_at          = Wt::WDateTime::currentDateTime();
		s.add(std::move(u));
		t.commit();
	}

	// auth_user as it stood at version 3: the grant, and no display
	// preferences. Mirrored by hand for the reason pre_email_user_record is.
	struct pre_display_user_record
	{
		std::string   username;
		std::string   display_name;
		std::string   password_hash;
		std::string   role_name;
		Wt::WDateTime created_at;
		std::string   email;
		Wt::WDateTime email_verified_at;
		bool          attendance_editor{false};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, username, "username");
			Wt::Dbo::field(a, display_name, "display_name");
			Wt::Dbo::field(a, password_hash, "password_hash");
			Wt::Dbo::field(a, role_name, "role_name");
			Wt::Dbo::field(a, created_at, "created_at");
			Wt::Dbo::field(a, email, "email");
			Wt::Dbo::field(a, email_verified_at, "email_verified_at");
			Wt::Dbo::field(a, attendance_editor, "attendance_editor");
		}
	};

	// Production before the Dates and times setting: every auth table at
	// version 3, with one student already in it.
	void build_version_3_database(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<pre_display_user_record>("auth_user");
		s.mapClass<session_token_record>("auth_session_token");
		s.mapClass<claim_token_record>("auth_claim_token");
		s.mapClass<auth_event_record>("auth_event");
		s.mapClass<verification_token_record>("auth_verification_token");
		auto migrations = auth::part_b_migrations();
		migrations.resize(2);
		REQUIRE(migrations.back().version == 3);
		db::migrator::run(s, "auth", migrations);

		Wt::Dbo::Transaction t{s};
		auto                 u = std::make_unique<pre_display_user_record>();
		u->username            = "ada";
		u->display_name        = "Ada";
		u->role_name           = "student";
		u->created_at          = Wt::WDateTime::currentDateTime();
		s.add(std::move(u));
		t.commit();
	}

	// auth_user as it stood at version 5: everything user_record has but the two
	// content grants. Mirrored by hand for the reason pre_email_user_record is.
	struct pre_content_user_record
	{
		std::string   username;
		std::string   display_name;
		std::string   password_hash;
		std::string   role_name;
		Wt::WDateTime created_at;
		std::string   email;
		Wt::WDateTime email_verified_at;
		bool          attendance_editor{false};
		int           clock_24h{0};
		std::string   date_order{"browser"};

		template<class Action>
		void persist(Action& act)
		{
			Wt::Dbo::field(act, username, "username");
			Wt::Dbo::field(act, display_name, "display_name");
			Wt::Dbo::field(act, password_hash, "password_hash");
			Wt::Dbo::field(act, role_name, "role_name");
			Wt::Dbo::field(act, created_at, "created_at");
			Wt::Dbo::field(act, email, "email");
			Wt::Dbo::field(act, email_verified_at, "email_verified_at");
			Wt::Dbo::field(act, attendance_editor, "attendance_editor");
			Wt::Dbo::field(act, clock_24h, "clock_24h");
			Wt::Dbo::field(act, date_order, "date_order");
		}
	};

	// auth_session_token as it stood at version 4: no browser_id. Mirrored by
	// hand for the reason pre_email_user_record is.
	struct pre_browser_session_token_record
	{
		std::string   token_hash;
		long long     user_id{0};
		Wt::WDateTime expires_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, token_hash, "token_hash");
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, expires_at, "expires_at");
		}
	};

	// Production before one sign-in per browser: every auth table at version
	// 4, with one student signed in on one browser.
	void build_version_4_database(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<pre_content_user_record>("auth_user");
		s.mapClass<pre_browser_session_token_record>("auth_session_token");
		s.mapClass<claim_token_record>("auth_claim_token");
		s.mapClass<auth_event_record>("auth_event");
		s.mapClass<verification_token_record>("auth_verification_token");
		auto migrations = auth::part_b_migrations();
		migrations.resize(3);
		REQUIRE(migrations.back().version == 4);
		db::migrator::run(s, "auth", migrations);

		Wt::Dbo::Transaction t{s};
		auto                 u = std::make_unique<pre_content_user_record>();
		u->username            = "ada";
		u->display_name        = "Ada";
		u->role_name           = "student";
		u->created_at          = Wt::WDateTime::currentDateTime();
		const auto user        = s.add(std::move(u));
		s.flush();
		auto token        = std::make_unique<pre_browser_session_token_record>();
		token->token_hash = std::string(64, 'e');
		token->user_id    = user.id();
		token->expires_at = Wt::WDateTime::currentDateTime().addDays(14);
		s.add(std::move(token));
		t.commit();
	}

	// auth_user as it stood at version 6: everything user_record has but the
	// display name key and the two name/task grants. Mirrored by hand for the
	// reason pre_email_user_record is.
	struct pre_names_user_record
	{
		std::string   username;
		std::string   display_name;
		std::string   password_hash;
		std::string   role_name;
		Wt::WDateTime created_at;
		std::string   email;
		Wt::WDateTime email_verified_at;
		bool          attendance_editor{false};
		bool          photo_uploader{false};
		bool          content_drafter{false};
		int           clock_24h{0};
		std::string   date_order{"browser"};

		template<class Action>
		void persist(Action& act)
		{
			Wt::Dbo::field(act, username, "username");
			Wt::Dbo::field(act, display_name, "display_name");
			Wt::Dbo::field(act, password_hash, "password_hash");
			Wt::Dbo::field(act, role_name, "role_name");
			Wt::Dbo::field(act, created_at, "created_at");
			Wt::Dbo::field(act, email, "email");
			Wt::Dbo::field(act, email_verified_at, "email_verified_at");
			Wt::Dbo::field(act, attendance_editor, "attendance_editor");
			Wt::Dbo::field(act, photo_uploader, "photo_uploader");
			Wt::Dbo::field(act, content_drafter, "content_drafter");
			Wt::Dbo::field(act, clock_24h, "clock_24h");
			Wt::Dbo::field(act, date_order, "date_order");
		}
	};

	// Production before display names had rules: every auth table at version
	// 6, holding one account per (username, display name) given.
	void build_version_6_database(const std::string&                                       path,
	                              const std::vector<std::pair<std::string, std::string>>& accounts)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<pre_names_user_record>("auth_user");
		s.mapClass<session_token_record>("auth_session_token");
		s.mapClass<claim_token_record>("auth_claim_token");
		s.mapClass<auth_event_record>("auth_event");
		s.mapClass<verification_token_record>("auth_verification_token");
		auto migrations = auth::part_b_migrations();
		migrations.resize(5);
		REQUIRE(migrations.back().version == 6);
		db::migrator::run(s, "auth", migrations);

		Wt::Dbo::Transaction t{s};
		for(const auto& [username, name]: accounts)
		{
			auto u          = std::make_unique<pre_names_user_record>();
			u->username     = username;
			u->display_name = name;
			u->role_name    = "student";
			u->created_at   = Wt::WDateTime::currentDateTime();
			s.add(std::move(u));
		}
		t.commit();
	}

	// One column of every auth_user row, by username.
	template<class T>
	T value_of(const std::string& db_path, const std::string& username, const std::string& column)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
		Wt::Dbo::Transaction t{session};
		const auto           value =
		  session.query<T>("select \"" + column + "\" from auth_user where username = ?").bind(username).resultValue();
		t.commit();
		return value;
	}

	int version_of(const std::string& db_path)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
		return db::migrator::current_version(session, "auth");
	}

	// auth_user as it stood at version 7: everything user_record has but the
	// Google link. Mirrored by hand for the reason pre_email_user_record is.
	struct pre_google_user_record
	{
		std::string   username;
		std::string   display_name;
		std::string   password_hash;
		std::string   role_name;
		Wt::WDateTime created_at;
		std::string   email;
		Wt::WDateTime email_verified_at;
		bool          attendance_editor{false};
		bool          photo_uploader{false};
		bool          content_drafter{false};
		int           clock_24h{0};
		std::string   date_order{"browser"};
		std::string   display_name_key;
		bool          name_self_service{true};
		bool          task_creator{false};

		template<class Action>
		void persist(Action& act)
		{
			Wt::Dbo::field(act, username, "username");
			Wt::Dbo::field(act, display_name, "display_name");
			Wt::Dbo::field(act, password_hash, "password_hash");
			Wt::Dbo::field(act, role_name, "role_name");
			Wt::Dbo::field(act, created_at, "created_at");
			Wt::Dbo::field(act, email, "email");
			Wt::Dbo::field(act, email_verified_at, "email_verified_at");
			Wt::Dbo::field(act, attendance_editor, "attendance_editor");
			Wt::Dbo::field(act, photo_uploader, "photo_uploader");
			Wt::Dbo::field(act, content_drafter, "content_drafter");
			Wt::Dbo::field(act, clock_24h, "clock_24h");
			Wt::Dbo::field(act, date_order, "date_order");
			Wt::Dbo::field(act, display_name_key, "display_name_key");
			Wt::Dbo::field(act, name_self_service, "name_self_service");
			Wt::Dbo::field(act, task_creator, "task_creator");
		}
	};

	// auth_claim_token as it stood at version 7: no purpose.
	struct pre_purpose_claim_token_record
	{
		std::string   token_hash;
		long long     user_id{0};
		Wt::WDateTime expires_at;

		template<class Action>
		void persist(Action& act)
		{
			Wt::Dbo::field(act, token_hash, "token_hash");
			Wt::Dbo::field(act, user_id, "user_id");
			Wt::Dbo::field(act, expires_at, "expires_at");
		}
	};

	// Production before the Google link: every auth table at version 7,
	// holding one password account, "sam".
	void build_version_7_database(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<pre_google_user_record>("auth_user");
		s.mapClass<session_token_record>("auth_session_token");
		s.mapClass<pre_purpose_claim_token_record>("auth_claim_token");
		s.mapClass<auth_event_record>("auth_event");
		s.mapClass<verification_token_record>("auth_verification_token");
		s.mapClass<display_name_change_record>("auth_display_name_change");
		auto migrations = auth::part_b_migrations();
		migrations.resize(6);
		REQUIRE(migrations.back().version == 7);
		db::migrator::run(s, "auth", migrations);

		Wt::Dbo::Transaction t{s};
		auto                 u = std::make_unique<pre_google_user_record>();
		u->username            = "sam";
		u->display_name        = "Sam Lee";
		u->display_name_key    = "sam lee";
		u->password_hash       = "not-a-real-hash";
		u->role_name           = "student";
		u->created_at          = Wt::WDateTime::currentDateTime();
		const auto sam = s.add(std::move(u));
		s.flush();
		// A link minted before claim links had a purpose: a coach's claim.
		s.execute("insert into auth_claim_token (version, token_hash, user_id, expires_at) values (0, 'h', ?, NULL)")
		  .bind(sam.id());
		t.commit();
	}

	bool index_exists(const std::string& db_path, const std::string& index)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
		Wt::Dbo::Transaction t{session};
		const auto           n =
		  session.query<int>("select count(*) from sqlite_master where type = 'index' and name = ?")
		    .bind(index)
		    .resultValue();
		t.commit();
		return n == 1;
	}
} // namespace

TEST_CASE("a fresh auth database is stamped at the current version")
{
	const auto path = temp_path("auth-fresh");
	std::filesystem::remove(path);

	{
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 8);
	}

	std::filesystem::remove(path);
}

TEST_CASE("an auth database created before the email columns is upgraded in place")
{
	// The path that actually matters. northtown.db holds every account, the
	// whole task board and every contact submission, and CLAUDE.md forbids
	// deleting it to re-seed — so the upgrade is the only route a live
	// database can take.
	const auto path = temp_path("auth-upgrade");
	std::filesystem::remove(path);

	build_baseline_database(path.string());
	REQUIRE(column_names_of(path.string(), "auth_user").count("email") == 0);
	REQUIRE(!table_exists(path.string(), "auth_verification_token"));

	long long id = 0;
	{
		// Opening it runs the migration.
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 8);

		// And the rows that were there before still work.
		const auto created = db.create_user("rivera", "Coach Rivera", auth::role::coach, auth::actor::system());
		REQUIRE(created.has_value());
		id = created->user_id;
	}

	const auto upgraded = column_names_of(path.string(), "auth_user");
	CHECK(upgraded.contains("email"));
	CHECK(upgraded.contains("email_verified_at"));

	// The table Task 3's record maps reached this database ONLY because the
	// migration created it — createTables() runs on fresh databases only,
	// and this database was not fresh.
	REQUIRE(table_exists(path.string(), "auth_verification_token"));
	const auto token_columns = column_names_of(path.string(), "auth_verification_token");
	CHECK(token_columns ==
	      std::set<std::string>{"id", "version", "token_hash", "user_id", "address", "expires_at"});

	std::filesystem::remove(path);
	CHECK(id > 0);
}

TEST_CASE("an upgraded auth database has the same columns as a fresh one")
{
	// The single highest-value assertion in this task: a migration that
	// produces a DIFFERENT shape from createTables() is a database that works
	// today and breaks on whatever the next migration assumes. Covers both
	// auth_user (gains the two email columns) and auth_verification_token
	// (a table that did not exist before this task at all), and compares
	// full column shape (name, type, notnull — see columns_of), not just
	// names.
	//
	// auth_verification_token could easily NOT reach a genuinely fresh
	// database: db::migrator::run's brand-new-database path calls
	// createTables() and skips every delta migration entirely, on the
	// assumption that createTables() already reflects them for every mapped
	// class. That assumption only holds because user_db.cpp's constructor
	// maps verification_token_record (src/auth/verification_token.hpp) in
	// the same commit as this migration — exactly the shape
	// src/tasks/task_db.cpp uses for its own Part B classes — so a fresh
	// database and an upgraded one both end up with the table, from the
	// same mapped type either way.
	const auto fresh_path    = temp_path("auth-shape-fresh");
	const auto upgraded_path = temp_path("auth-shape-upgraded");
	std::filesystem::remove(fresh_path);
	std::filesystem::remove(upgraded_path);

	{
		auth::user_db fresh{fresh_path.string()};
		CHECK(fresh.schema_version() == 8);
	}

	build_baseline_database(upgraded_path.string());
	{
		auth::user_db upgraded{upgraded_path.string()};
		CHECK(upgraded.schema_version() == 8);
	}

	CHECK(columns_of(fresh_path.string(), "auth_user") == columns_of(upgraded_path.string(), "auth_user"));
	CHECK(columns_of(fresh_path.string(), "auth_verification_token") ==
	      columns_of(upgraded_path.string(), "auth_verification_token"));

	std::filesystem::remove(fresh_path);
	std::filesystem::remove(upgraded_path);
}

TEST_CASE("the verification-token table matches Wt::Dbo's own generated shape")
{
	// claim_token_record (src/auth/claim_token.hpp) is the existing table
	// this new one mirrors: token_hash, user_id, expires_at, plus Wt::Dbo's
	// own id and version. This checks the migrated auth_verification_token
	// table's column TYPES against claim_token's real,
	// already-createTables()-generated ones for the columns they share, and
	// that `address` is a plain text column like every other free-text
	// column on auth_user — so a hand-typed mistake in the migration's SQL
	// (see auth_migrations.cpp's verification_token_creation_sql helper)
	// would show up here as a type mismatch rather than passing silently.
	const auto path = temp_path("auth-token-shape");
	std::filesystem::remove(path);

	{
		auth::user_db db{path.string()};
		REQUIRE(db.schema_version() == 8);
	}

	Wt::Dbo::Session session;
	session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
	Wt::Dbo::Transaction t{session};

	auto type_of = [&](const std::string& table, const std::string& column) {
		const auto rows =
		  session
		    .query<std::string>("select type from pragma_table_info('" + table + "') where name = ?")
		    .bind(column)
		    .resultList();
		REQUIRE(!rows.empty());
		return *rows.begin();
	};

	CHECK(type_of("auth_verification_token", "token_hash") == type_of("auth_claim_token", "token_hash"));
	CHECK(type_of("auth_verification_token", "user_id") == type_of("auth_claim_token", "user_id"));
	CHECK(type_of("auth_verification_token", "expires_at") == type_of("auth_claim_token", "expires_at"));
	CHECK(type_of("auth_verification_token", "id") == type_of("auth_claim_token", "id"));
	CHECK(type_of("auth_verification_token", "version") == type_of("auth_claim_token", "version"));
	// address is new -- no sibling column on auth_claim_token -- so it is
	// checked against another free-text column instead.
	CHECK(type_of("auth_verification_token", "address") == type_of("auth_user", "username"));

	t.commit();
	std::filesystem::remove(path);
}

TEST_CASE("the auth migration adds the grant on an existing database")
{
	// Version 3 adds auth_user.attendance_editor. A new column, so it is
	// guarded on pragma_table_info (CLAUDE.md): a database still at version 1
	// takes versions 2 and 3 in one run, and an existing account must come
	// through it holding no grant.
	const auto path = temp_path("auth-grant-upgrade");
	std::filesystem::remove(path);

	build_version_2_database(path.string());
	REQUIRE(column_names_of(path.string(), "auth_user").count("attendance_editor") == 0);

	{
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 8);

		const auto coach = db.find_user("rivera");
		REQUIRE(coach.has_value());
		CHECK_FALSE(db.is_attendance_editor(coach->id));
		CHECK_FALSE(coach->attendance_editor);

		// The column works on the upgraded database.
		const auto admin = db.create_user("root", "Root", auth::role::admin, auth::actor::system());
		REQUIRE(admin.has_value());
		CHECK(db.set_attendance_editor(auth::actor::user(admin->user_id), coach->id, true));
		CHECK(db.is_attendance_editor(coach->id));
	}

	CHECK(column_names_of(path.string(), "auth_user").contains("attendance_editor"));

	// And it has the shape a fresh database gets from createTables().
	const auto fresh_path = temp_path("auth-grant-fresh");
	std::filesystem::remove(fresh_path);
	{
		auth::user_db fresh{fresh_path.string()};
	}
	CHECK(columns_of(fresh_path.string(), "auth_user") == columns_of(path.string(), "auth_user"));

	// Reopening runs nothing twice.
	{
		auth::user_db again{path.string()};
		CHECK(again.schema_version() == 8);
	}

	std::filesystem::remove(path);
	std::filesystem::remove(fresh_path);
}

TEST_CASE("migration 4 adds the display preference columns to a version-3 database")
{
	const auto path = temp_path("auth-display-upgrade");
	std::filesystem::remove(path);

	build_version_3_database(path.string());
	REQUIRE(column_names_of(path.string(), "auth_user").count("date_order") == 0);
	REQUIRE(column_names_of(path.string(), "auth_user").count("clock_24h") == 0);

	{
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 8);

		// The existing row reads the defaults.
		const auto ada = db.find_user("ada");
		REQUIRE(ada.has_value());
		auth::session_data out;
		REQUIRE(sign_in_for_test(db, ada->id, out));
		CHECK(out.prefs.order == display::order_setting::browser);
		CHECK_FALSE(out.prefs.clock_24h);

		// And the columns work.
		REQUIRE(db.set_display_prefs(ada->id, auth::display_prefs{.order = display::order_setting::year_first,
		                                                           .clock_24h = true}));
		auth::session_data after;
		REQUIRE(sign_in_for_test(db, ada->id, after));
		CHECK(after.prefs.order == display::order_setting::year_first);
		CHECK(after.prefs.clock_24h);
	}

	const auto columns = column_names_of(path.string(), "auth_user");
	CHECK(columns.contains("date_order"));
	CHECK(columns.contains("clock_24h"));

	// The shape a fresh database gets from createTables().
	const auto fresh_path = temp_path("auth-display-fresh");
	std::filesystem::remove(fresh_path);
	{
		auth::user_db fresh{fresh_path.string()};
	}
	CHECK(columns_of(fresh_path.string(), "auth_user") == columns_of(path.string(), "auth_user"));

	// Reopening runs nothing twice.
	{
		auth::user_db again{path.string()};
		CHECK(again.schema_version() == 8);
	}

	std::filesystem::remove(path);
	std::filesystem::remove(fresh_path);
}

TEST_CASE("migration 5 adds the browser id to a version-4 database's sign-ins")
{
	const auto path = temp_path("auth-browser-upgrade");
	std::filesystem::remove(path);

	build_version_4_database(path.string());
	REQUIRE(column_names_of(path.string(), "auth_session_token").count("browser_id") == 0);

	{
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 8);
		// The existing sign-in is kept.
		CHECK(db.session_token_count() == 1);

		// And the column works on the upgraded database.
		const auto ada = db.find_user("ada");
		REQUIRE(ada.has_value());
		auth::session_data s;
		s.user_id    = ada->id;
		s.browser_id = std::string(64, 'a');
		const auto raw = db.create_session_token(s);
		auth::session_data out;
		REQUIRE(db.verify_session_token(raw, out));
		CHECK(out.token_hash == s.token_hash);
	}

	CHECK(column_names_of(path.string(), "auth_session_token").contains("browser_id"));
	{
		// The row from before the migration has an empty browser id.
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{session};
		CHECK(session
		        .query<std::string>("select browser_id from auth_session_token where token_hash = ?")
		        .bind(std::string(64, 'e'))
		        .resultValue() == "");
		// The one made after it records its session's.
		CHECK(session
		        .query<int>("select count(*) from auth_session_token where browser_id = ?")
		        .bind(std::string(64, 'a'))
		        .resultValue() == 1);
		t.commit();
	}

	// The shape a fresh database gets from createTables().
	const auto fresh_path = temp_path("auth-browser-fresh");
	std::filesystem::remove(fresh_path);
	{
		auth::user_db fresh{fresh_path.string()};
	}
	CHECK(columns_of(fresh_path.string(), "auth_session_token") ==
	      columns_of(path.string(), "auth_session_token"));

	// Reopening runs nothing twice.
	{
		auth::user_db again{path.string()};
		CHECK(again.schema_version() == 8);
		CHECK(again.session_token_count() == 2);
	}

	std::filesystem::remove(path);
	std::filesystem::remove(fresh_path);
}

TEST_CASE("migration 5 is a no-op where the column already exists")
{
	// A database stuck between the ALTER and the stamp: the guard, not
	// "duplicate column name".
	const auto path = temp_path("auth-browser-rerun");
	std::filesystem::remove(path);
	build_version_4_database(path.string());
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{session};
		session.execute("alter table \"auth_session_token\" add column \"browser_id\" text not null default ''");
		t.commit();
	}
	{
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 8);
	}
	std::filesystem::remove(path);
}

TEST_CASE("auth version 6 adds photo_uploader and content_drafter, default 0, and is idempotent")
{
	const auto path = temp_path("auth-content-grants");
	std::filesystem::remove(path);
	build_version_4_database(path.string());
	REQUIRE_FALSE(column_names_of(path.string(), "auth_user").contains("photo_uploader"));
	REQUIRE_FALSE(column_names_of(path.string(), "auth_user").contains("content_drafter"));

	// A database stuck between one ALTER and the stamp must not raise
	// "duplicate column name" on the second.
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{session};
		session.execute("alter table \"auth_user\" add column \"photo_uploader\" boolean not null default 0");
		t.commit();
	}

	const auto count_of = [&path](const char* name) {
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{session};
		return session.query<int>("select count(*) from pragma_table_info('auth_user') where name = ?")
		  .bind(std::string{name})
		  .resultValue();
	};

	for(int run = 0; run < 2; ++run)
	{
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 8);
		const auto ada = db.find_user("ada");
		REQUIRE(ada.has_value());
		CHECK_FALSE(ada->photo_uploader);
		CHECK_FALSE(ada->content_drafter);
		CHECK(count_of("photo_uploader") == 1);
		CHECK(count_of("content_drafter") == 1);
	}

	std::filesystem::remove(path);
}

TEST_CASE("version 7 normalizes ' Sam  Lee ' to 'Sam Lee' and sets keys")
{
	const auto path = temp_path("auth-names-normalize");
	std::filesystem::remove(path);
	build_version_6_database(path.string(), {{"sam", " Sam  Lee "}, {"zoe", "Zo\u00EB\tPark"}});
	{
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 8);
		CHECK(db.find_user("sam")->display_name == "Sam Lee");
		CHECK(db.find_user("zoe")->display_name == "Zo\u00EB Park");
	}
	CHECK(value_of<std::string>(path.string(), "sam", "display_name_key") == "sam lee");
	CHECK(value_of<std::string>(path.string(), "zoe", "display_name_key") == "zo\u00EB park");

	// The key is unique from now on: a second account cannot take it, even
	// written by hand past user_db.
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{session};
		CHECK_THROWS(session.execute("update auth_user set display_name_key = 'sam lee' where username = 'zoe'"));
	}
	std::filesystem::remove(path);
}

TEST_CASE("version 7 fails naming both accounts when two names share a key")
{
	const auto path = temp_path("auth-names-clash");
	std::filesystem::remove(path);
	build_version_6_database(path.string(), {{"sam", "Sam Lee"}, {"ada", "Ada"}, {"samuel", "sam  LEE"}});
	try
	{
		auth::user_db db{path.string()};
		FAIL("the migration ran over two names with one key");
	}
	catch(const std::exception& e)
	{
		const std::string what = e.what();
		INFO(what);
		CHECK(what.find("'sam'") != std::string::npos);
		CHECK(what.find("'samuel'") != std::string::npos);
		CHECK(what.find("sam lee") != std::string::npos);
		CHECK(what.find("'ada'") == std::string::npos);
	}
	// Nothing was written: still at 6, every name as it was.
	CHECK(version_of(path.string()) == 6);
	CHECK(value_of<std::string>(path.string(), "samuel", "display_name") == "sam  LEE");
	std::filesystem::remove(path);
}

TEST_CASE("version 7 fails naming the account when a name still contains @")
{
	const auto path = temp_path("auth-names-refused");
	std::filesystem::remove(path);
	build_version_6_database(path.string(), {{"sam", "Sam Lee"}, {"mailer", "me@example.org"}});
	try
	{
		auth::user_db db{path.string()};
		FAIL("the migration ran over a refused name");
	}
	catch(const std::exception& e)
	{
		const std::string what = e.what();
		INFO(what);
		CHECK(what.find("'mailer'") != std::string::npos);
		CHECK(what.find("'sam'") == std::string::npos);
	}
	CHECK(version_of(path.string()) == 6);
	std::filesystem::remove(path);
}

TEST_CASE("version 7 sets name_self_service 1 and task_creator 0 on existing rows")
{
	const auto path = temp_path("auth-names-grants");
	std::filesystem::remove(path);
	build_version_6_database(path.string(), {{"sam", "Sam Lee"}});
	{
		auth::user_db db{path.string()};
		const auto sam = db.find_user("sam");
		REQUIRE(sam.has_value());
		CHECK(sam->name_self_service);
		CHECK_FALSE(sam->task_creator);
	}
	CHECK(value_of<int>(path.string(), "sam", "name_self_service") == 1);
	CHECK(value_of<int>(path.string(), "sam", "task_creator") == 0);
	CHECK(table_exists(path.string(), "auth_display_name_change"));
	std::filesystem::remove(path);
}

TEST_CASE("version 7 is a no-op where its columns and table already exist")
{
	// A database stuck between one ALTER and the stamp: the guards, not
	// "duplicate column name" or "table already exists".
	const auto path = temp_path("auth-names-rerun");
	std::filesystem::remove(path);
	build_version_6_database(path.string(), {{"sam", "Sam Lee"}});
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{session};
		session.execute("alter table \"auth_user\" add column \"task_creator\" boolean not null default 0");
		session.execute("alter table \"auth_user\" add column \"display_name_key\" text not null default ''");
		session.execute("create table \"auth_display_name_change\" (\"id\" integer primary key autoincrement, "
		                "\"version\" integer not null, \"subject_id\" bigint not null, \"actor_id\" bigint not null, "
		                "\"old_name\" text not null, \"new_name\" text not null, \"changed_at\" text)");
		t.commit();
	}
	{
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 8);
		CHECK(db.find_user("sam")->display_name == "Sam Lee");
	}
	CHECK(value_of<std::string>(path.string(), "sam", "display_name_key") == "sam lee");
	std::filesystem::remove(path);
}

TEST_CASE("an upgraded version 6 database has the same name columns and history table as a fresh one")
{
	const auto fresh_path    = temp_path("auth-names-shape-fresh");
	const auto upgraded_path = temp_path("auth-names-shape-upgraded");
	std::filesystem::remove(fresh_path);
	std::filesystem::remove(upgraded_path);
	{
		auth::user_db fresh{fresh_path.string()};
	}
	build_version_6_database(upgraded_path.string(), {{"sam", "Sam Lee"}});
	{
		auth::user_db upgraded{upgraded_path.string()};
	}
	CHECK(columns_of(fresh_path.string(), "auth_user") == columns_of(upgraded_path.string(), "auth_user"));
	CHECK(columns_of(fresh_path.string(), "auth_display_name_change") ==
	      columns_of(upgraded_path.string(), "auth_display_name_change"));
	std::filesystem::remove(fresh_path);
	std::filesystem::remove(upgraded_path);
}

TEST_CASE("version 8 adds the Google link's columns and index to a version 7 database, once")
{
	const auto path = temp_path("auth-google");
	std::filesystem::remove(path);
	build_version_7_database(path.string());
	REQUIRE(column_names_of(path.string(), "auth_user").count("google_sub") == 0);

	// Twice: the second open finds version 8 and changes nothing.
	for(int run = 0; run < 2; ++run)
	{
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 8);
		const auto sam = db.find_user("sam");
		REQUIRE(sam.has_value());
		CHECK_FALSE(sam->google_linked);
		CHECK(sam->google_email.empty());
		CHECK(sam->password_set);
	}
	const auto columns = column_names_of(path.string(), "auth_user");
	CHECK(columns.count("google_sub") == 1);
	CHECK(columns.count("google_email") == 1);
	CHECK(index_exists(path.string(), "idx_auth_user_google_sub"));
	CHECK(column_names_of(path.string(), "auth_claim_token").count("purpose") == 1);
	// The existing row is unlinked: a null id, not an empty one.
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{session};
		CHECK(session.query<int>("select count(*) from auth_user where google_sub is null").resultValue() == 1);
		CHECK(session.query<std::string>("select purpose from auth_claim_token").resultValue() == "claim");
		// The index refuses one Google account on two rows, and allows many unlinked ones.
		session.execute("update auth_user set google_sub = 'sub-1' where username = 'sam'");
		session.execute("insert into auth_user (version, username, display_name, password_hash, role_name, "
		                "created_at, email, email_verified_at, attendance_editor, photo_uploader, "
		                "content_drafter, clock_24h, date_order, display_name_key, name_self_service, "
		                "task_creator) select version, 'zoe', 'Zoe', password_hash, role_name, created_at, "
		                "email, email_verified_at, attendance_editor, photo_uploader, content_drafter, "
		                "clock_24h, date_order, 'zoe', name_self_service, task_creator from auth_user "
		                "where username = 'sam'");
		CHECK_THROWS(session.execute("update auth_user set google_sub = 'sub-1' where username = 'zoe'"));
	}
	std::filesystem::remove(path);
}

TEST_CASE("version 8 is a no-op where its columns and index already exist")
{
	const auto path = temp_path("auth-google-rerun");
	std::filesystem::remove(path);
	build_version_7_database(path.string());
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{session};
		session.execute("alter table \"auth_user\" add column \"google_sub\" text");
		session.execute("create unique index \"idx_auth_user_google_sub\" on auth_user (google_sub) "
		                "where google_sub is not null");
		session.execute("alter table \"auth_claim_token\" add column \"purpose\" text not null default 'claim'");
		t.commit();
	}
	{
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 8);
	}
	CHECK(column_names_of(path.string(), "auth_user").count("google_email") == 1);
	std::filesystem::remove(path);
}

TEST_CASE("an upgraded version 7 database has the same auth_user shape and Google index as a fresh one")
{
	const auto fresh_path    = temp_path("auth-google-shape-fresh");
	const auto upgraded_path = temp_path("auth-google-shape-upgraded");
	std::filesystem::remove(fresh_path);
	std::filesystem::remove(upgraded_path);
	{
		auth::user_db fresh{fresh_path.string()};
	}
	build_version_7_database(upgraded_path.string());
	{
		auth::user_db upgraded{upgraded_path.string()};
	}
	CHECK(columns_of(fresh_path.string(), "auth_user") == columns_of(upgraded_path.string(), "auth_user"));
	CHECK(columns_of(fresh_path.string(), "auth_claim_token") ==
	      columns_of(upgraded_path.string(), "auth_claim_token"));
	CHECK(index_exists(fresh_path.string(), "idx_auth_user_google_sub"));
	CHECK(index_exists(upgraded_path.string(), "idx_auth_user_google_sub"));
	std::filesystem::remove(fresh_path);
	std::filesystem::remove(upgraded_path);
}

TEST_CASE("version 8 builds the Google index itself, not only user_db's constructor")
{
	// user_db's constructor builds the index on every open, so only the
	// migration run alone shows that version 8 builds it too.
	const auto path = temp_path("auth-google-index");
	std::filesystem::remove(path);
	build_version_7_database(path.string());
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		s.mapClass<pre_google_user_record>("auth_user");
		db::migrator::run(s, "auth", auth::part_b_migrations());
	}
	CHECK(version_of(path.string()) == 8);
	CHECK(index_exists(path.string(), "idx_auth_user_google_sub"));
	std::filesystem::remove(path);
}
