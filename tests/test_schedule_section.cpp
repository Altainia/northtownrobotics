#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WText.h>
#include <Wt/WTime.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <chrono>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "display/date_format.hpp"
#include "widgets/schedule_section.hpp"

namespace
{
	// Walk the widget tree and collect every heading in DOM order, as
	// "<tag>=<text>". Heading ORDER is the property under test, so a flat
	// ordered list is exactly the right shape to assert against.
	void collect_headings(Wt::WWidget* widget, std::vector<std::string>& out)
	{
		if(auto* const text = dynamic_cast<Wt::WText*>(widget))
		{
			const auto tag = text->htmlTagName();
			if(tag.size() == 2 && tag[0] == 'h')
			{
				out.push_back(tag + "=" + text->text().toUTF8());
			}
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect_headings(container->widget(i), out);
			}
		}
	}

	std::vector<std::string> headings_for(const std::string& type, content_db& db)
	{
		section_entry section;
		section.type    = type;
		section.heading = "Heading";

		const auto               widget = make_schedule_section(section, db, display::date_format{});
		std::vector<std::string> out;
		collect_headings(widget.get(), out);
		return out;
	}

	void seed_events(content_db& db)
	{
		const auto add = [&db](const char* title, int year, int month, int day, int season) {
			event_entry e;
			e.title = title;
			// Far future, so load_upcoming_events includes them no matter when
			// this suite runs.
			e.starts_at = Wt::WDateTime{Wt::WDate{year, month, day}, Wt::WTime{9, 0}};
			e.ends_at   = e.starts_at.addSecs(3600);
			e.season    = season;
			e.kind      = "competition";
			db.add_event(e);
		};

		add("Kickoff", 2099, 1, 10, 2099);
		add("Regional", 2099, 3, 14, 2099);
		add("Old Regional", 2098, 3, 14, 2098);
	}
} // namespace

TEST_CASE("the upcoming view nests event titles directly under the section heading")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_events(db);

	// h1 (page title) -> h2 (section) -> h3 (event). No level skipped, and no
	// level used for two different things.
	REQUIRE(headings_for("upcoming", db) == std::vector<std::string>{"h2=Heading", "h3=Old Regional", "h3=Kickoff", "h3=Regional"});
}

TEST_CASE("the schedule view nests event titles one level deeper, under the season")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_events(db);

	// h1 -> h2 (section) -> h3 (season) -> h4 (event). Seasons newest first,
	// events chronological within a season.
	REQUIRE(headings_for("schedule", db) == std::vector<std::string>{"h2=Heading",
	                                                                 "h3=2099 Season",
	                                                                 "h4=Kickoff",
	                                                                 "h4=Regional",
	                                                                 "h3=2098 Season",
	                                                                 "h4=Old Regional"});
}

TEST_CASE("both views render their empty state with the section heading intact")
{
	// The current fixtures have no events at all, so this is what the live site
	// actually renders today. A section that emitted nothing would leave a page
	// with a title and no content.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};

	REQUIRE(headings_for("upcoming", db) == std::vector<std::string>{"h2=Heading"});
	REQUIRE(headings_for("schedule", db) == std::vector<std::string>{"h2=Heading"});
}

TEST_CASE("an event's date is in the reader's order, as the editor entered it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	const auto add = [&db](const char* title, int hour, int minute) {
		event_entry e;
		e.title     = title;
		// A wall time as the event editor stores it: late in the evening must
		// not move to the next day.
		e.starts_at = Wt::WDateTime{Wt::WDate{2099, 12, 5}, Wt::WTime{hour, minute}};
		e.ends_at   = e.starts_at.addSecs(3600);
		e.season    = 2099;
		e.kind      = "competition";
		db.add_event(e);
	};
	add("Evening scrimmage", 18, 0);
	add("Late scrimmage", 23, 30);

	section_entry section;
	section.type    = "upcoming";
	section.heading = "Heading";

	std::stringstream out;
	// Read in 2099, so the dates carry no year.
	const auto in_2099 = std::chrono::sys_seconds{std::chrono::sys_days{std::chrono::year{2099} / std::chrono::December / 1}};
	make_schedule_section(section, db, display::date_format{display::date_order::day_first, false}, nullptr, in_2099)
	  ->htmlText(out);
	const auto html = out.str();

	CHECK(html.find(">Sat 5 Dec · from 6:00 pm<") != std::string::npos);
	CHECK(html.find(">Sat 5 Dec · from 11:30 pm<") != std::string::npos);
	CHECK(html.find("datetime=\"2099-12-05T18:00\"") != std::string::npos);
	CHECK(html.find("datetime=\"2099-12-05T23:30\"") != std::string::npos);
	CHECK(html.find("6 Dec") == std::string::npos);
}

