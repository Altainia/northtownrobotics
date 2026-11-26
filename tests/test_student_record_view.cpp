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
#include "attendance/attendance_db.hpp"
#include "attendance/attendance_routes.hpp"
#include "attendance/student_record_view.hpp"
#include "attendance/team_clock.hpp"
#include "auth/capability.hpp"
#include "auth/role.hpp"
#include "display/date_format.hpp"

// /attendance/student/<id> (attendance/student_record_view.cpp): one student's
// days, totals, set-aside entries, and the corrections a holder of
// edit_attendance can make — refused at the press, not just hidden, for anyone
// who does not hold it at that moment (Review Focus 4).
namespace
{
	using namespace std::chrono;
	using namespace std::chrono_literals;

	const time_zone* chicago() { return locate_zone("America/Chicago"); }

	sys_seconds local(year_month_day day, hours h, minutes m = 0min)
	{
		return chicago()->to_sys(local_days{day} + h + m);
	}

	long long count_rows(const std::filesystem::path& path, const std::string& sql)
	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{raw};
		return raw.query<long long>(sql).resultValue();
	}

	struct record_fixture
	{
		editor_fixture            fixture{"student-record"};
		attendance::attendance_db store{fixture.db_path.string()};
		sys_seconds               now{local(2026y / November / 26, 12h)};
		long long                 root{0};
		long long                 coach{0};
		long long                 sam{0};
		long long                 ria{0};
		long long                 set_aside{0};

		record_fixture()
		{
			attendance::set_team_zone_name("America/Chicago");
			store.set_people(attendance::people_from(fixture.users));
			store.set_editors(attendance::editors_from(fixture.users));
			store.set_clock([this] { return now; });
			root  = fixture.users.create_user("root", "Root", auth::role::admin, 0)->user_id;
			coach = fixture.users.create_user("cora", "Cora Coach", auth::role::coach, root)->user_id;
			sam   = fixture.users.create_user("sam", "Sam Student", auth::role::student, root)->user_id;
			ria   = fixture.users.create_user("ria", "Ria", auth::role::student, root)->user_id;
			sign_in(coach, auth::role::coach);
		}

		void sign_in(long long id, auth::role role)
		{
			fixture.session = auth::session_data{.logged_in    = true,
			                                     .user_id      = id,
			                                     .username     = "someone",
			                                     .display_name = "Someone",
			                                     .user_role    = role,
			                                     .capabilities = auth::capabilities_for(role)};
			if(fixture.users.is_attendance_editor(id))
			{
				fixture.session.capabilities |= auth::to_set(auth::capability::edit_attendance);
			}
		}

		void grant(long long who, bool granted = true)
		{
			REQUIRE(fixture.users.set_attendance_editor(root, who, granted));
		}

		long long press(long long who, sys_seconds at)
		{
			static int serial = 0;
			const auto n      = std::to_string(++serial);
			return store
			  .add_entry(attendance::new_entry{.user_id         = who,
			                                   .occurred_at     = at,
			                                   .received_at     = at + 1s,
			                                   .terminal_id     = 1,
			                                   .client_entry_id = "00000000-0000-4000-8000-" +
			                                                      std::string(12 - n.size(), '0') + n,
			                                   .source = attendance::entry_source::terminal})
			  .id;
		}

		// Sam: Mon 16 Nov 15:00–18:25; Tue 17 Nov an entry set aside; Wed 18
		// Nov 15:00 and no departure.
		void seed()
		{
			press(sam, local(2026y / November / 16, 15h));
			press(sam, local(2026y / November / 16, 18h, 25min));
			set_aside = press(sam, local(2026y / November / 17, 15h));
			press(sam, local(2026y / November / 18, 15h));
			grant(root);
			REQUIRE(store.void_entry(root, set_aside, "Pressed for a friend"));
			grant(root, false);
		}

		std::unique_ptr<Wt::WWidget> open(const std::string& path)
		{
			auto ctx       = fixture.context();
			ctx.attendance = &store;
			return attendance::make_student_record_view(ctx, attendance::parse_route(path), [this] { return now; });
		}

		std::unique_ptr<Wt::WWidget> open_sam()
		{
			auto widget = open("/attendance/student/" + std::to_string(sam));
			REQUIRE(widget != nullptr);
			return widget;
		}

		long long entries() const { return count_rows(fixture.db_path, "select count(*) from attendance_entry"); }
		long long voids() const { return count_rows(fixture.db_path, "select count(*) from attendance_void"); }
		long long logs() const
		{
			return count_rows(fixture.db_path, "select count(*) from attendance_correction_log");
		}
	};

	std::string html_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const found = find_by_id<Wt::WWidget>(root, id);
		REQUIRE(found != nullptr);
		return render(*found);
	}

	bool has(Wt::WWidget& root, const std::string& id) { return find_by_id<Wt::WWidget>(root, id) != nullptr; }

	// A disclosure's markup, from its <details> (ui::add_disclosure puts the
	// id on the element around it). Empty when there is none.
	std::string details_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const found = find_by_id<Wt::WWidget>(root, id);
		if(found == nullptr)
		{
			return {};
		}
		const auto html  = render(*found);
		const auto start = html.find("<details");
		REQUIRE(start != std::string::npos);
		return html.substr(start);
	}

	// set_team_zone_name is process-wide: unsets it for one scope and puts
	// America/Chicago back however the scope ends, a failed REQUIRE or a
	// throw included, so a failure here cannot leak into later cases.
	struct zone_unset_in_scope
	{
		zone_unset_in_scope() { attendance::set_team_zone_name(""); }
		~zone_unset_in_scope() { attendance::set_team_zone_name("America/Chicago"); }
		zone_unset_in_scope(const zone_unset_in_scope&)            = delete;
		zone_unset_in_scope& operator=(const zone_unset_in_scope&) = delete;
	};
} // namespace

