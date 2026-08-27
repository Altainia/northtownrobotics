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

TEST_CASE("a missing read mark means everything on the task is unread", "[notifications]")
{
	// set_watching (task_db_collab.cpp) seeds a mark only when it creates a
	// BRAND NEW watching=true row — so every other test's watchers, having
	// gone straight from "never watched" to "watching", always have one,
	// and cannot exercise this fallback. A row that starts out explicitly
	// unwatched (a "mute" on a task never engaged with) and only later
	// flips to true is a FLIP of an existing row, which set_watching
	// deliberately does not reseed — leaving is_watching = true with no
	// mark ever, reachable through nothing but the ordinary public calls
	// below. "Missing mark means everything unread," not silently nothing,
	// still has to hold for it.
	temp_db        file{"tasks-notify-no-mark"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	REQUIRE(db.post_comment(id, 7, "already here before you arrived", {}) != 0);

	db.set_watching(99, id, false); // new row, explicitly unwatched — no seed
	db.set_watching(99, id, true);  // flips the existing row — still no seed

	// Both the "created" event and the comment predate 99 ever watching —
	// with no mark to bound the query, a genuinely missing mark surfaces
	// the task's ENTIRE prior history, "created" included. That flood is
	// exactly what Finding 1's seeded mark exists to prevent for the
	// ordinary case (a new watch); this test deliberately reaches the case
	// it does not cover.
	CHECK(db.unread_count(99) == 2);
}

TEST_CASE("a watcher is notified about someone else's comment", "[notifications]")
{
	temp_db        file{"tasks-notify-comment"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);

	// set_watching seeds a read mark at "now" (task_db_collab.cpp), and
	// WDateTime here is second resolution — a comment landing in the SAME
	// second as the seed would be indistinguishable from history that
	// predates it, and wrongly excluded.
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));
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
	// their own comment. This first comment lands too close to 7's own
	// auto-seeded mark (task_db_collab.cpp's set_watching, called from
	// create_task's on-create auto-watch) to prove anything on its own:
	// even with the actor guard deleted, it would still be silenced by
	// mark timing alone, same as "created" is. It is here as a sanity
	// check, not as the guard's proof.
	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	REQUIRE(db.watch_for(7, id).watching());
	REQUIRE(db.post_comment(id, 7, "note to self", {}) != 0);
	CHECK(db.unread_count(7) == 0);

	// Past 7's own seeded mark's second, a self-triggered comment AND a
	// self-triggered event each have nothing left to hide behind — proving
	// the two actor guards (task_db_collab.cpp's `comment->author_id ==
	// user_id` and `event->actor_id == user_id`) are independently
	// load-bearing, not merely redundant with mark timing.
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));

	REQUIRE(db.post_comment(id, 7, "another note to self", {}) != 0);
	CHECK(db.unread_count(7) == 0); // the comment guard

	const auto           loaded = db.find_task(id);
	tasks::update_fields fields;
	fields.title = "Chassis mount v2";
	REQUIRE(db.update_task(id, fields, loaded->version, 7).has_value());
	CHECK(db.unread_count(7) == 0); // the event guard
}

TEST_CASE("a mention is labelled as one", "[notifications]")
{
	temp_db        file{"tasks-notify-mention"};
	tasks::task_db db{file.path()};
	const std::vector<tasks::roster_entry> roster{{99, "Alice Nguyen"}};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);

	// The mention's seed lands a second BEFORE this comment, which reopens
	// the same-second problem in the other direction: without separation
	// from "created", the two could round to the same second as the seed's
	// own boundary and "created" would leak back in as unread. See the
	// comment below on the seed_at parameter.
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));
	REQUIRE(db.post_comment(id, 7, "@Alice Nguyen can you check", roster) != 0);

	// The mention itself is what pulls her in. post_comment seeds her watch
	// a second before THIS comment's own created_at (task_db_collab.cpp's
	// post_comment, via engage_watch's seed_at parameter), so the mentioning
	// comment is the first thing she sees rather than something a fresh
	// "now" seed would swallow — a first-time mention that could not
	// deliver the very comment that mentioned you would be the feature
	// failing at its only job. No set_watching is needed here — that is the
	// point of the sticky rule, and this asserts it end to end.
	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().kind == "mentioned");

	// A SECOND mention, after her watch already exists, is not swallowed
	// either — set_watching only seeds a NEW row, so her original
	// (already-earlier) mark stands untouched, and this exercises the same
	// label through the "already watching" path rather than the "brand new
	// watch" path above.
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));
	REQUIRE(db.post_comment(id, 7, "@Alice Nguyen, following up", roster) != 0);

	const auto after = db.unread_for(99, 0);
	REQUIRE(after.size() == 2);
	CHECK(after[0].kind == "mentioned"); // newest first
	CHECK(after[1].kind == "mentioned");
}

