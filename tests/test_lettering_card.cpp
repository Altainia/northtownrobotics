#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WPushButton.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include "admin_test_fixture.hpp"
#include "attendance/lettering.hpp"
#include "attendance/lettering_card.hpp"
#include "attendance/schedule_db.hpp"
#include "attendance/visits.hpp"
#include "display/date_format.hpp"
#include "widgets/button.hpp"

// The lettering card (attendance/lettering_card.cpp): its chart model (a bar
// per meeting, the running line, the description), and the card a coach and
// a student see.
namespace
{
	using namespace std::chrono;
	using namespace std::chrono_literals;
	using attendance::entry_view;
	using attendance::meeting;
	using attendance::meeting_result;

	const time_zone* chicago()
	{
		return locate_zone("America/Chicago");
	}

	sys_seconds at(year_month_day day, hours h, minutes m = 0min)
	{
		return chicago()->to_sys(local_days{day} + h + m);
	}

	meeting meeting_on(long long id, year_month_day day, hours start, hours end)
	{
		return meeting{.id = id, .day = day, .start = start, .end = end};
	}

	// Noon on Thursday 26 November 2026, as the record's fixture stands.
	const sys_seconds noon = at(2026y / November / 26, 12h);

	// Five meetings: Mon 3 h of 3 h; Tue the spec's day (14:50 to 16:00,
	// then 16:30 never signed out: 1 h, needs a sign-out); Wed absent; Thu
	// 11:00–14:00, under way at noon; Fri to come.
	std::vector<meeting_result> five_meetings()
	{
		const std::vector<meeting> meetings{
		  meeting_on(1, 2026y / November / 23, 15h, 18h), meeting_on(2, 2026y / November / 24, 15h, 18h),
		  meeting_on(3, 2026y / November / 25, 15h, 18h), meeting_on(4, 2026y / November / 26, 11h, 14h),
		  meeting_on(5, 2026y / November / 27, 15h, 18h)};
		const std::vector<entry_view> entries{{.id = 1, .at = at(2026y / November / 23, 14h, 55min)},
		                                      {.id = 2, .at = at(2026y / November / 23, 18h, 5min)},
		                                      {.id = 3, .at = at(2026y / November / 24, 14h, 50min)},
		                                      {.id = 4, .at = at(2026y / November / 24, 16h)},
		                                      {.id = 5, .at = at(2026y / November / 24, 16h, 30min)}};
		return attendance::results_for(meetings, 2026y / November / 1, entries, noon, chicago());
	}

	// The coach's example: Mon absent, Tue the spec's day, Fri to come.
	std::vector<meeting_result> three_meetings()
	{
		const std::vector<meeting>    meetings{meeting_on(11, 2026y / November / 23, 15h, 18h),
                                        meeting_on(12, 2026y / November / 24, 15h, 18h),
                                        meeting_on(13, 2026y / November / 27, 15h, 18h)};
		const std::vector<entry_view> entries{{.id = 3, .at = at(2026y / November / 24, 14h, 50min)},
		                                      {.id = 4, .at = at(2026y / November / 24, 16h)},
		                                      {.id = 5, .at = at(2026y / November / 24, 16h, 30min)}};
		return attendance::results_for(meetings, 2026y / November / 1, entries, noon, chicago());
	}

	bool ends_with(const std::string& text, const std::string& tail)
	{
		return text.size() >= tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
	}

	attendance::card_input input_for(std::vector<meeting_result> results, attendance::card_viewer viewer)
	{
		return attendance::card_input{
		  .schedule    = attendance::schedule_entry{.id = 7, .name = "Robotics 2026–27", .threshold = 80},
		  .assigned    = attendance::assignment{.user_id = 3, .from = 2026y / November / 1},
		  .results     = std::move(results),
		  .viewer      = viewer,
		  .formats     = {},
		  .this_year   = 2026y,
		  .add_correct = {}};
	}

