// test_task_notifications — reading and marking the stored rows: what is
// unread, what one mark changes and what it leaves, and what a view, an
// unwatch and a re-watch do (task_db_collab.cpp). Which rows are WRITTEN is
// test_task_notification_rows'.
#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>
#include <vector>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	std::vector<long long> ids_of(const std::vector<tasks::notification_entry>& entries)
	{
		std::vector<long long> out;
		for(const auto& e: entries)
		{
			out.push_back(e.id);
		}
		return out;
	}

	tasks::update_fields retitled(const tasks::task_entry& task, const std::string& title)
	{
		tasks::update_fields f;
		f.title        = title;
		f.description  = task.description;
		f.type_id      = task.type_id;
		f.start_date   = task.start_date;
		f.end_date     = task.end_date;
		f.assignee_ids = task.assignee_ids;
		return f;
	}

	void edit(tasks::task_db& db, long long id, const std::string& title, long long actor)
	{
		const auto loaded = db.find_task(id);
		REQUIRE(loaded.has_value());
		REQUIRE(db.update_task(id, retitled(*loaded, title), loaded->version, actor).has_value());
	}
} // namespace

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
	CHECK(unread.front().id != 0);
	CHECK_FALSE(unread.front().read);
}

TEST_CASE("you are never notified about your own actions", "[notifications]")
{
	temp_db        file{"tasks-notify-self"};
	tasks::task_db db{file.path()};

	// 7 creates it, so 7 watches it, and still hears nothing about their own
	// comment or their own edit.
	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	REQUIRE(db.watch_for(7, id).watching());
	REQUIRE(db.post_comment(id, 7, "note to self", {}) != 0);
	CHECK(db.unread_count(7) == 0);

	edit(db, id, "Chassis mount v2", 7);
	CHECK(db.unread_count(7) == 0);
}

TEST_CASE("a mention is labelled as one", "[notifications]")
{
	temp_db                                file{"tasks-notify-mention"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{99, "Alice Nguyen"}};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	REQUIRE(db.post_comment(id, 7, "@Alice Nguyen can you check", roster) != 0);

	// The mention reaches her without her watching first, and pulls her in.
	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().kind == "mentioned");
	CHECK(db.watch_for(99, id).watching());

	REQUIRE(db.post_comment(id, 7, "@Alice Nguyen, following up", roster) != 0);
	const auto after = db.unread_for(99, 0);
	REQUIRE(after.size() == 2);
	CHECK(after[0].kind == "mentioned"); // newest first
	CHECK(after[1].kind == "mentioned");
	CHECK(after[0].id > after[1].id);
}

TEST_CASE("task edits and moves are notified too", "[notifications]")
{
	temp_db        file{"tasks-notify-events"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);

	edit(db, id, "Chassis mount v2", 7);
	const auto after = db.find_task(id);
	REQUIRE(db.move_task(id, tasks::status::in_progress, 0, after->version, 7).has_value());

	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 2);
	// Newest first, with no sleep between them: row id orders what one
	// second cannot.
	CHECK(unread[0].kind == "moved");
	CHECK(unread[1].kind == "edited");
}

TEST_CASE("marking one notification read leaves its sibling unread", "[notifications]")
{
	temp_db        file{"tasks-notify-mark-one"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "one", {}) != 0);
	REQUIRE(db.post_comment(id, 7, "two", {}) != 0);

	const auto before = db.unread_for(99, 0);
	REQUIRE(before.size() == 2);
	const auto first = before[1]; // oldest
	const auto other = before[0];

	CHECK(db.mark_notification_read(99, first.id));

	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().id == other.id);
	CHECK(db.unread_count(99) == 1);
}

TEST_CASE("mark unread restores one row", "[notifications]")
{
	temp_db        file{"tasks-notify-mark-unread"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "one", {}) != 0);
	REQUIRE(db.post_comment(id, 7, "two", {}) != 0);

	const auto before = db.unread_for(99, 0);
	REQUIRE(before.size() == 2);
	REQUIRE(db.mark_notification_read(99, before[1].id));
	REQUIRE(db.unread_count(99) == 1);

	CHECK(db.mark_notification_unread(99, before[1].id));
	CHECK(ids_of(db.unread_for(99, 0)) == ids_of(before));
}

