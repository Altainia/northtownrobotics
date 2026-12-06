#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "db/migrator.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	// Every table AND index this connection holds, "type:name" -> creation
	// SQL, exactly as SQLite recorded it. Keying on type as well as name, and
	// dropping the `type = 'table'` filter, is what lets this catch an index
	// added to the migration but not the fresh path (or vice versa): keying
	// on name alone, two databases with the same 15 tables and differing
	// indexes would still compare equal. `sql is not null` excludes SQLite's
	// implicit per-table autoindexes, which have no DDL text to compare.
	std::map<std::string, std::string> schema_of(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		std::map<std::string, std::string> out;
		auto rows = s.query<std::tuple<std::string, std::string>>(
		               "select type || ':' || name, sql from sqlite_master where sql is not null "
		               "and name not like 'sqlite_%'")
		              .resultList();
		for(const auto& row: rows)
		{
			out[std::get<0>(row)] = std::get<1>(row);
		}
		t.commit();
		return out;
	}

	// Every column of `table` -- name, declared TYPE, and NOT NULL flag, as
	// SQLite reports them -- one row per set element. This, not schema_of's
	// raw CREATE TABLE text, is what an actual table-equality assertion
	// uses: SQLite splices ALTER TABLE ADD COLUMN's new column into a
	// table's stored SQL text verbatim, without the multi-line indentation
	// Wt::Dbo's own generator produces for a column present since CREATE
	// TABLE, so digest_at_minutes' raw SQL differs by formatting alone even
	// when the migration is correct. Worse, SQLite requires a NOT NULL
	// column added via ALTER TABLE to carry a DEFAULT so it can backfill
	// existing rows -- a constraint a brand-new table's CREATE TABLE has no
	// rows to justify and so does not carry the same way. Comparing raw SQL
	// text would fail a CORRECT migration on both counts. See
	// tests/test_auth_migration.cpp's columns_of(), which hit this exact
	// wall for auth_user's own first ALTER TABLE ADD COLUMN and set this
	// precedent, including leaving dflt_value out of the comparison for
	// the same reason.
	//
	// Type and nullability both stay IN the comparison, though: a
	// name-only comparison here would call `digest_at_minutes integer` and
	// `digest_at_minutes text` "the same table", which is exactly the
	// weakness auth's own columns_of() comment records catching a wrong
	// column type slip past.
	std::set<std::string> columns_of(const std::string& path, const std::string& table)
	{
		Wt::Dbo::Session     s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		std::set<std::string> out;
		// "notnull" is quoted as an identifier -- unquoted, SQLite parses it
		// as the NOTNULL keyword rather than this column's name.
		for(const auto& row: s.query<std::string>("select name || ' ' || type || ' ' || \"notnull\" "
		                                           "from pragma_table_info('" +
		                                           table + "')")
		                        .resultList())
		{
			out.insert(row);
		}
		t.commit();
		return out;
	}

	// Every table and index NAME on one side must exist on the other; each
	// index's raw DDL must match exactly (indexes are never touched by
	// ALTER TABLE, so schema_of's byte-for-byte text is stable for them and
	// worth comparing literally); each table's columns must match by
	// columns_of, which is immune to the ALTER-vs-CREATE formatting and
	// default-value noise described there.
	void require_same_schema(const std::string& a_path, const std::string& b_path)
	{
		const auto a = schema_of(a_path);
		const auto b = schema_of(b_path);

		REQUIRE(a.size() == b.size());
		for(const auto& [name, sql]: b)
		{
			INFO("object: " << name);
			REQUIRE(a.count(name) == 1);
			if(name.rfind("table:", 0) == 0)
			{
				const auto table = name.substr(std::string{"table:"}.size());
				CHECK(columns_of(a_path, table) == columns_of(b_path, table));
			}
			else
			{
				CHECK(a.at(name) == sql);
			}
		}
	}

	// Counts every top-level BEGIN/COMMIT pair Wt::Dbo actually issues on
	// this connection. Wt::Dbo::Transaction nesting means only the
	// OUTERMOST Transaction in a nest ever reaches startTransaction() /
	// commitTransaction() (Transaction::Impl::open()/commit(), gated on
	// transactionCount_ == 1) -- an inner Transaction's commit() just
	// decrements a counter and returns false. So this count is exactly the
	// number of independent SQLite transactions that hit the connection,
	// not the number of Wt::Dbo::Transaction objects constructed.
	class counting_sqlite3 final: public Wt::Dbo::backend::Sqlite3
	{
	public:
		using Wt::Dbo::backend::Sqlite3::Sqlite3;

		void commitTransaction() override
		{
			++commit_count;
			Wt::Dbo::backend::Sqlite3::commitTransaction();
		}

		int commit_count = 0;
	};

	// A database as it stood at the end of Part A: the seven Part A tables,
	// stamped at the baseline, and nothing else. This is production.
	void build_part_a_database(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<tasks::task_record>("task");
		s.mapClass<tasks::task_type_record>("task_type");
		s.mapClass<tasks::task_assignee_record>("task_assignee");
		s.mapClass<tasks::task_event_record>("task_event");
		s.mapClass<tasks::task_field_change_record>("task_field_change");
		s.mapClass<tasks::task_settings_record>("task_settings");
		s.mapClass<tasks::task_settings_event_record>("task_settings_event");
		// Exactly what Part A's task_db did: empty migration list, so a
		// fresh file is created and stamped at the baseline.
		db::migrator::run(s, "tasks", {});
	}

	// task_user_prefs as migration 2 actually left it, before Part D: three
	// columns, no digest_at_minutes. A frozen snapshot purely so its SQL can
	// be GENERATED the same way part_b_creation_sql() generates the real
	// thing, rather than hand-typed and liable to drift from whatever
	// Wt::Dbo actually emits.
	struct task_user_prefs_record_v2
	{
		long long user_id{0};
		bool      watch_on_assign{true};
		bool      watch_on_create{true};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, watch_on_assign, "watch_on_assign");
			Wt::Dbo::field(a, watch_on_create, "watch_on_create");
		}
	};

	// task_read_mark as versions 2 to 5 had it: the per-task watermark that
	// version 6 backfills from and drops. Frozen here because its record
	// left the code with version 6.
	struct task_read_mark_record_v5
	{
		long long     user_id{0};
		long long     task_id{0};
		Wt::WDateTime last_read_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, last_read_at, "last_read_at");
		}
	};

	// task_user_prefs as versions 3 and 4 left it: digest_at_minutes, and not
	// yet version 5's show_read_notifications.
	struct task_user_prefs_record_v4
	{
		long long user_id{0};
		bool      watch_on_assign{true};
		bool      watch_on_create{true};
		int       digest_at_minutes{-1};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, watch_on_assign, "watch_on_assign");
			Wt::Dbo::field(a, watch_on_create, "watch_on_create");
			Wt::Dbo::field(a, digest_at_minutes, "digest_at_minutes");
		}
	};

	// A database as it stood at the end of Part B, stamped at version 2 --
	// this is production's ACTUAL state before this task ships (see
	// CLAUDE.md: task tracking's Part A and Part B are both already
	// merged). Deliberately NOT built via build_part_a_database() plus the
	// real task_migrations(): migration 2's CREATE TABLE is GENERATED from
	// persist() as it stands right NOW, so if it built task_user_prefs from
	// the CURRENT (four-column) struct, this database would already have
	// digest_at_minutes before migration 3 ever ran, and a forgotten ALTER
	// TABLE in migration 3 would go completely unnoticed -- exactly the gap
	// this helper exists to close. Every other Part B table is unaffected
	// by this task, so those six are still built from the live structs.
	void build_version_2_database(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<tasks::task_record>("task");
		s.mapClass<tasks::task_type_record>("task_type");
		s.mapClass<tasks::task_assignee_record>("task_assignee");
		s.mapClass<tasks::task_event_record>("task_event");
		s.mapClass<tasks::task_field_change_record>("task_field_change");
		s.mapClass<tasks::task_settings_record>("task_settings");
		s.mapClass<tasks::task_settings_event_record>("task_settings_event");
		s.mapClass<tasks::task_comment_record>("task_comment");
		s.mapClass<tasks::task_comment_event_record>("task_comment_event");
		s.mapClass<task_read_mark_record_v5>("task_read_mark");
		s.mapClass<tasks::task_watch_record>("task_watch");
		s.mapClass<tasks::task_mention_record>("task_mention");
		s.mapClass<task_user_prefs_record_v2>("task_user_prefs");
		s.mapClass<tasks::task_attachment_record>("task_attachment");
		s.createTables();

		Wt::Dbo::Transaction t{s};
		s.execute("CREATE TABLE IF NOT EXISTS schema_version ("
		          "domain text primary key, version integer not null)");
		s.execute("INSERT INTO schema_version (domain, version) VALUES ('tasks', 2)");
		t.commit();
	}

	// A database as it stood before the notification work: version 4, with
	// task_blocker and digest_at_minutes, the watermark table, and no
	// task_notification. Populated with read marks, events, comments and a
	// mention, so version 6's backfill has the old unread set to reproduce.
	// Returns the ids the test checks against.
	struct version_4_ids
	{
		long long task{0};
		long long edited{0};          // after 99's mark, by 7
		long long mentioning{0};      // after the mark, names 99
		long long plain_comment{0};   // after the mark
		long long purged_event{0};    // after the mark, the purge's text format
		long long event_at_mark{0};   // exactly AT the mark: read, by the old `<=`
		long long comment_at_mark{0}; // likewise
	};

	Wt::WDateTime at(int secs)
	{
		return Wt::WDateTime{Wt::WDate{2026, 11, 1}, Wt::WTime{10, 0, 0}}.addSecs(secs);
	}

	version_4_ids build_version_4_database(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<tasks::task_record>("task");
		s.mapClass<tasks::task_type_record>("task_type");
		s.mapClass<tasks::task_assignee_record>("task_assignee");
		s.mapClass<tasks::task_event_record>("task_event");
		s.mapClass<tasks::task_field_change_record>("task_field_change");
		s.mapClass<tasks::task_settings_record>("task_settings");
		s.mapClass<tasks::task_settings_event_record>("task_settings_event");
		s.mapClass<tasks::task_comment_record>("task_comment");
		s.mapClass<tasks::task_comment_event_record>("task_comment_event");
		s.mapClass<task_read_mark_record_v5>("task_read_mark");
		s.mapClass<tasks::task_watch_record>("task_watch");
		s.mapClass<tasks::task_mention_record>("task_mention");
		s.mapClass<task_user_prefs_record_v4>("task_user_prefs");
		s.mapClass<tasks::task_attachment_record>("task_attachment");
		s.mapClass<tasks::task_blocker_record>("task_blocker");
		s.createTables();

		version_4_ids ids;
		Wt::Dbo::Transaction t{s};
		s.execute("CREATE TABLE IF NOT EXISTS schema_version ("
		          "domain text primary key, version integer not null)");
		s.execute("INSERT INTO schema_version (domain, version) VALUES ('tasks', 4)");

		auto task        = std::make_unique<tasks::task_record>();
		task->title      = "Chassis mount";
		task->status_name = "todo";
		task->created_at = at(0);
		auto added_task  = s.add(std::move(task));
		s.flush(); // an id only once written
		ids.task         = added_task.id();

		const auto event = [&](long long actor, const std::string& type, int secs) {
			auto e         = std::make_unique<tasks::task_event_record>();
			e->task_id     = ids.task;
			e->actor_id    = actor;
			e->event_type  = type;
			e->occurred_at = at(secs);
			auto added     = s.add(std::move(e));
			s.flush();
			return added.id();
		};
		const auto comment = [&](long long author, const std::string& body, int secs) {
			auto c        = std::make_unique<tasks::task_comment_record>();
			c->task_id    = ids.task;
			c->author_id  = author;
			c->body       = body;
			c->created_at = at(secs);
			auto added    = s.add(std::move(c));
			s.flush();
			return added.id();
		};
		const auto watch = [&](long long user, long long task_id, bool on) {
			auto w         = std::make_unique<tasks::task_watch_record>();
			w->user_id     = user;
			w->task_id     = task_id;
			w->is_watching = on;
			s.add(std::move(w));
		};
		const auto mark = [&](long long user, long long task_id, int secs) {
			auto m          = std::make_unique<task_read_mark_record_v5>();
			m->user_id      = user;
			m->task_id      = task_id;
			m->last_read_at = at(secs);
			s.add(std::move(m));
		};

		event(7, "created", 0);
		comment(7, "before the mark", 3);
		event(7, "edited", 5);
		// 99's mark is at +10: everything above is read, and so is anything
		// landing exactly on it (the old comparison was `<= since`).
		ids.event_at_mark   = event(7, "edited", 10);
		ids.comment_at_mark = comment(7, "on the mark", 10);
		ids.edited     = event(7, "edited", 20);
		ids.mentioning = comment(7, "@Alice Nguyen can you check", 25);
		event(99, "moved", 30);                // 99's own: never theirs to read
		comment(99, "my own note", 32);        // likewise
		ids.plain_comment = comment(7, "following up", 35);
		// The purge's own text form ("yyyy-MM-ddThh:mm:ss.zzz", actor 0), as
		// purge_assignments_on writes it.
		s.execute("insert into task_event (version, task_id, actor_id, event_type, occurred_at) "
		          "values (0, ?, 0, 'assignee_purged', ?)")
		  .bind(ids.task)
		  .bind(at(40).toString("yyyy-MM-ddThh:mm:ss.zzz").toUTF8());
		ids.purged_event = s.query<long long>("select last_insert_rowid()").resultValue();

		auto mention        = std::make_unique<tasks::task_mention_record>();
		mention->comment_id = ids.mentioning;
		mention->user_id    = 99;
		s.add(std::move(mention));

		watch(99, ids.task, true);
		mark(99, ids.task, 10);
		// A watch flipped back on: no mark, so nothing backfills (the flood
		// the old query produced, closed).
		watch(55, ids.task, true);
		// A mark on a task no longer watched: nothing.
		watch(88, ids.task, false);
		mark(88, ids.task, 1);
		// A watch and mark outliving their task: nothing.
		watch(66, ids.task + 100, true);
		mark(66, ids.task + 100, 1);
		t.commit();
		return ids;
	}

	long long table_count(const std::string& path, const std::string& name)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto n = s.query<long long>("select count(*) from sqlite_master where type = 'table' "
		                                  "and name = ?")
		                 .bind(name)
		                 .resultValue();
		t.commit();
		return n;
	}

	long long notification_rows(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto n = s.query<long long>("select count(*) from task_notification").resultValue();
		t.commit();
		return n;
	}
} // namespace

