#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <atomic>
#include <functional>
#include <chrono>
#include <memory>
#include <set>
#include <thread>

#include "tasks/attachment_guard.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	tasks::update_fields fields_from(const tasks::task_entry& e)
	{
		tasks::update_fields f;
		f.title        = e.title;
		f.description  = e.description;
		f.type_id      = e.type_id;
		f.start_date   = e.start_date;
		f.end_date     = e.end_date;
		f.assignee_ids = e.assignee_ids;
		return f;
	}

	// The outcome of one update_task() call, safe to hand back across a
	// thread boundary. A regular return value cannot represent "it threw",
	// and letting the exception itself cross the thread boundary uncaught
	// is std::terminate for the whole binary, not a failed CHECK for this
	// case alone — see tests/test_user_db.cpp's change_role_outcome and
	// tests/test_revision_db.cpp's record_outcome, which this mirrors. A
	// real SQLITE_BUSY under contention (Sqlite3::init()'s busy timeout) is
	// exactly the kind of thing that must become a recorded, assertable
	// outcome, not a crash.
	struct update_outcome
	{
		bool              threw{false};
		std::string       what;
		bool              succeeded{false};
		tasks::task_error error{tasks::task_error::none};
	};

	update_outcome try_update(tasks::task_db& db, long long id, const tasks::update_fields& fields,
	                          int expected_version, long long actor_id)
	{
		update_outcome outcome;
		try
		{
			const auto result = db.update_task(id, fields, expected_version, actor_id);
			if(result.has_value())
			{
				outcome.succeeded = true;
			}
			else
			{
				outcome.error = result.error();
			}
		}
		catch(const std::exception& e)
		{
			outcome.threw = true;
			outcome.what  = e.what();
		}
		catch(...)
		{
			outcome.threw = true;
			outcome.what  = "non-std::exception thrown";
		}
		return outcome;
	}
} // namespace

TEST_CASE("a save against the current version succeeds")
{
	temp_db        file{"tasks-fresh-save"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Original"), 1);
	const auto loaded = db.find_task(id).value();

	auto fields  = fields_from(loaded);
	fields.title = "Edited";

	const auto result = db.update_task(id, fields, loaded.version, /*actor_id=*/1);
	REQUIRE(result.has_value());
	CHECK(result->title == "Edited");
	CHECK(result->version > loaded.version);
}

TEST_CASE("a save against a stale version is refused and changes nothing")
{
	temp_db        file{"tasks-stale-save"};
	tasks::task_db db{file.path()};

	const auto id    = db.create_task(minimal_task("Original"), 1);
	const auto first = db.find_task(id).value();

	// Someone else writes first.
	auto theirs  = fields_from(first);
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, first.version, /*actor_id=*/2).has_value());

	// We save holding the version we loaded before they wrote.
	auto mine  = fields_from(first);
	mine.title = "Mine";

	const auto result = db.update_task(id, mine, first.version, /*actor_id=*/1);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::stale);

	// The refusal must not have partially applied. This is the half that a
	// test asserting only the error code would miss.
	CHECK(db.find_task(id)->title == "Theirs");
}

TEST_CASE("a refusal is not a blanket refusal — a reload then saves")
{
	temp_db        file{"tasks-retry"};
	tasks::task_db db{file.path()};

	const auto id    = db.create_task(minimal_task("Original"), 1);
	const auto first = db.find_task(id).value();

	auto theirs  = fields_from(first);
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, first.version, 2).has_value());

	auto mine  = fields_from(first);
	mine.title = "Mine";
	REQUIRE_FALSE(db.update_task(id, mine, first.version, 1).has_value());

	// Reload and retry — this MUST succeed. A test that only asserts the
	// refusal passes just as well against an implementation that refuses
	// everything, which is exactly the false-passing class CLAUDE.md warns
	// this project has shipped before.
	const auto reloaded = db.find_task(id).value();
	const auto retry    = db.update_task(id, mine, reloaded.version, 1);
	REQUIRE(retry.has_value());
	CHECK(retry->title == "Mine");
}

TEST_CASE("moving a card bumps the version, so an editor open across it goes stale")
{
	temp_db        file{"tasks-move-bumps"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Card"), 1);
	const auto opened = db.find_task(id).value();

	REQUIRE(db.move_task(id, tasks::status::review, 0, opened.version, /*actor_id=*/2).has_value());

	// Without this, an editor open across a move would silently revert it and
	// every other test in this file would still pass.
	auto fields  = fields_from(opened);
	fields.title = "Saved from a stale editor";

	const auto result = db.update_task(id, fields, opened.version, 1);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::stale);
	CHECK(db.find_task(id)->task_status == tasks::status::review);
}

TEST_CASE("a stale move is refused and reports the true current column")
{
	temp_db        file{"tasks-stale-move"};
	tasks::task_db db{file.path()};

	const auto id    = db.create_task(minimal_task("Card"), 1);
	const auto stale = db.find_task(id).value();

	REQUIRE(db.move_task(id, tasks::status::done, 0, stale.version, 2).has_value());

	const auto result = db.move_task(id, tasks::status::review, 0, stale.version, 1);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::stale);

	// The board must be able to announce where the card actually is.
	const auto now = db.current_state(id);
	REQUIRE(now.has_value());
	CHECK(now->task_status == tasks::status::done);
}

