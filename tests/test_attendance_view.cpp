#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <array>
#include <chrono>
#include <string>
#include <utility>

#include "admin_test_fixture.hpp"
#include "attendance/attendance_db.hpp"
#include "attendance/attendance_frame.hpp"
#include "attendance/attendance_routes.hpp"
#include "attendance/attendance_view.hpp"
#include "attendance/team_clock.hpp"
#include "auth/capability.hpp"
#include "auth/role.hpp"
#include "display/date_format.hpp"

// /attendance and /attendance/by-day (attendance/attendance_view.cpp), and the
// routing rules every /attendance path goes through (attendance_routes.hpp).
namespace
{
	using namespace std::chrono;
	using namespace std::chrono_literals;

	const time_zone* chicago()
	{
		return locate_zone("America/Chicago");
	}

	// A local wall-clock time in Chicago, as an instant.
	sys_seconds local(year_month_day day, hours h, minutes m = 0min)
	{
		return chicago()->to_sys(local_days{day} + h + m);
	}

	auth::session_data signed_in(long long id, auth::role role)
	{
		return auth::session_data{.logged_in    = true,
		                          .user_id      = id,
		                          .username     = "someone",
		                          .display_name = "Someone",
		                          .user_role    = role,
		                          .capabilities = auth::capabilities_for(role)};
	}

	struct view_fixture
	{
		editor_fixture            fixture{"attendance-view"};
		attendance::attendance_db store{fixture.db_path.string()};
		// Thursday 26 November 2026, noon in Chicago: the 2026–27 season.
		sys_seconds now{local(2026y / November / 26, 12h)};
		long long   root{0};
		long long   coach{0};
		long long   sam{0};
		long long   ria{0};
		long long   mona{0};

		view_fixture()
		{
			attendance::set_team_zone_name("America/Chicago");
			store.set_people(attendance::people_from(fixture.users));
			store.set_editors(attendance::editors_from(fixture.users));
			root  = fixture.users.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
			coach = fixture.users.create_user("cora", "Cora Coach", auth::role::coach, auth::actor::user(root))->user_id;
			sam = fixture.users.create_user("sam", "Sam Student", auth::role::student, auth::actor::user(root))->user_id;
			ria = fixture.users.create_user("ria", "ria", auth::role::student, auth::actor::user(root))->user_id;
			// A graduate, now a mentor, with entries from when they were a
			// student: still listed, by their current name.
			mona =
			  fixture.users.create_user("mona", "Mona Mentor", auth::role::mentor, auth::actor::user(root))->user_id;
			fixture.session = signed_in(coach, auth::role::coach);
			// A real sign-in behind it: the in-place sort re-checks it.
			fixture.users.create_session_token(fixture.session);
		}

		void press(long long who, sys_seconds at)
		{
			static int serial = 0;
			store.add_entry(attendance::new_entry{
			  .user_id         = who,
			  .occurred_at     = at,
			  .received_at     = at + 1s,
			  .terminal_id     = 1,
			  .client_entry_id = "00000000-0000-4000-8000-" + std::string(12 - std::to_string(++serial).size(), '0') +
			                     std::to_string(serial),
			  .source = attendance::entry_source::terminal});
		}

		// Sam: Mon 16 Nov 15:00–18:25, Tue 17 Nov 15:00–16:00, Wed 18 Nov
		// 15:00 and no departure. Ria: Mon 16 Nov 15:00–17:00, and a visit
		// last season. Mona: Tue 17 Nov 15:00–15:30.
		void seed()
		{
			press(sam, local(2026y / November / 16, 15h));
			press(sam, local(2026y / November / 16, 18h, 25min));
			press(sam, local(2026y / November / 17, 15h));
			press(sam, local(2026y / November / 17, 16h));
			press(sam, local(2026y / November / 18, 15h));
			press(ria, local(2026y / November / 16, 15h));
			press(ria, local(2026y / November / 16, 17h));
			press(ria, local(2026y / July / 30, 15h));
			press(ria, local(2026y / July / 30, 16h));
			press(mona, local(2026y / November / 17, 15h));
			press(mona, local(2026y / November / 17, 15h, 30min));
		}

		std::unique_ptr<Wt::WWidget> open(const std::string& path)
		{
			auto ctx       = fixture.context();
			ctx.attendance = &store;
			auto widget = attendance::make_attendance_view(ctx, attendance::parse_route(path), [this] { return now; });
			REQUIRE(widget != nullptr);
			return widget;
		}
	};

	std::size_t position(const std::string& html, const std::string& what)
	{
		const auto at = html.find(what);
		REQUIRE(at != std::string::npos);
		return at;
	}

