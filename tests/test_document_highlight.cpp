#include <catch2/catch_test_macros.hpp>

#include <Wt/WDateTime.h>

#include <chrono>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "auth/capability.hpp"
#include "auth/role.hpp"
#include "auth/session_data.hpp"
#include "documents/document.hpp"
#include "documents/highlight.hpp"

// The highlight's read rules (spec 2026-12-15-document-highlights-design.md):
// when a choice ends, whether a document is highlighted now, and what a
// viewer is listed, counted and not yet shown. Pure: no database.

namespace
{
	using namespace std::chrono_literals;
	using documents::highlight_choice;
	using documents::highlight_refusal;
	using documents::span_unit;
	using std::chrono::sys_seconds;

	sys_seconds at(std::chrono::sys_days day, std::chrono::seconds time = 0s)
	{
		return sys_seconds{day} + time;
	}

	// 2027-03-10, 18:00 UTC: noon in Chicago, the same calendar day there.
	const sys_seconds now_utc = at(std::chrono::sys_days{std::chrono::year{2027} / 3 / 10}, 18h);

	const std::chrono::time_zone* chicago()
	{
		return std::chrono::locate_zone("America/Chicago");
	}

	sys_seconds day_start(int y, unsigned m, unsigned d)
	{
		return sys_seconds{std::chrono::sys_days{std::chrono::year{y} / m / d}};
	}

	Wt::WDateTime wt(sys_seconds s)
	{
		return Wt::WDateTime::fromTimePoint(s);
	}

	highlight_choice for_span(int count, span_unit unit)
	{
		return {.how = highlight_choice::kind::for_span, .count = count, .unit = unit, .until_date = {}};
	}

	highlight_choice until(std::string date)
	{
		return {.how = highlight_choice::kind::until, .count = 0, .unit = span_unit::days, .until_date = date};
	}

	auth::session_data viewer(auth::role r, long long id = 1)
	{
		auth::session_data s;
		s.logged_in    = true;
		s.user_id      = id;
		s.user_role    = r;
		s.capabilities = auth::capabilities_for(r);
		return s;
	}

	constexpr auto students = documents::role_bit(auth::role::student);
	constexpr auto parents  = documents::role_bit(auth::role::parent);
	constexpr auto coaches  = documents::role_bit(auth::role::coach);

	// A document highlighted at `since` (indefinitely), for `roles`.
	documents::document_entry highlighted(long long id, std::string title, documents::role_set roles,
	                                      sys_seconds since)
	{
		documents::document_entry d;
		d.id             = id;
		d.title          = std::move(title);
		d.roles          = roles;
		d.highlighted_at = wt(since);
		return d;
	}

	documents::highlight_role_entry reached(long long doc, auth::role r, sys_seconds since, long long by = 99)
	{
		return {.document_id = doc, .role = r, .since = wt(since), .by_user_id = by};
	}

	const sys_seconds monday = day_start(2027, 3, 1);
	const sys_seconds later  = day_start(2027, 3, 5);
	const sys_seconds now    = day_start(2027, 3, 10);
} // namespace

TEST_CASE("document_highlight: Indefinitely has no end", "[document_highlight]")
{
	const auto end = documents::highlight_end(highlight_choice{}, now_utc, chicago());
	REQUIRE(end.has_value());
	CHECK_FALSE(end->has_value());
}

TEST_CASE("document_highlight: For a span ends at the end of the day that many days ahead", "[document_highlight]")
{
	// Chicago is on CST (UTC-6) through 2027-03-13.
	const auto two_days = documents::highlight_end(for_span(2, span_unit::days), now_utc, chicago());
	REQUIRE(two_days.has_value());
	REQUIRE(two_days->has_value());
	CHECK(**two_days == day_start(2027, 3, 13) + 6h);

	// A week is seven days; Chicago is on CDT (UTC-5) by then.
	const auto a_week = documents::highlight_end(for_span(1, span_unit::weeks), now_utc, chicago());
	REQUIRE(a_week.has_value());
	REQUIRE(a_week->has_value());
	CHECK(**a_week == day_start(2027, 3, 18) + 5h);
}

TEST_CASE("document_highlight: with no team zone the day is UTC's", "[document_highlight]")
{
	const auto two_days = documents::highlight_end(for_span(2, span_unit::days), now_utc, nullptr);
	REQUIRE(two_days.has_value());
	REQUIRE(two_days->has_value());
	CHECK(**two_days == day_start(2027, 3, 13));

	const auto until_day = documents::highlight_end(until("2027-03-14"), now_utc, nullptr);
	REQUIRE(until_day.has_value());
	CHECK(**until_day == day_start(2027, 3, 15));

	// 23:30 UTC is still the 10th in UTC (and already past it nowhere).
	const auto late = documents::highlight_end(until("2027-03-10"), now_utc + 5h + 30min, nullptr);
	REQUIRE(late.has_value());
	CHECK(**late == day_start(2027, 3, 11));
}