TEST_CASE("mark_notification_read refuses another member's row", "[notifications]")
{
	temp_db        file{"tasks-notify-forged"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "one", {}) != 0);
	const auto mine = db.unread_for(99, 0);
	REQUIRE(mine.size() == 1);

	// 50 names 99's row: not found, and nothing changes.
	CHECK_FALSE(db.mark_notification_read(50, mine.front().id));
	CHECK(db.unread_count(99) == 1);
	CHECK_FALSE(db.mark_notification_unread(50, mine.front().id));
	// An id nobody has.
	CHECK_FALSE(db.mark_notification_read(99, mine.front().id + 1000));
	CHECK(db.unread_count(99) == 1);
}

TEST_CASE("viewing a task marks only that task's rows and only that viewer's", "[notifications]")
{
	temp_db        file{"tasks-notify-view"};
	tasks::task_db db{file.path()};

	const auto a = db.create_task(minimal_task("Chassis mount"), 7);
	const auto b = db.create_task(minimal_task("Intake"), 7);
	db.set_watching(99, a, true);
	db.set_watching(99, b, true);
	db.set_watching(50, a, true);
	REQUIRE(db.post_comment(a, 7, "one", {}) != 0);
	edit(db, a, "Chassis mount v2", 7);
	REQUIRE(db.post_comment(b, 7, "two", {}) != 0);
	REQUIRE(db.unread_count(99) == 3);
	REQUIRE(db.unread_count(50) == 2);

	CHECK(db.mark_task_viewed(99, a) == 2);

	const auto left = db.unread_for(99, 0);
	REQUIRE(left.size() == 1);
	CHECK(left.front().task_id == b);
	CHECK(db.unread_count(50) == 2);

	// Nothing left to view: no rows change.
	CHECK(db.mark_task_viewed(99, a) == 0);
}

TEST_CASE("a row marked unread by hand is cleared by the next view", "[notifications]")
{
	// The partner's decision: viewing a task reads its notifications, with
	// no exception for one marked unread on purpose.
	temp_db        file{"tasks-notify-unread-then-view"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "one", {}) != 0);
	const auto row = db.unread_for(99, 0).at(0);

	REQUIRE(db.mark_task_viewed(99, id) == 1);
	REQUIRE(db.mark_notification_unread(99, row.id));
	REQUIRE(db.unread_count(99) == 1);

	CHECK(db.mark_task_viewed(99, id) == 1);
	CHECK(db.unread_count(99) == 0);
}

TEST_CASE("unwatching leaves delivered rows unread", "[notifications]")
{
	// The partner's decision: an unwatch stops new rows; what was already
	// delivered still needs dealing with.
	temp_db        file{"tasks-notify-unwatch"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "one", {}) != 0);
	REQUIRE(db.unread_count(99) == 1);

	db.set_watching(99, id, false);
	CHECK(db.unread_count(99) == 1);

	// And nothing new arrives while unwatched.
	REQUIRE(db.post_comment(id, 7, "two", {}) != 0);
	CHECK(db.unread_count(99) == 1);
}

TEST_CASE("a re-watch after an unwatch brings no backlog", "[notifications]")
{
	// The flood the watermark caused: a watch flipped back on had no mark,
	// so the task's whole history came back unread.
	temp_db                                file{"tasks-notify-rewatch"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{99, "Alice Nguyen"}};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, false);
	edit(db, id, "Chassis mount v2", 7);
	edit(db, id, "Chassis mount v3", 7);
	edit(db, id, "Chassis mount v4", 7);
	REQUIRE(db.post_comment(id, 7, "@Alice Nguyen over to you", roster) != 0);

	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().kind == "mentioned");
}

TEST_CASE("a comment in the same second as an explicit watch is not swallowed", "[notifications]")
{
	// The watermark's one-second blind spot: a mark seeded at "now" hid
	// anything landing in the same second. No sleep here, on purpose.
	temp_db        file{"tasks-notify-same-second"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "right away", {}) != 0);

	CHECK(db.unread_count(99) == 1);
}

TEST_CASE("an assignment reaches someone who does not watch", "[notifications]")
{
	// The assignment blackout: being assigned with auto-watch off used to
	// say nothing at all.
	temp_db        file{"tasks-notify-assigned"};
	tasks::task_db db{file.path()};
	db.set_prefs(99, tasks::user_prefs_entry{false, false});

	auto f         = minimal_task("Chassis mount");
	f.assignee_ids = {99};
	db.create_task(f, 7);

	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().kind == "assigned");
}

