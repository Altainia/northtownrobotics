#include "auth/auth_migrations.hpp"

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WDateTime.h>

#include <memory>
#include <string>

namespace auth
{
	namespace
	{
		// Schema-generation only. This mirrors claim_token_record
		// (src/auth/claim_token.hpp) plus one extra text column, `address` —
		// the shape Task 3's real mapped struct will use to read and write
		// this table. Defining it here rather than hand-typing the CREATE
		// TABLE statement means the DDL this migration executes comes from
		// Wt::Dbo's own generator, exactly like tableCreationSql() would
		// produce for Task 3's struct, rather than hand-written SQL that
		// could silently diverge from it on some column's exact type.
		//
		// This struct is intentionally NOT the public record Task 3 will
		// add: it exists only inside this translation unit, to generate SQL
		// once, and is never mapped on a real session or used to read a row.
		struct verification_token_shape
		{
			std::string   token_hash;
			long long     user_id{0};
			std::string   address;
			Wt::WDateTime expires_at;

			template<class Action>
			void persist(Action& a)
			{
				Wt::Dbo::field(a, token_hash, "token_hash");
				Wt::Dbo::field(a, user_id, "user_id");
				Wt::Dbo::field(a, address, "address");
				Wt::Dbo::field(a, expires_at, "expires_at");
			}
		};

		// The CREATE TABLE statement Wt::Dbo would emit for
		// verification_token_shape, mapped as "auth_verification_token". The
		// throwaway session's in-memory connection exists only so Dbo knows
		// the dialect; it never touches the real file — same technique as
		// tasks::part_b_creation_sql() in src/tasks/task_db.cpp.
		std::string verification_token_creation_sql()
		{
			Wt::Dbo::Session scratch;
			scratch.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(":memory:"));
			scratch.mapClass<verification_token_shape>("auth_verification_token");
			return scratch.tableCreationSql();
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
		void apply_version_2(Wt::Dbo::Session& session)
		{
			// Existing rows get the empty string, which is what "no address"
			// means — see user_record's own comment. The verified timestamp
			// column is nullable with no default, which is what "not
			// verified" means.
			session.execute("alter table \"auth_user\" add column \"email\" text not null default ''");
			session.execute("alter table \"auth_user\" add column \"email_verified_at\" text");

			// A new table reaches an existing database ONLY through a
			// migration — createTables() runs on fresh databases only, and
			// Task 3 (which maps this table's real record) has not landed
			// yet. Leaving this table out here would make the feature work
			// on a fresh developer database and throw "no such table" on
			// northtown.db, the one database CLAUDE.md forbids deleting to
			// re-seed.
			session.execute(verification_token_creation_sql());
		}
	} // namespace

	void map_pending_tables(Wt::Dbo::Session& session)
	{
		session.mapClass<verification_token_shape>("auth_verification_token");
	}

	std::vector<db::migrator::migration> part_b_migrations()
	{
		return {
		  db::migrator::migration{
		    2,
		    "auth_user gains an optional, unverified-by-default email address; "
		    "auth gains its email-verification-token table",
		    &apply_version_2}};
	}
} // namespace auth
