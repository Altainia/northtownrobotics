#include "auth/auth_migrations.hpp"

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <cstddef>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

#include "auth/display_name_change.hpp"
#include "auth/display_name_rules.hpp"
#include "auth/verification_token.hpp"

namespace auth
{
	namespace
	{
		// The CREATE TABLE statement(s) Wt::Dbo emits for a record, such as
		// verification_token_record mapped as "auth_verification_token".
		// The throwaway session's in-memory connection exists only so Dbo
		// knows the dialect; it never touches the real file — same
		// technique as tasks::part_b_creation_sql() in
		// src/tasks/task_db.cpp. Generating this from the REAL record (the
		// one user_db.cpp also maps) rather than a private mirror struct is
		// what keeps the migration's DDL and a fresh database's
		// createTables() output identical by construction: both come from
		// mapping the exact same type.
		//
		// A template since version 7 generates auth_display_name_change's
		// the same way.
		template<class Record>
		std::string creation_sql(const char* table)
		{
			Wt::Dbo::Session scratch;
			scratch.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(":memory:"));
			scratch.mapClass<Record>(table);
			return scratch.tableCreationSql();
		}

		// tableCreationSql() can return more than one statement (a table
		// plus its relations' indexes/tables), separated by ";\n", and
		// Session::execute() accepts exactly one. auth_verification_token
		// has no relations today, so this migration would work without
		// splitting — but src/tasks/task_db.cpp's part_b_creation_sql()
		// already hit this exact trap once relations entered the picture,
		// and its comment is explicit about why: the moment a mapped
		// struct gains a belongsTo, createRelations() emits a second
		// statement that a single execute() call would silently drop, on
		// the upgrade path only (a fresh database still gets it correctly,
		// from createTables() itself) — the path that matters, since it is
		// the one northtown.db takes. Matching that precedent here rather
		// than relying on "no relations today" staying true.
		void execute_statements(Wt::Dbo::Session& session, const std::string& sql)
		{
			std::size_t start = 0;
			while(start < sql.size())
			{
				const auto end  = sql.find(";\n", start);
				const auto stmt = sql.substr(start, end == std::string::npos ? end : end - start);
				if(stmt.find_first_not_of(" \t\r\n") != std::string::npos)
				{
					session.execute(stmt);
				}
				if(end == std::string::npos)
				{
					break;
				}
				start = end + 2;
			}
		}

		// One version for one logical change. The brief that seeded this
		// task showed two `alter table` statements both numbered version 2,
		// which db::migrator (src/db/migrator.hpp) refuses outright:
		// versions must be strictly increasing. Splitting them into versions
		// 2 and 3 was the other option on offer; this uses a single
		// migration at version 2 whose apply() runs every statement instead
		// — "auth_user gains email support" is one change, not two, and a
		// reader of schema_version should not have to know it took two
		// ALTER statements to get there.
		//
		// Note for anyone tracing db::migrator's "already exists" recovery
		// path (src/db/migrator.cpp): it can never fire for this migration.
		// That recovery matches SQLite's "... already exists" error, which
		// CREATE TABLE and CREATE INDEX raise; a duplicate `alter table ...
		// add column` instead raises "duplicate column name: email", a
		// different string, so a database stuck mid-migration on the ALTER
		// statements would rethrow rather than recover. Nothing to do about
		// that here — just don't expect the recovery test's scenario to
		// apply to this migration.
		void apply_version_2(Wt::Dbo::Session& session)
		{
			// Existing rows get the empty string, which is what "no address"
			// means — see user_record's own comment. The verified timestamp
			// column is nullable with no default, which is what "not
			// verified" means.
			session.execute("alter table \"auth_user\" add column \"email\" text not null default ''");
			session.execute("alter table \"auth_user\" add column \"email_verified_at\" text");

			// A new table reaches an existing database ONLY through a
			// migration — createTables() runs on fresh databases only.
			// Leaving this out here would make the feature work on a fresh
			// developer database (which gets it from createTables(), since
			// user_db.cpp maps verification_token_record) and throw "no
			// such table" on northtown.db, the one database CLAUDE.md
			// forbids deleting to re-seed.
			execute_statements(session, creation_sql<verification_token_record>("auth_verification_token"));
		}

