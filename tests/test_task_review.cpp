// test_task_review — a review task on the board, locked to the draft it
// reviews: task_db::submit_review, send_back_review and close_review are the
// only writes that change its status, title, description, assignees or
// archive flag; update_task, move_task, archive_task and unarchive_task refuse
// it. And the tasks domain's first migration (version 2: task_review and
// task_review_settings) on a database already at version 1.
#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <algorithm>
#include <filesystem>
#include <limits>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "db/migrator.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"
#include "temp_path.hpp"

namespace
{
	constexpr long long author = 7;
	constexpr long long coach  = 3;
	constexpr long long coach2 = 4;

	const tasks::review_of frc_page{"page", 12};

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

	bool has_kind(const std::vector<tasks::notification_entry>& rows, long long task_id, const std::string& kind)
	{
		return std::ranges::any_of(rows, [&](const auto& n) { return n.task_id == task_id && n.kind == kind; });
	}

	std::vector<std::string> event_types(tasks::task_db& db, long long task_id)
	{
		std::vector<std::string> out;
		for(const auto& e: db.events_for(task_id))
		{
			out.push_back(e.event_type);
		}
		return out;
	}
} // namespace

TEST_CASE("task_review: a first submit makes one task in Review, of the Site review type, watched")
{
	temp_db        file{"task-review-create"};
	tasks::task_db db{file.path()};

	const auto made = db.submit_review(frc_page, "Review: Draft of the FRC page", "See the changes.", author,
	                                   {author, coach, coach2});
	REQUIRE(made.has_value());
	CHECK(made->task_status == tasks::status::review);
	CHECK(made->title == "Review: Draft of the FRC page");
	CHECK(made->description == "See the changes.");
	CHECK(made->type_id == db.review_type_id().value_or(-1));
	CHECK(made->assignee_ids.empty());
	CHECK_FALSE(made->is_archived);
	REQUIRE(made->review.has_value());
	CHECK(made->review->kind == "page");
	CHECK(made->review->entity_id == 12);

	// The type is "Site review", and asking again names the same one.
	const auto types = db.list_types();
	REQUIRE(types.size() == 1);
	CHECK(types.front().name == "Site review");
	CHECK(types.front().id == db.review_type_id().value_or(-1));

	auto watchers = db.watchers_of(made->id);
	std::ranges::sort(watchers);
	CHECK(watchers == std::vector<long long>{coach, coach2, author});

	const auto found = db.review_task_for(frc_page);
	REQUIRE(found.has_value());
	CHECK(found->id == made->id);
	CHECK_FALSE(db.review_task_for(tasks::review_of{"robot", 12}).has_value());

	// The board's reads say which draft it reviews; an ordinary task none.
	const long long plain = db.create_task(minimal_task("Wire the arm"), coach);
	for(const auto& task: db.list_tasks(false))
	{
		INFO(task.title);
		CHECK(task.review.has_value() == (task.id == made->id));
	}
	CHECK_FALSE(db.find_task(plain)->review.has_value());
	REQUIRE(db.find_task(made->id)->review.has_value());
}

TEST_CASE("task_review: a second submit reuses the task, retitled and moved back to Review")
{
	temp_db        file{"task-review-resubmit"};
	tasks::task_db db{file.path()};

	const auto first = db.submit_review(frc_page, "Review: Draft of the FRC page", "One.", author, {author, coach});
	REQUIRE(first.has_value());
	REQUIRE(db.send_back_review(frc_page, author, coach).has_value());

	const auto again =
	  db.submit_review(frc_page, "Review: Draft of the Robotics page", "Two.", author, {author, coach});
	REQUIRE(again.has_value());
	CHECK(again->id == first->id);
	CHECK(again->title == "Review: Draft of the Robotics page");
	CHECK(again->description == "Two.");
	CHECK(again->task_status == tasks::status::review);
	CHECK(db.list_tasks(true).size() == 1);

	// The same history an ordinary edit and move write.
	const auto events = db.events_for(first->id);
	const auto moved_back =
	  std::ranges::find_if(events.rbegin(), events.rend(), [](const auto& e) { return e.event_type == "moved"; });
	REQUIRE(moved_back != events.rend());
	REQUIRE(moved_back->changes.size() == 1);
	CHECK(moved_back->changes.front().old_value == "in_progress");
	CHECK(moved_back->changes.front().new_value == "review");
	CHECK(std::ranges::contains(event_types(db, first->id), "edited"));

	// The coach watching it hears of the move, as from any move.
	CHECK(has_kind(db.notifications_for(coach, true, 0, 50), first->id, "moved"));

	// Submitting with nothing new moves nothing and writes nothing.
	const auto count = db.events_for(first->id).size();
	const auto same =
	  db.submit_review(frc_page, "Review: Draft of the Robotics page", "Two.", author, {author, coach});
	REQUIRE(same.has_value());
	CHECK(db.events_for(first->id).size() == count);
}

