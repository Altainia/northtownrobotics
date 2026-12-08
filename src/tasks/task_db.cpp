#include "task_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <algorithm>
#include <ranges>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

#include "db/immediate_transaction.hpp"
#include "db/migrator.hpp"
#include "db/open.hpp"

#include "text.hpp"

namespace tasks
{
	namespace
	{
		// The first real migration in this codebase. Every domain before
		// Part B ran with an empty list, which works only while a domain's
		// tables are all created at once on a database that has never been
		// stamped.
		//
		// Production's northtown.db is stamped at version 1 and holds Part
		// A's seven tables, so migrator::run SKIPS createTables() entirely
		// for it and applies deltas above 1 — these. Without this list the
		// seven Part B tables exist on a fresh developer database and on no
		// deployed one.
		//
		// No indexes here: createTables() would not create them on a fresh
		// database while this would on an upgraded one, which is precisely
		// the divergence test_task_migration.cpp's schema-equality test
		// exists to forbid. That reason dissolves once an index lives
		// OUTSIDE the migration instead — see the CREATE INDEX block at the
		// end of task_db's constructor, which every database (fresh or
		// upgraded) runs the same way.
		// The SQL is GENERATED, not written. A throwaway session mapping
		// only the new classes is asked for its creation SQL, and that
		// string is executed on the real connection — so an upgraded
		// database and a fresh one (which gets these tables from
		// createTables()) come from the same generator and cannot disagree.
		// Six now, of Part B's seven: task_read_mark went with version 6,
		// and a version-1 jump no longer creates it only for version 6 to
		// drop it.
		//
		// The throwaway session's in-memory connection exists only so Dbo
		// knows the dialect; it never touches the real file.
		//
		// This is safe only because every Part B record uses plain scalar
		// fields rather than Wt::Dbo::ptr/belongsTo, so Dbo emits no foreign
		// key constraints referencing tables this session has not mapped. A
		// future record using belongsTo breaks that assumption.
		std::string part_b_creation_sql()
		{
			Wt::Dbo::Session scratch;
			scratch.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(":memory:"));
			scratch.mapClass<task_comment_record>("task_comment");
			scratch.mapClass<task_comment_event_record>("task_comment_event");
			scratch.mapClass<task_watch_record>("task_watch");
			scratch.mapClass<task_mention_record>("task_mention");
			scratch.mapClass<task_user_prefs_record>("task_user_prefs");
			scratch.mapClass<task_attachment_record>("task_attachment");
			return scratch.tableCreationSql();
		}