		// auth_user gains the edit_attendance grant (attendance spec §1).
		//
		// Guarded on pragma_table_info, as CLAUDE.md requires of a new
		// column. Version 2 does not generate auth_user's DDL from persist(),
		// so it cannot collide with this today; the guard is what keeps this
		// migration safe to re-run if that ever changes, or if a database
		// stuck between the ALTER and the stamp is reopened — a duplicate ADD
		// COLUMN raises "duplicate column name", which db::migrator's
		// "already exists" recovery does not catch.
		void apply_version_3(Wt::Dbo::Session& session)
		{
			const auto already =
			  session
			    .query<int>("select count(*) from pragma_table_info('auth_user') where name = 'attendance_editor'")
			    .resultValue();
			if(already == 0)
			{
				// Every existing account starts without the grant.
				session.execute(
				  "alter table \"auth_user\" add column \"attendance_editor\" boolean not null default 0");
			}
		}

		// auth_user gains the Dates and times setting (attendance display
		// spec, "The setting"). Two columns, each guarded on
		// pragma_table_info exactly as version 3's is, and for the same
		// reasons: a re-run, or a database stuck between one ALTER and the
		// stamp, must not raise "duplicate column name".
		void apply_version_4(Wt::Dbo::Session& session)
		{
			const auto has_column = [&session](const char* name) {
				return session
				         .query<int>("select count(*) from pragma_table_info('auth_user') where name = ?")
				         .bind(std::string{name})
				         .resultValue() != 0;
			};
			// Every existing account starts on the defaults: the 12-hour clock
			// and the browser's date order.
			if(!has_column("clock_24h"))
			{
				session.execute("alter table \"auth_user\" add column \"clock_24h\" integer not null default 0");
			}
			if(!has_column("date_order"))
			{
				session.execute(
				  "alter table \"auth_user\" add column \"date_order\" text not null default 'browser'");
			}
		}

		// auth_session_token gains the browser id (change-password spec,
		// addendum: one sign-in per browser). Guarded on pragma_table_info
		// as versions 3 and 4 are, for the same reasons. Every existing row
		// gets the empty id, which matches nothing: a password change keeps
		// it only by hash, and a Sign out ends it only by hash.
		void apply_version_5(Wt::Dbo::Session& session)
		{
			const auto already =
			  session
			    .query<int>("select count(*) from pragma_table_info('auth_session_token') where name = 'browser_id'")
			    .resultValue();
			if(already == 0)
			{
				session.execute(
				  "alter table \"auth_session_token\" add column \"browser_id\" text not null default ''");
			}
		}

		// auth_user gains the upload_photos and draft_content grants (drafts
		// spec §1). Two columns, each guarded on pragma_table_info exactly as
		// versions 3 and 4 are, for the same reasons: a re-run, or a database
		// stuck between one ALTER and the stamp, must not raise "duplicate
		// column name". Every existing account starts without either.
		void apply_version_6(Wt::Dbo::Session& session)
		{
			const auto has_column = [&session](const char* name) {
				return session
				         .query<int>("select count(*) from pragma_table_info('auth_user') where name = ?")
				         .bind(std::string{name})
				         .resultValue() != 0;
			};
			if(!has_column("photo_uploader"))
			{
				session.execute(
				  "alter table \"auth_user\" add column \"photo_uploader\" boolean not null default 0");
			}
			if(!has_column("content_drafter"))
			{
				session.execute(
				  "alter table \"auth_user\" add column \"content_drafter\" boolean not null default 0");
			}
		}

