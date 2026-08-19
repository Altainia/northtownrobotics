#include <Wt/Test/WTestEnvironment.h>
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

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/notification_badge.hpp"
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

	// A synthetic Escape keydown, matching the raw keyCode WKeyEvent::key()
	// switches on (WEvent.C: `case 27: // Escape`). There is no public
	// constructor that takes a Wt::Key directly — only the default one and
	// one taking the raw JavaScriptEvent a real browser would have sent.
	Wt::WKeyEvent escape_key_event()
	{
		Wt::JavaScriptEvent js;
		js.keyCode = 27;
		return Wt::WKeyEvent{js};
	}

	// WDateTime is second resolution — set_watching seeds a read-mark at
	// "now", and an event landing in the SAME second as the seed would be
	// indistinguishable from history that predates it. Matches
	// test_notifications_view.cpp's identical discipline.
	void cross_a_second()
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(1100));
	}
} // namespace

TEST_CASE("the badge names its count in words", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-words"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, actor->user_id, "one", {}) != 0);
	REQUIRE(db.post_comment(id, actor->user_id, "two", {}) != 0);
	REQUIRE(db.post_comment(id, actor->user_id, "three", {}) != 0);
	REQUIRE(db.unread_count(99) == 3);

	tasks::notification_badge badge{db, 99, users};

	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	// Words, not a bare numeral and not a styled dot: the count is spelled
	// out in the button's own accessible name (its text, here — no
	// aria-label override).
	CHECK(toggle->text().toUTF8() == "Notifications, 3 unread");
}

TEST_CASE("the panel is collapsed until pressed, and aria-expanded tracks it", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-disclosure"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::notification_badge badge{db, 99, users};

	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	auto* const panel  = dynamic_cast<Wt::WContainerWidget*>(find_by_id(&badge, "notification-panel"));
	REQUIRE(toggle != nullptr);
	REQUIRE(panel != nullptr);

	CHECK(toggle->attributeValue("aria-expanded") == "false");
	CHECK(panel->isHidden());

	toggle->clicked().emit(Wt::WMouseEvent{});

	CHECK(toggle->attributeValue("aria-expanded") == "true");
	CHECK_FALSE(panel->isHidden());

	// Pressing again collapses it back.
	toggle->clicked().emit(Wt::WMouseEvent{});

	CHECK(toggle->attributeValue("aria-expanded") == "false");
	CHECK(panel->isHidden());
}

TEST_CASE("Escape closes the panel and restores focus to the button", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-escape"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::notification_badge badge{db, 99, users};

	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	auto* const panel  = dynamic_cast<Wt::WContainerWidget*>(find_by_id(&badge, "notification-panel"));
	REQUIRE(toggle != nullptr);
	REQUIRE(panel != nullptr);

	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE_FALSE(panel->isHidden());
	REQUIRE(toggle->attributeValue("aria-expanded") == "true");

	// Escape is dispatched on the badge itself — the container ancestor of
	// both the toggle and the panel — exactly as board_view.cpp's own
	// Escape handler is bound on `item`, the ancestor of its Move button
	// and menu, rather than on the menu alone.
	badge.keyWentDown().emit(escape_key_event());

	CHECK(panel->isHidden());
	CHECK(toggle->attributeValue("aria-expanded") == "false");
	// The requirement axe cannot see: focus must land back on the button
	// that opened the panel, not the top of the document.
	CHECK(Wt::WApplication::instance()->focusedWidget() == toggle);
}

TEST_CASE("the panel lists at most five, newest first", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-cap"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	// Six watched tasks, each commented on in order A..F. Newest first means
	// F, E, D, C, B, A — capped at five drops A, the oldest.
	const std::vector<std::string> titles{"Notif A", "Notif B", "Notif C", "Notif D", "Notif E", "Notif F"};
	std::vector<long long>         ids;
	for(const auto& title: titles)
	{
		const auto id = db.create_task(minimal_task(title), actor->user_id);
		db.set_watching(99, id, true);
		ids.push_back(id);
	}

	cross_a_second();
	for(const auto id: ids)
	{
		REQUIRE(db.post_comment(id, actor->user_id, "status update", {}) != 0);
	}
	REQUIRE(db.unread_count(99) == 6);

	tasks::notification_badge badge{db, 99, users};

	// The panel's content is not shipped to the client until it is shown —
	// exactly the lazy-load Wt gives any hidden subtree — so pressing the
	// button, not a bare inspection of the collapsed widget, is what a real
	// visitor (or this assertion) needs to see the rows at all.
	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	toggle->clicked().emit(Wt::WMouseEvent{});

	const auto html = render(badge);

	CHECK(html.find("Notif A") == std::string::npos); // the oldest, dropped by the cap
	CHECK(html.find("Notif B") != std::string::npos);
	CHECK(html.find("Notif F") != std::string::npos);

	// Newest (F, commented last) renders before the oldest surviving entry
	// (B, commented first among the five kept).
	const auto pos_f = html.find("Notif F");
	const auto pos_b = html.find("Notif B");
	REQUIRE(pos_f != std::string::npos);
	REQUIRE(pos_b != std::string::npos);
	CHECK(pos_f < pos_b);

	// Exactly five rows, not six.
	std::size_t li_count = 0;
	std::size_t pos      = 0;
	while((pos = html.find("<li", pos)) != std::string::npos)
	{
		++li_count;
		pos += 3;
	}
	CHECK(li_count == 5);
}