TEST_CASE("mark_all_read clears every row", "[notifications]")
{
	temp_db        file{"tasks-notify-mark-all"};
	tasks::task_db db{file.path()};

	const auto first  = db.create_task(minimal_task("Chassis mount"), 7);
	const auto second = db.create_task(minimal_task("Intake"), 7);
	db.set_watching(99, first, true);
	db.set_watching(99, second, true);
	REQUIRE(db.post_comment(first, 7, "one", {}) != 0);
	REQUIRE(db.post_comment(second, 7, "two", {}) != 0);
	// One on a task 99 no longer watches still counts, and still clears.
	db.set_watching(99, second, false);
	REQUIRE(db.unread_count(99) == 2);

	db.mark_all_read(99);
	CHECK(db.unread_count(99) == 0);
}

TEST_CASE("read rows are kept and listed with include_read", "[notifications]")
{
	temp_db        file{"tasks-notify-include-read"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "one", {}) != 0);
	edit(db, id, "Chassis mount v2", 7);
	const auto before = db.notifications_for(99, true, 0, 0);
	REQUIRE(before.size() == 2);

	db.mark_all_read(99);

	CHECK(db.notifications_for(99, false, 0, 0).empty());
	const auto all = db.notifications_for(99, true, 0, 0);
	CHECK(ids_of(all) == ids_of(before));
	for(const auto& row: all)
	{
		CHECK(row.read);
	}
}

TEST_CASE("an archived task's notifications are listed", "[notifications]")
{
	temp_db        file{"tasks-notify-archived"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.archive_task(id, db.find_task(id)->version, 7, std::nullopt).has_value());

	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().kind == "archived");
	CHECK(unread.front().task_title == "Chassis mount");
}

TEST_CASE("paging returns rows older than before_id, newest first", "[notifications]")
{
	temp_db        file{"tasks-notify-paging"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	for(int i = 0; i < 120; ++i)
	{
		REQUIRE(db.post_comment(id, 7, "comment " + std::to_string(i), {}) != 0);
	}

	const auto one = db.notifications_for(99, true, 0, 50);
	REQUIRE(one.size() == 50);
	const auto two = db.notifications_for(99, true, one.back().id, 50);
	REQUIRE(two.size() == 50);
	const auto three = db.notifications_for(99, true, two.back().id, 50);
	REQUIRE(three.size() == 20);

	std::vector<long long> all;
	for(const auto* page: {&one, &two, &three})
	{
		for(const auto& row: *page)
		{
			all.push_back(row.id);
		}
	}
	for(std::size_t i = 1; i < all.size(); ++i)
	{
		CHECK(all[i] < all[i - 1]);
	}
	CHECK(std::set<long long>(all.begin(), all.end()).size() == 120);
	CHECK(ids_of(db.notifications_for(99, true, 0, 0)) == all);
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

TEST_CASE("unread_count agrees with unread_for", "[notifications]")
{
	temp_db        file{"tasks-notify-count-agrees"};
	tasks::task_db db{file.path()};

	const auto a = db.create_task(minimal_task("Chassis mount"), 7);
	const auto b = db.create_task(minimal_task("Intake"), 7);
	db.set_watching(99, a, true);
	db.set_watching(99, b, true);
	for(int i = 0; i < 4; ++i)
	{
		REQUIRE(db.post_comment(a, 7, "a " + std::to_string(i), {}) != 0);
		REQUIRE(db.post_comment(b, 7, "b " + std::to_string(i), {}) != 0);
	}
	const auto rows = db.unread_for(99, 0);
	REQUIRE(rows.size() == 8);

	REQUIRE(db.mark_notification_read(99, rows[0].id));
	REQUIRE(db.mark_notification_read(99, rows[3].id));
	REQUIRE(db.mark_notification_unread(99, rows[3].id));
	db.mark_task_viewed(99, b);
	REQUIRE(db.mark_notification_unread(99, rows[1].id));

	CHECK(db.unread_count(99) == db.unread_for(99, 0).size());
	CHECK(db.unread_count(99) == db.notifications_for(99, false, 0, 0).size());
}

TEST_CASE("a deleted actor's notifications survive and the recipient's go", "[notifications]")
{
	temp_db        file{"tasks-notify-purged"};
	tasks::task_db db{file.path()};

	auto f         = minimal_task("Chassis mount");
	f.assignee_ids = {42};
	const auto id  = db.create_task(f, 7); // 42 gets "assigned", and watches
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 42, "on it", {}) != 0); // 99 and 7 hear of it
	REQUIRE(db.post_comment(id, 7, "thanks", {}) != 0); // 42 and 99 hear of it
	REQUIRE(db.notifications_for(42, true, 0, 0).size() == 2);

	// The production shape: the hook runs on the caller's session, inside
	// the caller's transaction.
	{
		tasks::task_db::transaction_scope scope{db};
		tasks::purge_assignments_on(db.session_for_test(), 42);
		scope.commit();
	}

	CHECK(db.notifications_for(42, true, 0, 0).empty());
	CHECK(db.unread_count(42) == 0);

	bool from_42 = false;
	for(const auto& row: db.unread_for(99, 0))
	{
		from_42 = from_42 || (row.actor_id == 42 && row.kind == "commented");
	}
	CHECK(from_42);
}

