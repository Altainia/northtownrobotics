#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>
#include <Wt/WWidget.h>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "actor_check_fixture.hpp"
#include "attendance/team_clock.hpp"
#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "tasks/notifications_view.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"
#include "widgets/attendance_notice.hpp"
#include "widgets/date_text.hpp"
#include "widgets/document_notice.hpp"
#include "widgets/form_checkbox.hpp"
#include "widgets/page_link.hpp"
#include "zone_scope.hpp"
#include "toast_capture.hpp"

namespace
{
	const display::date_format default_formats{};
}

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	Wt::WWidget* find_by_id(Wt::WWidget* widget, const std::string& id)
	{
		if(widget->id() == id)
		{
			return widget;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_by_id(container->widget(i), id))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	// Same pattern as test_board_view.cpp's own `collect`: walking the tree
	// to find every WAnchor and reading its link()'s internalPath directly
	// is the reliable way to pin an internal-path anchor's destination —
	// WTestEnvironment's rendered href text is not guaranteed to be the
	// literal path string.
	template<class T>
	void collect(Wt::WWidget* w, std::vector<T*>& out)
	{
		if(auto* const hit = dynamic_cast<T*>(w))
		{
			out.push_back(hit);
		}
		if(auto* const c = dynamic_cast<Wt::WContainerWidget*>(w))
		{
			for(int i = 0; i < c->count(); ++i)
			{
				collect<T>(c->widget(i), out);
			}
		}
	}
} // namespace

TEST_CASE("nothing unread renders a real sentence, not an empty list", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-empty"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};

	CHECK(render(view).find("You have no unread notifications.") != std::string::npos);
	// No Mark-all-read button, and no <ul>, when there is nothing to clear.
	CHECK(find_by_id(&view, "notifications-mark-all") == nullptr);
	CHECK(render(view).find("<ul") == std::string::npos);
}

TEST_CASE("unread notifications render newest first", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-order"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	const auto first  = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	const auto second = db.create_task(minimal_task("Intake"), actor->user_id);
	db.set_watching(99, first, true);
	db.set_watching(99, second, true);

	REQUIRE(db.post_comment(first, actor->user_id, "started on the chassis", {}) != 0);
	REQUIRE(db.post_comment(second, actor->user_id, "started on the intake", {}) != 0);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	const auto                html = render(view);

	const auto chassis_pos = html.find("Chassis mount");
	const auto intake_pos  = html.find("Intake");
	REQUIRE(chassis_pos != std::string::npos);
	REQUIRE(intake_pos != std::string::npos);
	// The Intake comment landed LATER, so unread_for's newest-first contract
	// puts its row before Chassis mount's.
	CHECK(intake_pos < chassis_pos);
}

TEST_CASE("Mark all as read empties the list", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-mark-all"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, actor->user_id, "started on this", {}) != 0);
	REQUIRE(db.unread_count(99) == 1);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	REQUIRE(render(view).find("Chassis mount") != std::string::npos);

	auto* const mark_all = dynamic_cast<Wt::WPushButton*>(find_by_id(&view, "notifications-mark-all"));
	REQUIRE(mark_all != nullptr);
	mark_all->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.unread_count(99) == 0);
	const auto html = render(view);
	CHECK(html.find("You have no unread notifications.") != std::string::npos);
	CHECK(html.find("Chassis mount") == std::string::npos);
	CHECK(find_by_id(&view, "notifications-mark-all") == nullptr);
}

TEST_CASE("group_by_task keeps one group per task, ordered by its newest item, items newest first",
          "[notifications_view]")
{
	const auto at = [](int second) { return Wt::WDateTime{Wt::WDate{2026, 11, 27}, Wt::WTime{10, 0, second}}; };
	// unread_for's order: newest first, tasks interleaved.
	const std::vector<tasks::notification_entry> unread = {
	  {.task_id = 7, .task_title = "Chassis mount", .actor_id = 1, .kind = "commented", .occurred_at = at(30)},
	  {.task_id = 9, .task_title = "Intake", .actor_id = 1, .kind = "moved", .occurred_at = at(20)},
	  {.task_id = 7, .task_title = "Chassis mount", .actor_id = 2, .kind = "edited", .occurred_at = at(10)},
	};

	const auto groups = tasks::group_by_task(unread);
	REQUIRE(groups.size() == 2);
	CHECK(groups[0].task_id == 7);
	CHECK(groups[0].task_title == "Chassis mount");
	REQUIRE(groups[0].entries.size() == 2);
	CHECK(groups[0].entries[0].kind == "commented");
	CHECK(groups[0].entries[1].kind == "edited");
	CHECK(groups[1].task_id == 9);
	REQUIRE(groups[1].entries.size() == 1);
	CHECK(groups[1].entries[0].kind == "moved");

	CHECK(tasks::group_by_task({}).empty());
}