TEST_CASE("a Part A database gains Part B's tables", "[migration]")
{
	temp_db file{"tasks-migrate-upgrade"};
	build_part_a_database(file.path());

	REQUIRE(schema_of(file.path()).count("table:task_comment") == 0);

	// Opening a task_db must migrate it -- all the way to the domain's
	// current version, not just to Part B's.
	{
		tasks::task_db db{file.path()};
		CHECK(db.schema_version() == 7);
	}

	const auto after = schema_of(file.path());
	for(const auto* name: {"task_comment", "task_comment_event", "task_watch", "task_mention",
	                       "task_user_prefs", "task_attachment", "task_notification"})
	{
		INFO("missing table: " << name);
		CHECK(after.count(std::string{"table:"} + name) == 1);
	}
	// Version 6 retired the watermark; a version-1 jump never makes it.
	CHECK(after.count("table:task_read_mark") == 0);
}

TEST_CASE("a migrated database and a fresh one have identical schemas", "[migration]")
{
	// THE test in this task -- and, since Part D, the whole point of the
	// domain's migration discipline generally: production's northtown.db
	// is upgraded in place and must end up structurally identical to what a
	// fresh install would have produced. A column added to persist() but
	// forgotten in the migration passes every other test in this suite and
	// diverges only here. Opening task_db always runs every pending
	// migration, so both sides land on the domain's actual latest version
	// (6, as of retiring task_read_mark) rather than a number pinned in
	// this test.
	temp_db upgraded{"tasks-migrate-upgraded"};
	temp_db fresh{"tasks-migrate-fresh"};

	build_part_a_database(upgraded.path());
	{
		tasks::task_db db{upgraded.path()};
		REQUIRE(db.schema_version() == 7);
	}
	{
		tasks::task_db db{fresh.path()};
		REQUIRE(db.schema_version() == 7);
	}

	require_same_schema(upgraded.path(), fresh.path());
}