TEST_CASE("task_review: send back puts it In progress, assigned to the author alone, who is told")
{
	temp_db        file{"task-review-send-back"};
	tasks::task_db db{file.path()};

	const auto made = db.submit_review(frc_page, "Review: Draft of the FRC page", "", author, {author, coach});
	REQUIRE(made.has_value());

	const auto sent = db.send_back_review(frc_page, author, coach);
	REQUIRE(sent.has_value());
	CHECK(sent->id == made->id);
	CHECK(sent->task_status == tasks::status::in_progress);
	CHECK(sent->assignee_ids == std::vector<long long>{author});
	CHECK_FALSE(sent->is_archived);

	// The author's bell says "assigned you to this task", as for any assignment.
	CHECK(has_kind(db.unread_for(author, 50), made->id, "assigned"));

	// Sent back again: still the author alone, and no second "assigned".
	REQUIRE(db.send_back_review(frc_page, author, coach).has_value());
	CHECK(db.find_task(made->id)->assignee_ids == std::vector<long long>{author});

	// No review task, nothing to send back.
	const auto none = db.send_back_review(tasks::review_of{"event", 99}, author, coach);
	REQUIRE_FALSE(none.has_value());
	CHECK(none.error() == tasks::task_error::not_found);
}

TEST_CASE("task_review: close moves it to Done, archived with the reason as its note")
{
	temp_db        file{"task-review-close"};
	tasks::task_db db{file.path()};

	const auto made = db.submit_review(frc_page, "Review: Draft of the FRC page", "", author, {author, coach});
	REQUIRE(made.has_value());

	const auto closed = db.close_review(frc_page, "Published", coach);
	REQUIRE(closed.has_value());
	CHECK(closed->id == made->id);
	CHECK(closed->task_status == tasks::status::done);
	CHECK(closed->is_archived);
	REQUIRE(closed->review.has_value());

	const auto notes = db.comments_for(made->id);
	REQUIRE(notes.size() == 1);
	CHECK(notes.front().body == "Published");
	CHECK(notes.front().author_id == coach);
	CHECK(std::ranges::contains(event_types(db, made->id), "archived"));
	CHECK(has_kind(db.notifications_for(author, true, 0, 50), made->id, "archived"));

	// Closed: no live task, and the next submit makes a new one.
	CHECK_FALSE(db.review_task_for(frc_page).has_value());
	const auto close_again = db.close_review(frc_page, "Published", coach);
	REQUIRE_FALSE(close_again.has_value());
	CHECK(close_again.error() == tasks::task_error::not_found);

	const auto next = db.submit_review(frc_page, "Review: Draft of the FRC page", "", author, {author, coach});
	REQUIRE(next.has_value());
	CHECK(next->id != made->id);
	CHECK(next->task_status == tasks::status::review);
	CHECK(db.review_task_for(frc_page)->id == next->id);
}

