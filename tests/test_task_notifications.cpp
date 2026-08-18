// test_task_notifications — the derived feed. Nothing here is stored, so
// every assertion is really about the query agreeing with the history.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <thread>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

TEST_CASE("you are not notified about a task you do not watch", "[notifications]")
{
	temp_db        file{"tasks-notify-unwatched"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	REQUIRE(db.post_comment(id, 7, "starting on this", {}) != 0);

	CHECK(db.unread_count(99) == 0);
	CHECK(db.unread_for(99, 0).empty());
}

TEST_CASE("a watcher is notified about someone else's comment", "[notifications]")
{
	temp_db        file{"tasks-notify-comment"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "bolt pattern looks off", {}) != 0);

	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().task_id == id);
	CHECK(unread.front().task_title == "Chassis mount");
	CHECK(unread.front().actor_id == 7);
	CHECK(unread.front().kind == "commented");
}

TEST_CASE("you are never notified about your own actions", "[notifications]")
{
	temp_db        file{"tasks-notify-self"};
	tasks::task_db db{file.path()};

	// 7 creates it, so 7 watches it — and must still hear nothing about
	// their own comment.
	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	REQUIRE(db.watch_for(7, id).watching());
	REQUIRE(db.post_comment(id, 7, "note to self", {}) != 0);

	CHECK(db.unread_count(7) == 0);
}

TEST_CASE("a mention is labelled as one", "[notifications]")
{
	temp_db        file{"tasks-notify-mention"};
	tasks::task_db db{file.path()};
	const std::vector<tasks::roster_entry> roster{{99, "Alice Nguyen"}};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	REQUIRE(db.post_comment(id, 7, "@Alice Nguyen can you check", roster) != 0);

	// The mention watched her (Task 7), so no set_watching is needed here —
	// that is the point of the sticky rule, and this asserts it end to end.
	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().kind == "mentioned");
}

TEST_CASE("task edits and moves are notified too", "[notifications]")
{
	temp_db        file{"tasks-notify-events"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);

	const auto loaded = db.find_task(id);
	tasks::update_fields fields;
	fields.title = "Chassis mount v2";
	REQUIRE(db.update_task(id, fields, loaded->version, 7).has_value());

	const auto after = db.find_task(id);
	REQUIRE(db.move_task(id, tasks::status::in_progress, 0, after->version, 7).has_value());

	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 2);
	// Newest first.
	CHECK(unread[0].kind == "moved");
	CHECK(unread[1].kind == "edited");
}

TEST_CASE("marking a task read clears it and nothing else", "[notifications]")
{
	temp_db        file{"tasks-notify-mark"};
	tasks::task_db db{file.path()};

	const auto first  = db.create_task(minimal_task("Chassis mount"), 7);
	const auto second = db.create_task(minimal_task("Intake"), 7);
	db.set_watching(99, first, true);
	db.set_watching(99, second, true);
	REQUIRE(db.post_comment(first, 7, "one", {}) != 0);
	REQUIRE(db.post_comment(second, 7, "two", {}) != 0);
	REQUIRE(db.unread_count(99) == 2);

	db.mark_read(99, first);

	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().task_id == second);
}

TEST_CASE("activity after a read mark is unread again", "[notifications]")
{
	// The watermark is a point in time, not a flag. Without this, marking
	// read once would silence a task forever.
	temp_db        file{"tasks-notify-rewatermark"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "one", {}) != 0);
	db.mark_read(99, id);
	REQUIRE(db.unread_count(99) == 0);

	// A WDateTime comparison at one-second resolution needs the second
	// comment to land in a later second than the mark.
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));
	REQUIRE(db.post_comment(id, 7, "two", {}) != 0);

	CHECK(db.unread_count(99) == 1);
}

TEST_CASE("mark_all_read clears every watched task", "[notifications]")
{
	temp_db        file{"tasks-notify-mark-all"};
	tasks::task_db db{file.path()};

	const auto first  = db.create_task(minimal_task("Chassis mount"), 7);
	const auto second = db.create_task(minimal_task("Intake"), 7);
	db.set_watching(99, first, true);
	db.set_watching(99, second, true);
	REQUIRE(db.post_comment(first, 7, "one", {}) != 0);
	REQUIRE(db.post_comment(second, 7, "two", {}) != 0);

	db.mark_all_read(99);
	CHECK(db.unread_count(99) == 0);
}

TEST_CASE("an explicit unwatch silences a task", "[notifications]")
{
	temp_db        file{"tasks-notify-unwatch"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "one", {}) != 0);
	REQUIRE(db.unread_count(99) == 1);

	db.set_watching(99, id, false);
	CHECK(db.unread_count(99) == 0);
}

TEST_CASE("the limit caps the list but not the count", "[notifications]")
{
	// The badge shows a total and a few rows; they must not disagree.
	temp_db        file{"tasks-notify-limit"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	for(int i = 0; i < 5; ++i)
	{
		REQUIRE(db.post_comment(id, 7, "comment " + std::to_string(i), {}) != 0);
	}

	CHECK(db.unread_count(99) == 5);
	CHECK(db.unread_for(99, 3).size() == 3);
	CHECK(db.unread_for(99, 0).size() == 5);
}