	std::string href_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const anchor = find_by_id<Wt::WAnchor>(root, id);
		REQUIRE(anchor != nullptr);
		const auto& link = anchor->link();
		if(link.type() == Wt::LinkType::InternalPath)
		{
			return link.internalPath().toUTF8();
		}
		// The test environment has no deployment path, so Wt leaves an
		// internal path's href relative to it; the server's is "/".
		const auto url = link.url();
		return url.starts_with('/') ? url : "/" + url;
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

// ── Routing ──────────────────────────────────────────────────────────────

TEST_CASE("parse_route names each attendance screen by its path, and nothing else", "[attendance_routes]")
{
	using attendance::screen_kind;
	CHECK(attendance::parse_route("/attendance").kind == screen_kind::table);
	CHECK(attendance::parse_route("/attendance/by-day").kind == screen_kind::by_day);
	CHECK(attendance::parse_route("/attendance/me").kind == screen_kind::own_record);
	CHECK(attendance::parse_route("/attendance/terminals").kind == screen_kind::terminals);

	const auto record = attendance::parse_route("/attendance/student/42/range/2026-09-01/2026-09-30");
	CHECK(record.kind == screen_kind::record);
	CHECK(record.student_id == 42);
	CHECK(record.range == attendance::range_text{"2026-09-01", "2026-09-30"});

	const auto sorted = attendance::parse_route("/attendance/range/a/b/sort/hours-desc");
	CHECK(sorted.kind == screen_kind::table);
	CHECK(sorted.range == attendance::range_text{"a", "b"});
	CHECK(sorted.sort == attendance::sort_order{attendance::sort_column::hours, true});

	for(const auto* bad: {"/attendance/student/0", "/attendance/student/x", "/attendance/student/",
	                      "/attendance/nope", "/attendance/me/extra", "/attendance/sort/bogus",
	                      "/attendance/range/a", "/attendance/by-day/sort/hours", "/attendance/student/4/sort/name",
	                      "/attendance/sort/name/range/a/b", "/attendance/terminal", "/attendancex"})
	{
		INFO(bad);
		CHECK(attendance::parse_route(bad).kind == screen_kind::not_found);
	}
}

TEST_CASE("paths built for a range and a sort parse back to the same route", "[attendance_routes]")
{
	const attendance::range_text range{"2026-09-01", "2026-09-30"};
	const attendance::sort_order order{attendance::sort_column::unknown_days, true};
	const auto                   table = attendance::parse_route(attendance::table_path(range, order));
	CHECK(table.kind == attendance::screen_kind::table);
	CHECK(table.range == range);
	CHECK(table.sort == order);
	// With its slash: Wt's httpd never routes a bare /attendance to the
	// application (see table_root).
	CHECK(attendance::table_path(std::nullopt) == "/attendance/");
	CHECK(attendance::parse_route("/attendance/").kind == attendance::screen_kind::table);
	CHECK(attendance::by_day_path(range) == "/attendance/by-day/range/2026-09-01/2026-09-30");
	CHECK(attendance::record_path(7) == "/attendance/student/7");
}

TEST_CASE("Team by day's /days form opens its table, and parses back from by_day_days_path", "[attendance_routes]")
{
	using attendance::screen_kind;
	CHECK(attendance::by_day_days_path(std::nullopt) == "/attendance/by-day/days");
	const auto plain = attendance::parse_route("/attendance/by-day/days");
	CHECK(plain.kind == screen_kind::by_day);
	CHECK(plain.days_open);
	CHECK_FALSE(attendance::parse_route("/attendance/by-day").days_open);

	const attendance::range_text range{"2026-09-01", "2026-09-30"};
	CHECK(attendance::by_day_days_path(range) == "/attendance/by-day/range/2026-09-01/2026-09-30/days");
	const auto ranged = attendance::parse_route(attendance::by_day_days_path(range));
	CHECK(ranged.kind == screen_kind::by_day);
	CHECK(ranged.range == range);
	CHECK(ranged.days_open);

	// The coach table has no table to open.
	for(const auto* bad: {"/attendance/by-day/days/range/a/b", "/attendance/by-day/days/days",
	                      "/attendance/range/2026-09-01/2026-09-30/days", "/attendance/sort/name/days"})
	{
		INFO(bad);
		CHECK(attendance::parse_route(bad).kind == screen_kind::not_found);
	}
}

TEST_CASE("a record's /days form opens its day list, and parses back from record_days_path", "[attendance_routes]")
{
	using attendance::screen_kind;
	const auto days = attendance::parse_route("/attendance/student/7/days");
	CHECK(days.kind == screen_kind::record);
	CHECK(days.student_id == 7);
	CHECK(days.days_open);
	CHECK_FALSE(attendance::parse_route("/attendance/student/7").days_open);

	const attendance::range_text range{"2026-09-01", "2026-09-30"};
	CHECK(attendance::record_days_path(7) == "/attendance/student/7/days");
	CHECK(attendance::record_days_path(7, range) == "/attendance/student/7/range/2026-09-01/2026-09-30/days");
	const auto ranged = attendance::parse_route(attendance::record_days_path(7, range));
	CHECK(ranged.kind == screen_kind::record);
	CHECK(ranged.range == range);
	CHECK(ranged.days_open);
	// A trailing slash names the same screen.
	CHECK(attendance::parse_route("/attendance/student/7/days/").days_open);

	const auto own = attendance::parse_route("/attendance/me/days");
	CHECK(own.kind == screen_kind::own_record);
	CHECK(own.days_open);

	for(const auto* bad: {"/attendance/student/7/days/range/a/b", "/attendance/student/7/days/days",
	                      "/attendance/days", "/attendance/by-day/days/x", "/attendance/range/a/b/days",
	                      "/attendance/me/days/extra", "/attendance/terminals/days"})
	{
		INFO(bad);
		CHECK(attendance::parse_route(bad).kind == screen_kind::not_found);
	}

	// /attendance/me/days takes a student to their own record, open.
	using kind    = attendance::decision::kind;
	const auto to = attendance::decide(own, signed_in(5, auth::role::student));
	CHECK(to.what == kind::redirect);
	CHECK(to.redirect_to == "/attendance/student/5/days");
	// Who may see it is the record's own rule.
	CHECK(
	  attendance::decide(attendance::parse_route("/attendance/student/5/days"), signed_in(5, auth::role::student))
	    .what == kind::render);
	CHECK(
	  attendance::decide(attendance::parse_route("/attendance/student/6/days"), signed_in(5, auth::role::student))
	    .what == kind::not_found);
	// Their member link is marked current there too.
	CHECK(attendance::member_link_path("/attendance/student/5/days", signed_in(5, auth::role::student)) ==
	      "/attendance/me/days");
}

TEST_CASE("the day page parses with a date and without one, and builds back from day_page_path",
          "[attendance_routes]")
{
	using attendance::screen_kind;
	const auto day = attendance::parse_route("/attendance/student/7/day/2026-11-19");
	CHECK(day.kind == screen_kind::correct_day);
	CHECK(day.student_id == 7);
	REQUIRE(day.day.has_value());
	CHECK(*day.day == 2026y / November / 19);
	CHECK(attendance::day_page_path(7, 2026y / November / 19) == "/attendance/student/7/day/2026-11-19");

	const auto ask = attendance::parse_route("/attendance/student/7/day");
	CHECK(ask.kind == screen_kind::correct_day);
	CHECK(ask.student_id == 7);
	CHECK_FALSE(ask.day.has_value());
	CHECK(attendance::day_page_path(7, std::nullopt) == "/attendance/student/7/day");
	// A trailing slash names the same page.
	CHECK(attendance::parse_route("/attendance/student/7/day/").kind == screen_kind::correct_day);
	CHECK(attendance::parse_route("/attendance/student/7/day/2026-11-19/").day.has_value());

	for(const auto* bad:
	    {"/attendance/student/7/day/2026-13-01", "/attendance/student/7/day/x",
	     "/attendance/student/7/day/2026-11-19/extra", "/attendance/student/7/range/a/b/day",
	     "/attendance/student/7/range/2026-09-01/2026-09-30/day/2026-09-02", "/attendance/student/7/days/day",
	     "/attendance/student/0/day", "/attendance/day", "/attendance/me/day", "/attendance/by-day/day"})
	{
		INFO(bad);
		CHECK(attendance::parse_route(bad).kind == screen_kind::not_found);
	}
}

TEST_CASE("only a holder of edit_attendance may open the day page, and never for their own record",
          "[attendance_routes]")
{
	using kind            = attendance::decision::kind;
	const auto with_grant = [](long long id, auth::role role) {
		auto session = signed_in(id, role);
		session.capabilities |= auth::to_set(auth::capability::edit_attendance);
		return session;
	};
	for(const auto* path: {"/attendance/student/9/day/2026-11-19", "/attendance/student/9/day"})
	{
		INFO(path);
		const auto r = attendance::parse_route(path);
		CHECK(attendance::decide(r, with_grant(1, auth::role::coach)).what == kind::render);
		CHECK(attendance::decide(r, with_grant(1, auth::role::admin)).what == kind::render);
		// Seeing a record is not correcting one.
		CHECK(attendance::decide(r, signed_in(1, auth::role::coach)).what == kind::not_found);
		CHECK(attendance::decide(r, signed_in(1, auth::role::admin)).what == kind::not_found);
		// The student, their own record; anyone else.
		CHECK(attendance::decide(r, signed_in(9, auth::role::student)).what == kind::not_found);
		CHECK(attendance::decide(r, with_grant(9, auth::role::coach)).what == kind::not_found);
		CHECK(attendance::decide(r, signed_in(1, auth::role::mentor)).what == kind::not_found);
		CHECK(attendance::decide(r, auth::session_data{}).what == kind::not_found);
	}
}

TEST_CASE("a student can open their own record and gets 404 for another's", "[attendance_routes]")
{
	const auto student = signed_in(5, auth::role::student);
	using kind         = attendance::decision::kind;
	CHECK(attendance::decide(attendance::parse_route("/attendance/student/5"), student).what == kind::render);
	CHECK(attendance::decide(attendance::parse_route("/attendance/student/6"), student).what == kind::not_found);
	// Nor the coach table, nor Team by day.
	CHECK(attendance::decide(attendance::parse_route("/attendance"), student).what == kind::not_found);
	CHECK(attendance::decide(attendance::parse_route("/attendance/by-day"), student).what == kind::not_found);
}

TEST_CASE("a mentor, a parent and a signed-out visitor get 404, their own id included", "[attendance_routes]")
{
	using kind = attendance::decision::kind;
	for(const auto& session:
	    {signed_in(5, auth::role::mentor), signed_in(5, auth::role::parent), auth::session_data{}})
	{
		for(const auto* path: {"/attendance", "/attendance/by-day", "/attendance/student/5", "/attendance/me"})
		{
			INFO(path);
			CHECK(attendance::decide(attendance::parse_route(path), session).what == kind::not_found);
		}
	}
}

TEST_CASE("a coach and an admin may see the table, Team by day and any record", "[attendance_routes]")
{
	using kind = attendance::decision::kind;
	for(const auto role: {auth::role::coach, auth::role::admin})
	{
		const auto session = signed_in(1, role);
		CHECK(attendance::decide(attendance::parse_route("/attendance"), session).what == kind::render);
		CHECK(attendance::decide(attendance::parse_route("/attendance/by-day"), session).what == kind::render);
		CHECK(attendance::decide(attendance::parse_route("/attendance/student/9"), session).what == kind::render);
	}
}

TEST_CASE("/attendance/me redirects to the viewer's own record", "[attendance_routes]")
{
	const auto me = attendance::parse_route("/attendance/me");
	const auto to = attendance::decide(me, signed_in(5, auth::role::student));
	CHECK(to.what == attendance::decision::kind::redirect);
	CHECK(to.redirect_to == "/attendance/student/5");

	// A coach has no record of their own: the coach table instead.
	const auto coach = attendance::decide(me, signed_in(2, auth::role::coach));
	CHECK(coach.what == attendance::decision::kind::redirect);
	CHECK(coach.redirect_to == "/attendance/");
}

TEST_CASE("a student's own record is marked against their Attendance link's path", "[attendance_routes]")
{
	const auto student = signed_in(5, auth::role::student);
	CHECK(attendance::member_link_path("/attendance/student/5", student) == "/attendance/me");
	CHECK(attendance::member_link_path("/attendance/student/5/range/2026-08-01/2026-08-31", student) ==
	      "/attendance/me/range/2026-08-01/2026-08-31");
	// Another id, or a longer one that shares the prefix, is not theirs.
	CHECK(attendance::member_link_path("/attendance/student/55", student) == "/attendance/student/55");
	CHECK(attendance::member_link_path("/tasks/", student) == "/tasks/");
	// A coach's link is the coach table, which a record already sits under.
	CHECK(attendance::member_link_path("/attendance/student/5", signed_in(5, auth::role::coach)) ==
	      "/attendance/student/5");
	CHECK(attendance::member_link_path("/attendance/student/5", auth::session_data{}) == "/attendance/student/5");
}

TEST_CASE("the terminals screen is not decided here", "[attendance_routes]")
{
	CHECK(
	  attendance::decide(attendance::parse_route("/attendance/terminals"), signed_in(1, auth::role::admin)).what ==
	  attendance::decision::kind::not_found);
}

TEST_CASE("schedule routes parse and print", "[attendance_routes]")
{
	using page = attendance::schedule_route::page;
	using attendance::schedule_route;
	const auto schedule_of = [](const std::string& path) -> std::optional<schedule_route> {
		const auto r = attendance::parse_route(path);
		if(r.kind != attendance::screen_kind::schedules)
		{
			return std::nullopt;
		}
		return r.schedule;
	};

	CHECK(attendance::schedules_root == "/attendance/schedules");
	CHECK(attendance::new_schedule_path == "/attendance/schedules/new");
	CHECK(attendance::schedule_path(12) == "/attendance/schedules/12");
	CHECK(attendance::schedule_edit_path(12) == "/attendance/schedules/12/edit");
	CHECK(attendance::schedule_dates_path(12) == "/attendance/schedules/12/dates");
	CHECK(attendance::meeting_new_path(12) == "/attendance/schedules/12/meetings/new");
	CHECK(attendance::pattern_path(12) == "/attendance/schedules/12/meetings/pattern");
	CHECK(attendance::meeting_path(12, 7) == "/attendance/schedules/12/meetings/7");
	CHECK(attendance::extra_new_path(12) == "/attendance/schedules/12/extra/new");
	CHECK(attendance::extra_path(12, 4) == "/attendance/schedules/12/extra/4");
	CHECK(attendance::assign_path(12) == "/attendance/schedules/12/students/assign");
	CHECK(attendance::assigned_path(12, 9) == "/attendance/schedules/12/students/9");

	CHECK(schedule_of("/attendance/schedules") == schedule_route{.what = page::list});
	CHECK(schedule_of("/attendance/schedules/") == schedule_route{.what = page::list});
	CHECK(schedule_of(std::string{attendance::new_schedule_path}) == schedule_route{.what = page::new_schedule});
	CHECK(schedule_of(attendance::schedule_path(12)) == schedule_route{.what = page::schedule, .schedule_id = 12});
	CHECK(schedule_of(attendance::schedule_edit_path(12)) == schedule_route{.what = page::edit, .schedule_id = 12});
	CHECK(schedule_of(attendance::schedule_dates_path(12)) ==
	      schedule_route{.what = page::dates, .schedule_id = 12});
	CHECK(schedule_of(attendance::meeting_new_path(12)) ==
	      schedule_route{.what = page::meeting_new, .schedule_id = 12});
	CHECK(schedule_of(attendance::pattern_path(12)) == schedule_route{.what = page::pattern, .schedule_id = 12});
	CHECK(schedule_of(attendance::meeting_path(12, 7)) ==
	      schedule_route{.what = page::meeting, .schedule_id = 12, .meeting_id = 7});
	CHECK(schedule_of(attendance::extra_new_path(12)) == schedule_route{.what = page::extra_new, .schedule_id = 12});
	CHECK(schedule_of(attendance::extra_path(12, 4)) ==
	      schedule_route{.what = page::extra, .schedule_id = 12, .extra_id = 4});
	CHECK(schedule_of(attendance::assign_path(12)) == schedule_route{.what = page::assign, .schedule_id = 12});
	CHECK(schedule_of(attendance::assigned_path(12, 9)) ==
	      schedule_route{.what = page::student, .schedule_id = 12, .meeting_id = 0, .user_id = 9});

	for(const auto* bad: {"/attendance/schedules/012",
	                      "/attendance/schedules/0",
	                      "/attendance/schedules/12/meetings",
	                      "/attendance/schedules/12/students",
	                      "/attendance/schedules/12/x",
	                      "/attendance/schedules/12/meetings/7/x",
	                      "/attendance/schedules/x",
	                      "/attendance/schedules/new/x",
	                      "/attendance/schedules/12/edit/x",
	                      "/attendance/schedules/12/dates/x",
	                      "/attendance/schedules/12/Dates",
	                      "/attendance/schedules/12/meetings/07",
	                      "/attendance/schedules/12/students/0",
	                      "/attendance/schedules/12/students/assign/x",
	                      "/attendance/schedules//",
	                      "/attendance/schedulesx",
	                      "/attendance/schedules/-1",
	                      "/attendance/schedules/12/extra",
	                      "/attendance/schedules/12/extra/x",
	                      "/attendance/schedules/12/extra/new/1",
	                      "/attendance/schedules/12/extra/0",
	                      "/attendance/schedules/12/extra/04",
	                      "/attendance/schedules/12/extra/4/x"})
	{
		INFO(bad);
		CHECK(attendance::parse_route(bad).kind == attendance::screen_kind::not_found);
	}
}

TEST_CASE("schedules are for view_attendance alone", "[attendance_routes]")
{
	using kind             = attendance::decision::kind;
	const std::array paths = {std::string{attendance::schedules_root},
	                          std::string{attendance::new_schedule_path},
	                          attendance::schedule_path(5),
	                          attendance::schedule_edit_path(5),
	                          attendance::schedule_dates_path(5),
	                          attendance::meeting_new_path(5),
	                          attendance::pattern_path(5),
	                          attendance::meeting_path(5, 5),
	                          attendance::extra_new_path(5),
	                          attendance::extra_path(5, 5),
	                          attendance::assign_path(5),
	                          attendance::assigned_path(5, 5)};
	for(const auto role: {auth::role::coach, auth::role::admin})
	{
		for(const auto& path: paths)
		{
			INFO(path);
			CHECK(attendance::decide(attendance::parse_route(path), signed_in(5, role)).what == kind::render);
		}
	}
	// The student is 5, so their own id is in every path above.
	for(const auto& session: {signed_in(5, auth::role::student), signed_in(5, auth::role::mentor),
	                          signed_in(5, auth::role::parent), auth::session_data{}})
	{
		for(const auto& path: paths)
		{
			INFO(path);
			CHECK(attendance::decide(attendance::parse_route(path), session).what == kind::not_found);
		}
	}
}

TEST_CASE("the frame draws the Schedules tab, current on a schedules screen", "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	using tab = attendance::attendance_frame::tab;

	attendance::attendance_frame schedules{tab::schedules, std::nullopt, "attendance-schedules"};
	auto* const                  link = find_by_id<Wt::WAnchor>(schedules, "attendance-tab-schedules");
	REQUIRE(link != nullptr);
	CHECK(link->link().type() == Wt::LinkType::Url);
	CHECK(link->attributeValue("data-in-session").toUTF8() == "/attendance/schedules");
	CHECK(link->attributeValue("aria-current").toUTF8() == "page");
	const auto html = render(schedules);
	CHECK(html.find("id=\"attendance-tab-schedules\"") != std::string::npos);
	CHECK(html.find("/attendance/schedules") != std::string::npos);
	// After Team by day, which is not current here.
	CHECK(html.find("attendance-tab-by-day") < html.find("attendance-tab-schedules"));
	auto* const by_day = find_by_id<Wt::WAnchor>(schedules, "attendance-tab-by-day");
	REQUIRE(by_day != nullptr);
	CHECK(by_day->attributeValue("aria-current").toUTF8().empty());

	// Drawn on the table and on Team by day too, not current there.
	for(const auto current: {tab::students, tab::by_day})
	{
		attendance::attendance_frame other{current, std::nullopt, "attendance"};
		auto* const                  there = find_by_id<Wt::WAnchor>(other, "attendance-tab-schedules");
		REQUIRE(there != nullptr);
		CHECK(there->attributeValue("aria-current").toUTF8().empty());
	}
}

TEST_CASE("resolve_range: the school year by default, a range when it is two real dates in order",
          "[attendance_routes]")
{
	const auto                 now = local(2026y / November / 26, 12h);
	const display::date_format month_first{};
	const display::date_format day_first{.order = display::date_order::day_first};

	const auto season = attendance::resolve_range(std::nullopt, now, chicago(), month_first);
	CHECK(season.season);
	CHECK(season.first == 2026y / August / 1);
	CHECK(season.last == 2027y / July / 31);
	CHECK(season.label == "the 2026–27 school year, August 1, 2026 to July 31, 2027");
	CHECK(attendance::resolve_range(std::nullopt, now, chicago(), day_first).label ==
	      "the 2026–27 school year, 1 August 2026 to 31 July 2027");
	CHECK_FALSE(season.problem.has_value());
	CHECK_FALSE(season.carried.has_value());

	const auto chosen =
	  attendance::resolve_range(attendance::range_text{"2026-09-01", "2026-09-30"}, now, chicago(), month_first);
	CHECK_FALSE(chosen.season);
	CHECK(chosen.first == 2026y / September / 1);
	CHECK(chosen.last == 2026y / September / 30);
	CHECK_FALSE(chosen.problem.has_value());
	CHECK(chosen.carried == attendance::range_text{"2026-09-01", "2026-09-30"});
	CHECK(chosen.label == "September 1, 2026 to September 30, 2026");

	// One day is a range.
	CHECK_FALSE(
	  attendance::resolve_range(attendance::range_text{"2026-09-01", "2026-09-01"}, now, chicago(), month_first)
	    .problem.has_value());

	for(const auto& bad:
	    {attendance::range_text{"2026-09-30", "2026-09-01"}, attendance::range_text{"2026-02-30", "2026-03-01"},
	     attendance::range_text{"yesterday", "2026-09-01"}})
	{
		const auto got = attendance::resolve_range(bad, now, chicago(), month_first);
		CHECK(got.season);
		CHECK(got.first == 2026y / August / 1);
		CHECK(got.problem.has_value());
		CHECK_FALSE(got.carried.has_value());
	}
}

TEST_CASE("resolve_range: four whole school years is the longest range; a longer one shows the season",
          "[attendance_routes]")
{
	// A range builds a calendar square (and a chart bar) per day, so an
	// unbounded one — 0001-01-01 to 9999-12-31 — built millions of widgets
	// from one address any student may open for their own record. Four
	// school years is a whole high-school career.
	const auto                 now = local(2026y / November / 26, 12h);
	const display::date_format month_first{};

	const auto four_years =
	  attendance::resolve_range(attendance::range_text{"2026-08-01", "2030-07-31"}, now, chicago(), month_first);
	CHECK_FALSE(four_years.problem.has_value());
	CHECK_FALSE(four_years.season);
	CHECK(four_years.last == 2030y / July / 31);

	for(const auto& too_long:
	    {attendance::range_text{"2026-08-01", "2030-08-01"}, attendance::range_text{"0001-01-01", "9999-12-31"}})
	{
		const auto got = attendance::resolve_range(too_long, now, chicago(), month_first);
		CHECK(got.season);
		CHECK(got.first == 2026y / August / 1);
		REQUIRE(got.problem.has_value());
		CHECK(got.problem->find("four years") != std::string::npos);
		CHECK_FALSE(got.carried.has_value());
		// And no link drawn before the range is resolved carries it on.
		CHECK_FALSE(attendance::usable_range(too_long).has_value());
	}
	CHECK(attendance::usable_range(attendance::range_text{"2026-08-01", "2030-07-31"}).has_value());
}

// ── The coach table ──────────────────────────────────────────────────────

TEST_CASE("the coach table lists each student with entries in range: total hours, days and unknown days",
          "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	f.seed();
	auto       widget = f.open("/attendance");
	const auto html   = render(*widget);

	CHECK(html.find("<h1") != std::string::npos);
	CHECK(text_of(*widget, "attendance-hours-" + std::to_string(f.sam)) == "4 h 25 min");
	CHECK(text_of(*widget, "attendance-days-" + std::to_string(f.sam)) == "3");
	CHECK(text_of(*widget, "attendance-unknown-" + std::to_string(f.sam)) == "1");
	CHECK(text_of(*widget, "attendance-hours-" + std::to_string(f.ria)) == "2 h");
	CHECK(text_of(*widget, "attendance-days-" + std::to_string(f.ria)) == "1");
	CHECK(text_of(*widget, "attendance-unknown-" + std::to_string(f.ria)) == "0");
	CHECK(text_of(*widget, "attendance-hours-" + std::to_string(f.mona)) == "30 min");
	// The coach has no entries, and so no row.
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-row-" + std::to_string(f.coach)) == nullptr);

	// Each name links to that student's record; a blank display name shows
	// the username.
	CHECK(href_of(*widget, "attendance-name-" + std::to_string(f.sam)) ==
	      "/attendance/student/" + std::to_string(f.sam));
	auto* const ria_link = find_by_id<Wt::WAnchor>(*widget, "attendance-name-" + std::to_string(f.ria));
	REQUIRE(ria_link != nullptr);
	CHECK(ria_link->text() == "ria");

	// By name, A to Z, by default.
	CHECK(position(html, "Mona Mentor") < position(html, ">ria<"));
	CHECK(position(html, ">ria<") < position(html, "Sam Student"));
	CHECK(html.find("<caption") != std::string::npos);

	// Wider than a 390 px phone with a long name: the table scrolls inside
	// its own box (a <table>'s own overflow-x does nothing), never the page.
	// Its sort buttons and name links are what a keyboard reaches it by.
	// It is a region a keyboard can reach even before its links (tabindex)
	// and a screen reader names by the table's caption.
	const auto scroll = html.find(R"(class="scroll-region attendance-table-scroll")");
	REQUIRE(scroll != std::string::npos);
	CHECK(scroll < html.find("<table"));
	const auto tag = html.substr(html.rfind('<', scroll), html.find('>', scroll) - html.rfind('<', scroll));
	CHECK(tag.find(R"(role="region")") != std::string::npos);
	CHECK(tag.find(R"(tabindex="0")") != std::string::npos);
	const auto label_at = tag.find(R"(aria-labelledby=")");
	REQUIRE(label_at != std::string::npos);
	const auto label_id = tag.substr(label_at + 17, tag.find('"', label_at + 17) - (label_at + 17));
	REQUIRE_FALSE(label_id.empty());
	CHECK(html.find(R"(<caption id=")" + label_id + '"') != std::string::npos);
}

TEST_CASE("the coach table sorts by each column through links", "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	f.seed();

	{
		auto widget = f.open("/attendance");
		// The current column links to its reverse; the others to their own
		// first order (numbers most first).
		CHECK(href_of(*widget, "sort-name") == "/attendance/sort/name-desc#students-table");
		CHECK(href_of(*widget, "sort-hours") == "/attendance/sort/hours-desc#students-table");
		CHECK(href_of(*widget, "sort-days") == "/attendance/sort/days-desc#students-table");
		CHECK(href_of(*widget, "sort-unknown") == "/attendance/sort/unknown-desc#students-table");
		CHECK(render(*widget).find("aria-sort=\"ascending\"") != std::string::npos);
	}
	{
		auto       widget = f.open("/attendance/sort/hours-desc");
		const auto html   = render(*widget);
		CHECK(position(html, "Sam Student") < position(html, ">ria<"));
		CHECK(position(html, ">ria<") < position(html, "Mona Mentor"));
		CHECK(href_of(*widget, "sort-hours") == "/attendance/sort/hours#students-table");
		CHECK(html.find("aria-sort=\"descending\"") != std::string::npos);
	}
	{
		auto       widget = f.open("/attendance/sort/unknown-desc");
		const auto html   = render(*widget);
		CHECK(position(html, "Sam Student") < position(html, "Mona Mentor"));
	}
	{
		auto       widget = f.open("/attendance/sort/days");
		const auto html   = render(*widget);
		// Fewest first; ties by name.
		CHECK(position(html, "Mona Mentor") < position(html, ">ria<"));
		CHECK(position(html, ">ria<") < position(html, "Sam Student"));
	}
	{
		// A chosen range is carried into every sort link and every name.
		auto widget = f.open("/attendance/range/2026-11-01/2026-11-30/sort/name");
		CHECK(href_of(*widget, "sort-hours") ==
		      "/attendance/range/2026-11-01/2026-11-30/sort/hours-desc#students-table");
		CHECK(href_of(*widget, "attendance-name-" + std::to_string(f.sam)) ==
		      "/attendance/student/" + std::to_string(f.sam) + "/range/2026-11-01/2026-11-30");
	}
}

TEST_CASE("without JavaScript a sort link lands on the table, not the top of the page", "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication app{environment};
	view_fixture     f;
	f.seed();

	auto widget = f.open("/attendance/range/2026-11-01/2026-11-30");
	CHECK(find_by_id<Wt::WWidget>(*widget, "students-table") != nullptr);
	for(const auto& [id, path]: std::array<std::pair<const char*, const char*>, 2>{{
	      {"sort-hours", "/attendance/range/2026-11-01/2026-11-30/sort/hours-desc"},
	      {"sort-name", "/attendance/range/2026-11-01/2026-11-30/sort/name-desc"},
	    }})
	{
		// The session's own query (Wt's, for a visitor without scripts)
		// may sit between the path and the fragment.
		const auto href = href_of(*widget, id);
		INFO(href);
		CHECK(href.starts_with(path));
		CHECK(href.ends_with("#students-table"));
	}
}

TEST_CASE("with JavaScript a sort reorders the rows in place and moves the URL without a rebuild",
          "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	f.seed();
	int rebuilds = 0;
	app.internalPathChanged().connect([&rebuilds] { ++rebuilds; });

	auto        widget = f.open("/attendance/range/2026-11-01/2026-11-30");
	auto* const table  = find_by_id<Wt::WWidget>(*widget, "students-table");
	REQUIRE(table != nullptr);
	auto* const hours = find_by_id<Wt::WAnchor>(*widget, "sort-hours");
	REQUIRE(hours != nullptr);
	hours->clicked().emit(Wt::WMouseEvent{});

	CHECK(app.internalPath() == "/attendance/range/2026-11-01/2026-11-30/sort/hours-desc");
	CHECK(rebuilds == 0);
	// The same table, its rows reordered: most hours first.
	CHECK(find_by_id<Wt::WWidget>(*widget, "students-table") == table);
	auto html = render(*widget);
	CHECK(position(html, "Sam Student") < position(html, ">ria<"));
	CHECK(position(html, ">ria<") < position(html, "Mona Mentor"));
	CHECK(html.find("aria-sort=\"descending\"") != std::string::npos);
	CHECK(html.find("aria-sort=\"ascending\"") == std::string::npos);
	// Its links now say what the next press does, still landing on the
	// table; "Show this school year" carries the new order.
	CHECK(href_of(*widget, "sort-hours") == "/attendance/range/2026-11-01/2026-11-30/sort/hours#students-table");
	// Names A to Z is the default order, which the path leaves out.
	CHECK(href_of(*widget, "sort-name") == "/attendance/range/2026-11-01/2026-11-30#students-table");
	CHECK(href_of(*widget, "range-season") == "/attendance/sort/hours-desc");

	// Pressed again, the column turns round.
	auto* const again = find_by_id<Wt::WAnchor>(*widget, "sort-hours");
	REQUIRE(again != nullptr);
	again->clicked().emit(Wt::WMouseEvent{});
	CHECK(app.internalPath() == "/attendance/range/2026-11-01/2026-11-30/sort/hours");
	html = render(*widget);
	CHECK(position(html, "Mona Mentor") < position(html, ">ria<"));
	CHECK(position(html, ">ria<") < position(html, "Sam Student"));

	// The range form's Show keeps the order now showing.
	type_into(*widget, "range-from", "2026-09-01");
	type_into(*widget, "range-to", "2026-09-30");
	click(*widget, "range-show");
	CHECK(app.internalPath() == "/attendance/range/2026-09-01/2026-09-30/sort/hours");
}

TEST_CASE("the default range is the current season", "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	f.seed();

	auto season = f.open("/attendance");
	CHECK(render(*season).find("2026–27") != std::string::npos);
	// Ria's July visit is last season's.
	CHECK(text_of(*season, "attendance-days-" + std::to_string(f.ria)) == "1");

	auto july = f.open("/attendance/range/2026-07-01/2026-07-31");
	CHECK(text_of(*july, "attendance-days-" + std::to_string(f.ria)) == "1");
	CHECK(text_of(*july, "attendance-hours-" + std::to_string(f.ria)) == "1 h");
	CHECK(find_by_id<Wt::WWidget>(*july, "attendance-row-" + std::to_string(f.sam)) == nullptr);

	// The range form shows what is in effect.
	auto* const from = find_by_id<Wt::WFormWidget>(*season, "range-from");
	REQUIRE(from != nullptr);
	CHECK(from->valueText() == "2026-08-01");
}

TEST_CASE("an invalid or reversed range says so and shows the season", "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	f.seed();

	for(const auto* path: {"/attendance/range/2026-11-30/2026-11-01", "/attendance/range/2026-02-30/2026-03-01",
	                       "/attendance/range/0001-01-01/9999-12-31"})
	{
		auto       widget = f.open(path);
		const auto html   = render(*widget);
		CHECK_FALSE(text_of(*widget, "attendance-range-problem").empty());
		CHECK(html.find("2026–27") != std::string::npos);
		CHECK(text_of(*widget, "attendance-days-" + std::to_string(f.sam)) == "3");
	}
}

TEST_CASE("the range form moves to the chosen range, and refuses one that is not", "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	auto                       widget = f.open("/attendance/sort/hours-desc");

	type_into(*widget, "range-from", "2026-09-01");
	type_into(*widget, "range-to", "2026-09-30");
	click(*widget, "range-show");
	CHECK(app.internalPath() == "/attendance/range/2026-09-01/2026-09-30/sort/hours-desc");

	auto again = f.open("/attendance");
	type_into(*again, "range-from", "2026-09-30");
	type_into(*again, "range-to", "2026-09-01");
	click(*again, "range-show");
	CHECK(app.internalPath() == "/attendance/range/2026-09-01/2026-09-30/sort/hours-desc");
	CHECK_FALSE(text_of(*again, "attendance-summary").empty());

	auto longer = f.open("/attendance");
	type_into(*longer, "range-from", "2020-01-01");
	type_into(*longer, "range-to", "2026-09-01");
	click(*longer, "range-show");
	CHECK(app.internalPath() == "/attendance/range/2026-09-01/2026-09-30/sort/hours-desc");
	CHECK(text_of(*longer, "attendance-summary").find("four years") != std::string::npos);
}

TEST_CASE("with no time zone configured, the screen says to set NORTHTOWN_TIMEZONE and shows nothing else",
          "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	f.seed();
	const zone_unset_in_scope unset;
	for(const auto* path: {"/attendance", "/attendance/by-day"})
	{
		auto widget = f.open(path);
		CHECK(text_of(*widget, "attendance-no-zone").find("NORTHTOWN_TIMEZONE") != std::string::npos);
		CHECK(find_by_id<Wt::WWidget>(*widget, "students-table") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*widget, "by-day-table") == nullptr);
	}
}

TEST_CASE("with no entries in range the table says so", "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	auto                       widget = f.open("/attendance");
	CHECK_FALSE(text_of(*widget, "attendance-empty").empty());
	CHECK(find_by_id<Wt::WWidget>(*widget, "students-table") == nullptr);
}

// ── Team by day ──────────────────────────────────────────────────────────

TEST_CASE("Team by day lists students per day and the average by weekday, Monday to Sunday", "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	f.seed();
	// A second Monday, with one student: Mondays average 1.5.
	f.press(f.sam, local(2026y / November / 23, 15h));
	f.press(f.sam, local(2026y / November / 23, 16h));

	auto       widget = f.open("/attendance/by-day");
	const auto html   = render(*widget);

	CHECK(html.find("Team by day") != std::string::npos);
	CHECK(text_of(*widget, "by-day-count-2026-11-16") == "2");
	CHECK(text_of(*widget, "by-day-count-2026-11-17") == "2");
	// A forgotten sign-out still counts as a day attended.
	CHECK(text_of(*widget, "by-day-count-2026-11-18") == "1");
	CHECK(text_of(*widget, "by-day-count-2026-11-23") == "1");
	// Days nobody came are not listed; last season's are out of range.
	CHECK(find_by_id<Wt::WWidget>(*widget, "by-day-count-2026-11-19") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "by-day-count-2026-07-30") == nullptr);

