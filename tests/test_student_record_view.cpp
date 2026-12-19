#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>

#include "admin_test_fixture.hpp"
#include "attendance_record_fixture.hpp"
#include "attendance/attendance_db.hpp"
#include "attendance/attendance_routes.hpp"
#include "attendance/schedule_db.hpp"
#include "attendance/student_record_view.hpp"
#include "attendance/team_clock.hpp"
#include "auth/capability.hpp"
#include "auth/role.hpp"
#include "display/date_format.hpp"
#include "widgets/modal_dialog.hpp"

// /attendance/student/<id> (attendance/student_record_view.cpp): one student's
// days, totals, set-aside entries, and the corrections a holder of
// edit_attendance can make — refused at the press, not just hidden, for anyone
// who does not hold it at that moment (Review Focus 4).

TEST_CASE(
  "a student's record shows visits, forgot to sign out with unknown hours, and voided entries struck through "
  "with their reason",
  "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	auto widget = f.open_sam();

	const auto monday = html_of(*widget, "day-2026-11-16");
	CHECK(monday.find("Monday, November 16, 2026") != std::string::npos);
	CHECK(monday.find("3:00 pm to 6:25 pm") != std::string::npos);
	CHECK(text_of(*widget, "day-hours-2026-11-16") == "3 h 25 min");
	// Each entry says which it is and where it came from.
	CHECK(monday.find("Sign-ins and sign-outs") != std::string::npos);
	CHECK(monday.find("Entries") == std::string::npos);
	CHECK(monday.find("Signed in 3:00 pm, door terminal") != std::string::npos);
	CHECK(monday.find("Signed out 6:25 pm, door terminal") != std::string::npos);

	const auto wednesday = html_of(*widget, "day-2026-11-18");
	CHECK(wednesday.find("Signed in 3:00 pm, never signed out") != std::string::npos);
	// The hours: a warning-coloured "Unknown", never a guessed length, and
	// never 0.
	CHECK(text_of(*widget, "day-hours-2026-11-18") == "Unknown");
	CHECK(html_of(*widget, "day-hours-2026-11-18").find("record-hours-unknown") != std::string::npos);
	CHECK(wednesday.find("0 min") == std::string::npos);

	// The set-aside entry is still listed, struck through, with its reason.
	const auto voided = html_of(*widget, "entry-" + std::to_string(f.set_aside));
	CHECK(voided.find("<s ") != std::string::npos);
	CHECK(voided.find("Set aside") != std::string::npos);
	CHECK(voided.find("Pressed for a friend") != std::string::npos);
	CHECK(voided.find("3:00 pm, door terminal") != std::string::npos);
	const auto tuesday = html_of(*widget, "day-2026-11-17");
	CHECK(tuesday.find("No visits") != std::string::npos);

	// Totals for the range: Tuesday's only entry was set aside, so it is not
	// a day attended.
	CHECK(text_of(*widget, "record-hours") == "3 h 25 min");
	CHECK(text_of(*widget, "record-days") == "2");
	CHECK(text_of(*widget, "record-unknown") == "1");

	// Newest day first.
	const auto html = render(*widget);
	CHECK(html.find(R"(id="day-2026-11-18")") < html.find(R"(id="day-2026-11-16")"));
	CHECK(render(*widget).find("Sam Student") != std::string::npos);
	// "season" is not a word a person reads here.
	CHECK(text_of(*widget, "attendance-range-label") ==
	      "Showing the 2026–27 school year, August 1, 2026 to July 31, 2027.");
	CHECK(html.find("season") == std::string::npos);
}

TEST_CASE("a record follows the reader's date order and clock", "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	f.fixture.formats = display::date_format{.order = display::date_order::day_first, .clock_24h = true};
	auto widget       = f.open_sam();

	const auto monday = html_of(*widget, "day-2026-11-16");
	CHECK(monday.find("Monday 16 November 2026") != std::string::npos);
	CHECK(monday.find("15:00 to 18:25") != std::string::npos);
	// The calendar's labels too.
	CHECK(render(*widget).find("Monday 16 November 2026: 3 h 25 min") != std::string::npos);
	CHECK(monday.find("Signed in 15:00, door terminal") != std::string::npos);
	CHECK(text_of(*widget, "attendance-range-label") ==
	      "Showing the 2026–27 school year, 1 August 2026 to 31 July 2027.");
}

