// test_task_notification_rows — the stored notification: one task_notification
// row per recipient, written inside the transaction of the activity it
// describes. Read back through task_db::notifications_for with read rows
// included (and, for the columns no entry carries, straight off the file), so
// what is asserted is what was written, whatever has been marked since.
#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	std::vector<std::string> kinds_of(const std::vector<tasks::notification_entry>& entries)
	{
		std::vector<std::string> out;
		for(const auto& e: entries)
		{
			out.push_back(e.kind);
		}
		return out;
	}

	long long count_kind(const std::vector<tasks::notification_entry>& entries, const std::string& kind)
	{
		return std::ranges::count(kinds_of(entries), kind);
	}

	// A second connection on the same file, for what no entry struct carries
	// (event_id, comment_id) and for counting every row regardless of
	// recipient. Never opened while the task_db under test holds a
	// transaction.
	long long count_where(const std::string& path, const std::string& where)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto n = s.query<long long>("select count(*) from task_notification where " + where).resultValue();
		t.commit();
		return n;
	}

	// (event_id, comment_id) of every row for `user_id`, oldest first.
	std::vector<std::tuple<long long, long long>> sources_of(const std::string& path, long long user_id)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		auto                 rows = s.query<std::tuple<long long, long long>>(
                   "select event_id, comment_id from task_notification where user_id = ? "
		                               "order by id")
		              .bind(user_id)
		              .resultList();
		std::vector<std::tuple<long long, long long>> out{rows.begin(), rows.end()};
		t.commit();
		return out;
	}

	tasks::update_fields fields_of(const tasks::task_entry& task)
	{
		tasks::update_fields f;
		f.title        = task.title;
		f.description  = task.description;
		f.type_id      = task.type_id;
		f.start_date   = task.start_date;
		f.end_date     = task.end_date;
		f.assignee_ids = task.assignee_ids;
		return f;
	}

	// The written created_at is the instant it describes: within a few
	// seconds of now, never invalid (a text format Dbo cannot parse reads
	// back as an invalid WDateTime, not as an error).
	void require_recent(const Wt::WDateTime& at)
	{
		REQUIRE(at.isValid());
		const auto now = Wt::WDateTime::currentDateTime();
		CHECK(std::llabs(at.secsTo(now)) <= 5);
	}
} // namespace

TEST_CASE("a watcher gets one row per event and the actor none", "[notification_rows]")
{
	temp_db        file{"tasks-notif-rows-watcher"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);

	auto f  = fields_of(*db.find_task(id));
	f.title = "Chassis mount, revised";
	REQUIRE(db.update_task(id, f, db.find_task(id)->version, 7).has_value());
	REQUIRE(db.move_task(id, tasks::status::in_progress, 0, db.find_task(id)->version, 7).has_value());

	const auto mine = db.notifications_for(99, true, 0, 0);
	CHECK(kinds_of(mine) == std::vector<std::string>{"moved", "edited"});
	for(const auto& n: mine)
	{
		CHECK(n.task_id == id);
		CHECK(n.task_title == "Chassis mount, revised");
		CHECK(n.actor_id == 7);
		CHECK(n.id != 0);
		CHECK_FALSE(n.read);
		// The WDateTime round-trip notify_locked's raw insert depends on.
		require_recent(n.occurred_at);
	}
	CHECK(mine[0].id > mine[1].id); // newest first, by row id
	CHECK(db.notifications_for(7, true, 0, 0).empty());
}

TEST_CASE("a mentioned member gets mentioned and never commented as well", "[notification_rows]")
{
	temp_db                                file{"tasks-notif-rows-mention"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{99, "Alice Nguyen"}, {55, "Bo Park"}};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);

	const auto comment = db.post_comment(id, 7, "@Alice Nguyen and @Bo Park can you check", roster);
	REQUIRE(comment != 0);

	const auto alice = db.notifications_for(99, true, 0, 0);
	REQUIRE(alice.size() == 1);
	CHECK(alice.front().kind == "mentioned");
	CHECK(alice.front().actor_id == 7);
	require_recent(alice.front().occurred_at);

	// 55 never watched: the mention alone reaches them.
	const auto bo = db.notifications_for(55, true, 0, 0);
	REQUIRE(bo.size() == 1);
	CHECK(bo.front().kind == "mentioned");

	CHECK(sources_of(file.path(), 99) == std::vector<std::tuple<long long, long long>>{{0, comment}});
	CHECK(db.notifications_for(7, true, 0, 0).empty());
}

