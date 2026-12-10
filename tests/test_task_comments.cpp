// test_task_comments — the thread, its audit, and the one rule that keeps
// conversation from tripping the task's concurrency guard.
#include <catch2/catch_test_macros.hpp>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

TEST_CASE("posting a comment does not touch the task's version", "[comments]")
{
	// The rule the whole design rests on. If a comment bumped the task's
	// version, every comment would invalidate every open editor.
	temp_db        file{"tasks-comment-version"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Chassis mount"), 7);
	const auto before = db.find_task(id);
	REQUIRE(before.has_value());

	REQUIRE(db.post_comment(id, 9, "Bolt pattern looks off", {}) != 0);

	CHECK(db.find_task(id)->version == before->version);

	// Stated as behaviour: an editor loaded before the comment can still save.
	tasks::update_fields fields;
	fields.title       = "Chassis mount v2";
	fields.description = before->description;
	fields.type_id     = before->type_id;
	CHECK(db.update_task(id, fields, before->version, 7).has_value());
}

TEST_CASE("a task edit still bumps the version", "[comments]")
{
	// The other half. Asserting only the above passes against an
	// implementation whose version column never moves at all.
	temp_db        file{"tasks-comment-version-other"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Intake"), 7);
	const auto before = db.find_task(id);

	tasks::update_fields fields;
	fields.title = "Intake redesign";
	REQUIRE(db.update_task(id, fields, before->version, 7).has_value());
	CHECK(db.find_task(id)->version > before->version);
}

TEST_CASE("comments come back oldest first, with their author and body", "[comments]")
{
	temp_db        file{"tasks-comment-list"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Chassis mount"), 7);
	const auto first  = db.post_comment(id, 9, "Bolt pattern looks off", {});
	const auto second = db.post_comment(id, 11, "Agreed, remeasuring", {});

	const auto thread = db.comments_for(id);
	REQUIRE(thread.size() == 2);
	CHECK(thread[0].id == first);
	CHECK(thread[0].author_id == 9);
	CHECK(thread[0].body == "Bolt pattern looks off");
	CHECK(thread[1].id == second);
	CHECK(thread[1].created_at.isValid());
}

TEST_CASE("a blank comment is refused", "[comments]")
{
	temp_db        file{"tasks-comment-blank"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 7);

	CHECK(db.post_comment(id, 9, "", {}) == 0);
	CHECK(db.post_comment(id, 9, "   \n\t ", {}) == 0);
	CHECK(db.comments_for(id).empty());
}

TEST_CASE("a comment on a task that does not exist is refused", "[comments]")
{
	temp_db        file{"tasks-comment-orphan"};
	tasks::task_db db{file.path()};
	CHECK(db.post_comment(4242, 9, "into the void", {}) == 0);
}

TEST_CASE("edit_comment refuses a blank body with a distinct error, not not_found", "[comments]")
{
	// blank_body used to share not_found with an actually-missing or
	// already-deleted comment, which made it impossible for a caller to
	// tell "you blanked it" (worth re-showing the edit form over) from
	// "it's gone" (nothing left to show). comment_thread::perform_edit
	// relies on this distinction to decide whether to reopen the edit
	// form with an error or close it.
	temp_db        file{"tasks-comment-blank-edit"};
	tasks::task_db db{file.path()};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "original", {});
	const auto loaded     = db.comments_for(task_id).front();

	const auto refused = db.edit_comment(comment_id, "   \n\t ", loaded.version, 9, {});
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error() == tasks::task_error::blank_body);

	// And, like a stale refusal, nothing was written.
	CHECK(db.comments_for(task_id).front().body == "original");

	// A genuinely missing comment is still not_found, distinctly.
	const auto missing = db.edit_comment(comment_id + 999, "anything", 1, 9, {});
	REQUIRE_FALSE(missing.has_value());
	CHECK(missing.error() == tasks::task_error::not_found);
}

TEST_CASE("a stale comment edit is refused and keeps the stored body", "[comments]")
{
	temp_db        file{"tasks-comment-stale"};
	tasks::task_db db{file.path()};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "Bolt pattern looks off", {});

	const auto loaded = db.comments_for(task_id).front();

	// Someone else edits first.
	REQUIRE(db.edit_comment(comment_id, "Bolt pattern is off by 2mm", loaded.version, 9, {}).has_value());

	// The second writer, still holding the old version, is refused.
	const auto refused = db.edit_comment(comment_id, "never mind", loaded.version, 9, {});
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error() == tasks::task_error::stale);

	// And nothing was written.
	CHECK(db.comments_for(task_id).front().body == "Bolt pattern is off by 2mm");
}