TEST_CASE("document_highlight: Until today is accepted and ends tonight, local", "[document_highlight]")
{
	const auto end = documents::highlight_end(until("2027-03-10"), now_utc, chicago());
	REQUIRE(end.has_value());
	REQUIRE(end->has_value());
	CHECK(**end == day_start(2027, 3, 11) + 6h);

	// 03:00 UTC on the 11th is still the evening of the 10th in Chicago.
	const auto evening = documents::highlight_end(until("2027-03-10"), day_start(2027, 3, 11) + 3h, chicago());
	REQUIRE(evening.has_value());
	CHECK(**evening == day_start(2027, 3, 11) + 6h);
}

TEST_CASE("document_highlight: Until a day with a DST change ends at that day's local midnight",
          "[document_highlight]")
{
	// 2027-03-14 is 23 hours long in Chicago: it ends at 00:00 CDT on the 15th.
	const auto end = documents::highlight_end(until("2027-03-14"), now_utc, chicago());
	REQUIRE(end.has_value());
	REQUIRE(end->has_value());
	CHECK(**end == day_start(2027, 3, 15) + 5h);
}

TEST_CASE("document_highlight: Until yesterday is refused as past", "[document_highlight]")
{
	const auto end = documents::highlight_end(until("2027-03-09"), now_utc, chicago());
	REQUIRE_FALSE(end.has_value());
	CHECK(end.error() == highlight_refusal::past_date);
	CHECK(documents::highlight_refusal_sentence(highlight_refusal::past_date, span_unit::days) ==
	      "Choose today or a later date.");
}

TEST_CASE("document_highlight: Until is at most a year ahead, never saved as no end", "[document_highlight]")
{
	// 2027-03-10 in Chicago: 365 days ahead is 2028-03-09 (2028 is a leap year).
	const auto year = documents::highlight_end(until("2028-03-09"), now_utc, chicago());
	REQUIRE(year.has_value());
	REQUIRE(year->has_value());
	CHECK(**year == day_start(2028, 3, 10) + 6h);

	for(const std::string text: {"2028-03-10", "9999-12-31", "2100-01-01"})
	{
		INFO(text);
		const auto end = documents::highlight_end(until(text), now_utc, chicago());
		REQUIRE_FALSE(end.has_value());
		CHECK(end.error() == highlight_refusal::far_date);
	}
	CHECK(documents::highlight_refusal_sentence(highlight_refusal::far_date, span_unit::days) ==
	      "Choose a date within a year.");

	// With no team zone the bound is UTC's day.
	CHECK(documents::highlight_end(until("2028-03-09"), now_utc, nullptr).has_value());
	CHECK_FALSE(documents::highlight_end(until("2028-03-10"), now_utc, nullptr).has_value());
}

TEST_CASE("document_highlight: a choice outside the three kinds is refused as no choice, never a bad date",
          "[document_highlight]")
{
	highlight_choice odd;
	odd.how        = static_cast<highlight_choice::kind>(7);
	odd.until_date = "2027-03-14";
	const auto end = documents::highlight_end(odd, now_utc, chicago());
	REQUIRE_FALSE(end.has_value());
	CHECK(end.error() == highlight_refusal::unknown_choice);
	CHECK(documents::highlight_refusal_sentence(highlight_refusal::unknown_choice, span_unit::days) ==
	      "Choose how long to highlight it.");
}

TEST_CASE("document_highlight: a blank or impossible date is refused", "[document_highlight]")
{
	for(const std::string text: {"2027-02-30", "", "tomorrow", "2027-3-14", " 2027-03-14"})
	{
		INFO(text);
		const auto end = documents::highlight_end(until(text), now_utc, chicago());
		REQUIRE_FALSE(end.has_value());
		CHECK(end.error() == highlight_refusal::bad_date);
	}
	CHECK(documents::highlight_refusal_sentence(highlight_refusal::bad_date, span_unit::days) == "Enter a date.");
}

TEST_CASE("document_highlight: a count outside 1-365 days or 1-52 weeks is refused", "[document_highlight]")
{
	for(const auto& choice:
	    {for_span(0, span_unit::days), for_span(366, span_unit::days), for_span(-1, span_unit::days),
	     for_span(53, span_unit::weeks), for_span(0, span_unit::weeks)})
	{
		const auto end = documents::highlight_end(choice, now_utc, chicago());
		REQUIRE_FALSE(end.has_value());
		CHECK(end.error() == highlight_refusal::bad_count);
	}
	CHECK(documents::highlight_end(for_span(365, span_unit::days), now_utc, chicago()).has_value());
	CHECK(documents::highlight_end(for_span(52, span_unit::weeks), now_utc, chicago()).has_value());
	CHECK(documents::highlight_refusal_sentence(highlight_refusal::bad_count, span_unit::days) ==
	      "Enter a whole number from 1 to 365.");
	CHECK(documents::highlight_refusal_sentence(highlight_refusal::bad_count, span_unit::weeks) ==
	      "Enter a whole number from 1 to 52.");
}