TEST_CASE("a group's heading is its task's page link", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-group-heading"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	const auto id = db.create_task(minimal_task("<b>Chassis</b> mount"), actor->user_id);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, actor->user_id, "started on this", {}) != 0);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const               group = find_by_id(&view, "notification-group-" + std::to_string(id));
	REQUIRE(group != nullptr);
	const auto html = render(*group);
	INFO(html);
	// One level under the page's h1, the view's own heading.
	CHECK(html.find("<h2") != std::string::npos);
	// Person-typed, so plain text.
	CHECK(html.find("&lt;b&gt;Chassis&lt;/b&gt; mount") != std::string::npos);
	std::vector<Wt::WAnchor*> anchors;
	collect<Wt::WAnchor>(group, anchors);
	REQUIRE(anchors.size() == 1);
	CHECK(anchors[0]->link().type() == Wt::LinkType::Url);
	CHECK(anchors[0]->link().url() == app.bookmarkUrl("/tasks/" + std::to_string(id)));
}

TEST_CASE("each row links to /tasks/<id> as a real anchor", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-anchor"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, actor->user_id, "started on this", {}) != 0);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};

	// A real <a href>, not a click-handler <div> — it works with JS off and
	// it is middle-clickable, the same rule board_view's cards follow
	// (test_board_view.cpp's own "a card links to /tasks/<id>" case).
	std::vector<Wt::WAnchor*> anchors;
	collect<Wt::WAnchor>(&view, anchors);

	bool found = false;
	for(auto* const a: anchors)
	{
		// A page link, never this tab's session: it opens in a new tab.
		if(a->link().type() == Wt::LinkType::Url && a->link().url() == app.bookmarkUrl("/tasks/" + std::to_string(id)))
		{
			found = true;
		}
	}
	CHECK(found);
}

TEST_CASE("an actor id with no account renders 'a removed member'", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-removed-actor"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto admin = users.create_user("admin", "Admin Actor", auth::role::admin, auth::actor::system());
	REQUIRE(admin.has_value());
	const auto author =
	  users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::user(admin->user_id));
	REQUIRE(author.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), author->user_id);
	db.set_watching(admin->user_id, id, true);
	REQUIRE(db.post_comment(id, author->user_id, "status update", {}) != 0);

	REQUIRE(users.remove_user(author->user_id, auth::actor::user(admin->user_id)) == auth::admin_error::none);

	tasks::notifications_view view{db, admin->user_id, users, default_formats, live_actor()};

	CHECK(render(view).find("a removed member") != std::string::npos);
	// Not the admin/history_view.cpp fallback wording — the tasks module's
	// own convention, matching comment_thread.cpp's resolve_name.
	CHECK(render(view).find("Alice Nguyen") == std::string::npos);
}

TEST_CASE("rows are <li> in a <ul> inside a <section> with an <h2>", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-structure"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, actor->user_id, "started on this", {}) != 0);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	const auto                html = render(view);

	CHECK(html.find("<section") != std::string::npos);
	CHECK(html.find("<h2") != std::string::npos);
	CHECK(html.find("Notifications") != std::string::npos);
	CHECK(html.find("<ul") != std::string::npos);
	CHECK(html.find("<li") != std::string::npos);
}

TEST_CASE("each notification kind renders as a readable sentence, not its raw token", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-kinds"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);

	const auto           loaded = db.find_task(id);
	tasks::update_fields fields;
	fields.title = "Chassis mount v2";
	REQUIRE(db.update_task(id, fields, loaded->version, actor->user_id).has_value());

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	const auto                html = render(view);

	// The sentence, not the raw "edited" token on its own.
	CHECK(html.find("Coach Rivera edited this task.") != std::string::npos);
	CHECK(html.find(">edited<") == std::string::npos);
}

TEST_CASE("an archive and a restore render as sentences, not raw kind tokens", "[notifications_view]")
{
	// verb_phrase's last two branches. Unreachable until the Archive button
	// existed — there was no UI that could produce either kind — so neither
	// had ever been rendered by anything, here or in the e2e suite.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-archive"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Retired jig"), actor->user_id);
	db.set_watching(99, id, true);

	const auto archived = db.archive_task(id, db.find_task(id).value().version, actor->user_id);
	REQUIRE(archived.has_value());
	REQUIRE(db.unarchive_task(id, archived->version, actor->user_id).has_value());

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	const auto                html = render(view);

	CHECK(html.find("archived this task") != std::string::npos);
	CHECK(html.find("restored this task from the archive") != std::string::npos);
	// Never the raw stored token — the thing verb_phrase exists to prevent.
	CHECK(html.find(">unarchived<") == std::string::npos);
}

TEST_CASE("Mark all read focuses the heading and says All marked read.", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-focus-all"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, actor->user_id, "one", {}) != 0);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const               mark_all = dynamic_cast<Wt::WPushButton*>(find_by_id(&view, "notifications-mark-all"));
	REQUIRE(mark_all != nullptr);
	mark_all->clicked().emit(Wt::WMouseEvent{});
	CHECK(view.focus_target_id() == "notifications-heading");
	CHECK(toasts.said().find("All marked read.") != std::string::npos);
}

