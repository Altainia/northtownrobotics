#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "admin_test_fixture.hpp"
#include "attendance/day_chart.hpp"
#include "display/date_format.hpp"

// The chart Team by day leads with (attendance/day_chart.cpp): which days get
// a bar, the axis, each bar's label and shade, and its one-sentence
// description.
namespace
{
	using namespace std::chrono;
	using attendance::chart_bar;
	using attendance::day_chart;

	using counts = std::vector<std::pair<year_month_day, int>>;

	std::size_t count_of(const std::string& html, const std::string& needle)
	{
		std::size_t n = 0;
		for(auto at = html.find(needle); at != std::string::npos; at = html.find(needle, at + 1))
		{
			++n;
		}
		return n;
	}
} // namespace

TEST_CASE("a day nobody came has no bar, and the bars run oldest first", "[day_chart]")
{
	const auto chart = attendance::build_day_chart(
	  {{2026y / November / 23, 8}, {2026y / November / 21, 0}, {2026y / November / 16, 3}}, {});
	REQUIRE(chart.bars.size() == 2);
	CHECK(chart.bars[0].day == 2026y / November / 16);
	CHECK(chart.bars[0].students == 3);
	CHECK(chart.bars[1].day == 2026y / November / 23);
	CHECK(chart.bars[1].students == 8);
	CHECK(chart.bars[0].anchor == "day-2026-11-16");
}

TEST_CASE("the axis tops out at the largest count rounded up to a multiple of 3, at least 3", "[day_chart]")
{
	CHECK(attendance::build_day_chart({{2026y / November / 16, 10}, {2026y / November / 17, 4}}, {}).axis_max == 12);
	CHECK(attendance::build_day_chart({{2026y / November / 16, 12}}, {}).axis_max == 12);
	CHECK(attendance::build_day_chart({{2026y / November / 16, 1}}, {}).axis_max == 3);
	const auto none = attendance::build_day_chart({}, {});
	CHECK(none.bars.empty());
	CHECK(none.axis_max == 3);
	CHECK(none.description.empty());
	CHECK(attendance::build_day_chart({{2026y / November / 16, 0}}, {}).axis_max == 3);
}

TEST_CASE("a Saturday or Sunday bar is the weekend shade, and each bar is named in the reader's order",
          "[day_chart]")
{
	const auto chart = attendance::build_day_chart(
	  {{2026y / November / 20, 1}, {2026y / November / 21, 10}, {2026y / November / 22, 2}}, {});
	REQUIRE(chart.bars.size() == 3);
	CHECK_FALSE(chart.bars[0].weekend);
	CHECK(chart.bars[1].weekend);
	CHECK(chart.bars[2].weekend);
	CHECK(chart.bars[0].label == "Friday, November 20, 2026: 1 student");
	CHECK(chart.bars[1].label == "Saturday, November 21, 2026: 10 students");

	const auto day_first = attendance::build_day_chart(
	  {{2026y / November / 21, 10}}, display::date_format{.order = display::date_order::day_first});
	CHECK(day_first.bars[0].label == "Saturday 21 November 2026: 10 students");
}

TEST_CASE("month names start under the first bar of each month", "[day_chart]")
{
	const auto chart = attendance::build_day_chart({{2026y / August / 31, 2},
	                                                {2026y / September / 2, 3},
	                                                {2026y / September / 9, 3},
	                                                {2026y / October / 1, 4},
	                                                {2027y / October / 4, 4}},
	                                               {});
	REQUIRE(chart.month_starts.size() == 4);
	CHECK(chart.month_starts[0] == std::pair<std::size_t, std::string>{0, "August"});
	CHECK(chart.month_starts[1] == std::pair<std::size_t, std::string>{1, "September"});
	CHECK(chart.month_starts[2] == std::pair<std::size_t, std::string>{3, "October"});
	// October a year later is a month of its own.
	CHECK(chart.month_starts[3] == std::pair<std::size_t, std::string>{4, "October"});
}