TEST_CASE("task edits and moves are notified too", "[notifications]")
{
	temp_db        file{"tasks-notify-events"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);

	// Past the seeded mark's second before anything happens — see the
	// comment in "a watcher is notified about someone else's comment".
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));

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

	// Past both seeded marks' second before either comment — see the
	// comment in "a watcher is notified about someone else's comment".
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));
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

	// Past the seeded mark's second before the comment — see the comment
	// in "a watcher is notified about someone else's comment".
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));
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

	// Past the seeded mark's second before any comment — see the comment
	// in "a watcher is notified about someone else's comment".
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));
	for(int i = 0; i < 5; ++i)
	{
		REQUIRE(db.post_comment(id, 7, "comment " + std::to_string(i), {}) != 0);
	}

	CHECK(db.unread_count(99) == 5);
	CHECK(db.unread_for(99, 3).size() == 3);
	CHECK(db.unread_for(99, 0).size() == 5);
}

TEST_CASE("members with no digest time are not candidates", "[task_digest_candidates]")
{
	// The default after the migration. Nobody is mailed until they ask.
	temp_db        file{"tasks-digest-none"};
	tasks::task_db db{file.path()};

	// An empty store is only half the case, and the weaker half: with no
	// task_user_prefs rows at all this asserts empty-on-empty, which
	// `digest_at_minutes >= -1` would satisfy just as happily as
	// `>= 0`. So materialise the row that actually sits on the boundary —
	// a member who has SAVED "Don't email me", which is what
	// user_prefs_entry's default writes and what /members' first option
	// stores.
	tasks::user_prefs_entry off;
	REQUIRE(off.digest_at_minutes == -1);
	db.set_prefs(7, off);
	REQUIRE(db.prefs_for(7).digest_at_minutes == -1);

	CHECK(db.digest_candidates().empty());
}

TEST_CASE("a member who set a digest time is a candidate, with that time",
          "[task_digest_candidates]")
{
	temp_db          file{"tasks-digest-candidate"};
	tasks::task_db   db{file.path()};
	const long long  ada = 7;

	tasks::user_prefs_entry next;
	next.digest_at_minutes = 8 * 60;
	db.set_prefs(ada, next);

	const auto candidates = db.digest_candidates();
	REQUIRE(candidates.size() == 1);
	CHECK(candidates[0].user_id == ada);
	CHECK(candidates[0].digest_at_minutes == 480);
}

TEST_CASE("a member who turned the digest back off stops being a candidate",
          "[task_digest_candidates]")
{
	temp_db          file{"tasks-digest-off-again"};
	tasks::task_db   db{file.path()};
	const long long  ada = 7;

	tasks::user_prefs_entry on;
	on.digest_at_minutes = 8 * 60;
	db.set_prefs(ada, on);
	REQUIRE(db.digest_candidates().size() == 1);

	auto off = db.prefs_for(ada);
	off.digest_at_minutes = -1;
	db.set_prefs(ada, off);
	CHECK(db.digest_candidates().empty());
}

TEST_CASE("candidates are independent of whether anything is unread",
          "[task_digest_candidates]")
{
	// Deliberate: this query answers "who opted in", and the tick asks
	// unread_for separately. Folding the two together would mean one query
	// that has to be re-reasoned about every time either rule changes.
	temp_db          file{"tasks-digest-independent"};
	tasks::task_db   db{file.path()};
	const long long  ada = 7;

	tasks::user_prefs_entry next;
	next.digest_at_minutes = 8 * 60;
	db.set_prefs(ada, next);
	REQUIRE(db.unread_for(ada, 0).empty());
	CHECK(db.digest_candidates().size() == 1);
}

TEST_CASE("an unblocked task notifies its watcher and not the actor",
          "[task_notifications]")
{
	temp_db        db{"task-notifications-unblocked"};
	tasks::task_db store{db.path()};

	constexpr long long watcher = 11;
	constexpr long long mover   = 22;

	const auto a = store.create_task(minimal_task("Wire the intake"), mover);
	const auto b = store.create_task(minimal_task("Print the bracket"), mover);
	REQUIRE(store.add_blocker(a, b, mover).has_value());

	store.set_watching(watcher, a, true);
	store.mark_read(watcher, a); // everything so far is old news

	// Past the seeded read mark's second before the move — see the comment
	// in "a watcher is notified about someone else's comment": mark_read and
	// move_task land WDateTime timestamps at one-second resolution, and
	// without this the move could round into the same second as the mark
	// and be wrongly excluded.
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));

	const auto now = store.find_task(b);
	REQUIRE(now.has_value());
	REQUIRE(store.move_task(b, tasks::status::done, 0, now->version, mover).has_value());

	const auto feed = store.unread_for(watcher, 0);
	REQUIRE(feed.size() == 1);
	REQUIRE(feed[0].task_id == a);
	REQUIRE(feed[0].kind == "unblocked");
	REQUIRE(feed[0].actor_id == mover);

	// The person who cleared it is told nothing, even if they watch it:
	// unread_for skips a viewer's own actions, and this must be no exception.
	store.set_watching(mover, a, true);
	REQUIRE(store.unread_for(mover, 0).empty());
}
