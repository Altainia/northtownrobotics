#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <vector>

#include "attendance/team_clock.hpp"
#include "attendance/visits.hpp"

namespace
{
	using namespace std::chrono;
	using namespace std::chrono_literals;
	using attendance::entry_view;

	const time_zone* chicago()
	{
		return locate_zone("America/Chicago");
	}

	constexpr year_month_day the_day = 2026y / November / 25;

	// A local wall-clock time on `the_day` in Chicago, as an instant.
	sys_seconds at(hours h, minutes m = 0min, seconds s = 0s)
	{
		return chicago()->to_sys(local_days{the_day} + h + m + s);
	}

	// Long after the day has ended, and during it.
	sys_seconds after_midnight()
	{
		return at(24h + 9h);
	}
	sys_seconds during_day()
	{
		return at(21h);
	}

	entry_view terminal(long long id, sys_seconds when)
	{
		return entry_view{.id = id, .at = when};
	}

	entry_view correction(long long id, sys_seconds when)
	{
		return entry_view{.id = id, .at = when, .terminal = false};
	}

	entry_view voided(long long id, sys_seconds when)
	{
		return entry_view{.id = id, .at = when, .voided = true};
	}
} // namespace

TEST_CASE("two entries make one visit")
{
	const auto record = attendance::derive_day(the_day, {terminal(1, at(15h)), terminal(2, at(18h, 30min))},
	                                           after_midnight(), chicago());
	REQUIRE(record.visits.size() == 1);
	CHECK(record.visits[0].arrived == at(15h));
	CHECK(record.visits[0].left == at(18h, 30min));
	CHECK(record.counted == 3h + 30min);
	CHECK_FALSE(record.forgot_sign_out);
	CHECK_FALSE(record.open);
	CHECK(record.day == the_day);
}

TEST_CASE("four entries make two visits")
{
	const auto record = attendance::derive_day(
	  the_day, {terminal(1, at(7h)), terminal(2, at(8h)), terminal(3, at(15h)), terminal(4, at(17h))},
	  after_midnight(), chicago());
	REQUIRE(record.visits.size() == 2);
	CHECK(record.visits[0].arrived == at(7h));
	CHECK(record.visits[0].left == at(8h));
	CHECK(record.visits[1].arrived == at(15h));
	CHECK(record.visits[1].left == at(17h));
	CHECK(record.counted == 3h);
}

TEST_CASE("three entries before midnight leave the visit open, with nothing counted for it")
{
	const auto record = attendance::derive_day(
	  the_day, {terminal(1, at(7h)), terminal(2, at(8h)), terminal(3, at(15h))}, during_day(), chicago());
	CHECK(record.open);
	CHECK_FALSE(record.forgot_sign_out);
	REQUIRE(record.visits.size() == 2);
	CHECK(record.visits[1].arrived == at(15h));
	CHECK_FALSE(record.visits[1].left.has_value());
	CHECK(record.counted == 1h);

	// One second before the day ends it is still open.
	const auto [start, end] = attendance::day_bounds(the_day, chicago());
	CHECK(attendance::derive_day(the_day, {terminal(1, at(15h))}, end - 1s, chicago()).open);
}

TEST_CASE("three entries after midnight give forgot_sign_out, with nothing counted for it")
{
	const auto record = attendance::derive_day(
	  the_day, {terminal(1, at(7h)), terminal(2, at(8h)), terminal(3, at(15h))}, after_midnight(), chicago());
	CHECK(record.forgot_sign_out);
	CHECK_FALSE(record.open);
	REQUIRE(record.visits.size() == 2);
	CHECK_FALSE(record.visits[1].left.has_value());
	CHECK(record.counted == 1h);

	// Midnight itself has passed.
	const auto [start, end] = attendance::day_bounds(the_day, chicago());
	CHECK(attendance::derive_day(the_day, {terminal(1, at(15h))}, end, chicago()).forgot_sign_out);
}

TEST_CASE("a second entry within 60 s is a double press and is ignored")
{
	const auto record =
	  attendance::derive_day(the_day, {terminal(1, at(15h)), terminal(2, at(15h, 0min, 40s)), terminal(3, at(18h))},
	                         after_midnight(), chicago());
	REQUIRE(record.visits.size() == 1);
	CHECK(record.visits[0].arrived == at(15h));
	CHECK(record.visits[0].left == at(18h));
	CHECK_FALSE(record.forgot_sign_out);

	// 60 s exactly is still a double press; 61 s is a real second entry.
	CHECK(attendance::derive_day(the_day, {terminal(1, at(15h)), terminal(2, at(15h, 1min))}, after_midnight(),
	                             chicago())
	        .forgot_sign_out);
	const auto apart = attendance::derive_day(the_day, {terminal(1, at(15h)), terminal(2, at(15h, 1min, 1s))},
	                                          after_midnight(), chicago());
	CHECK_FALSE(apart.forgot_sign_out);
	CHECK(apart.counted == 61s);

	// A dropped press is not the "previous" entry either: 0 s, 50 s and
	// 100 s keep the first and the third.
	const auto chain = attendance::derive_day(
	  the_day, {terminal(1, at(15h)), terminal(2, at(15h, 0min, 50s)), terminal(3, at(15h, 1min, 40s))},
	  after_midnight(), chicago());
	CHECK(chain.counted == 100s);
}