	// A Correct… the way the record draws one with scripts.
	void add_test_correct(attendance::card_input& in)
	{
		in.add_correct = [](Wt::WContainerWidget* cell, const attendance::correct_row& row) {
			auto* const press =
			  ui::add_button(cell, "Correct…", ui::button_kind::secondary, row.id, ui::button_size::small);
			ui::set_button_label(press, "Correct…", row.when);
		};
	}

	// The coach's example with one extra-credit window on Wed 25 November,
	// 15:00–17:00, attended 15:20–16:40: 1 h 20 min, ended by noon on the
	// 26th.
	std::vector<attendance::extra_result> one_window(year_month_day day = 2026y / November / 25)
	{
		const std::vector<attendance::extra_credit> windows{
		  attendance::extra_credit{.id = 41, .day = day, .start = 15h, .end = 17h}};
		const std::vector<entry_view> entries{{.id = 21, .at = at(day, 15h, 20min)},
		                                      {.id = 22, .at = at(day, 16h, 40min)}};
		return attendance::extra_results_for(windows, {}, 2026y / November / 1, entries, noon, chicago());
	}

	// The <tr> holding `needle`, as rendered.
	std::string row_holding(const std::string& html, const std::string& needle)
	{
		const auto at = html.find(needle);
		REQUIRE(at != std::string::npos);
		const auto start = html.rfind("<tr", at);
		const auto end   = html.find("</tr>", at);
		return html.substr(start, end - start);
	}
} // namespace

TEST_CASE("the chart has a bar per meeting, with what each one was", "[lettering_card]")
{
	const auto chart = attendance::build_lettering_chart(five_meetings(), 80, {}, 2026y);
	REQUIRE(chart.bars.size() == 5);
	CHECK(chart.threshold == 80);

	// Each ended meeting's text says the running percentage after it, as the
	// line draws it (rounded down).
	CHECK(ends_with(chart.bars[0].label, ": 3 h of 3 h, 100%, running 100%"));
	CHECK(chart.bars[0].label.rfind("Mon, Nov 23 · 3:00 pm – 6:00 pm", 0) == 0);
	CHECK(ends_with(chart.bars[1].label, ": needs a sign-out, 1 h counted, running 66%"));
	CHECK(ends_with(chart.bars[2].label, ": absent, running 44%"));
	CHECK(ends_with(chart.bars[3].label, ": in progress"));
	CHECK(ends_with(chart.bars[4].label, ": still to come"));

	CHECK(chart.bars[0].share == 100);
	CHECK(chart.bars[0].ended);
	CHECK(chart.bars[1].share == 33);
	CHECK(chart.bars[1].needs_sign_out);
	CHECK(chart.bars[2].absent);
	CHECK(chart.bars[2].share == 0);
	CHECK(chart.bars[3].to_come);
	CHECK_FALSE(chart.bars[3].ended);
	CHECK(chart.bars[4].to_come);
	CHECK(chart.bars[4].meeting_id == 5);

	const std::vector<std::optional<int>> running{100, 66, 44, std::nullopt, std::nullopt};
	for(std::size_t i = 0; i < running.size(); ++i)
	{
		INFO(i);
		CHECK(chart.bars[i].running == running[i]);
	}
	CHECK(chart.running_path == "M0.5 0 L1.5 34 L2.5 56");
	CHECK(chart.description == "Share of each of 5 meetings attended, Nov 23 to Nov 27, 2026. Needs 80%.");
}

TEST_CASE("the running line survives Wt's XHTML filter", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	attendance::add_lettering_card(&root, input_for(five_meetings(), attendance::card_viewer::coach), "h3");
	const auto html = render(root);
	CHECK(html.find(R"(preserveAspectRatio="none")") != std::string::npos);
	CHECK(html.find(R"(viewBox="0 0 5 100")") != std::string::npos);
	CHECK(html.find(R"(d="M0.5 0 L1.5 34 L2.5 56")") != std::string::npos);
}

