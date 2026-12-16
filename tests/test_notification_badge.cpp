#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>
#include <Wt/WWidget.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/notification_badge.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/page_link.hpp"
#include "widgets/attendance_notice.hpp"
#include "widgets/document_notice.hpp"
#include "contact/contact.hpp"
#include "contact/contact_db.hpp"
#include "tasks_test_fixture.hpp"
#include "actor_check_fixture.hpp"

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

	// The toggle is an icon button (ui::set_icon_button): its content is
	// XHTML, and its accessible name is the visually-hidden span inside it,
	// not the whole text. These read the two spans a test cares about.
	std::string span_text(const Wt::WPushButton& toggle, const std::string& css_class)
	{
		const auto        markup = toggle.text().toUTF8();
		const std::string open   = "<span class=\"" + css_class + "\"";
		const auto        start  = markup.find(open);
		if(start == std::string::npos)
		{
			return "(no " + css_class + " span)";
		}
		const auto body = markup.find('>', start) + 1;
		return markup.substr(body, markup.find("</span>", body) - body);
	}

	std::vector<Wt::WWidget*> children_of(Wt::WContainerWidget& container)
	{
		std::vector<Wt::WWidget*> out;
		for(int i = 0; i < container.count(); ++i)
		{
			out.push_back(container.widget(i));
		}
		return out;
	}

	std::string hidden_name(const Wt::WPushButton& toggle)
	{
		return span_text(toggle, "visually-hidden");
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

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, actor->user_id, "one", {}) != 0);
	REQUIRE(db.post_comment(id, actor->user_id, "two", {}) != 0);
	REQUIRE(db.post_comment(id, actor->user_id, "three", {}) != 0);
	REQUIRE(db.unread_count(99) == 3);

	tasks::notification_badge badge{db, 99, users, live_actor()};

	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	// Words, not a bare numeral and not a styled dot: the count is spelled
	// out in the button's own accessible name (its visually-hidden span —
	// no aria-label override; the numeral beside the bell is aria-hidden).
	CHECK(hidden_name(*toggle) == "Notifications: 3 unread");
}

TEST_CASE("the toggle is a bell icon, with the count as a numeral beside it only when unread", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-icon"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	// Nothing unread yet: a bell, the sentence as its hidden name, no numeral.
	tasks::notification_badge badge{db, 99, users, live_actor()};
	auto* const               toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);

	const auto bell_path_1 = std::string{R"(d="M6 8a6 6 0 0 1 12 0c0 7 3 9 3 9H3s3-2 3-9")"};
	const auto bell_path_2 = std::string{R"(d="M10.3 21a1.94 1.94 0 0 0 3.4 0")"};

	CHECK(toggle->hasStyleClass("icon-button"));
	CHECK(toggle->attributeValue("type") == "button");
	CHECK(toggle->text().toUTF8().find(bell_path_1) != std::string::npos);
	CHECK(toggle->text().toUTF8().find(bell_path_2) != std::string::npos);
	CHECK(hidden_name(*toggle) == "No unread notifications");
	CHECK(toggle->text().toUTF8().find("notification-count") == std::string::npos);

	// Three unread: the numeral appears, aria-hidden, because the hidden name
	// already says "3 unread" and a screen reader must not hear it twice.
	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, actor->user_id, "one", {}) != 0);
	REQUIRE(db.post_comment(id, actor->user_id, "two", {}) != 0);
	REQUIRE(db.post_comment(id, actor->user_id, "three", {}) != 0);
	badge.refresh();

	CHECK(hidden_name(*toggle) == "Notifications: 3 unread");
	CHECK(toggle->text().toUTF8().find(R"(<span class="notification-count" aria-hidden="true">3</span>)") !=
	      std::string::npos);
	CHECK(toggle->text().toUTF8().find(bell_path_1) != std::string::npos);
	// Rendered, not merely set: the XHTML filter must keep both the drawing
	// and the count span.
	const auto html = render(badge);
	CHECK(html.find(bell_path_1) != std::string::npos);
	CHECK(html.find(R"(aria-hidden="true">3</span>)") != std::string::npos);

	// Back to none: the numeral goes with them.
	db.mark_all_read(99);
	badge.refresh();
	CHECK(hidden_name(*toggle) == "No unread notifications");
	CHECK(toggle->text().toUTF8().find("notification-count") == std::string::npos);
}