TEST_CASE("a student's record shows visits, forgot to sign out with unknown hours, and voided entries struck through "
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
	auto widget = f.open_sam();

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
	const auto add      = at(R"(id="add-other")");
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
	CHECK(html.find("attendance/student/" + std::to_string(f.sam) + R"(/days#day-2026-11-16")") != std::string::npos);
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
	CHECK_FALSE(has(*widget, "add-2026-11-18"));
	CHECK_FALSE(has(*widget, "add-other"));
	CHECK_FALSE(has(*widget, "void-" + std::to_string(f.set_aside + 1)));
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
	CHECK_FALSE(has(*widget, "add-2026-11-18"));
	CHECK_FALSE(has(*widget, "add-other"));
	CHECK(details_of(*widget, "correction-log").empty());
	CHECK(render(*widget).find("Set aside</button>") == std::string::npos);

	// With the grant, they appear.
	f.grant(f.coach);
	f.sign_in(f.coach, auth::role::coach);
	auto granted = f.open_sam();
	CHECK(has(*granted, "add-2026-11-18"));
	CHECK(has(*granted, "add-other"));
	CHECK_FALSE(details_of(*granted, "correction-log").empty());
}

TEST_CASE("a correction pressed by a coach who no longer holds edit_attendance is refused, and nothing is written",
          "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	f.grant(f.coach);
	f.sign_in(f.coach, auth::role::coach);
	auto widget = f.open_sam();
	// The page was drawn with the controls; the grant goes while it is open.
	f.grant(f.coach, false);

	const auto before_entries = f.entries();
	const auto before_voids   = f.voids();
	const auto before_logs    = f.logs();

	type_into(*widget, "add-2026-11-18-time", "18:30");
	click(*widget, "add-2026-11-18");
	CHECK(text_of(*widget, "record-summary").find("no longer permitted") != std::string::npos);

	// Drawn as if the grant were still held: a session that has not yet
	// noticed, or a request built by hand.
	f.fixture.session.capabilities |= auth::to_set(auth::capability::edit_attendance);
	auto stale = f.open_sam();
	const auto entry = std::to_string(f.set_aside - 1);
	type_into(*stale, "void-reason-" + entry, "Pressed twice");
	click(*stale, "void-" + entry);
	CHECK(text_of(*stale, "record-summary").find("no longer permitted") != std::string::npos);

	CHECK(f.entries() == before_entries);
	CHECK(f.voids() == before_voids);
	CHECK(f.logs() == before_logs);
}

TEST_CASE("Add an entry outside the day is refused; Set aside without a reason is refused; both log",
          "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	f.grant(f.coach);
	f.sign_in(f.coach, auth::role::coach);
	auto widget = f.open_sam();
	const auto logged = f.logs();

	// The date field is Wednesday's; changing it to Thursday is outside the
	// day this form adds to.
	type_into(*widget, "add-2026-11-18-date", "2026-11-19");
	type_into(*widget, "add-2026-11-18-time", "18:30");
	click(*widget, "add-2026-11-18");
	CHECK(text_of(*widget, "record-summary").find("not on Wednesday, November 18, 2026") != std::string::npos);
	CHECK(f.logs() == logged);

	// A time that is not one.
	type_into(*widget, "add-2026-11-18-time", "25:00");
	click(*widget, "add-2026-11-18");
	CHECK_FALSE(text_of(*widget, "add-2026-11-18-time-error").empty());
	CHECK(f.logs() == logged);

	// The departure Sam forgot.
	type_into(*widget, "add-2026-11-18-date", "2026-11-18");
	type_into(*widget, "add-2026-11-18-time", "18:30");
	type_into(*widget, "add-2026-11-18-reason", "Left with a parent");
	click(*widget, "add-2026-11-18");
	CHECK(text_of(*widget, "record-live").find("Added an entry at 6:30 pm") != std::string::npos);
	CHECK(f.logs() == logged + 1);
	const auto wednesday = html_of(*widget, "day-2026-11-18");
	CHECK(wednesday.find("Signed out 6:30 pm, added by Cora Coach") != std::string::npos);
	CHECK(wednesday.find("3 h 30 min") != std::string::npos);
	CHECK(wednesday.find("forgot to sign out") == std::string::npos);
	CHECK(text_of(*widget, "record-unknown") == "0");
	CHECK(text_of(*widget, "record-hours") == "6 h 55 min");

	// Set aside with no reason.
	const auto first = std::to_string(f.set_aside - 2);
	click(*widget, "void-" + first);
	CHECK_FALSE(text_of(*widget, "void-reason-" + first + "-error").empty());
	CHECK(f.logs() == logged + 1);

	type_into(*widget, "void-reason-" + first, "Pressed for a friend");
	click(*widget, "void-" + first);
	CHECK(text_of(*widget, "record-live").find("Set aside the 3:00 pm entry") != std::string::npos);
	CHECK(f.logs() == logged + 2);

	// Both are in the log, newest first, naming who and why.
	const auto log = details_of(*widget, "correction-log");
	CHECK(log.find("Cora Coach") != std::string::npos);
	CHECK(log.find("Left with a parent") != std::string::npos);
	CHECK(log.find("Pressed for a friend") < log.find("Left with a parent"));
	// When: the date and the time; Day: the long form; What: the 12-hour
	// clock. The fixture's clock stands at noon on 26 November.
	CHECK(log.find("November 26, 2026, 12:00 pm") != std::string::npos);
	CHECK(log.find("Wednesday, November 18, 2026") != std::string::npos);
	CHECK(log.find("Added an entry at 6:30 pm") != std::string::npos);
	CHECK(log.find("Set aside the 3:00 pm entry") != std::string::npos);

	// The fields' labels name what they are, not a format: the browser's
	// own picker shows the format.
	const auto form = render(*widget);
	CHECK(form.find(">Date<") != std::string::npos);
	CHECK(form.find(">Time<") != std::string::npos);
	CHECK(form.find("year-month-day)") == std::string::npos);
	CHECK(form.find("24-hour clock") == std::string::npos);
}

TEST_CASE("Add an entry on another day: a time that does not exist is refused, an ambiguous one takes the earlier, "
          "and the future is refused",
          "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.grant(f.coach);
	f.sign_in(f.coach, auth::role::coach);
	auto widget = f.open_sam();

	// 8 March 2026: clocks in Chicago jump from 02:00 to 03:00.
	type_into(*widget, "add-other-date", "2026-03-08");
	type_into(*widget, "add-other-time", "02:30");
	click(*widget, "add-other");
	CHECK(text_of(*widget, "add-other-time-error").find("does not exist") != std::string::npos);
	CHECK(f.entries() == 0);

	// Tomorrow has not happened yet.
	type_into(*widget, "add-other-date", "2026-11-27");
	type_into(*widget, "add-other-time", "15:00");
	click(*widget, "add-other");
	CHECK(text_of(*widget, "record-summary").find("has not happened yet") != std::string::npos);
	CHECK(f.entries() == 0);

	// 1 November 2026: 01:30 happens twice; the first is 06:30 UTC.
	type_into(*widget, "add-other-date", "2026-11-01");
	type_into(*widget, "add-other-time", "01:30");
	click(*widget, "add-other");
	CHECK(f.entries() == 1);
	const auto added = f.store.entries_for(f.sam, sys_days{2026y / November / 1}, sys_days{2026y / November / 2});
	REQUIRE(added.size() == 1);
	CHECK(added[0].at == sys_days{2026y / November / 1} + 6h + 30min);
	CHECK_FALSE(added[0].terminal);
	CHECK(has(*widget, "day-2026-11-01"));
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

TEST_CASE("a correction pressed after the coach's account was removed signs them out, and nothing is written",
          "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.seed();
	f.grant(f.coach);
	f.sign_in(f.coach, auth::role::coach);
	auto widget = f.open_sam();
	REQUIRE(f.fixture.users.remove_user(f.coach, f.root) == auth::admin_error::none);
	const auto before = f.entries();

	type_into(*widget, "add-2026-11-18-time", "18:30");
	click(*widget, "add-2026-11-18");
	CHECK(text_of(*widget, "record-summary").find("you have been signed out") != std::string::npos);
	CHECK(f.fixture.signed_out);
	CHECK_FALSE(f.fixture.session.logged_in);
	// The controls went with the session.
	CHECK_FALSE(has(*widget, "add-2026-11-18"));
	CHECK(f.entries() == before);
}

TEST_CASE("an adult with no attendance has no record, which routing makes a 404; a former student keeps theirs",
          "[student_record_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	record_fixture             f;
	f.grant(f.coach);
	f.sign_in(f.coach, auth::role::coach);
	const auto parent = f.fixture.users.create_user("pat", "Pat Parent", auth::role::parent, f.root)->user_id;

	for(const auto who: {f.root, f.coach, parent})
	{
		INFO("account " << who);
		CHECK(f.open("/attendance/student/" + std::to_string(who)) == nullptr);
	}

	// A student with no entries yet still has a record (it is where the first
	// correction is added), and one who has since become a mentor keeps it.
	CHECK(f.open("/attendance/student/" + std::to_string(f.ria)) != nullptr);
	f.seed();
	REQUIRE(f.fixture.users.change_role(f.sam, auth::role::mentor, f.root) == auth::admin_error::none);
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

TEST_CASE("a forgotten sign-out yesterday gives one Attendance notice with the exact sentence and a link to that day",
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