TEST_CASE("a notification's time is in the reader's format and the team's zone", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	team_zone_in_scope          zone{"America/Chicago"};

	temp_db        file{"notifications-format"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, actor->user_id, "started on this", {}) != 0);
	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);

	const display::date_format formats{display::date_order::day_first, true};
	tasks::notifications_view  view{db, 99, users, formats, live_actor()};
	const auto                 html = render(view);

	const auto expected =
	  ui::short_when(unread.front().occurred_at, formats, std::chrono::locate_zone("America/Chicago"));
	REQUIRE(!expected.empty());
	CHECK(html.find(" " + expected + "<") != std::string::npos);
}

// ── One notification at a time: per-row marks, read rows, the toggle, paging ──

namespace
{
	// Every row the view shows, top to bottom: each row's <li> carries one of
	// the two state classes, and nothing else does.
	std::vector<Wt::WWidget*> shown_rows(Wt::WWidget* view)
	{
		std::vector<Wt::WContainerWidget*> all;
		collect<Wt::WContainerWidget>(view, all);
		std::vector<Wt::WWidget*> out;
		for(auto* const c: all)
		{
			if(c->hasStyleClass("notification-unread") || c->hasStyleClass("notification-read"))
			{
				out.push_back(c);
			}
		}
		return out;
	}

	Wt::WPushButton* mark_button(Wt::WWidget* view, long long id)
	{
		return dynamic_cast<Wt::WPushButton*>(find_by_id(view, "notification-mark-" + std::to_string(id)));
	}

	void press(Wt::WPushButton* button)
	{
		REQUIRE(button != nullptr);
		button->clicked().emit(Wt::WMouseEvent{});
	}

	// What the page's toasts last said: a confirmation is a toast now.
	std::string live_text(Wt::WWidget* view)
	{
		(void)view;
		return test_support::toast_said();
	}

	// The row's time as the row prints it, which its button's name ends with.
	std::string when(const tasks::notification_entry& entry)
	{
		return ui::short_when(entry.occurred_at, default_formats, attendance::team_zone().value_or(nullptr));
	}

	// Gives a row to another member behind the view's back, so the viewer's
	// press finds no row of theirs with that id.
	void give_row_away(const std::string& db_path, long long id, long long to)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
		Wt::Dbo::Transaction t{session};
		session.execute("update task_notification set user_id = ? where id = ?").bind(to).bind(id);
		t.commit();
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

	// One task 99 watches, edited then moved by `actor`: two rows on it,
	// newest (moved) first. Returns the task id.
	long long edited_then_moved(tasks::task_db& db, long long actor, const std::string& title)
	{
		const auto id = db.create_task(minimal_task(title), actor);
		db.set_watching(99, id, true);
		const auto loaded  = db.find_task(id);
		auto       fields  = retitled(*loaded, title);
		fields.description = "Now with new rollers.";
		REQUIRE(db.update_task(id, fields, loaded->version, actor).has_value());
		REQUIRE(db.move_task(id, tasks::status::in_progress, 0, db.find_task(id)->version, actor).has_value());
		return id;
	}

	// `count` comment notifications for 99 on one task, oldest first.
	void comments_for_99(tasks::task_db& db, long long actor, int count)
	{
		const auto id = db.create_task(minimal_task("Chassis mount"), actor);
		db.set_watching(99, id, true);
		for(int i = 0; i < count; ++i)
		{
			REQUIRE(db.post_comment(id, actor, "note " + std::to_string(i), {}) != 0);
		}
	}
} // namespace

TEST_CASE("each row has its own mark button named for its row", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-row-buttons"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	edited_then_moved(db, actor->user_id, "Fix the intake roller");

	const auto rows = db.notifications_for(99, false, 0, 0);
	REQUIRE(rows.size() == 2);
	REQUIRE(rows[0].kind == "moved");
	REQUIRE(rows[1].kind == "edited");

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	CHECK(shown_rows(&view).size() == 2);

	auto* const moved  = mark_button(&view, rows[0].id);
	auto* const edited = mark_button(&view, rows[1].id);
	REQUIRE(moved != nullptr);
	REQUIRE(edited != nullptr);
	CHECK(moved->text().toUTF8() == "Mark read");
	CHECK(edited->attributeValue("aria-label").toUTF8() ==
	      "Mark read: Ana Ortiz edited Fix the intake roller, " + when(rows[1]));
	CHECK(moved->attributeValue("aria-label").toUTF8() ==
	      "Mark read: Ana Ortiz moved Fix the intake roller, " + when(rows[0]));

	// No per-task button any more: exactly one mark button per row.
	std::vector<Wt::WPushButton*> buttons;
	collect<Wt::WPushButton>(&view, buttons);
	const auto marks = std::ranges::count_if(buttons, [](auto* b) { return b->hasStyleClass("notification-mark"); });
	CHECK(marks == 2);
	CHECK(render(view).find("notification-mark-read-") == std::string::npos);
}