TEST_CASE("a watcher who is not mentioned gets commented", "[notification_rows]")
{
	temp_db        file{"tasks-notif-rows-commented"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "bolt pattern looks off", {}) != 0);

	CHECK(kinds_of(db.notifications_for(99, true, 0, 0)) == std::vector<std::string>{"commented"});
	CHECK(db.notifications_for(7, true, 0, 0).empty());
}

TEST_CASE("creating a task with assignees notifies each assignee and nobody else", "[notification_rows]")
{
	temp_db        file{"tasks-notif-rows-create"};
	tasks::task_db db{file.path()};

	auto f         = minimal_task("Chassis mount");
	f.assignee_ids = {7, 99};
	const auto id  = db.create_task(f, 7);

	const auto assigned = db.notifications_for(99, true, 0, 0);
	REQUIRE(assigned.size() == 1);
	CHECK(assigned.front().kind == "assigned");
	CHECK(assigned.front().actor_id == 7);
	CHECK(assigned.front().task_id == id);
	require_recent(assigned.front().occurred_at);

	CHECK(db.notifications_for(7, true, 0, 0).empty());
	CHECK(count_where(file.path(), "kind = 'created'") == 0);
	CHECK(count_where(file.path(), "1 = 1") == 1);
}

TEST_CASE("an edit that assigns someone gives them assigned and every other watcher edited", "[notification_rows]")
{
	temp_db        file{"tasks-notif-rows-assign"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(50, id, true);

	auto f         = fields_of(*db.find_task(id));
	f.title        = "Chassis mount, revised";
	f.assignee_ids = {99};
	REQUIRE(db.update_task(id, f, db.find_task(id)->version, 7).has_value());

	CHECK(kinds_of(db.notifications_for(99, true, 0, 0)) == std::vector<std::string>{"assigned"});
	CHECK(kinds_of(db.notifications_for(50, true, 0, 0)) == std::vector<std::string>{"edited"});

	const auto assignee = sources_of(file.path(), 99);
	const auto watcher  = sources_of(file.path(), 50);
	REQUIRE(assignee.size() == 1);
	REQUIRE(watcher.size() == 1);
	CHECK(std::get<0>(assignee.front()) != 0);
	CHECK(std::get<0>(assignee.front()) == std::get<0>(watcher.front()));
}

TEST_CASE("an edit that removes someone gives them unassigned whether or not they watch", "[notification_rows]")
{
	temp_db        file{"tasks-notif-rows-unassign"};
	tasks::task_db db{file.path()};

	auto create         = minimal_task("Chassis mount");
	create.assignee_ids = {99};
	const auto id       = db.create_task(create, 7);
	db.set_watching(99, id, false);

	auto f         = fields_of(*db.find_task(id));
	f.assignee_ids = {};
	REQUIRE(db.update_task(id, f, db.find_task(id)->version, 7).has_value());

	// Newest first: the removal, then the creation's assignment. No "edited".
	CHECK(kinds_of(db.notifications_for(99, true, 0, 0)) == std::vector<std::string>{"unassigned", "assigned"});
	CHECK_FALSE(db.watch_for(99, id).watching());
}

TEST_CASE("assigning or removing yourself notifies nobody", "[notification_rows]")
{
	temp_db        file{"tasks-notif-rows-self"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);

	auto f         = fields_of(*db.find_task(id));
	f.assignee_ids = {7};
	REQUIRE(db.update_task(id, f, db.find_task(id)->version, 7).has_value());
	f.assignee_ids = {};
	REQUIRE(db.update_task(id, f, db.find_task(id)->version, 7).has_value());

	CHECK(count_where(file.path(), "1 = 1") == 0);
}

TEST_CASE("a refused edit writes no notifications", "[notification_rows]")
{
	temp_db        file{"tasks-notif-rows-refused"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	const auto before = count_where(file.path(), "1 = 1");

	SECTION("a stale update_task")
	{
		const auto task    = *db.find_task(id);
		auto       f       = fields_of(task);
		f.title            = "Something else";
		f.assignee_ids     = {55};
		const auto refused = db.update_task(id, f, task.version + 1, 7);
		REQUIRE_FALSE(refused.has_value());
		CHECK(refused.error() == tasks::task_error::stale);
	}

	SECTION("a comment on an archived task")
	{
		REQUIRE(db.archive_task(id, db.find_task(id)->version, 7).has_value());
		const auto archived = count_where(file.path(), "1 = 1");
		CHECK(db.post_comment(id, 7, "too late", {}) == 0);
		CHECK(count_where(file.path(), "1 = 1") == archived);
		return;
	}

	CHECK(count_where(file.path(), "1 = 1") == before);
}

TEST_CASE("blocking, archiving and attachment removal notify watchers", "[notification_rows]")
{
	temp_db        file{"tasks-notif-rows-blocking"};
	tasks::task_db db{file.path()};

	const auto blocked = db.create_task(minimal_task("Mount the arm"), 7);
	const auto blocker = db.create_task(minimal_task("Cut the arm"), 7);
	db.set_watching(99, blocked, true);

	REQUIRE(db.add_blocker(blocked, blocker, 7).has_value());

	const tasks::accepted_attachment accepted{"jpeg", "fake-bytes", "arm.jpg"};
	const auto                       attachment = db.add_attachment(blocked, 7, accepted, "");
	REQUIRE(attachment != 0);
	REQUIRE(db.remove_attachment(attachment, 7, "", /*allow_archived=*/false, {}).row_removed);

	REQUIRE(db.archive_task(blocked, db.find_task(blocked)->version, 7).has_value());

	const auto kinds = kinds_of(db.notifications_for(99, true, 0, 0));
	CHECK(std::ranges::contains(kinds, "blocker_added"));
	CHECK(std::ranges::contains(kinds, "blocked"));
	CHECK(std::ranges::contains(kinds, "attachment_removed"));
	CHECK(std::ranges::contains(kinds, "archived"));
	CHECK(db.notifications_for(7, true, 0, 0).empty());
}

TEST_CASE("the purge notifies the remaining watchers and deletes the departed member's rows",
          "[notification_rows]")
{
	temp_db        file{"tasks-notif-rows-purge"};
	tasks::task_db db{file.path()};

	auto f         = minimal_task("Chassis mount");
	f.assignee_ids = {42};
	const auto id  = db.create_task(f, 7); // 42 gets "assigned"
	db.set_watching(99, id, true);
	REQUIRE(count_where(file.path(), "user_id = 42") == 1);

	// The production shape: the hook runs on the caller's session, inside
	// the caller's transaction (see test_task_people.cpp's purge tests).
	{
		tasks::task_db::transaction_scope scope{db};
		tasks::purge_assignments_on(db.session_for_test(), 42);
		scope.commit();
	}

	const auto rows = db.notifications_for(99, true, 0, 0);
	REQUIRE(rows.size() == 1);
	CHECK(rows.front().kind == "assignee_purged");
	CHECK(rows.front().actor_id == 0);
	// The purge writes created_at as raw text; this is the assertion that
	// catches a format Dbo cannot read back.
	require_recent(rows.front().occurred_at);
	const auto sources = sources_of(file.path(), 99);
	REQUIRE(sources.size() == 1);
	CHECK(std::get<0>(sources.front()) != 0);
	CHECK(std::get<0>(sources.front()) == db.events_for(id).back().id);

	CHECK(count_where(file.path(), "user_id = 42") == 0);
	// Every remaining watcher: 99, and the creator 7 (auto-watch on create)
	// -- the system is the actor, so nobody is left out as "the actor". 42
	// watched it too (auto-watch on assignment) and gets no purge row.
	CHECK(count_where(file.path(), "kind = 'assignee_purged'") == 2);
	CHECK(count_where(file.path(), "kind = 'assignee_purged' and user_id = 7") == 1);
}

TEST_CASE("show_read_notifications round-trips through the preferences", "[notification_rows]")
{
	temp_db        file{"tasks-notif-rows-prefs"};
	tasks::task_db db{file.path()};

	CHECK_FALSE(db.prefs_for(99).show_read_notifications);

	auto prefs                    = db.prefs_for(99);
	prefs.show_read_notifications = true;
	db.set_prefs(99, prefs);
	CHECK(db.prefs_for(99).show_read_notifications);

	prefs.show_read_notifications = false;
	db.set_prefs(99, prefs);
	CHECK_FALSE(db.prefs_for(99).show_read_notifications);
}

// ── A comment edit notifies the names it adds ────────────────────────────────

TEST_CASE("an edit adding @Alex Smith notifies Alex Smith once and adds a mention row",
          "[notification_rows][edit_mentions]")
{
	temp_db                                file{"tasks-notif-rows-edit-add"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{99, "Alex Smith"}, {55, "Bo Park"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment = db.post_comment(id, 7, "@Bo Park look", roster);
	REQUIRE(comment != 0);
	const auto v = db.comments_for(id).front().version;

	const auto edited = db.edit_comment(comment, "@Bo Park look, and @Alex Smith", v, 7, roster);
	REQUIRE(edited.has_value());
	CHECK(edited->mentioned_ids == std::vector<long long>{55, 99});
	CHECK(db.mentioned_in(comment) == std::vector<long long>{55, 99});

	const auto alex = db.notifications_for(99, true, 0, 0);
	REQUIRE(alex.size() == 1);
	CHECK(alex.front().kind == "mentioned");
	CHECK(alex.front().actor_id == 7);
	CHECK(db.notifications_for(55, true, 0, 0).size() == 1); // Bo: the post only
}

TEST_CASE("an edit keeping @Alex Smith notifies no one", "[notification_rows][edit_mentions]")
{
	temp_db                                file{"tasks-notif-rows-edit-keep"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{99, "Alex Smith"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment = db.post_comment(id, 7, "@Alex Smith look", roster);
	const auto v       = db.comments_for(id).front().version;

	REQUIRE(db.edit_comment(comment, "@Alex Smith please look", v, 7, roster).has_value());
	CHECK(db.notifications_for(99, true, 0, 0).size() == 1);
	CHECK(db.mentioned_in(comment) == std::vector<long long>{99});
}

TEST_CASE("an edit removing @Alex Smith keeps their row and notification", "[notification_rows][edit_mentions]")
{
	temp_db                                file{"tasks-notif-rows-edit-remove"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{99, "Alex Smith"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment = db.post_comment(id, 7, "@Alex Smith look", roster);
	const auto v       = db.comments_for(id).front().version;

	const auto edited = db.edit_comment(comment, "never mind", v, 7, roster);
	REQUIRE(edited.has_value());
	CHECK(edited->mentioned_ids == std::vector<long long>{99});
	CHECK(db.notifications_for(99, true, 0, 0).size() == 1);
}

TEST_CASE("a name removed by one edit and typed back by the next notifies nobody again",
          "[notification_rows][edit_mentions]")
{
	temp_db                                file{"tasks-notif-rows-edit-retyped"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{99, "Alex Smith"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment = db.post_comment(id, 7, "@Alex Smith look", roster);
	auto       v       = db.comments_for(id).front().version;

	const auto removed = db.edit_comment(comment, "never mind", v, 7, roster);
	REQUIRE(removed.has_value());
	const auto back = db.edit_comment(comment, "@Alex Smith look again", removed->version, 7, roster);
	REQUIRE(back.has_value());

	// The post's row alone, and the one mention row.
	const auto alex = db.notifications_for(99, true, 0, 0);
	REQUIRE(alex.size() == 1);
	CHECK(alex.front().kind == "mentioned");
	CHECK(db.mentioned_in(comment) == std::vector<long long>{99});
	CHECK(count_where(file.path(), "user_id = 99") == 1);
}

TEST_CASE("an edit that newly names someone starts a watch for them, as a post does",
          "[notification_rows][edit_mentions]")
{
	temp_db                                file{"tasks-notif-rows-edit-watch"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{99, "Alex Smith"}, {55, "Bo Park"}, {44, "Cam Lee"}};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	// Cam is named by the post and has since stopped watching; Bo stopped
	// watching before being named at all; Alex has never watched.
	const auto comment = db.post_comment(id, 7, "@Cam Lee look", roster);
	db.set_watching(44, id, false);
	db.set_watching(55, id, false);
	REQUIRE(db.watch_for(99, id).value == tasks::watch_state::kind::absent);
	const auto v = db.comments_for(id).front().version;

	// The edit names Alex and Bo for the first time and keeps Cam.
	REQUIRE(db.edit_comment(comment, "@Cam Lee look, and @Alex Smith and @Bo Park", v, 7, roster).has_value());
	CHECK(db.watch_for(99, id).watching());
	// Deliberate, so it overturns a stored unwatch, as a post's mention does.
	CHECK(db.watch_for(55, id).watching());
	// A name the comment already had is not named anew.
	CHECK(db.watch_for(44, id).value == tasks::watch_state::kind::explicitly_off);

	// The watch decides who hears what comes next.
	REQUIRE(db.post_comment(id, 7, "next", roster) != 0);
	const auto alex = db.notifications_for(99, true, 0, 0);
	CHECK(count_kind(alex, "mentioned") == 1);
	CHECK(count_kind(alex, "commented") == 1);
	CHECK(count_kind(db.notifications_for(44, true, 0, 0), "commented") == 0);
}

TEST_CASE("with Alex Smith and Alex Smithers, an edit adding '@Alex Smith,' notifies only Alex Smith",
          "[notification_rows][edit_mentions]")
{
	temp_db                                file{"tasks-notif-rows-edit-overlap"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{98, "Alex Smithers"}, {99, "Alex Smith"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment = db.post_comment(id, 7, "plain", roster);
	const auto v       = db.comments_for(id).front().version;

	REQUIRE(db.edit_comment(comment, "plain, cc @Alex Smith, thanks", v, 7, roster).has_value());
	CHECK(db.mentioned_in(comment) == std::vector<long long>{99});
	CHECK(db.notifications_for(99, true, 0, 0).size() == 1);
	CHECK(db.notifications_for(98, true, 0, 0).empty());

	// And the longer name, added next, reaches only the longer name.
	const auto v2 = db.comments_for(id).front().version;
	REQUIRE(db.edit_comment(comment, "plain, cc @Alex Smith, and @Alex Smithers", v2, 7, roster).has_value());
	CHECK(db.notifications_for(98, true, 0, 0).size() == 1);
	CHECK(db.notifications_for(99, true, 0, 0).size() == 1);
}

TEST_CASE("the editor is never notified of their own mention, nor anyone outside the roster",
          "[notification_rows][edit_mentions]")
{
	temp_db        file{"tasks-notif-rows-edit-self"};
	tasks::task_db db{file.path()};
	// 77 no longer holds use_task_board, so the caller's fresh roster omits them.
	const std::vector<tasks::roster_entry> roster{{7, "Coach Rivera"}, {99, "Alex Smith"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment = db.post_comment(id, 7, "plain", roster);
	const auto v       = db.comments_for(id).front().version;

	REQUIRE(db.edit_comment(comment, "@Coach Rivera @Former Member @Alex Smith", v, 7, roster).has_value());
	CHECK(db.notifications_for(7, true, 0, 0).empty());
	CHECK(db.mentioned_in(comment) == std::vector<long long>{99});
	CHECK(db.notifications_for(77, true, 0, 0).empty());
}

// ── A comment edit by someone else tells the comment's author ───────────────

TEST_CASE("an edit by another person tells the author, once per edit", "[notification_rows][edit_author]")
{
	temp_db                                file{"tasks-notif-rows-edit-author"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{7, "Coach Rivera"}, {55, "Bo Park"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 55);
	const auto comment = db.post_comment(id, 55, "first", roster);
	auto       v       = db.comments_for(id).front().version;

	REQUIRE(db.edit_comment(comment, "second", v, 7, roster).has_value());
	const auto bo = db.notifications_for(55, true, 0, 0);
	REQUIRE(bo.size() == 1);
	CHECK(bo.front().kind == "comment_edited");
	CHECK(bo.front().actor_id == 7);

	// A second edit by the same person is a second event: a second row.
	v = db.comments_for(id).front().version;
	REQUIRE(db.edit_comment(comment, "third", v, 7, roster).has_value());
	CHECK(db.notifications_for(55, true, 0, 0).size() == 2);
	CHECK(db.notifications_for(7, true, 0, 0).empty());
}

TEST_CASE("an author editing their own comment is told nothing", "[notification_rows][edit_author]")
{
	temp_db                                file{"tasks-notif-rows-edit-own"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{55, "Bo Park"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 55);
	const auto comment = db.post_comment(id, 55, "first", roster);
	const auto v       = db.comments_for(id).front().version;

	REQUIRE(db.edit_comment(comment, "second", v, 55, roster).has_value());
	CHECK(db.notifications_for(55, true, 0, 0).empty());
}

TEST_CASE("an author no longer on the board is told nothing", "[notification_rows][edit_author]")
{
	temp_db                                file{"tasks-notif-rows-edit-gone"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> before{{7, "Coach Rivera"}, {55, "Bo Park"}};
	const std::vector<tasks::roster_entry> now{{7, "Coach Rivera"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 55);
	const auto comment = db.post_comment(id, 55, "first", before);
	const auto v       = db.comments_for(id).front().version;

	REQUIRE(db.edit_comment(comment, "second", v, 7, now).has_value());
	CHECK(db.notifications_for(55, true, 0, 0).empty());
}

TEST_CASE("an author the edit also mentions gets one row, the edit's", "[notification_rows][edit_author]")
{
	temp_db                                file{"tasks-notif-rows-edit-author-mention"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{7, "Coach Rivera"}, {55, "Bo Park"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 55);
	const auto comment = db.post_comment(id, 55, "first", roster);
	const auto v       = db.comments_for(id).front().version;

	REQUIRE(db.edit_comment(comment, "first, cc @Bo Park", v, 7, roster).has_value());
	const auto bo = db.notifications_for(55, true, 0, 0);
	REQUIRE(bo.size() == 1);
	CHECK(bo.front().kind == "comment_edited");
	CHECK(db.mentioned_in(comment) == std::vector<long long>{55}); // still recorded
}

TEST_CASE("a watcher an edit newly mentions has one row from the post and one from the edit",
          "[notification_rows][edit_author]")
{
	temp_db                                file{"tasks-notif-rows-edit-watcher-mention"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{55, "Bo Park"}, {99, "Alex Smith"}};

	const auto id = db.create_task(minimal_task("Chassis mount"), 55);
	db.engage_watch(99, id); // watching before the post
	const auto comment = db.post_comment(id, 55, "first", roster);
	const auto v       = db.comments_for(id).front().version;

	// The post: one row, "commented".
	const auto after_post = db.notifications_for(99, true, 0, 0);
	REQUIRE(after_post.size() == 1);
	CHECK(after_post.front().kind == "commented");

	// The edit: one more row, "mentioned" (at most one per person per event).
	REQUIRE(db.edit_comment(comment, "first, cc @Alex Smith", v, 55, roster).has_value());
	const auto after_edit = db.notifications_for(99, true, 0, 0);
	REQUIRE(after_edit.size() == 2);
	CHECK(count_kind(after_edit, "commented") == 1);
	CHECK(count_kind(after_edit, "mentioned") == 1);
}

TEST_CASE("a watcher who starts watching after the post gets only the edit's mention",
          "[notification_rows][edit_author]")
{
	temp_db                                file{"tasks-notif-rows-edit-watcher-late"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{55, "Bo Park"}, {99, "Alex Smith"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 55);
	const auto comment = db.post_comment(id, 55, "first", roster);
	db.engage_watch(99, id);
	const auto v = db.comments_for(id).front().version;

	REQUIRE(db.edit_comment(comment, "first, cc @Alex Smith", v, 55, roster).has_value());
	const auto alex = db.notifications_for(99, true, 0, 0);
	REQUIRE(alex.size() == 1);
	CHECK(alex.front().kind == "mentioned");
}

TEST_CASE("an edit that changes nothing tells no one", "[notification_rows][edit_author]")
{
	temp_db                                file{"tasks-notif-rows-edit-nochange"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{7, "Coach Rivera"}, {55, "Bo Park"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 55);
	const auto comment = db.post_comment(id, 55, "same", roster);
	const auto v       = db.comments_for(id).front().version;

	REQUIRE(db.edit_comment(comment, "same", v, 7, roster).has_value());
	CHECK(db.notifications_for(55, true, 0, 0).empty());
}

// ── A comment deleted by someone else tells the comment's author ────────────

TEST_CASE("a coach deleting a member's comment tells the author, once, without its text",
          "[notification_rows][delete_author]")
{
	temp_db                                file{"tasks-notif-rows-delete-author"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{7, "Coach Rivera"}, {55, "Bo Park"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 55);
	const auto comment = db.post_comment(id, 55, "secret words", roster);

	REQUIRE(db.delete_comment(comment, 7, roster));
	const auto bo = db.notifications_for(55, true, 0, 0);
	REQUIRE(bo.size() == 1);
	CHECK(bo.front().kind == "comment_deleted");
	CHECK(bo.front().actor_id == 7);
	CHECK(bo.front().task_id == id);
	CHECK(db.notifications_for(7, true, 0, 0).empty());
}

TEST_CASE("an author deleting their own comment is told nothing", "[notification_rows][delete_author]")
{
	temp_db                                file{"tasks-notif-rows-delete-own"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{55, "Bo Park"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 55);
	const auto comment = db.post_comment(id, 55, "mine", roster);

	REQUIRE(db.delete_comment(comment, 55, roster));
	CHECK(db.notifications_for(55, true, 0, 0).empty());
}

TEST_CASE("an author no longer on the board is told nothing of a deletion", "[notification_rows][delete_author]")
{
	temp_db                                file{"tasks-notif-rows-delete-gone"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> before{{7, "Coach Rivera"}, {55, "Bo Park"}};
	const std::vector<tasks::roster_entry> now{{7, "Coach Rivera"}};

	const auto id      = db.create_task(minimal_task("Chassis mount"), 55);
	const auto comment = db.post_comment(id, 55, "mine", before);

	REQUIRE(db.delete_comment(comment, 7, now));
	CHECK(db.notifications_for(55, true, 0, 0).empty());
}

TEST_CASE("an author who also watches the task gets one row of a deletion, the deletion's",
          "[notification_rows][delete_author]")
{
	temp_db                                file{"tasks-notif-rows-delete-watcher"};
	tasks::task_db                         db{file.path()};
	const std::vector<tasks::roster_entry> roster{{7, "Coach Rivera"}, {55, "Bo Park"}};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(55, id, true);
	const auto comment = db.post_comment(id, 55, "mine", roster);
	// The post's own row for a watcher other than its author, none for 55.
	REQUIRE(db.delete_comment(comment, 7, roster));
	const auto bo = db.notifications_for(55, true, 0, 0);
	REQUIRE(bo.size() == 1);
	CHECK(bo.front().kind == "comment_deleted");
}