TEST_CASE("a database migrated from version 2 matches a freshly created one", "[migration]")
{
	// Isolates migration 3 the way the test above cannot: starting from a
	// Part A database exercises migrations 2 and 3 together, and migration
	// 2's table-creation SQL is generated from persist() as it stands NOW
	// -- so it would already include digest_at_minutes regardless of
	// whether migration 3's own ALTER TABLE was ever written, silently
	// hiding a forgotten one. Starting from version 2, production's actual
	// state, migration 3 is the ONLY thing standing between this database
	// and the fresh one's schema.
	temp_db upgraded{"tasks-migrate-v2-to-v3-upgraded"};
	temp_db fresh{"tasks-migrate-v2-to-v3-fresh"};

	build_version_2_database(upgraded.path());
	{
		tasks::task_db db{upgraded.path()};
		REQUIRE(db.schema_version() == 7);
	}
	{
		tasks::task_db db{fresh.path()};
		REQUIRE(db.schema_version() == 7);
	}

	require_same_schema(upgraded.path(), fresh.path());
}

TEST_CASE("the tasks domain is at version 7", "[migration]")
{
	temp_db file{"tasks-migrate-current-version"};
	tasks::task_db db{file.path()};
	CHECK(db.schema_version() == 7);
}

TEST_CASE("migrating twice is a no-op", "[migration]")
{
	temp_db file{"tasks-migrate-twice"};
	build_part_a_database(file.path());
	{
		tasks::task_db db{file.path()};
		REQUIRE(db.schema_version() == 7);
	}
	// Reopening must not attempt the CREATE TABLEs again — they would throw
	// "table already exists" and take the whole constructor with them.
	REQUIRE_NOTHROW([&] { tasks::task_db db{file.path()}; }());
}