TEST_CASE("marking one row leaves its sibling", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-row-sibling"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	edited_then_moved(db, actor->user_id, "Fix the intake roller");
	const auto rows = db.notifications_for(99, false, 0, 0);
	REQUIRE(rows.size() == 2);

	int                       refreshed = 0;
	tasks::notifications_view view{db, 99, users, default_formats, live_actor(), [&refreshed] { ++refreshed; }};
	press(mark_button(&view, rows[0].id));

	CHECK(db.unread_count(99) == 1);
	CHECK(refreshed == 1);
	CHECK(find_by_id(&view, "notification-" + std::to_string(rows[0].id)) == nullptr);
	auto* const sibling = find_by_id(&view, "notification-" + std::to_string(rows[1].id));
	REQUIRE(sibling != nullptr);
	CHECK(sibling->hasStyleClass("notification-unread"));
	CHECK(live_text(&view).find("Marked read.") != std::string::npos);
	// The pressed row has gone; focus goes to the next row's button.
	CHECK(view.focus_target_id() == "notification-mark-" + std::to_string(rows[1].id));
}

TEST_CASE("focus after a mark: the next row's button, the previous one's, then the heading",
          "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-row-focus"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comments_for_99(db, actor->user_id, 3);
	const auto rows = db.notifications_for(99, false, 0, 0); // newest first: a, b, c
	REQUIRE(rows.size() == 3);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	press(mark_button(&view, rows[1].id));
	CHECK(view.focus_target_id() == "notification-mark-" + std::to_string(rows[2].id));
	press(mark_button(&view, rows[2].id));
	CHECK(view.focus_target_id() == "notification-mark-" + std::to_string(rows[0].id));
	press(mark_button(&view, rows[0].id));
	CHECK(view.focus_target_id() == "notifications-heading");
}

TEST_CASE("read rows are hidden by default and shown with the toggle", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-row-read-shown"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	edited_then_moved(db, actor->user_id, "Fix the intake roller");
	const auto rows = db.notifications_for(99, false, 0, 0);
	REQUIRE(rows.size() == 2);
	const auto row_id = "notification-" + std::to_string(rows[0].id);

	{
		tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
		press(mark_button(&view, rows[0].id));
		CHECK(find_by_id(&view, row_id) == nullptr);
	}

	auto prefs                    = db.prefs_for(99);
	prefs.show_read_notifications = true;
	db.set_prefs(99, prefs);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const               row = find_by_id(&view, row_id);
	REQUIRE(row != nullptr);
	CHECK(row->hasStyleClass("notification-read"));
	CHECK_FALSE(row->hasStyleClass("notification-unread"));
	auto* const button = mark_button(&view, rows[0].id);
	REQUIRE(button != nullptr);
	CHECK(button->text().toUTF8() == "Mark unread");
	CHECK(button->attributeValue("aria-label").toUTF8() ==
	      "Mark unread: Ana Ortiz moved Fix the intake roller, " + when(rows[0]));

	// Mark unread: the row stays on screen, now unread, and keeps the focus.
	press(button);
	CHECK(db.unread_count(99) == 2);
	auto* const again = find_by_id(&view, row_id);
	REQUIRE(again != nullptr);
	CHECK(again->hasStyleClass("notification-unread"));
	CHECK(view.focus_target_id() == "notification-mark-" + std::to_string(rows[0].id));
	CHECK(mark_button(&view, rows[0].id)->text().toUTF8() == "Mark read");
	CHECK(live_text(&view).find("Marked unread.") != std::string::npos);
}

TEST_CASE("the toggle is saved for the member", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db                 file{"notifications-toggle-saved"};
	tasks::task_db          db{file.path()};
	auth::user_db           users{file.path()};
	tasks::user_prefs_entry before;
	before.watch_on_assign   = false;
	before.watch_on_create   = false;
	before.digest_at_minutes = 7 * 60;
	db.set_prefs(99, before);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const               box = dynamic_cast<ui::form_checkbox*>(find_by_id(&view, "notifications-show-read"));
	REQUIRE(box != nullptr);
	CHECK(box->attributeValue("role").toUTF8() == "switch");
	CHECK(box->hasStyleClass("form-switch"));
	CHECK_FALSE(box->isChecked());
	CHECK(render(view).find("You have no unread notifications.") != std::string::npos);

	box->setChecked(true);
	box->changed().emit();

	const auto after = db.prefs_for(99);
	CHECK(after.show_read_notifications);
	CHECK(after.watch_on_assign == false);
	CHECK(after.watch_on_create == false);
	CHECK(after.digest_at_minutes == 7 * 60);
	// The box itself shows the setting: no "Saved." beside it.
	CHECK(live_text(&view).find("Saved.") == std::string::npos);
	// The list follows at once: toggle on, nothing at all.
	CHECK(render(view).find("You have no notifications.") != std::string::npos);
}