TEST_CASE("the panel is collapsed until pressed, and aria-expanded tracks it", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-disclosure"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::notification_badge badge{db, 99, users, live_actor()};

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

	tasks::notification_badge badge{db, 99, users, live_actor()};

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

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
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

	tasks::notification_badge badge{db, 99, users, live_actor()};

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

	tasks::notification_badge badge{db, 99, users, live_actor()};

	// The control itself is present, not omitted — a control that appears
	// and disappears is worse than one that says "no unread notifications."
	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	CHECK(hidden_name(*toggle) == "No unread notifications");

	// Same lazy-load reasoning as "the panel lists at most five" above:
	// pressing the button is what actually delivers the panel's content.
	toggle->clicked().emit(Wt::WMouseEvent{});
	CHECK(render(badge).find("You have no unread notifications.") != std::string::npos);
}

TEST_CASE("the panel ends with a link to every notification, empty or not", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-view-all"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto check_link = [](tasks::notification_badge& badge) {
		auto* const link = dynamic_cast<Wt::WAnchor*>(find_by_id(&badge, "notifications-view-all"));
		REQUIRE(link != nullptr);
		CHECK(link->text().toUTF8() == "View all notifications");
		CHECK(link->link().url() == ui::page_link(std::string{tasks::notifications_root}).url());
	};

	{
		tasks::notification_badge badge{db, 99, users, live_actor()};
		dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"))->clicked().emit(Wt::WMouseEvent{});
		check_link(badge);
	}

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	const auto id = db.create_task(minimal_task("Notif view all"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, actor->user_id, "hello", {}) != 0);
	REQUIRE(db.unread_count(99) > 0);
	{
		tasks::notification_badge badge{db, 99, users, live_actor()};
		dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"))->clicked().emit(Wt::WMouseEvent{});
		check_link(badge);
	}
}

