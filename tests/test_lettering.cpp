#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "attendance/lettering.hpp"
#include "attendance/team_clock.hpp"
#include "attendance/visits.hpp"

namespace
{
	using namespace std::chrono;
	using namespace std::chrono_literals;
	using attendance::entry_view;
	using attendance::figures;
	using attendance::meeting;
	using attendance::meeting_phase;
	using attendance::meeting_result;
	using attendance::standing;

	const time_zone* chicago()
	{
		return locate_zone("America/Chicago");
	}

	constexpr year_month_day the_day = 2026y / November / 25;

	// A local wall-clock time on `day` in Chicago, as an instant.
	sys_seconds at(year_month_day day, hours h, minutes m = 0min, seconds s = 0s)
	{
		return chicago()->to_sys(local_days{day} + h + m + s);
	}

	sys_seconds at(hours h, minutes m = 0min, seconds s = 0s)
	{
		return at(the_day, h, m, s);
	}

	// The next morning: the meeting's day has ended.
	sys_seconds next_morning()
	{
		return at(24h + 9h);
	}

	entry_view terminal(long long id, sys_seconds when)
	{
		return entry_view{.id = id, .at = when};
	}

	entry_view voided(long long id, sys_seconds when)
	{
		return entry_view{.id = id, .at = when, .voided = true};
	}

	meeting meeting_on(long long id, year_month_day day, hours start, hours end)
	{
		return meeting{.id = id, .day = day, .start = start, .end = end};
	}

	// The usual meeting: the_day, 15:00–18:00.
	meeting usual()
	{
		return meeting_on(1, the_day, 15h, 18h);
	}

	meeting_result one(const std::vector<entry_view>& entries, sys_seconds now, meeting m = usual())
	{
		const auto results = attendance::results_for({m}, m.day, entries, now, chicago());
		REQUIRE(results.size() == 1);
		return results[0];
	}

	// Figures with the meeting counts that go with the lengths: one ended
	// meeting when anything is scheduled so far, one to come when anything
	// is left.
	figures fig(seconds scheduled, seconds credited, seconds to_come)
	{
		return figures{.scheduled_so_far = scheduled,
		               .credited         = credited,
		               .still_to_come    = to_come,
		               .ended            = scheduled > 0s ? 1 : 0,
		               .to_come          = to_come > 0s ? 1 : 0};
	}
} // namespace

TEST_CASE("lettering: a visit across the whole meeting credits its length", "[lettering]")
{
	const auto r = one({terminal(1, at(14h, 50min)), terminal(2, at(18h, 10min))}, next_morning());
	CHECK(r.phase == meeting_phase::ended);
	CHECK(r.length == 3h);
	CHECK(r.credited == 3h);
	CHECK(r.share_percent() == 100);
	CHECK_FALSE(r.needs_sign_out);
	CHECK_FALSE(r.absent());
}

TEST_CASE("lettering: a forgotten sign-out keeps the paired overlap and marks the meeting", "[lettering]")
{
	const auto r =
	  one({terminal(1, at(14h, 50min)), terminal(2, at(16h)), terminal(3, at(16h, 30min))}, next_morning());
	CHECK(r.credited == 1h);
	CHECK(r.needs_sign_out);
	CHECK_FALSE(r.absent());
}

TEST_CASE("lettering: a forgotten arrival after the meeting ended does not touch it", "[lettering]")
{
	const auto r = one({terminal(1, at(15h)), terminal(2, at(17h)), terminal(3, at(19h))}, next_morning());
	CHECK(r.credited == 2h);
	CHECK_FALSE(r.needs_sign_out);
}

TEST_CASE("lettering: a forgotten arrival alone is no credit and needs a sign-out", "[lettering]")
{
	const auto r = one({terminal(1, at(15h, 30min))}, next_morning());
	CHECK(r.credited == 0s);
	CHECK(r.needs_sign_out);
	CHECK_FALSE(r.absent());
}