TEST_CASE("toggling Show read says nothing new and leaves no status standing", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-toggle-clears"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	edited_then_moved(db, actor->user_id, "Fix the intake roller");
	const auto rows = db.notifications_for(99, false, 0, 0);
	REQUIRE(rows.size() == 2);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	press(mark_button(&view, rows[0].id));
	REQUIRE(live_text(&view).find("Marked read.") != std::string::npos);

	auto* const box = dynamic_cast<ui::form_checkbox*>(find_by_id(&view, "notifications-show-read"));
	REQUIRE(box != nullptr);
	box->setChecked(true);
	box->changed().emit();
	// The toggle raises no toast of its own: the one toast is still the
	// earlier press's, which times out in the browser, and no summary stands.
	CHECK(toasts.shown().size() == 1);
	CHECK(live_text(&view).find("Saved.") == std::string::npos);
	auto* const summary = find_by_id(&view, "notifications-summary");
	REQUIRE(summary != nullptr);
	CHECK(summary->isHidden());
}

TEST_CASE("without JavaScript the toggle's own Save still says Saved.", "[notifications_view]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-toggle-nojs-saved"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const               box = dynamic_cast<ui::form_checkbox*>(find_by_id(&view, "notifications-show-read"));
	auto* const save = dynamic_cast<Wt::WPushButton*>(find_by_id(&view, "notifications-show-read-save"));
	REQUIRE(box != nullptr);
	REQUIRE(save != nullptr);
	box->setChecked(true);
	save->clicked().emit(Wt::WMouseEvent{});
	CHECK(db.prefs_for(99).show_read_notifications);
	// A press with no box to watch change needs its answer in words.
	CHECK(live_text(&view).find("Saved.") != std::string::npos);
}

TEST_CASE("set_show_read_notifications leaves the other preferences alone", "[notifications_view]")
{
	temp_db        file{"notifications-toggle-db"};
	tasks::task_db db{file.path()};

	// No row yet: materialised with the defaults.
	db.set_show_read_notifications(99, true);
	const auto fresh = db.prefs_for(99);
	CHECK(fresh.show_read_notifications);
	CHECK(fresh.watch_on_assign);
	CHECK(fresh.watch_on_create);
	CHECK(fresh.digest_at_minutes == -1);

	tasks::user_prefs_entry chosen;
	chosen.watch_on_assign         = false;
	chosen.watch_on_create         = true;
	chosen.digest_at_minutes       = 8 * 60 + 15;
	chosen.show_read_notifications = true;
	db.set_prefs(42, chosen);
	db.set_show_read_notifications(42, false);
	const auto after = db.prefs_for(42);
	CHECK_FALSE(after.show_read_notifications);
	CHECK_FALSE(after.watch_on_assign);
	CHECK(after.watch_on_create);
	CHECK(after.digest_at_minutes == 8 * 60 + 15);
}

TEST_CASE("set_digest_prefs leaves show_read_notifications alone", "[notifications_view]")
{
	temp_db        file{"notifications-digest-prefs-db"};
	tasks::task_db db{file.path()};

	// Existing row with the toggle on.
	db.set_show_read_notifications(42, true);
	db.set_digest_prefs(42, false, false, 8 * 60 + 20);
	const auto after = db.prefs_for(42);
	CHECK(after.show_read_notifications);
	CHECK_FALSE(after.watch_on_assign);
	CHECK_FALSE(after.watch_on_create);
	CHECK(after.digest_at_minutes == 8 * 60 + 15);

	// Missing row: materialised with the toggle at its default (off).
	db.set_digest_prefs(99, true, false, -5);
	const auto fresh = db.prefs_for(99);
	CHECK_FALSE(fresh.show_read_notifications);
	CHECK(fresh.watch_on_assign);
	CHECK_FALSE(fresh.watch_on_create);
	CHECK(fresh.digest_at_minutes == -1);
}

TEST_CASE("an unread row says so in text", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-unread-text"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comments_for_99(db, actor->user_id, 1);
	const auto rows = db.notifications_for(99, false, 0, 0);
	REQUIRE(rows.size() == 1);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const               row = find_by_id(&view, "notification-" + std::to_string(rows[0].id));
	REQUIRE(row != nullptr);
	const auto html = render(*row);
	INFO(html);
	CHECK(html.find(R"(class="visually-hidden">Unread: <)") != std::string::npos);
	// The dot is decoration: hidden from assistive technology.
	CHECK(html.find(R"(aria-hidden="true" class="notification-dot")") != std::string::npos);

	// A read row (toggle on) says nothing of the kind and has no dot.
	db.mark_notification_read(99, rows[0].id);
	db.set_show_read_notifications(99, true);
	tasks::notifications_view read_view{db, 99, users, default_formats, live_actor()};
	auto* const               read_row = find_by_id(&read_view, "notification-" + std::to_string(rows[0].id));
	REQUIRE(read_row != nullptr);
	CHECK(render(*read_row).find("Unread:") == std::string::npos);
	CHECK(render(*read_row).find("notification-dot") == std::string::npos);
}

