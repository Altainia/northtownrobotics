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
	constexpr int six_pm = 18 * 60;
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