TEST_CASE("lettering: still in the building after the meeting ended is credited to its end", "[lettering]")
{
	const auto r = one({terminal(1, at(14h, 50min))}, at(19h));
	CHECK(r.phase == meeting_phase::ended);
	CHECK(r.credited == 3h);
	CHECK_FALSE(r.needs_sign_out);
}

TEST_CASE("lettering: a meeting under way counts nothing", "[lettering]")
{
	const auto r = one({terminal(1, at(14h, 50min))}, at(16h));
	CHECK(r.phase == meeting_phase::in_progress);
	CHECK(r.credited == 0s);
	CHECK_FALSE(r.needs_sign_out);

	const auto f = attendance::figures_of({r});
	CHECK(f.scheduled_so_far == 0s);
	CHECK(f.credited == 0s);
	CHECK(f.still_to_come == 3h);
	CHECK(f.to_come == 1);
	CHECK(f.ended == 0);

	const auto paired = one({terminal(1, at(14h, 50min)), terminal(2, at(15h, 30min))}, at(16h));
	CHECK(paired.phase == meeting_phase::in_progress);
	CHECK(paired.credited == 0s);
}

TEST_CASE("lettering: a meeting whose end is now has ended", "[lettering]")
{
	const auto r = one({terminal(1, at(15h)), terminal(2, at(17h))}, at(18h));
	CHECK(r.phase == meeting_phase::ended);
	CHECK(r.credited == 2h);
}

TEST_CASE("lettering: a meeting to come", "[lettering]")
{
	const auto r = one({}, at(14h));
	CHECK(r.phase == meeting_phase::to_come);
	CHECK(r.credited == 0s);
	CHECK_FALSE(r.absent());
	CHECK(r.share_percent() == 0);
}

TEST_CASE("lettering: two meetings on one date are credited separately", "[lettering]")
{
	const auto results =
	  attendance::results_for({meeting_on(2, the_day, 17h, 18h), meeting_on(1, the_day, 15h, 16h)}, the_day,
	                          {terminal(1, at(14h)), terminal(2, at(20h))}, next_morning(), chicago());
	REQUIRE(results.size() == 2);
	CHECK(results[0].m.id == 1);
	CHECK(results[1].m.id == 2);
	CHECK(results[0].credited == 1h);
	CHECK(results[1].credited == 1h);
}

TEST_CASE("lettering: set-aside entries and double presses count as on the record", "[lettering]")
{
	const auto r =
	  one({terminal(1, at(15h)), terminal(2, at(15h, 0min, 30s)), terminal(3, at(18h)), voided(4, at(14h))},
	      next_morning());
	CHECK(r.credited == 3h);
	CHECK_FALSE(r.needs_sign_out);
}

TEST_CASE("lettering: an absent meeting is absent", "[lettering]")
{
	const auto r = one({}, next_morning());
	CHECK(r.absent());
	CHECK(r.share_percent() == 0);
}

TEST_CASE("lettering: only meetings on or after the from date", "[lettering]")
{
	const year_month_day       before = 2026y / November / 24;
	const std::vector<meeting> meetings{meeting_on(1, before, 15h, 18h), meeting_on(2, the_day, 15h, 18h)};

	const auto from_25 = attendance::results_for(meetings, the_day, {}, next_morning(), chicago());
	REQUIRE(from_25.size() == 1);
	CHECK(from_25[0].m.day == the_day);

	const auto from_26 = attendance::results_for(meetings, 2026y / November / 26, {}, next_morning(), chicago());
	CHECK(from_26.empty());
	const auto f = attendance::figures_of(from_26);
	CHECK(attendance::standing_of(f, 80) == standing::no_meetings);
	CHECK_FALSE(attendance::best_possible_percent(f).has_value());
	CHECK_FALSE(attendance::so_far_percent(f).has_value());
	CHECK(attendance::standing_label(standing::no_meetings) == "No meetings");
	CHECK(attendance::standing_slug(standing::no_meetings) == "none");
}