TEST_CASE("a fresh comment edit succeeds", "[comments]")
{
	// Both halves. A test asserting only the refusal passes just as well
	// against an implementation that refuses everything.
	temp_db        file{"tasks-comment-fresh"};
	tasks::task_db db{file.path()};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "first", {});
	const auto loaded     = db.comments_for(task_id).front();

	const auto saved = db.edit_comment(comment_id, "second", loaded.version, 9, {});
	REQUIRE(saved.has_value());
	CHECK(saved->body == "second");
	CHECK(saved->version > loaded.version);
}

TEST_CASE("deleting a comment keeps the row and clears the body", "[comments]")
{
	temp_db        file{"tasks-comment-delete"};
	tasks::task_db db{file.path()};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "regrettable", {});
	REQUIRE(db.post_comment(task_id, 11, "after", {}) != 0);

	REQUIRE(db.delete_comment(comment_id, 9, {}));

	const auto thread = db.comments_for(task_id);
	REQUIRE(thread.size() == 2); // the row STAYS
	CHECK(thread[0].is_deleted);
	CHECK(thread[0].body.empty());
	CHECK_FALSE(thread[1].is_deleted);

	CHECK_FALSE(db.delete_comment(comment_id, 9, {})); // already gone
}

TEST_CASE("the comment audit records what was said before an edit", "[comments]")
{
	temp_db        file{"tasks-comment-audit"};
	tasks::task_db db{file.path()};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "original", {});
	const auto loaded     = db.comments_for(task_id).front();
	REQUIRE(db.edit_comment(comment_id, "revised", loaded.version, 9, {}).has_value());
	REQUIRE(db.delete_comment(comment_id, 3, {}));

	const auto events = db.comment_events(comment_id);
	REQUIRE(events.size() == 3);

	CHECK(events[0].event_type == "posted");
	CHECK(events[0].new_body == "original");

	CHECK(events[1].event_type == "edited");
	CHECK(events[1].old_body == "original"); // "who changed what they said"
	CHECK(events[1].new_body == "revised");

	CHECK(events[2].event_type == "deleted");
	CHECK(events[2].actor_id == 3); // a coach, not the author
	CHECK(events[2].old_body == "revised");
}

TEST_CASE("a mention is stored and watches the mentioned member", "[comments][mentions]")
{
	temp_db                                file{"tasks-comment-mention"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{1, "Alice Nguyen"}, {2, "Ben Okoro"}};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "@Alice Nguyen can you measure this?", roster);
	REQUIRE(comment_id != 0);

	CHECK(db.mentioned_in(comment_id) == std::vector<long long>{1});
	CHECK(db.comments_for(task_id).front().mentioned_ids == std::vector<long long>{1});

	SECTION("the mentioned member now watches the task")
	{
		CHECK(db.watch_for(1, task_id).watching());
	}

	SECTION("so does the author, having engaged deliberately")
	{
		CHECK(db.watch_for(9, task_id).watching());
	}
}

TEST_CASE("a mention overturns an explicit unwatch", "[comments][mentions]")
{
	// The sticky-unwatch exception, end to end. Without it a mention aimed
	// at someone who had unwatched would go nowhere, and the sender would
	// get no signal it was ignored.
	temp_db                                file{"tasks-comment-mention-reengage"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{1, "Alice Nguyen"}};

	const auto task_id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(1, task_id, false);
	REQUIRE(db.watch_for(1, task_id).value == tasks::watch_state::kind::explicitly_off);

	REQUIRE(db.post_comment(task_id, 9, "@Alice Nguyen sorry, one more", roster) != 0);
	CHECK(db.watch_for(1, task_id).watching());
}

TEST_CASE("an ordinary comment does not overturn someone else's unwatch", "[comments][mentions]")
{
	// The other half: only a MENTION re-engages a third party. An unrelated
	// comment must leave the opt-out standing.
	temp_db                                file{"tasks-comment-no-reengage"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{1, "Alice Nguyen"}};

	const auto task_id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(1, task_id, false);

	REQUIRE(db.post_comment(task_id, 9, "moving this along", roster) != 0);
	CHECK_FALSE(db.watch_for(1, task_id).watching());
}

TEST_CASE("an unresolved mention stores nothing", "[comments][mentions]")
{
	temp_db                                file{"tasks-comment-mention-miss"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{1, "Alice Nguyen"}};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "@Alice Ngyuen typo", roster);
	REQUIRE(comment_id != 0);

	// No rows, and so no "Mentioned:" line — which is the author's only
	// signal that they got the name wrong.
	CHECK(db.mentioned_in(comment_id).empty());
	CHECK(db.comments_for(task_id).front().mentioned_ids.empty());
}
