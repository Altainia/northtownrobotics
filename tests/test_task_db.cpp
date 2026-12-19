#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>
#include <vector>

#include "db/migrator.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

TEST_CASE("each scratch database path is a name of its own, ending .sqlite3")
{
	// Two calls with one stem, in one process, never share a file: ctest runs
	// cases concurrently, and a case may make two (test_support's rule).
	const auto first  = unique_temp_db_path("ntr-test-task-db-scratch");
	const auto second = unique_temp_db_path("ntr-test-task-db-scratch");
	CHECK(first != second);
	CHECK(first.extension() == ".sqlite3");
	CHECK(second.extension() == ".sqlite3");
	const temp_db a{"ntr-test-task-db-scratch"};
	const temp_db b{"ntr-test-task-db-scratch"};
	CHECK(a.path() != b.path());
}

TEST_CASE("a fresh database is stamped at the tasks domain's newest version")
{
	// createTables() builds every mapped table in one pass on a fresh file.
	temp_db        file{"tasks-baseline"};
	tasks::task_db db{file.path()};

	CHECK(db.schema_version() == tasks::tasks_schema_version);
}

TEST_CASE("a created task is readable back with its fields intact")
{
	temp_db        file{"tasks-create"};
	tasks::task_db db{file.path()};

	auto fields        = minimal_task("Mount the chassis");
	fields.description = "Use the **4-40** screws.";
	fields.status      = tasks::status::in_progress;

	const auto id = db.create_task(fields, /*actor_id=*/7);
	REQUIRE(id > 0);

	const auto found = db.find_task(id);
	REQUIRE(found.has_value());
	CHECK(found->title == "Mount the chassis");
	CHECK(found->description == "Use the **4-40** screws.");
	CHECK(found->task_status == tasks::status::in_progress);
	CHECK_FALSE(found->is_archived);
}

TEST_CASE("an unknown id reads back as nullopt rather than a default task")
{
	temp_db        file{"tasks-missing"};
	tasks::task_db db{file.path()};

	CHECK_FALSE(db.find_task(4242).has_value());
}

TEST_CASE("archived tasks are excluded unless asked for")
{
	temp_db        file{"tasks-archived"};
	tasks::task_db db{file.path()};

	const auto live     = db.create_task(minimal_task("Live"), 1);
	const auto archived = db.create_task(minimal_task("Archived"), 1);
	REQUIRE(db.archive_task(archived, db.find_task(archived).value().version, 1).has_value());

	CHECK(db.list_tasks(/*include_archived=*/false).size() == 1);
	CHECK(db.list_tasks(/*include_archived=*/false).front().id == live);
	CHECK(db.list_tasks(/*include_archived=*/true).size() == 2);

	// list_tasks's exclusion is driven by the SQL WHERE clause alone; this
	// checks the OTHER path an is_archived value reaches a caller through —
	// entry_from_locked's mapping onto task_entry — so a bug confined to that
	// mapping (a field mis-set on every row regardless of the database) does
	// not hide behind the query-level filtering above.
	const auto archived_entry = db.find_task(archived);
	REQUIRE(archived_entry.has_value());
	CHECK(archived_entry->is_archived);
}

TEST_CASE("a task row with an unparseable status still reads back, defaulting to todo")
{
	// This project's database is inspected and hand-edited directly in lieu
	// of an admin UI (docs/known-issues.md), so a status_name that is not one
	// of the four known values is a real possibility on a real row, not a
	// hypothetical — the same premise test_user_db.cpp's corrupted-hash case
	// documents for password_hash.
	temp_db file{"tasks-corrupt-status"};

	long long id = 0;
	{
		tasks::task_db db{file.path()};
		id = db.create_task(minimal_task("Corrupted"), 1);
		REQUIRE(id > 0);
	}

	// A second, independent session touching the same file: the corruption
	// is written directly against the table, the way a hand-edit would be,
	// never through task_db's own write paths.
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		session.mapClass<tasks::task_record>("task");

		Wt::Dbo::Transaction t{session};
		auto                 row = session.find<tasks::task_record>().where("id = ?").bind(id).resultValue();
		REQUIRE(row);
		row.modify()->status_name = "not-a-real-status";
		t.commit();
	}

	tasks::task_db db{file.path()};
	const auto     found = db.find_task(id);
	REQUIRE(found.has_value());
	CHECK(found->task_status == tasks::status::todo);
}