TEST_CASE("a stamp stuck behind its already-created tables recovers instead of throwing", "[migration]")
{
	// Reproduces the state an interrupted migration used to leave behind:
	// db::migrator::run used to stamp schema_version in a transaction
	// SEPARATE from the one that created the migration's tables, so a crash
	// between the two commits left the tables fully present (that create
	// transaction is atomic on its own) but the stamp still at the OLD
	// version. The next start re-ran the migration's CREATE TABLE
	// statements against tables that already existed and threw out of
	// task_db's constructor -- forever, since nothing about that state is
	// self-healing without this fix.
	temp_db file{"tasks-migrate-stamp-behind"};
	build_part_a_database(file.path());
	{
		tasks::task_db db{file.path()};
		REQUIRE(db.schema_version() == 7);
	}

	// Force the database back into that state by hand: tables all present,
	// stamp rolled back to the pre-migration version.
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		Wt::Dbo::Transaction t{s};
		s.execute("UPDATE schema_version SET version = 1 WHERE domain = 'tasks'");
		t.commit();
	}

	// Reopening must recover -- not re-throw "table already exists" -- and
	// land back on the correct version.
	tasks::task_db db{file.path()};
	CHECK(db.schema_version() == 7);
}

TEST_CASE("a migration's delta and its version stamp commit as a single transaction", "[migration]")
{
	// The recovery test above exercises only the catch block: it passes
	// identically whether stamp() sits above or below t.commit() in the
	// try block, because both orderings recover from a stamp that was
	// ALREADY left behind. This test targets the ordering itself -- the
	// reason a crash can no longer produce that state going forward.
	//
	// counting_sqlite3 counts real, top-level SQLite commits. With
	// stamp() called while the migration's own Wt::Dbo::Transaction is
	// still open (the current, correct shape), stamp()'s Transaction
	// nests and its commit() is a no-op (see counting_sqlite3's
	// comment) -- so one migration delta produces exactly ONE top-level
	// commit covering both the delta's DDL and the version stamp. Move
	// stamp() back below t.commit() (the pre-fix shape) and it becomes a
	// SECOND, independent top-level transaction -- exactly the window
	// that let a crash leave tables present but the stamp behind.
	temp_db file{"tasks-migrate-atomic-commit"};

	auto  conn = std::make_unique<counting_sqlite3>(file.path());
	auto* raw  = conn.get();

	Wt::Dbo::Session s;
	s.setConnection(std::move(conn));

	// Stamp the domain at baseline by hand, bypassing db::migrator::run's
	// own brand-new-database path (createTables() + stamp), which would
	// fold its own commit(s) into the count below and obscure the one
	// this test cares about.
	{
		Wt::Dbo::Transaction t{s};
		s.execute("CREATE TABLE IF NOT EXISTS schema_version ("
		          "domain text primary key, version integer not null)");
		s.execute("INSERT INTO schema_version (domain, version) VALUES (?, ?)")
		  .bind(std::string{"probe"})
		  .bind(db::migrator::baseline_version);
		t.commit();
	}

	const int before = raw->commit_count;

	// One delta above baseline: a single CREATE TABLE, applied through
	// the real db::migrator::run() loop -- the same code path
	// build_part_a_database's migrations run through, just with a
	// throwaway table so this test does not depend on tasks:: at all.
	const auto migrations = std::vector<db::migrator::migration>{
	  db::migrator::sql_migration(db::migrator::baseline_version + 1, "probe delta",
	                               "CREATE TABLE probe_delta (id integer primary key)")};
	db::migrator::run(s, "probe", migrations);

	// Captured immediately after run() returns and before any other call
	// that would itself open and commit a transaction (current_version()
	// below does exactly that, twice) and pollute the count.
	const int after = raw->commit_count;

	REQUIRE(db::migrator::current_version(s, "probe") == db::migrator::baseline_version + 1);

	// ensure_version_table() and read_version() each open and commit
	// their own top-level transaction on every call to run() -- that is
	// constant regardless of the ordering under test. The one variable
	// quantity is the delta's own transaction: 1 if the stamp rides
	// inside it, 2 if the stamp is a separate commit after it.
	CHECK(after - before == 3);
}