	CHECK(text_of(*widget, "weekday-days-monday") == "2");
	CHECK(text_of(*widget, "weekday-average-monday") == "1.5");
	CHECK(text_of(*widget, "weekday-average-tuesday") == "2");
	CHECK(text_of(*widget, "weekday-average-wednesday") == "1");
	CHECK(text_of(*widget, "weekday-days-sunday") == "0");
	CHECK(text_of(*widget, "weekday-average-sunday") == "No days");

	// Each day in the long form, month first for a browser that says
	// nothing; and the range sentence says school year, never season.
	CHECK(html.find("Monday, November 16, 2026") != std::string::npos);
	CHECK(text_of(*widget, "attendance-range-label") ==
	      "Showing the 2026–27 school year, August 1, 2026 to July 31, 2027.");
	CHECK(html.find("season") == std::string::npos);

	// Monday first, Sunday last.
	CHECK(position(html, ">Monday<") < position(html, ">Tuesday<"));
	CHECK(position(html, ">Saturday<") < position(html, ">Sunday<"));
	CHECK(position(html, "weekday-days-monday") < position(html, "weekday-days-sunday"));

	// The tab back to the coach table carries the range.
	auto chosen = f.open("/attendance/by-day/range/2026-11-01/2026-11-30");
	CHECK(href_of(*chosen, "attendance-tab-students") == "/attendance/range/2026-11-01/2026-11-30");
	CHECK(href_of(*chosen, "attendance-tab-by-day") == "/attendance/by-day/range/2026-11-01/2026-11-30");
	auto* const back = find_by_id<Wt::WAnchor>(*chosen, "range-season");
	REQUIRE(back != nullptr);
	CHECK(back->text() == "Show this school year");