TEST_CASE("a voided middle entry re-pairs the rest")
{
	// Without the void: 15:00–16:00 and an unpaired 17:00. With 16:00 set
	// aside: 15:00–17:00.
	const auto record = attendance::derive_day(
	  the_day, {terminal(1, at(15h)), voided(2, at(16h)), terminal(3, at(17h))}, after_midnight(), chicago());
	REQUIRE(record.visits.size() == 1);
	CHECK(record.visits[0].arrived == at(15h));
	CHECK(record.visits[0].left == at(17h));
	CHECK(record.counted == 2h);
	CHECK_FALSE(record.forgot_sign_out);

	// A voided entry is never "previous": 15:00 voided, 15:00:30 counts.
	const auto after_void =
	  attendance::derive_day(the_day, {voided(1, at(15h)), terminal(2, at(15h, 0min, 30s)), terminal(3, at(16h))},
	                         after_midnight(), chicago());
	REQUIRE(after_void.visits.size() == 1);
	CHECK(after_void.visits[0].arrived == at(15h, 0min, 30s));
}

TEST_CASE("a correction entry is never the previous entry for the double-press rule")
{
	// A coach adds the 15:00 arrival; the terminal's own press 30 s later
	// still counts, as a departure.
	const auto record = attendance::derive_day(the_day, {correction(1, at(15h)), terminal(2, at(15h, 0min, 30s))},
	                                           after_midnight(), chicago());
	REQUIRE(record.visits.size() == 1);
	CHECK(record.visits[0].left == at(15h, 0min, 30s));
	CHECK(record.counted == 30s);

	// And a correction close behind a terminal entry is not a double press
	// itself: the rule is for terminal entries.
	const auto added = attendance::derive_day(the_day, {terminal(1, at(15h)), correction(2, at(15h, 0min, 30s))},
	                                          after_midnight(), chicago());
	CHECK(added.counted == 30s);

	// Measured from the terminal entry before the correction: 15:00 counts,
	// the 15:00:20 correction counts, 15:00:40 is within 60 s of 15:00.
	const auto between = attendance::derive_day(
	  the_day, {terminal(1, at(15h)), correction(2, at(15h, 0min, 20s)), terminal(3, at(15h, 0min, 40s))},
	  after_midnight(), chicago());
	CHECK(between.counted == 20s);
	CHECK_FALSE(between.forgot_sign_out);
}

TEST_CASE("entries given out of order are sorted")
{
	const auto record = attendance::derive_day(
	  the_day, {terminal(4, at(17h)), terminal(1, at(7h)), terminal(3, at(15h)), terminal(2, at(8h))},
	  after_midnight(), chicago());
	REQUIRE(record.visits.size() == 2);
	CHECK(record.visits[0].arrived == at(7h));
	CHECK(record.visits[0].left == at(8h));
	CHECK(record.visits[1].arrived == at(15h));
	CHECK(record.visits[1].left == at(17h));
}

TEST_CASE("entries from another day are left out")
{
	const auto record = attendance::derive_day(
	  the_day, {terminal(1, at(-1h)), terminal(2, at(15h)), terminal(3, at(16h)), terminal(4, at(24h + 1h))},
	  after_midnight(), chicago());
	REQUIRE(record.visits.size() == 1);
	CHECK(record.visits[0].arrived == at(15h));
	CHECK_FALSE(record.forgot_sign_out);
}

TEST_CASE("a visit across the spring-forward DST change is measured in real elapsed time")
{
	// 2026-03-08 in Chicago: 01:30 CST to 03:30 CDT reads as two hours on
	// the wall and is one hour of real time.
	constexpr year_month_day spring = 2026y / March / 8;
	const auto               arrive = sys_days{spring} + 7h + 30min; // 01:30 CST
	const auto               leave  = sys_days{spring} + 8h + 30min; // 03:30 CDT
	const auto               record = attendance::derive_day(spring, {terminal(1, arrive), terminal(2, leave)},
	                                                         sys_days{spring} + 24h * 2, chicago());
	REQUIRE(record.visits.size() == 1);
	CHECK(record.counted == 1h);

	// The last minute of that 23-hour day is still in it; the night's
	// 23:30 CDT departure pairs with an arrival that morning.
	const auto late = attendance::derive_day(
	  spring, {terminal(1, sys_days{spring} + 6h + 30min), terminal(2, sys_days{spring} + 24h + 4h + 30min)},
	  sys_days{spring} + 24h * 2, chicago());
	REQUIRE(late.visits.size() == 1);
	CHECK(late.counted == 22h);
}