TEST_CASE("a fresh database is stamped at tasks version 7", "[migration]")
{
	temp_db db{"task-migration-fresh-stamp"};
	tasks::task_db store{db.path()};
	REQUIRE(store.schema_version() == 7);
}

TEST_CASE("the task_blocker table exists on a fresh database", "[migration]")
{
	temp_db db{"task-migration-blocker-fresh"};
	{
		tasks::task_db store{db.path()};
	}
	// bigint, not integer: Wt::Dbo maps a `long long` field to SQL BIGINT
	// regardless of SQLite's untyped storage, the same as task_id/user_id
	// do on task_assignee. NOT NULL (the trailing 1) is the default for any
	// field not wrapped in Wt::Dbo's nullable machinery -- neither column
	// here is.
	const auto columns = columns_of(db.path(), "task_blocker");
	REQUIRE(columns.count("blocked_task_id bigint 1") == 1);
	REQUIRE(columns.count("blocker_task_id bigint 1") == 1);
}

// The guard CLAUDE.md requires: a second construction re-runs nothing, and a
// third that re-applied the CREATE TABLE would throw out of the constructor.
TEST_CASE("the tasks migration list is idempotent across reopens", "[migration]")
{
	temp_db db{"task-migration-reopens"};
	{
		tasks::task_db first{db.path()};
		REQUIRE(first.schema_version() == 7);
	}
	{
		tasks::task_db second{db.path()};
		REQUIRE(second.schema_version() == 7);
	}
	{
		tasks::task_db third{db.path()};
		REQUIRE(third.schema_version() == 7);
	}
	// FOUR, not three: Wt::Dbo gives every mapped class a surrogate "id" and
	// a "version" column of its own, as `select sql from sqlite_master where
	// name = 'task_assignee'` shows for the join table this one is modelled
	// on. A third-and-final construction re-running the CREATE TABLE would
	// throw out of the constructor rather than change this number, which is
	// why the three reopens above are the actual assertion.
	REQUIRE(columns_of(db.path(), "task_blocker").size() == 4);
}