TEST_CASE("with nothing unread the button still renders and says so", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-empty"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	REQUIRE(db.unread_count(99) == 0);

	tasks::notification_badge badge{db, 99, users};

	// The control itself is present, not omitted — a control that appears
	// and disappears is worse than one that says "no unread notifications."
	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	CHECK(toggle->text().toUTF8() == "Notifications, no unread notifications");

	// Same lazy-load reasoning as "the panel lists at most five" above:
	// pressing the button is what actually delivers the panel's content.
	toggle->clicked().emit(Wt::WMouseEvent{});
	CHECK(render(badge).find("You have no unread notifications.") != std::string::npos);
}

TEST_CASE("refresh() reflects notifications marked read elsewhere, and collapses an open panel", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-refresh"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, actor->user_id, "status update", {}) != 0);
	REQUIRE(db.unread_count(99) == 1);

	tasks::notification_badge badge{db, 99, users};

	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	auto* const panel  = dynamic_cast<Wt::WContainerWidget*>(find_by_id(&badge, "notification-panel"));
	REQUIRE(toggle != nullptr);
	REQUIRE(panel != nullptr);
	CHECK(toggle->text().toUTF8() == "Notifications, 1 unread");

	// Open it, exactly as a member would to read the one unread row.
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE_FALSE(panel->isHidden());
	REQUIRE(render(badge).find("Chassis mount") != std::string::npos);

	// Mark it read the way notifications_view.cpp's own Mark-all-read button
	// does — straight to the database — on this SAME task_db but standing in
	// for a separate view/request that wrote through it, then call refresh()
	// the way northtown_app::handle_path does on every internal path change.
	db.mark_all_read(99);
	REQUIRE(db.unread_count(99) == 0);
	badge.refresh();

	// The accessible name reflects the new total...
	CHECK(toggle->text().toUTF8() == "Notifications, no unread notifications");
	// ...and the panel was collapsed, not left open with stale rows: this
	// task's deliberate choice (see notification_badge.cpp's refresh()
	// comment) is that a route change collapses rather than silently
	// rebuilding an open panel in place.
	CHECK(panel->isHidden());
	CHECK(toggle->attributeValue("aria-expanded") == "false");

	// Its contents, once reopened, are the fresh empty state — not the
	// stale row a rebuild-in-place would have left behind.
	toggle->clicked().emit(Wt::WMouseEvent{});
	const auto html = render(badge);
	CHECK(html.find("You have no unread notifications.") != std::string::npos);
	CHECK(html.find("Chassis mount") == std::string::npos);
}

TEST_CASE("a viewer without use_task_board gets no badge at all", "[badge]")
{
	// Asserted at northtown_app's own decision point, not inside the widget
	// — the widget is never constructed for such a viewer, so there is
	// nothing here to render. session_wants_notification_badge names that
	// exact guard so it can be pinned without a real Wt::WApplication.

	// Signed out: no badge regardless of what capabilities a stale session
	// object might carry.
	CHECK_FALSE(tasks::session_wants_notification_badge(
	  /*signed_in=*/false, auth::capabilities_for(auth::role::admin)));

	// Signed in as parent: holds no capabilities at all, including
	// use_task_board — the case this task's brief calls out by name.
	CHECK_FALSE(tasks::session_wants_notification_badge(
	  /*signed_in=*/true, auth::capabilities_for(auth::role::parent)));

	// Positive control: a signed-in student holds use_task_board and gets
	// one.
	CHECK(tasks::session_wants_notification_badge(
	  /*signed_in=*/true, auth::capabilities_for(auth::role::student)));
}
