#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "widgets/nav_model.hpp"

namespace
{
	page_entry make_page(const std::string& slug, const std::string& label, int order, bool published)
	{
		page_entry p;
		p.slug      = slug;
		p.title     = label;
		p.nav_label = label;
		p.nav_order = order;
		p.published = published;
		return p;
	}
} // namespace

TEST_CASE("nav includes only published pages, in nav_order")
{
	const std::vector<page_entry> pages{
	  make_page("sponsors", "Sponsors", 3, true),
	  make_page("home", "Home", 1, true),
	  make_page("alumni", "Alumni", 2, false),
	};

	const auto items = nav::build(pages);
	REQUIRE(items.size() == 2);
	REQUIRE(items[0].slug == "home");
	REQUIRE(items[0].label == "Home");
	REQUIRE(items[1].slug == "sponsors");
}

TEST_CASE("a published page with no nav_label stays out of the nav")
{
	// Lets a page be reachable by URL without appearing in navigation —
	// needed for robot detail pages, which are linked from their index.
	std::vector<page_entry> pages{make_page("home", "Home", 1, true)};
	pages.push_back(make_page("robbie-2014", "", 2, true));

	const auto items = nav::build(pages);
	REQUIRE(items.size() == 1);
	REQUIRE(items[0].slug == "home");
}

TEST_CASE("nav is empty when nothing is published")
{
	const std::vector<page_entry> pages{make_page("home", "Home", 1, false)};
	REQUIRE(nav::build(pages).empty());
}

TEST_CASE("a page whose title or nav label is a NEEDS-INPUT marker stays out of the nav")
{
	auto titled        = make_page("frc", "FRC", 2, true);
	titled.title       = "NEEDS-INPUT: no title on the live page";
	auto labelled      = make_page("ftc", "FTC", 3, true);
	labelled.nav_label = "  NEEDS-INPUT: no label";
	const std::vector<page_entry> pages{make_page("home", "Home", 1, true), titled, labelled};

	const auto items = nav::build(pages);
	REQUIRE(items.size() == 1);
	CHECK(items[0].slug == "home");
}