TEST_CASE("a record leads with three figures and the calendar, its day list and corrections collapsed",
          "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	f.grant(f.coach);
	f.sign_in(f.coach, auth::role::coach);
	auto       widget = f.open_sam();
	const auto html   = render(*widget);

	// The order the spec gives: name, All students, the range, the figures,
	// the calendar, Show each day, Add a missing day, the corrections.
	const auto at = [&html](const std::string& what) {
		const auto found = html.find(what);
		INFO(what);
		CHECK(found != std::string::npos);
		return found;
	};
	const auto name     = at("Sam Student");
	const auto back     = at(R"(id="record-back")");
	const auto range    = at(R"(id="attendance-range-label")");
	const auto figures  = at(R"(id="record-totals")");
	const auto calendar = at(R"(id="record-calendar")");
	const auto list     = at(R"(id="record-day-list")");
	const auto add      = at(R"(id="add-missing-day")");
	const auto log      = at(R"(id="correction-log")");
	CHECK(name < back);
	CHECK(back < range);
	CHECK(range < figures);
	CHECK(figures < calendar);
	CHECK(calendar < list);
	CHECK(list < add);
	CHECK(add < log);

	// Three figures, each its label and its value.
	const auto totals = html_of(*widget, "record-totals");
	for(const char* label: {"Total hours", "Days attended", "Days with unknown hours"})
	{
		CHECK(totals.find(label) != std::string::npos);
	}
	CHECK(text_of(*widget, "record-hours") == "3 h 25 min");

	// The calendar links the days in the list, opening it at that day.
	// (The test environment has no deployment path, so Wt leaves the href
	// relative to it; the server's starts "/attendance/".)
	CHECK(html.find("attendance/student/" + std::to_string(f.sam) + R"(/days#day-2026-11-16")") !=
	      std::string::npos);
	CHECK(html.find("Calendar of the 2026–27 school year, August 1, 2026 to July 31, 2027: 2 days attended, 1 with "
	                "unknown hours.") != std::string::npos);

	// "Show each day (3)": a real disclosure, closed.
	const auto days = details_of(*widget, "record-day-list");
	CHECK(days.rfind("<details", 0) == 0);
	CHECK(days.find("<summary") != std::string::npos);
	CHECK(days.find("Show each day (3)") != std::string::npos);
	CHECK(days.substr(0, days.find('>')).find("open") == std::string::npos);

	// The corrections, collapsed too, with their count.
	const auto corrections = details_of(*widget, "correction-log");
	CHECK(corrections.rfind("<details", 0) == 0);
	CHECK(corrections.find("Corrections to this record (1)") != std::string::npos);
	CHECK(corrections.substr(0, corrections.find('>')).find("open") == std::string::npos);

	// Its table is five columns, wider than a 390 px phone whatever the
	// names: it scrolls sideways inside its own box, which a keyboard can
	// reach and a screen reader names, so the page never does. (A <table>'s
	// own overflow-x does nothing.)
	const auto scroll_at = corrections.find(R"(class="scroll-region record-log-scroll")");
	REQUIRE(scroll_at != std::string::npos);
	const auto scroll_tag = corrections.substr(corrections.rfind('<', scroll_at),
	                                           corrections.find('>', scroll_at) - corrections.rfind('<', scroll_at));
	CHECK(scroll_tag.find(R"(tabindex="0")") != std::string::npos);
	CHECK(scroll_tag.find(R"(role="region")") != std::string::npos);
	// Named by the table's own caption, which a sighted reader sees too.
	const auto label_at = scroll_tag.find(R"(aria-labelledby=")");
	REQUIRE(label_at != std::string::npos);
	const auto label_id = scroll_tag.substr(label_at + 17, scroll_tag.find('"', label_at + 17) - (label_at + 17));
	REQUIRE_FALSE(label_id.empty());
	const auto caption_at = corrections.find("<caption", scroll_at);
	REQUIRE(caption_at != std::string::npos);
	const auto caption_tag = corrections.substr(caption_at, corrections.find('>', caption_at) - caption_at);
	CHECK(caption_tag.find(R"(id=")" + label_id + '"') != std::string::npos);
	CHECK(corrections.find("<table", scroll_at) != std::string::npos);
}

TEST_CASE("the /days form of a record opens its day list", "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	auto widget = f.open("/attendance/student/" + std::to_string(f.sam) + "/days");
	REQUIRE(widget != nullptr);
	const auto days = details_of(*widget, "record-day-list");
	CHECK(days.substr(0, days.find('>')).find("open") != std::string::npos);
}

TEST_CASE("a day still open today says so, and its square is here now", "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.press(f.sam, local(2026y / November / 26, 9h, 5min));
	auto widget = f.open_sam();
	CHECK(html_of(*widget, "day-2026-11-26").find("Signed in 9:05 am, still signed in") != std::string::npos);
	CHECK(text_of(*widget, "day-hours-2026-11-26") == "Here now");
	CHECK(render(*widget).find("Thursday, November 26, 2026: here now") != std::string::npos);
}

TEST_CASE("a second press within a minute is listed as pressed again, not counted", "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.press(f.sam, local(2026y / November / 16, 17h, 57min));
	const auto again = f.press(f.sam, local(2026y / November / 16, 17h, 57min) + 20s);
	f.press(f.sam, local(2026y / November / 16, 19h, 59min));
	auto widget = f.open_sam();

	CHECK(html_of(*widget, "entry-" + std::to_string(again)).find("Pressed again 5:57 pm (not counted)") !=
	      std::string::npos);
	const auto monday = html_of(*widget, "day-2026-11-16");
	CHECK(monday.find("Signed in 5:57 pm, door terminal") != std::string::npos);
	CHECK(monday.find("Signed out 7:59 pm, door terminal") != std::string::npos);
}

TEST_CASE("a student opening their own record sees it, with no correction controls and no log",
          "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	f.sign_in(f.sam, auth::role::student);
	auto widget = f.open_sam();

	CHECK(text_of(*widget, "record-hours") == "3 h 25 min");
	CHECK_FALSE(has(*widget, "correct-2026-11-18"));
	CHECK_FALSE(has(*widget, "add-missing-day"));
	CHECK_FALSE(has(*widget, "correct-dialog"));
	CHECK(details_of(*widget, "correction-log").empty());
	CHECK(render(*widget).find("Your attendance") != std::string::npos);
}

TEST_CASE("a record for an account that does not exist is nothing, which routing makes a 404",
          "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	CHECK(f.open("/attendance/student/999") == nullptr);
	CHECK(f.open("/attendance") == nullptr);
}

TEST_CASE("a coach without edit_attendance sees no correction controls", "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	auto widget = f.open_sam();

	CHECK(has(*widget, "day-2026-11-18"));
	CHECK_FALSE(has(*widget, "correct-2026-11-18"));
	CHECK_FALSE(has(*widget, "add-missing-day"));
	CHECK_FALSE(has(*widget, "correct-dialog"));
	CHECK(details_of(*widget, "correction-log").empty());
	CHECK(render(*widget).find("Correct this day") == std::string::npos);

	// With the grant, they appear: one "Correct this day" per day, described
	// by that day's heading, and one popup for them all.
	f.grant(f.coach);
	f.sign_in(f.coach, auth::role::coach);
	auto granted = f.open_sam();
	for(const auto* iso: {"2026-11-16", "2026-11-17", "2026-11-18"})
	{
		INFO(iso);
		const auto button = html_of(*granted, std::string{"correct-"} + iso);
		CHECK(button.find("Correct this day") != std::string::npos);
		CHECK(button.find(std::string{R"(aria-describedby="day-)"} + iso + R"(-heading")") != std::string::npos);
		CHECK(html_of(*granted, std::string{"day-"} + iso + "-heading").find("November") != std::string::npos);
	}
	CHECK(has(*granted, "add-missing-day"));
	CHECK(has(*granted, "correct-dialog"));
	CHECK_FALSE(details_of(*granted, "correction-log").empty());
	// The inline forms are gone.
	CHECK_FALSE(has(*granted, "add-2026-11-18"));
	CHECK_FALSE(has(*granted, "add-other"));
	CHECK(render(*granted).find("record-set-aside-form") == std::string::npos);
}

TEST_CASE("without JavaScript, Correct this day and Add a missing day are links to the day page",
          "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication app{environment};
	record_fixture   f;
	f.seed();
	f.grant(f.coach);
	f.sign_in(f.coach, auth::role::coach);
	auto       widget = f.open_sam();
	const auto sam    = std::to_string(f.sam);
	const auto day    = html_of(*widget, "correct-2026-11-18");
	CHECK(day.find("<a") != std::string::npos);
	CHECK(day.find("attendance/student/" + sam + "/day/2026-11-18") != std::string::npos);
	CHECK(day.find("Correct this day") != std::string::npos);
	const auto other = html_of(*widget, "add-missing-day");
	CHECK(other.find("<a") != std::string::npos);
	// The day page with no day, which asks for one.
	CHECK(other.find("attendance/student/" + sam + "/day") != std::string::npos);
	CHECK(other.find("attendance/student/" + sam + "/day/") == std::string::npos);
}

TEST_CASE("with no time zone configured, the record says to set NORTHTOWN_TIMEZONE", "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	const zone_unset_in_scope unset;
	auto                      widget = f.open_sam();
	CHECK(text_of(*widget, "attendance-no-zone").find("NORTHTOWN_TIMEZONE") != std::string::npos);
	CHECK_FALSE(has(*widget, "day-2026-11-16"));
}

TEST_CASE("an adult with no attendance has no record, which routing makes a 404; a former student keeps theirs",
          "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.grant(f.coach);
	f.sign_in(f.coach, auth::role::coach);
	const auto parent =
	  f.fixture.users.create_user("pat", "Pat Parent", auth::role::parent, auth::actor::user(f.root))->user_id;

	for(const auto who: {f.root, f.coach, parent})
	{
		INFO("account " << who);
		CHECK(f.open("/attendance/student/" + std::to_string(who)) == nullptr);
	}

	// A student with no entries yet still has a record (it is where the first
	// correction is added), and one who has since become a mentor keeps it.
	CHECK(f.open("/attendance/student/" + std::to_string(f.ria)) != nullptr);
	f.seed();
	REQUIRE(f.fixture.users.change_role(f.sam, auth::role::mentor, auth::actor::user(f.root)) ==
	        auth::admin_error::none);
	CHECK(f.open("/attendance/student/" + std::to_string(f.sam)) != nullptr);
}

TEST_CASE("a record whose only days are forgotten sign-outs says its hours are not known, never 0 min",
          "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.press(f.sam, local(2026y / November / 18, 15h));
	auto widget = f.open_sam();
	CHECK(text_of(*widget, "record-hours") == "None known");
	CHECK(text_of(*widget, "record-unknown") == "1");
}

// ── The forgotten sign-out notice (attendance spec §6) ─────────────────────

namespace
{
	std::vector<std::chrono::year_month_day> unseen(record_fixture& f)
	{
		return f.store.unseen_forgotten_days(f.sam, f.now, chicago());
	}
} // namespace

TEST_CASE("a student viewing their own record marks every forgotten day it shows seen, then refreshes the bell",
          "[student_record_view][notice]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	f.press(f.sam, local(2026y / November / 10, 15h));
	REQUIRE(unseen(f) == std::vector<year_month_day>{2026y / November / 18, 2026y / November / 10});

	SECTION("the whole school year: both")
	{
		// The rows are written before the bell is asked to refresh, so the
		// refreshed bell no longer shows them.
		std::vector<year_month_day> at_refresh{2026y / January / 1};
		f.fixture.on_notification_refresh = [&] { at_refresh = unseen(f); };
		f.sign_in(f.sam, auth::role::student);
		auto widget = f.open_sam();
		CHECK(unseen(f).empty());
		CHECK(f.fixture.notification_refreshes == 1);
		CHECK(at_refresh.empty());

		// Nothing new to mark: no second refresh.
		auto again = f.open_sam();
		CHECK(f.fixture.notification_refreshes == 1);
	}

	SECTION("a range that leaves a day out leaves that day's notice")
	{
		f.sign_in(f.sam, auth::role::student);
		auto widget = f.open("/attendance/student/" + std::to_string(f.sam) + "/range/2026-11-15/2026-11-20");
		REQUIRE(widget != nullptr);
		CHECK(unseen(f) == std::vector<year_month_day>{2026y / November / 10});
	}

	SECTION("a coach viewing it marks nothing")
	{
		auto widget = f.open_sam();
		CHECK(unseen(f).size() == 2);
		CHECK(f.fixture.notification_refreshes == 0);
	}
}

TEST_CASE(
  "a forgotten sign-out yesterday gives one Attendance notice with the exact sentence and a link to that day",
  "[student_record_view][notice]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	// Wednesday 25 November: in at 15:00 and never out. Today, the 26th: in
	// at 9:00 and still here, which is no notice.
	f.press(f.sam, local(2026y / November / 25, 15h));
	f.press(f.sam, local(2026y / November / 26, 9h));
	f.sign_in(f.sam, auth::role::student);

	const auto notices = attendance::bell_notices(f.store, f.fixture.session, f.sam, f.now, display::date_format{});
	REQUIRE(notices.size() == 1);
	CHECK(notices[0].date_iso == "2026-11-25");
	CHECK(notices[0].sentence ==
	      "You didn't sign out on Wednesday, November 25. Ask a coach to add your departure time.");
	// The reader's order, and year first drops its year to month first.
	CHECK(attendance::bell_notices(f.store, f.fixture.session, f.sam, f.now,
	                               display::date_format{.order = display::date_order::day_first})[0]
	        .sentence == "You didn't sign out on Wednesday 25 November. Ask a coach to add your departure time.");
	CHECK(attendance::forgotten_sign_out_sentence(2026y / November / 25,
	                                              display::date_format{.order = display::date_order::year_first}) ==
	      "You didn't sign out on Wednesday, November 25. Ask a coach to add your departure time.");
	// To the record with its day list open: the server never sees a
	// #fragment, so the path is what opens it.
	CHECK(notices[0].href == attendance::record_days_path(f.sam) + "#day-2026-11-25");
	CHECK(notices[0].href == "/attendance/student/" + std::to_string(f.sam) + "/days#day-2026-11-25");

	SECTION("viewing the day clears it")
	{
		auto widget = f.open_sam();
		CHECK(attendance::bell_notices(f.store, f.fixture.session, f.sam, f.now, {}).empty());
	}

	SECTION("a correction supplying the departure clears it")
	{
		f.grant(f.coach);
		REQUIRE(f.store.add_correction(f.coach, f.sam, local(2026y / November / 25, 18h), "Left with a parent") > 0);
		CHECK(attendance::bell_notices(f.store, f.fixture.session, f.sam, f.now, {}).empty());
	}
}

TEST_CASE("only the student whose record it is gets Attendance notices, and none without a time zone",
          "[student_record_view][notice]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.press(f.sam, local(2026y / November / 25, 15h));

	SECTION("a coach's bell, an admin's and a mentor's: none")
	{
		for(const auto role: {auth::role::coach, auth::role::admin, auth::role::mentor})
		{
			// Their own id, and the student's: neither gives a notice.
			f.sign_in(f.coach, role);
			CHECK(attendance::bell_notices(f.store, f.fixture.session, f.coach, f.now, {}).empty());
			f.fixture.session.user_id = f.sam;
			CHECK(attendance::bell_notices(f.store, f.fixture.session, f.sam, f.now, {}).empty());
		}
	}

	SECTION("a session that is no longer the bell's owner: none")
	{
		f.sign_in(f.ria, auth::role::student);
		CHECK(attendance::bell_notices(f.store, f.fixture.session, f.sam, f.now, {}).empty());
		f.fixture.session.logged_in = false;
		f.fixture.session.user_id   = f.sam;
		CHECK(attendance::bell_notices(f.store, f.fixture.session, f.sam, f.now, {}).empty());
	}

	SECTION("no time zone configured: none, and nothing thrown")
	{
		f.sign_in(f.sam, auth::role::student);
		REQUIRE(attendance::bell_notices(f.store, f.fixture.session, f.sam, f.now, {}).size() == 1);
		const zone_unset_in_scope unset;
		CHECK(attendance::bell_notices(f.store, f.fixture.session, f.sam, f.now, {}).empty());
	}
}

namespace
{
	// Two schedules Sam is assigned to: "Alpha" meets Mon 16 Nov 3–6 pm (Sam
	// was there 3:00–6:25) and Fri 27 Nov; "Beta" meets Wed 18 Nov 3–6 pm
	// (Sam signed in at 3:00 and never out).
	struct two_schedules
	{
		long long alpha{0};
		long long beta{0};
		long long alpha_monday{0};
		long long alpha_friday{0};
		long long beta_wednesday{0};

		explicit two_schedules(record_fixture& f)
		{
			attendance::schedule_db db{f.store, attendance::people_from(f.fixture.users)};
			// Created in reverse name order: the cards follow the names.
			beta          = *db.create("Beta", "80");
			alpha         = *db.create("Alpha", "75");
			const auto at = [](year_month_day day) {
				return attendance::meeting{.id = 0, .day = day, .start = 15h, .end = 18h};
			};
			alpha_monday   = *db.add_meeting(alpha, at(2026y / November / 16));
			alpha_friday   = *db.add_meeting(alpha, at(2026y / November / 27));
			beta_wednesday = *db.add_meeting(beta, at(2026y / November / 18));
			REQUIRE(db.assign(alpha, {f.sam}, 2026y / November / 1));
			REQUIRE(db.assign(beta, {f.sam}, 2026y / November / 1));
		}
	};

	std::size_t at_in(const std::string& html, const std::string& what)
	{
		const auto found = html.find(what);
		INFO(what);
		CHECK(found != std::string::npos);
		return found;
	}
} // namespace

TEST_CASE("a coach's record shows a card per schedule, below what was there", "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	const two_schedules s{f};
	const auto          alpha = "lettering-" + std::to_string(s.alpha);
	const auto          beta  = "lettering-" + std::to_string(s.beta);

	SECTION("an editor: after the correction log, with Correct…")
	{
		f.grant(f.coach);
		f.sign_in(f.coach, auth::role::coach);
		auto       widget = f.open_sam();
		const auto html   = render(*widget);
		const auto log    = at_in(html, R"(id="correction-log")");
		const auto a      = at_in(html, "id=\"" + alpha + "\"");
		const auto b      = at_in(html, "id=\"" + beta + "\"");
		CHECK(log < a);
		CHECK(a < b);
		CHECK(text_of(*widget, alpha + "-heading") == "Lettering: Alpha");
		CHECK(text_of(*widget, beta + "-heading") == "Lettering: Beta");
		CHECK(has(*widget, alpha + "-correct-" + std::to_string(s.alpha_monday)));
		CHECK(has(*widget, beta + "-correct-" + std::to_string(s.beta_wednesday)));
		// A meeting to come has none.
		CHECK_FALSE(has(*widget, alpha + "-correct-" + std::to_string(s.alpha_friday)));
		// Beta's day was never signed out of: 0 credited, marked.
		CHECK(html_of(*widget, beta).find("0 min · 0% · Needs a sign-out") != std::string::npos);
	}

	SECTION("a coach without edit_attendance: after the day list, with no Correct…")
	{
		auto       widget = f.open_sam();
		const auto html   = render(*widget);
		const auto days   = at_in(html, R"(id="record-day-list")");
		const auto a      = at_in(html, "id=\"" + alpha + "\"");
		const auto b      = at_in(html, "id=\"" + beta + "\"");
		CHECK(days < a);
		CHECK(a < b);
		CHECK(html.find("-correct-") == std::string::npos);
	}
}

TEST_CASE("Correct… opens that day's correction", "[student_record_view]")
{
	SECTION("with scripts, the record's popup on that day")
	{
		Wt::Test::WTestEnvironment environment;
		Wt::WApplication           app{environment};
		record_fixture             f;
		f.seed();
		const two_schedules s{f};
		f.grant(f.coach);
		f.sign_in(f.coach, auth::role::coach);
		auto widget = f.open_sam();
		click(*widget, "lettering-" + std::to_string(s.alpha) + "-correct-" + std::to_string(s.alpha_monday));
		auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "correct-dialog");
		REQUIRE(dialog != nullptr);
		CHECK(dialog->is_open());
		CHECK(dialog->title() == "Correct Monday, November 16, 2026");
	}

	SECTION("without scripts, a link to the day's page")
	{
		Wt::Test::WTestEnvironment environment;
		environment.setAjax(false);
		Wt::WApplication app{environment};
		record_fixture   f;
		f.seed();
		const two_schedules s{f};
		f.grant(f.coach);
		f.sign_in(f.coach, auth::role::coach);
		auto       widget = f.open_sam();
		const auto link =
		  html_of(*widget, "lettering-" + std::to_string(s.alpha) + "-correct-" + std::to_string(s.alpha_monday));
		CHECK(link.find("<a") != std::string::npos);
		CHECK(link.find("attendance/student/" + std::to_string(f.sam) + "/day/2026-11-16") != std::string::npos);
	}
}

TEST_CASE("Correct… on a window's row opens the correction for the window's day", "[student_record_view]")
{
	// A window on Alpha on Thu 19 November, a day with no meeting of either
	// schedule, 10:00–11:00 am: Sam was there 10:00–11:00, so it earns an
	// hour and is listed.
	const auto add_window = [](record_fixture& f, const two_schedules& s) {
		f.press(f.sam, local(2026y / November / 19, 10h));
		f.press(f.sam, local(2026y / November / 19, 11h));
		attendance::schedule_db db{f.store, attendance::people_from(f.fixture.users)};
		const auto              id = db.add_extra_credit(
      s.alpha, attendance::extra_credit{.day = 2026y / November / 19, .start = 10h, .end = 11h});
		REQUIRE(id.has_value());
		return "lettering-" + std::to_string(s.alpha) + "-correct-extra-" + std::to_string(*id);
	};

	SECTION("with scripts, the record's popup on that day")
	{
		Wt::Test::WTestEnvironment environment;
		Wt::WApplication           app{environment};
		record_fixture             f;
		f.seed();
		const two_schedules s{f};
		const auto          correct = add_window(f, s);
		f.grant(f.coach);
		f.sign_in(f.coach, auth::role::coach);
		auto widget = f.open_sam();
		REQUIRE(has(*widget, correct));
		click(*widget, correct);
		auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "correct-dialog");
		REQUIRE(dialog != nullptr);
		CHECK(dialog->is_open());
		CHECK(dialog->title() == "Correct Thursday, November 19, 2026");
	}

	SECTION("without scripts, a link to the day's page")
	{
		Wt::Test::WTestEnvironment environment;
		environment.setAjax(false);
		Wt::WApplication app{environment};
		record_fixture   f;
		f.seed();
		const two_schedules s{f};
		const auto          correct = add_window(f, s);
		f.grant(f.coach);
		f.sign_in(f.coach, auth::role::coach);
		auto       widget = f.open_sam();
		const auto link   = html_of(*widget, correct);
		CHECK(link.find("<a") != std::string::npos);
		CHECK(link.find("attendance/student/" + std::to_string(f.sam) + "/day/2026-11-19") != std::string::npos);
	}
}