TEST_CASE("task_review: the board's own writes refuse a review task and change nothing")
{
	temp_db        file{"task-review-locked"};
	tasks::task_db db{file.path()};

	const auto made = db.submit_review(frc_page, "Review: Draft of the FRC page", "", author, {author, coach});
	REQUIRE(made.has_value());
	const auto before_events = db.events_for(made->id).size();

	auto edit          = fields_of(*made);
	edit.title         = "Something else";
	edit.assignee_ids  = {coach};
	const auto updated = db.update_task(made->id, edit, made->version, coach);
	REQUIRE_FALSE(updated.has_value());
	CHECK(updated.error() == tasks::task_error::review_locked);

	const auto moved = db.move_task(made->id, tasks::status::done, 0, made->version, coach);
	REQUIRE_FALSE(moved.has_value());
	CHECK(moved.error() == tasks::task_error::review_locked);

	const auto reordered = db.move_task(made->id, tasks::status::review, 3, made->version, coach);
	REQUIRE_FALSE(reordered.has_value());
	CHECK(reordered.error() == tasks::task_error::review_locked);

	const auto archived = db.archive_task(made->id, made->version, coach);
	REQUIRE_FALSE(archived.has_value());
	CHECK(archived.error() == tasks::task_error::review_locked);

	const auto now = db.find_task(made->id);
	REQUIRE(now.has_value());
	CHECK(now->version == made->version);
	CHECK(now->title == made->title);
	CHECK(now->task_status == tasks::status::review);
	CHECK(now->assignee_ids.empty());
	CHECK_FALSE(now->is_archived);
	CHECK(db.events_for(made->id).size() == before_events);

	// A closed review stays closed: unarchiving it is refused too.
	const auto closed = db.close_review(frc_page, "Draft discarded", coach);
	REQUIRE(closed.has_value());
	const auto unarchived = db.unarchive_task(closed->id, closed->version, coach);
	REQUIRE_FALSE(unarchived.has_value());
	CHECK(unarchived.error() == tasks::task_error::review_locked);
	CHECK(db.find_task(closed->id)->is_archived);

	// Comments and watching work as on any task.
	const auto open = db.submit_review(frc_page, "Review: Draft of the FRC page", "", author, {author, coach});
	REQUIRE(open.has_value());
	CHECK(db.post_comment(open->id, coach, "Looks good", {}) > 0);
	db.set_watching(coach2, open->id, true);
	CHECK(db.watch_for(coach2, open->id).watching());
}

TEST_CASE("task_review: the type is found by its stored id, renamed or not, and made again when deleted")
{
	temp_db        file{"task-review-type"};
	tasks::task_db db{file.path()};

	const auto first = db.review_type_id().value_or(0);
	CHECK(first > 0);
	CHECK(db.review_type_id() == first);

	// Renamed by a coach: still the one.
	REQUIRE(db.update_type(first, "Website review", "#123456").has_value());
	CHECK(db.review_type_id() == first);

	// A type a coach made under the old name is not taken for it.
	REQUIRE(db.delete_type(first));
	const auto hand_made = db.create_type("Site review", "#abcdef");
	REQUIRE(hand_made.has_value());
	const auto second = db.review_type_id().value_or(0);
	CHECK(second > 0);
	CHECK(second != first);
	CHECK(second != *hand_made);
	CHECK(db.review_type_id() == second);

	const auto made = db.submit_review(frc_page, "Review: Draft of the FRC page", "", author, {author});
	REQUIRE(made.has_value());
	CHECK(made->type_id == second);
}

TEST_CASE("task_review: a first submit tells each watcher but the submitter, once")
{
	temp_db        file{"task-review-bell"};
	tasks::task_db db{file.path()};

	const auto made =
	  db.submit_review(frc_page, "Review: Draft of the FRC page", "", author, {author, coach, coach2});
	REQUIRE(made.has_value());
	for(const long long watcher: {coach, coach2})
	{
		INFO(watcher);
		const auto rows = db.unread_for(watcher, 50);
		REQUIRE(rows.size() == 1);
		CHECK(rows.front().task_id == made->id);
		CHECK(rows.front().kind == "review_submitted");
		CHECK(rows.front().actor_id == author);
	}
	CHECK(db.unread_for(author, 50).empty());

	// A resubmit is told as the edit and the move it is, never a second
	// "submitted".
	REQUIRE(db.send_back_review(frc_page, author, coach).has_value());
	REQUIRE(db.submit_review(frc_page, "Review: Draft of the Robotics page", "", author, {author, coach, coach2})
	          .has_value());
	const auto all = db.notifications_for(coach2, true, 0, 50);
	CHECK(std::ranges::count_if(all, [](const auto& n) { return n.kind == "review_submitted"; }) == 1);
	CHECK(has_kind(all, made->id, "moved"));
}

