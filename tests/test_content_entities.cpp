#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

#include <catch2/catch_test_macros.hpp>

#include "content/content_db.hpp"

namespace
{
	Wt::WDateTime at(int year, int month, int day)
	{
		return Wt::WDateTime{Wt::WDate{year, month, day}, Wt::WTime{9, 0}};
	}

	event_entry make_event(const std::string& title, Wt::WDateTime start, int season)
	{
		event_entry e;
		e.title     = title;
		e.starts_at = start;
		e.ends_at   = start.addSecs(3600);
		e.season    = season;
		e.kind      = "competition";
		return e;
	}
} // namespace

TEST_CASE("robots round-trip and load newest first")
{
	content_db db{":memory:"};

	robot_entry older;
	older.year        = 2014;
	older.name        = "Robbie";
	older.slug        = "robbie-2014";
	older.description = "First robot.";
	db.add_robot(older);

	robot_entry newer;
	newer.year = 2025;
	newer.name = "Unnamed Robot";
	newer.slug = "unnamed-robot-2025";
	db.add_robot(newer);

	const auto robots = db.load_robots();
	REQUIRE(robots.size() == 2);
	REQUIRE(robots[0].year == 2025);
	REQUIRE(robots[1].year == 2014);

	const auto found = db.find_robot("robbie-2014");
	REQUIRE(found.has_value());
	REQUIRE(found->name == "Robbie");
	REQUIRE(found->description == "First robot.");
}

TEST_CASE("find_robot returns nothing for an unknown slug")
{
	content_db db{":memory:"};
	REQUIRE_FALSE(db.find_robot("nope").has_value());
}

TEST_CASE("robot years need not be contiguous")
{
	// There is no 2021 robot — the COVID season. The model must not assume a
	// contiguous range.
	content_db db{":memory:"};

	for(const int year: {2020, 2022})
	{
		robot_entry r;
		r.year = year;
		r.name = "Robot " + std::to_string(year);
		r.slug = "robot-" + std::to_string(year);
		db.add_robot(r);
	}

	const auto robots = db.load_robots();
	REQUIRE(robots.size() == 2);
	REQUIRE(robots[0].year == 2022);
	REQUIRE(robots[1].year == 2020);
}

TEST_CASE("sponsors group by tier in sort order")
{
	content_db db{":memory:"};

	sponsor_entry b;
	b.name       = "Beta Corp";
	b.tier       = "Business";
	b.sort_order = 2;
	db.add_sponsor(b);

	sponsor_entry a;
	a.name       = "Alpha Inc";
	a.tier       = "Business";
	a.sort_order = 1;
	db.add_sponsor(a);

	sponsor_entry e;
	e.name = "Northtown High";
	e.tier = "Education";
	db.add_sponsor(e);

	const auto business = db.load_sponsors_by_tier("Business");
	REQUIRE(business.size() == 2);
	REQUIRE(business[0].name == "Alpha Inc");
	REQUIRE(business[1].name == "Beta Corp");

	REQUIRE(db.load_sponsors_by_tier("Education").size() == 1);
	REQUIRE(db.load_sponsors_by_tier("Foundations").empty());
}

TEST_CASE("upcoming events exclude the past and sort soonest first")
{
	content_db db{":memory:"};
	db.add_event(make_event("Kickoff", at(2026, 1, 10), 2026));
	db.add_event(make_event("Regional", at(2026, 3, 14), 2026));
	db.add_event(make_event("Old Regional", at(2025, 3, 14), 2025));

	const auto upcoming = db.load_upcoming_events(at(2026, 2, 1));
	REQUIRE(upcoming.size() == 1);
	REQUIRE(upcoming[0].title == "Regional");
}

TEST_CASE("schedule groups by season, newest season first, events chronological")
{
	content_db db{":memory:"};
	db.add_event(make_event("Regional", at(2026, 3, 14), 2026));
	db.add_event(make_event("Kickoff", at(2026, 1, 10), 2026));
	db.add_event(make_event("Old Regional", at(2025, 3, 14), 2025));

	const auto seasons = db.load_events_by_season();
	REQUIRE(seasons.size() == 2);
	REQUIRE(seasons[0].first == 2026);
	REQUIRE(seasons[0].second.size() == 2);
	REQUIRE(seasons[0].second[0].title == "Kickoff");
	REQUIRE(seasons[0].second[1].title == "Regional");
	REQUIRE(seasons[1].first == 2025);
	REQUIRE(seasons[1].second.size() == 1);
}