TEST_CASE("the coach's card: headline, pill, figures, recent meetings, Show all", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto                       in = input_for(three_meetings(), attendance::card_viewer::coach);
	add_test_correct(in);
	auto* const card = attendance::add_lettering_card(&root, in, "h3");
	REQUIRE(card != nullptr);
	CHECK(card->id() == "lettering-7");
	const auto html = render(root);
	CHECK(html.find("lettering-card") != std::string::npos);

	CHECK(text_of(root, "lettering-7-heading") == "Lettering: Robotics 2026–27");
	CHECK(text_of(root, "lettering-7-headline") == "16% of scheduled time so far · needs 80% by Nov 27");
	CHECK(text_of(root, "lettering-7-standing") == "Can't reach");
	CHECK(html.find("lettering-standing-cant-reach") != std::string::npos);

	CHECK(text_of(root, "lettering-7-scheduled") == "6 h");
	CHECK(text_of(root, "lettering-7-credited") == "1 h");
	CHECK(text_of(root, "lettering-7-to-come") == "3 h");
	CHECK(text_of(root, "lettering-7-best") == "44%");
	const auto figures = render(*find_by_id<Wt::WWidget>(root, "lettering-7-figures"));
	for(const char* label: {"Scheduled so far", "Credited", "Still to come", "Best possible"})
	{
		INFO(label);
		CHECK(figures.find(label) != std::string::npos);
	}

	// The chart's text: the two that started, newest first.
	CHECK(html.find("Recent meetings, newest first") != std::string::npos);
	const auto sign_out = html.find("1 h · 33% · Needs a sign-out");
	const auto absent   = html.find("Absent · 0%");
	REQUIRE(sign_out != std::string::npos);
	REQUIRE(absent != std::string::npos);
	CHECK(sign_out < absent);

	// Every meeting, oldest first, in a closed disclosure.
	const auto all = render(*find_by_id<Wt::WWidget>(root, "lettering-7-all"));
	CHECK(all.find("Show all 3 meetings") != std::string::npos);
	CHECK(all.find("Every meeting, oldest first") != std::string::npos);
	CHECK(all.find("Still to come") != std::string::npos);
	CHECK(
	  all.substr(all.find("<details"), all.find('>', all.find("<details")) - all.find("<details")).find("open") ==
	  std::string::npos);

	// The legend in words.
	for(const char* words: {"Time attended at each meeting", "Running percentage",
	                        "Needs a sign-out (time after it counts 0 until fixed)", "Still to come", "Needed: 80%"})
	{
		INFO(words);
		CHECK(html.find(words) != std::string::npos);
	}

	// Correct… on each meeting that started, and none on the one to come.
	CHECK(find_by_id<Wt::WWidget>(root, "lettering-7-correct-11") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(root, "lettering-7-correct-12") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(root, "lettering-7-correct-13") == nullptr);
}

TEST_CASE("the student's card has no pill, no standing words and no Correct…", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto                       in = input_for(three_meetings(), attendance::card_viewer::student);
	add_test_correct(in); // ignored: a student never gets Correct…
	attendance::add_lettering_card(&root, in, "h3");
	const auto html = render(root);
	CHECK(text_of(root, "lettering-7-heading") == "Robotics 2026–27");
	CHECK(text_of(root, "lettering-7-headline") == "16% of scheduled time so far · 80% needed by Nov 27");
	CHECK(html.find("lettering-standing") == std::string::npos);
	for(const char* word: {"Can't reach", "Close", "On track"})
	{
		INFO(word);
		CHECK(html.find(word) == std::string::npos);
	}
	CHECK(html.find("-correct-") == std::string::npos);
}