TEST_CASE("document_highlight: the unchosen fields are never read", "[document_highlight]")
{
	auto choice       = until("2027-03-14");
	choice.count      = 9999;
	const auto ending = documents::highlight_end(choice, now_utc, chicago());
	CHECK(ending.has_value());

	auto span       = for_span(2, span_unit::days);
	span.until_date = "garbage";
	CHECK(documents::highlight_end(span, now_utc, chicago()).has_value());

	highlight_choice forever;
	forever.count      = 0;
	forever.until_date = "garbage";
	CHECK(documents::highlight_end(forever, now_utc, chicago()).has_value());
}

TEST_CASE("document_highlight: highlighted_now", "[document_highlight]")
{
	documents::document_entry d;
	CHECK_FALSE(documents::highlighted_now(d, wt(now)));

	d.highlighted_at = wt(monday);
	CHECK(documents::highlighted_now(d, wt(now)));

	d.highlight_until = wt(now + 1s);
	CHECK(documents::highlighted_now(d, wt(now)));

	d.highlight_until = wt(now);
	CHECK_FALSE(documents::highlighted_now(d, wt(now)));

	d.highlight_until = wt(later);
	CHECK_FALSE(documents::highlighted_now(d, wt(now)));
}

TEST_CASE("document_highlight: a parent counts a Parents document, unseen until they look", "[document_highlight]")
{
	const std::vector docs{highlighted(1, "Travel form", parents, monday)};
	const std::vector roles{reached(1, auth::role::parent, monday)};
	const auto        parent = viewer(auth::role::parent);

	const auto never = documents::highlights_for(parent, docs, roles, std::nullopt, wt(now));
	CHECK(never.listed.size() == 1);
	CHECK(never.counted == 1);
	CHECK(never.unseen == std::set<long long>{1});

	const auto before = documents::highlights_for(parent, docs, roles, wt(monday - 1h), wt(now));
	CHECK(before.unseen == std::set<long long>{1});

	const auto after = documents::highlights_for(parent, docs, roles, wt(monday + 1h), wt(now));
	CHECK(after.counted == 1);
	CHECK(after.listed.size() == 1);
	CHECK(after.unseen.empty());
}

TEST_CASE("document_highlight: a coach lists a Students-only highlight but is not counted for it",
          "[document_highlight]")
{
	const std::vector docs{highlighted(1, "Permission slip", students, monday),
	                       highlighted(2, "Coach notes", coaches, later)};
	const std::vector roles{reached(1, auth::role::student, monday), reached(2, auth::role::coach, later)};

	const auto coach = documents::highlights_for(viewer(auth::role::coach), docs, roles, std::nullopt, wt(now));
	REQUIRE(coach.listed.size() == 2);
	CHECK(coach.counted == 1);
	CHECK(coach.unseen == std::set<long long>{2});

	const auto student_only =
	  documents::highlights_for(viewer(auth::role::coach), {docs[0]}, roles, std::nullopt, wt(now));
	CHECK(student_only.listed.size() == 1);
	CHECK(student_only.counted == 0);
	CHECK(student_only.unseen.empty());
}

TEST_CASE("document_highlight: one's own highlight is never unseen", "[document_highlight]")
{
	const std::vector docs{highlighted(1, "Coach notes", coaches, monday)};
	const std::vector roles{reached(1, auth::role::coach, monday, 7)};

	const auto self = documents::highlights_for(viewer(auth::role::coach, 7), docs, roles, std::nullopt, wt(now));
	CHECK(self.counted == 1);
	CHECK(self.unseen.empty());

	const auto other = documents::highlights_for(viewer(auth::role::coach, 8), docs, roles, std::nullopt, wt(now));
	CHECK(other.unseen == std::set<long long>{1});
}

TEST_CASE("document_highlight: a role added later is unseen for that role only", "[document_highlight]")
{
	// Highlighted for students on Monday; parents ticked on Friday.
	const std::vector docs{highlighted(1, "Travel form", students | parents, monday)};
	const std::vector roles{reached(1, auth::role::student, monday), reached(1, auth::role::parent, later)};
	const auto        seen_between = wt(monday + 24h);

	const auto student = documents::highlights_for(viewer(auth::role::student), docs, roles, seen_between, wt(now));
	CHECK(student.counted == 1);
	CHECK(student.unseen.empty());

	const auto parent = documents::highlights_for(viewer(auth::role::parent), docs, roles, seen_between, wt(now));
	CHECK(parent.counted == 1);
	CHECK(parent.unseen == std::set<long long>{1});
}