// The real upgrade path: a database stamped at version 1 with only Part A's
// tables takes every delta in one run, so no version's CREATE TABLE or ADD
// COLUMN may collide with anything an earlier one did.
TEST_CASE("a version-1 database upgrades all the way to 7", "[migration]")
{
	temp_db db{"task-migration-v1-to-current"};
	build_part_a_database(db.path()); // existing helper in this file
	{
		tasks::task_db store{db.path()};
		REQUIRE(store.schema_version() == 7);
	}
	REQUIRE(columns_of(db.path(), "task_blocker").count("blocker_task_id bigint 1") == 1);
}

// Version 5: the stored notification. The table is generated from its record
// (guarded on sqlite_master) and the preference column is an ALTER TABLE
// (guarded on pragma_table_info, because version 2's generated SQL already
// carries it on a version-1 jump). Checked on all three starting points the
// real upgrade path meets: fresh, version 2 (production's shape before
// Part D), and version 1.
TEST_CASE("the task_notification table and show_read_notifications exist on fresh and upgraded databases",
          "[migration]")
{
	temp_db db{"task-migration-v5"};

	SECTION("fresh")
	{
		tasks::task_db store{db.path()};
	}
	SECTION("from version 2")
	{
		build_version_2_database(db.path());
		tasks::task_db store{db.path()};
	}
	SECTION("from version 1")
	{
		build_part_a_database(db.path());
		tasks::task_db store{db.path()};
	}

	const auto columns = columns_of(db.path(), "task_notification");
	CHECK(columns.count("user_id bigint 1") == 1);
	CHECK(columns.count("task_id bigint 1") == 1);
	CHECK(columns.count("actor_id bigint 1") == 1);
	CHECK(columns.count("kind text 1") == 1);
	CHECK(columns.count("event_id bigint 1") == 1);
	CHECK(columns.count("comment_id bigint 1") == 1);
	CHECK(columns.count("created_at text 0") == 1);
	CHECK(columns.count("read_at text 0") == 1);
	CHECK(columns_of(db.path(), "task_user_prefs").count("show_read_notifications boolean 1") == 1);

	// Reopening runs nothing again: a second CREATE TABLE or ADD COLUMN
	// would throw out of the constructor.
	tasks::task_db again{db.path()};
	CHECK(again.schema_version() == 7);
}