TEST_CASE("a percentage is one spelling, with a word for none", "[lettering_card]")
{
	CHECK(attendance::percent(80) == "80%");
	CHECK(attendance::percent(0) == "0%");
	CHECK(attendance::percent(std::nullopt) == "—");
	CHECK(attendance::percent(std::nullopt, "No meetings yet") == "No meetings yet");
	CHECK(attendance::percent(std::optional<int>{44}, "No meetings yet") == "44%");
}

TEST_CASE("the standing pill is one drawing for the card and the at-risk table", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	const auto                 f    = attendance::figures_of(three_meetings());
	auto* const                pill = attendance::add_standing_pill(&root, attendance::standing::close, f, 80);
	REQUIRE(pill != nullptr);
	CHECK(pill->isInline());
	CHECK(pill->styleClass().toUTF8() == "lettering-standing lettering-standing-close");
	CHECK(pill->text().toUTF8() == attendance::standing_text(attendance::standing::close, f, 80));
}

TEST_CASE("Met is its own pill: solid, with a check the word carries", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	const attendance::figures  f{.scheduled_so_far = 10h, .credited = 9h, .still_to_come = 1h};
	REQUIRE(attendance::standing_of(f, 80) == attendance::standing::met);
	auto* const pill = attendance::add_standing_pill(&root, attendance::standing::met, f, 80);
	REQUIRE(pill != nullptr);
	pill->setId("met-pill");
	const auto html = render(root);
	CHECK(html.find("lettering-standing-met") != std::string::npos);
	const auto hidden = html.find(R"(aria-hidden="true")");
	REQUIRE(hidden != std::string::npos);
	const auto check = html.find("✓", hidden);
	REQUIRE(check != std::string::npos);
	CHECK(check < html.find("</span>", hidden));
	CHECK(html.find("Met</span>") != std::string::npos);
	// The check's own span holds the space, so plain text reads "✓ Met"
	// while the accessible name (the hidden span left out) is "Met".
	CHECK(html.find(R"(aria-hidden="true">✓ </span>Met)") != std::string::npos);

	// No other standing carries the check.
	Wt::WContainerWidget other;
	attendance::add_standing_pill(&other, attendance::standing::on_track, f, 80);
	CHECK(render(other).find("✓") == std::string::npos);
}

TEST_CASE("no pill or card says a student lettered", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	using attendance::standing;
	const auto visible = [](const std::string& html) {
		std::string text;
		bool        in_tag = false;
		for(const char c: html)
		{
			if(c == '<')
			{
				in_tag = true;
			}
			else if(c == '>')
			{
				in_tag = false;
			}
			else if(!in_tag)
			{
				text += c;
			}
		}
		return text;
	};
	const attendance::figures ended{.scheduled_so_far = 10h, .credited = 9h};
	const attendance::figures short_of{.scheduled_so_far = 10h, .credited = 1h};
	for(const auto s: {standing::no_meetings, standing::cant_reach, standing::close, standing::on_track,
	                   standing::met, standing::not_met})
	{
		for(const auto& f: {ended, short_of})
		{
			Wt::WContainerWidget root;
			attendance::add_standing_pill(&root, s, f, 80);
			const auto text = visible(render(root));
			INFO(text);
			CHECK(text.find("Lettered") == std::string::npos);
			CHECK(text.find("letter") == std::string::npos);
		}
	}
	Wt::WContainerWidget root;
	auto                 in = input_for(three_meetings(), attendance::card_viewer::coach);
	attendance::add_lettering_card(&root, in, "h3");
	const auto text = visible(render(root));
	CHECK(text.find("Lettered") == std::string::npos);
	CHECK(text.find("letter") == std::string::npos);
}

TEST_CASE("an assignment from after the last meeting says so", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto                       in = input_for({}, attendance::card_viewer::coach);
	in.assigned.from              = 2026y / December / 1;
	attendance::add_lettering_card(&root, in, "h3");
	const auto html = render(root);
	CHECK(text_of(root, "lettering-7-none") == "No meetings from Dec 1, 2026 on.");
	CHECK(html.find("lettering-chart") == std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(root, "lettering-7-figures") == nullptr);
}