TEST_CASE("document_highlight: a viewer whose role changes follows the new role", "[document_highlight]")
{
	const std::vector docs{highlighted(1, "Student form", students, monday),
	                       highlighted(2, "Parent form", parents, later)};
	const std::vector roles{reached(1, auth::role::student, monday), reached(2, auth::role::parent, later)};

	const auto as_student =
	  documents::highlights_for(viewer(auth::role::student, 5), docs, roles, std::nullopt, wt(now));
	REQUIRE(as_student.listed.size() == 1);
	CHECK(as_student.listed[0].id == 1);
	CHECK(as_student.counted == 1);
	CHECK(as_student.unseen == std::set<long long>{1});

	const auto as_parent =
	  documents::highlights_for(viewer(auth::role::parent, 5), docs, roles, std::nullopt, wt(now));
	REQUIRE(as_parent.listed.size() == 1);
	CHECK(as_parent.listed[0].id == 2);
	CHECK(as_parent.counted == 1);
	CHECK(as_parent.unseen == std::set<long long>{2});
}

TEST_CASE("document_highlight: listed is most recently highlighted first, then by title; not highlighted is left "
          "out",
          "[document_highlight]")
{
	auto expired            = highlighted(4, "Old", students, monday);
	expired.highlight_until = wt(later);
	documents::document_entry plain;
	plain.id    = 5;
	plain.title = "Plain";
	plain.roles = students;

	const std::vector docs{highlighted(1, "Bravo", students, monday), highlighted(2, "Alpha", students, monday),
	                       highlighted(3, "Zulu", students, later), expired, plain};
	const auto        view = documents::highlights_for(viewer(auth::role::student), docs, {}, std::nullopt, wt(now));
	REQUIRE(view.listed.size() == 3);
	CHECK(view.listed[0].id == 3);
	CHECK(view.listed[1].id == 2);
	CHECK(view.listed[2].id == 1);
	CHECK(view.counted == 3);
	// No role rows: nothing to measure "since" against, so nothing unseen.
	CHECK(view.unseen.empty());
}

TEST_CASE("document_highlight: signed out sees nothing", "[document_highlight]")
{
	const std::vector  docs{highlighted(1, "Form", students, monday)};
	const std::vector  roles{reached(1, auth::role::student, monday)};
	auth::session_data out;
	const auto         view = documents::highlights_for(out, docs, roles, std::nullopt, wt(now));
	CHECK(view.listed.empty());
	CHECK(view.counted == 0);
	CHECK(view.unseen.empty());
}

TEST_CASE("document_highlight: a stored end is shown as the last day it runs through", "[document_highlight]")
{
	using std::chrono::year;
	// Until 2027-03-14 in Chicago ends at that day's local midnight (a 23-hour day).
	const auto chicago_end = documents::highlight_end(until("2027-03-14"), now_utc, chicago());
	REQUIRE(chicago_end.has_value());
	CHECK(documents::last_day_of(**chicago_end, chicago()) == year{2027} / 3 / 14);
	// For 2 days, then shown as Until: today plus two.
	const auto span_end = documents::highlight_end(for_span(2, span_unit::days), now_utc, chicago());
	REQUIRE(span_end.has_value());
	CHECK(documents::last_day_of(**span_end, chicago()) == year{2027} / 3 / 12);
	// No zone: UTC.
	CHECK(documents::last_day_of(day_start(2027, 3, 15), nullptr) == year{2027} / 3 / 14);
}

// Document links (spec 2026-12-17-document-links-design.md): a link is a
// document like any other to the highlight rules, which read no kind. This
// guards against a later filter on the kind.
TEST_CASE("document links: a link is counted, listed and unseen exactly as a file",
          "[document_highlight][document_links]")
{
	auto file       = highlighted(1, "Travel form", parents, monday);
	file.kind       = "pdf";
	file.size_bytes = 42;
	auto link       = highlighted(2, "Travel form", parents, monday);
	link.kind       = std::string{documents::link_kind};
	link.url        = "https://frc-manual.firstinspires.org/2027/manual.pdf";
	link.size_bytes = 0;
	REQUIRE(link.is_link());
	REQUIRE_FALSE(file.is_link());

	const std::vector docs{file, link};
	const std::vector roles{reached(1, auth::role::parent, monday), reached(2, auth::role::parent, monday)};

	const auto seen = documents::highlights_for(viewer(auth::role::parent), docs, roles, std::nullopt, wt(now));
	std::set<long long> listed;
	for(const auto& d: seen.listed)
	{
		listed.insert(d.id);
	}
	CHECK(listed == std::set<long long>{1, 2});
	CHECK(seen.counted == 2);
	CHECK(seen.unseen == std::set<long long>{1, 2});
}