TEST_CASE("refresh() reflects notifications marked read elsewhere, and collapses an open panel", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-refresh"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, actor->user_id, "status update", {}) != 0);
	REQUIRE(db.unread_count(99) == 1);

	tasks::notification_badge badge{db, 99, users, live_actor()};

	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	auto* const panel  = dynamic_cast<Wt::WContainerWidget*>(find_by_id(&badge, "notification-panel"));
	REQUIRE(toggle != nullptr);
	REQUIRE(panel != nullptr);
	CHECK(hidden_name(*toggle) == "Notifications: 1 unread");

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
	CHECK(hidden_name(*toggle) == "No unread notifications");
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

TEST_CASE("set_authorized(false) hides the badge and blanks its content, not just one of the two", "[badge]")
{
	// The shared-machine bug this method exists to close: the badge used
	// to survive sign-out entirely, still showing a signed-out member's
	// count and still naming their watched task titles in an openable
	// panel for whoever sat down at the browser next. Blanking without
	// hiding would leave an empty-but-visible toggle; hiding without
	// blanking would leave the previous member's task title sitting in
	// the DOM for anyone who inspects it. Both are asserted here.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-set-authorized"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, actor->user_id, "status update", {}) != 0);
	REQUIRE(db.unread_count(99) == 1);

	tasks::notification_badge badge{db, 99, users, live_actor()};
	REQUIRE_FALSE(badge.isHidden());

	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	// Open the panel first, the way a member would before signing out --
	// this is what proves collapse() ran too, not merely a blank rebuild.
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(toggle->attributeValue("aria-expanded") == "true");

	badge.set_authorized(false);

	CHECK(badge.isHidden());
	CHECK(hidden_name(*toggle) == "No unread notifications");
	CHECK(toggle->attributeValue("aria-expanded") == "false");

	// The panel's own content, not merely the toggle's text: htmlText()
	// renders nothing for a widget hidden via hide() (matching WWidget's
	// own display:none behaviour), so this pokes the widget visible again
	// PURELY to let the test harness read the DOM this widget already
	// built — a test-only step, not something set_authorized itself does
	// — then reopens the panel (as the "with nothing unread" case above
	// does — a closed panel's content is lazily built) to confirm the
	// previous member's task title is genuinely gone from what was
	// rendered, not merely hidden behind the collapsed panel or the
	// widget's own display:none.
	badge.show();
	toggle->clicked().emit(Wt::WMouseEvent{});
	const auto html = render(badge);
	CHECK(html.find("Chassis mount") == std::string::npos);
	CHECK(html.find("You have no unread notifications.") != std::string::npos);
	toggle->clicked().emit(Wt::WMouseEvent{}); // close it again
	badge.hide();                              // restore, before checking set_authorized(true) below

	// The underlying data was never touched -- only this widget's own
	// rendered state. The same member signing back in gets their real,
	// current count back, not a permanently blanked badge.
	CHECK(db.unread_count(99) == 1);

	badge.set_authorized(true);
	CHECK_FALSE(badge.isHidden());
	CHECK(hidden_name(*toggle) == "Notifications: 1 unread");
}

TEST_CASE("a refresh() from Wt while unauthorized loads nothing", "[badge]")
{
	// Wt calls refresh() itself on a page reload of a live session and on
	// setLocale, with no word from northtown_app: a badge set_authorized(false)
	// blanked must stay blank until set_authorized(true), never reload the
	// member's rows behind the host's back.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-refresh-unauthorized"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, actor->user_id, "status update", {}) != 0);
	REQUIRE(db.unread_count(99) == 1);

	int                       asked = 0;
	tasks::notification_badge badge{db, 99, users, live_actor(), [&asked] {
		                                ++asked;
		                                return std::vector<attendance_notice>{};
	                                }};
	auto* const               toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	REQUIRE(hidden_name(*toggle) == "Notifications: 1 unread");

	badge.set_authorized(false);
	const int asked_before = asked;

	// What WApplication::refresh() does to every widget on a reload.
	badge.refresh();

	CHECK(badge.isHidden());
	CHECK(hidden_name(*toggle) == "No unread notifications");
	CHECK(asked == asked_before);
	badge.show(); // only so the harness renders the panel's DOM
	toggle->clicked().emit(Wt::WMouseEvent{});
	CHECK(render(badge).find("Chassis mount") == std::string::npos);
	toggle->clicked().emit(Wt::WMouseEvent{});
	badge.hide();

	// Authorized again, a refresh loads as before.
	badge.set_authorized(true);
	badge.refresh();
	CHECK(hidden_name(*toggle) == "Notifications: 1 unread");
}

TEST_CASE("every signed-in viewer gets the bell, whatever their role", "[badge]")
{
	// Asserted at northtown_app's own decision point: the widget is never
	// constructed for a signed-out visitor. session_wants_notification_badge
	// names that exact guard so it can be pinned without a real
	// Wt::WApplication. Since document highlights, every signed-in role has a
	// bell (a parent's holds the document notice), so the capabilities no
	// longer decide; they decide only whether the bell reads the task board.

	// Signed out: no badge regardless of what capabilities a stale session
	// object might carry.
	CHECK_FALSE(tasks::session_wants_notification_badge(
	  /*signed_in=*/false, auth::capabilities_for(auth::role::admin)));
	CHECK_FALSE(tasks::session_wants_notification_badge(/*signed_in=*/false, auth::capability_set{}));

	// Signed in as a parent, who holds no capabilities at all: a bell.
	CHECK(tasks::session_wants_notification_badge(
	  /*signed_in=*/true, auth::capabilities_for(auth::role::parent)));
	CHECK(tasks::session_wants_notification_badge(/*signed_in=*/true, auth::capability_set{}));
	CHECK(tasks::session_wants_notification_badge(
	  /*signed_in=*/true, auth::capabilities_for(auth::role::student)));
}

TEST_CASE("the outside-click listener is armed exactly while the panel is open, on every close route", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-outside"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::notification_badge badge{db, 99, users, live_actor()};

	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	auto* const panel  = dynamic_cast<Wt::WContainerWidget*>(find_by_id(&badge, "notification-panel"));
	REQUIRE(toggle != nullptr);
	REQUIRE(panel != nullptr);
	CHECK_FALSE(badge.outside_listener_armed());

	// Outside click: closes, does not take focus.
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(badge.outside_listener_armed());
	Wt::WApplication::instance()->setFocus("", -1, -1);
	badge.outside_click().emit();
	CHECK(panel->isHidden());
	CHECK(toggle->attributeValue("aria-expanded") == "false");
	CHECK_FALSE(badge.outside_listener_armed());
	CHECK(Wt::WApplication::instance()->focusedWidget() != toggle);

	// Toggle closes, then a stale outside click is harmless and nothing is armed.
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(badge.outside_listener_armed());
	toggle->clicked().emit(Wt::WMouseEvent{});
	CHECK(panel->isHidden());
	CHECK_FALSE(badge.outside_listener_armed());
	badge.outside_click().emit();
	CHECK(panel->isHidden());

	// Escape.
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(badge.outside_listener_armed());
	badge.keyWentDown().emit(escape_key_event());
	CHECK_FALSE(badge.outside_listener_armed());

	// Navigation (refresh).
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(badge.outside_listener_armed());
	badge.refresh();
	CHECK(panel->isHidden());
	CHECK_FALSE(badge.outside_listener_armed());

	// Sign-out.
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(badge.outside_listener_armed());
	badge.set_authorized(false);
	CHECK_FALSE(badge.outside_listener_armed());
}

// ── Contact messages are the mail icon's, never the bell's ─────────────────

namespace
{
	void collect_anchors(Wt::WWidget* widget, std::vector<Wt::WAnchor*>& out)
	{
		if(auto* const anchor = dynamic_cast<Wt::WAnchor*>(widget))
		{
			out.push_back(anchor);
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect_anchors(container->widget(i), out);
			}
		}
	}

	void comment_unread(tasks::task_db& db, long long actor, long long viewer, int how_many)
	{
		const auto id = db.create_task(minimal_task("Chassis mount"), actor);
		db.set_watching(viewer, id, true);
		cross_a_second();
		for(int i = 0; i < how_many; ++i)
		{
			REQUIRE(db.post_comment(id, actor, "comment " + std::to_string(i), {}) != 0);
		}
		REQUIRE(db.unread_count(viewer) == static_cast<std::size_t>(how_many));
	}
} // namespace