TEST_CASE("extra credit is in the figures, a line under them and the recent table", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto                       in = input_for(three_meetings(), attendance::card_viewer::coach);
	in.extras                     = one_window();
	REQUIRE(in.extras.size() == 1);
	REQUIRE(in.extras.front().earned == 80min);
	add_test_correct(in);
	attendance::add_lettering_card(&root, in, "h3");
	const auto html = render(root);

	// 1 h of the meetings and 1 h 20 min extra.
	CHECK(text_of(root, "lettering-7-credited") == "2 h 20 min");
	CHECK(text_of(root, "lettering-7-extra") == "Includes 1 h 20 min of extra credit.");

	// The window's row among the recent meetings, newest first: Wed's window,
	// then Tue's meeting, then Mon's.
	const auto start = html.find("Recent meetings and extra credit, newest first");
	const auto end   = html.find(R"(id="lettering-7-all")");
	REQUIRE(start != std::string::npos);
	REQUIRE(end != std::string::npos);
	const auto recent = html.substr(start, end - start);
	const auto row    = row_holding(recent, "Extra credit");
	CHECK(row.find("1 h 20 min") != std::string::npos);
	CHECK(row.find('%') == std::string::npos);
	CHECK(row.find("Wed, Nov 25") != std::string::npos);
	CHECK(recent.find("Extra credit") < recent.find("Needs a sign-out"));
	// Correct… on the window's row, named for it.
	CHECK(row.find(R"(id="lettering-7-correct-extra-41")") != std::string::npos);

	// Show all lists it too, and still counts meetings only.
	const auto all = render(*find_by_id<Wt::WWidget>(root, "lettering-7-all"));
	CHECK(all.find("Show all 3 meetings") != std::string::npos);
	CHECK(all.find("Every meeting and extra credit, oldest first") != std::string::npos);
	CHECK(row_holding(all, "Extra credit").find("1 h 20 min") != std::string::npos);

	// The legend says the running line includes it.
	CHECK(html.find("Includes extra credit") != std::string::npos);
}

TEST_CASE("the student's fold shows extra credit too, with no Correct…", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto                       in = input_for(three_meetings(), attendance::card_viewer::student);
	in.extras                     = one_window();
	add_test_correct(in);
	attendance::add_lettering_card(&root, in, "h3");
	const auto html = render(root);
	CHECK(text_of(root, "lettering-7-extra") == "Includes 1 h 20 min of extra credit.");
	CHECK(row_holding(html, "Extra credit").find("1 h 20 min") != std::string::npos);
	CHECK(html.find("Includes extra credit") != std::string::npos);
	CHECK(html.find("-correct-") == std::string::npos);
}

TEST_CASE("with nothing earned there is no extra-credit line or row", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto                       in = input_for(three_meetings(), attendance::card_viewer::coach);
	// A window the student was not at, and one still to come.
	in.extras = attendance::extra_results_for(
	  {attendance::extra_credit{.id = 41, .day = 2026y / November / 25, .start = 15h, .end = 17h},
	   attendance::extra_credit{.id = 42, .day = 2026y / November / 28, .start = 9h, .end = 12h}},
	  {}, 2026y / November / 1, {}, noon, chicago());
	attendance::add_lettering_card(&root, in, "h3");
	const auto html = render(root);
	CHECK(find_by_id<Wt::WWidget>(root, "lettering-7-extra") == nullptr);
	CHECK(html.find("Extra credit") == std::string::npos);
	CHECK(html.find("Includes extra credit") == std::string::npos);
	CHECK(text_of(root, "lettering-7-credited") == "1 h");
}