TEST_CASE("version 6 backfills exactly the old unread set", "[migration]")
{
	temp_db    file{"task-migration-v6-backfill"};
	const auto ids = build_version_4_database(file.path());
	REQUIRE(table_count(file.path(), "task_read_mark") == 1);

	{
		tasks::task_db db{file.path()};
		REQUIRE(db.schema_version() == 7);

		// What the watermark's unread_for listed for 99: everything after
		// the mark at +10 that 99 did not do, newest first, "mentioned"
		// where the comment named them.
		const auto rows = db.unread_for(99, 0);
		REQUIRE(rows.size() == 4);
		CHECK(rows[0].kind == "assignee_purged");
		CHECK(rows[0].actor_id == 0);
		CHECK(rows[0].occurred_at == at(40));
		CHECK(rows[1].kind == "commented");
		CHECK(rows[1].occurred_at == at(35));
		CHECK(rows[2].kind == "mentioned");
		CHECK(rows[2].occurred_at == at(25));
		CHECK(rows[3].kind == "edited");
		CHECK(rows[3].actor_id == 7);
		CHECK(rows[3].occurred_at == at(20));
		for(const auto& row: rows)
		{
			CHECK(row.task_id == ids.task);
			CHECK(row.task_title == "Chassis mount");
		}
		// Row ids keep that order.
		CHECK(rows[0].id > rows[1].id);
		CHECK(rows[1].id > rows[2].id);
		CHECK(rows[2].id > rows[3].id);

		// The unmarked flip, the unwatched mark and the vanished task:
		// nothing. History behind a mark is not made into read rows.
		CHECK(db.notifications_for(55, true, 0, 0).empty());
		CHECK(db.notifications_for(88, true, 0, 0).empty());
		CHECK(db.notifications_for(66, true, 0, 0).empty());
		CHECK(db.notifications_for(99, true, 0, 0).size() == 4);
	}

	// Each row names its source.
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		Wt::Dbo::Transaction t{s};
		const auto sources = s.query<std::tuple<long long, long long>>(
		                        "select event_id, comment_id from task_notification order by id")
		                       .resultList();
		const std::vector<std::tuple<long long, long long>> got{sources.begin(), sources.end()};
		const std::vector<std::tuple<long long, long long>> want{
		  {ids.edited, 0}, {0, ids.mentioning}, {0, ids.plain_comment}, {ids.purged_event, 0}};
		CHECK(got == want);
		// The boundary on its own: nothing exactly at the mark came back.
		for(const auto& [event_id, comment_id]: got)
		{
			CHECK(event_id != ids.event_at_mark);
			CHECK(comment_id != ids.comment_at_mark);
		}
		t.commit();
	}

	CHECK(table_count(file.path(), "task_read_mark") == 0);
	const auto backfilled = notification_rows(file.path());

	// Reopening changes nothing: the guard finds no table to read.
	{
		tasks::task_db again{file.path()};
		CHECK(again.schema_version() == 7);
	}
	CHECK(notification_rows(file.path()) == backfilled);
}

