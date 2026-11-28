#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WPushButton.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>
#include <vector>

#include "tasks/assignee_picker.hpp"

// The shared assignee picker (layout overhaul, goal 3): chips and "Add a
// person…" with JavaScript, a checkbox list in a closed disclosure without.

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	std::vector<tasks::assignee_option> people()
	{
		return {
		  {.id = 3, .name = "Ava Lin", .may_change = true},
		  {.id = 5, .name = "Ben Tarrow", .may_change = true},
		  {.id = 8, .name = "Hana Kite", .may_change = false},
		};
	}
} // namespace

TEST_CASE("with JavaScript, the chosen people are chips, each with a Remove button", "[assignee_picker]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	tasks::assignee_picker picker{"picker", people(), {5, 8}};
	REQUIRE(picker.scripted_for_test());

	const auto html = render(picker);
	CHECK(html.find("Ben Tarrow") != std::string::npos);
	CHECK(html.find("Remove Ben Tarrow") != std::string::npos);
	// Hana may not be changed by this viewer: a chip, but no Remove.
	CHECK(html.find("Hana Kite") != std::string::npos);
	CHECK(html.find("Remove Hana Kite") == std::string::npos);
	CHECK(html.find("Add a person") != std::string::npos);
	// No checkboxes, and no disclosure, with JavaScript.
	CHECK(html.find("type=\"checkbox\"") == std::string::npos);
	CHECK(html.find("<details") == std::string::npos);
}

TEST_CASE("Add a person… lists the members whose name matches, never one already chosen",
          "[assignee_picker]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	tasks::assignee_picker picker{"picker", people(), {5}};

	picker.search_for_test("a");
	// Ava, Ben and Hana would match "a"; Ben is chosen
	// already, and Hana may not be added by this viewer.
	CHECK(picker.matches_for_test() == std::vector<long long>{3});

	picker.search_for_test("AVA");
	CHECK(picker.matches_for_test() == std::vector<long long>{3});

	picker.search_for_test("");
	CHECK(picker.matches_for_test().empty());
}

TEST_CASE("adding and removing change the choice and say so", "[assignee_picker]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	tasks::assignee_picker picker{"picker", people(), {5}};
	int                    changes = 0;
	picker.changed().connect([&changes] { ++changes; });

	picker.set_for_test(3, true);
	CHECK(picker.selected() == std::vector<long long>{3, 5});
	CHECK(render(picker).find("Remove Ava Lin") != std::string::npos);

	picker.set_for_test(5, false);
	CHECK(picker.selected() == std::vector<long long>{3});
	CHECK(render(picker).find("Ben Tarrow") == std::string::npos);
	CHECK(changes == 2);

	// A person this viewer may not change stays as they were.
	picker.set_for_test(8, true);
	CHECK(picker.selected() == std::vector<long long>{3});
}

TEST_CASE("without JavaScript, the people are checkboxes inside a closed disclosure", "[assignee_picker]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	tasks::assignee_picker picker{"picker", people(), {5}};
	REQUIRE_FALSE(picker.scripted_for_test());

	const auto html = render(picker);
	CHECK(html.find("<details") != std::string::npos);
	CHECK(html.find("open=") == std::string::npos);
	CHECK(html.find("type=\"checkbox\"") != std::string::npos);
	CHECK(html.find("id=\"picker-5\"") != std::string::npos);
	CHECK(html.find("Add a person") == std::string::npos);

	CHECK(picker.is_selected(5));
	picker.set_for_test(3, true);
	CHECK(picker.selected() == std::vector<long long>{3, 5});
}

TEST_CASE("the match count is short enough for one line of a phone-width popup", "[assignee_picker]")
{
	// The count's line is kept one line high so the popup does not resize as
	// a name is typed; the longest message must fit it at 390px.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	std::vector<tasks::assignee_option> many;
	for(long long id = 1; id <= 12; ++id)
	{
		many.push_back({.id = id, .name = "Student " + std::to_string(id), .may_change = true});
	}
	tasks::assignee_picker picker{"picker", many, {}};
	picker.search_for_test("student");
	CHECK(picker.matches_for_test().size() == 8);

	const auto html  = render(picker);
	const auto start = html.find("id=\"picker-match-count\"");
	REQUIRE(start != std::string::npos);
	const auto open  = html.find('>', start) + 1;
	const auto text  = html.substr(open, html.find('<', open) - open);
	INFO(text);
	CHECK(text == "12 people match; 8 shown. Type more.");
	// About 40 characters is one line at 0.875rem in a 390px popup.
	CHECK(text.size() <= 40);
}