TEST_CASE("lettering: a meeting across the spring change is its real length", "[lettering]")
{
	const year_month_day spring = 2026y / March / 8;
	const auto           m      = meeting_on(1, spring, 1h, 4h);
	const auto           w      = attendance::window_of(m, chicago());
	CHECK(w.end - w.start == 2h);
	const auto r = one({}, at(spring, 24h + 9h), m);
	CHECK(r.length == 2h);
}

TEST_CASE("lettering: a wall time the spring change skips is the transition", "[lettering]")
{
	const year_month_day spring = 2026y / March / 8;
	// 02:30 does not exist that morning in Chicago: the clocks go from 02:00
	// CST straight to 03:00 CDT, which is 08:00 UTC.
	const auto w = attendance::window_of(meeting{.id = 1, .day = spring, .start = 150min, .end = 240min}, chicago());
	CHECK(w.start == sys_days{spring} + 8h);
	CHECK(w.end == sys_days{spring} + 9h);
}

TEST_CASE("lettering: the figures of the approved mockup", "[lettering]")
{
	const auto f = fig(96h, 71h, 54h);
	CHECK(attendance::so_far_percent(f) == 73);
	CHECK(attendance::best_possible_percent(f) == 83);
	CHECK(attendance::needs_percent(f, 80) == 91);
	CHECK(attendance::standing_of(f, 80) == standing::close);
	CHECK(attendance::standing_text(standing::close, f, 80) == "Close — needs 91% of what's left");
	CHECK(attendance::needs_text(f, 80) == "91%");
}

TEST_CASE("lettering: standing at its exact boundaries", "[lettering]")
{
	CHECK(attendance::standing_of(fig(10h, 8h, 0s), 80) == standing::met);
	CHECK(attendance::standing_of(fig(10h, 7h + 59min, 0s), 80) == standing::not_met);
	CHECK(attendance::standing_of(fig(10h, 9h + 36min, 2h), 80) == standing::met);
	CHECK(attendance::standing_of(fig(10h, 7h, 10h), 80) == standing::on_track);
	CHECK(attendance::needs_percent(fig(10h, 7h, 10h), 80) == 90);
	CHECK(attendance::standing_of(fig(10h, 6h + 59min, 10h), 80) == standing::close);
	CHECK(attendance::standing_of(fig(10h, 5h, 2h), 80) == standing::cant_reach);
	CHECK(attendance::standing_of(fig(0s, 0s, 9h), 80) == standing::on_track);
	CHECK_FALSE(attendance::so_far_percent(fig(0s, 0s, 9h)).has_value());

	CHECK(attendance::standing_text(standing::on_track, fig(10h, 7h, 10h), 80) == "On track");
	CHECK(attendance::standing_label(standing::cant_reach) == "Can't reach");
	CHECK(attendance::standing_label(standing::close) == "Close");
	CHECK(attendance::standing_label(standing::on_track) == "On track");
	CHECK(attendance::standing_label(standing::met) == "Met");
	CHECK(attendance::standing_label(standing::not_met) == "Not met");
	CHECK(attendance::standing_label(standing::no_meetings) == "No meetings");
	CHECK(attendance::standing_slug(standing::cant_reach) == "cant-reach");
	CHECK(attendance::standing_slug(standing::close) == "close");
	CHECK(attendance::standing_slug(standing::on_track) == "on-track");
	CHECK(attendance::standing_slug(standing::met) == "met");
	CHECK(attendance::standing_slug(standing::not_met) == "not-met");
	CHECK(attendance::standing_slug(standing::no_meetings) == "none");
}

TEST_CASE("lettering: an ended schedule at the threshold is Met", "[lettering]")
{
	// Every meeting ended; credit exactly 80% of 80 h.
	CHECK(attendance::standing_of(fig(80h, 64h, 0s), 80) == standing::met);
	CHECK(attendance::standing_label(attendance::standing_of(fig(80h, 64h, 0s), 80)) == "Met");
	// A minute short of it is Not met.
	CHECK(attendance::standing_of(fig(80h, 63h + 59min, 0s), 80) == standing::not_met);
}