TEST_CASE("empty states", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-empty-states"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	SECTION("toggle on, no notifications at all")
	{
		db.set_show_read_notifications(99, true);
		tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
		auto* const               empty = find_by_id(&view, "notifications-empty");
		REQUIRE(empty != nullptr);
		CHECK(render(*empty).find("You have no notifications.") != std::string::npos);
	}

	SECTION("toggle off, only read ones")
	{
		comments_for_99(db, actor->user_id, 1);
		db.mark_all_read(99);
		tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
		auto* const               empty = find_by_id(&view, "notifications-empty");
		REQUIRE(empty != nullptr);
		CHECK(render(*empty).find("You have no unread notifications.") != std::string::npos);
		CHECK(find_by_id(&view, "notifications-mark-all") == nullptr);
	}

	SECTION("toggle on, only read ones: listed, and no Mark all as read")
	{
		comments_for_99(db, actor->user_id, 1);
		db.mark_all_read(99);
		db.set_show_read_notifications(99, true);
		tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
		CHECK(find_by_id(&view, "notifications-empty") == nullptr);
		CHECK(shown_rows(&view).size() == 1);
		CHECK(find_by_id(&view, "notifications-mark-all") == nullptr);
	}
}

TEST_CASE("fifty rows then Show older", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-paging"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comments_for_99(db, actor->user_id, 60);
	REQUIRE(db.unread_count(99) == 60);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	CHECK(shown_rows(&view).size() == 50);
	auto* const older = dynamic_cast<Wt::WPushButton*>(find_by_id(&view, "notifications-older"));
	REQUIRE(older != nullptr);
	CHECK(older->text().toUTF8() == "Show older notifications");

	const auto all = db.notifications_for(99, false, 0, 0);
	REQUIRE(all.size() == 60);
	press(older);
	CHECK(shown_rows(&view).size() == 60);
	// Nothing older left to show.
	CHECK(find_by_id(&view, "notifications-older") == nullptr);
	// Focus on the first row the press brought in.
	CHECK(view.focus_target_id() == "notification-mark-" + std::to_string(all[50].id));

	// A mark rebuilds every row already loaded, never dropping back to 50.
	press(mark_button(&view, all[10].id));
	CHECK(shown_rows(&view).size() == 59);
	CHECK(find_by_id(&view, "notification-" + std::to_string(all.back().id)) != nullptr);
}

TEST_CASE("without JavaScript, Show older is a page link below the oldest row shown", "[notifications_view]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-paging-nojs"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comments_for_99(db, actor->user_id, 60);
	const auto all = db.notifications_for(99, false, 0, 0);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const               older = dynamic_cast<Wt::WAnchor*>(find_by_id(&view, "notifications-older"));
	REQUIRE(older != nullptr);
	CHECK(older->link().type() == Wt::LinkType::Url);
	CHECK(older->link().url() == app.bookmarkUrl("/notifications/before/" + std::to_string(all[49].id)));
	// The toggle's own Save, for a browser that cannot save on change.
	CHECK(find_by_id(&view, "notifications-show-read-save") != nullptr);
}

TEST_CASE("marking an already-read row is a no-op that rebuilds", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-already-read"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comments_for_99(db, actor->user_id, 2);
	const auto rows = db.notifications_for(99, false, 0, 0);
	REQUIRE(rows.size() == 2);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const               button = mark_button(&view, rows[0].id);
	// Marked behind the view's back: another tab, or the task page.
	REQUIRE(db.mark_notification_read(99, rows[0].id));
	REQUIRE_NOTHROW(press(button));
	CHECK(find_by_id(&view, "notification-" + std::to_string(rows[0].id)) == nullptr);
	// Nothing reported as failed: the summary stays hidden, and the live
	// region says what the member asked for is so.
	auto* const summary = find_by_id(&view, "notifications-summary");
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isVisible());
	CHECK(live_text(&view).find("Marked read.") != std::string::npos);
	CHECK(db.unread_count(99) == 1);
}

TEST_CASE("a row that is no longer the viewer's says so and goes", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-not-theirs"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comments_for_99(db, actor->user_id, 2);
	const auto rows = db.notifications_for(99, false, 0, 0);
	REQUIRE(rows.size() == 2);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const               button = mark_button(&view, rows[0].id);
	give_row_away(file.path(), rows[0].id, 42);
	REQUIRE_NOTHROW(press(button));

	CHECK(find_by_id(&view, "notification-" + std::to_string(rows[0].id)) == nullptr);
	CHECK(render(view).find("That notification is no longer there.") != std::string::npos);
	CHECK(live_text(&view).find("Marked read.") == std::string::npos);
	// Reported as a failure: the summary is shown and holds the sentence,
	// and focus is the summary's, not moved on down the list.
	auto* const summary = find_by_id(&view, "notifications-summary");
	REQUIRE(summary != nullptr);
	CHECK(!summary->isHidden());
	CHECK(live_text(&view).find("That notification is no longer there.") == std::string::npos);
	CHECK(view.focus_target_id() == "notifications-summary");
	// The other member's row is untouched.
	CHECK(db.unread_count(42) == 1);
}