TEST_CASE("a failure inside version 6 rolls it back whole, and a reopen completes it", "[migration]")
{
	temp_db    file{"task-migration-v6-failure"};
	temp_db    donor{"task-migration-v6-failure-donor"};
	const auto ids = build_version_4_database(file.path());
	REQUIRE(ids.task > 0);
	const auto marks_before = [&] {
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		Wt::Dbo::Transaction t{s};
		const auto n = s.query<long long>("select count(*) from task_read_mark").resultValue();
		t.commit();
		return n;
	}();
	REQUIRE(marks_before > 0);

	// The table version 5 would create, taken from a fresh database's own
	// DDL so that version 5 (which skips an existing table) leaves it be and
	// the trigger below can stand on it before version 6 runs.
	std::string table_sql;
	{
		tasks::task_db fresh{donor.path()};
	}
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(donor.path()));
		Wt::Dbo::Transaction t{s};
		table_sql = s.query<std::string>("select sql from sqlite_master where type = 'table' "
		                                 "and name = 'task_notification'")
		              .resultValue();
		t.commit();
	}
	REQUIRE_FALSE(table_sql.empty());
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		Wt::Dbo::Transaction t{s};
		s.execute(table_sql);
		s.execute("create trigger fail_backfill before insert on task_notification begin "
		          "select raise(abort, 'injected failure'); end");
		t.commit();
	}

	// Version 5 commits; version 6 throws out of the constructor.
	REQUIRE_THROWS(tasks::task_db{file.path()});

	CHECK(table_count(file.path(), "task_read_mark") == 1);
	CHECK(notification_rows(file.path()) == 0);
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		Wt::Dbo::Transaction t{s};
		CHECK(s.query<long long>("select count(*) from task_read_mark").resultValue() == marks_before);
		CHECK(s.query<int>("select version from schema_version where domain = 'tasks'").resultValue() == 5);
		t.commit();
	}

	// The cause fixed, a restart finishes the job with the backfill.
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		Wt::Dbo::Transaction t{s};
		s.execute("drop trigger fail_backfill");
		t.commit();
	}
	{
		tasks::task_db db{file.path()};
		CHECK(db.schema_version() == 7);
		CHECK(db.notifications_for(99, true, 0, 0).size() == 4);
	}
	CHECK(table_count(file.path(), "task_read_mark") == 0);
	CHECK(notification_rows(file.path()) > 0);
}

TEST_CASE("a database migrated from version 4 matches a freshly created one", "[migration]")
{
	temp_db upgraded{"task-migration-v4-to-v6-upgraded"};
	temp_db fresh{"task-migration-v4-to-v6-fresh"};

	build_version_4_database(upgraded.path());
	{
		tasks::task_db db{upgraded.path()};
		REQUIRE(db.schema_version() == 7);
	}
	{
		tasks::task_db db{fresh.path()};
		REQUIRE(db.schema_version() == 7);
	}

	require_same_schema(upgraded.path(), fresh.path());
}

TEST_CASE("version 7 adds the board's attachment limit, at 40 MB for an existing row", "[migration]")
{
	// A version-6 database: today's tables, with task_settings as it stood
	// before the limit, holding a row a coach saved. Built from a fresh one
	// so that version 7's ALTER TABLE is the only thing between it and the
	// fresh schema (every other builder here generates task_settings from
	// today's persist(), column included -- which is why the migration is
	// guarded on pragma_table_info).
	temp_db upgraded{"tasks-migrate-v6-to-v7-upgraded"};
	temp_db fresh{"tasks-migrate-v6-to-v7-fresh"};
	{
		tasks::task_db db{upgraded.path()};
	}
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(upgraded.path()));
		Wt::Dbo::Transaction t{s};
		s.execute("alter table \"task_settings\" drop column \"max_attachment_mb\"");
		s.execute("insert into task_settings (version, allow_member_move_columns, allow_self_assign_unassigned, "
		          "allow_self_assign_assigned, allow_abandon, allow_member_edit_details) values (0, 0, 1, 1, 1, 1)");
		s.execute("update schema_version set version = 6 where domain = 'tasks'");
		t.commit();
	}
	{
		tasks::task_db db{upgraded.path()};
		REQUIRE(db.schema_version() == 7);
		const auto settings = db.settings();
		CHECK(settings.max_attachment_mb == 40);
		CHECK_FALSE(settings.allow_member_move_columns);
	}
	{
		tasks::task_db db{fresh.path()};
		REQUIRE(db.schema_version() == 7);
		CHECK(db.settings().max_attachment_mb == 40);
	}
	require_same_schema(upgraded.path(), fresh.path());
}