TEST_CASE("a move takes the write lock before its read")
{
	temp_db        file{"tasks-immediate"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Card"), 1);
	const auto loaded = db.find_task(id).value();

	REQUIRE(db.move_task(id, tasks::status::done, 0, loaded.version, 1).has_value());

	// Whether a transaction opened IMMEDIATE is invisible from every return
	// value, and that difference is the whole correctness argument for the
	// guard — so it is asserted directly, as test_user_db does.
	CHECK(db.last_transaction_was_immediate());
}

TEST_CASE("a move renumbers the target column so order never depends on read timing")
{
	temp_db        file{"tasks-renumber"};
	tasks::task_db db{file.path()};

	const auto a = db.create_task(minimal_task("A"), 1);
	const auto b = db.create_task(minimal_task("B"), 1);
	const auto c = db.create_task(minimal_task("C"), 1);

	// Move C to the front of todo.
	const auto loaded = db.find_task(c).value();
	REQUIRE(db.move_task(c, tasks::status::todo, /*target_index=*/0, loaded.version, 1).has_value());

	std::vector<long long> order;
	for(const auto& t: db.list_tasks(false))
	{
		order.push_back(t.id);
	}
	CHECK(order == std::vector<long long>{c, a, b});

	// Every sort_order in the (single) affected column is distinct after a
	// move; ties would make the id tiebreaker load-bearing where it should
	// only be a backstop. Scoped to the todo column specifically —
	// sort_order is per-column (renumber_column_locked only ever touches
	// one), so collecting it board-wide would pass by coincidence whenever a
	// fixture's cards all happen to share a column, exactly as they do here,
	// and fail spuriously the first time one does not.
	std::vector<int> orders;
	for(const auto& t: db.list_tasks(false))
	{
		if(t.task_status == tasks::status::todo)
		{
			orders.push_back(t.sort_order);
		}
	}
	CHECK(std::set<int>(orders.begin(), orders.end()).size() == orders.size());
}

TEST_CASE("writing to an unknown task reports not_found, not stale")
{
	temp_db        file{"tasks-missing-write"};
	tasks::task_db db{file.path()};

	tasks::update_fields fields;
	fields.title = "Nowhere";

	const auto result = db.update_task(9999, fields, 0, 1);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::not_found);
}

// ── Genuine two-connection concurrency ──────────────────────────────────────
//
// Every case above drives update_task/move_task sequentially on a single
// connection, so the only thing actually exercised is the version-compare
// arithmetic. tests/tasks_test_fixture.hpp's own comment on temp_db explains
// why that is not the property this sub-project's design rests on: "two
// SEPARATE connections racing the same file" is the scenario BEGIN IMMEDIATE
// exists for, and :memory: (or one connection reused) cannot reproduce it.
// These two cases open a second, real connection to the same file and race
// it against the first, following tests/test_user_db.cpp's and
// tests/test_revision_db.cpp's established pattern for this rather than
// inventing a new one.

TEST_CASE("two connections racing an update on the same version: at most one commits, never a blend")
{
	// A coarse smoke test, not the proof — see the next test case, which
	// forces the ordering instead of hoping for it and is where the actual
	// guarantee is pinned. tests/test_revision_db.cpp's own measurement
	// applies here too: a single update_task() call is a small enough
	// critical section (one SELECT, one UPDATE, a couple of small INSERTs)
	// that two threads racing it unsynchronised may not even overlap on
	// every pass. This is kept anyway as a realistic-contention check (no
	// crashes, no blended state, ever) — not as the sole evidence the guard
	// works.
	const auto db_path = unique_temp_db_path("ntr-test-task-concurrency-race");

	constexpr int passes = 20;

	// How many passes produced the answer only a working guard can produce:
	// the loser reading the winner's committed version and refusing with
	// stale, rather than timing out its BEGIN IMMEDIATE (SQLITE_BUSY,
	// thrown) -- a liveness limit of polling-based SQLite locking under
	// load, not a correctness failure. Same reasoning and the same
	// tolerance as test_user_db.cpp's concurrent-demotion race.
	int conclusive = 0;

	for(int pass = 0; pass < passes; ++pass)
	{
		INFO("pass " << pass);
		std::filesystem::remove(db_path);

		long long id      = 0;
		int       version = 0;
		{
			tasks::task_db seed{db_path.string()};
			id      = seed.create_task(minimal_task("Original"), 1);
			version = seed.find_task(id)->version;
		}

		tasks::task_db db_a{db_path.string()};
		tasks::task_db db_b{db_path.string()};

		tasks::update_fields fields_a;
		fields_a.title = "A";
		tasks::update_fields fields_b;
		fields_b.title = "B";

		update_outcome a, b;
		std::thread    ta{[&] { a = try_update(db_a, id, fields_a, version, 1); }};
		std::thread    tb{[&] { b = try_update(db_b, id, fields_b, version, 2); }};
		ta.join();
		tb.join();

		INFO("a: threw=" << a.threw << " what=\"" << a.what << "\" succeeded=" << a.succeeded
		                 << " error=" << static_cast<int>(a.error));
		INFO("b: threw=" << b.threw << " what=\"" << b.what << "\" succeeded=" << b.succeeded
		                 << " error=" << static_cast<int>(b.error));

		// The invariant this test exists to prove, never relaxed regardless
		// of scheduling: two writers racing the SAME expected_version must
		// not both land. That is exactly the lost-update this guard exists
		// to close.
		CHECK_FALSE((a.succeeded && b.succeeded));

		tasks::task_db db_verify{db_path.string()};
		const auto     current = db_verify.find_task(id).value();

		if(a.succeeded || b.succeeded)
		{
			// The database must end in the WINNER's exact state, never a
			// blend of both writers' fields -- what a lost update would
			// produce if the guard let both through even partially.
			const std::string winner_title = a.succeeded ? "A" : "B";
			CHECK(current.title == winner_title);

			const auto& loser = a.succeeded ? b : a;
			CHECK((loser.threw || loser.error == tasks::task_error::stale));

			if(!loser.threw && loser.error == tasks::task_error::stale)
			{
				++conclusive;
			}
		}
		else
		{
			// Believed unreachable under SQLite's locking model once BEGIN
			// IMMEDIATE is in place (whichever connection acquires the
			// RESERVED lock faces no further contention and should always
			// finish), but reported rather than silently accepted if it
			// ever happens.
			FAIL_CHECK("neither update committed under this pass's scheduling");
		}
	}

	std::filesystem::remove(db_path);

	// A floor, not a per-pass requirement, for the same reason
	// test_user_db.cpp's race gives one: a genuinely loaded machine timing a
	// pass's loser out must not report a false regression here. At least one
	// pass must still have produced the answer only a working guard can
	// produce.
	INFO("conclusive passes: " << conclusive << " of " << passes);
	CHECK(conclusive > 0);
}