TEST_CASE("without JavaScript, a row press puts an unsaved toggle back", "[notifications_view]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-toggle-reset-nojs"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comments_for_99(db, actor->user_id, 2);
	const auto rows = db.notifications_for(99, false, 0, 0);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const               box = dynamic_cast<ui::form_checkbox*>(find_by_id(&view, "notifications-show-read"));
	REQUIRE(box != nullptr);
	// Ticked in the browser and posted with the row's button, never saved:
	// what the form post does to the box before the click is handled.
	box->setChecked(true);
	press(mark_button(&view, rows[0].id));

	CHECK_FALSE(db.prefs_for(99).show_read_notifications);
	CHECK_FALSE(box->isChecked());
	// And the list agrees with the box: the read row is not listed.
	CHECK(find_by_id(&view, "notification-" + std::to_string(rows[0].id)) == nullptr);
}

TEST_CASE("a press after the sign-in ended writes nothing", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-signed-out"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comments_for_99(db, actor->user_id, 1);
	const auto rows = db.notifications_for(99, false, 0, 0);

	tasks::notifications_view view{db, 99, users, default_formats, signed_out_actor()};
	press(mark_button(&view, rows[0].id));
	CHECK(db.unread_count(99) == 1);
	auto* const box = dynamic_cast<ui::form_checkbox*>(find_by_id(&view, "notifications-show-read"));
	REQUIRE(box != nullptr);
	box->setChecked(true);
	box->changed().emit();
	CHECK_FALSE(db.prefs_for(99).show_read_notifications);
}

TEST_CASE("the new kinds have sentences", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-new-kinds"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	auto f              = minimal_task("Fix the intake roller");
	f.assignee_ids      = {99};
	const auto id       = db.create_task(f, actor->user_id);
	auto       fields   = retitled(*db.find_task(id), "Fix the intake roller");
	fields.assignee_ids = {};
	REQUIRE(db.update_task(id, fields, db.find_task(id)->version, actor->user_id).has_value());
	db.set_watching(99, id, true);
	const tasks::accepted_attachment accepted{"jpeg", "fake-bytes", "arm.jpg"};
	const auto                       attachment = db.add_attachment(id, actor->user_id, accepted, "");
	REQUIRE(attachment != 0);
	REQUIRE(db.remove_attachment(attachment, actor->user_id, "", false, {}).row_removed);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	const auto                html = render(view);
	INFO(html);
	CHECK(html.find("Ana Ortiz assigned you to this task.") != std::string::npos);
	CHECK(html.find("Ana Ortiz removed you from this task.") != std::string::npos);
	CHECK(html.find("Ana Ortiz removed an attachment from this task.") != std::string::npos);
	// And the names say which task in place of "this task".
	const auto rows     = db.notifications_for(99, false, 0, 0);
	const auto assigned = std::ranges::find(rows, std::string{"assigned"}, &tasks::notification_entry::kind);
	REQUIRE(assigned != rows.end());
	CHECK(mark_button(&view, assigned->id)->attributeValue("aria-label").toUTF8() ==
	      "Mark read: Ana Ortiz assigned you to Fix the intake roller, " + when(*assigned));
}

TEST_CASE("every kind the backfill can write has its own sentence", "[notifications_view]")
{
	for(const std::string kind: {"commented", "mentioned", "created", "edited", "moved", "archived", "unarchived",
	                             "assignee_purged", "blocked", "unblocked", "blocker_added", "blocker_removed",
	                             "assigned", "unassigned", "attachment_removed", "review_submitted"})
	{
		INFO(kind);
		const auto phrase = tasks::verb_phrase(kind);
		CHECK(phrase != tasks::verb_phrase("no-such-kind"));
		CHECK(phrase.find("this task") != std::string::npos);
	}
	CHECK(tasks::verb_phrase("no-such-kind") == "updated this task");
}

TEST_CASE("every notification kind is spelled in the exact words the screen uses", "[notifications_view]")
{
	const std::vector<std::pair<std::string, std::string>> table{
	  {"commented", "commented on this task"},
	  {"mentioned", "mentioned you on this task"},
	  {"comment_edited", "edited your comment"},
	  {"comment_deleted", "deleted your comment"},
	  {"assigned", "assigned you to this task"},
	  {"unassigned", "removed you from this task"},
	  {"created", "created this task"},
	  {"edited", "edited this task"},
	  {"moved", "moved this task"},
	  {"archived", "archived this task"},
	  {"unarchived", "restored this task from the archive"},
	  {"assignee_purged", "removed a departed member from this task's assignees"},
	  {"blocked", "blocked this task"},
	  {"unblocked", "unblocked this task"},
	  {"blocker_added", "added a blocker to this task"},
	  {"blocker_removed", "removed a blocker from this task"},
	  {"attachment_removed", "removed an attachment from this task"},
	  {"review_submitted", "submitted this task for review"},
	};
	for(const auto& [kind, words]: table)
	{
		INFO(kind);
		CHECK(tasks::verb_phrase(kind) == words);
	}
}

TEST_CASE("before_id starts the page below that id", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-before-id"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     actor = users.create_user("ana", "Ana Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comments_for_99(db, actor->user_id, 5);
	const auto all = db.notifications_for(99, false, 0, 0);
	REQUIRE(all.size() == 5);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor(), {}, all[1].id};
	const auto                rows = shown_rows(&view);
	REQUIRE(rows.size() == 3);
	CHECK(rows.front()->id() == "notification-" + std::to_string(all[2].id));
	// A way back to the newest.
	auto* const newest = dynamic_cast<Wt::WAnchor*>(find_by_id(&view, "notifications-newest"));
	REQUIRE(newest != nullptr);
	CHECK(newest->link().url() == app.bookmarkUrl("/notifications"));
}