TEST_CASE("a schedule of extra credit alone keeps No meetings and lists the windows", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto                       in = input_for({}, attendance::card_viewer::coach);
	in.extras                     = one_window();
	add_test_correct(in);
	attendance::add_lettering_card(&root, in, "h3");
	const auto html = render(root);
	CHECK(text_of(root, "lettering-7-none").rfind("No meetings from", 0) == 0);
	CHECK(html.find("Extra credit, newest first") != std::string::npos);
	const auto row = row_holding(html, "Wed, Nov 25");
	CHECK(row.find("Extra credit") != std::string::npos);
	CHECK(row.find("1 h 20 min") != std::string::npos);
	CHECK(row.find(R"(id="lettering-7-correct-extra-41")") != std::string::npos);
	CHECK(html.find("lettering-chart") == std::string::npos);
}

TEST_CASE("the chart's running line takes extra credit in", "[lettering_card]")
{
	// Mon 3 h of 3 h, Tue 1 h, Wed absent; with the window's 1 h 20 min on Wed
	// joining Wed's point: (3 + 1 + 4/3) / 9 = 59%.
	const auto chart = attendance::build_lettering_chart(five_meetings(), 80, {}, 2026y, one_window());
	CHECK(chart.bars[2].running == 59);
	CHECK(chart.includes_extra);
	CHECK_FALSE(attendance::build_lettering_chart(five_meetings(), 80, {}, 2026y).includes_extra);
}

TEST_CASE("the legend claims no extra credit while no meeting has ended for it to join", "[lettering_card]")
{
	// A window before the season's first meeting, which is still to come.
	const std::vector<meeting> meetings{meeting_on(1, 2026y / November / 27, 15h, 18h)};
	const auto results = attendance::results_for(meetings, 2026y / November / 1, {}, noon, chicago());
	REQUIRE(results.front().phase == attendance::meeting_phase::to_come);
	const auto chart = attendance::build_lettering_chart(results, 80, {}, 2026y, one_window());
	CHECK_FALSE(chart.includes_extra);
	CHECK_FALSE(chart.bars.front().running.has_value());
}

TEST_CASE("a table of meetings alone keeps the meetings' captions", "[lettering_card]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	attendance::add_lettering_card(&root, input_for(three_meetings(), attendance::card_viewer::coach), "h3");
	const auto html = render(root);
	CHECK(html.find("Recent meetings, newest first") != std::string::npos);
	CHECK(html.find("Every meeting, oldest first") != std::string::npos);
	CHECK(html.find("and extra credit") == std::string::npos);
}

TEST_CASE("extra credit banked before any meeting has ended leads the headline", "[lettering_card]")
{
	// The season's one meeting is still to come; a window on Wed 25 November
	// has earned 1 h 20 min.
	const std::vector<meeting> meetings{meeting_on(1, 2026y / November / 27, 15h, 18h)};
	const auto results = attendance::results_for(meetings, 2026y / November / 1, {}, noon, chicago());
	REQUIRE(results.front().phase == attendance::meeting_phase::to_come);
	for(const auto viewer: {attendance::card_viewer::coach, attendance::card_viewer::student})
	{
		const bool        coach = viewer == attendance::card_viewer::coach;
		const std::string rest  = coach ? " · needs 80% by Nov 27" : " · 80% needed by Nov 27";
		INFO(coach);
		{
			Wt::Test::WTestEnvironment environment;
			Wt::WApplication           app{environment};
			Wt::WContainerWidget       root;
			auto                       in = input_for(results, viewer);
			in.extras                     = one_window();
			attendance::add_lettering_card(&root, in, "h3");
			CHECK(text_of(root, "lettering-7-headline") == "1 h 20 min of extra credit so far" + rest);
		}
		{
			// With nothing earned it stays No meetings yet.
			Wt::Test::WTestEnvironment environment;
			Wt::WApplication           app{environment};
			Wt::WContainerWidget       root;
			attendance::add_lettering_card(&root, input_for(results, viewer), "h3");
			CHECK(text_of(root, "lettering-7-headline") == "No meetings yet" + rest);
		}
	}
}