namespace
{
	std::vector<std::string> headings_without_section_heading(const std::string& type, content_db& db)
	{
		section_entry section;
		section.type = type;

		const auto               widget = make_schedule_section(section, db, display::date_format{});
		std::vector<std::string> out;
		collect_headings(widget.get(), out);
		return out;
	}

	void add_event(content_db& db, const char* title, int day, const char* location = "")
	{
		event_entry e;
		e.title     = title;
		e.starts_at = Wt::WDateTime{Wt::WDate{2099, 3, day}, Wt::WTime{9, 0}};
		e.ends_at   = e.starts_at.addSecs(3600);
		e.location  = location;
		e.season    = 2099;
		e.kind      = "competition";
		db.add_event(e);
	}

	std::string text_of(Wt::WWidget* widget)
	{
		std::stringstream out;
		widget->htmlText(out);
		return out.str();
	}
} // namespace

TEST_CASE("with no section heading, event titles and seasons move up a level")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_events(db);

	const auto upcoming = headings_without_section_heading("upcoming", db);
	REQUIRE_FALSE(upcoming.empty());
	CHECK(std::ranges::all_of(upcoming, [](const std::string& h) { return h.starts_with("h2="); }));

	const auto schedule = headings_without_section_heading("schedule", db);
	CHECK(schedule == std::vector<std::string>{"h2=2099 Season", "h3=Kickoff", "h3=Regional", "h2=2098 Season",
	                                           "h3=Old Regional"});
}

TEST_CASE("an event titled with a marker is not listed, and its season goes with it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	add_event(db, "NEEDS-INPUT: no title on the live page", 14);

	CHECK(headings_without_section_heading("schedule", db).empty());

	section_entry upcoming;
	upcoming.type     = "upcoming";
	const auto widget = make_schedule_section(upcoming, db, display::date_format{});
	const auto html   = text_of(widget.get());
	CHECK(html.find("NEEDS-INPUT") == std::string::npos);
	CHECK(html.find("No upcoming events are scheduled right now.") != std::string::npos);
}

TEST_CASE("an event's marker location is not printed, and the event still is")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	add_event(db, "Regional", 14, "NEEDS-INPUT: venue not published");

	section_entry upcoming;
	upcoming.type     = "upcoming";
	const auto widget = make_schedule_section(upcoming, db, display::date_format{});
	const auto html   = text_of(widget.get());
	CHECK(html.find("Regional") != std::string::npos);
	CHECK(html.find("event-location") == std::string::npos);
	CHECK(html.find("NEEDS-INPUT") == std::string::npos);
}