TEST_CASE("task_review: a live review whose type was deleted is given the type again")
{
	temp_db        file{"task-review-retype"};
	tasks::task_db db{file.path()};

	const auto made = db.submit_review(frc_page, "Review: Draft of the FRC page", "", author, {author, coach});
	REQUIRE(made.has_value());
	const auto first_type = made->type_id;
	REQUIRE(db.delete_type(first_type));
	REQUIRE(db.find_task(made->id)->type_id == 0);

	// Send back puts it back, recorded as an ordinary edit.
	const auto sent = db.send_back_review(frc_page, author, coach);
	REQUIRE(sent.has_value());
	const auto second_type = db.review_type_id();
	REQUIRE(second_type.has_value());
	CHECK(*second_type != first_type);
	CHECK(sent->type_id == *second_type);
	const auto events  = db.events_for(made->id);
	const bool retyped = std::ranges::any_of(events, [&](const auto& e) {
		return e.event_type == "edited" && std::ranges::any_of(e.changes, [&](const auto& c) {
			       return c.field_name == "type_id" && c.new_value == std::to_string(*second_type);
		       });
	});
	CHECK(retyped);

	// And so does a resubmit.
	REQUIRE(db.delete_type(*second_type));
	const auto again = db.submit_review(frc_page, "Review: Draft of the FRC page", "", author, {author, coach});
	REQUIRE(again.has_value());
	const auto third_type = db.review_type_id();
	REQUIRE(third_type.has_value());
	CHECK(again->type_id == *third_type);
}

namespace
{
	std::filesystem::path make_dir(std::string_view stem)
	{
		const auto dir = test_support::unique_temp_path(stem);
		std::filesystem::create_directories(dir);
		return dir;
	}

	int raw_int(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           n = s.query<int>(sql).resultValue();
		t.commit();
		return n;
	}

	void raw_exec(const std::string& path, const std::vector<std::string>& statements)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		for(const auto& sql: statements)
		{
			s.execute(sql);
		}
		t.commit();
	}

	int tasks_version(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           v = db::migrator::current_version(s, "tasks");
		t.commit();
		return v;
	}

	std::vector<std::string> columns(const std::string& path, const std::string& table)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		using row = std::tuple<std::string, std::string, int>;
		std::vector<std::string> out;
		for(const auto& [name, type, notnull]:
		    s.query<row>("select name, type, \"notnull\" from pragma_table_info('" + table + "') order by cid")
		      .resultList())
		{
			out.push_back(name + " " + type + " " + std::to_string(notnull));
		}
		t.commit();
		return out;
	}

	// On a thread of its own, so its connection (one per thread) closes when
	// the thread ends and the next open runs the migrator afresh.
	void open_on_own_thread(const std::string& path)
	{
		std::thread{[&path] { tasks::task_db opened{path}; }}.join();
	}

	constexpr const char* table_count = "select count(*) from sqlite_master where type = 'table' and name in "
	                                    "('task_review', 'task_review_settings')";
} // namespace

TEST_CASE("task_review: a version 1 tasks database is migrated to 2, backed up first")
{
	const auto fresh_dir = make_dir("task-review-migration-fresh");
	const auto fresh     = (fresh_dir / "northtown.db").string();
	open_on_own_thread(fresh);
	REQUIRE(tasks_version(fresh) == tasks::tasks_schema_version);
	REQUIRE(tasks::tasks_schema_version == 2);
	REQUIRE(raw_int(fresh, table_count) == 2);

	// The same database as the live site holds it: at version 1 with a task.
	const auto old_dir = make_dir("task-review-migration-old");
	const auto old     = (old_dir / "northtown.db").string();
	open_on_own_thread(old);
	raw_exec(old,
	         {"drop table task_review", "drop table task_review_settings",
	          "update schema_version set version = 1 where domain = 'tasks'",
	          "insert into task (version, status, title, description, type_id, start_date, end_date, "
	          "sort_order, is_archived, created_at) values (0, 'todo', 'kept', '', 0, null, null, 0, 0, null)"});
	REQUIRE(tasks_version(old) == 1);
	REQUIRE(raw_int(old, table_count) == 0);
	REQUIRE_FALSE(std::filesystem::exists(old_dir / "backups"));

	{
		tasks::task_db migrated{old};
		CHECK(tasks_version(old) == 2);
		CHECK(raw_int(old, table_count) == 2);
		CHECK(columns(old, "task_review") == columns(fresh, "task_review"));
		CHECK(columns(old, "task_review_settings") == columns(fresh, "task_review_settings"));
		const auto kept = migrated.list_tasks(false);
		REQUIRE(kept.size() == 1);
		CHECK(kept.front().title == "kept");
		CHECK(migrated.submit_review(frc_page, "Review: Draft of the FRC page", "", author, {author}).has_value());
	}

	std::vector<std::filesystem::path> backups;
	for(const auto& entry: std::filesystem::directory_iterator{old_dir / "backups"})
	{
		backups.push_back(entry.path());
	}
	REQUIRE(backups.size() == 1);
	CHECK(backups.front().filename().string().find("-before-tasks-v1-to-v2.db") != std::string::npos);
	CHECK(tasks_version(backups.front().string()) == 1);
	CHECK(raw_int(backups.front().string(), table_count) == 0);

	CHECK_FALSE(std::filesystem::exists(fresh_dir / "backups"));
}