	// The reader's own order: day first.
	f.fixture.formats = display::date_format{.order = display::date_order::day_first, .clock_24h = true};
	auto day_first    = f.open("/attendance/by-day");
	CHECK(render(*day_first).find("Monday 16 November 2026") != std::string::npos);
}

TEST_CASE("Team by day leads with a chart, its table collapsed below it and open from the /days form",
          "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	f.seed();

	auto       widget = f.open("/attendance/by-day");
	const auto html   = render(*widget);
	// The chart: a bar for each of the three days anybody came, each a link
	// to its row through the /days form.
	REQUIRE(find_by_id<Wt::WWidget>(*widget, "by-day-chart") != nullptr);
	CHECK(html.find("Students at each of 3 days, November 16 to November 18, 2026. Fewest 1, most 2.") !=
	      std::string::npos);
	CHECK(html.find(R"(attendance/by-day/days#day-2026-11-16")") != std::string::npos);
	CHECK(html.find("Monday, November 16, 2026: 2 students") != std::string::npos);
	CHECK(html.find("Wednesday, November 18, 2026: 1 student") != std::string::npos);
	// Then the table, collapsed, its rows the bars' targets.
	CHECK(html.find("Show the table (3 days)") != std::string::npos);
	CHECK(html.find(R"(<details class="by-day-days">)") != std::string::npos);
	REQUIRE(find_by_id<Wt::WWidget>(*widget, "day-2026-11-16") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "day-2026-11-16")->attributeValue("tabindex") == "-1");
	CHECK(position(html, "by-day-chart") < position(html, "by-day-table"));

	auto       open   = f.open("/attendance/by-day/days");
	const auto opened = render(*open);
	CHECK(opened.find(R"(<details class="by-day-days" open="open">)") != std::string::npos);

	// A range is carried into every bar's link.
	auto ranged = f.open("/attendance/by-day/range/2026-11-01/2026-11-30");
	CHECK(render(*ranged).find(R"(attendance/by-day/range/2026-11-01/2026-11-30/days#day-2026-11-17")") !=
	      std::string::npos);
}