TEST_CASE("Upcoming Events compares an event's wall time with the team's wall clock, not UTC")
{
	// starts_at is the wall time the editor typed. Compared with UTC, a
	// 6:30 pm practice in Chicago dropped off the list at 1:30 pm local.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db  db{":memory:"};
	event_entry e;
	e.title        = "Evening practice";
	e.starts_at    = Wt::WDateTime{Wt::WDate{2026, 9, 10}, Wt::WTime{18, 30}};
	e.ends_at      = e.starts_at.addSecs(7200);
	e.has_end_time = true;
	e.season       = 2026;
	e.kind         = "practice";
	db.add_event(e);

	section_entry section;
	section.type    = "upcoming";
	section.heading = "Upcoming";

	// 19:00 UTC on the day is 14:00 in Chicago (CDT): the practice is ahead.
	using namespace std::chrono;
	const auto now     = sys_seconds{sys_days{2026y / September / 10} + 19h};
	const auto chicago = locate_zone("America/Chicago");

	std::vector<std::string> got;
	collect_headings(make_schedule_section(section, db, display::date_format{}, chicago, now).get(), got);
	CHECK(got == std::vector<std::string>{"h2=Upcoming", "h3=Evening practice"});

	// At 00:00 UTC the next day it is 19:00 in Chicago: started, so it is
	// happening now and no longer under an "upcoming" heading.
	got.clear();
	collect_headings(
	  make_schedule_section(section, db, display::date_format{}, chicago, sys_seconds{sys_days{2026y / September / 11}})
	    .get(),
	  got);
	CHECK(got == std::vector<std::string>{"h2=Upcoming", "h3=Happening now", "h4=Evening practice", "h3=Coming up"});

	// At 02:00 UTC it is 21:00 in Chicago: ended at 20:30, so in neither.
	got.clear();
	collect_headings(make_schedule_section(section, db, display::date_format{}, chicago,
	                                       sys_seconds{sys_days{2026y / September / 11} + 2h})
	                   .get(),
	                 got);
	CHECK(got == std::vector<std::string>{"h2=Upcoming"});
}

TEST_CASE("an event's title, location and description are shown as typed, never as markup")
{
	// Rendered XHTML, a description's <a> was a live off-site link with no
	// external marking, and "R&amp;D" lost its literal text (review #27).
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db  db{":memory:"};
	event_entry e;
	e.title       = "<i>Kickoff</i> R&amp;D";
	e.location    = "<b>Gym</b>";
	e.description = R"(Register <a href="https://other.example">here</a>)";
	e.starts_at   = Wt::WDateTime{Wt::WDate{2099, 1, 10}, Wt::WTime{9, 0}};
	e.ends_at     = e.starts_at.addSecs(3600);
	e.season      = 2099;
	e.kind        = "competition";
	db.add_event(e);

	section_entry section;
	section.type    = "upcoming";
	section.heading = "Heading";
	const auto        widget = make_schedule_section(section, db, display::date_format{});
	std::stringstream html;
	widget->htmlText(html);
	const auto out = html.str();
	CHECK(out.find("<i>") == std::string::npos);
	CHECK(out.find("<b>") == std::string::npos);
	CHECK(out.find("<a href=\"https://other.example\"") == std::string::npos);
	CHECK(out.find("&lt;i&gt;Kickoff") != std::string::npos);
	CHECK(out.find("R&amp;amp;D") != std::string::npos);
}

TEST_CASE("an event that is Not on site is in neither view")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db  db{":memory:"};
	event_entry hidden;
	hidden.title     = "Untitled event";
	hidden.starts_at = Wt::WDateTime{Wt::WDate{2099, 3, 14}, Wt::WTime{9, 0}};
	hidden.season    = 2099;
	hidden.published = false;
	db.add_event(hidden);

	CHECK(headings_without_section_heading("schedule", db).empty());

	section_entry upcoming;
	upcoming.type     = "upcoming";
	const auto widget = make_schedule_section(upcoming, db, display::date_format{});
	const auto html   = text_of(widget.get());
	CHECK(html.find("Untitled event") == std::string::npos);
	CHECK(html.find("No upcoming events are scheduled right now.") != std::string::npos);
}

