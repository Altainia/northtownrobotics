#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "tasks/notifications_view.hpp"
#include "widgets/date_text.hpp"
#include "zone_scope.hpp"
#include "tasks_test_fixture.hpp"
#include "actor_check_fixture.hpp"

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

	// WDateTime is second resolution — set_watching seeds a read-mark at
	// "now", and an event landing in the SAME second as the seed would be
	// indistinguishable from history that predates it. Every test below that
	// needs a freshly-watched task's own activity to actually show up as
	// unread crosses this boundary first, matching
	// tests/test_task_notifications.cpp's identical discipline.
	void cross_a_second()
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(1100));
	}
} // namespace

TEST_CASE("nothing unread renders a real sentence, not an empty list", "[notifications_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-order"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	const auto first  = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	const auto second = db.create_task(minimal_task("Intake"), actor->user_id);
	db.set_watching(99, first, true);
	db.set_watching(99, second, true);

	cross_a_second();
	REQUIRE(db.post_comment(first, actor->user_id, "started on the chassis", {}) != 0);
	cross_a_second();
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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-mark-all"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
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
	const auto at = [](int second) {
		return Wt::WDateTime{Wt::WDate{2026, 11, 27}, Wt::WTime{10, 0, second}};
	};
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

TEST_CASE("one Mark read per task, named for its task, clears only that task and refreshes the bell",
          "[notifications_view]")
{
	// mark_read's watermark is per task, so a button per notification row
	// cleared every row of that task at once: two buttons on two rows of
	// one task did the same thing. One group per task, one button per group.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-mark-one"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	const auto chassis = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	const auto intake  = db.create_task(minimal_task("Intake redesign"), actor->user_id);
	db.set_watching(99, chassis, true);
	db.set_watching(99, intake, true);
	cross_a_second();
	REQUIRE(db.post_comment(intake, actor->user_id, "parts ordered", {}) != 0);
	cross_a_second();
	REQUIRE(db.post_comment(chassis, actor->user_id, "started on this", {}) != 0);
	REQUIRE(db.post_comment(chassis, actor->user_id, "and the brackets", {}) != 0);
	REQUIRE(db.unread_count(99) == 3);

	int refreshed = 0;
	tasks::notifications_view view{db, 99, users, default_formats, live_actor(), [&refreshed] { ++refreshed; }};

	// One button per task, not per row: three rows, two buttons.
	std::vector<Wt::WPushButton*> buttons;
	collect<Wt::WPushButton>(&view, buttons);
	std::vector<Wt::WPushButton*> mark_buttons;
	for(auto* const b: buttons)
	{
		if(b->hasStyleClass("notification-mark-read"))
		{
			mark_buttons.push_back(b);
		}
	}
	CHECK(mark_buttons.size() == 2);

	auto* const mark_chassis =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&view, "notification-mark-read-" + std::to_string(chassis)));
	REQUIRE(mark_chassis != nullptr);
	// Short visible words; a name that starts with them and says which task.
	CHECK(mark_chassis->text().toUTF8() == "Mark read");
	CHECK(mark_chassis->attributeValue("aria-label").toUTF8() == "Mark read: Chassis mount");

	// Both of chassis's rows sit in its own group.
	auto* const group = find_by_id(&view, "notification-group-" + std::to_string(chassis));
	REQUIRE(group != nullptr);
	const auto group_html = render(*group);
	CHECK(group_html.find("started on this") == std::string::npos); // sentences, not bodies
	CHECK(group_html.find("Intake redesign") == std::string::npos);
	std::size_t rows = 0;
	for(auto at = group_html.find("notification-detail"); at != std::string::npos;
	    at     = group_html.find("notification-detail", at + 1))
	{
		++rows;
	}
	CHECK(rows == 2);

	mark_chassis->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.unread_count(99) == 1);
	CHECK(refreshed == 1);
	// Its group is gone (its title is now only in the announcement).
	CHECK(find_by_id(&view, "notification-group-" + std::to_string(chassis)) == nullptr);
	CHECK(find_by_id(&view, "notification-group-" + std::to_string(intake)) != nullptr);
	CHECK(find_by_id(&view, "notifications-mark-all") != nullptr);

	auto* const mark_all = dynamic_cast<Wt::WPushButton*>(find_by_id(&view, "notifications-mark-all"));
	REQUIRE(mark_all != nullptr);
	mark_all->clicked().emit(Wt::WMouseEvent{});
	CHECK(db.unread_count(99) == 0);
	CHECK(refreshed == 2);
}

