#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <regex>
#include <sstream>
#include <string>

#include "widgets/scroll_region.hpp"

// ui::add_scroll_region / add_scrolling_table: wide content scrolls inside a
// region of its own, which a keyboard can reach (tabindex) and a screen
// reader names from visible text (aria-labelledby), and which is the
// containing block of what is positioned inside it (.scroll-region).

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::ostringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// The opening tag of the first element carrying `cls` among its classes.
	std::string opening_tag(const std::string& html, const std::string& cls)
	{
		const std::regex tag{R"(<[a-z]+[^>]*class="[^"]*\b)" + cls + R"(\b[^"]*"[^>]*>)"};
		std::smatch      match;
		REQUIRE(std::regex_search(html, match, tag));
		return match.str();
	}

	std::string attribute(const std::string& tag, const std::string& name)
	{
		const std::regex attr{"\\b" + name + R"re(="([^"]*)")re"};
		std::smatch      match;
		return std::regex_search(tag, match, attr) ? match[1].str() : std::string{"(absent)"};
	}
} // namespace

TEST_CASE("a scroll region is a named, focusable region", "[scroll_region]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;

	ui::add_heading(&root, "h3", "Students each day")->setId("chart-heading");
	auto* const region = ui::add_scroll_region(&root, "chart-heading", "chart-scroll");
	ui::add_text(region, "wide");

	const auto tag = opening_tag(render(root), "scroll-region");
	CHECK(attribute(tag, "role") == "region");
	CHECK(attribute(tag, "tabindex") == "0");
	CHECK(attribute(tag, "aria-labelledby") == "chart-heading");
	CHECK(attribute(tag, "class") == "scroll-region chart-scroll");
}

TEST_CASE("a scrolling table is named by its own caption", "[scroll_region]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;

	auto* const rows = ui::add_scrolling_table(&root, "All pages", {"Slug", "Title"});
	ui::add_cell(ui::add_row(rows), "home");

	const auto html = render(root);
	const auto tag  = opening_tag(html, "scroll-region");
	CHECK(attribute(tag, "role") == "region");
	CHECK(attribute(tag, "tabindex") == "0");

	// The id it names is the caption's, and the caption says "All pages".
	const auto label = attribute(tag, "aria-labelledby");
	REQUIRE(label != "(absent)");
	REQUIRE_FALSE(label.empty());
	const std::regex caption{R"(<caption[^>]*\bid=")" + label + R"("[^>]*>(?:<[^>]*>)*All pages)"};
	CHECK(std::regex_search(html, caption));

	// The table is inside the region, so it is the region that scrolls.
	CHECK(html.find("<table") > html.find(tag));
}