TEST_CASE("schedule with an override shows the draft's title")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_events(db);
	const auto by_season = db.load_events_by_season();
	REQUIRE(by_season.front().second.front().title == "Kickoff");

	// The draft moves Kickoff into 2098, before Old Regional.
	auto drafted      = by_season.front().second.front();
	drafted.title     = "Drafted Kickoff";
	drafted.season    = 2098;
	drafted.starts_at = Wt::WDateTime{Wt::WDate{2098, 1, 10}, Wt::WTime{9, 0}};

	section_entry schedule;
	schedule.type    = "schedule";
	schedule.heading = "Heading";
	std::vector<std::string> got;
	collect_headings(make_schedule_section(schedule, db, display::date_format{}, nullptr,
	                                       std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()), drafted)
	                   .get(),
	                 got);
	CHECK(got == std::vector<std::string>{"h2=Heading", "h3=2099 Season", "h4=Regional", "h3=2098 Season",
	                                      "h4=Drafted Kickoff", "h4=Old Regional"});

	// Upcoming: in place by its start; in the past, gone from the list.
	section_entry upcoming;
	upcoming.type    = "upcoming";
	upcoming.heading = "Heading";
	got.clear();
	collect_headings(make_schedule_section(upcoming, db, display::date_format{}, nullptr,
	                                       std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()), drafted)
	                   .get(),
	                 got);
	CHECK(got == std::vector<std::string>{"h2=Heading", "h3=Drafted Kickoff", "h3=Old Regional", "h3=Regional"});

	drafted.starts_at = Wt::WDateTime{Wt::WDate{2001, 1, 10}, Wt::WTime{9, 0}};
	got.clear();
	collect_headings(make_schedule_section(upcoming, db, display::date_format{}, nullptr,
	                                       std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()), drafted)
	                   .get(),
	                 got);
	CHECK(got == std::vector<std::string>{"h2=Heading", "h3=Old Regional", "h3=Regional"});
}

TEST_CASE("schedule with an override adds an event that is Not on site, in a season of its own")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_events(db);

	event_entry hidden;
	hidden.title     = "Hidden Scrimmage";
	hidden.starts_at = Wt::WDateTime{Wt::WDate{2100, 2, 1}, Wt::WTime{9, 0}};
	hidden.season    = 2100;
	hidden.published = false;
	hidden.id        = db.add_event(hidden);

	section_entry schedule;
	schedule.type    = "schedule";
	schedule.heading = "Heading";
	std::vector<std::string> got;
	collect_headings(make_schedule_section(schedule, db, display::date_format{}).get(), got);
	CHECK(std::ranges::find(got, "h4=Hidden Scrimmage") == got.end());

	got.clear();
	collect_headings(make_schedule_section(schedule, db, display::date_format{}, nullptr,
	                                       std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()), hidden)
	                   .get(),
	                 got);
	CHECK(got == std::vector<std::string>{"h2=Heading", "h3=2100 Season", "h4=Hidden Scrimmage", "h3=2099 Season",
	                                      "h4=Kickoff", "h4=Regional", "h3=2098 Season", "h4=Old Regional"});
}

namespace
{
	Wt::WDateTime wall(int year, int month, int day, int hour, int minute)
	{
		return Wt::WDateTime{Wt::WDate{year, month, day}, Wt::WTime{hour, minute}};
	}
} // namespace

TEST_CASE("phase_of: from 6:00 pm with no end is happening until midnight")
{
	event_entry e;
	e.starts_at = wall(2026, 3, 14, 18, 0);

	CHECK(content::phase_of(e, wall(2026, 3, 14, 17, 59)) == content::event_phase::upcoming);
	CHECK(content::phase_of(e, wall(2026, 3, 14, 18, 0)) == content::event_phase::happening);
	CHECK(content::phase_of(e, wall(2026, 3, 14, 23, 59)) == content::event_phase::happening);
	CHECK(content::phase_of(e, wall(2026, 3, 15, 0, 0)) == content::event_phase::ended);
}

TEST_CASE("phase_of: an all-day event from Friday to Sunday is happening throughout Saturday and Sunday")
{
	event_entry e;
	e.all_day      = true;
	e.has_end_date = true;
	e.starts_at    = wall(2026, 4, 3, 0, 0);
	e.ends_at      = wall(2026, 4, 5, 0, 0);

	CHECK(content::phase_of(e, wall(2026, 4, 2, 23, 59)) == content::event_phase::upcoming);
	CHECK(content::phase_of(e, wall(2026, 4, 3, 0, 0)) == content::event_phase::happening);
	CHECK(content::phase_of(e, wall(2026, 4, 4, 12, 0)) == content::event_phase::happening);
	CHECK(content::phase_of(e, wall(2026, 4, 5, 23, 59)) == content::event_phase::happening);
	CHECK(content::phase_of(e, wall(2026, 4, 6, 0, 0)) == content::event_phase::ended);
}