TEST_CASE("task_review: version 2 finds the tables already there and only stamps")
{
	const auto dir  = make_dir("task-review-migration-present");
	const auto path = (dir / "northtown.db").string();
	open_on_own_thread(path);
	raw_exec(path, {"update schema_version set version = 1 where domain = 'tasks'"});
	{
		tasks::task_db opened{path};
		CHECK(tasks_version(path) == 2);
		CHECK(raw_int(path, table_count) == 2);
	}
}

TEST_CASE("task_review: a review write the database refuses answers failed and leaves nothing to write later")
{
	temp_db        file{"task-review-refused"};
	tasks::task_db db{file.path()};

	const auto made = db.submit_review(frc_page, "Review: Draft of the FRC page", "One.", author, {author, coach});
	REQUIRE(made.has_value());
	const auto set_refusal = [&](bool on) {
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		Wt::Dbo::Transaction t{raw};
		raw.execute(on ? "create trigger refuse_task before update on task begin select raise(abort, 'refused'); end"
		               : "drop trigger refuse_task");
		t.commit();
	};

	set_refusal(true);
	std::expected<tasks::task_entry, tasks::task_error> sent = std::unexpected{tasks::task_error::none};
	CHECK_NOTHROW(sent = db.send_back_review(frc_page, author, coach));
	REQUIRE_FALSE(sent.has_value());
	CHECK(sent.error() == tasks::task_error::failed);
	std::expected<tasks::task_entry, tasks::task_error> resubmitted = std::unexpected{tasks::task_error::none};
	CHECK_NOTHROW(resubmitted = db.submit_review(frc_page, "Review: renamed", "Two.", author, {author, coach}));
	REQUIRE_FALSE(resubmitted.has_value());
	CHECK(resubmitted.error() == tasks::task_error::failed);
	std::expected<tasks::task_entry, tasks::task_error> closed = std::unexpected{tasks::task_error::none};
	CHECK_NOTHROW(closed = db.close_review(frc_page, "Published", coach));
	REQUIRE_FALSE(closed.has_value());
	CHECK(closed.error() == tasks::task_error::failed);
	set_refusal(false);

	// A later write commits only its own change.
	REQUIRE(db.create_task(minimal_task("Wire the arm"), coach) > 0);
	const auto now = db.find_task(made->id);
	REQUIRE(now.has_value());
	CHECK(now->task_status == tasks::status::review);
	CHECK(now->assignee_ids.empty());
	CHECK(now->title == "Review: Draft of the FRC page");
	CHECK_FALSE(now->is_archived);
	CHECK_FALSE(has_kind(db.notifications_for(author, true, 0, 50), made->id, "assigned"));
}

TEST_CASE("task_review: a watch the database refuses after the review write committed still answers the write")
{
	temp_db        file{"task-review-watch-refused"};
	tasks::task_db db{file.path()};

	// The author is not among the watchers, so the Send back's assignment
	// watches them after its commit; the coach is not, so the close's note
	// engages their watch after its commit.
	const auto made = db.submit_review(frc_page, "Review: Draft of the FRC page", "One.", author, {coach2});
	REQUIRE(made.has_value());
	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		Wt::Dbo::Transaction t{raw};
		raw.execute("create trigger refuse_watch before insert on task_watch begin select raise(abort, 'refused'); "
		            "end");
		t.commit();
	}

	std::expected<tasks::task_entry, tasks::task_error> sent = std::unexpected{tasks::task_error::none};
	CHECK_NOTHROW(sent = db.send_back_review(frc_page, author, coach));
	REQUIRE(sent.has_value());
	CHECK(sent->task_status == tasks::status::in_progress);
	CHECK(db.find_task(made->id)->assignee_ids == std::vector<long long>{author});

	std::expected<tasks::task_entry, tasks::task_error> closed = std::unexpected{tasks::task_error::none};
	CHECK_NOTHROW(closed = db.close_review(frc_page, "Published", coach));
	REQUIRE(closed.has_value());
	CHECK(db.find_task(made->id)->is_archived);
}
