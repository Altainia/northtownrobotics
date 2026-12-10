#include <catch2/catch_test_macros.hpp>

#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

#include <optional>

#include "mail/scheduler.hpp"

namespace
{
	Wt::WDateTime at(int year, int month, int day, int hour, int minute)
	{
		return Wt::WDateTime{Wt::WDate{year, month, day}, Wt::WTime{hour, minute}};
	}

	// 07:30 in minutes from midnight — the default digest time.
	constexpr int half_seven = 7 * 60 + 30;
} // namespace

TEST_CASE("a recipient who has never had a digest is due once their time has passed")
{
	// Never-sent is nullopt, not the epoch: a brand-new recipient is due at
	// their next chosen time, not owed all of recorded history.
	CHECK(mail::is_due(at(2026, 3, 2, 7, 30), half_seven, std::nullopt));
	CHECK(mail::is_due(at(2026, 3, 2, 9, 0), half_seven, std::nullopt));
}

TEST_CASE("a recipient is not due before their chosen time")
{
	CHECK_FALSE(mail::is_due(at(2026, 3, 2, 7, 15), half_seven, std::nullopt));
	CHECK_FALSE(mail::is_due(at(2026, 3, 2, 0, 1), half_seven, std::nullopt));
}

TEST_CASE("a recipient already sent today is not due again today")
{
	// The property that stops a 15-minute tick sending four digests an hour.
	const auto sent_today = at(2026, 3, 2, 7, 30);

	CHECK_FALSE(mail::is_due(at(2026, 3, 2, 7, 45), half_seven, sent_today));
	CHECK_FALSE(mail::is_due(at(2026, 3, 2, 23, 59), half_seven, sent_today));
}

TEST_CASE("a recipient sent yesterday is due again at today's time")
{
	const auto sent_yesterday = at(2026, 3, 1, 7, 30);

	CHECK_FALSE(mail::is_due(at(2026, 3, 2, 7, 15), half_seven, sent_yesterday));
	CHECK(mail::is_due(at(2026, 3, 2, 7, 30), half_seven, sent_yesterday));
}

TEST_CASE("a digest missed while the site was down goes out late, not never")
{
	// The reason 'due' is derived from the watermark instead of from a timer
	// firing. The site was down across 07:30 and came back at 11:00; the
	// digest is still owed.
	const auto sent_yesterday = at(2026, 3, 1, 7, 30);

	CHECK(mail::is_due(at(2026, 3, 2, 11, 0), half_seven, sent_yesterday));
}

TEST_CASE("an evening recipient and a morning recipient are due at different times")
{
	constexpr int six_pm       = 18 * 60;
	const auto    morning_only = at(2026, 3, 2, 8, 0);

	CHECK(mail::is_due(morning_only, half_seven, std::nullopt));
	CHECK_FALSE(mail::is_due(morning_only, six_pm, std::nullopt));

	const auto evening = at(2026, 3, 2, 18, 0);
	CHECK(mail::is_due(evening, six_pm, std::nullopt));
}

TEST_CASE("the tick is coarse enough that the preference cannot promise more than it delivers")
{
	// The preference is offered on the quarter hour because the tick is
	// quarter-hourly. Asserted so the two cannot drift apart silently.
	CHECK(mail::tick_minutes == 15);
	CHECK(60 % mail::tick_minutes == 0);
}

TEST_CASE("to_local converts a known UTC instant to the expected wall-clock time")
{
	// 12:00 UTC on 2 March 2026 (no DST ambiguity at noon) is 06:00 in
	// America/Chicago, which is UTC-6 in March. If this ever comes back
	// equal to the UTC input, to_local has silently become an identity
	// function again — exactly finding 1's bug.
	const auto utc   = at(2026, 3, 2, 12, 0);
	const auto local = mail::to_local(utc, "America/Chicago");

	CHECK(local.date() == Wt::WDate{2026, 3, 2});
	CHECK(local.time() == Wt::WTime{6, 0});
	CHECK(local != utc);
}

TEST_CASE("to_local round-trips: converting to UTC's own zone changes nothing")
{
	const auto utc = at(2026, 3, 2, 12, 0);
	CHECK(mail::to_local(utc, "UTC") == utc);
}

TEST_CASE("to_local falls back to the input unchanged for a bogus zone name")
{
	// An unknown zone, or a build with no tzdata: this must not throw and
	// must not guess, because a guess (e.g. UTC) is silently wrong by some
	// hours, and this function feeds a sending thread that must not die over
	// a configuration typo.
	const auto utc = at(2026, 3, 2, 12, 0);
	CHECK(mail::to_local(utc, "Not/A_Real_Zone") == utc);
}