TEST_CASE("phase_of: an end time ends it, and no start is never shown")
{
	event_entry e;
	e.starts_at    = wall(2026, 3, 14, 9, 0);
	e.has_end_time = true;
	e.ends_at      = wall(2026, 3, 14, 15, 0);

	CHECK(content::phase_of(e, wall(2026, 3, 14, 8, 59)) == content::event_phase::upcoming);
	CHECK(content::phase_of(e, wall(2026, 3, 14, 14, 59)) == content::event_phase::happening);
	CHECK(content::phase_of(e, wall(2026, 3, 14, 15, 0)) == content::event_phase::ended);

	CHECK(content::phase_of(event_entry{}, wall(2026, 3, 14, 9, 0)) == content::event_phase::ended);
}

namespace
{
	// Two events on 14 March 2026 and one the day before, in a table read at
	// a fixed wall time with no zone (UTC's wall clock is the wall clock).
	void seed_around_now(content_db& db)
	{
		const auto add = [&db](const char* title, Wt::WDateTime start, std::optional<Wt::WDateTime> end) {
			event_entry e;
			e.title        = title;
			e.starts_at    = start;
			e.has_end_time = end.has_value();
			if(end)
			{
				e.ends_at = *end;
			}
			e.season = 2026;
			e.kind   = "practice";
			db.add_event(e);
		};
		add("Yesterday's practice", wall(2026, 3, 13, 18, 0), std::nullopt);
		add("Morning build", wall(2026, 3, 14, 9, 0), wall(2026, 3, 14, 15, 0));
		add("Evening practice", wall(2026, 3, 14, 18, 0), std::nullopt);
	}

	std::chrono::sys_seconds utc(int hour, int minute)
	{
		using namespace std::chrono;
		return sys_seconds{sys_days{2026y / March / 14} + hours{hour} + minutes{minute}};
	}

	std::vector<std::string> upcoming_headings_at(content_db& db, std::chrono::sys_seconds now)
	{
		section_entry section;
		section.type = "upcoming";
		std::vector<std::string> got;
		collect_headings(make_schedule_section(section, db, display::date_format{}, nullptr, now).get(), got);
		return got;
	}
} // namespace

TEST_CASE("Upcoming Events with one happening and one upcoming: Happening now, then Coming up")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_around_now(db);

	// Noon: the build is on, the evening practice ahead, yesterday's ended.
	CHECK(upcoming_headings_at(db, utc(12, 0)) ==
	      std::vector<std::string>{"h2=Happening now", "h3=Morning build", "h2=Coming up", "h3=Evening practice"});
}

TEST_CASE("Upcoming Events with nothing happening keeps today's heading rule")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_around_now(db);

	// 4 pm: the build has ended, the practice is still ahead.
	CHECK(upcoming_headings_at(db, utc(16, 0)) == std::vector<std::string>{"h2=Evening practice"});

	section_entry section;
	section.type    = "upcoming";
	section.heading = "Heading";
	std::vector<std::string> got;
	collect_headings(make_schedule_section(section, db, display::date_format{}, nullptr, utc(16, 0)).get(), got);
	CHECK(got == std::vector<std::string>{"h2=Heading", "h3=Evening practice"});
}

TEST_CASE("Upcoming Events with something happening and nothing after says so under Coming up")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_around_now(db);

	// 11 pm: only the evening practice, on until midnight.
	section_entry section;
	section.type      = "upcoming";
	const auto widget = make_schedule_section(section, db, display::date_format{}, nullptr, utc(23, 0));
	std::vector<std::string> got;
	collect_headings(widget.get(), got);
	CHECK(got == std::vector<std::string>{"h2=Happening now", "h3=Evening practice", "h2=Coming up"});
	CHECK(text_of(widget.get()).find("No upcoming events are scheduled right now.") != std::string::npos);
}