TEST_CASE("status round-trips through its string form")
{
	for(const auto s: tasks::all_statuses)
	{
		CHECK(tasks::status_from_string(tasks::to_string(s)) == s);
	}
	CHECK_FALSE(tasks::status_from_string("not-a-status").has_value());
}

TEST_CASE("history records creation, edits and moves, oldest first")
{
	temp_db        file{"tasks-history"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Original title"), /*actor_id=*/5);
	const auto loaded = db.find_task(id).value();

	tasks::update_fields edit;
	edit.title        = "Renamed";
	const auto edited = db.update_task(id, edit, loaded.version, /*actor_id=*/6);
	REQUIRE(edited.has_value());

	REQUIRE(db.move_task(id, tasks::status::done, 0, edited->version, /*actor_id=*/7).has_value());

	const auto events = db.events_for(id);
	REQUIRE(events.size() == 3);

	CHECK(events[0].event_type == "created");
	CHECK(events[0].actor_id == 5);

	CHECK(events[1].event_type == "edited");
	CHECK(events[1].actor_id == 6);
	REQUIRE(events[1].changes.size() == 1);
	CHECK(events[1].changes[0].field_name == "title");
	CHECK(events[1].changes[0].old_value == "Original title");
	CHECK(events[1].changes[0].new_value == "Renamed");

	CHECK(events[2].event_type == "moved");
	CHECK(events[2].actor_id == 7);
	REQUIRE(events[2].changes.size() == 1);
	CHECK(events[2].changes[0].field_name == "status");
	CHECK(events[2].changes[0].old_value == "todo");
	CHECK(events[2].changes[0].new_value == "done");
}

TEST_CASE("a save that changes nothing records no event")
{
	temp_db        file{"tasks-noop-edit"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Unchanged"), 1);
	const auto loaded = db.find_task(id).value();

	tasks::update_fields same;
	same.title = "Unchanged";
	REQUIRE(db.update_task(id, same, loaded.version, 1).has_value());

	// Only "created". A history that logs every save button press is a
	// history nobody reads.
	CHECK(db.events_for(id).size() == 1);
}

TEST_CASE("a purge removes the assignment but leaves the actor id in history")
{
	// Deferred from Task 3: that test asserted on events_for() before this
	// task made it a real read. The design rule is the same one auth_event
	// and revision_record follow — current state loses the person, history
	// keeps the anonymous id — so both halves are checked here, not just
	// the assignment's removal.
	temp_db        file{"tasks-purge-history"};
	tasks::task_db db{file.path()};

	const long long user_id = 42;

	auto fields         = minimal_task("Assigned to the purged user");
	fields.assignee_ids = {user_id};
	// This user is also the actor on the creation event, so purging them
	// exercises both task_assignee (current state) and task_event
	// (history) rows for the same id in one call.
	const auto id = db.create_task(fields, /*actor_id=*/user_id);

	const auto before = db.find_task(id).value();
	REQUIRE(before.assignee_ids == std::vector<long long>{user_id});

	CHECK(db.purge_assignments_for_user(user_id) == 1);

	const auto after = db.find_task(id).value();
	CHECK(after.assignee_ids.empty());

	const auto events = db.events_for(id);
	REQUIRE(events.size() == 1);
	CHECK(events[0].event_type == "created");
	CHECK(events[0].actor_id == user_id);
}

TEST_CASE("settings default to permissive and audit only what changed")
{
	temp_db        file{"tasks-settings"};
	tasks::task_db db{file.path()};

	const auto initial = db.settings();
	CHECK(initial.allow_member_move_columns);
	CHECK(initial.allow_member_edit_details);

	auto next                      = initial;
	next.allow_member_move_columns = false;

	CHECK(db.update_settings(next, /*actor_id=*/3) == 1);
	CHECK_FALSE(db.settings().allow_member_move_columns);
	CHECK(db.settings().allow_member_edit_details);

	// Saving the same values again audits nothing.
	CHECK(db.update_settings(next, 3) == 0);

	const auto events = db.settings_events();
	REQUIRE(events.size() == 1);
	CHECK(events.front().field_name == "allow_member_move_columns");
	CHECK(events.front().old_value == "1");
	CHECK(events.front().new_value == "0");
	CHECK(events.front().actor_id == 3);
}

TEST_CASE("settings() never writes: two first readers each see the defaults, not a row")
{
	// Ruling 1's whole point: settings() must be a pure read. Before
	// update_settings() has ever run, the row does not exist, and every
	// caller — however many — must see the all-permissive defaults without
	// any of them materialising the row. This does not reproduce the
	// deferred-transaction race two SEPARATE connections could hit (that
	// needs two connections truly racing, see test_task_concurrency.cpp for
	// the pattern), but it does pin the observable contract: settings() run
	// twice in a row leaves nothing behind for update_settings() to find
	// pre-seeded.
	temp_db        file{"tasks-settings-no-write"};
	tasks::task_db db{file.path()};

	const auto first  = db.settings();
	const auto second = db.settings();
	CHECK(first.allow_member_move_columns);
	CHECK(second.allow_member_move_columns);

	// If settings() had inserted a row on the first call, update_settings()
	// would find it already there with actor-less history — audited events
	// would still be exactly the toggles that actually changed here.
	auto next                      = first;
	next.allow_member_move_columns = false;
	CHECK(db.update_settings(next, /*actor_id=*/7) == 1);

	const auto events = db.settings_events();
	REQUIRE(events.size() == 1);
	CHECK(events.front().actor_id == 7);
}

TEST_CASE("list_archived_tasks returns the archived rows and only those")
{
	temp_db        file{"tasks-archive-list"};
	tasks::task_db db{file.path()};

	const auto live   = db.create_task(minimal_task("Live"), 1);
	const auto first  = db.create_task(minimal_task("First archived"), 1);
	const auto second = db.create_task(minimal_task("Second archived"), 1);
	REQUIRE(db.archive_task(first, db.find_task(first).value().version, 1).has_value());
	REQUIRE(db.archive_task(second, db.find_task(second).value().version, 1).has_value());

	const auto archived = db.list_archived_tasks();
	REQUIRE(archived.size() == 2);
	// Ordered by sort_order then id, exactly as list_tasks is: two rows that
	// raced into the same position still render reproducibly.
	CHECK(archived.front().id == first);
	CHECK(archived.back().id == second);
	for(const auto& entry: archived)
	{
		CHECK(entry.is_archived);
		CHECK(entry.id != live);
	}
}

TEST_CASE("list_archived_tasks is empty when nothing has been archived")
{
	// The archive screen's empty state has to be reachable, and a query that
	// returned the whole board when no row matched would render every live
	// task as archived instead.
	temp_db        file{"tasks-archive-list-empty"};
	tasks::task_db db{file.path()};

	db.create_task(minimal_task("Live"), 1);

	CHECK(db.list_archived_tasks().empty());
}

TEST_CASE("archived_at is the latest archive of each archived task")
{
	temp_db        file{"tasks-archived-at"};
	tasks::task_db db{file.path()};

	const auto twice = db.create_task(minimal_task("Archived twice"), 1);
	const auto never = db.create_task(minimal_task("Never archived"), 1);

	REQUIRE(db.archive_task(twice, db.find_task(twice).value().version, 1).has_value());
	const auto first = db.archived_at().at(twice);
	REQUIRE(db.unarchive_task(twice, db.find_task(twice).value().version, 1).has_value());
	REQUIRE(db.archive_task(twice, db.find_task(twice).value().version, 1).has_value());

	const auto archived = db.archived_at();
	REQUIRE(archived.contains(twice));
	CHECK(archived.at(twice) >= first);
	CHECK_FALSE(archived.contains(never));
	// The second archive's own time: the last event is that archive.
	const auto events = db.events_for(twice);
	REQUIRE(events.back().event_type == "archived");
	CHECK(archived.at(twice) == events.back().occurred_at);
}

TEST_CASE("finished_at is each task's LAST move into Done, and nothing for one never moved there")
{
	temp_db        file{"tasks-finished-at"};
	tasks::task_db db{file.path()};

	const auto moved_twice = db.create_task(minimal_task("Reopened"), 1);
	const auto never       = db.create_task(minimal_task("Still to do"), 1);
	auto       done_fields = minimal_task("Created already done");
	done_fields.status     = tasks::status::done;
	const auto born_done   = db.create_task(done_fields, 1);

	const auto move = [&db](long long id, tasks::status to) {
		const auto now = db.find_task(id).value();
		REQUIRE(db.move_task(id, to, 0, now.version, 1).has_value());
	};
	move(moved_twice, tasks::status::done);
	const auto first = db.finished_at().at(moved_twice);
	move(moved_twice, tasks::status::review);
	move(moved_twice, tasks::status::done);

	const auto finished = db.finished_at();
	REQUIRE(finished.contains(moved_twice));
	CHECK(finished.at(moved_twice) >= first);
	CHECK_FALSE(finished.contains(never));
	CHECK_FALSE(finished.contains(born_done));

	// The last move into Done is the one that counts: three events, the
	// second of which left Done, and the map holds the third's time.
	const auto events = db.events_for(moved_twice);
	CHECK(finished.at(moved_twice) == events.back().occurred_at);
}

// A move renumbers its destination column. The tasks already there only shift
// place, and a shift is not a change: someone with one of them open must not
// have their next save refused as "someone else changed it" because a
// teammate dropped an unrelated card into the same column.
namespace
{
	std::vector<long long> column_order(tasks::task_db& db, tasks::status column)
	{
		std::vector<long long> ids;
		for(const auto& task: db.list_tasks(/*include_archived=*/false))
		{
			if(task.task_status == column)
			{
				ids.push_back(task.id);
			}
		}
		return ids;
	}
} // namespace

TEST_CASE("a move into a column leaves the version of the tasks already there unchanged")
{
	temp_db        file{"tasks-renumber-version"};
	tasks::task_db db{file.path()};

	auto in_progress   = minimal_task("Already in progress");
	in_progress.status = tasks::status::in_progress;
	const auto b       = db.create_task(in_progress, 1);
	const auto a       = db.create_task(minimal_task("Moving in"), 1);

	const auto b_before = db.find_task(b).value();
	const auto a_before = db.find_task(a).value();

	REQUIRE(db.move_task(a, tasks::status::in_progress, 0, a_before.version, 2).has_value());

	CHECK(db.find_task(b).value().version == b_before.version);
}

TEST_CASE("a save on a task read before another was moved into its column still succeeds")
{
	temp_db        file{"tasks-renumber-save"};
	tasks::task_db db{file.path()};

	auto in_progress   = minimal_task("Open in someone's editor");
	in_progress.status = tasks::status::in_progress;
	const auto b       = db.create_task(in_progress, 1);
	const auto a       = db.create_task(minimal_task("Dragged in"), 1);

	const auto b_loaded = db.find_task(b).value();
	REQUIRE(db.move_task(a, tasks::status::in_progress, 0, db.find_task(a).value().version, 2).has_value());

	tasks::update_fields edit;
	edit.title       = "Renamed after the move";
	const auto saved = db.update_task(b, edit, b_loaded.version, 3);
	REQUIRE(saved.has_value());
	CHECK(db.find_task(b).value().title == "Renamed after the move");
}

TEST_CASE("a move to the top puts the moved task first and keeps the others' order")
{
	temp_db        file{"tasks-renumber-order"};
	tasks::task_db db{file.path()};

	auto in_progress   = minimal_task("First already there");
	in_progress.status = tasks::status::in_progress;
	db.create_task(in_progress, 1);
	in_progress.title = "Second already there";
	db.create_task(in_progress, 1);
	in_progress.title = "Third already there";
	db.create_task(in_progress, 1);
	const auto before = column_order(db, tasks::status::in_progress);
	REQUIRE(before.size() == 3);

	const auto moved = db.create_task(minimal_task("Dropped on top"), 1);
	REQUIRE(db.move_task(moved, tasks::status::in_progress, 0, db.find_task(moved).value().version, 2).has_value());

	std::vector<long long> expected{moved};
	expected.insert(expected.end(), before.begin(), before.end());
	CHECK(column_order(db, tasks::status::in_progress) == expected);

	// What this session reads back is the new place, not a copy it cached
	// before the column was renumbered without a version bump.
	for(std::size_t place = 0; place < expected.size(); ++place)
	{
		CHECK(db.find_task(expected[place]).value().sort_order == static_cast<int>(place));
	}
}

TEST_CASE("the moved task's own version still increments, and a stale move of it is refused")
{
	temp_db        file{"tasks-renumber-moved"};
	tasks::task_db db{file.path()};

	auto in_progress   = minimal_task("Already in progress");
	in_progress.status = tasks::status::in_progress;
	db.create_task(in_progress, 1);
	const auto a      = db.create_task(minimal_task("Moving in"), 1);
	const auto loaded = db.find_task(a).value();

	const auto moved = db.move_task(a, tasks::status::in_progress, 0, loaded.version, 2);
	REQUIRE(moved.has_value());
	CHECK(moved->version > loaded.version);
	CHECK(db.find_task(a).value().version == moved->version);

	const auto stale = db.move_task(a, tasks::status::done, 0, loaded.version, 3);
	REQUIRE_FALSE(stale.has_value());
	CHECK(stale.error() == tasks::task_error::stale);
}

// ── The board revision (dynamic updates spec, "The board") ──────────────
//
// Every write that changes what a card or a column shows raises it, so a
// board that drew at one revision and sees another reloads; a write the board
// does not show (a comment, a watch, a description, a notification read)
// leaves it, so a board left open reloads nothing for it.

namespace
{
	tasks::update_fields fields_of(const tasks::task_entry& t)
	{
		return tasks::update_fields{.title        = t.title,
		                            .description  = t.description,
		                            .type_id      = t.type_id,
		                            .start_date   = t.start_date,
		                            .end_date     = t.end_date,
		                            .assignee_ids = t.assignee_ids};
	}

	// Whether `write` raised the revision.
	template<class Write>
	bool raises(tasks::task_db& db, Write&& write)
	{
		const auto before = db.board_revision();
		write();
		return db.board_revision() != before;
	}
} // namespace

TEST_CASE("the board revision moves for every write a card or a column shows")
{
	temp_db        file{"tasks-board-revision"};
	tasks::task_db db{file.path()};

	long long id = 0;
	CHECK(raises(db, [&] { id = db.create_task(minimal_task("Mount"), 1); }));
	const auto other = db.create_task(minimal_task("Wire"), 1);
	const auto edit  = [&](auto&& change) {
    auto f = fields_of(db.find_task(id).value());
    change(f);
    REQUIRE(db.update_task(id, f, db.find_task(id)->version, 1).has_value());
	};

	CHECK(raises(db, [&] { edit([](tasks::update_fields& f) { f.title = "Mount the chassis"; }); }));
	CHECK(raises(db, [&] { edit([](tasks::update_fields& f) { f.end_date = Wt::WDate{2026, 12, 4}; }); }));
	CHECK(raises(db, [&] { edit([](tasks::update_fields& f) { f.assignee_ids = {7}; }); }));
	CHECK(raises(db, [&] { edit([](tasks::update_fields& f) { f.assignee_ids = {}; }); }));
	const auto type = db.create_type("Mechanical", "#c8102e");
	REQUIRE(type.has_value());
	CHECK(raises(db, [&] { edit([&](tasks::update_fields& f) { f.type_id = *type; }); }));
	CHECK(raises(
	  db, [&] { REQUIRE(db.move_task(id, tasks::status::review, 0, db.find_task(id)->version, 1).has_value()); }));
	CHECK(raises(db, [&] { REQUIRE(db.add_blocker(id, other, 1).has_value()); }));
	CHECK(raises(db, [&] { REQUIRE(db.remove_blocker(id, other, 1).has_value()); }));
	CHECK(raises(db, [&] { REQUIRE(db.update_type(*type, "Mech", "#c8102e").has_value()); }));
	CHECK(raises(db, [&] { REQUIRE(db.update_type(*type, "Mech", "#0b4f6c").has_value()); }));
	CHECK(raises(db, [&] { REQUIRE(db.delete_type(*type)); }));
	CHECK(raises(db, [&] { REQUIRE(db.archive_task(id, db.find_task(id)->version, 1).has_value()); }));
	CHECK(raises(db, [&] { REQUIRE(db.unarchive_task(id, db.find_task(id)->version, 1).has_value()); }));
	edit([](tasks::update_fields& f) { f.assignee_ids = {9}; });
	CHECK(raises(db, [&] { CHECK(db.purge_assignments_for_user(9) == 1); }));
}

TEST_CASE("an account's removal raises the board revision with its purge")
{
	temp_db        file{"tasks-board-revision-purge"};
	tasks::task_db db{file.path()};
	auto           f = minimal_task("Mount");
	f.assignee_ids   = {9};
	db.create_task(f, 1);

	// The removal hook's own form, on another session in the caller's
	// transaction (northtown_app installs it on auth::user_db's).
	Wt::Dbo::Session session;
	session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
	const auto before = db.board_revision();
	{
		Wt::Dbo::Transaction t{session};
		tasks::purge_assignments_on(session, 9);
	}
	CHECK(db.board_revision() != before);
}

TEST_CASE("the board revision stays for what no card shows")
{
	temp_db        file{"tasks-board-revision-quiet"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Mount"), 1);

	CHECK_FALSE(raises(db, [&] {
		auto f        = fields_of(db.find_task(id).value());
		f.description = "Use the 4-40 screws.";
		REQUIRE(db.update_task(id, f, db.find_task(id)->version, 1).has_value());
	}));
	CHECK_FALSE(raises(db, [&] {
		auto f       = fields_of(db.find_task(id).value());
		f.start_date = Wt::WDate{2026, 11, 30};
		REQUIRE(db.update_task(id, f, db.find_task(id)->version, 1).has_value());
	}));
	CHECK_FALSE(raises(db, [&] { REQUIRE(db.post_comment(id, 2, "Looks good", {}) > 0); }));
	CHECK_FALSE(raises(db, [&] { db.set_watching(3, id, true); }));
	CHECK_FALSE(raises(db, [&] { db.mark_all_read(1); }));
	CHECK_FALSE(raises(db, [&] { db.mark_task_viewed(1, id); }));
	// Saving an untouched form writes nothing.
	CHECK_FALSE(raises(db, [&] {
		REQUIRE(db.update_task(id, fields_of(db.find_task(id).value()), db.find_task(id)->version, 1).has_value());
	}));
	// A refused write changes nothing either.
	CHECK_FALSE(raises(db, [&] { CHECK_FALSE(db.move_task(id, tasks::status::done, 0, 999, 1).has_value()); }));
}