TEST_CASE("lettering: percentages round toward caution", "[lettering]")
{
	CHECK(attendance::so_far_percent(fig(1000min, 799min, 0s)) == 79);
	CHECK(attendance::best_possible_percent(fig(1000min, 799min, 0s)) == 79);

	const auto more = fig(10h, 0s, 10h);
	CHECK(attendance::needs_percent(more, 80) == 160);
	CHECK(attendance::needs_text(more, 80) == "More than is left");

	const auto met = fig(10h, 9h + 36min, 2h);
	CHECK(attendance::needs_percent(met, 80) == 0);
	CHECK(attendance::needs_text(met, 80) == "Nothing more");
	CHECK(attendance::needs_text(fig(10h, 10h, 2h), 80) == "Nothing more");
	CHECK(attendance::needs_percent(fig(10h, 10h, 2h), 80) < 0);

	const auto final_figures = fig(10h, 8h, 0s);
	CHECK_FALSE(attendance::needs_percent(final_figures, 80).has_value());
	CHECK(attendance::needs_text(final_figures, 80) == "—");

	// A need that is a fraction over a whole percent rounds up.
	CHECK(attendance::needs_percent(fig(10h, 7h - 1s, 10h), 80) == 91);
}

TEST_CASE("lettering: the running percentage follows each ended meeting", "[lettering]")
{
	const year_month_day          d1 = 2026y / November / 23;
	const year_month_day          d2 = 2026y / November / 24;
	const year_month_day          d3 = 2026y / November / 25;
	const year_month_day          d4 = 2026y / November / 26;
	const std::vector<meeting>    meetings{meeting_on(1, d1, 15h, 18h), meeting_on(2, d2, 15h, 18h),
                                      meeting_on(3, d3, 15h, 18h), meeting_on(4, d4, 15h, 18h)};
	const std::vector<entry_view> entries{terminal(1, at(d1, 15h)), terminal(2, at(d1, 18h)),
	                                      terminal(3, at(d3, 15h)), terminal(4, at(d3, 18h))};
	const auto                    results = attendance::results_for(meetings, d1, entries, at(d4, 9h), chicago());
	REQUIRE(results.size() == 4);
	CHECK(results[1].absent());
	CHECK(results[3].phase == meeting_phase::to_come);

	const std::vector<std::optional<int>> expected{100, 50, 66, std::nullopt};
	CHECK(attendance::running_percent(results) == expected);

	const auto f = attendance::figures_of(results);
	CHECK(f == figures{.scheduled_so_far = 9h, .credited = 6h, .still_to_come = 3h, .ended = 3, .to_come = 1});
}

TEST_CASE("lettering: figures count meetings needing a sign-out", "[lettering]")
{
	const auto r = one({terminal(1, at(15h, 30min))}, next_morning());
	const auto f = attendance::figures_of({r});
	CHECK(f.needs_sign_out == 1);
	CHECK(f.ended == 1);
	CHECK(f.scheduled_so_far == 3h);
}