TEST_CASE("a new contact message adds nothing to the bell's count or panel", "[badge][contact]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-contact-none"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	contact_db     contact{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comment_unread(db, actor->user_id, 99, 1);

	tasks::notification_badge badge{db, 99, users, live_actor()};
	auto* const               toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	const auto before = toggle->text().toUTF8();

	// A message arrives, new to this viewer (who would hold administer_site).
	contact_submission_entry entry;
	entry.name        = "A. Parent";
	entry.subject     = "Sponsorship question";
	entry.received_at = Wt::WDateTime::currentDateTime();
	REQUIRE(contact.record(entry) > 0);
	REQUIRE(contact.new_count_for(99) == 1);

	badge.refresh();
	CHECK(toggle->text().toUTF8() == before);
	CHECK(hidden_name(*toggle) == "Notifications: 1 unread");
	CHECK(toggle->text().toUTF8().find(R"(<span class="notification-count" aria-hidden="true">1</span>)") !=
	      std::string::npos);

	toggle->clicked().emit(Wt::WMouseEvent{});
	std::vector<Wt::WAnchor*> anchors;
	collect_anchors(find_by_id(&badge, "notification-panel"), anchors);
	// The task row, then View all notifications: nothing of the inbox.
	REQUIRE(anchors.size() == 2);
	for(const auto* anchor: anchors)
	{
		CHECK(anchor->link().url().find("/admin/inbox") == std::string::npos);
	}
	const auto html = render(badge);
	CHECK(html.find("Contact messages") == std::string::npos);
	CHECK(html.find("Sponsorship question") == std::string::npos);
	CHECK(html.find("contact message") == std::string::npos);
}

// ── The Attendance group (attendance spec §6) ───────────────────────────────

namespace
{
	// Newest first, the order attendance::bell_notices returns.
	std::vector<attendance_notice> forgotten(int how_many)
	{
		std::vector<attendance_notice> out;
		for(int i = how_many; i >= 1; --i)
		{
			const auto day = "2026-11-" + std::string(i < 10 ? "0" : "") + std::to_string(i);
			out.push_back(attendance_notice{.date_iso = day,
			                                .sentence = "You didn't sign out on day " + std::to_string(i) +
			                                            ". Ask a coach to add your departure time.",
			                                .href = "/attendance/student/7#day-" + day});
		}
		return out;
	}
} // namespace

TEST_CASE("the bell's count and spoken name include attendance notices", "[badge][attendance]")
{
	CHECK(tasks::notification_badge_name(0, 1) == "Notifications: 1 attendance notice");
	CHECK(tasks::notification_badge_name(0, 2) == "Notifications: 2 attendance notices");
	CHECK(tasks::notification_badge_name(3, 1) == "Notifications: 3 unread, 1 attendance notice");
	CHECK(tasks::notification_badge_name(3, 0) == "Notifications: 3 unread");
	CHECK(tasks::notification_badge_name(0, 0) == "No unread notifications");

	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-attendance-count"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comment_unread(db, actor->user_id, 99, 1);

	tasks::notification_badge badge{db, 99, users, live_actor(), [] { return forgotten(3); }};
	auto* const               toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	CHECK(hidden_name(*toggle) == "Notifications: 1 unread, 3 attendance notices");
	CHECK(toggle->text().toUTF8().find(R"(<span class="notification-count" aria-hidden="true">4</span>)") !=
	      std::string::npos);
}

TEST_CASE("the panel shows an Attendance group: each notice's sentence, linking to its day", "[badge][attendance]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-attendance-panel"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	SECTION("one notice, alone")
	{
		tasks::notification_badge badge{db, 99, users, live_actor(), [] {
			                                return std::vector<attendance_notice>{attendance_notice{
			                                  .date_iso = "2026-11-25",
			                                  .sentence = "You didn't sign out on Wednesday 25 November. Ask a coach "
			                                              "to add your departure time.",
			                                  .href     = "/attendance/student/7#day-2026-11-25"}};
		                                }};
		auto* const               toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
		REQUIRE(toggle != nullptr);
		CHECK(hidden_name(*toggle) == "Notifications: 1 attendance notice");
		toggle->clicked().emit(Wt::WMouseEvent{});

		std::vector<Wt::WAnchor*> anchors;
		collect_anchors(find_by_id(&badge, "notification-panel"), anchors);
		REQUIRE(anchors.size() == 2); // the notice, then View all notifications
		CHECK(anchors[0]->text().toUTF8() ==
		      "You didn't sign out on Wednesday 25 November. Ask a coach to add your departure time.");
		CHECK(anchors[0]->textFormat() == Wt::TextFormat::Plain);
		// A plain URL with its fragment, never an internal path.
		CHECK(anchors[0]->link().type() == Wt::LinkType::Url);
		CHECK(anchors[0]->link().url() == "/attendance/student/7#day-2026-11-25");
		CHECK(anchors[0]->id() == "notification-attendance-2026-11-25");

		const auto html = render(badge);
		CHECK(html.find(R"(role="group")") != std::string::npos);
		CHECK(html.find(R"(aria-labelledby="notification-attendance-heading")") != std::string::npos);
		const auto heading = html.find(">Attendance<");
		REQUIRE(heading != std::string::npos);
		CHECK(heading < html.find("You didn&#39;t sign out"));
		// Not the empty sentence: there is something to see.
		CHECK(html.find("You have no unread notifications.") == std::string::npos);
	}

	SECTION("before the task rows, at most five")
	{
		const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
		REQUIRE(actor.has_value());
		comment_unread(db, actor->user_id, 99, 1);
		tasks::notification_badge badge{db, 99, users, live_actor(), [] { return forgotten(7); }};
		auto* const               toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
		REQUIRE(toggle != nullptr);
		CHECK(hidden_name(*toggle) == "Notifications: 1 unread, 7 attendance notices");
		toggle->clicked().emit(Wt::WMouseEvent{});

		std::vector<Wt::WAnchor*> anchors;
		collect_anchors(find_by_id(&badge, "notification-panel"), anchors);
		// Five attendance rows, one task.
		REQUIRE(anchors.size() == 7); // the rows, then View all notifications
		CHECK(anchors[0]->link().url() == "/attendance/student/7#day-2026-11-07");
		CHECK(anchors[4]->link().url() == "/attendance/student/7#day-2026-11-03");
		CHECK(anchors[5]->link().url().rfind(Wt::WApplication::instance()->bookmarkUrl("/tasks/"), 0) == 0);
		CHECK(render(badge).find("day 2.") == std::string::npos);
	}

	SECTION("a source that stops returning anything, re-asked on refresh, and set_authorized(false)")
	{
		bool                      pending = true;
		tasks::notification_badge badge{db, 99, users, live_actor(), [&pending] {
			                                return pending ? forgotten(1) : std::vector<attendance_notice>{};
		                                }};
		auto* const               toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
		REQUIRE(toggle != nullptr);
		CHECK(hidden_name(*toggle) == "Notifications: 1 attendance notice");
		pending = false;
		badge.refresh();
		CHECK(hidden_name(*toggle) == "No unread notifications");
		toggle->clicked().emit(Wt::WMouseEvent{});
		const auto html = render(badge);
		CHECK(html.find(">Attendance<") == std::string::npos);
		CHECK(html.find("You have no unread notifications.") != std::string::npos);

		pending = true;
		badge.refresh();
		CHECK(hidden_name(*toggle) == "Notifications: 1 attendance notice");
		badge.set_authorized(false);
		badge.show();
		CHECK(hidden_name(*toggle) == "No unread notifications");
		CHECK(render(badge).find("You didn") == std::string::npos);
	}
}

TEST_CASE("opening the panel after the sign-in ended leaves it closed and touches nothing", "[badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-signed-out"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::notification_badge badge{db, 99, users, signed_out_actor()};
	auto* const               toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	toggle->clicked().emit(Wt::WMouseEvent{});

	CHECK(toggle->attributeValue("aria-expanded") == "false");
	CHECK(find_by_id(&badge, "notification-panel")->isHidden());
	CHECK_FALSE(badge.outside_listener_armed());
}

// ── The document notice (document highlights spec, "The bell") ─────────────

TEST_CASE("the bell's spoken name includes documents highlighted since the last visit", "[badge][documents]")
{
	CHECK(tasks::notification_badge_name(0, 0, 1) == "Notifications: 1 document highlighted since your last visit");
	CHECK(tasks::notification_badge_name(0, 0, 2) == "Notifications: 2 documents highlighted since your last visit");
	CHECK(tasks::notification_badge_name(3, 0, 2) ==
	      "Notifications: 3 unread, 2 documents highlighted since your last visit");
	CHECK(tasks::notification_badge_name(1, 1, 1) ==
	      "Notifications: 1 unread, 1 attendance notice, 1 document highlighted since your last visit");
	CHECK(tasks::notification_badge_name(0, 0, 0) == "No unread notifications");
	CHECK(document_notice_sentence(1) == "Documents: 1 highlighted since your last visit");
	CHECK(document_notice_sentence(4) == "Documents: 4 highlighted since your last visit");
}

TEST_CASE("without the task board the bell shows the document notice and never reads tasks", "[badge][documents]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-documents-only"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	// A task_db whose notification table is gone: any read of the unread
	// list throws, so a badge that touched it could not be built at all.
	{
		Wt::Dbo::backend::Sqlite3 raw{file.path()};
		raw.executeSql("drop table task_notification");
	}
	// The positive control: a task-board bell over this database does read it.
	CHECK_THROWS(tasks::notification_badge{db, 99, users, live_actor()});

	std::size_t               unseen = 2;
	int                       asked  = 0;
	tasks::notification_badge badge{db,
	                                99,
	                                users,
	                                live_actor(),
	                                {},
	                                [&] {
		                                ++asked;
		                                return unseen;
	                                },
	                                /*task_board=*/false};

	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	CHECK(hidden_name(*toggle) == "Notifications: 2 documents highlighted since your last visit");
	CHECK(toggle->text().toUTF8().find(R"(<span class="notification-count" aria-hidden="true">2</span>)") !=
	      std::string::npos);

	toggle->clicked().emit(Wt::WMouseEvent{});
	auto* const row = dynamic_cast<Wt::WAnchor*>(find_by_id(&badge, "notification-documents"));
	REQUIRE(row != nullptr);
	CHECK(row->text().toUTF8() == "Documents: 2 highlighted since your last visit");
	CHECK(row->link().url() == ui::page_link("/documents").url());
	// /notifications is the 404 for a viewer without the task board.
	CHECK(find_by_id(&badge, "notifications-view-all") == nullptr);
	CHECK(render(badge).find("You have no unread notifications.") == std::string::npos);
	toggle->clicked().emit(Wt::WMouseEvent{});

	// Asked again at every refresh; nothing unseen, no row, the empty sentence.
	unseen                 = 0;
	const int asked_before = asked;
	badge.refresh();
	CHECK(asked > asked_before);
	CHECK(hidden_name(*toggle) == "No unread notifications");
	toggle->clicked().emit(Wt::WMouseEvent{});
	CHECK(find_by_id(&badge, "notification-documents") == nullptr);
	CHECK(find_by_id(&badge, "notifications-view-all") == nullptr);
	CHECK(render(badge).find("You have no unread notifications.") != std::string::npos);
	toggle->clicked().emit(Wt::WMouseEvent{});

	// Blanked while unauthorized, and the source not asked.
	unseen = 3;
	badge.set_authorized(false);
	const int asked_blank = asked;
	badge.refresh();
	CHECK(asked == asked_blank);
	CHECK(hidden_name(*toggle) == "No unread notifications");
}

TEST_CASE("the document notice sits before the task rows and counts into the numeral", "[badge][documents]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-documents-tasks"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	cross_a_second();
	REQUIRE(db.post_comment(id, actor->user_id, "hello", {}) != 0);

	tasks::notification_badge badge{db, 99, users, live_actor(), {}, [] { return std::size_t{1}; }};
	auto* const               toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	CHECK(hidden_name(*toggle) == "Notifications: 1 unread, 1 document highlighted since your last visit");
	CHECK(toggle->text().toUTF8().find(R"(<span class="notification-count" aria-hidden="true">2</span>)") !=
	      std::string::npos);

	toggle->clicked().emit(Wt::WMouseEvent{});
	std::vector<Wt::WAnchor*> anchors;
	collect_anchors(find_by_id(&badge, "notification-panel"), anchors);
	REQUIRE(anchors.size() == 3); // the documents row, the task, View all notifications
	CHECK(anchors[0]->id() == "notification-documents");
	CHECK(anchors[0]->textFormat() == Wt::TextFormat::Plain);
	CHECK(anchors[1]->text().toUTF8() == "Chassis mount");
	CHECK(anchors[2]->id() == "notifications-view-all");
}

TEST_CASE("unread_summary moves with every unread row in or out, and only then", "[badge][live]")
{
	temp_db        file{"badge-unread-summary"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());

	CHECK(db.unread_summary(99) == tasks::unread_summary{});

	const auto id = db.create_task(minimal_task("Chassis mount"), actor->user_id);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, actor->user_id, "one", {}) != 0);
	REQUIRE(db.post_comment(id, actor->user_id, "two", {}) != 0);
	const auto two = db.unread_summary(99);
	CHECK(two.count == 2);
	const auto rows = db.unread_for(99, 0);
	REQUIRE(rows.size() == 2);
	CHECK(two.newest_id == rows.front().id);
	CHECK(two.id_sum == rows.front().id + rows.back().id);

	// Another member's rows and a second read are not this one's.
	CHECK(db.unread_summary(98) == tasks::unread_summary{});
	CHECK(db.unread_summary(99) == two);

	// The older one read and a newer one arriving keep the count, never the
	// summary; the older one marked unread again keeps the count and the
	// newest, never the summary.
	REQUIRE(db.mark_notification_read(99, rows.back().id));
	REQUIRE(db.post_comment(id, actor->user_id, "three", {}) != 0);
	const auto three = db.unread_summary(99);
	CHECK(three.count == 2);
	CHECK(three != two);
	REQUIRE(db.mark_notification_read(99, rows.front().id));
	REQUIRE(db.mark_notification_unread(99, rows.back().id));
	const auto back = db.unread_summary(99);
	CHECK(back.count == 2);
	CHECK(back.newest_id == three.newest_id);
	CHECK(back != three);
}

