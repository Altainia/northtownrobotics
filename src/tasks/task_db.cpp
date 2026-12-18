#include "task_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <algorithm>
#include <limits>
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
			return blocker_is_satisfied(row.is_archived, status_from_string(row.status_name).value_or(status::todo));
		}
	} // namespace

	namespace
	{
		bool table_exists(Wt::Dbo::Session& session, const std::string& table)
		{
			return session.query<int>("select count(*) from sqlite_master where type = 'table' and name = ?")
			         .bind(table)
			         .resultValue() > 0;
		}

		// What createTables() writes for the two mapped rows, which
		// test_task_review compares column by column.
		constexpr const char* create_review_table          = "create table \"task_review\" ("
		                                                     "\"id\" integer primary key autoincrement, "
		                                                     "\"version\" integer not null, "
		                                                     "\"task_id\" bigint not null, "
		                                                     "\"entity_kind\" text not null, "
		                                                     "\"entity_id\" bigint not null)";
		constexpr const char* create_review_settings_table = "create table \"task_review_settings\" ("
		                                                     "\"id\" integer primary key autoincrement, "
		                                                     "\"version\" integer not null, "
		                                                     "\"review_type_id\" bigint not null)";

		// Additive, and guarded: each table is made only when it is not
		// there, so a database that already has it (a fresh one, whose
		// createTables() made it, or one a concurrent first open migrated) is
		// only stamped.
		void add_review_tables(Wt::Dbo::Session& session)
		{
			if(!table_exists(session, "task_review"))
			{
				session.execute(create_review_table);
			}
			if(!table_exists(session, "task_review_settings"))
			{
				session.execute(create_review_settings_table);
			}
		}

		// What createTables() writes for the two checklist rows, which
		// test_task_checklists compares column by column.
		constexpr const char* create_checklist_table      = "create table \"task_checklist\" ("
		                                                    "\"id\" integer primary key autoincrement, "
		                                                    "\"version\" integer not null, "
		                                                    "\"task_id\" bigint not null, "
		                                                    "\"name\" text not null, "
		                                                    "\"sort_order\" integer not null)";
		constexpr const char* create_checklist_item_table = "create table \"task_checklist_item\" ("
		                                                    "\"id\" integer primary key autoincrement, "
		                                                    "\"version\" integer not null, "
		                                                    "\"checklist_id\" bigint not null, "
		                                                    "\"task_id\" bigint not null, "
		                                                    "\"text\" text not null, "
		                                                    "\"sort_order\" integer not null, "
		                                                    "\"is_checked\" boolean not null, "
		                                                    "\"checked_by\" bigint not null, "
		                                                    "\"checked_at\" text)";

		// Additive and guarded, as add_review_tables.
		void add_checklist_tables(Wt::Dbo::Session& session)
		{
			if(!table_exists(session, "task_checklist"))
			{
				session.execute(create_checklist_table);
			}
			if(!table_exists(session, "task_checklist_item"))
			{
				session.execute(create_checklist_item_table);
			}
		}
	} // namespace

	std::vector<db::migrator::migration> task_migrations()
	{
		// In order; the last one's version is tasks_schema_version.
		return {db::migrator::migration{.version     = 2,
		                                .description = "task_review and task_review_settings: a review task "
		                                               "locked to its draft",
		                                .apply       = add_review_tables},
		        db::migrator::migration{.version     = 3,
		                                .description = "task_checklist and task_checklist_item: a task's checklists",
		                                .apply       = add_checklist_tables}};
	}

	namespace
	{
		// Once per thread for each database (db/shared_connection.hpp).
		void open_tasks(Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn)
		{
			// open_domain, not setConnection/mapClass/run by hand: it is what
			// keeps createTables() from running ahead of the migrator and
			// stranding this domain at version 0. See db/open.hpp.
			db::open_domain(
			  session, std::move(conn), "tasks",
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
				  session.mapClass<task_review_record>("task_review");
				  session.mapClass<task_review_settings_record>("task_review_settings");
				  session.mapClass<task_checklist_record>("task_checklist");
				  session.mapClass<task_checklist_item_record>("task_checklist_item");
			  },
			  task_migrations());

			// One link per task, and the lookup a draft's review task is found
			// by. Only the review writes insert a link, so neither can fail on
			// rows already present.
			{
				Wt::Dbo::Transaction t{session};
				session.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_task_review_task ON task_review (task_id)");
				session.execute("CREATE INDEX IF NOT EXISTS idx_task_review_item ON task_review (entity_kind, entity_id)");
				// A task's checklists, a checklist's items, and the board's
				// totals over a task's items.
				session.execute("CREATE INDEX IF NOT EXISTS idx_task_checklist_task ON task_checklist (task_id)");
				session.execute(
				  "CREATE INDEX IF NOT EXISTS idx_task_checklist_item_checklist ON task_checklist_item (checklist_id)");
				session.execute(
				  "CREATE INDEX IF NOT EXISTS idx_task_checklist_item_task ON task_checklist_item (task_id)");
				t.commit();
			}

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
			// Here rather than anywhere else because createTables() makes no
			// index of its own.
			//
			// task_event(task_id) and task_comment(task_id) are not uniqueness
			// guarantees: they are the lookups a task page's history and thread
			// run, one full table scan of each without them.
			// Guarded, not left to throw out of the constructor: on a database
			// that already holds duplicate task_watch / task_user_prefs /
			// task_blocker / task_notification rows (a file edited by hand, or
			// one an earlier development build wrote), CREATE UNIQUE INDEX
			// throws, and an exception out of this constructor fails every
			// visitor forever: task_db is constructed once per
			// session, so nobody could sign in until an operator intervened
			// blind. Catching lets the application start; logging (not silently
			// swallowing) is what lets that operator find and delete the
			// duplicates instead of guessing.
			try
			{
				Wt::Dbo::Transaction t{session};
				session.execute(
				  "CREATE UNIQUE INDEX IF NOT EXISTS idx_task_watch_user_task ON task_watch (user_id, task_id)");
				session.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_task_user_prefs_user ON task_user_prefs (user_id)");
				session.execute("CREATE INDEX IF NOT EXISTS idx_task_event_task_id ON task_event (task_id)");
				session.execute("CREATE INDEX IF NOT EXISTS idx_task_comment_task_id ON task_comment (task_id)");
				// The uniqueness guarantee behind add_blocker's own duplicate
				// check, exactly as idx_task_watch_user_task is: the application
				// check produces the typed error, the index is what makes it
				// true under two sessions racing.
				session.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_task_blocker_pair ON task_blocker "
				                "(blocked_task_id, blocker_task_id)");
				// The lookup every move and every archive runs to find the tasks
				// whose blocked-ness might have just changed. Not a uniqueness
				// guarantee — a blocker legitimately blocks many tasks.
				session.execute("CREATE INDEX IF NOT EXISTS idx_task_blocker_blocker ON task_blocker "
				                "(blocker_task_id)");
				// The guarantee behind notify_locked's insert-or-ignore: one
				// row per recipient per source, however often the write is
				// retried.
				session.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_task_notification_source ON "
				                "task_notification (user_id, event_id, comment_id, kind)");
				// Viewing a task marks that viewer's rows on it read.
				session.execute("CREATE INDEX IF NOT EXISTS idx_task_notification_user_task ON "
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
	} // namespace

	task_db::task_db(const std::string& db_path): m_shared{db_path, "tasks", open_tasks} {}

	int task_db::schema_version()
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           v = db::migrator::current_version(dbo(), "tasks");
		t.commit();
		return v;
	}

	bool task_db::in_transaction() const
	{
		return conn().in_transaction();
	}

	bool task_db::last_transaction_was_immediate() const
	{
		return conn().last_transaction_was_immediate();
	}

	long long task_db::transactions_opened() const
	{
		return conn().transactions_opened();
	}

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

		auto transaction = std::make_unique<Wt::Dbo::Transaction>(db.dbo());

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

	void task_db::transaction_scope::commit()
	{
		m_transaction->commit();
	}

	task_entry task_db::entry_from_locked(const Wt::Dbo::ptr<task_record>& row)
	{
		auto e   = entry_from_locked(row, {});
		e.review = review_of_locked(row.id());
		return e;
	}

	task_entry task_db::entry_from_locked(const Wt::Dbo::ptr<task_record>&      row,
	                                      const std::map<long long, review_of>& links)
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
		e.task_status = parsed_status.value_or(status::todo);
		e.title       = row->title;
		e.description = row->description;
		e.type_id     = row->type_id;
		e.start_date  = row->start_date;
		e.end_date    = row->end_date;
		e.sort_order  = row->sort_order;
		e.is_archived = row->is_archived;
		e.version     = row.version();

		auto assignees = dbo().find<task_assignee_record>().where("task_id = ?").bind(row.id()).resultList();
		for(const auto& a: assignees)
		{
			e.assignee_ids.push_back(a->user_id);
		}
		if(const auto link = links.find(row.id()); link != links.end())
		{
			e.review = link->second;
		}
		return e;
	}

	std::optional<review_of> task_db::review_of_locked(long long task_id)
	{
		const auto link = dbo().find<task_review_record>().where("task_id = ?").bind(task_id).resultValue();
		if(!link)
		{
			return std::nullopt;
		}
		return review_of{link->entity_kind, link->entity_id};
	}

	std::map<long long, review_of> task_db::review_links_locked()
	{
		std::map<long long, review_of> out;
		for(const auto& link: dbo().find<task_review_record>().resultList())
		{
			out.emplace(link->task_id, review_of{link->entity_kind, link->entity_id});
		}
		return out;
	}

	std::optional<task_entry> task_db::find_task(long long id)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 row = dbo().find<task_record>().where("id = ?").bind(id).resultValue();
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
		Wt::Dbo::Transaction t{dbo()};

		// Ordered by sort_order then id. sort_order is advisory and ties are
		// broken by id, so two cards that raced into the same position still
		// render in a stable, reproducible order.
		auto query = dbo().find<task_record>();
		if(!include_archived)
		{
			query.where("is_archived = 0");
		}
		auto rows = query.orderBy("sort_order, id").resultList();

		// Every review link in one read, not one lookup per card.
		const auto              links = review_links_locked();
		std::vector<task_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(entry_from_locked(row, links));
		}
		t.commit();
		return out;
	}

	namespace
	{
		// Whether an event of this type tells the task's watchers. "created"
		// tells nobody: inside create_task's transaction no one watches the task
		// yet (auto-watch runs after the commit), and its assignees get
		// "assigned" from create_task itself; "copied" is creation too
		// (copy_task's), with the same reasons. A checklist added, renamed or
		// deleted is history only: a checklist is the people working the task
		// keeping track, and a notice for each would be noise.
		constexpr bool notifies_watchers(std::string_view event_type)
		{
			return event_type != "created" && event_type != "copied" && event_type != "checklist_added" &&
			       event_type != "checklist_renamed" && event_type != "checklist_deleted";
		}
	} // namespace

	long long task_db::record_event_locked(long long task_id, long long actor_id, const std::string& event_type,
	                                       const std::vector<long long>& not_notified)
	{
		const auto occurred_at = Wt::WDateTime::currentDateTime();
		auto       event       = std::make_unique<task_event_record>();
		event->task_id         = task_id;
		event->actor_id        = actor_id;
		event->event_type      = event_type;
		event->occurred_at     = occurred_at;
		const auto p           = dbo().add(std::move(event));
		// flush() runs the pending INSERT so the auto-generated id is
		// populated on p before id() is read — see create_task's identical
		// comment. Without it, callers that pass this id straight into
		// record_changes_locked() (update_task, move_task) bind the
		// resulting task_field_change rows to the still-unset sentinel
		// instead of the real event id, so events_for()'s join on
		// event_id silently returns no changes for an event that has them.
		dbo().flush();
		const auto event_id = p.id();

		// Skipped by name (notifies_watchers) rather than left to an empty
		// watcher list, so a watch row written some other way could not turn
		// creation into a notice.
		if(notifies_watchers(event_type))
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

	void task_db::notify_locked(long long task_id, long long actor_id, const std::string& kind, long long event_id,
	                            long long comment_id, const Wt::WDateTime& at,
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
			dbo()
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
		Wt::Dbo::Transaction t{dbo()};
		const auto           id = create_task_locked(fields, actor_id);
		t.commit();
		raise_board_revision();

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

	long long task_db::create_task_locked(const create_fields& fields, long long actor_id)
	{
		auto row         = std::make_unique<task_record>();
		row->status_name = std::string{to_string(fields.status)};
		row->title       = fields.title;
		row->description = fields.description;
		row->type_id     = fields.type_id;
		row->start_date  = fields.start_date;
		row->end_date    = fields.end_date;
		row->created_at  = Wt::WDateTime::currentDateTime();

		const auto p = dbo().add(std::move(row));
		// Session::flush() runs the pending INSERT so the auto-generated id is
		// populated on p; without it, id() reads the still-unset sentinel
		// because a flush otherwise only happens before a query or a commit —
		// see content_db::add_page, add_robot, add_sponsor and add_event,
		// which all carry this same comment.
		dbo().flush();
		const auto id = p.id();

		for(const auto user_id: fields.assignee_ids)
		{
			auto link     = std::make_unique<task_assignee_record>();
			link->task_id = id;
			link->user_id = user_id;
			dbo().add(std::move(link));
		}

		const auto created_event = record_event_locked(id, actor_id, "created");
		// Each assignee hears they were given the task, whether or not they
		// will watch it; notify_locked leaves out the creator assigning
		// themselves.
		notify_locked(id, actor_id, "assigned", created_event, 0,
		              dbo().load<task_event_record>(created_event)->occurred_at, fields.assignee_ids);
		return id;
	}

	std::expected<long long, task_error> task_db::copy_task(const copy_request& request, long long actor_id)
	{
		// The write lock before the reads, so the copy holds the source as it
		// is at this write: a part changed, finished or deleted since a form
		// was drawn is read here, not taken from the form.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}
		// Outside the try: the watches below read them after the commit.
		create_fields fields;
		long long     id{0};
		try
		{
			const auto source = dbo().find<task_record>().where("id = ?").bind(request.source_id).resultValue();
			if(!source)
			{
				guard->rollback();
				return std::unexpected{task_error::not_found};
			}
			if(review_of_locked(request.source_id).has_value())
			{
				guard->rollback();
				return std::unexpected{task_error::review_locked};
			}

			fields.title  = request.title;
			fields.status = request.status;
			if(request.type && source->type_id != 0 &&
			   dbo().find<task_type_record>().where("id = ?").bind(source->type_id).resultValue())
			{
				fields.type_id = source->type_id;
			}
			if(request.description)
			{
				fields.description = source->description;
			}
			if(request.assignees)
			{
				for(const auto& a: dbo()
				                     .find<task_assignee_record>()
				                     .where("task_id = ?")
				                     .bind(request.source_id)
				                     .orderBy("id")
				                     .resultList())
				{
					if(std::ranges::contains(request.eligible_assignees, a->user_id) &&
					   !std::ranges::contains(fields.assignee_ids, a->user_id))
					{
						fields.assignee_ids.push_back(a->user_id);
					}
				}
			}

			id = create_task_locked(fields, actor_id);

			if(request.checklists)
			{
				// A new task has none, so the limit holds while the source's
				// does; a source past it is a fault, never a partial copy.
				const auto count = dbo()
				                     .query<int>("select count(*) from task_checklist where task_id = ?")
				                     .bind(request.source_id)
				                     .resultValue();
				if(count < 0 || static_cast<std::size_t>(count) > checklists_per_task_max)
				{
					std::cerr << "task_db: copy_task: task " << request.source_id << " holds " << count
					          << " checklists, past the limit\n";
					guard->rollback();
					return std::unexpected{task_error::failed};
				}
				copy_checklists_locked(request.source_id, id);
			}

			if(request.blockers)
			{
				// Only the live ones, as add_blocker allows: a finished blocker
				// would be satisfied the moment it was written. Each with
				// add_blocker's own event, and no "blocked": the copy was never
				// unblocked.
				for(const auto& link: dbo()
				                        .find<task_blocker_record>()
				                        .where("blocked_task_id = ?")
				                        .bind(request.source_id)
				                        .orderBy("id")
				                        .resultList())
				{
					const auto blocker = dbo().find<task_record>().where("id = ?").bind(link->blocker_task_id).resultValue();
					if(!blocker || satisfies_blocker(*blocker))
					{
						continue;
					}
					auto copied             = std::make_unique<task_blocker_record>();
					copied->blocked_task_id = id;
					copied->blocker_task_id = link->blocker_task_id;
					dbo().add(std::move(copied));
					dbo().flush();
					record_changes_locked(record_event_locked(id, actor_id, "blocker_added"),
					                      {field_change_entry{"blocker", "", blocker->title}});
				}
			}

			record_changes_locked(record_event_locked(id, actor_id, "copied"),
			                      {field_change_entry{"copied_from", "", std::to_string(request.source_id)}});

			dbo().flush();
			guard->commit();
		}
		catch(const Wt::Dbo::Exception& e)
		{
			std::cerr << "task_db: copy_task failed: " << e.what() << "\n";
			// Flushes what is queued, rolls back, and forgets the session's
			// changes, so no later transaction writes them.
			guard->rollback();
			return std::unexpected{task_error::failed};
		}

		// The copy is committed from here on: nothing below may answer a
		// refusal, or a second press would make a second copy.
		raise_board_revision();
		// After the commit, as create_task's: consider_auto_watch opens its
		// own transaction. A watch that fails is logged and the copy answered,
		// leaving a task with fewer watchers, which is recoverable by hand.
		// Each on its own, so one that fails does not cost the others.
		after_review_commit("watching a copied task", [&] { consider_auto_watch(actor_id, id, /*on_create=*/true); });
		for(const auto user_id: fields.assignee_ids)
		{
			after_review_commit("watching a copied task",
			                    [&] { consider_auto_watch(user_id, id, /*on_create=*/false); });
		}
		return id;
	}

	std::expected<task_entry, task_error> task_db::archive_task(long long id, int expected_version,
	                                                            long long                          actor_id,
	                                                            const std::optional<archive_note>& note)
	{
		return set_archived_flag(id, true, expected_version, actor_id, note);
	}

	std::expected<task_entry, task_error> task_db::unarchive_task(long long id, int expected_version,
	                                                              long long actor_id)
	{
		return set_archived_flag(id, false, expected_version, actor_id, std::nullopt);
	}

	std::expected<task_entry, task_error> task_db::set_archived_flag(long long id, bool archived,
	                                                                 int expected_version, long long actor_id,
	                                                                 const std::optional<archive_note>& note)
	{
		// Built exactly as move_task above is, and for the same reasons: the
		// read-compare-write needs BEGIN IMMEDIATE to be atomic, and a
		// caller who already holds a transaction gets a refusal rather than
		// an unprotected guard.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto row = dbo().find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::unexpected{task_error::not_found};
		}
		// Both directions: a review task is archived only by close_review,
		// and a closed review stays closed (the next submit makes a new one).
		if(review_of_locked(id).has_value())
		{
			return std::unexpected{task_error::review_locked};
		}
		if(row.version() != expected_version)
		{
			return std::unexpected{task_error::stale};
		}

		const auto posted = apply_archive_locked(row, archived, actor_id, note);

		auto after = entry_from_locked(row);

		guard->commit();
		raise_board_revision();

		// After the commit, because engage_watch opens its own transaction.
		// A no-op when no note was written (a zero id), which covers a blank
		// body as well as no note at all.
		engage_watches_for_comment(id, actor_id, posted);

		// See move_task: row.version() only reflects the post-write value
		// once the transaction that saved it has committed.
		after.version = row.version();
		return after;
	}

	task_db::posted_comment task_db::apply_archive_locked(Wt::Dbo::ptr<task_record>& row, bool archived,
	                                                      long long                          actor_id,
	                                                      const std::optional<archive_note>& note)
	{
		const long long   id             = row.id();
		const auto        dependents     = dependents_of_locked(id);
		const auto        blocked_before = sample_blocked_locked(dependents);
		const std::string subject_title  = row->title;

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

		dbo().flush();

		// Archiving satisfies every link this task stands in; unarchiving
		// reinstates them. After the flush, for the reason move_task's own
		// placement comment gives: is_blocked_locked re-reads task_record,
		// and is_archived has to be in the database for that read to see
		// it. Before the flush this writes nothing and reports nothing.
		record_blocking_transitions_locked(dependents, blocked_before, actor_id, subject_title);
		return posted;
	}

	std::vector<task_entry> task_db::list_archived_tasks()
	{
		Wt::Dbo::Transaction t{dbo()};

		auto rows = dbo().find<task_record>().where("is_archived = 1").orderBy("sort_order, id").resultList();

		const auto              links = review_links_locked();
		std::vector<task_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(entry_from_locked(row, links));
		}
		t.commit();
		return out;
	}

	std::vector<task_type_entry> task_db::list_types()
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 rows = dbo().find<task_type_record>().orderBy("name").resultList();

		std::vector<task_type_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(task_type_entry{row.id(), row->name, row->color});
		}
		t.commit();
		return out;
	}

	std::expected<long long, task_type_error> task_db::create_type(const std::string& name, const std::string& color)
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

		check_then_write t{conn(), dbo()}; // the write lock first: see check_then_write

		// Checked inside the transaction, which holds the write lock from its
		// start (check_then_write): a deferred read here could not promote
		// to the insert while another session wrote, and SQLite's immediate
		// SQLITE_BUSY ended the session.
		auto existing = dbo().find<task_type_record>().resultList();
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
		const auto p = dbo().add(std::move(row));
		// flush() runs the pending INSERT so the auto-generated id is
		// populated on p; without it, id() reads the still-unset sentinel —
		// see create_task's identical comment.
		dbo().flush();
		const auto id = p.id();
		t.commit();
		raise_board_revision();
		return id;
	}

	std::expected<void, task_type_error> task_db::update_type(long long id, const std::string& name,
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

		check_then_write t{conn(), dbo()}; // the write lock first: see check_then_write
		auto             row = dbo().find<task_type_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::unexpected{task_type_error::not_found};
		}

		auto existing = dbo().find<task_type_record>().where("id != ?").bind(id).resultList();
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
		raise_board_revision();
		return {};
	}

	bool task_db::delete_type(long long id)
	{
		// Read-then-write: the type is read, then every task carrying it is
		// re-pointed to type_id 0. Without the write lock taken first here,
		// a task could pick up this type between the read and the commit and
		// be left pointing at a row this call is about to remove — the same
		// hazard update_task() and move_task() close the same way.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return false;
		}
		auto row = dbo().find<task_type_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return false;
		}

		auto tasks_of_type = dbo().find<task_record>().where("type_id = ?").bind(id).resultList();
		for(auto task: tasks_of_type)
		{
			task.modify()->type_id = 0;
		}
		row.remove();

		guard->commit();
		raise_board_revision();
		return true;
	}

	std::size_t task_db::purge_assignments_for_user(long long user_id)
	{
		check_then_write t{conn(), dbo()}; // the write lock first: see check_then_write
		auto             rows    = dbo().find<task_assignee_record>().where("user_id = ?").bind(user_id).resultList();
		std::size_t      removed = 0;
		for(auto row: rows)
		{
			row.remove();
			++removed;
		}
		t.commit();
		raise_board_revision();
		return removed;
	}

	void purge_assignments_on(Wt::Dbo::Session& session, long long user_id)
	{
		// Raw SQL, not a mapped query: `session` is the CALLER's own session
		// (auth::user_db's dbo(), reached through the removal hook), which
		// has never called mapClass<task_assignee_record>() and has no idea
		// the type exists. Session::execute() needs no mapping — it is SQL
		// text against whatever tables the connection's file actually has.
		// See this function's header comment, and
		// task_db::purge_assignments_for_user's, for why it must be this
		// session and not a second connection.

		// Which tasks are affected must be read BEFORE the delete, or there
		// is nothing left to name.
		const auto affected =
		  session.query<long long>("select task_id from task_assignee where user_id = ?").bind(user_id).resultList();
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
		const std::string now = Wt::WDateTime::currentDateTime().toString("yyyy-MM-ddThh:mm:ss.zzz").toUTF8();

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

		// Inside the caller's transaction, so a board that loads before it
		// commits still draws the assignment: the caller raises it again once
		// the removal has committed (account_manage's delete).
		raise_board_revision();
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

	void task_db::record_changes_locked(long long event_id, const std::vector<field_change_entry>& changes)
	{
		for(const auto& c: changes)
		{
			auto row        = std::make_unique<task_field_change_record>();
			row->event_id   = event_id;
			row->field_name = c.field_name;
			row->old_value  = c.old_value;
			row->new_value  = c.new_value;
			dbo().add(std::move(row));
		}
	}

	void task_db::renumber_column_locked(status column, long long moved_id, int target_index)
	{
		auto rows = dbo()
		              .find<task_record>()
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

		auto moved = dbo().find<task_record>().where("id = ?").bind(moved_id).resultValue();

		// Clamp rather than reject. An out-of-range index means the caller's
		// board was stale about the column's length, which is the ordinary
		// case on a shared board and not worth refusing a move over.
		const int clamped = std::max(0, std::min(target_index, static_cast<int>(ordered.size())));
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
			dbo().execute("update \"task\" set \"sort_order\" = ? where \"id\" = ?").bind(place).bind(row.id());
			row.reread();
		}
	}

	std::expected<task_entry, task_error> task_db::update_task(long long id, const update_fields& fields,
	                                                           int expected_version, long long actor_id)
	{
		// The write lock must be taken before the version read, not after —
		// see db::immediate_sqlite3. If a caller already holds a transaction
		// we cannot take it first, so we do not act at all.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto row = dbo().find<task_record>().where("id = ?").bind(id).resultValue();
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
		// A review task's fields and assignees move only with its draft.
		if(review_of_locked(id).has_value())
		{
			return std::unexpected{task_error::review_locked};
		}
		if(row.version() != expected_version)
		{
			// Nothing is written. The transaction commits when `t` goes out
			// of scope (Wt::Dbo commits unless an exception is in flight),
			// which is harmless with nothing written.
			return std::unexpected{task_error::stale};
		}

		bool       card_changed   = false;
		const auto newly_assigned = apply_update_locked(row, fields, actor_id, &card_changed);
		if(!newly_assigned.has_value())
		{
			auto unchanged = entry_from_locked(row);
			guard->commit();
			unchanged.version = row.version();
			return unchanged;
		}

		// Read the row back while the transaction (and hence the assignee
		// query inside entry_from_locked) is still open. Its version field is
		// NOT yet the post-write value — see below — so it gets patched once
		// that is known.
		dbo().flush();
		auto after = entry_from_locked(row);

		guard->commit();
		// The description and the start date are not on the card.
		if(card_changed)
		{
			raise_board_revision();
		}

		// Wt::Dbo bumps a dbo's in-memory version from
		// Transaction::Impl::commit()'s post-commit transactionDone(true)
		// callback, not at flush() (which only writes the row) and not at
		// the point entry_from_locked() ran above. row.version() is a plain
		// field read, not a query, so this needs no transaction of its own —
		// unlike the assignee lookup, which already happened before commit.
		after.version = row.version();

		// Auto-watch, after the commit rather than inside it — see create_task's
		// comment for the same reason.
		for(const auto user_id: *newly_assigned)
		{
			consider_auto_watch(user_id, id, /*on_create=*/false);
		}
		return after;
	}

	std::optional<std::vector<long long>> task_db::apply_update_locked(Wt::Dbo::ptr<task_record>& row,
	                                                                   const update_fields&       fields,
	                                                                   long long actor_id, bool* card_changed)
	{
		const long long id     = row.id();
		const auto      before = entry_from_locked(row);

		std::vector<field_change_entry> changes;
		const auto                      note = [&changes](const char* name, std::string old_v, std::string new_v) {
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
			return std::nullopt;
		}
		if(card_changed != nullptr)
		{
			// What a board card draws of these: its title, its type, its due
			// date and its people.
			*card_changed = std::ranges::any_of(changes, [](const field_change_entry& c) {
				return c.field_name == "title" || c.field_name == "type_id" || c.field_name == "end_date" ||
				       c.field_name == "assignees";
			});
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
		auto existing = dbo().find<task_assignee_record>().where("task_id = ?").bind(id).resultList();
		for(auto link: existing)
		{
			link.remove();
		}
		for(const auto user_id: fields.assignee_ids)
		{
			auto link     = std::make_unique<task_assignee_record>();
			link->task_id = id;
			link->user_id = user_id;
			dbo().add(std::move(link));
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
		const auto event_id = record_event_locked(id, actor_id, "edited", own_kind);
		record_changes_locked(event_id, changes);
		// The event's own time, so every row this edit wrote carries one
		// instant.
		const auto occurred_at = dbo().load<task_event_record>(event_id)->occurred_at;
		notify_locked(id, actor_id, "assigned", event_id, 0, occurred_at, newly_assigned);
		notify_locked(id, actor_id, "unassigned", event_id, 0, occurred_at, removed);
		return newly_assigned;
	}

	std::expected<task_entry, task_error> task_db::move_task(long long id, status new_status, int target_index,
	                                                         int expected_version, long long actor_id)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto row = dbo().find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::unexpected{task_error::not_found};
		}
		// A review task's column moves only with its draft, a reorder within
		// the column included (a drag is this call too).
		if(review_of_locked(id).has_value())
		{
			return std::unexpected{task_error::review_locked};
		}
		if(row.version() != expected_version)
		{
			return std::unexpected{task_error::stale};
		}

		apply_move_locked(row, new_status, target_index, actor_id);

		auto after = entry_from_locked(row);

		guard->commit();
		raise_board_revision();

		// See the matching comment in update_task: row.version() only
		// reflects the post-write value once the transaction that saved it
		// has committed, and reading it needs no transaction of its own.
		after.version = row.version();
		return after;
	}

	void task_db::apply_move_locked(Wt::Dbo::ptr<task_record>& row, status new_status, int target_index,
	                                long long actor_id)
	{
		const long long id = row.id();

		// The tasks THIS one blocks, and whether each is blocked right now.
		// Sampled before the status changes, because that is the only moment
		// the "before" answer exists. Empty for the overwhelming majority of
		// moves — a task that blocks nothing samples nothing.
		const auto        dependents     = dependents_of_locked(id);
		const auto        blocked_before = sample_blocked_locked(dependents);
		const std::string moved_title    = row->title;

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

		dbo().flush();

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
	}

	// ── Review tasks ────────────────────────────────────────────────────

	namespace
	{
		// The name and colour a review type is made with. A coach may change
		// either in Board settings; the type is found again by its id.
		constexpr const char* review_type_name  = "Site review";
		constexpr const char* review_type_color = "#7c3aed";

		// Past every column's end: renumber_column_locked clamps it there.
		constexpr int column_end = std::numeric_limits<int>::max();

		update_fields fields_of(const task_entry& task)
		{
			return update_fields{.title        = task.title,
			                     .description  = task.description,
			                     .type_id      = task.type_id,
			                     .start_date   = task.start_date,
			                     .end_date     = task.end_date,
			                     .assignee_ids = task.assignee_ids};
		}
	} // namespace

	long long task_db::review_type_locked()
	{
		auto setting = dbo().find<task_review_settings_record>().orderBy("id").limit(1).resultValue();
		if(setting && setting->review_type_id > 0)
		{
			const auto type = dbo().find<task_type_record>().where("id = ?").bind(setting->review_type_id).resultValue();
			if(type)
			{
				return type.id();
			}
		}

		// None yet, or deleted in Board settings: made again, under a name no
		// type holds (create_type's rule: names are unique, case ignored), so
		// a type a coach made called "Site review" is left as theirs.
		std::vector<std::string> existing;
		for(const auto& row: dbo().find<task_type_record>().resultList())
		{
			existing.push_back(row->name);
		}
		const auto taken = [&existing](const std::string& name) {
			return std::ranges::any_of(existing,
			                           [&name](const std::string& other) { return text::iequals(other, name); });
		};
		std::string name = review_type_name;
		for(int n = 2; taken(name); ++n)
		{
			name = std::string{review_type_name} + " " + std::to_string(n);
		}

		auto type    = std::make_unique<task_type_record>();
		type->name   = name;
		type->color  = review_type_color;
		const auto p = dbo().add(std::move(type));
		dbo().flush(); // the id: see create_task_locked
		const auto id = p.id();

		if(setting)
		{
			setting.modify()->review_type_id = id;
		}
		else
		{
			auto fresh            = std::make_unique<task_review_settings_record>();
			fresh->review_type_id = id;
			dbo().add(std::move(fresh));
		}
		return id;
	}

	long long task_db::review_type_for_locked(long long current)
	{
		// The task's type while it is still there (a coach may have renamed
		// or recoloured it); the review type again when it was deleted.
		if(current > 0 && dbo().find<task_type_record>().where("id = ?").bind(current).resultValue())
		{
			return current;
		}
		return review_type_locked();
	}

	std::optional<long long> task_db::review_type_id()
	{
		// It may write (the type, the setting), so the write lock is taken
		// before the read, as for every read-then-write here.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::nullopt;
		}
		const auto id = review_type_locked();
		guard->commit();
		return id;
	}

	Wt::Dbo::ptr<task_record> task_db::live_review_row_locked(const review_of& review)
	{
		// The draft's links, newest first: at most one is live (the review
		// writes keep it so under their lock), the rest closed reviews.
		const auto links = dbo()
		                     .find<task_review_record>()
		                     .where("entity_kind = ? and entity_id = ?")
		                     .bind(review.kind)
		                     .bind(review.entity_id)
		                     .orderBy("task_id desc")
		                     .resultList();
		for(const auto& link: links)
		{
			auto row = dbo().find<task_record>().where("id = ?").bind(link->task_id).resultValue();
			if(row && !row->is_archived)
			{
				return row;
			}
		}
		return {};
	}

	std::optional<task_entry> task_db::review_task_for(const review_of& review)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           row = live_review_row_locked(review);
		if(!row)
		{
			return std::nullopt;
		}
		auto entry = entry_from_locked(row);
		t.commit();
		return entry;
	}

	void task_db::after_review_commit(std::string_view what, const std::function<void()>& work) noexcept
	{
		// The review write has committed: a failure here is logged, and what
		// it queued forgotten, but never turns the committed write into a
		// refusal.
		try
		{
			work();
		}
		catch(const std::exception& e)
		{
			std::cerr << "task_db: " << what << " failed after the write committed: " << e.what() << "\n";
			forget_queued();
		}
		catch(...)
		{
			std::cerr << "task_db: " << what << " failed after the write committed\n";
			forget_queued();
		}
	}

	void task_db::forget_queued() noexcept
	{
		// The one way to drop a failed write's queue, a new row queued behind
		// the failure included.
		db::forget_failed_write(dbo());
	}

	std::expected<task_entry, task_error> task_db::submit_review(const review_of& review, const std::string& title,
	                                                             const std::string& description, long long actor,
	                                                             const std::vector<long long>& watchers)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}
		try
		{
			std::vector<long long> newly_assigned;
			auto                   row = live_review_row_locked(review);
			if(!row)
			{
				// A new review: create_task's own body, in Review, unassigned.
				create_fields fields;
				fields.title       = title;
				fields.description = description;
				fields.status      = status::review;
				fields.type_id     = review_type_locked();
				const auto id      = create_task_locked(fields, actor);

				auto link         = std::make_unique<task_review_record>();
				link->task_id     = id;
				link->entity_kind = review.kind;
				link->entity_id   = review.entity_id;
				dbo().add(std::move(link));

				// Watched from the start by whoever the caller names (the author
				// and the coaches); each may unwatch as on any task. Written in
				// this transaction, so the task never exists unwatched. No row
				// can exist yet for a new task, but a stored choice is kept.
				for(const auto user_id: watchers)
				{
					const auto stored = dbo()
					                      .find<task_watch_record>()
					                      .where("user_id = ? and task_id = ?")
					                      .bind(user_id)
					                      .bind(id)
					                      .resultValue();
					if(stored)
					{
						continue;
					}
					auto watch         = std::make_unique<task_watch_record>();
					watch->user_id     = user_id;
					watch->task_id     = id;
					watch->is_watching = true;
					dbo().add(std::move(watch));
				}

				// The "created" event notifies nobody (record_event_locked), but a
				// review exists to reach the coaches: its watchers, less the
				// submitter, are told on that event, once. A resubmit is told as
				// the edit and the move it is.
				dbo().flush();
				const auto created =
				  dbo().find<task_event_record>().where("task_id = ? and event_type = 'created'").bind(id).resultValue();
				notify_locked(id, actor, "review_submitted", created.id(), 0, created->occurred_at, watchers_locked(id));
				row = dbo().find<task_record>().where("id = ?").bind(id).resultValue();
			}
			else
			{
				// Submitted again: the edit and the move the board itself writes.
				auto fields        = fields_of(entry_from_locked(row));
				fields.title       = title;
				fields.description = description;
				fields.type_id     = review_type_for_locked(fields.type_id);
				if(auto added = apply_update_locked(row, fields, actor))
				{
					newly_assigned = std::move(*added);
				}
				if(row->status_name != to_string(status::review))
				{
					dbo().flush();
					apply_move_locked(row, status::review, column_end, actor);
				}
			}

			dbo().flush();
			auto after = entry_from_locked(row);
			guard->commit();
			raise_board_revision();
			after.version = row.version(); // see update_task
			after_review_commit("watching a review's assignees", [&] {
				for(const auto user_id: newly_assigned)
				{
					consider_auto_watch(user_id, after.id, /*on_create=*/false);
				}
			});
			return after;
		}
		catch(const Wt::Dbo::Exception& e)
		{
			std::cerr << "task_db: submit_review failed: " << e.what() << "\n";
			// Flushes what is queued, rolls back, and forgets the session's
			// changes, so no later transaction writes them.
			guard->rollback();
			return std::unexpected{task_error::failed};
		}
	}

	std::expected<task_entry, task_error> task_db::send_back_review(const review_of& review, long long author,
	                                                                long long                    actor,
	                                                                const std::function<bool()>& still_current)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}
		try
		{
			auto row = live_review_row_locked(review);
			if(!row)
			{
				return std::unexpected{task_error::not_found};
			}
			if(still_current && !still_current())
			{
				guard->rollback();
				return std::unexpected{task_error::stale};
			}

			// The author alone: an assignment as update_task writes one, so the
			// author hears "assigned you to this task" and anyone it replaces
			// "removed you from this task".
			auto fields         = fields_of(entry_from_locked(row));
			fields.assignee_ids = {author};
			fields.type_id      = review_type_for_locked(fields.type_id);
			std::vector<long long> newly_assigned;
			if(auto added = apply_update_locked(row, fields, actor))
			{
				newly_assigned = std::move(*added);
			}
			if(row->status_name != to_string(status::in_progress))
			{
				dbo().flush();
				apply_move_locked(row, status::in_progress, column_end, actor);
			}

			dbo().flush();
			auto after = entry_from_locked(row);
			guard->commit();
			raise_board_revision();
			after.version = row.version(); // see update_task
			after_review_commit("watching a review's assignees", [&] {
				for(const auto user_id: newly_assigned)
				{
					consider_auto_watch(user_id, after.id, /*on_create=*/false);
				}
			});
			return after;
		}
		catch(const Wt::Dbo::Exception& e)
		{
			std::cerr << "task_db: send_back_review failed: " << e.what() << "\n";
			// Flushes what is queued, rolls back, and forgets the session's
			// changes, so no later transaction writes them.
			guard->rollback();
			return std::unexpected{task_error::failed};
		}
	}

	std::expected<task_entry, task_error> task_db::close_review(const review_of& review, const std::string& reason,
	                                                            long long actor)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}
		try
		{
			auto row = live_review_row_locked(review);
			if(!row)
			{
				return std::unexpected{task_error::not_found};
			}

			if(row->status_name != to_string(status::done))
			{
				apply_move_locked(row, status::done, column_end, actor);
				dbo().flush();
			}
			// The board's own archive with a note. The reason is fixed words, so
			// it mentions nobody and needs no roster.
			const auto posted = apply_archive_locked(row, true, actor, archive_note{reason, {}});

			auto after = entry_from_locked(row);
			guard->commit();
			raise_board_revision();
			after.version = row.version(); // see update_task
			after_review_commit("watching a review's closing note",
			                    [&] { engage_watches_for_comment(after.id, actor, posted); });
			return after;
		}
		catch(const Wt::Dbo::Exception& e)
		{
			std::cerr << "task_db: close_review failed: " << e.what() << "\n";
			// Flushes what is queued, rolls back, and forgets the session's
			// changes, so no later transaction writes them.
			guard->rollback();
			return std::unexpected{task_error::failed};
		}
	}

	std::vector<task_event_entry> task_db::events_for(long long task_id)
	{
		Wt::Dbo::Transaction t{dbo()};

		// Ordered by insertion order (id), not by timestamp: id is monotonic
		// by construction, but occurred_at is a wall-clock read and a wall
		// clock can step backwards — an NTP correction, a VM resume, a
		// manual fix. The two only disagree when that has happened, which is
		// exactly when insertion order is the more trustworthy of the two.
		// Matches the sibling precedent, auth::user_db::events_for
		// (src/auth/user_db.cpp), which orders by id alone for the same
		// reason.
		auto rows = dbo().find<task_event_record>().where("task_id = ?").bind(task_id).orderBy("id").resultList();

		std::vector<task_event_entry> out;
		for(const auto& row: rows)
		{
			task_event_entry e;
			e.id          = row.id();
			e.task_id     = row->task_id;
			e.actor_id    = row->actor_id;
			e.event_type  = row->event_type;
			e.occurred_at = row->occurred_at;

			auto changes =
			  dbo().find<task_field_change_record>().where("event_id = ?").bind(row.id()).orderBy("id").resultList();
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
		Wt::Dbo::Transaction t{dbo()};
		auto                 links =
		  dbo().find<task_blocker_record>().where("blocked_task_id = ?").bind(task_id).orderBy("id").resultList();

		std::vector<blocker_entry> out;
		for(const auto& link: links)
		{
			auto row = dbo().find<task_record>().where("id = ?").bind(link->blocker_task_id).resultValue();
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
		Wt::Dbo::Transaction t{dbo()};

		// Every task's state first, in one query, so the link loop below asks
		// no questions of the database at all.
		std::map<long long, bool> satisfied;
		for(const auto& row: dbo().find<task_record>().resultList())
		{
			satisfied[row.id()] = satisfies_blocker(*row);
		}

		std::map<long long, std::vector<long long>> out;
		for(const auto& link: dbo().find<task_blocker_record>().orderBy("id").resultList())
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
		Wt::Dbo::Transaction t{dbo()};

		std::map<long long, bool> satisfied;
		std::map<long long, bool> archived;
		for(const auto& row: dbo().find<task_record>().resultList())
		{
			satisfied[row.id()] = satisfies_blocker(*row);
			archived[row.id()]  = row->is_archived;
		}

		std::map<long long, int> out;
		for(const auto& link: dbo().find<task_blocker_record>().resultList())
		{
			const auto blocker   = satisfied.find(link->blocker_task_id);
			const auto dependent = archived.find(link->blocked_task_id);
			if(blocker == satisfied.end() || blocker->second || dependent == archived.end() || dependent->second)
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
		Wt::Dbo::Transaction t{dbo()};
		// Ordered by event id, so the last assignment per task is its LAST
		// move into Done — insertion order, for events_for's reason: a wall
		// clock can step backwards, ids cannot.
		const auto rows = dbo()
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

	std::map<long long, Wt::WDateTime> task_db::archived_at()
	{
		using row = std::tuple<long long, Wt::WDateTime>;
		Wt::Dbo::Transaction t{dbo()};
		// Ordered by event id, so the last assignment per task is its latest
		// archive: finished_at's reason, a wall clock can step backwards.
		const auto rows = dbo()
		                    .query<row>("select task_id, occurred_at from task_event")
		                    .where("event_type = 'archived'")
		                    .orderBy("id")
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
		auto links = dbo().find<task_blocker_record>().where("blocked_task_id = ?").bind(task_id).resultList();
		for(const auto& link: links)
		{
			auto row = dbo().find<task_record>().where("id = ?").bind(link->blocker_task_id).resultValue();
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
		auto                   links =
		  dbo().find<task_blocker_record>().where("blocker_task_id = ?").bind(blocker_id).orderBy("id").resultList();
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
	                                                 const std::map<long long, bool>& before, long long actor_id,
	                                                 const std::string& subject_title)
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
			record_changes_locked(event_id, {now ? field_change_entry{"blocker", "", subject_title}
			                                     : field_change_entry{"blocker", subject_title, ""}});
		}
	}

	std::expected<void, task_error> task_db::add_blocker(long long blocked_id, long long blocker_id,
	                                                     long long actor_id)
	{
		if(blocked_id == blocker_id)
		{
			return std::unexpected{task_error::blocker_self};
		}
		// The write lock before the reads, as every other guarded write here
		// does: the check-then-insert below is only atomic under BEGIN
		// IMMEDIATE, and a caller already holding a transaction gets a
		// refusal rather than an unprotected guard.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto blocked = dbo().find<task_record>().where("id = ?").bind(blocked_id).resultValue();
		auto blocker = dbo().find<task_record>().where("id = ?").bind(blocker_id).resultValue();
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

		auto existing = dbo()
		                  .find<task_blocker_record>()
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
		dbo().add(std::move(link));
		dbo().flush();

		const auto event_id = record_event_locked(blocked_id, actor_id, "blocker_added");
		record_changes_locked(event_id, {field_change_entry{"blocker", "", blocker->title}});

		record_blocking_transitions_locked({blocked_id}, before, actor_id, blocker->title);

		guard->commit();
		raise_board_revision();
		return {};
	}

	std::expected<void, task_error> task_db::remove_blocker(long long blocked_id, long long blocker_id,
	                                                        long long actor_id)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto link = dbo()
		              .find<task_blocker_record>()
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
		auto              blocker = dbo().find<task_record>().where("id = ?").bind(blocker_id).resultValue();
		const std::string title   = blocker ? blocker->title : std::string{};

		const auto before = sample_blocked_locked({blocked_id});

		link.remove();
		dbo().flush();

		const auto event_id = record_event_locked(blocked_id, actor_id, "blocker_removed");
		record_changes_locked(event_id, {field_change_entry{"blocker", title, ""}});

		record_blocking_transitions_locked({blocked_id}, before, actor_id, title);

		guard->commit();
		raise_board_revision();
		return {};
	}

	namespace
	{
		std::string bool_text(bool v)
		{
			return v ? "1" : "0";
		}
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
		// (dbo().find<...>()) does not see the row, and would then insert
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
		Wt::Dbo::Transaction t{dbo()};

		auto row = dbo().find<task_settings_record>().orderBy("id").limit(1).resultValue();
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
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto row = dbo().find<task_settings_record>().orderBy("id").limit(1).resultValue();
		if(!row)
		{
			row = dbo().add(std::make_unique<task_settings_record>());
		}

		// What this save means: every field the caller's screen changed, and
		// for the rest whatever is stored NOW (see the header on `seen`).
		settings_entry next = requested;
		if(seen.has_value())
		{
			const auto stored = settings_of(*row);
			for(const auto member:
			    {&settings_entry::allow_member_move_columns, &settings_entry::allow_self_assign_unassigned,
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
			dbo().add(std::move(event));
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
			record("allow_self_assign_unassigned", row->allow_self_assign_unassigned, next.allow_self_assign_unassigned);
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
		Wt::Dbo::Transaction t{dbo()};
		auto                 rows = dbo().find<task_settings_event_record>().orderBy("id").resultList();

		std::vector<settings_event_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(
			  settings_event_entry{row->actor_id, row->field_name, row->old_value, row->new_value, row->occurred_at});
		}
		t.commit();
		return out;
	}
} // namespace tasks