		// auth_user gains the display name key and the two name and task
		// grants, and auth gains the name history (accounts names and task
		// grant spec). Each column is guarded on pragma_table_info and the
		// table on sqlite_master, so a re-run, or a database stuck between one
		// statement and the stamp, raises neither "duplicate column name" nor
		// "already exists".
		//
		// Every stored name is then normalized in place and given its key,
		// before the unique index is built over the keys. A name still refused
		// after normalizing, or two names with one key, fails the migration
		// loudly, naming every account involved: it never renames anyone, and
		// the whole version rolls back, leaving the database at 6 for an
		// operator to fix by hand.
		void apply_version_7(Wt::Dbo::Session& session)
		{
			const auto has_column = [&session](const char* name) {
				return session
				         .query<int>("select count(*) from pragma_table_info('auth_user') where name = ?")
				         .bind(std::string{name})
				         .resultValue() != 0;
			};
			if(!has_column("display_name_key"))
			{
				session.execute("alter table \"auth_user\" add column \"display_name_key\" text not null default ''");
			}
			// Every existing account may change its own name, and none may
			// create tasks without manage_tasks.
			if(!has_column("name_self_service"))
			{
				session.execute(
				  "alter table \"auth_user\" add column \"name_self_service\" boolean not null default 1");
			}
			if(!has_column("task_creator"))
			{
				session.execute("alter table \"auth_user\" add column \"task_creator\" boolean not null default 0");
			}
			const auto has_history =
			  session
			    .query<int>("select count(*) from sqlite_master where type = 'table' and name = 'auth_display_name_change'")
			    .resultValue() != 0;
			if(!has_history)
			{
				execute_statements(session, creation_sql<display_name_change_record>("auth_display_name_change"));
			}

			struct stored
			{
				long long   id{0};
				std::string username;
				std::string name;
				std::string key;
			};
			std::vector<stored> rows;
			for(const auto& [id, username, name]:
			    session.query<std::tuple<long long, std::string, std::string>>(
			             "select id, username, display_name from auth_user order by id")
			      .resultList())
			{
				const auto normalized = normalize_display_name(name);
				rows.push_back(stored{id, username, normalized, display_name_key(normalized)});
			}

			std::vector<std::string>                        problems;
			std::map<std::string, std::vector<std::string>> by_key;
			for(const auto& row: rows)
			{
				if(const auto refusal = display_name_refusal(row.name))
				{
					problems.push_back("account '" + row.username + "' (id " + std::to_string(row.id) + "): " +
					                   *refusal);
				}
				else
				{
					by_key[row.key].push_back(row.username);
				}
			}
			for(const auto& [key, usernames]: by_key)
			{
				if(usernames.size() > 1)
				{
					std::string named;
					for(const auto& username: usernames)
					{
						named += (named.empty() ? "'" : ", '") + username + "'";
					}
					problems.push_back("accounts " + named + " share the display name key '" + key + "'");
				}
			}
			if(!problems.empty())
			{
				std::string message =
				  "auth migration 7 (display name rules) refused; rename these accounts by hand and restart:";
				for(const auto& problem: problems)
				{
					message += "\n  " + problem;
				}
				throw std::runtime_error{message};
			}

			for(const auto& row: rows)
			{
				session.execute("update auth_user set display_name = ?, display_name_key = ? where id = ?")
				  .bind(row.name)
				  .bind(row.key)
				  .bind(row.id);
			}
			session.execute(std::string{"create unique index if not exists "} + display_name_key_index +
			                " on auth_user (display_name_key)");
		}

		// auth_user gains the Google link, and auth_claim_token a purpose
		// (spec 2026-12-08-google-sign-in).
		// Each column guarded on pragma_table_info and the index on
		// sqlite_master, as version 7's are, so a re-run or a database stuck
		// between one statement and the stamp raises neither "duplicate
		// column name" nor "already exists". Every existing account starts
		// unlinked: google_sub NULL (never ''), google_email empty.
		void apply_version_8(Wt::Dbo::Session& session)
		{
			const auto has_column = [&session](const char* name) {
				return session
				         .query<int>("select count(*) from pragma_table_info('auth_user') where name = ?")
				         .bind(std::string{name})
				         .resultValue() != 0;
			};
			if(!has_column("google_sub"))
			{
				session.execute("alter table \"auth_user\" add column \"google_sub\" text");
			}
			if(!has_column("google_email"))
			{
				session.execute("alter table \"auth_user\" add column \"google_email\" text not null default ''");
			}
			const auto has_index =
			  session.query<int>("select count(*) from sqlite_master where type = 'index' and name = ?")
			    .bind(std::string{google_sub_index})
			    .resultValue() != 0;
			if(!has_index)
			{
				session.execute(google_sub_index_sql);
			}
			// Every link already minted was a claim or a reset, and nothing
			// told them apart; a claim is the one that changed nothing new.
			const auto has_purpose =
			  session.query<int>("select count(*) from pragma_table_info('auth_claim_token') where name = 'purpose'")
			    .resultValue() != 0;
			if(!has_purpose)
			{
				session.execute(
				  "alter table \"auth_claim_token\" add column \"purpose\" text not null default 'claim'");
			}
		}
	} // namespace

	std::vector<db::migrator::migration> part_b_migrations()
	{
		return {
		  db::migrator::migration{
		    2,
		    "auth_user gains an optional, unverified-by-default email address; "
		    "auth gains its email-verification-token table",
		    &apply_version_2},
		  db::migrator::migration{3, "auth_user gains the per-person edit_attendance grant", &apply_version_3},
		  db::migrator::migration{4, "auth_user gains date and time display preferences", &apply_version_4},
		  db::migrator::migration{5, "auth_session_token gains the browser id", &apply_version_5},
		  db::migrator::migration{6, "auth_user gains the per-person upload_photos and draft_content grants",
		                          &apply_version_6},
		  db::migrator::migration{7,
		                          "auth_user gains the display name key and the change_own_name and create_tasks "
		                          "grants; auth gains the name history",
		                          &apply_version_7},
		  db::migrator::migration{8, "auth_user gains the Google link; auth_claim_token gains its purpose",
		                          &apply_version_8}};
	}
} // namespace auth