TEST_CASE("a coach's record without an assignment draws no card", "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	f.grant(f.coach);
	f.sign_in(f.coach, auth::role::coach);
	attendance::schedule_db db{f.store, attendance::people_from(f.fixture.users)};
	const auto              unassigned = *db.create("Alpha", "80");
	(void)*db.add_meeting(unassigned,
	                      attendance::meeting{.id = 0, .day = 2026y / November / 16, .start = 15h, .end = 18h});
	auto widget = f.open_sam();
	CHECK(render(*widget).find("lettering-card") == std::string::npos);
	CHECK_FALSE(has(*widget, "lettering-" + std::to_string(unassigned)));
}

namespace
{
	// The `<details …>` tag of the disclosure with this id, from the first
	// "<details" after its id up to the tag's end.
	std::string details_tag(const std::string& html, const std::string& id)
	{
		const auto at = html.find("id=\"" + id + "\"");
		REQUIRE(at != std::string::npos);
		const auto start = html.find("<details", at);
		REQUIRE(start != std::string::npos);
		return html.substr(start, html.find('>', start) - start);
	}
} // namespace

TEST_CASE("a student's own record folds their progress under Lettering requirements",
          "[student_record_view][lettering]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	const two_schedules s{f};
	f.sign_in(f.sam, auth::role::student);
	auto       widget = f.open_sam();
	const auto html   = render(*widget);
	const auto fold   = at_in(html, R"(id="lettering")");

	CHECK(details_tag(html, "lettering").find("open") == std::string::npos);
	CHECK(html.find("Lettering requirements", fold) != std::string::npos);
	CHECK(html.find("Time after a sign-in that was never signed out counts as 0 until a coach fixes it. Ask a "
	                "coach if one is wrong.") != std::string::npos);
	CHECK(has(*widget, "lettering-note"));
	CHECK(html.find("id=\"lettering-" + std::to_string(s.alpha) + "\"", fold) != std::string::npos);
	CHECK(html.find("id=\"lettering-" + std::to_string(s.beta) + "\"", fold) != std::string::npos);
	CHECK(html.find("lettering-standing") == std::string::npos);
	CHECK(html.find("-correct-") == std::string::npos);
	CHECK(html.substr(0, fold).find('%') == std::string::npos);
}