namespace
{
	std::vector<attendance_notice> one_forgotten_day()
	{
		return {attendance_notice{
		  .date_iso = "2026-12-17",
		  .sentence = "You didn't sign out on Thursday, December 17. Ask a coach to add your departure time.",
		  .href     = "/attendance/student/99#day-2026-12-17"}};
	}

	const Wt::WAnchor* anchor_by_id(Wt::WWidget* root, const std::string& id)
	{
		return dynamic_cast<const Wt::WAnchor*>(find_by_id(root, id));
	}
} // namespace

TEST_CASE("an attendance notice heads the page in its own group, worded and linked as in the bell",
          "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-attendance"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::notifications_view view{
	  db, 99, users, default_formats, live_actor(), {}, 0, one_forgotten_day, [] { return std::size_t{0}; }};

	auto* const heading = find_by_id(&view, "notifications-attendance-heading");
	REQUIRE(heading != nullptr);
	CHECK(render(*heading).find("<h2") != std::string::npos);
	CHECK(render(*heading).find("Attendance") != std::string::npos);

	const auto* const link = anchor_by_id(&view, "notifications-attendance-2026-12-17");
	REQUIRE(link != nullptr);
	CHECK(link->text().toUTF8() == one_forgotten_day().front().sentence);
	CHECK(link->link().url() == one_forgotten_day().front().href);

	// Not a task row, so the page is not empty, and there is nothing to mark.
	CHECK(find_by_id(&view, "notifications-empty") == nullptr);
	CHECK(find_by_id(&view, "notifications-documents-heading") == nullptr);
	CHECK(find_by_id(&view, "notifications-mark-all") == nullptr);
}

TEST_CASE("the documents notice follows Attendance and comes before every task group", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-documents"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, actor->user_id, "started on this", {}) != 0);

	tasks::notifications_view view{
	  db, 99, users, default_formats, live_actor(), {}, 0, one_forgotten_day, [] { return std::size_t{2}; }};

	auto* const heading = find_by_id(&view, "notifications-documents-heading");
	REQUIRE(heading != nullptr);
	CHECK(render(*heading).find("<h2") != std::string::npos);
	CHECK(render(*heading).find("Documents") != std::string::npos);

	const auto* const link = anchor_by_id(&view, "notifications-documents-row");
	REQUIRE(link != nullptr);
	CHECK(link->text().toUTF8() == document_notice_sentence(2));
	CHECK(link->link().url() == ui::page_link("/documents").url());

	const auto html       = render(view);
	const auto attendance = html.find("notifications-attendance-heading");
	const auto documents  = html.find("notifications-documents-heading");
	const auto task_group = html.find("notification-group-" + std::to_string(id));
	REQUIRE(attendance != std::string::npos);
	REQUIRE(documents != std::string::npos);
	REQUIRE(task_group != std::string::npos);
	CHECK(attendance < documents);
	CHECK(documents < task_group);
}

TEST_CASE("with no attendance or documents notice neither group is drawn", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-no-notices"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::notifications_view view{db,
	                               99,
	                               users,
	                               default_formats,
	                               live_actor(),
	                               {},
	                               0,
	                               [] { return std::vector<attendance_notice>{}; },
	                               [] { return std::size_t{0}; }};

	CHECK(find_by_id(&view, "notifications-attendance-heading") == nullptr);
	CHECK(find_by_id(&view, "notifications-documents-heading") == nullptr);
	CHECK(find_by_id(&view, "notifications-empty") != nullptr);
}

TEST_CASE("Mark all as read leaves the notices drawn", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-notices-mark-all"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, actor->user_id, "started on this", {}) != 0);

	tasks::notifications_view view{
	  db, 99, users, default_formats, live_actor(), {}, 0, one_forgotten_day, [] { return std::size_t{1}; }};

	auto* const mark_all = dynamic_cast<Wt::WPushButton*>(find_by_id(&view, "notifications-mark-all"));
	REQUIRE(mark_all != nullptr);
	mark_all->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.unread_count(99) == 0);
	CHECK(anchor_by_id(&view, "notifications-attendance-2026-12-17") != nullptr);
	CHECK(anchor_by_id(&view, "notifications-documents-row") != nullptr);
	// The task rows are gone, but the notices are not: the page is not empty.
	CHECK(find_by_id(&view, "notifications-empty") == nullptr);
}

TEST_CASE("an older page (no JavaScript) does not repeat the notices", "[notifications_view]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"notifications-notices-older"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::notifications_view view{
	  db, 99, users, default_formats, live_actor(), {}, 12345, one_forgotten_day, [] { return std::size_t{1}; }};

	CHECK(find_by_id(&view, "notifications-attendance-heading") == nullptr);
	CHECK(find_by_id(&view, "notifications-documents-heading") == nullptr);
}