TEST_CASE("the coach table says None known for a student whose only days are forgotten sign-outs",
          "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	f.press(f.ria, local(2026y / November / 18, 15h));
	f.press(f.sam, local(2026y / November / 16, 15h));
	f.press(f.sam, local(2026y / November / 16, 15h, 30min));
	auto widget = f.open("/attendance");
	CHECK(text_of(*widget, "attendance-hours-" + std::to_string(f.ria)) == "None known");
	CHECK(text_of(*widget, "attendance-unknown-" + std::to_string(f.ria)) == "1");
	// Counted hours are still hours, whatever else is unknown.
	CHECK(text_of(*widget, "attendance-hours-" + std::to_string(f.sam)) == "30 min");

	// Still in the building today: nothing counted yet, but nothing unknown
	// either, so it is a measured 0.
	f.press(f.mona, local(2026y / November / 26, 10h));
	auto today = f.open("/attendance");
	CHECK(text_of(*today, "attendance-hours-" + std::to_string(f.mona)) == "0 min");
	CHECK(text_of(*today, "attendance-unknown-" + std::to_string(f.mona)) == "0");
}

TEST_CASE("the tabs, Show this school year and the sort headers change the table in place", "[attendance_view]")
{
	// A page link each (a new tab, a bookmark, no ?wtd=), marked so a plain
	// click stays in this session and keeps the page's scroll position
	// (resources/js/in_session.js). An internal-path link or a page load put
	// the reader back at the top.
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	f.seed();

	auto       widget    = f.open("/attendance/range/2026-11-01/2026-11-30");
	const auto attribute = [&](const std::string& id, const std::string& name) {
		auto* const anchor = find_by_id<Wt::WAnchor>(*widget, id);
		REQUIRE(anchor != nullptr);
		return anchor->attributeValue(name).toUTF8();
	};
	for(const auto* const id: {"attendance-tab-students", "attendance-tab-by-day", "range-season"})
	{
		INFO(id);
		auto* const anchor = find_by_id<Wt::WAnchor>(*widget, id);
		REQUIRE(anchor != nullptr);
		CHECK(anchor->link().type() == Wt::LinkType::Url);
	}
	CHECK(attribute("attendance-tab-students", "data-in-session") == "/attendance/range/2026-11-01/2026-11-30");
	CHECK(attribute("attendance-tab-by-day", "data-in-session") == "/attendance/by-day/range/2026-11-01/2026-11-30");
	CHECK(attribute("range-season", "data-in-session") == "/attendance/");
	// The season has no such link, so focus goes to what is now shown.
	CHECK(attribute("range-season", "data-in-session-focus") == "attendance-range-label");
	// A sort header is answered in place by its own handler.
	auto* const hours = find_by_id<Wt::WAnchor>(*widget, "sort-hours");
	REQUIRE(hours != nullptr);
	CHECK(hours->attributeValue("data-in-place").toUTF8().empty());
	CHECK(render(*hours).find("data-in-place") != std::string::npos);

	// After a sort, the season link carries the new order, in place still.
	hours->clicked().emit(Wt::WMouseEvent{});
	CHECK(attribute("range-season", "data-in-session") == "/attendance/sort/hours-desc");
}

TEST_CASE("Team by day's tabs and season link go in place too", "[attendance_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	view_fixture               f;
	f.seed();

	auto        widget = f.open("/attendance/by-day/range/2026-11-01/2026-11-30");
	auto* const season = find_by_id<Wt::WAnchor>(*widget, "range-season");
	REQUIRE(season != nullptr);
	CHECK(season->attributeValue("data-in-session").toUTF8() == "/attendance/by-day");
	auto* const students = find_by_id<Wt::WAnchor>(*widget, "attendance-tab-students");
	REQUIRE(students != nullptr);
	CHECK_FALSE(students->attributeValue("data-in-session").toUTF8().empty());
}