TEST_CASE("a group's heading is its task's page link", "[notifications_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-group-heading"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());
	const auto id = db.create_task(minimal_task("<b>Chassis</b> mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, actor->user_id, "started on this", {}) != 0);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const group = find_by_id(&view, "notification-group-" + std::to_string(id));
	REQUIRE(group != nullptr);
	const auto html = render(*group);
	INFO(html);
	CHECK(html.find("<h3") != std::string::npos);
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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-anchor"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-removed-actor"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto admin = users.create_user("admin", "Admin Actor", auth::role::admin, 0);
	REQUIRE(admin.has_value());
	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, admin->user_id);
	REQUIRE(author.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), author->user_id);
	db.set_watching(admin->user_id, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, author->user_id, "status update", {}) != 0);

	REQUIRE(users.remove_user(author->user_id, admin->user_id) == auth::admin_error::none);

	tasks::notifications_view view{db, admin->user_id, users, default_formats, live_actor()};

	CHECK(render(view).find("a removed member") != std::string::npos);
	// Not the admin/history_view.cpp fallback wording — the tasks module's
	// own convention, matching comment_thread.cpp's resolve_name.
	CHECK(render(view).find("Alice Nguyen") == std::string::npos);
}

TEST_CASE("rows are <li> in a <ul> inside a <section> with an <h2>", "[notifications_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-structure"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-kinds"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-archive"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Retired jig"), actor->user_id);
	db.set_watching(99, id, true);

	cross_a_second();
	const auto archived = db.archive_task(id, db.find_task(id).value().version, actor->user_id);
	REQUIRE(archived.has_value());
	cross_a_second();
	REQUIRE(db.unarchive_task(id, archived->version, actor->user_id).has_value());

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	const auto                html = render(view);

	CHECK(html.find("archived this task") != std::string::npos);
	CHECK(html.find("restored this task from the archive") != std::string::npos);
	// Never the raw stored token — the thing verb_phrase exists to prevent.
	CHECK(html.find(">unarchived<") == std::string::npos);
}

TEST_CASE("after a Mark read focus moves to the next group's, the previous one's, then the heading, and says so",
          "[notifications_view]")
{
	// The pressed button goes with its group; focus left on it would fall
	// to <body>.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-focus"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());
	const auto first  = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	const auto second = db.create_task(minimal_task("Intake redesign"), actor->user_id);
	const auto third  = db.create_task(minimal_task("Wiring"), actor->user_id);
	for(const auto id: {first, second, third})
	{
		db.set_watching(99, id, true);
	}
	cross_a_second();
	// Newest first on screen: Wiring, Intake redesign, Chassis mount.
	REQUIRE(db.post_comment(first, actor->user_id, "one", {}) != 0);
	cross_a_second();
	REQUIRE(db.post_comment(second, actor->user_id, "two", {}) != 0);
	cross_a_second();
	REQUIRE(db.post_comment(third, actor->user_id, "three", {}) != 0);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	const auto button = [&](long long id) {
		return dynamic_cast<Wt::WPushButton*>(find_by_id(&view, "notification-mark-read-" + std::to_string(id)));
	};
	const auto live = [&] {
		auto* const region = find_by_id(&view, "notifications-live");
		REQUIRE(region != nullptr);
		return render(*region);
	};

	// The middle one: focus goes to the next group's button.
	REQUIRE(button(second) != nullptr);
	button(second)->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(button(first) != nullptr);
	CHECK(app.focus() == button(first)->id());
	CHECK(live().find("Marked read: Intake redesign.") != std::string::npos);

	// The last one: there is no next, so the previous group's.
	button(first)->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(button(third) != nullptr);
	CHECK(app.focus() == button(third)->id());
	CHECK(live().find("Marked read: Chassis mount.") != std::string::npos);

	// The only one: the heading, which can take focus.
	button(third)->clicked().emit(Wt::WMouseEvent{});
	auto* const heading = find_by_id(&view, "notifications-heading");
	REQUIRE(heading != nullptr);
	CHECK(app.focus() == "notifications-heading");
	CHECK(render(*heading).find(R"(tabindex="-1")") != std::string::npos);
	CHECK(live().find("Marked read: Wiring.") != std::string::npos);
}

TEST_CASE("Mark all read focuses the heading and says All marked read.", "[notifications_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-focus-all"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());
	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, actor->user_id, "one", {}) != 0);

	tasks::notifications_view view{db, 99, users, default_formats, live_actor()};
	auto* const mark_all = dynamic_cast<Wt::WPushButton*>(find_by_id(&view, "notifications-mark-all"));
	REQUIRE(mark_all != nullptr);
	mark_all->clicked().emit(Wt::WMouseEvent{});
	CHECK(app.focus() == "notifications-heading");
	auto* const region = find_by_id(&view, "notifications-live");
	REQUIRE(region != nullptr);
	CHECK(render(*region).find("All marked read.") != std::string::npos);
}

TEST_CASE("a notification's time is in the reader's format and the team's zone", "[notifications_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	team_zone_in_scope         zone{"America/Chicago"};

	temp_db        file{"notifications-format"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());
	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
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