TEST_CASE("a tick with the bell open renames it and keeps the rows being read; the next open shows the new one",
          "[badge][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-live-open"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comment_unread(db, actor->user_id, 99, 1);

	tasks::notification_badge badge{db, 99, users, live_actor()};
	auto* const               toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(badge.is_open());

	const auto bumper = db.create_task(minimal_task("Bumper"), actor->user_id);
	db.set_watching(99, bumper, true);
	REQUIRE(db.post_comment(bumper, actor->user_id, "new", {}) != 0);

	badge.live_refresh();

	CHECK(hidden_name(*toggle) == "Notifications: 2 unread");
	CHECK(badge.is_open());
	CHECK(toggle->attributeValue("aria-expanded") == "true");
	CHECK(render(badge).find("Chassis mount") != std::string::npos);
	CHECK(render(badge).find("Bumper") == std::string::npos);

	toggle->clicked().emit(Wt::WMouseEvent{});
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(badge.is_open());
	CHECK(render(badge).find("Bumper") != std::string::npos);
}

TEST_CASE("a tick with nothing new changes nothing in the bell", "[badge][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-live-same"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comment_unread(db, actor->user_id, 99, 2);

	int                       attendance_asked = 0;
	tasks::notification_badge badge{db,
	                                99,
	                                users,
	                                live_actor(),
	                                [&attendance_asked] {
		                                ++attendance_asked;
		                                return forgotten(1);
	                                },
	                                [] { return std::size_t{1}; }};
	auto* const               toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);
	SECTION("closed") {}
	SECTION("open")
	{
		toggle->clicked().emit(Wt::WMouseEvent{});
		REQUIRE(badge.is_open());
	}
	// Compared by what is drawn, not by rendering twice: Wt's htmlText adds
	// a class to an anchor at each render, so two renders never match.
	auto* const panel     = dynamic_cast<Wt::WContainerWidget*>(find_by_id(&badge, "notification-panel"));
	const auto  rows      = children_of(*panel);
	const auto  name      = toggle->text().toUTF8();
	const auto  was_open  = badge.is_open();
	const auto  attendees = attendance_asked;
	badge.live_refresh();
	CHECK(children_of(*panel) == rows);
	CHECK(toggle->text().toUTF8() == name);
	CHECK(badge.is_open() == was_open);
	// The tick asked the attendance source for its fingerprint, and no load
	// asked it again.
	CHECK(attendance_asked == attendees + 1);
}