TEST_CASE("an ended event is in neither list, and stays in the season schedule")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_around_now(db);

	const auto got = upcoming_headings_at(db, utc(12, 0));
	CHECK(std::ranges::find(got, "h3=Yesterday's practice") == got.end());

	section_entry schedule;
	schedule.type = "schedule";
	std::vector<std::string> season;
	collect_headings(make_schedule_section(schedule, db, display::date_format{}, nullptr, utc(12, 0)).get(), season);
	CHECK(std::ranges::find(season, "h3=Yesterday's practice") != season.end());
}

TEST_CASE("an event's time element carries its ISO start, and the text its times")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_around_now(db);
	event_entry all_day;
	all_day.title     = "Open house";
	all_day.all_day   = true;
	all_day.starts_at = wall(2026, 3, 21, 0, 0);
	all_day.season    = 2026;
	db.add_event(all_day);

	section_entry section;
	section.type    = "upcoming";
	const auto html = text_of(make_schedule_section(section, db, display::date_format{}, nullptr, utc(8, 0)).get());
	CHECK(html.find(" datetime=\"2026-03-14T09:00\" class=\"event-date\">Sat, Mar 14 · 9:00 am – 3:00 pm</time>") !=
	      std::string::npos);
	CHECK(html.find(" datetime=\"2026-03-14T18:00\" class=\"event-date\">Sat, Mar 14 · from 6:00 pm</time>") !=
	      std::string::npos);
	CHECK(html.find(" datetime=\"2026-03-21\" class=\"event-date\">Sat, Mar 21</time>") != std::string::npos);
}

TEST_CASE("an event's preview is in Happening now while it is on, and in neither list once it has ended")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_around_now(db);

	event_entry drafted;
	drafted.id        = 9999;
	drafted.title     = "Drafted scrimmage";
	drafted.starts_at = wall(2026, 3, 14, 10, 0);
	drafted.published = false;

	section_entry section;
	section.type = "upcoming";
	std::vector<std::string> got;
	collect_headings(make_schedule_section(section, db, display::date_format{}, nullptr, utc(12, 0), drafted).get(), got);
	CHECK(got == std::vector<std::string>{"h2=Happening now", "h3=Morning build", "h3=Drafted scrimmage", "h2=Coming up",
	                                      "h3=Evening practice"});

	drafted.starts_at = wall(2026, 3, 13, 10, 0);
	got.clear();
	collect_headings(make_schedule_section(section, db, display::date_format{}, nullptr, utc(12, 0), drafted).get(), got);
	CHECK(std::ranges::find(got, "h3=Drafted scrimmage") == got.end());
}

TEST_CASE("a December reader sees the year on an event in January, in both views")
{
	using namespace std::chrono;
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	event_entry december;
	december.title        = "Winter build";
	december.starts_at    = Wt::WDateTime{Wt::WDate{2026, 12, 19}, Wt::WTime{9, 0}};
	december.ends_at      = Wt::WDateTime{Wt::WDate{2026, 12, 19}, Wt::WTime{15, 0}};
	december.has_end_time = true;
	december.season       = 2026;
	db.add_event(december);
	event_entry january;
	january.title        = "Kickoff";
	january.starts_at    = Wt::WDateTime{Wt::WDate{2027, 1, 9}, Wt::WTime{9, 0}};
	january.ends_at      = Wt::WDateTime{Wt::WDate{2027, 1, 9}, Wt::WTime{15, 0}};
	january.has_end_time = true;
	january.season       = 2026;
	db.add_event(january);

	const auto now = sys_seconds{sys_days{2026y / December / 6} + 15h};
	for(const auto* const type: {"upcoming", "schedule"})
	{
		CAPTURE(type);
		section_entry section;
		section.type    = type;
		const auto html = text_of(make_schedule_section(section, db, display::date_format{}, nullptr, now).get());
		CHECK(html.find(">Sat, Dec 19 · 9:00 am – 3:00 pm<") != std::string::npos);
		CHECK(html.find(">Sat, Jan 9, 2027 · 9:00 am – 3:00 pm<") != std::string::npos);
	}
}