TEST_CASE("lettering: worst first", "[lettering]")
{
	const int threshold = 80;
	auto      row       = [](long long id, std::string name, figures f) {
    return attendance::risk_row{
		             .user_id = id, .name = std::move(name), .f = f, .s = attendance::standing_of(f, threshold)};
	};
	std::vector<attendance::risk_row> rows{
	  row(1, "Met Bea", fig(10h, 9h, 1h)),
	  row(2, "Track Seventy", fig(10h, 7h, 10h)),
	  row(3, "Close NinetyFive", fig(10h, 6h + 30min, 10h)),
	  row(4, "Close NinetyTwo", fig(10h, 6h + 48min, 10h)),
	  row(5, "Cannot Reach", fig(10h, 1h, 1h)),
	  row(6, "No Meetings", fig(0s, 0s, 0s)),
	  row(7, "Track Sixty", fig(10h, 6h, 100h)),
	  row(8, "Met Abe", fig(10h, 9h, 1h)),
	};
	CHECK(rows[0].s == standing::met);
	CHECK(rows[1].s == standing::on_track);
	CHECK(rows[2].s == standing::close);
	CHECK(attendance::needs_percent(rows[2].f, threshold) == 95);
	CHECK(rows[3].s == standing::close);
	CHECK(attendance::needs_percent(rows[3].f, threshold) == 92);
	CHECK(rows[4].s == standing::cant_reach);
	CHECK(rows[5].s == standing::no_meetings);
	CHECK(rows[6].s == standing::on_track);

	attendance::sort_worst_first(rows, threshold);
	std::vector<long long> order;
	for(const auto& r: rows)
	{
		order.push_back(r.user_id);
	}
	CHECK(order == std::vector<long long>{5, 3, 4, 7, 2, 8, 1, 6});
}

TEST_CASE("lettering: worst first puts no figure yet after a low one", "[lettering]")
{
	const int threshold = 80;
	auto      row       = [](long long id, std::string name, figures f) {
    return attendance::risk_row{
		             .user_id = id, .name = std::move(name), .f = f, .s = attendance::standing_of(f, threshold)};
	};
	std::vector<attendance::risk_row> rows{row(1, "Amy", fig(0s, 0s, 9h)), row(2, "Zed", fig(10h, 8h, 5h)),
	                                       row(3, "Did Not", fig(10h, 1h, 0s))};
	CHECK(rows[0].s == standing::on_track);
	CHECK(rows[1].s == standing::on_track);
	CHECK(rows[2].s == standing::not_met);
	attendance::sort_worst_first(rows, threshold);
	CHECK(rows[0].user_id == 3);
	CHECK(rows[1].user_id == 2);
	CHECK(rows[2].user_id == 1);
}

TEST_CASE("lettering: credit_for gives an open visit nothing before the meeting ends", "[lettering]")
{
	const auto w   = attendance::window_of(usual(), chicago());
	const auto day = attendance::derive_day(the_day, {terminal(1, at(14h, 50min))}, at(16h), chicago());
	REQUIRE(day.open);
	CHECK(attendance::credit_for(w, day, at(16h)).credited == 0s);
	CHECK_FALSE(attendance::credit_for(w, day, at(16h)).needs_sign_out);
	CHECK(attendance::credit_for(w, day, at(18h)).credited == 3h);
}

TEST_CASE("lettering: standing counts come Close first, zeros left out", "[lettering]")
{
	using pairs        = std::vector<std::pair<standing, int>>;
	const auto counted = attendance::standing_counts(
	  {standing::on_track, standing::close, standing::met, standing::close, standing::cant_reach});
	CHECK(counted ==
	      pairs{{standing::close, 2}, {standing::cant_reach, 1}, {standing::on_track, 1}, {standing::met, 1}});
	CHECK(attendance::at_risk_drawn_open(counted));
	CHECK_FALSE(attendance::at_risk_drawn_open(pairs{{standing::on_track, 3}, {standing::cant_reach, 1}}));
	CHECK(attendance::standing_counts({}).empty());
	CHECK(attendance::standing_counts({standing::no_meetings, standing::not_met, standing::not_met}) ==
	      pairs{{standing::not_met, 2}, {standing::no_meetings, 1}});
}

namespace
{
	using attendance::extra_credit;
	using attendance::extra_result;

	extra_credit window_on(long long id, year_month_day day, minutes start, minutes end)
	{
		return extra_credit{.id = id, .day = day, .start = start, .end = end};
	}

	std::vector<extra_result> extras(const std::vector<extra_credit>& windows, const std::vector<meeting>& meetings,
	                                 const std::vector<entry_view>& entries, sys_seconds now,
	                                 year_month_day from = the_day)
	{
		return attendance::extra_results_for(windows, meetings, from, entries, now, chicago());
	}
} // namespace