TEST_CASE("an update that waits for the write lock reads the version it waited for, and is told stale")
{
	// This is the test that actually separates a working BEGIN IMMEDIATE
	// guard from a deferred-BEGIN one, and it does so without depending on
	// how two threads happen to interleave -- see the previous test case's
	// comment on why that could not be relied on alone. Follows
	// tests/test_user_db.cpp's "a demotion that waits for the write lock..."
	// and tests/test_revision_db.cpp's "a save that waits for the write
	// lock..." exactly.
	//
	// The setup forces the ordering question to be answered out loud. A
	// second connection -- "the winner" -- takes the write lock and changes
	// the task's title, then holds the transaction open without committing.
	// update_task() is then asked, on its own connection, to save a
	// DIFFERENT title against the SAME expected_version the winner started
	// from:
	//
	//   * Reading BEFORE taking the lock (a plain deferred BEGIN, i.e. the
	//     bug) sees only the committed database -- the original title and
	//     version -- concludes the versions match, and only then tries to
	//     write. SQLite will not promote a read transaction's SHARED lock to
	//     a write one while another connection holds RESERVED, and returns
	//     SQLITE_BUSY without even consulting the busy handler, because
	//     waiting here could deadlock. The broken version cannot merely race
	//     to a blend -- it cannot complete this interleaving at all. It
	//     throws.
	//   * Taking the lock BEFORE reading (BEGIN IMMEDIATE, the fix) blocks at
	//     the very first statement, before any read, until the winner
	//     commits. It then reads a database in which the version has already
	//     moved on, finds its expected_version stale, and refuses -- no
	//     promotion, no SQLITE_BUSY, no throw.
	//
	// "The call did not throw, and it reported stale" is therefore a signal
	// only the fixed code can produce.
	const auto db_path = unique_temp_db_path("ntr-test-task-concurrency-lock-then-read");
	std::filesystem::remove(db_path);

	long long id           = 0;
	int       seed_version = 0;
	{
		// Seeds through the real API, then closes -- so the winner and the
		// loser below are each a genuinely independent connection to the
		// same file, exactly as northtown_app gives two concurrent /tasks
		// sessions.
		tasks::task_db seed{db_path.string()};
		id           = seed.create_task(minimal_task("Original"), 1);
		seed_version = seed.find_task(id)->version;
	}

	// The winner: an independent raw connection that takes the write lock
	// and changes the title. flush() (not commit()) issues the UPDATE now
	// and leaves the transaction open, so the row is really changed -- and
	// the write lock is really held -- but not yet visible to anyone else.
	// That uncommitted state is exactly what a stale read would miss. A raw
	// Wt::Dbo::Session is used here (not a second task_db) because
	// task_db::update_task() cannot be paused mid-transaction from outside
	// it -- the only way to control exactly when the lock is released.
	Wt::Dbo::Session winner;
	winner.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
	winner.mapClass<tasks::task_record>("task");

	Wt::Dbo::Transaction t_winner{winner};
	auto                 winner_row = winner.find<tasks::task_record>().where("id = ?").bind(id).resultValue();
	REQUIRE(winner_row);
	winner_row.modify()->title = "Winner";
	winner.flush();

	tasks::task_db    loser_db{db_path.string()};
	update_outcome    outcome;
	std::atomic<bool> loser_started{false};

	tasks::update_fields loser_fields;
	loser_fields.title = "Loser";

	// try_update(), not a direct call: an exception escaping a std::thread's
	// entry function is std::terminate, not a failed CHECK -- see
	// try_update()'s own comment above.
	std::thread loser{[&] {
		loser_started.store(true, std::memory_order_release);
		outcome = try_update(loser_db, id, loser_fields, seed_version, 1);
	}};

	// Wait until the losing call is genuinely under way, then give it a
	// generous head start before releasing the lock. This delay is not what
	// makes the fixed code pass -- if the winner had committed first, the
	// fixed code would read the committed state and refuse just the same.
	// It is what guarantees a BROKEN version is actually exercised: its
	// stale read has to happen while the winner's write is still
	// uncommitted, or there is nothing here for this test to catch. 200ms is
	// far longer than the read needs and still far inside the connection's
	// busy timeout, so the fixed version has ample budget left to acquire
	// the lock afterwards.
	while(!loser_started.load(std::memory_order_acquire))
	{
		std::this_thread::yield();
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(200));

	t_winner.commit();
	loser.join();

	INFO("loser: threw=" << outcome.threw << " what=\"" << outcome.what << "\" succeeded=" << outcome.succeeded
	                     << " error=" << static_cast<int>(outcome.error));

	// A throw here would mean the call ran out of its busy timeout despite
	// having the whole remainder of it available after the winner committed
	// -- not the failure this test exists to catch, but still not expected,
	// so it is checked rather than silently tolerated.
	CHECK_FALSE(outcome.threw);
	CHECK_FALSE(outcome.succeeded);
	CHECK(outcome.error == tasks::task_error::stale);

	// The guard's whole point: the database ends in the winner's state, not
	// the loser's and not a blend of both.
	tasks::task_db verify{db_path.string()};
	CHECK(verify.find_task(id)->title == "Winner");

	std::filesystem::remove(db_path);
}

