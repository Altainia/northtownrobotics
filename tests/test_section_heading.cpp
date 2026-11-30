#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>

#include "widgets/section_heading.hpp"

// ui::add_section_heading and ui::child_heading_tag: the one rule for a
// public section's own h2, and the level of what sits under it, so a section
// with no heading never leaves its tiers or event titles a level too deep.
namespace
{
	section_entry with_heading(const std::string& heading)
	{
		section_entry section;
		section.type    = "text";
		section.heading = heading;
		return section;
	}
} // namespace

TEST_CASE("a section heading is an h2 holding its text", "[section_heading]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	CHECK(ui::add_section_heading(&container, with_heading("Coaches")));
	REQUIRE(container.count() == 1);
	auto* const heading = dynamic_cast<Wt::WText*>(container.widget(0));
	REQUIRE(heading != nullptr);
	CHECK(heading->htmlTagName() == "h2");
	CHECK(heading->text().toUTF8() == "Coaches");
}

TEST_CASE("an empty or marker section heading adds nothing", "[section_heading]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	CHECK_FALSE(ui::add_section_heading(&container, with_heading("")));
	CHECK_FALSE(ui::add_section_heading(&container, with_heading("NEEDS-INPUT: no heading on the live page")));
	CHECK(container.count() == 0);
}

TEST_CASE("what sits under a section moves up a level when it has no heading", "[section_heading]")
{
	CHECK(ui::child_heading_tag(true) == "h3");
	CHECK(ui::child_heading_tag(false) == "h2");
	CHECK(ui::child_heading_tag(true, 2) == "h4");
	CHECK(ui::child_heading_tag(false, 2) == "h3");
}