TEST_CASE("the student's Lettering requirements is closed on every render", "[student_record_view][lettering]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	const two_schedules s{f};
	f.sign_in(f.sam, auth::role::student);
	auto days = f.open("/attendance/student/" + std::to_string(f.sam) + "/days");
	REQUIRE(days != nullptr);
	CHECK(details_tag(render(*days), "lettering").find("open") == std::string::npos);
	// The second render, after the first one's mark_seen.
	auto again = f.open("/attendance/student/" + std::to_string(f.sam) + "/days");
	REQUIRE(again != nullptr);
	CHECK(details_tag(render(*again), "lettering").find("open") == std::string::npos);
}

TEST_CASE("with no time zone, the student's own record says so and folds no lettering",
          "[student_record_view][lettering]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	const two_schedules s{f};
	f.sign_in(f.sam, auth::role::student);
	const zone_unset_in_scope unset;
	auto                      widget = f.open_sam();
	REQUIRE(widget != nullptr);
	CHECK(text_of(*widget, "attendance-no-zone").find("NORTHTOWN_TIMEZONE") != std::string::npos);
	const auto html = render(*widget);
	CHECK(html.find("id=\"lettering\"") == std::string::npos);
	CHECK(html.find("Lettering requirements") == std::string::npos);
	CHECK(html.find("id=\"lettering-" + std::to_string(s.alpha) + "\"") == std::string::npos);
}

TEST_CASE("a student with no assignment sees no Lettering requirements", "[student_record_view][lettering]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	attendance::schedule_db db{f.store, attendance::people_from(f.fixture.users)};
	const auto              unassigned = *db.create("Alpha", "80");
	(void)*db.add_meeting(unassigned,
	                      attendance::meeting{.id = 0, .day = 2026y / November / 16, .start = 15h, .end = 18h});
	f.sign_in(f.sam, auth::role::student);
	auto       widget = f.open_sam();
	const auto html   = render(*widget);
	CHECK(html.find("id=\"lettering\"") == std::string::npos);
	CHECK(html.find("Lettering requirements") == std::string::npos);
}

TEST_CASE("a coach opening the same record sees the coach's card, not the fold",
          "[student_record_view][lettering]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	const two_schedules s{f};
	f.sign_in(f.coach, auth::role::coach);
	auto       widget = f.open_sam();
	const auto html   = render(*widget);
	CHECK(html.find("Lettering requirements") == std::string::npos);
	CHECK(html.find("id=\"lettering\"") == std::string::npos);
	CHECK(has(*widget, "lettering-" + std::to_string(s.alpha)));
}