TEST_CASE("lettering: extra credit outside every meeting credits the visit's overlap", "[lettering]")
{
	const auto r = extras({window_on(1, the_day, 16h, 18h)}, {},
	                      {terminal(1, at(16h, 30min)), terminal(2, at(17h, 45min))}, next_morning());
	REQUIRE(r.size() == 1);
	CHECK(r[0].phase == meeting_phase::ended);
	CHECK(r[0].earned == 75min);
	CHECK_FALSE(r[0].needs_sign_out);
}

TEST_CASE("lettering: extra credit leaves out the time inside a meeting", "[lettering]")
{
	const auto r = extras({window_on(1, the_day, 16h, 18h)}, {meeting_on(1, the_day, 15h, 17h)},
	                      {terminal(1, at(15h)), terminal(2, at(18h))}, next_morning());
	REQUIRE(r.size() == 1);
	CHECK(r[0].earned == 60min);
}

TEST_CASE("lettering: window wholly inside a later meeting earns nothing", "[lettering]")
{
	const auto r = extras({window_on(1, the_day, 16h, 18h)}, {meeting_on(7, the_day, 15h, 19h)},
	                      {terminal(1, at(15h)), terminal(2, at(19h))}, next_morning());
	REQUIRE(r.size() == 1);
	CHECK(r[0].earned == 0s);
}

TEST_CASE("lettering: overlapping windows count once", "[lettering]")
{
	const auto r = extras({window_on(2, the_day, 17h, 19h), window_on(1, the_day, 16h, 18h)}, {},
	                      {terminal(1, at(16h)), terminal(2, at(19h))}, next_morning());
	REQUIRE(r.size() == 2);
	CHECK(r[0].w.id == 1);
	CHECK(r[0].earned == 120min);
	CHECK(r[1].w.id == 2);
	CHECK(r[1].earned == 60min);
}

TEST_CASE("lettering: a forgotten sign-out earns nothing and marks the window", "[lettering]")
{
	const auto r = extras({window_on(1, the_day, 16h, 18h)}, {}, {terminal(1, at(16h, 10min))}, next_morning());
	REQUIRE(r.size() == 1);
	CHECK(r[0].earned == 0s);
	CHECK(r[0].needs_sign_out);
}

TEST_CASE("lettering: an open visit earns up to the window's end only once it has ended", "[lettering]")
{
	const std::vector<entry_view> arrived{terminal(1, at(16h))};
	const auto                    during = extras({window_on(1, the_day, 16h, 18h)}, {}, arrived, at(17h));
	REQUIRE(during.size() == 1);
	CHECK(during[0].phase == meeting_phase::in_progress);
	CHECK(during[0].earned == 0s);
	CHECK_FALSE(during[0].needs_sign_out);

	const auto after = extras({window_on(1, the_day, 16h, 18h)}, {}, arrived, at(18h, 30min));
	REQUIRE(after.size() == 1);
	CHECK(after[0].phase == meeting_phase::ended);
	CHECK(after[0].earned == 120min);
}

TEST_CASE("lettering: a window in progress earns nothing and is not credited", "[lettering]")
{
	// A meeting that has ended, then a window under way at 17:00 holding a
	// whole visit already (16:00 to 16:30).
	const auto                    m = meeting_on(1, the_day, 13h, 14h);
	const std::vector<entry_view> entries{terminal(1, at(13h)), terminal(2, at(14h)), terminal(3, at(16h)),
	                                      terminal(4, at(16h, 30min))};
	const auto                    now = at(17h);
	const auto                    ex  = extras({window_on(1, the_day, 16h, 18h)}, {m}, entries, now);
	REQUIRE(ex.size() == 1);
	CHECK(ex[0].phase == meeting_phase::in_progress);
	CHECK(ex[0].earned == 0s);
	CHECK_FALSE(ex[0].needs_sign_out);
	const auto results = attendance::results_for({m}, the_day, entries, now, chicago());
	const auto f       = attendance::figures_of(results, ex);
	CHECK(f.extra_credited == 0s);
	CHECK(f.credited == 1h);
	CHECK(f == attendance::figures_of(results));
}