TEST_CASE("a tick redraws the bell for a notification read and another arriving, an attendance notice and a "
          "document",
          "[badge][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-live-parts"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comment_unread(db, actor->user_id, 99, 1);

	int                       notices   = 0;
	std::size_t               documents = 0;
	tasks::notification_badge badge{
	  db, 99, users, live_actor(), [&notices] { return forgotten(notices); }, [&documents] { return documents; }};
	auto* const toggle = dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "notification-toggle"));
	REQUIRE(toggle != nullptr);

	SECTION("one read, another arriving: the count is the same, the row is new")
	{
		db.mark_all_read(99);
		const auto bumper = db.create_task(minimal_task("Bumper"), actor->user_id);
		db.set_watching(99, bumper, true);
		REQUIRE(db.post_comment(bumper, actor->user_id, "new", {}) != 0);
		badge.live_refresh();
		CHECK(hidden_name(*toggle) == "Notifications: 1 unread");
		CHECK(render(badge).find("Bumper") == std::string::npos); // closed: rows hidden
		toggle->clicked().emit(Wt::WMouseEvent{});
		CHECK(render(badge).find("Bumper") != std::string::npos);
		CHECK(render(badge).find("Chassis mount") == std::string::npos);
	}
	SECTION("an attendance notice")
	{
		notices = 1;
		badge.live_refresh();
		CHECK(hidden_name(*toggle) == "Notifications: 1 unread, 1 attendance notice");
	}
	SECTION("a document highlighted")
	{
		documents = 2;
		badge.live_refresh();
		CHECK(hidden_name(*toggle) == "Notifications: 1 unread, 2 documents highlighted since your last visit");
	}
}

TEST_CASE("a tick reads nothing for a bell set_authorized(false) blanked", "[badge][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"badge-live-unauthorized"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto actor = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(actor.has_value());
	comment_unread(db, actor->user_id, 99, 1);

	int                       asked = 0;
	tasks::notification_badge badge{db, 99, users, live_actor(), {}, [&asked] {
		                                ++asked;
		                                return std::size_t{3};
	                                }};
	badge.set_authorized(false);
	const auto  before = asked;
	auto* const panel  = dynamic_cast<Wt::WContainerWidget*>(find_by_id(&badge, "notification-panel"));
	const auto  rows   = children_of(*panel);
	badge.live_refresh();
	CHECK(asked == before);
	CHECK(children_of(*panel) == rows);
	CHECK(badge.isHidden());
}