TEST_CASE("members with no digest time are not candidates", "[task_digest_candidates]")
{
	// The default. Nobody is mailed until they ask.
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

TEST_CASE("a member who set a digest time is a candidate, with that time", "[task_digest_candidates]")
{
	temp_db         file{"tasks-digest-candidate"};
	tasks::task_db  db{file.path()};
	const long long ada = 7;

	tasks::user_prefs_entry next;
	next.digest_at_minutes = 8 * 60;
	db.set_prefs(ada, next);

	const auto candidates = db.digest_candidates();
	REQUIRE(candidates.size() == 1);
	CHECK(candidates[0].user_id == ada);
	CHECK(candidates[0].digest_at_minutes == 480);
}

TEST_CASE("a member who turned the digest back off stops being a candidate", "[task_digest_candidates]")
{
	temp_db         file{"tasks-digest-off-again"};
	tasks::task_db  db{file.path()};
	const long long ada = 7;

	tasks::user_prefs_entry on;
	on.digest_at_minutes = 8 * 60;
	db.set_prefs(ada, on);
	REQUIRE(db.digest_candidates().size() == 1);

	auto off              = db.prefs_for(ada);
	off.digest_at_minutes = -1;
	db.set_prefs(ada, off);
	CHECK(db.digest_candidates().empty());
}

TEST_CASE("candidates are independent of whether anything is unread", "[task_digest_candidates]")
{
	// Deliberate: this query answers "who opted in", and the tick asks
	// unread_for separately. Folding the two together would mean one query
	// that has to be re-reasoned about every time either rule changes.
	temp_db         file{"tasks-digest-independent"};
	tasks::task_db  db{file.path()};
	const long long ada = 7;

	tasks::user_prefs_entry next;
	next.digest_at_minutes = 8 * 60;
	db.set_prefs(ada, next);
	REQUIRE(db.unread_for(ada, 0).empty());
	CHECK(db.digest_candidates().size() == 1);
}

TEST_CASE("an unblocked task notifies its watcher and not the actor", "[task_notifications]")
{
	temp_db        db{"task-notifications-unblocked"};
	tasks::task_db store{db.path()};

	constexpr long long watcher = 11;
	constexpr long long mover   = 22;

	const auto a = store.create_task(minimal_task("Wire the intake"), mover);
	const auto b = store.create_task(minimal_task("Print the bracket"), mover);
	REQUIRE(store.add_blocker(a, b, mover).has_value());

	store.set_watching(watcher, a, true);
	REQUIRE(store.unread_for(watcher, 0).empty()); // nothing before the watch

	const auto now = store.find_task(b);
	REQUIRE(now.has_value());
	REQUIRE(store.move_task(b, tasks::status::done, 0, now->version, mover).has_value());

	const auto feed = store.unread_for(watcher, 0);
	REQUIRE(feed.size() == 1);
	REQUIRE(feed[0].task_id == a);
	REQUIRE(feed[0].kind == "unblocked");
	REQUIRE(feed[0].actor_id == mover);

	// The person who cleared it is told nothing, though they watch it (they
	// created it): no row is ever written for the actor.
	REQUIRE(store.watch_for(mover, a).watching());
	REQUIRE(store.unread_for(mover, 0).empty());
}