TEST_CASE("lettering: a window before the from date is left out", "[lettering]")
{
	const year_month_day next_day{sys_days{the_day} + days{1}};
	const auto r = extras({window_on(1, the_day, 16h, 18h)}, {}, {terminal(1, at(16h)), terminal(2, at(18h))},
	                      next_morning(), next_day);
	CHECK(r.empty());
}

TEST_CASE("lettering: a window across the autumn change is its real length", "[lettering]")
{
	constexpr year_month_day change = 2026y / November / 1;
	const auto               r      = extras({window_on(1, change, 30min, 2h + 30min)}, {},
	                                         {terminal(1, at(change, 0h)), terminal(2, at(change, 3h))}, at(change, 12h), change);
	REQUIRE(r.size() == 1);
	CHECK(r[0].window.end - r[0].window.start == 3h);
	CHECK(r[0].earned == 3h);
}

TEST_CASE("lettering: a window across the spring change is its real length", "[lettering]")
{
	// 1:30 am to 3:30 am on the night the clocks go forward is one hour.
	constexpr year_month_day change = 2027y / March / 14;
	const auto               r      = extras({window_on(1, change, 1h + 30min, 3h + 30min)}, {},
	                                         {terminal(1, at(change, 1h)), terminal(2, at(change, 4h))}, at(change, 12h), change);
	REQUIRE(r.size() == 1);
	CHECK(r[0].window.end - r[0].window.start == 1h);
	CHECK(r[0].earned == 1h);
}

TEST_CASE("lettering: figures with extra credit can pass 100 percent and are Met", "[lettering]")
{
	const auto                    m = meeting_on(1, the_day, 15h, 16h);
	const std::vector<entry_view> entries{terminal(1, at(15h)), terminal(2, at(16h)), terminal(3, at(17h)),
	                                      terminal(4, at(18h))};
	const auto results = attendance::results_for({m}, the_day, entries, next_morning(), chicago());
	const auto ex      = extras({window_on(1, the_day, 17h, 18h)}, {m}, entries, next_morning());
	const auto f       = attendance::figures_of(results, ex);
	CHECK(f.credited == 2h);
	CHECK(f.scheduled_so_far == 1h);
	CHECK(f.extra_credited == 1h);
	CHECK(attendance::so_far_percent(f) == 200);
	CHECK(attendance::standing_of(f, 80) == standing::met);
}

TEST_CASE("lettering: extra credit never raises scheduled time", "[lettering]")
{
	const auto                    m = meeting_on(1, the_day, 15h, 16h);
	const std::vector<entry_view> entries{terminal(1, at(15h)), terminal(2, at(16h)), terminal(3, at(17h)),
	                                      terminal(4, at(18h))};
	const auto results = attendance::results_for({m}, the_day, entries, next_morning(), chicago());
	const auto ex      = extras({window_on(1, the_day, 17h, 18h)}, {m}, entries, next_morning());
	const auto with    = attendance::figures_of(results, ex);
	const auto without = attendance::figures_of(results);
	CHECK(with.scheduled_so_far == without.scheduled_so_far);
	CHECK(with.still_to_come == without.still_to_come);
	CHECK(attendance::figures_of(results, {}) == without);
}