		// Version 4's table, generated the same way version 2's tables are and
		// for the same reason: an upgraded database and a fresh one (which
		// gets this from createTables()) come from one generator and cannot
		// disagree. One class, so one CREATE TABLE and no splitting loop.
		std::string blocker_creation_sql()
		{
			Wt::Dbo::Session scratch;
			scratch.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(":memory:"));
			scratch.mapClass<task_blocker_record>("task_blocker");
			return scratch.tableCreationSql();
		}

		// Version 5's table, generated exactly as blocker_creation_sql() is
		// and for the same reason. Never added to part_b_creation_sql():
		// version 2's SQL would then create it on a version-1 jump, ahead of
		// version 5's own guard.
		std::string notification_creation_sql()
		{
			Wt::Dbo::Session scratch;
			scratch.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(":memory:"));
			scratch.mapClass<task_notification_record>("task_notification");
			return scratch.tableCreationSql();
		}

		// blocker_is_satisfied for the three sites in this file that hold a
		// task_record rather than an entry struct.
		//
		// status_from_string returns nullopt for a status this build cannot
		// parse, and value_or(todo) makes that "not done" — which is what
		// every one of these sites already did, since `optional<status> ==
		// status::done` is false for nullopt. An unparseable blocker
		// therefore still counts as standing in the way, the safe direction:
		// the alternative silently unblocks work on the strength of a value
		// nobody can read.
		bool satisfies_blocker(const task_record& row)
		{
			return blocker_is_satisfied(row.is_archived,
			                            status_from_string(row.status_name).value_or(status::todo));
		}

		// Version 6: today's unread set, as the per-task watermark computed
		// it, becomes task_notification rows, and the watermark goes.
		//
		// Guarded on the table existing (sqlite_master), and the drop is in
		// the same transaction as the backfill, so a second run finds
		// nothing to do. A database that never had task_read_mark -- a
		// version-1 jump, whose version 2 no longer generates it -- backfills
		// nothing.
		//
		// Only a live watch WITH a mark backfills: every event and comment
		// on its task after the mark, not the watcher's own, "mentioned"
		// where the comment named them. A watch with no mark (one flipped
		// back on) is the backlog flood this design closes, and history
		// behind a mark is not reconstructed as read rows.
		//
		// By raw SQL, since task_read_mark_record is gone. The times are
		// read as Wt::WDateTime, so Dbo's backend parses them in C++ -- the
		// purge writes occurred_at as "yyyy-MM-ddThh:mm:ss.zzz", Dbo writes
		// its own form, and the backend reads both -- and the comparison is
		// the old code's own `<=` on those values, never text in SQL.
		void retire_read_marks(Wt::Dbo::Session& session)
		{
			const auto exists =
			  session
			    .query<int>("select count(*) from sqlite_master where type = 'table' "
			                "and name = 'task_read_mark'")
			    .resultValue();
			if(exists == 0)
			{
				return;
			}

			struct backfilled
			{
				Wt::WDateTime at;
				long long     source_id{0};
				long long     user_id{0};
				long long     task_id{0};
				long long     actor_id{0};
				std::string   kind;
				long long     event_id{0};
				long long     comment_id{0};
			};
			std::vector<backfilled> rows;
			// The unique index is created after the migrations run, so on an
			// upgrade it does not exist yet: insert-or-ignore alone would not
			// stop a duplicate here.
			std::set<std::tuple<long long, long long, long long, std::string>> seen;
			const auto add = [&](backfilled row) {
				if(seen.emplace(row.user_id, row.event_id, row.comment_id, row.kind).second)
				{
					rows.push_back(std::move(row));
				}
			};

			// The watches the old unread_for scanned (is_watching true, the
			// task still there), narrowed to those holding a mark.
			const auto marked =
			  session
			    .query<std::tuple<long long, long long, Wt::WDateTime>>(
			      "select w.user_id, w.task_id, m.last_read_at from task_watch w "
			      "join task_read_mark m on m.user_id = w.user_id and m.task_id = w.task_id "
			      "join task t on t.id = w.task_id")
			    .where("w.is_watching = 1")
			    .orderBy("w.id")
			    .resultList();
			for(const auto& [user_id, task_id, since]: marked)
			{
				const auto events =
				  session
				    .query<std::tuple<long long, long long, std::string, Wt::WDateTime>>(
				      "select id, actor_id, event_type, occurred_at from task_event")
				    .where("task_id = ?")
				    .bind(task_id)
				    .orderBy("id")
				    .resultList();
				for(const auto& [event_id, actor_id, type, at]: events)
				{
					if(actor_id == user_id || at <= since)
					{
						continue;
					}
					add(backfilled{at, event_id, user_id, task_id, actor_id, type, event_id, 0});
				}

				const auto comments =
				  session
				    .query<std::tuple<long long, long long, Wt::WDateTime>>(
				      "select id, author_id, created_at from task_comment")
				    .where("task_id = ?")
				    .bind(task_id)
				    .orderBy("id")
				    .resultList();
				for(const auto& [comment_id, author_id, at]: comments)
				{
					if(author_id == user_id || at <= since)
					{
						continue;
					}
					const auto named = session
					                     .query<int>("select count(*) from task_mention "
					                                 "where comment_id = ? and user_id = ?")
					                     .bind(comment_id)
					                     .bind(user_id)
					                     .resultValue();
					add(backfilled{at, comment_id, user_id, task_id, author_id,
					               named != 0 ? "mentioned" : "commented", 0, comment_id});
				}
			}

			// Oldest first, so row ids keep the order the old list showed
			// (newest first by time, then by source id).
			std::ranges::sort(rows, [](const backfilled& a, const backfilled& b) {
				if(a.at != b.at)
				{
					return a.at < b.at;
				}
				return a.source_id < b.source_id;
			});
			for(const auto& row: rows)
			{
				session
				  .execute("insert or ignore into task_notification (version, user_id, task_id, "
				           "actor_id, kind, event_id, comment_id, created_at, read_at) "
				           "values (0, ?, ?, ?, ?, ?, ?, ?, NULL)")
				  .bind(row.user_id)
				  .bind(row.task_id)
				  .bind(row.actor_id)
				  .bind(row.kind)
				  .bind(row.event_id)
				  .bind(row.comment_id)
				  .bind(row.at);
			}

			session.execute("drop table task_read_mark");
		}

		std::vector<db::migrator::migration> task_migrations()
		{
			return {db::migrator::migration{
			          2, "Part B: comments, watching, mentions, notifications, attachments",
			          [](Wt::Dbo::Session& session) {
				          // Statement by statement: Session::execute() takes one.
				          // tableCreationSql() separates them with ";\n".
				          const auto sql = part_b_creation_sql();
				          std::size_t start = 0;
				          while(start < sql.size())
				          {
					          const auto end = sql.find(";\n", start);
					          const auto stmt =
					            sql.substr(start, end == std::string::npos ? end : end - start);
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
			          }},
			        db::migrator::migration{
			          3, "Part D: a per-member task digest time",
			          [](Wt::Dbo::Session& session) {
				          // One statement, so no splitting loop: unlike
				          // version 2 this adds a column rather than creating
				          // tables. SQLite's ALTER TABLE ADD COLUMN fills
				          // existing rows with the DEFAULT, which is what
				          // leaves every member opted out until they choose a
				          // time.
				          //
				          // Guarded, unlike every other migration here: a
				          // database still at version 1 applies this delta in
				          // the same run as version 2's, and version 2's
				          // CREATE TABLE is GENERATED from persist() as it
				          // stands NOW -- not as it stood when version 2 was
				          // written -- so a version-1-to-3 jump already has
				          // this column before this statement runs. Every
				          // real deployment (northtown.db included) is
				          // already stamped at version 2, genuinely lacks the
				          // column, and needs the ALTER TABLE to run for
				          // real; this is what lets both starting points use
				          // the same migration list.
				          const auto already =
				            session
				              .query<int>("select count(*) from pragma_table_info('task_user_prefs') "
				                          "where name = 'digest_at_minutes'")
				              .resultValue();
				          if(already == 0)
				          {
					          session.execute(
					            "alter table \"task_user_prefs\" add column "
					            "\"digest_at_minutes\" integer not null default -1");
				          }
			          }},
			        db::migrator::migration{
			          4, "Blocking: a task_blocker join table",
			          [](Wt::Dbo::Session& session) {
				          // Guarded for the reason version 3 is guarded, in its
				          // other form: a database still at version 1 applies
				          // every delta in ONE run, and CLAUDE.md requires every
				          // tasks migration to be idempotent regardless. Unlike
				          // version 3 the collision is not with version 2's
				          // generated SQL -- task_blocker is a new table nothing
				          // else creates -- it is with this migration running
				          // twice, which SQLite answers with an error rather
				          // than a no-op.
				          const auto already =
				            session
				              .query<int>("select count(*) from sqlite_master where type = 'table' "
				                          "and name = 'task_blocker'")
				              .resultValue();
				          if(already == 0)
				          {
					          session.execute(blocker_creation_sql());
				          }
			          }},
			        db::migrator::migration{
			          5, "Notifications: one row per recipient",
			          [](Wt::Dbo::Session& session) {
				          // Two guards, each in the form its collision needs.
				          // The table is new, so -- like version 4 -- only
				          // this migration running twice could collide with
				          // it: sqlite_master. The column is on a Part B
				          // record, so -- like version 3 -- version 2's
				          // generated SQL already carries it on a version-1
				          // jump: pragma_table_info.
				          const auto table =
				            session
				              .query<int>("select count(*) from sqlite_master where type = 'table' "
				                          "and name = 'task_notification'")
				              .resultValue();
				          if(table == 0)
				          {
					          session.execute(notification_creation_sql());
				          }
				          const auto column =
				            session
				              .query<int>("select count(*) from pragma_table_info('task_user_prefs') "
				                          "where name = 'show_read_notifications'")
				              .resultValue();
				          if(column == 0)
				          {
					          session.execute(
					            "alter table \"task_user_prefs\" add column "
					            "\"show_read_notifications\" boolean not null default 0");
				          }
			          }},
			        db::migrator::migration{
			          6, "Notifications: the watermark retired",
			          [](Wt::Dbo::Session& session) { retire_read_marks(session); }},
			        db::migrator::migration{
			          7, "Board settings: the largest task attachment",
			          [](Wt::Dbo::Session& session) {
				          // A column on a Part A record, so a fresh database's
				          // createTables() already carries it, and so does every
				          // test builder that maps task_settings from today's
				          // persist(): pragma_table_info, as version 3. The
				          // DEFAULT is what an existing row reads: 40 MB, the
				          // setting's default.
				          const auto already =
				            session
				              .query<int>("select count(*) from pragma_table_info('task_settings') "
				                          "where name = 'max_attachment_mb'")
				              .resultValue();
				          if(already == 0)
				          {
					          session.execute(
					            "alter table \"task_settings\" add column "
					            "\"max_attachment_mb\" integer not null default 40");
				          }
			          }}};
		}
	} // namespace

	task_db::task_db(const std::string& db_path)
	{
		auto conn = std::make_unique<db::immediate_sqlite3>(db_path);
		m_conn    = conn.get();

		// open_domain, not setConnection/mapClass/run by hand: it is what
		// keeps createTables() from running ahead of the migrator and
		// stranding this domain at version 0. That matters more here than
		// anywhere — northtown.db holds the whole task board, CLAUDE.md
		// forbids deleting it to re-seed, and a domain stuck at version 0
		// silently never receives another migration. See db/open.hpp.
		db::open_domain(
		  m_dbo, std::move(conn), "tasks",
		  [](Wt::Dbo::Session& session) {
			  session.mapClass<task_record>("task");
			  session.mapClass<task_type_record>("task_type");
			  session.mapClass<task_assignee_record>("task_assignee");
			  session.mapClass<task_event_record>("task_event");
			  session.mapClass<task_field_change_record>("task_field_change");
			  session.mapClass<task_settings_record>("task_settings");
			  session.mapClass<task_settings_event_record>("task_settings_event");
			  session.mapClass<task_comment_record>("task_comment");
			  session.mapClass<task_comment_event_record>("task_comment_event");
			  session.mapClass<task_watch_record>("task_watch");
			  session.mapClass<task_mention_record>("task_mention");
			  session.mapClass<task_user_prefs_record>("task_user_prefs");
			  session.mapClass<task_attachment_record>("task_attachment");
			  session.mapClass<task_blocker_record>("task_blocker");
			  session.mapClass<task_notification_record>("task_notification");
		  },
		  task_migrations());

		// set_watching and set_prefs are both check-then-insert: read by
		// composite key, insert if absent. Each session owns its own
		// connection (northtown_app holds one task_db per session), so two
		// sessions can both read "absent" and both insert, leaving a
		// duplicate row. watch_for and prefs_for both use resultValue(),
		// which THROWS NoUniqueResultException on more than one row — and
		// prefs_for is read on every notification render, so one duplicate
		// row breaks the whole site for that member. These mirror
		// auth::user_db's idx_auth_user_username exactly: "The index is the
		// real guarantee; the application-level check above it stays
		// because it is what produces the typed error."
		//
		// Outside the migration, not inside it: a migration's SQL is
		// generated once from part_b_creation_sql() and compared byte-for-
		// byte against a fresh createTables() schema by
		// test_task_migration.cpp's schema-equality test (that comparison
		// is the whole reason the migration's own comment used to say "No
		// indexes"). Running these here instead means both a fresh database
		// and an upgraded one gain the same indexes the same way, so that
		// equality test never needs to know about them.
		//
		// task_event(task_id) and task_comment(task_id) are not uniqueness
		// guarantees: they are the lookups a task page's history and thread
		// run, one full table scan of each without them.
		// Guarded, not left to throw out of the constructor: on a database
		// that already holds duplicate task_watch / task_user_prefs /
		// task_blocker / task_notification rows (possible only on a dev or staging database
		// where an earlier build of this branch ran long enough to
		// accumulate one -- Part B's tables are created fresh by the
		// migration in production, so there is nothing to conflict with on
		// first deploy), CREATE UNIQUE INDEX throws, and an exception out of
		// this constructor is the same every-visitor-fails-forever mode as
		// an unrecovered migration: task_db is constructed once per
		// session, so nobody could sign in until an operator intervened
		// blind. Catching lets the application start; logging (not silently
		// swallowing) is what lets that operator find and delete the
		// duplicates instead of guessing.
		try
		{
			Wt::Dbo::Transaction t{m_dbo};
			m_dbo.execute(
			  "CREATE UNIQUE INDEX IF NOT EXISTS idx_task_watch_user_task ON task_watch (user_id, task_id)");
			m_dbo.execute(
			  "CREATE UNIQUE INDEX IF NOT EXISTS idx_task_user_prefs_user ON task_user_prefs (user_id)");
			m_dbo.execute("CREATE INDEX IF NOT EXISTS idx_task_event_task_id ON task_event (task_id)");
			m_dbo.execute("CREATE INDEX IF NOT EXISTS idx_task_comment_task_id ON task_comment (task_id)");
			// The uniqueness guarantee behind add_blocker's own duplicate
			// check, exactly as idx_task_watch_user_task is: the application
			// check produces the typed error, the index is what makes it
			// true under two sessions racing.
			m_dbo.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_task_blocker_pair ON task_blocker "
			              "(blocked_task_id, blocker_task_id)");
			// The lookup every move and every archive runs to find the tasks
			// whose blocked-ness might have just changed. Not a uniqueness
			// guarantee — a blocker legitimately blocks many tasks.
			m_dbo.execute("CREATE INDEX IF NOT EXISTS idx_task_blocker_blocker ON task_blocker "
			              "(blocker_task_id)");
			// The guarantee behind notify_locked's insert-or-ignore: one
			// row per recipient per source, however often the write (or
			// version 6's backfill) is retried.
			m_dbo.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_task_notification_source ON "
			              "task_notification (user_id, event_id, comment_id, kind)");
			// Viewing a task marks that viewer's rows on it read.
			m_dbo.execute("CREATE INDEX IF NOT EXISTS idx_task_notification_user_task ON "
			              "task_notification (user_id, task_id)");
			t.commit();
		}
		catch(const Wt::Dbo::Exception& e)
		{
			std::cerr << "tasks: could not create the task_watch/task_user_prefs/"
			             "task_blocker/task_notification "
			             "uniqueness indexes -- this database likely already holds duplicate "
			             "(user_id, task_id), user_id, (blocked_task_id, blocker_task_id) or "
			             "(user_id, event_id, comment_id, kind) rows "
			             "in one of those tables; find and "
			             "delete the duplicates, then restart so the index can be created. "
			             "Original error: "
			          << e.what() << "\n";
		}
	}

	int task_db::schema_version()
	{
		Wt::Dbo::Transaction t{m_dbo};
		const auto           v = db::migrator::current_version(m_dbo, "tasks");
		t.commit();
		return v;
	}

	bool task_db::in_transaction() const { return m_conn->in_transaction(); }

	bool task_db::last_transaction_was_immediate() const
	{
		return m_conn->last_transaction_was_immediate();
	}

	long long task_db::transactions_opened() const { return m_conn->transactions_opened(); }

	std::unique_ptr<Wt::Dbo::Transaction> task_db::transaction_scope::open_on(task_db& db)
	{
		// Scopes do not nest, and this is checked before any Wt::Dbo::Transaction
		// exists — see auth::user_db::transaction_scope::open_on, which this
		// mirrors exactly and whose comment explains why: throwing from a
		// constructor body that had already built m_transaction would unwind
		// it, destructing a Wt::Dbo::Transaction on the caller's own session —
		// the precise damage this refusal exists to prevent.
		if(db.in_transaction())
		{
			throw std::logic_error{"tasks: a transaction is already open on this task_db; "
			                       "transaction_scope does not nest"};
		}

		auto transaction = std::make_unique<Wt::Dbo::Transaction>(db.m_dbo);

		// Forced open immediately, not left to Wt::Dbo's lazy first-statement
		// open (Transaction::Impl::open()) — a freshly constructed Transaction
		// has not reached the connection yet, and update_task()/move_task()
		// called before any query would then see no transaction open and
		// proceed, which is exactly what this class exists to make detectable.
		transaction->connection();
		return transaction;
	}

	task_db::transaction_scope::transaction_scope(task_db& db): m_transaction{open_on(db)} {}

	task_db::transaction_scope::~transaction_scope()
	{
		// Rolled back, not left to Wt::Dbo::Transaction's default of
		// committing an uncommitted transaction on destruction unless an
		// exception is in flight — a scope whose owner returned early, or
		// simply chose not to commit, would otherwise silently persist its
		// partial work. rollback() on an already-committed transaction is a
		// no-op (Transaction::rollback() checks isActive()), so this is safe
		// after commit() too, and safe unconditionally only because open_on()
		// refuses to nest: for an inner transaction this would tear down the
		// outer one instead.
		m_transaction->rollback();
	}

	void task_db::transaction_scope::commit() { m_transaction->commit(); }

	task_entry task_db::entry_from_locked(const Wt::Dbo::ptr<task_record>& row)
	{
		task_entry e;
		e.id = row.id();
		// A board column is not authority the way a role is: user_db refuses
		// to render an account at all over an unparseable role, because
		// coercing it to a default would silently change what that person can
		// do. Here a wrong guess only misplaces a card, and a misplaced card
		// is visible and fixable from the board itself — a dropped one is
		// not. So the fallback stays, but it must not stay silent: logged
		// below, the same way user_db logs an unparseable role.
		const auto parsed_status = status_from_string(row->status_name);
		if(!parsed_status.has_value())
		{
			std::cerr << "tasks: task id " << row.id() << " has unparseable status '" << row->status_name
			          << "'; showing it as todo\n";
		}
		e.task_status  = parsed_status.value_or(status::todo);
		e.title        = row->title;
		e.description  = row->description;
		e.type_id      = row->type_id;
		e.start_date   = row->start_date;
		e.end_date     = row->end_date;
		e.sort_order   = row->sort_order;
		e.is_archived  = row->is_archived;
		e.version      = row.version();

		auto assignees = m_dbo.find<task_assignee_record>().where("task_id = ?").bind(row.id()).resultList();
		for(const auto& a: assignees)
		{
			e.assignee_ids.push_back(a->user_id);
		}
		return e;
	}

	std::optional<task_entry> task_db::find_task(long long id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 row = m_dbo.find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::nullopt;
		}
		auto entry = entry_from_locked(row);
		t.commit();
		return entry;
	}

	std::vector<task_entry> task_db::list_tasks(bool include_archived)
	{
		Wt::Dbo::Transaction t{m_dbo};

		// Ordered by sort_order then id. sort_order is advisory and ties are
		// broken by id, so two cards that raced into the same position still
		// render in a stable, reproducible order.
		auto query = m_dbo.find<task_record>();
		if(!include_archived)
		{
			query.where("is_archived = 0");
		}
		auto rows = query.orderBy("sort_order, id").resultList();

		std::vector<task_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(entry_from_locked(row));
		}
		t.commit();
		return out;
	}

	long long task_db::record_event_locked(long long                     task_id,
	                                       long long                     actor_id,
	                                       const std::string&            event_type,
	                                       const std::vector<long long>& not_notified)
	{
		const auto occurred_at = Wt::WDateTime::currentDateTime();
		auto event         = std::make_unique<task_event_record>();
		event->task_id     = task_id;
		event->actor_id    = actor_id;
		event->event_type  = event_type;
		event->occurred_at = occurred_at;
		const auto p = m_dbo.add(std::move(event));
		// flush() runs the pending INSERT so the auto-generated id is
		// populated on p before id() is read — see create_task's identical
		// comment. Without it, callers that pass this id straight into
		// record_changes_locked() (update_task, move_task) bind the
		// resulting task_field_change rows to the still-unset sentinel
		// instead of the real event id, so events_for()'s join on
		// event_id silently returns no changes for an event that has them.
		m_dbo.flush();
		const auto event_id = p.id();

		// "created" notifies nobody: inside create_task's transaction no one
		// watches the task yet (auto-watch runs after the commit), and its
		// assignees get "assigned" from create_task itself. Skipped by name
		// rather than left to an empty watcher list, so a watch row written
		// some other way could not turn creation into a notice.
		if(event_type != "created")
		{
			std::vector<long long> recipients;
			for(const auto user_id: watchers_locked(task_id))
			{
				if(!std::ranges::contains(not_notified, user_id))
				{
					recipients.push_back(user_id);
				}
			}
			notify_locked(task_id, actor_id, event_type, event_id, 0, occurred_at, recipients);
		}
		return event_id;
	}

	void task_db::notify_locked(long long task_id, long long actor_id, const std::string& kind,
	                            long long event_id, long long comment_id, const Wt::WDateTime& at,
	                            const std::vector<long long>& recipients)
	{
		// Raw SQL because Dbo has no insert-or-ignore, and the unique index
		// is what makes a retried write a no-op rather than a second row.
		// `at` is bound as a WDateTime, not as text, so Dbo writes it in the
		// very format it reads back (test_task_notification_rows checks the
		// round trip). `version` is listed as purge_assignments_on's
		// task_event insert lists it: Dbo's own column, 0 for a new row.
		std::set<long long> done;
		for(const auto user_id: recipients)
		{
			if(user_id == actor_id || !done.insert(user_id).second)
			{
				continue;
			}
			m_dbo
			  .execute("insert or ignore into task_notification (version, user_id, task_id, actor_id, "
			           "kind, event_id, comment_id, created_at, read_at) "
			           "values (0, ?, ?, ?, ?, ?, ?, ?, NULL)")
			  .bind(user_id)
			  .bind(task_id)
			  .bind(actor_id)
			  .bind(kind)
			  .bind(event_id)
			  .bind(comment_id)
			  .bind(at);
		}
	}

	long long task_db::create_task(const create_fields& fields, long long actor_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto row         = std::make_unique<task_record>();
		row->status_name = std::string{to_string(fields.status)};
		row->title       = fields.title;
		row->description = fields.description;
		row->type_id     = fields.type_id;
		row->start_date  = fields.start_date;
		row->end_date    = fields.end_date;
		row->created_at  = Wt::WDateTime::currentDateTime();

		const auto p = m_dbo.add(std::move(row));
		// Session::flush() runs the pending INSERT so the auto-generated id is
		// populated on p; without it, id() reads the still-unset sentinel
		// because a flush otherwise only happens before a query or a commit —
		// see content_db::add_page, add_robot, add_sponsor and add_event,
		// which all carry this same comment.
		m_dbo.flush();
		const auto id = p.id();

		for(const auto user_id: fields.assignee_ids)
		{
			auto link     = std::make_unique<task_assignee_record>();
			link->task_id = id;
			link->user_id = user_id;
			m_dbo.add(std::move(link));
		}

		const auto created_event = record_event_locked(id, actor_id, "created");
		// Each assignee hears they were given the task, whether or not they
		// will watch it; notify_locked leaves out the creator assigning
		// themselves.
		notify_locked(id, actor_id, "assigned", created_event, 0,
		              m_dbo.load<task_event_record>(created_event)->occurred_at, fields.assignee_ids);

		t.commit();

		// Auto-watch, after the commit rather than inside it: consider_auto_watch
		// opens its own Wt::Dbo::Transaction. Running it inside this transaction
		// would nest it, making it a no-op scope that never reaches the connection,
		// so its writes would ride on this transaction instead. A failure here
		// leaves a task with no watcher, which is recoverable by hand; a failure
		// inside the transaction would roll the task itself back.
		consider_auto_watch(actor_id, id, /*on_create=*/true);
		for(const auto user_id: fields.assignee_ids)
		{
			consider_auto_watch(user_id, id, /*on_create=*/false);
		}
		return id;
	}

	std::expected<task_entry, task_error>
	task_db::archive_task(long long id, int expected_version, long long actor_id,
	                      const std::optional<archive_note>& note)
	{
		return set_archived_flag(id, true, expected_version, actor_id, note);
	}

	std::expected<task_entry, task_error>
	task_db::unarchive_task(long long id, int expected_version, long long actor_id)
	{
		return set_archived_flag(id, false, expected_version, actor_id, std::nullopt);
	}

	std::expected<task_entry, task_error>
	task_db::set_archived_flag(long long id, bool archived, int expected_version, long long actor_id,
	                           const std::optional<archive_note>& note)
	{
		// Built exactly as move_task above is, and for the same reasons: the
		// read-compare-write needs BEGIN IMMEDIATE to be atomic, and a
		// caller who already holds a transaction gets a refusal rather than
		// an unprotected guard.
		auto guard = db::begin_immediate(*m_conn, m_dbo);
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto                 row = m_dbo.find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::unexpected{task_error::not_found};
		}
		if(row.version() != expected_version)
		{
			return std::unexpected{task_error::stale};
		}

		const auto dependents     = dependents_of_locked(id);
		const auto blocked_before = sample_blocked_locked(dependents);
		const std::string subject_title = row->title;

		// The note goes in BEFORE the flag flips, and the order is forced
		// rather than chosen: post_comment_locked refuses an archived task,
		// so a note written after this line could not be stored at all.
		// Writing it here — inside the transaction that is about to archive
		// — is what makes the two one fact: the version check above has
		// already passed, and if anything below fails, both roll back
		// together.
		posted_comment posted;
		if(note.has_value())
		{
			posted = post_comment_locked(id, actor_id, note->body, note->roster);
		}

		row.modify()->is_archived = archived;
		record_event_locked(id, actor_id, archived ? "archived" : "unarchived");

		m_dbo.flush();

		// Archiving satisfies every link this task stands in; unarchiving
		// reinstates them. After the flush, for the reason move_task's own
		// placement comment gives: is_blocked_locked re-reads task_record,
		// and is_archived has to be in the database for that read to see
		// it. Before the flush this writes nothing and reports nothing.
		record_blocking_transitions_locked(dependents, blocked_before, actor_id, subject_title);

		auto after = entry_from_locked(row);

		guard->commit();

		// After the commit, because engage_watch opens its own transaction.
		// A no-op when no note was written (a zero id), which covers a blank
		// body as well as no note at all.
		engage_watches_for_comment(id, actor_id, posted);

		// See move_task: row.version() only reflects the post-write value
		// once the transaction that saved it has committed.
		after.version = row.version();
		return after;
	}

	std::vector<task_entry> task_db::list_archived_tasks()
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto rows = m_dbo.find<task_record>()
		              .where("is_archived = 1")
		              .orderBy("sort_order, id")
		              .resultList();

		std::vector<task_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(entry_from_locked(row));
		}
		t.commit();
		return out;
	}

	std::vector<task_type_entry> task_db::list_types()
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows = m_dbo.find<task_type_record>().orderBy("name").resultList();

		std::vector<task_type_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(task_type_entry{row.id(), row->name, row->color});
		}
		t.commit();
		return out;
	}

	std::expected<long long, task_type_error> task_db::create_type(const std::string& name,
	                                                                const std::string& color)
	{
		// Ruling 3: empty or all-whitespace is refused, not just empty — " "
		// would otherwise create a type indistinguishable from a blank row in
		// the editor's combo box.
		if(text::is_blank(name))
		{
			return std::unexpected{task_type_error::invalid_name};
		}
		if(!is_valid_type_color(color))
		{
			return std::unexpected{task_type_error::invalid_color};
		}

		check_then_write t{*m_conn, m_dbo}; // the write lock first: see check_then_write

		// Checked inside the transaction, which holds the write lock from its
		// start (check_then_write): a deferred read here could not promote
		// to the insert while another session wrote, and SQLite's immediate
		// SQLITE_BUSY ended the session.
		auto existing = m_dbo.find<task_type_record>().resultList();
		for(const auto& row: existing)
		{
			// Case-insensitive: "Mechanical" and "mechanical" are the same
			// entry as far as the editor's combo box is concerned, so this
			// refuses the second as a duplicate rather than silently
			// producing two indistinguishable rows.
			if(text::iequals(row->name, name))
			{
				// Nothing written. The transaction commits on scope exit
				// (Wt::Dbo commits unless an exception is in flight), which is
				// harmless with nothing written, as for every other validation
				// refusal in this file.
				return std::unexpected{task_type_error::duplicate_name};
			}
		}

		auto row     = std::make_unique<task_type_record>();
		row->name    = name;
		row->color   = color;
		const auto p = m_dbo.add(std::move(row));
		// flush() runs the pending INSERT so the auto-generated id is
		// populated on p; without it, id() reads the still-unset sentinel —
		// see create_task's identical comment.
		m_dbo.flush();
		const auto id = p.id();
		t.commit();
		return id;
	}

	std::expected<void, task_type_error> task_db::update_type(long long          id,
	                                                            const std::string& name,
	                                                            const std::string& color)
	{
		if(text::is_blank(name))
		{
			return std::unexpected{task_type_error::invalid_name};
		}
		if(!is_valid_type_color(color))
		{
			return std::unexpected{task_type_error::invalid_color};
		}

		check_then_write t{*m_conn, m_dbo}; // the write lock first: see check_then_write
		auto                 row = m_dbo.find<task_type_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::unexpected{task_type_error::not_found};
		}

		auto existing = m_dbo.find<task_type_record>().where("id != ?").bind(id).resultList();
		for(const auto& other: existing)
		{
			if(text::iequals(other->name, name))
			{
				return std::unexpected{task_type_error::duplicate_name};
			}
		}

		row.modify()->name  = name;
		row.modify()->color = color;
		t.commit();
		return {};
	}

	bool task_db::delete_type(long long id)
	{
		// Read-then-write: the type is read, then every task carrying it is
		// re-pointed to type_id 0. Without the write lock taken first here,
		// a task could pick up this type between the read and the commit and
		// be left pointing at a row this call is about to remove — the same
		// hazard update_task() and move_task() close the same way.
		auto guard = db::begin_immediate(*m_conn, m_dbo);
		if(!guard)
		{
			return false;
		}
		auto                 row = m_dbo.find<task_type_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return false;
		}

		auto tasks_of_type = m_dbo.find<task_record>().where("type_id = ?").bind(id).resultList();
		for(auto task: tasks_of_type)
		{
			task.modify()->type_id = 0;
		}
		row.remove();

		guard->commit();
		return true;
	}

	std::size_t task_db::purge_assignments_for_user(long long user_id)
	{
		check_then_write t{*m_conn, m_dbo}; // the write lock first: see check_then_write
		auto        rows    = m_dbo.find<task_assignee_record>().where("user_id = ?").bind(user_id).resultList();
		std::size_t removed = 0;
		for(auto row: rows)
		{
			row.remove();
			++removed;
		}
		t.commit();
		return removed;
	}

	void purge_assignments_on(Wt::Dbo::Session& session, long long user_id)
	{
		// Raw SQL, not a mapped query: `session` is the CALLER's own session
		// (auth::user_db's m_dbo, reached through the removal hook), which
		// has never called mapClass<task_assignee_record>() and has no idea
		// the type exists. Session::execute() needs no mapping — it is SQL
		// text against whatever tables the connection's file actually has.
		// See this function's header comment, and
		// task_db::purge_assignments_for_user's, for why it must be this
		// session and not a second connection.

		// Which tasks are affected must be read BEFORE the delete, or there
		// is nothing left to name.
		const auto affected =
		  session.query<long long>("select task_id from task_assignee where user_id = ?")
		    .bind(user_id)
		    .resultList();
		const std::vector<long long> ids{affected.begin(), affected.end()};

		session.execute("delete from task_assignee where user_id = ?").bind(user_id);

		// Bump the version of every task that just lost an assignment, and
		// say so in its history.
		//
		// Without the bump, an editor opened before the removal still holds
		// a MATCHING version, so its next save passes the version check and
		// re-inserts the orphaned task_assignee row for an account that no
		// longer exists. The bump is what makes that editor go stale and
		// reload instead. This is a plain `version + 1` rather than a
		// row.modify(): Dbo is not mapped on this session, and the version
		// column is an ordinary integer column that Dbo compares on write.
		//
		// occurred_at is written as ISO8601 text because that is what Wt's
		// SQLite3 backend stores WDateTime as by default, and events_for()
		// parses it straight back through Dbo — confirm with the probe in
		// this task's Step 1 if it ever stops round-tripping.
		const std::string now =
		  Wt::WDateTime::currentDateTime().toString("yyyy-MM-ddThh:mm:ss.zzz").toUTF8();

		for(const long long task_id: ids)
		{
			session.execute("update task set version = version + 1 where id = ?").bind(task_id);
			session
			  .execute("insert into task_event (version, task_id, actor_id, event_type, occurred_at) "
			           "values (0, ?, 0, 'assignee_purged', ?)")
			  .bind(task_id)
			  .bind(now);
			const auto event_id = session.query<long long>("select last_insert_rowid()").resultValue();

			// The event's notifications, by raw SQL for the same reason the
			// event is: task_db::notify_locked's own form, against the
			// watchers as they stand inside this transaction, leaving out
			// the departed member (whose rows go below anyway). created_at
			// is the event's own text, which test_task_notification_rows
			// reads back through Dbo.
			session
			  .execute("insert or ignore into task_notification (version, user_id, task_id, actor_id, "
			           "kind, event_id, comment_id, created_at, read_at) "
			           "select 0, user_id, ?, 0, 'assignee_purged', ?, 0, ?, NULL from task_watch "
			           "where task_id = ? and is_watching = 1 and user_id != ?")
			  .bind(task_id)
			  .bind(event_id)
			  .bind(now)
			  .bind(task_id)
			  .bind(user_id);
		}

		// The departed member's own notifications go with them. Rows they
		// CAUSED, in other people's lists, stay, and render "a removed
		// member" through auth::display_name_for.
		session.execute("delete from task_notification where user_id = ?").bind(user_id);
		// So do their watches and board preferences. A watch left behind kept
		// "a removed member" in every task's Watchers, and had each later
		// event write a notification row for an account that is gone.
		session.execute("delete from task_watch where user_id = ?").bind(user_id);
		session.execute("delete from task_user_prefs where user_id = ?").bind(user_id);
	}

	namespace
	{
		std::string date_text(const Wt::WDate& d)
		{
			return d.isValid() ? d.toString("yyyy-MM-dd").toUTF8() : "";
		}

		std::string ids_text(const std::vector<long long>& ids)
		{
			std::string out;
			for(const auto id: ids)
			{
				if(!out.empty())
				{
					out += ",";
				}
				out += std::to_string(id);
			}
			return out;
		}
	} // namespace

	void task_db::record_changes_locked(long long                              event_id,
	                                    const std::vector<field_change_entry>& changes)
	{
		for(const auto& c: changes)
		{
			auto row        = std::make_unique<task_field_change_record>();
			row->event_id   = event_id;
			row->field_name = c.field_name;
			row->old_value  = c.old_value;
			row->new_value  = c.new_value;
			m_dbo.add(std::move(row));
		}
	}

	void task_db::renumber_column_locked(status column, long long moved_id, int target_index)
	{
		auto rows = m_dbo.find<task_record>()
		              .where("status = ?")
		              .bind(std::string{to_string(column)})
		              .orderBy("sort_order, id")
		              .resultList();

		std::vector<Wt::Dbo::ptr<task_record>> ordered;
		for(const auto& row: rows)
		{
			if(row.id() != moved_id)
			{
				ordered.push_back(row);
			}
		}

		auto moved = m_dbo.find<task_record>().where("id = ?").bind(moved_id).resultValue();

		// Clamp rather than reject. An out-of-range index means the caller's
		// board was stale about the column's length, which is the ordinary
		// case on a shared board and not worth refusing a move over.
		const int clamped =
		  std::max(0, std::min(target_index, static_cast<int>(ordered.size())));
		ordered.insert(ordered.begin() + clamped, moved);

		// The moved task's own write goes through Dbo and bumps its version:
		// it changed. Every OTHER task in the column only shifts place, and
		// its sort_order is written with a plain update that leaves its
		// version alone. Through modify() it bumped every one of them, so
		// anyone with one of those tasks open (the task page, the quick
		// look) had their next save, archive or move refused as "someone
		// else changed it" because a teammate dropped an unrelated card into
		// the same column. Only rows whose place actually changes are
		// written. Each is then reread(): Dbo knows nothing of the plain
		// update, and while anything in this session still holds the row it
		// would serve the old sort_order from its cache. Today nothing does
		// once this function returns (the session drops a row with its last
		// ptr), so this guards the next caller that keeps one.
		int next = 0;
		for(auto& row: ordered)
		{
			const int place = next++;
			if(row.id() == moved_id)
			{
				row.modify()->sort_order = place;
				continue;
			}
			if(row->sort_order == place)
			{
				continue;
			}
			m_dbo.execute("update \"task\" set \"sort_order\" = ? where \"id\" = ?").bind(place).bind(row.id());
			row.reread();
		}
	}

	std::expected<task_entry, task_error> task_db::update_task(long long            id,
	                                                           const update_fields& fields,
	                                                           int                  expected_version,
	                                                           long long            actor_id)
	{
		// The write lock must be taken before the version read, not after —
		// see db::immediate_sqlite3. If a caller already holds a transaction
		// we cannot take it first, so we do not act at all.
		auto guard = db::begin_immediate(*m_conn, m_dbo);
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto                 row = m_dbo.find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::unexpected{task_error::not_found};
		}
		// BEFORE the version check, deliberately. A task that is both
		// archived and stale is refused as archived: "this record is frozen"
		// holds regardless of what the caller was looking at, and reporting
		// stale would send them round a reload-and-retry loop that cannot
		// end in a write.
		if(row->is_archived)
		{
			return std::unexpected{task_error::archived};
		}
		if(row.version() != expected_version)
		{
			// Nothing is written. The transaction commits when `t` goes out
			// of scope (Wt::Dbo commits unless an exception is in flight),
			// which is harmless with nothing written.
			return std::unexpected{task_error::stale};
		}

		const auto before = entry_from_locked(row);

		std::vector<field_change_entry> changes;
		const auto note = [&changes](const char* name, std::string old_v, std::string new_v) {
			if(old_v != new_v)
			{
				changes.push_back(field_change_entry{name, std::move(old_v), std::move(new_v)});
			}
		};
		note("title", before.title, fields.title);
		note("description", before.description, fields.description);
		// Stored as a bare id ("3" -> "5"), never the type's name: this
		// project's rule for audit rows is ids only, because a type can be
		// renamed or deleted (delete_type) and history must not be rewritten
		// by that. A reader showing "3 -> 5" to a coach is useless on its
		// own — resolving the id to a name at render time is the display
		// layer's job (Task 8's history panel), not this function's.
		note("type_id", std::to_string(before.type_id), std::to_string(fields.type_id));
		note("start_date", date_text(before.start_date), date_text(fields.start_date));
		note("end_date", date_text(before.end_date), date_text(fields.end_date));
		note("assignees", ids_text(before.assignee_ids), ids_text(fields.assignee_ids));

		// Nothing differs: write NOTHING. Not the fields, not the assignee
		// rows, not an event — and so not the version either, because
		// row.modify() is what dirties the row and Wt::Dbo bumps the version
		// on committing a dirty row.
		//
		// This is not an optimisation. Before it, saving an untouched form
		// advanced the version with no field change and no event to explain
		// it, so the NEXT person's save was refused as stale and shown a
		// "What changed" list with nothing in it. An empty <dl> passes
		// axe's structured-dlitems, so no gate caught it.
		//
		// `changes` is already the complete answer to "did anything differ?"
		// — it covers all five fields plus the assignee set, which is every
		// field update_fields carries.
		if(changes.empty())
		{
			auto unchanged = entry_from_locked(row);
			guard->commit();
			unchanged.version = row.version();
			return unchanged;
		}

		// row.modify() returns Wt::Dbo::ptr<C>::mutator, a proxy whose
		// destructor calls setDirty() (ptr_impl.h). An earlier version of
		// this code bound it to a named local (`auto mutable_row =
		// row.modify();`) that outlived t.commit() below, so the row was
		// marked dirty again AFTER its own transaction had already closed —
		// nothing here could flush it, but the NEXT query on this session
		// (Query::resultValue/resultList flush first) silently would,
		// re-running this row's UPDATE a second time outside any caller's
		// knowledge: a "stale"-refused update_task() or even a plain
		// current_state() read would flush this leftover and advance the
		// version again. Every other write in this file uses the temporary
		// form below — `row.modify()->x = …` — whose mutator is destroyed,
		// and therefore marks dirty, inside THIS statement, well before
		// commit(). Never rebind row.modify()'s return value to a name.
		row.modify()->title       = fields.title;
		row.modify()->description = fields.description;
		row.modify()->type_id     = fields.type_id;
		row.modify()->start_date  = fields.start_date;
		row.modify()->end_date    = fields.end_date;

		// Assignments are replaced wholesale rather than diffed: the set is
		// small and a partial diff has more ways to be wrong than to be right.
		auto existing = m_dbo.find<task_assignee_record>().where("task_id = ?").bind(id).resultList();
		for(auto link: existing)
		{
			link.remove();
		}
		for(const auto user_id: fields.assignee_ids)
		{
			auto link     = std::make_unique<task_assignee_record>();
			link->task_id = id;
			link->user_id = user_id;
			m_dbo.add(std::move(link));
		}

		// Only the ids that were NOT already assigned — re-saving a form
		// must not re-watch someone who unwatched deliberately. (Their
		// stored false would refuse it anyway; this keeps the intent
		// visible at the call site rather than relying on that.)
		std::vector<long long> newly_assigned;
		for(const auto user_id: fields.assignee_ids)
		{
			const auto& was = before.assignee_ids;
			if(!std::ranges::contains(was, user_id))
			{
				newly_assigned.push_back(user_id);
			}
		}
		std::vector<long long> removed;
		for(const auto user_id: before.assignee_ids)
		{
			if(!std::ranges::contains(fields.assignee_ids, user_id))
			{
				removed.push_back(user_id);
			}
		}

		// One edit, one notification per person: whoever this edit assigned
		// or removed hears that, and only that, whether or not they watch;
		// every other watcher hears "edited". `changes` is non-empty here
		// (the early return above), so the event is always written.
		std::vector<long long> own_kind = newly_assigned;
		own_kind.insert(own_kind.end(), removed.begin(), removed.end());
		const auto event_id    = record_event_locked(id, actor_id, "edited", own_kind);
		record_changes_locked(event_id, changes);
		// The event's own time, so every row this edit wrote carries one
		// instant.
		const auto occurred_at = m_dbo.load<task_event_record>(event_id)->occurred_at;
		notify_locked(id, actor_id, "assigned", event_id, 0, occurred_at, newly_assigned);
		notify_locked(id, actor_id, "unassigned", event_id, 0, occurred_at, removed);

		// Read the row back while the transaction (and hence the assignee
		// query inside entry_from_locked) is still open. Its version field is
		// NOT yet the post-write value — see below — so it gets patched once
		// that is known.
		m_dbo.flush();
		auto after = entry_from_locked(row);

		guard->commit();

		// Wt::Dbo bumps a dbo's in-memory version from
		// Transaction::Impl::commit()'s post-commit transactionDone(true)
		// callback, not at flush() (which only writes the row) and not at
		// the point entry_from_locked() ran above. row.version() is a plain
		// field read, not a query, so this needs no transaction of its own —
		// unlike the assignee lookup, which already happened before commit.
		after.version = row.version();

		// Auto-watch, after the commit rather than inside it — see create_task's
		// comment for the same reason.
		for(const auto user_id: newly_assigned)
		{
			consider_auto_watch(user_id, id, /*on_create=*/false);
		}
		return after;
	}

	std::expected<task_entry, task_error> task_db::move_task(long long id,
	                                                          status    new_status,
	                                                          int       target_index,
	                                                          int       expected_version,
	                                                          long long actor_id)
	{
		auto guard = db::begin_immediate(*m_conn, m_dbo);
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto                 row = m_dbo.find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::unexpected{task_error::not_found};
		}
		if(row.version() != expected_version)
		{
			return std::unexpected{task_error::stale};
		}

		// The tasks THIS one blocks, and whether each is blocked right now.
		// Sampled before the status changes, because that is the only moment
		// the "before" answer exists. Empty for the overwhelming majority of
		// moves — a task that blocks nothing samples nothing.
		const auto dependents     = dependents_of_locked(id);
		const auto blocked_before = sample_blocked_locked(dependents);
		const std::string moved_title = row->title;

		const std::string old_status = row->status_name;
		const std::string new_name{to_string(new_status)};

		row.modify()->status_name = new_name;
		// Only the DESTINATION column is renumbered. On a cross-column move
		// this leaves a gap in the source column's sort_order sequence
		// (0,1,3,... where the moved card's 2 used to be) rather than closing
		// it up — harmless, since sort_order is advisory and list_tasks()
		// falls back to id on a tie, and cheaper than a second renumber pass
		// for a column nobody is looking at right now.
		renumber_column_locked(new_status, id, target_index);

		// The event is recorded even when the column is unchanged (a reorder
		// within one column is still a move someone may need to account for).
		const auto event_id = record_event_locked(id, actor_id, "moved");
		if(old_status != new_name)
		{
			record_changes_locked(event_id, {field_change_entry{"status", old_status, new_name}});
		}

		m_dbo.flush();

		// Moving into or out of Done is what changes a dependent's answer.
		//
		// AFTER the flush, and that ordering is load-bearing: the helper
		// re-reads task_record through is_blocked_locked, and the new
		// status_name has to be in the database for that read to see it.
		// Called before the flush, this would recompute against the OLD
		// status, find no change, and write nothing at all -- a silent
		// no-op, not a crash.
		//
		// Still inside the transaction: if the commit below fails, the
		// notification goes with the move that would have caused it.
		record_blocking_transitions_locked(dependents, blocked_before, actor_id, moved_title);

		auto after = entry_from_locked(row);

		guard->commit();

		// See the matching comment in update_task: row.version() only
		// reflects the post-write value once the transaction that saved it
		// has committed, and reading it needs no transaction of its own.
		after.version = row.version();
		return after;
	}

	std::vector<task_event_entry> task_db::events_for(long long task_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		// Ordered by insertion order (id), not by timestamp: id is monotonic
		// by construction, but occurred_at is a wall-clock read and a wall
		// clock can step backwards — an NTP correction, a VM resume, a
		// manual fix. The two only disagree when that has happened, which is
		// exactly when insertion order is the more trustworthy of the two.
		// Matches the sibling precedent, auth::user_db::events_for
		// (src/auth/user_db.cpp), which orders by id alone for the same
		// reason.
		auto rows = m_dbo.find<task_event_record>()
		              .where("task_id = ?")
		              .bind(task_id)
		              .orderBy("id")
		              .resultList();

		std::vector<task_event_entry> out;
		for(const auto& row: rows)
		{
			task_event_entry e;
			e.id          = row.id();
			e.task_id     = row->task_id;
			e.actor_id    = row->actor_id;
			e.event_type  = row->event_type;
			e.occurred_at = row->occurred_at;

			auto changes = m_dbo.find<task_field_change_record>()
			                 .where("event_id = ?")
			                 .bind(row.id())
			                 .orderBy("id")
			                 .resultList();
			for(const auto& c: changes)
			{
				e.changes.push_back(field_change_entry{c->field_name, c->old_value, c->new_value});
			}
			out.push_back(std::move(e));
		}

		t.commit();
		return out;
	}

	std::vector<blocker_entry> task_db::blockers_of(long long task_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto links = m_dbo.find<task_blocker_record>()
		               .where("blocked_task_id = ?")
		               .bind(task_id)
		               .orderBy("id")
		               .resultList();

		std::vector<blocker_entry> out;
		for(const auto& link: links)
		{
			auto row = m_dbo.find<task_record>().where("id = ?").bind(link->blocker_task_id).resultValue();
			if(!row)
			{
				// Tasks are archived, never deleted, so this cannot happen
				// today. Skipping rather than emitting a titleless row: unlike
				// all_attachments, where a missing task would hide the very
				// file a takedown is looking for, a link to a task that does
				// not exist blocks nothing and has nothing to show.
				continue;
			}
			blocker_entry e;
			e.id          = link->blocker_task_id;
			e.title       = row->title;
			e.is_archived = row->is_archived;
			// entry_from_locked's own fallback, and for its reason: an
			// unparseable status is a database this code cannot speak for,
			// and todo is the column a reader will look in first.
			e.task_status = status_from_string(row->status_name).value_or(status::todo);
			out.push_back(std::move(e));
		}
		t.commit();
		return out;
	}

	std::map<long long, std::vector<long long>> task_db::live_blockers()
	{
		Wt::Dbo::Transaction t{m_dbo};

		// Every task's state first, in one query, so the link loop below asks
		// no questions of the database at all.
		std::map<long long, bool> satisfied;
		for(const auto& row: m_dbo.find<task_record>().resultList())
		{
			satisfied[row.id()] = satisfies_blocker(*row);
		}

		std::map<long long, std::vector<long long>> out;
		for(const auto& link: m_dbo.find<task_blocker_record>().orderBy("id").resultList())
		{
			const auto state = satisfied.find(link->blocker_task_id);
			if(state == satisfied.end() || state->second)
			{
				continue; // gone, Done or archived — not standing in anything's way
			}
			out[link->blocked_task_id].push_back(link->blocker_task_id);
		}
		t.commit();
		return out;
	}

	std::map<long long, int> task_db::holding_up()
	{
		Wt::Dbo::Transaction t{m_dbo};

		std::map<long long, bool> satisfied;
		std::map<long long, bool> archived;
		for(const auto& row: m_dbo.find<task_record>().resultList())
		{
			satisfied[row.id()] = satisfies_blocker(*row);
			archived[row.id()]  = row->is_archived;
		}

		std::map<long long, int> out;
		for(const auto& link: m_dbo.find<task_blocker_record>().resultList())
		{
			const auto blocker   = satisfied.find(link->blocker_task_id);
			const auto dependent = archived.find(link->blocked_task_id);
			if(blocker == satisfied.end() || blocker->second || dependent == archived.end() ||
			   dependent->second)
			{
				continue;
			}
			++out[link->blocker_task_id];
		}
		t.commit();
		return out;
	}

	std::map<long long, Wt::WDateTime> task_db::finished_at()
	{
		using row = std::tuple<long long, Wt::WDateTime>;
		Wt::Dbo::Transaction t{m_dbo};
		// Ordered by event id, so the last assignment per task is its LAST
		// move into Done — insertion order, for events_for's reason: a wall
		// clock can step backwards, ids cannot.
		const auto rows = m_dbo
		                    .query<row>("select e.task_id, e.occurred_at from task_event e "
		                                "join task_field_change c on c.event_id = e.id")
		                    .where("c.field_name = 'status' and c.new_value = ?")
		                    .bind(std::string{to_string(status::done)})
		                    .orderBy("e.id")
		                    .resultList();
		std::map<long long, Wt::WDateTime> out;
		for(const auto& r: rows)
		{
			out[std::get<0>(r)] = std::get<1>(r);
		}
		t.commit();
		return out;
	}

	bool task_db::is_blocked_locked(long long task_id)
	{
		auto links = m_dbo.find<task_blocker_record>()
		               .where("blocked_task_id = ?")
		               .bind(task_id)
		               .resultList();
		for(const auto& link: links)
		{
			auto row = m_dbo.find<task_record>().where("id = ?").bind(link->blocker_task_id).resultValue();
			if(!row)
			{
				continue;
			}
			if(!satisfies_blocker(*row))
			{
				return true;
			}
		}
		return false;
	}

	std::vector<long long> task_db::dependents_of_locked(long long blocker_id)
	{
		std::vector<long long> out;
		auto links = m_dbo.find<task_blocker_record>()
		               .where("blocker_task_id = ?")
		               .bind(blocker_id)
		               .orderBy("id")
		               .resultList();
		for(const auto& link: links)
		{
			out.push_back(link->blocked_task_id);
		}
		return out;
	}

	bool task_db::blocks_transitively_locked(long long from, long long to)
	{
		// Walking forward along "X blocks Y": adding "blocker blocks blocked"
		// closes a loop exactly when `blocked` already blocks `blocker`.
		std::set<long long>    seen{from};
		std::vector<long long> frontier{from};
		while(!frontier.empty())
		{
			const long long current = frontier.back();
			frontier.pop_back();
			for(const long long next: dependents_of_locked(current))
			{
				if(next == to)
				{
					return true;
				}
				if(seen.insert(next).second)
				{
					frontier.push_back(next);
				}
			}
		}
		return false;
	}

	std::map<long long, bool> task_db::sample_blocked_locked(const std::vector<long long>& ids)
	{
		std::map<long long, bool> out;
		for(const long long id: ids)
		{
			out[id] = is_blocked_locked(id);
		}
		return out;
	}

	void task_db::record_blocking_transitions_locked(const std::vector<long long>&    affected,
	                                                 const std::map<long long, bool>& before,
	                                                 long long                        actor_id,
	                                                 const std::string&               subject_title)
	{
		for(const long long id: affected)
		{
			// Frozen: an archived task's history stops, and telling its
			// watchers about work nobody can pick up is noise.
			if(task_is_archived_locked(id))
			{
				continue;
			}

			const auto was = before.find(id);
			if(was == before.end())
			{
				continue; // never sampled — not this write's business
			}

			const bool now = is_blocked_locked(id);
			if(now == was->second)
			{
				continue;
			}

			const auto event_id = record_event_locked(id, actor_id, now ? "blocked" : "unblocked");
			// The blocker's title goes in new_value when it started blocking
			// and old_value when it stopped, so the timeline reads as a
			// gain or a loss the same way every other field change does.
			record_changes_locked(event_id,
			                      {now ? field_change_entry{"blocker", "", subject_title}
			                           : field_change_entry{"blocker", subject_title, ""}});
		}
	}

	std::expected<void, task_error>
	task_db::add_blocker(long long blocked_id, long long blocker_id, long long actor_id)
	{
		if(blocked_id == blocker_id)
		{
			return std::unexpected{task_error::blocker_self};
		}
		// The write lock before the reads, as every other guarded write here
		// does: the check-then-insert below is only atomic under BEGIN
		// IMMEDIATE, and a caller already holding a transaction gets a
		// refusal rather than an unprotected guard.
		auto guard = db::begin_immediate(*m_conn, m_dbo);
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto blocked = m_dbo.find<task_record>().where("id = ?").bind(blocked_id).resultValue();
		auto blocker = m_dbo.find<task_record>().where("id = ?").bind(blocker_id).resultValue();
		if(!blocked || !blocker)
		{
			return std::unexpected{task_error::not_found};
		}
		if(blocked->is_archived)
		{
			return std::unexpected{task_error::archived};
		}
		if(satisfies_blocker(*blocker))
		{
			return std::unexpected{task_error::blocker_satisfied};
		}

		auto existing = m_dbo.find<task_blocker_record>()
		                  .where("blocked_task_id = ? and blocker_task_id = ?")
		                  .bind(blocked_id)
		                  .bind(blocker_id)
		                  .resultValue();
		if(existing)
		{
			return std::unexpected{task_error::blocker_exists};
		}

		if(blocks_transitively_locked(blocked_id, blocker_id))
		{
			return std::unexpected{task_error::blocker_cycle};
		}

		const auto before = sample_blocked_locked({blocked_id});

		auto link             = std::make_unique<task_blocker_record>();
		link->blocked_task_id = blocked_id;
		link->blocker_task_id = blocker_id;
		m_dbo.add(std::move(link));
		m_dbo.flush();

		const auto event_id = record_event_locked(blocked_id, actor_id, "blocker_added");
		record_changes_locked(event_id, {field_change_entry{"blocker", "", blocker->title}});

		record_blocking_transitions_locked({blocked_id}, before, actor_id, blocker->title);

		guard->commit();
		return {};
	}

	std::expected<void, task_error>
	task_db::remove_blocker(long long blocked_id, long long blocker_id, long long actor_id)
	{
		auto guard = db::begin_immediate(*m_conn, m_dbo);
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto link = m_dbo.find<task_blocker_record>()
		              .where("blocked_task_id = ? and blocker_task_id = ?")
		              .bind(blocked_id)
		              .bind(blocker_id)
		              .resultValue();
		if(!link)
		{
			return std::unexpected{task_error::not_found};
		}
		// Only the BLOCKED task's freeze applies. A blocker that has since
		// been archived is exactly the link somebody wants to clear.
		if(task_is_archived_locked(blocked_id))
		{
			return std::unexpected{task_error::archived};
		}

		// Read before the delete: after it, there is nothing to name.
		auto blocker = m_dbo.find<task_record>().where("id = ?").bind(blocker_id).resultValue();
		const std::string title = blocker ? blocker->title : std::string{};

		const auto before = sample_blocked_locked({blocked_id});

		link.remove();
		m_dbo.flush();

		const auto event_id = record_event_locked(blocked_id, actor_id, "blocker_removed");
		record_changes_locked(event_id, {field_change_entry{"blocker", title, ""}});

		record_blocking_transitions_locked({blocked_id}, before, actor_id, title);

		guard->commit();
		return {};
	}

	namespace
	{
		std::string bool_text(bool v) { return v ? "1" : "0"; }
	} // namespace

	namespace
	{
		// The one mapping from the stored row to what a screen reads.
		settings_entry settings_of(const task_settings_record& row)
		{
			return settings_entry{.allow_member_move_columns    = row.allow_member_move_columns,
			                      .allow_self_assign_unassigned = row.allow_self_assign_unassigned,
			                      .allow_self_assign_assigned   = row.allow_self_assign_assigned,
			                      .allow_abandon                = row.allow_abandon,
			                      .allow_member_edit_details    = row.allow_member_edit_details,
			                      .max_attachment_mb            = row.max_attachment_mb};
		}
	} // namespace

	settings_entry task_db::settings()
	{
		// Deliberately never writes, even though the row may not exist yet.
		// The brief this shipped from had this find-or-create like
		// update_settings() below, but settings() runs on every board
		// render, under a plain deferred transaction — the read
		// (m_dbo.find<...>()) does not see the row, and would then insert
		// one. Two connections calling this for the very first time can each
		// see no row, each decide to insert, and both succeed under a
		// deferred BEGIN, because a SHARED read lock does not block another
		// connection's own SHARED read: this is exactly the check-then-write
		// race db/immediate_sqlite3.hpp exists to warn about, and it breaks
		// "one row, enforced single by construction" the moment it happens.
		// So: return the all-permissive defaults when absent, and leave
		// materialising the row to update_settings(), the one place that
		// already has to pay for BEGIN IMMEDIATE because it is a genuine
		// read-then-write.
		Wt::Dbo::Transaction t{m_dbo};

		auto row = m_dbo.find<task_settings_record>().orderBy("id").limit(1).resultValue();
		if(!row)
		{
			t.commit();
			return settings_entry{};
		}

		const auto s = settings_of(*row);
		t.commit();
		return s;
	}

	std::expected<std::size_t, task_error> task_db::update_settings(const settings_entry&                requested,
	                                                                 long long                            actor_id,
	                                                                 const std::optional<settings_entry>& seen)
	{
		// Read-then-write: find the single row (or decide there isn't one
		// yet) and then write it, so — like delete_type() — it takes
		// BEGIN IMMEDIATE before its read and refuses if the caller already
		// holds a transaction, rather than run that guard unprotected: two
		// callers racing to materialise the row for the first time under a
		// plain deferred transaction could each see no row and each insert
		// one.
		//
		// Refusing returns task_error::nested_transaction now, not a bare 0
		// — see the header comment on why 0 used to mean two different
		// things and the settings screen is the first caller that must
		// tell them apart.
		auto guard = db::begin_immediate(*m_conn, m_dbo);
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto row = m_dbo.find<task_settings_record>().orderBy("id").limit(1).resultValue();
		if(!row)
		{
			row = m_dbo.add(std::make_unique<task_settings_record>());
		}

		// What this save means: every field the caller's screen changed, and
		// for the rest whatever is stored NOW (see the header on `seen`).
		settings_entry next = requested;
		if(seen.has_value())
		{
			const auto stored = settings_of(*row);
			for(const auto member: {&settings_entry::allow_member_move_columns, &settings_entry::allow_self_assign_unassigned,
			                        &settings_entry::allow_self_assign_assigned, &settings_entry::allow_abandon,
			                        &settings_entry::allow_member_edit_details})
			{
				if(requested.*member == (*seen).*member)
				{
					next.*member = stored.*member;
				}
			}
			if(requested.max_attachment_mb == seen->max_attachment_mb)
			{
				next.max_attachment_mb = stored.max_attachment_mb;
			}
		}

		std::size_t changed = 0;
		// Appends one settings_event row and bumps `changed`. Does NOT touch
		// `row` — every write below is its own `row.modify()->field = …;`
		// temporary, per the rule at update_task's mutator comment above:
		// row.modify() returns Wt::Dbo::ptr<C>::mutator, a proxy whose
		// destructor calls setDirty(), and binding that return value to a
		// name (as an earlier version of THIS function did, matching the
		// bug that cost update_task a Critical) lets it outlive t.commit()
		// and re-dirty the row after its own transaction has already
		// closed, so the next query on this session silently re-runs the
		// write outside any caller's knowledge.
		const auto record_text = [&](const char* name, std::string was, std::string wanted) {
			auto event         = std::make_unique<task_settings_event_record>();
			event->actor_id    = actor_id;
			event->field_name  = name;
			event->old_value   = std::move(was);
			event->new_value   = std::move(wanted);
			event->occurred_at = Wt::WDateTime::currentDateTime();
			m_dbo.add(std::move(event));
			++changed;
		};
		const auto record = [&](const char* name, bool was, bool wanted) {
			record_text(name, bool_text(was), bool_text(wanted));
		};

		if(row->allow_member_move_columns != next.allow_member_move_columns)
		{
			record("allow_member_move_columns", row->allow_member_move_columns, next.allow_member_move_columns);
			row.modify()->allow_member_move_columns = next.allow_member_move_columns;
		}
		if(row->allow_self_assign_unassigned != next.allow_self_assign_unassigned)
		{
			record("allow_self_assign_unassigned",
			       row->allow_self_assign_unassigned,
			       next.allow_self_assign_unassigned);
			row.modify()->allow_self_assign_unassigned = next.allow_self_assign_unassigned;
		}
		if(row->allow_self_assign_assigned != next.allow_self_assign_assigned)
		{
			record("allow_self_assign_assigned", row->allow_self_assign_assigned, next.allow_self_assign_assigned);
			row.modify()->allow_self_assign_assigned = next.allow_self_assign_assigned;
		}
		if(row->allow_abandon != next.allow_abandon)
		{
			record("allow_abandon", row->allow_abandon, next.allow_abandon);
			row.modify()->allow_abandon = next.allow_abandon;
		}
		if(row->allow_member_edit_details != next.allow_member_edit_details)
		{
			record("allow_member_edit_details", row->allow_member_edit_details, next.allow_member_edit_details);
			row.modify()->allow_member_edit_details = next.allow_member_edit_details;
		}
		if(row->max_attachment_mb != next.max_attachment_mb)
		{
			record_text("max_attachment_mb", std::to_string(row->max_attachment_mb),
			            std::to_string(next.max_attachment_mb));
			row.modify()->max_attachment_mb = next.max_attachment_mb;
		}

		guard->commit();
		return changed;
	}

	std::vector<task_db::settings_event_entry> task_db::settings_events()
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto rows = m_dbo.find<task_settings_event_record>().orderBy("id").resultList();

		std::vector<settings_event_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(settings_event_entry{
			  row->actor_id, row->field_name, row->old_value, row->new_value, row->occurred_at});
		}
		t.commit();
		return out;
	}
} // namespace tasks