TEST_CASE("the chart's description names the days, their range, the fewest and the most", "[day_chart]")
{
	counts days;
	// 49 days two apart from 3 August, then 25 November: 50 days, counts 4 to 11.
	auto day = sys_days{2026y / August / 3};
	for(int i = 0; i < 49; ++i)
	{
		days.emplace_back(year_month_day{day}, 4 + i % 8);
		day += std::chrono::days{2};
	}
	days.emplace_back(2026y / November / 25, 9);
	CHECK(attendance::build_day_chart(days, {}).description ==
	      "Students at each of 50 days, August 3 to November 25, 2026. Fewest 4, most 11.");

	CHECK(attendance::build_day_chart({{2026y / November / 21, 10}}, {}).description ==
	      "Students on one day, November 21, 2026: 10.");
}

TEST_CASE("the chart draws a link for each bar, named and tooltipped in words, inside a described group",
          "[day_chart]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	const auto chart = attendance::build_day_chart({{2026y / November / 20, 1}, {2026y / November / 21, 10}}, {});
	attendance::add_day_chart(&root, "by-day-chart-heading", chart,
	                          [](const chart_bar& bar) { return "/attendance/by-day/days#" + bar.anchor; });
	const auto html = render(root);

	CHECK(html.find(R"(role="group")") != std::string::npos);
	CHECK(html.find(chart.description) != std::string::npos);
	CHECK(html.find(R"(href="/attendance/by-day/days#day-2026-11-20")") != std::string::npos);
	CHECK(html.find(R"(href="/attendance/by-day/days#day-2026-11-21")") != std::string::npos);
	CHECK(html.find("Saturday, November 21, 2026: 10 students") != std::string::npos);
	CHECK(html.find("icon-tooltip") != std::string::npos);
	CHECK(html.find("title=") == std::string::npos);
	CHECK(count_of(html, "<a ") == 2);
	CHECK(count_of(html, "chart-bar-weekend") >= 1);
	// The axis: 0, a third, two thirds and the top, as numbers a sighted
	// reader reads (the group's sentence is what a screen reader hears).
	CHECK(html.find(">12<") != std::string::npos);
	CHECK(html.find(">8<") != std::string::npos);
	CHECK(html.find(">4<") != std::string::npos);
	CHECK(html.find("November") != std::string::npos);
	// The legend, in words.
	CHECK(html.find("weeknight practice") != std::string::npos);
	CHECK(html.find("Saturday or Sunday") != std::string::npos);
	// Its own scrolling box: a region a keyboard reaches before the bars,
	// named by the heading it was given.
	const auto scroll = html.find(R"(class="scroll-region chart-scroll")");
	REQUIRE(scroll != std::string::npos);
	const auto tag = html.substr(html.rfind('<', scroll), html.find('>', scroll) - html.rfind('<', scroll));
	CHECK(tag.find(R"(role="region")") != std::string::npos);
	CHECK(tag.find(R"(tabindex="0")") != std::string::npos);
	// The heading and the chart's own sentence: the section the heading
	// names is a region of that name already (axe: landmark-unique).
	CHECK(tag.find(R"(aria-labelledby="by-day-chart-heading by-day-chart-heading-graph")") != std::string::npos);
	CHECK(html.find(R"(id="by-day-chart-heading-graph")") != std::string::npos);
}

TEST_CASE("each bar's height is its count against the axis, and each month's name spans its bars", "[day_chart]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	// Axis 12: 1, 10 and 5 of 12. October has one bar, November two.
	const auto chart = attendance::build_day_chart(
	  {{2026y / October / 30, 1}, {2026y / November / 2, 10}, {2026y / November / 3, 5}}, {});
	REQUIRE(chart.axis_max == 12);
	attendance::add_day_chart(&root, "chart-heading", chart, [](const chart_bar& bar) { return "#" + bar.anchor; });
	const auto html = render(root);

	CHECK(html.find("height: 8.333%") != std::string::npos);
	CHECK(html.find("height: 83.333%") != std::string::npos);
	CHECK(html.find("height: 41.667%") != std::string::npos);
	// In date order: October's bar, then November's two.
	CHECK(html.find("height: 8.333%") < html.find("height: 83.333%"));
	CHECK(html.find("height: 83.333%") < html.find("height: 41.667%"));

	CHECK(html.find("grid-column: 1 / span 1") != std::string::npos);
	CHECK(html.find("grid-column: 2 / span 2") != std::string::npos);
	CHECK(html.find("grid-column: 1 / span 1") < html.find(">October<"));
	CHECK(html.find(">October<") < html.find("grid-column: 2 / span 2"));
	CHECK(html.find("grid-column: 2 / span 2") < html.find(">November<"));
}