TEST_CASE("a no-op save writes nothing and does not move the version", "[concurrency]")
{
	temp_db        file{"tasks-noop-save"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Chassis mount"), 7);
	const auto loaded = db.find_task(id);
	REQUIRE(loaded.has_value());

	// Exactly what the editor round-trips back when nobody typed anything.
	tasks::update_fields same;
	same.title        = loaded->title;
	same.description  = loaded->description;
	same.type_id      = loaded->type_id;
	same.start_date   = loaded->start_date;
	same.end_date     = loaded->end_date;
	same.assignee_ids = loaded->assignee_ids;

	const auto saved = db.update_task(id, same, loaded->version, 7);
	REQUIRE(saved.has_value());

	SECTION("the version does not move")
	{
		CHECK(saved->version == loaded->version);
		CHECK(db.find_task(id)->version == loaded->version);
	}

	SECTION("no event is recorded")
	{
		// "created" and nothing else.
		const auto events = db.events_for(id);
		REQUIRE(events.size() == 1);
		CHECK(events.front().event_type == "created");
	}

	SECTION("someone else holding the same version is still able to save")
	{
		// THE POINT OF THE WHOLE FIX. Before it, this second save was
		// refused as stale by a first save that changed nothing.
		tasks::update_fields real = same;
		real.title                = "Chassis mount v2";
		const auto other          = db.update_task(id, real, loaded->version, 9);
		REQUIRE(other.has_value());
		CHECK(other->title == "Chassis mount v2");
	}
}

TEST_CASE("a real save still moves the version and records an event", "[concurrency]")
{
	// The other half. A test asserting only the no-op case passes just as
	// well against an implementation whose version never moves at all —
	// which would disable the entire concurrency guard silently.
	temp_db        file{"tasks-real-save"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Intake"), 7);
	const auto loaded = db.find_task(id);
	REQUIRE(loaded.has_value());

	tasks::update_fields changed;
	changed.title       = "Intake redesign";
	changed.description = loaded->description;
	changed.type_id     = loaded->type_id;
	changed.start_date  = loaded->start_date;
	changed.end_date    = loaded->end_date;

	const auto saved = db.update_task(id, changed, loaded->version, 7);
	REQUIRE(saved.has_value());
	CHECK(saved->version > loaded->version);

	const auto events = db.events_for(id);
	REQUIRE(events.size() == 2);
	CHECK(events.back().event_type == "edited");
	REQUIRE(events.back().changes.size() == 1);
	CHECK(events.back().changes.front().field_name == "title");

	// And the stale path still works, so the fix did not disarm the guard.
	CHECK_FALSE(db.update_task(id, changed, loaded->version, 7).has_value());
}

// ── nested_transaction ───────────────────────────────────────────────────

TEST_CASE(
  "update_task and move_task refuse inside a caller's own transaction, rather than run the guard unprotected")
{
	temp_db        file{"tasks-nested-transaction"};
	tasks::task_db db{file.path()};

	const auto id             = db.create_task(minimal_task("Card"), 1);
	const auto loaded         = db.find_task(id).value();
	const auto type_id_result = db.create_type("Mechanical", "#c8102e");
	REQUIRE(type_id_result.has_value());
	const auto type_id = *type_id_result;

	tasks::update_fields fields;
	fields.title = "Attempted from inside";

	{
		// The shape docs/known-issues.md predicts for this sub-project's
		// editors: a caller composing several task_db calls already holds a
		// transaction and calls in. BEGIN IMMEDIATE cannot be slipped in
		// ahead of a transaction that has already opened deferred, so
		// acting anyway would run the version guard unprotected -- the
		// exact race the rest of this file exists to close.
		tasks::task_db::transaction_scope outer{db};
		REQUIRE(db.in_transaction());

		// .error() on an engaged std::expected is UB, so has_value() is
		// checked first, explicitly, rather than folded into one CHECK: if
		// the nested_transaction guard ever regressed to returning a value,
		// a CHECK straight through to .error() could not be relied on to
		// fail loudly instead of reading garbage.
		const auto update_result = db.update_task(id, fields, loaded.version, 1);
		REQUIRE_FALSE(update_result.has_value());
		CHECK(update_result.error() == tasks::task_error::nested_transaction);

		const auto move_result = db.move_task(id, tasks::status::review, 0, loaded.version, 1);
		REQUIRE_FALSE(move_result.has_value());
		CHECK(move_result.error() == tasks::task_error::nested_transaction);

		// delete_type() is read-then-write the same way, and refuses the
		// same way — bool rather than task_error, since that is its whole
		// return type, but the refusal (not acting unprotected) is the same
		// guard as the two above.
		CHECK_FALSE(db.delete_type(type_id));
	}

	// Refused means refused: neither call wrote anything, even though both
	// were handed a currently-correct expected_version.
	const auto after = db.find_task(id).value();
	CHECK(after.title == "Card");
	CHECK(after.task_status == tasks::status::todo);
	CHECK(after.version == loaded.version);

	// The type survives too: the refused delete_type() above deleted
	// nothing.
	CHECK(db.list_types().size() == 1);
}

// ── A refusal must not silently re-flush an earlier success ────────────────

TEST_CASE("a stale refusal after a successful update does not silently re-write the successful one")
{
	// The specific shape Task 7's board_view::perform_move exercises: one
	// long-lived task_db handles a successful write, then later a refused
	// one, then reads the row back on that SAME connection to report the
	// truth -- exactly current_state()'s documented purpose. If
	// update_task()'s successful branch left anything dirty behind after
	// its own transaction closed, the read below (or the refusal's own
	// query) would flush it a second time, silently, outside any version
	// check -- advancing the stored version past what the successful call
	// already returned, or reviving a field the caller never asked to
	// change again.
	temp_db        file{"tasks-no-leftover-dirty"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Original"), 1);
	const auto loaded = db.find_task(id).value();

	auto good_fields       = fields_from(loaded);
	good_fields.title      = "Good";
	const auto good_result = db.update_task(id, good_fields, loaded.version, 1);
	REQUIRE(good_result.has_value());

	// A second write, on the SAME connection, holding the version from
	// BEFORE the successful write above -- guaranteed stale.
	auto stale_fields       = fields_from(loaded);
	stale_fields.title      = "Should never land";
	const auto stale_result = db.update_task(id, stale_fields, loaded.version, 2);
	REQUIRE_FALSE(stale_result.has_value());
	CHECK(stale_result.error() == tasks::task_error::stale);

	// The read that would expose a leftover: if the successful write's
	// mutator proxy had outlived its own transaction, this find_task() call
	// (Query::resultValue() flushes first) would silently re-run that
	// write's UPDATE a second time before returning anything.
	const auto final_state = db.find_task(id).value();

	// Title must be exactly the successful write's, never the refused
	// write's and never reverted.
	CHECK(final_state.title == "Good");

	// The version must be exactly what the successful call already
	// returned -- not one further, which a silent re-flush would produce,
	// and not the pre-write version, which a lost update would leave.
	CHECK(final_state.version == good_result->version);
}

// ── Archiving is version-checked like every other task write ──────────────

TEST_CASE("archiving against the current version succeeds and records the event")
{
	temp_db        file{"tasks-archive-fresh"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Chassis"), 1);
	const auto loaded = db.find_task(id).value();
	REQUIRE_FALSE(loaded.is_archived);

	const auto result = db.archive_task(id, loaded.version, /*actor_id=*/3);
	REQUIRE(result.has_value());
	CHECK(result->is_archived);
	// The returned entry is what the caller carries forward as its next
	// expected_version — a stale one here would refuse the very next write
	// against a row nobody else touched.
	CHECK(result->version > loaded.version);

	const auto events = db.events_for(id);
	REQUIRE_FALSE(events.empty());
	CHECK(events.back().event_type == "archived");
	CHECK(events.back().actor_id == 3);
}

TEST_CASE("unarchiving against the current version succeeds and records its own event")
{
	temp_db        file{"tasks-unarchive-fresh"};
	tasks::task_db db{file.path()};

	const auto id       = db.create_task(minimal_task("Chassis"), 1);
	const auto archived = db.archive_task(id, db.find_task(id).value().version, 1);
	REQUIRE(archived.has_value());

	const auto result = db.unarchive_task(id, archived->version, /*actor_id=*/4);
	REQUIRE(result.has_value());
	CHECK_FALSE(result->is_archived);

	const auto events = db.events_for(id);
	REQUIRE_FALSE(events.empty());
	CHECK(events.back().event_type == "unarchived");
}

TEST_CASE("archiving against a stale version is refused and changes nothing")
{
	temp_db        file{"tasks-archive-stale"};
	tasks::task_db db{file.path()};

	const auto id    = db.create_task(minimal_task("Original"), 1);
	const auto first = db.find_task(id).value();

	// Someone else writes first, moving the version on.
	auto theirs  = fields_from(first);
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, first.version, /*actor_id=*/2).has_value());

	// We archive holding the version we were looking at before they wrote.
	const auto result = db.archive_task(id, first.version, /*actor_id=*/1);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::stale);

	// Refused means refused: not archived, and their title still stands.
	const auto after = db.find_task(id).value();
	CHECK_FALSE(after.is_archived);
	CHECK(after.title == "Theirs");

	// And no event was recorded for the write that never happened.
	for(const auto& event: db.events_for(id))
	{
		CHECK(event.event_type != "archived");
	}
}

TEST_CASE("archiving an unknown id is not_found rather than a silent no-op")
{
	temp_db        file{"tasks-archive-missing"};
	tasks::task_db db{file.path()};

	const auto result = db.archive_task(4242, /*expected_version=*/0, /*actor_id=*/1);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::not_found);
}