TEST_CASE("lettering: running percent takes extra credit at the next ended meeting", "[lettering]")
{
	const year_month_day          day1 = the_day;
	const year_month_day          day2{sys_days{the_day} + days{1}};
	const year_month_day          day3{sys_days{the_day} + days{2}};
	const std::vector<meeting>    meetings{meeting_on(1, day1, 15h, 16h), meeting_on(2, day3, 15h, 16h)};
	const std::vector<entry_view> entries{
	  terminal(1, at(day1, 15h)), terminal(2, at(day1, 15h, 30min)), terminal(3, at(day2, 15h)),
	  terminal(4, at(day2, 16h)), terminal(5, at(day3, 15h)),        terminal(6, at(day3, 15h, 30min)),
	};
	const auto now     = at(day3, 24h + 9h);
	const auto results = attendance::results_for(meetings, day1, entries, now, chicago());
	const auto ex      = extras({window_on(1, day2, 15h, 16h)}, meetings, entries, now, day1);
	REQUIRE(ex.size() == 1);
	CHECK(ex[0].earned == 1h);
	const std::vector<std::optional<int>> expected{50, 100};
	CHECK(attendance::running_percent(results, ex) == expected);
	CHECK(attendance::running_percent(results, {}) == attendance::running_percent(results));
}

TEST_CASE("lettering: running percent takes extra credit after the last ended meeting at that meeting",
          "[lettering]")
{
	const year_month_day          day1 = the_day;
	const year_month_day          day2{sys_days{the_day} + days{1}};
	const year_month_day          day3{sys_days{the_day} + days{2}};
	const year_month_day          day4{sys_days{the_day} + days{3}};
	const std::vector<meeting>    meetings{meeting_on(1, day1, 15h, 16h), meeting_on(2, day2, 15h, 16h),
                                      meeting_on(3, day4, 15h, 16h)};
	const std::vector<entry_view> entries{
	  terminal(1, at(day1, 15h)), terminal(2, at(day1, 15h, 30min)), terminal(3, at(day2, 15h)),
	  terminal(4, at(day2, 16h)), terminal(5, at(day3, 15h)),        terminal(6, at(day3, 16h)),
	};
	// Day 3's evening: the window has ended, day 4's meeting is to come.
	const auto now     = at(day3, 20h);
	const auto results = attendance::results_for(meetings, day1, entries, now, chicago());
	const auto ex      = extras({window_on(1, day3, 15h, 16h)}, meetings, entries, now, day1);
	REQUIRE(ex.size() == 1);
	CHECK(ex[0].earned == 1h);
	// (30 min + 1 h + 1 h) / 2 h at day 2's point.
	const std::vector<std::optional<int>> expected{50, 125, std::nullopt};
	CHECK(attendance::running_percent(results, ex) == expected);
}

TEST_CASE("lettering: the days a schedule's reads cover take in its windows", "[lettering]")
{
	using attendance::day_span;
	using attendance::days_spanned;
	using attendance::extra_credit;
	using attendance::meeting;
	const std::vector<meeting> meetings{meeting{.id = 1, .day = 2026y / November / 16, .start = 15h, .end = 18h},
	                                    meeting{.id = 2, .day = 2026y / November / 20, .start = 15h, .end = 18h}};
	const std::vector<extra_credit> before{
	  extra_credit{.id = 9, .day = 2026y / November / 14, .start = 10h, .end = 12h}};
	const std::vector<extra_credit> after{
	  extra_credit{.id = 9, .day = 2026y / November / 21, .start = 10h, .end = 12h}};

	CHECK(days_spanned({}, {}) == std::nullopt);
	CHECK(days_spanned(meetings, {}) == day_span{.first = 2026y / November / 16, .last = 2026y / November / 20});
	CHECK(days_spanned(meetings, before) == day_span{.first = 2026y / November / 14, .last = 2026y / November / 20});
	CHECK(days_spanned(meetings, after) == day_span{.first = 2026y / November / 16, .last = 2026y / November / 21});
	CHECK(days_spanned({}, after) == day_span{.first = 2026y / November / 21, .last = 2026y / November / 21});
	// Grown from what an earlier schedule spanned.
	CHECK(days_spanned({}, before, day_span{.first = 2026y / December / 1, .last = 2026y / December / 3}) ==
	      day_span{.first = 2026y / November / 14, .last = 2026y / December / 3});
}
