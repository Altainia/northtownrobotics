#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WDate.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "display/date_format.hpp"
#include "tasks/timeline_view.hpp"
#include "tasks_test_fixture.hpp"
#include "actor_check_fixture.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	long long dated_task(tasks::task_db& db, const std::string& title,
	                     const Wt::WDate& from, const Wt::WDate& to)
	{
		auto fields       = minimal_task(title);
		fields.start_date = from;
		fields.end_date   = to;
		return db.create_task(fields, 1);
	}
} // namespace

TEST_CASE("the timeline is a table with a caption and scoped headers")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-table"};
	tasks::task_db db{file.path()};
	dated_task(db, "Build the drivetrain", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 9});

	tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7, display::date_format{}, live_actor()};
	const auto           html = render(view);

	CHECK(html.find("<table") != std::string::npos);
	CHECK(html.find("<caption") != std::string::npos);
	CHECK(html.find("scope=\"row\"") != std::string::npos);
	CHECK(html.find("scope=\"col\"") != std::string::npos);
	CHECK(html.find("Build the drivetrain") != std::string::npos);

	// A data table, not a picture of one. If this ever becomes an <svg> the
	// accessibility argument in the spec has been abandoned.
	CHECK(html.find("<svg") == std::string::npos);
}

TEST_CASE("undated tasks are counted, not silently dropped")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-undated"};
	tasks::task_db db{file.path()};
	dated_task(db, "Dated", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});
	db.create_task(minimal_task("Undated one"), 1);
	db.create_task(minimal_task("Undated two"), 1);

	tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7, display::date_format{}, live_actor()};
	const auto           html = render(view);

	// altinf omits these silently, so its timeline disagrees with its board
	// about how much work exists.
	CHECK(html.find("2 tasks have no dates and are not shown") != std::string::npos);
}

TEST_CASE("the note is absent, and correctly singular, as the count changes")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-note-count"};
	tasks::task_db db{file.path()};
	dated_task(db, "Dated", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});

	{
		tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7, display::date_format{}, live_actor()};
		CHECK(render(view).find("have no dates") == std::string::npos);
	}

	db.create_task(minimal_task("Undated"), 1);
	{
		tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7, display::date_format{}, live_actor()};
		// Singular. A test that only ever checks the plural passes against a
		// hard-coded "tasks".
		CHECK(render(view).find("1 task has no dates and is not shown") != std::string::npos);
	}
}

TEST_CASE("a task outside the window is not rendered as a bar")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-window"};
	tasks::task_db db{file.path()};
	dated_task(db, "Inside", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});
	dated_task(db, "Far future", Wt::WDate{2026, 6, 1}, Wt::WDate{2026, 6, 2});

	tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7, display::date_format{}, live_actor()};
	const auto           html = render(view);

	CHECK(html.find("Inside") != std::string::npos);
	CHECK(html.find("Far future") == std::string::npos);
}

TEST_CASE("a bar carries its span as CSS custom properties")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-bar"};
	tasks::task_db db{file.path()};
	// Days 2 through 4 of a window starting on the 5th.
	dated_task(db, "Spanning", Wt::WDate{2026, 1, 6}, Wt::WDate{2026, 1, 8});

	tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7, display::date_format{}, live_actor()};
	const auto           html = render(view);

	CHECK(html.find("--bar-start: 1") != std::string::npos);
	CHECK(html.find("--bar-span: 3") != std::string::npos);
}

TEST_CASE("the timeline's caption and day headers are in the reader's order")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-format"};
	tasks::task_db db{file.path()};

	tasks::timeline_view view{db, Wt::WDate{2026, 11, 30}, 14,
	                          display::date_format{display::date_order::day_first, false}, live_actor()};
	const auto           html = render(view);

	CHECK(html.find("Timeline, 30 November to 13 December 2026") != std::string::npos);
	CHECK(html.find(">Mon 30<") != std::string::npos);
	CHECK(html.find("Mon 30 Nov") == std::string::npos);
}

TEST_CASE("a timeline across New Year names both years")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-new-year"};
	tasks::task_db db{file.path()};

	tasks::timeline_view view{db, Wt::WDate{2026, 12, 28}, 14, display::date_format{}, live_actor()};
	const auto           html = render(view);

	CHECK(html.find("Timeline, December 28, 2026 to January 10, 2027") != std::string::npos);
}