TEST_CASE("archive_task refuses inside a caller's own transaction, rather than run the guard unprotected")
{
	temp_db        file{"tasks-archive-nested"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Card"), 1);
	const auto loaded = db.find_task(id).value();

	{
		tasks::task_db::transaction_scope outer{db};
		REQUIRE(db.in_transaction());

		// has_value() checked first and separately, for the reason the
		// update_task/move_task case above spells out: .error() on an
		// engaged std::expected is UB.
		const auto result = db.archive_task(id, loaded.version, 1);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error() == tasks::task_error::nested_transaction);
	}

	const auto after = db.find_task(id).value();
	CHECK_FALSE(after.is_archived);
	CHECK(after.version == loaded.version);
}

// ── An archived task is frozen ────────────────────────────────────────────
//
// "Put this away" means the record stops changing. Every write below is
// refused at the DATA layer, not merely hidden by a widget: a refusal that
// lives only in the rendering is a refusal any other caller walks straight
// past.

TEST_CASE("an archived task refuses a save, and writes nothing")
{
	temp_db        file{"frozen-save"};
	tasks::task_db db{file.path()};

	const auto id       = db.create_task(minimal_task("Original"), 1);
	const auto archived = db.archive_task(id, db.find_task(id).value().version, 1);
	REQUIRE(archived.has_value());

	auto fields  = fields_from(*archived);
	fields.title = "Edited after archiving";

	// Handed a currently-correct expected_version, so this is refused for
	// being archived and for no other reason.
	const auto result = db.update_task(id, fields, archived->version, /*actor_id=*/1);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::archived);

	const auto after = db.find_task(id).value();
	CHECK(after.title == "Original");
	CHECK(after.version == archived->version);
}