TEST_CASE("counting_entries says which entries start and end a visit")
{
	const auto counted = attendance::counting_entries(
	  the_day, {terminal(1, at(15h)), terminal(2, at(15h, 0min, 30s)), voided(3, at(16h)), terminal(4, at(18h))},
	  chicago());
	REQUIRE(counted.size() == 2);
	CHECK(counted[0].id == 1);
	CHECK(counted[0].arrival);
	CHECK(counted[1].id == 4);
	CHECK_FALSE(counted[1].arrival);
}

TEST_CASE("sum: hours from paired visits, days attended, and unknown days")
{
	attendance::day_record two_hours{.day = the_day, .visits = {{}}, .counted = 2h};
	attendance::day_record forgot{.day = 2026y / November / 26, .visits = {{}}, .forgot_sign_out = true};
	attendance::day_record forgot_with_hours{
	  .day = 2026y / November / 27, .visits = {{}, {}}, .forgot_sign_out = true, .counted = 1h};
	attendance::day_record open{.day = 2026y / November / 28, .visits = {{}}, .open = true};
	attendance::day_record empty{.day = 2026y / November / 29};

	const auto t = attendance::sum({two_hours, forgot, forgot_with_hours, open, empty});
	CHECK(t.hours == 3h);
	CHECK(t.days == 4);
	CHECK(t.unknown_days == 2);

	CHECK(attendance::sum({}).days == 0);
}

TEST_CASE("derive_days builds every local day the entries touch, oldest first, a voided-only day included")
{
	const auto              next_day = [](hours h) { return chicago()->to_sys(local_days{the_day} + days{1} + h); };
	std::vector<entry_view> entries{
	  terminal(5, next_day(16h)),
	  terminal(1, at(15h)),
	  terminal(2, at(18h)),
	  // 23:30 local is still the_day, though it is the next day in UTC.
	  terminal(3, at(23h, 30min)),
	  entry_view{.id = 9, .at = chicago()->to_sys(local_days{the_day} + days{3} + 15h), .voided = true},
	};

	const auto got = attendance::derive_days(entries, next_day(48h), chicago());
	REQUIRE(got.size() == 3);
	CHECK(got[0].day == the_day);
	CHECK(got[0].counted == 3h);
	CHECK(got[0].forgot_sign_out);
	CHECK(got[1].day == year_month_day{local_days{the_day} + days{1}});
	CHECK(got[1].forgot_sign_out);
	// A day whose only entry was set aside is still a day on the record, with
	// no visit on it and nothing counted.
	CHECK(got[2].day == year_month_day{local_days{the_day} + days{3}});
	CHECK(got[2].visits.empty());
	CHECK_FALSE(got[2].forgot_sign_out);

	const auto totals = attendance::sum(got);
	CHECK(totals.days == 2);
	CHECK(totals.unknown_days == 2);
	CHECK(totals.hours == 3h);

	CHECK(attendance::derive_days({}, next_day(0h), chicago()).empty());
}

// ── label_entries: what each entry on a day was (attendance display spec) ─

TEST_CASE("label_entries: sign-ins and sign-outs in time order, a double press within 60 s pressed again")
{
	const auto got = attendance::label_entries(the_day,
	                                           {terminal(2, at(17h, 57min, 30s)), terminal(1, at(17h, 57min)),
	                                            terminal(3, at(19h, 59min)),
	                                            // Another day's entry is left out.
	                                            terminal(4, at(24h + 15h))},
	                                           chicago(), {}, {});
	REQUIRE(got.size() == 3);
	CHECK(got[0].id == 1);
	CHECK(got[0].at == at(17h, 57min));
	CHECK(got[0].kind == attendance::entry_kind::signed_in);
	CHECK_FALSE(got[0].correction);
	CHECK(got[1].id == 2);
	CHECK(got[1].kind == attendance::entry_kind::pressed_again);
	CHECK(got[2].id == 3);
	CHECK(got[2].kind == attendance::entry_kind::signed_out);
}

TEST_CASE("label_entries: a set-aside entry carries its reason, and the rest pair without it")
{
	const auto got =
	  attendance::label_entries(the_day, {terminal(1, at(15h)), voided(2, at(16h)), terminal(3, at(18h))}, chicago(),
	                            {}, {{2, "Pressed for a friend"}});
	REQUIRE(got.size() == 3);
	CHECK(got[0].kind == attendance::entry_kind::signed_in);
	CHECK(got[1].kind == attendance::entry_kind::set_aside);
	CHECK(got[1].reason == "Pressed for a friend");
	CHECK(got[2].kind == attendance::entry_kind::signed_out);
	CHECK(got[0].reason.empty());
}

TEST_CASE("label_entries: a correction says who added it")
{
	const auto got = attendance::label_entries(the_day, {terminal(1, at(17h, 57min)), correction(7, at(20h, 25min))},
	                                           chicago(), {{7, "Coach Rivera"}}, {});
	REQUIRE(got.size() == 2);
	CHECK(got[1].id == 7);
	CHECK(got[1].kind == attendance::entry_kind::signed_out);
	CHECK(got[1].correction);
	CHECK(got[1].added_by == "Coach Rivera");
	CHECK(got[0].added_by.empty());
}
