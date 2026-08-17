#include <catch2/catch_test_macros.hpp>

#include <set>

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

	// Every sort_order in the column is distinct after a move; ties would make
	// the id tiebreaker load-bearing where it should only be a backstop.
	std::vector<int> orders;
	for(const auto& t: db.list_tasks(false))
	{
		orders.push_back(t.sort_order);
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