TEST_CASE("an archived task refuses a new comment")
{
	temp_db        file{"frozen-comment"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Original"), 1);
	REQUIRE(db.archive_task(id, db.find_task(id).value().version, 1).has_value());

	CHECK(db.post_comment(id, /*author_id=*/1, "after the fact", {}) == 0);
	CHECK(db.comments_for(id).empty());
}

TEST_CASE("an archived task refuses an edit or a delete of an existing comment")
{
	temp_db        file{"frozen-comment-edit"};
	tasks::task_db db{file.path()};

	const auto id         = db.create_task(minimal_task("Original"), 1);
	const auto comment_id = db.post_comment(id, 1, "said before archiving", {});
	REQUIRE(comment_id != 0);
	const auto loaded = db.comments_for(id).front();

	REQUIRE(db.archive_task(id, db.find_task(id).value().version, 1).has_value());

	const auto edited = db.edit_comment(comment_id, "rewritten after", loaded.version, 1, {});
	REQUIRE_FALSE(edited.has_value());
	CHECK(edited.error() == tasks::task_error::archived);

	CHECK_FALSE(db.delete_comment(comment_id, 1, {}));

	// The comment stands exactly as it was: not rewritten, not soft-deleted.
	const auto after = db.comments_for(id).front();
	CHECK(after.body == "said before archiving");
	CHECK_FALSE(after.is_deleted);
}

TEST_CASE("an archived task refuses an attachment, and refuses deleting one")
{
	temp_db        file{"frozen-attachment"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Original"), 1);

	tasks::accepted_attachment accepted;
	accepted.display_name = "drawing.png";
	accepted.kind         = "png";
	accepted.bytes        = "fake png bytes";
	const auto existing   = db.add_attachment(id, 1, accepted, "a drawing");
	REQUIRE(existing != 0);

	REQUIRE(db.archive_task(id, db.find_task(id).value().version, 1).has_value());

	accepted.display_name = "later.png";
	CHECK(db.add_attachment(id, 1, accepted, "added after archiving") == 0);
	CHECK_FALSE(db.delete_attachment(existing, 1, {}));

	// One attachment, the one that was there before: nothing added, nothing
	// removed.
	REQUIRE(db.attachments_for(id).size() == 1);
	CHECK(db.attachments_for(id).front().id == existing);
}

// ── The two exemptions ────────────────────────────────────────────────────

TEST_CASE("an archived task can still be unarchived")
{
	// Otherwise the freeze is permanent and the Archive button is a one-way
	// door — the archive flag write is necessarily exempt from its own rule.
	temp_db        file{"frozen-unarchive"};
	tasks::task_db db{file.path()};

	const auto id       = db.create_task(minimal_task("Original"), 1);
	const auto archived = db.archive_task(id, db.find_task(id).value().version, 1);
	REQUIRE(archived.has_value());

	const auto restored = db.unarchive_task(id, archived->version, 1);
	REQUIRE(restored.has_value());
	CHECK_FALSE(restored->is_archived);
}

TEST_CASE("removing a user still purges their assignment from an archived task")
{
	// docs/known-issues.md: current state must not name someone who is gone.
	// The purge is a system write, not a person editing, and it must reach
	// archived tasks too — otherwise the archive keeps naming departed
	// members forever.
	temp_db        file{"frozen-purge"};
	tasks::task_db db{file.path()};

	auto fields         = minimal_task("Original");
	fields.assignee_ids = {42};
	const auto id       = db.create_task(fields, 1);
	REQUIRE(db.find_task(id).value().assignee_ids.size() == 1);

	REQUIRE(db.archive_task(id, db.find_task(id).value().version, 1).has_value());

	CHECK(db.purge_assignments_for_user(42) == 1);
	CHECK(db.find_task(id).value().assignee_ids.empty());
}

// ── An archiving note and the archive are one atomic fact ─────────────────

TEST_CASE("an archiving note is written with the archive, as one transaction")
{
	temp_db        file{"archive-note"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Retired jig"), 1);

	const auto result = db.archive_task(id, db.find_task(id).value().version, /*actor_id=*/7,
	                                    tasks::archive_note{"Superseded by the new jig.", {}});
	REQUIRE(result.has_value());
	CHECK(result->is_archived);

	const auto comments = db.comments_for(id);
	REQUIRE(comments.size() == 1);
	CHECK(comments.front().body == "Superseded by the new jig.");
	CHECK(comments.front().author_id == 7);
}

TEST_CASE("a stale archive with a note writes NEITHER the archive nor the note")
{
	// The whole reason the note moved inside the archive's transaction.
	// Posting it separately first meant a refused archive left an
	// explanation standing for something that never happened.
	temp_db        file{"archive-note-stale"};
	tasks::task_db db{file.path()};

	const auto id    = db.create_task(minimal_task("Original"), 1);
	const auto first = db.find_task(id).value();

	// Someone else writes first.
	auto theirs  = fields_from(first);
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, first.version, /*actor_id=*/2).has_value());

	const auto result =
	  db.archive_task(id, first.version, /*actor_id=*/1, tasks::archive_note{"Superseded by the new jig.", {}});
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::stale);

	CHECK_FALSE(db.find_task(id).value().is_archived);
	// The note is gone with it — not left behind explaining an archive that
	// did not happen.
	CHECK(db.comments_for(id).empty());
}

