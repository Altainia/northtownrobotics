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
#include "tasks/notifications_view.hpp"
#include "tasks_test_fixture.hpp"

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

	tasks::notifications_view view{db, 99, users};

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

	tasks::notifications_view view{db, 99, users};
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

	tasks::notifications_view view{db, 99, users};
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

TEST_CASE("a row's Mark read button clears only that task's unread items", "[notifications_view]")
{
	// The per-task half of the spec's "the full list, per-task mark-read
	// and mark-all-as-read" that the plan silently dropped: task_db::
	// mark_read was already built and tested, reachable only through
	// mark_all_read's own loop. Without a per-row control, a member using
	// an unread item as a to-do marker could not clear ONE without
	// clearing every other watched task too.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"notifications-mark-one"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	const auto chassis = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	const auto intake   = db.create_task(minimal_task("Intake redesign"), actor->user_id);
	db.set_watching(99, chassis, true);
	db.set_watching(99, intake, true);
	// Intake's comment first, then a full second later chassis's: newest
	// first is the render order this view guarantees, so chassis (posted
	// last) is what lands at row index 0 below.
	cross_a_second();
	REQUIRE(db.post_comment(intake, actor->user_id, "parts ordered", {}) != 0);
	cross_a_second();
	REQUIRE(db.post_comment(chassis, actor->user_id, "started on this", {}) != 0);
	REQUIRE(db.unread_count(99) == 2);

	tasks::notifications_view view{db, 99, users};

	// The button names the task in its own text -- "Mark read" alone is
	// ambiguous to a screen reader moving through several rows of this
	// list.
	auto* const mark_chassis =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&view, "notification-mark-read-0"));
	REQUIRE(mark_chassis != nullptr);
	CHECK(mark_chassis->text().toUTF8() == "Mark read: Chassis mount");

	mark_chassis->clicked().emit(Wt::WMouseEvent{});

	// Chassis mount's unread item is gone; Intake redesign's is not.
	CHECK(db.unread_count(99) == 1);
	const auto html = render(view);
	CHECK(html.find("Chassis mount") == std::string::npos);
	CHECK(html.find("Intake redesign") != std::string::npos);
	CHECK(find_by_id(&view, "notifications-mark-all") != nullptr);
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

	tasks::notifications_view view{db, 99, users};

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

	tasks::notifications_view view{db, admin->user_id, users};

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

	tasks::notifications_view view{db, 99, users};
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

	tasks::notifications_view view{db, 99, users};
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

	tasks::notifications_view view{db, 99, users};
	const auto                html = render(view);

	CHECK(html.find("archived this task") != std::string::npos);
	CHECK(html.find("restored this task from the archive") != std::string::npos);
	// Never the raw stored token — the thing verb_phrase exists to prevent.
	CHECK(html.find(">unarchived<") == std::string::npos);
}