TEST_CASE("a blank note archives the task and writes no comment")
{
	temp_db        file{"archive-note-blank"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Retired jig"), 1);
	const auto result = db.archive_task(id, db.find_task(id).value().version, 1, tasks::archive_note{"   ", {}});
	REQUIRE(result.has_value());
	CHECK(result->is_archived);
	CHECK(db.comments_for(id).empty());
}

TEST_CASE("a mention in an archiving note resolves and engages that member's watch")
{
	// The note is an ordinary comment, so everything a comment does it does
	// — including pulling a mentioned member in. Their watch is engaged
	// after the commit, on a task that is archived by then; watching an
	// archived task is deliberately still allowed.
	temp_db        file{"archive-note-mention"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Retired jig"), 1);

	const std::vector<tasks::roster_entry> roster{{42, "Dana Okonkwo"}};
	const auto result = db.archive_task(id, db.find_task(id).value().version, /*actor_id=*/1,
	                                    tasks::archive_note{"@Dana Okonkwo this is going away.", roster});
	REQUIRE(result.has_value());

	const auto comments = db.comments_for(id);
	REQUIRE(comments.size() == 1);
	const auto mentioned = db.mentioned_in(comments.front().id);
	REQUIRE(mentioned.size() == 1);
	CHECK(mentioned.front() == 42);
	CHECK(db.watch_for(42, id).watching());
}

TEST_CASE("unarchiving takes no note parameter at all")
{
	// Not a runtime assertion — a compile-time one. unarchive_task has no
	// note parameter to pass, so "unarchive with a note" is unrepresentable
	// rather than documented-and-ignored. This case exists to pin the
	// signature: if unarchive_task ever grows one, the reviewer has to
	// delete this comment deliberately.
	temp_db        file{"archive-note-unarchive"};
	tasks::task_db db{file.path()};

	const auto id       = db.create_task(minimal_task("Retired jig"), 1);
	const auto archived = db.archive_task(id, db.find_task(id).value().version, 1, std::nullopt);
	REQUIRE(archived.has_value());

	const auto restored = db.unarchive_task(id, archived->version, 1);
	REQUIRE(restored.has_value());
	CHECK_FALSE(restored->is_archived);
	CHECK(db.comments_for(id).empty());
}

// Every task_db write that reads before it writes — the check-then-inserts
// (a watch, a member's preferences), a notification marked, a comment posted or
// deleted, an attachment added or removed, a type created or renamed, an
// account's assignments purged — takes the write lock first
// (task_db::check_then_write). Under a deferred BEGIN the read holds a SHARED
// lock, and the write after it must promote that lock while another session
// may hold the write lock: SQLite then answers SQLITE_BUSY ("database is
// locked") at once rather than wait, since waiting could deadlock. In the app
// that exception escaped the event handler and Wt ended the session: "Create
// and open" created the task, its auto-watch hit the lock with three other
// sessions writing, and the browser came back to a fresh board (e2e
// a11y-states' fixture, once in a full run). With the lock taken first the
// call waits for the other writer instead of failing.
//
// The worker thread only records what happened; every assertion is made
// here, after join(): Catch2's assertions are not thread-safe.
TEST_CASE("every read-then-write waits for another session's held write lock instead of failing")
{
	struct write_case
	{
		const char* name;
		// Run before the other session takes the lock; returns an id the
		// write needs (a comment, an attachment, a type), or 0.
		std::function<long long(tasks::task_db&, long long task_id)> seed;
		// The write under test; true when it reported success.
		std::function<bool(tasks::task_db&, long long task_id, long long seeded)> write;
		// Whether its effect is in the database afterwards.
		std::function<bool(tasks::task_db&, long long task_id, long long seeded, const std::string& path)> landed;
	};
	const auto no_seed = [](tasks::task_db&, long long) { return 0LL; };
	// One unread row for 7 (who watches; 1 comments), and its id.
	const auto unread_seed = [](tasks::task_db& db, long long id) {
		db.set_watching(7, id, true);
		REQUIRE(db.post_comment(id, 1, "For you", {}) != 0);
		return db.unread_for(7, 0).at(0).id;
	};
	const auto attachment_seed = [](tasks::task_db& db, long long id) {
		tasks::accepted_attachment accepted;
		accepted.display_name = "drawing.png";
		accepted.kind         = "png";
		accepted.bytes        = "fake png bytes";
		return db.add_attachment(id, 1, accepted, "a drawing");
	};
	const std::vector<write_case> cases{
	  {"set_watching", no_seed,
	   [](tasks::task_db& db, long long id, long long) {
		   db.set_watching(7, id, true);
		   return true;
	   },
	   [](tasks::task_db& db, long long id, long long, const std::string&) {
		   return db.watch_for(7, id).watching();
	   }},
	  {"mark_notification_read", unread_seed,
	   [](tasks::task_db& db, long long, long long row) { return db.mark_notification_read(7, row); },
	   [](tasks::task_db& db, long long, long long, const std::string&) { return db.unread_count(7) == 0; }},
	  {"mark_task_viewed", unread_seed,
	   [](tasks::task_db& db, long long id, long long) { return db.mark_task_viewed(7, id) == 1; },
	   [](tasks::task_db& db, long long, long long, const std::string&) { return db.unread_count(7) == 0; }},
	  {"mark_all_read", unread_seed,
	   [](tasks::task_db& db, long long, long long) {
		   db.mark_all_read(7);
		   return true;
	   },
	   [](tasks::task_db& db, long long, long long, const std::string&) { return db.unread_count(7) == 0; }},
	  {"set_prefs", no_seed,
	   [](tasks::task_db& db, long long, long long) {
		   tasks::user_prefs_entry prefs;
		   prefs.watch_on_create = false;
		   db.set_prefs(7, prefs);
		   return true;
	   },
	   [](tasks::task_db& db, long long, long long, const std::string&) {
		   return !db.prefs_for(7).watch_on_create;
	   }},
	  {"post_comment", no_seed,
	   [](tasks::task_db& db, long long id, long long) { return db.post_comment(id, 1, "Held up", {}) != 0; },
	   [](tasks::task_db& db, long long id, long long, const std::string&) {
		   return db.comments_for(id).size() == 1;
	   }},
	  {"delete_comment", [](tasks::task_db& db, long long id) { return db.post_comment(id, 1, "Going", {}); },
	   [](tasks::task_db& db, long long, long long comment) { return db.delete_comment(comment, 1, {}); },
	   [](tasks::task_db& db, long long id, long long, const std::string&) {
		   const auto all = db.comments_for(id);
		   return all.size() == 1 && all.front().is_deleted;
	   }},
	  {"add_attachment", no_seed,
	   [attachment_seed](tasks::task_db& db, long long id, long long) { return attachment_seed(db, id) != 0; },
	   [](tasks::task_db& db, long long id, long long, const std::string&) {
		   return db.attachments_for(id).size() == 1;
	   }},
	  {"delete_attachment", attachment_seed,
	   [](tasks::task_db& db, long long, long long attachment) { return db.delete_attachment(attachment, 1, {}); },
	   [](tasks::task_db& db, long long id, long long, const std::string&) {
		   return db.attachments_for(id).empty();
	   }},
	  {"remove_attachment", attachment_seed,
	   [](tasks::task_db& db, long long, long long attachment) {
		   return db.remove_attachment(attachment, 1, "", false, {}).row_removed;
	   },
	   [](tasks::task_db& db, long long id, long long, const std::string&) {
		   return db.attachments_for(id).empty();
	   }},
	  {"create_type", no_seed,
	   [](tasks::task_db& db, long long, long long) { return db.create_type("Held", "#336699").has_value(); },
	   [](tasks::task_db& db, long long, long long, const std::string&) { return db.list_types().size() == 1; }},
	  {"update_type", [](tasks::task_db& db, long long) { return db.create_type("Before", "#336699").value(); },
	   [](tasks::task_db& db, long long, long long type) {
		   return db.update_type(type, "After", "#336699").has_value();
	   },
	   [](tasks::task_db& db, long long, long long, const std::string&) {
		   const auto types = db.list_types();
		   return types.size() == 1 && types.front().name == "After";
	   }},
	  {"purge_assignments_for_user",
	   [](tasks::task_db& db, long long) {
		   auto fields         = minimal_task("Assigned");
		   fields.assignee_ids = {7};
		   return db.create_task(fields, 1);
	   },
	   [](tasks::task_db& db, long long, long long) { return db.purge_assignments_for_user(7) == 1; },
	   [](tasks::task_db& db, long long, long long assigned, const std::string&) {
		   return db.find_task(assigned)->assignee_ids.empty();
	   }},
	};

	for(const auto& c: cases)
	{
		INFO(c.name);
		const auto db_path = unique_temp_db_path("ntr-test-task-concurrency-read-then-write");
		std::filesystem::remove(db_path);

		long long id     = 0;
		long long seeded = 0;
		{
			tasks::task_db seed{db_path.string()};
			id     = seed.create_task(minimal_task("Watched"), 1);
			seeded = c.seed(seed, id);
		}

		// Another session mid-write: the write lock held, not yet committed.
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
		other.mapClass<tasks::task_record>("task");
		Wt::Dbo::Transaction t_other{other};
		auto                 row = other.find<tasks::task_record>().where("id = ?").bind(id).resultValue();
		REQUIRE(row);
		row.modify()->title = "Renamed elsewhere";
		other.flush();

		tasks::task_db    db{db_path.string()};
		std::atomic<bool> started{false};
		bool              threw     = false;
		bool              succeeded = false;
		// Read on the thread that wrote: a connection is per thread
		// (db/shared_connection.hpp), and the flag is the connection's.
		bool        immediate = false;
		std::string what;
		std::thread writer{[&] {
			started.store(true, std::memory_order_release);
			try
			{
				succeeded = c.write(db, id, seeded);
				immediate = db.last_transaction_was_immediate();
			}
			catch(const std::exception& e)
			{
				threw = true;
				what  = e.what();
			}
		}};
		while(!started.load(std::memory_order_acquire))
		{
			std::this_thread::yield();
		}
		// Long enough for a deferred read to have taken SHARED under the
		// held write, well inside the busy timeout.
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		t_other.commit();
		writer.join();

		INFO("threw=" << threw << " what=\"" << what << "\"");
		CHECK_FALSE(threw);
		CHECK(succeeded);
		CHECK(immediate);
		CHECK(c.landed(db, id, seeded, db_path.string()));
		std::filesystem::remove(db_path);
	}
}
