#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <sstream>

#include "pages/robot_page.hpp"

TEST_CASE("retired GoDaddy robot paths map to their modern slugs")
{
	// These URLs are indexed and linked from elsewhere; they must redirect
	// rather than 404 when the site changes hands.
	REQUIRE(robots::legacy_redirect("tim-v2-19-1") == "tim-v2-2019");
	REQUIRE(robots::legacy_redirect("robbie-14") == "robbie-2014");
	REQUIRE(robots::legacy_redirect("louis-the-xvi-v-24-1") == "louis-the-xvi-v-2024");
	REQUIRE(robots::legacy_redirect("unnamed-robot-25-1") == "unnamed-robot-2025");
	REQUIRE(robots::legacy_redirect("heckroot-copperbot-20") == "heckroot-copperbot-2020");
}

TEST_CASE("unknown paths have no legacy mapping")
{
	REQUIRE(robots::legacy_redirect("frc").empty());
	REQUIRE(robots::legacy_redirect("").empty());
	REQUIRE(robots::legacy_redirect("robbie-2014").empty());
}

TEST_CASE("every retired path maps to a distinct modern slug")
{
	const std::vector<std::string> legacy{"robbie-14",
	                                      "guido-15",
	                                      "tim-16",
	                                      "dennis-copperbottom-17",
	                                      "king-scott-18",
	                                      "tim-v2-19-1",
	                                      "heckroot-copperbot-20",
	                                      "ritter-critter-22",
	                                      "win-nguyen-23-1",
	                                      "louis-the-xvi-v-24-1",
	                                      "unnamed-robot-25-1"};

	std::vector<std::string> modern;
	for(const auto& path: legacy)
	{
		const auto slug = robots::legacy_redirect(path);
		REQUIRE_FALSE(slug.empty());
		modern.push_back(slug);
	}

	std::sort(modern.begin(), modern.end());
	REQUIRE(std::unique(modern.begin(), modern.end()) == modern.end());
	REQUIRE(modern.size() == 11);
}

TEST_CASE("the mounted redirect table and the lookup agree, because they are one table")
{
	// main() mounts a 301 for every entry in legacy_redirects(); the tests above
	// exercise legacy_redirect(). If those were two separate literal tables they
	// could drift — a slug fixed in one and missed in the other — and the drift
	// would be invisible, because only the lookup is tested while only the
	// mounted table is served. This pins them together.
	const auto& table = robots::legacy_redirects();
	REQUIRE(table.size() == 11);

	for(const auto& [legacy, modern]: table)
	{
		REQUIRE(robots::legacy_redirect(legacy) == modern);
	}
}

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	robot_entry gap_robot()
	{
		robot_entry robot;
		robot.year        = 2017;
		robot.name        = "Dennis Copperbottom";
		robot.slug        = "dennis-copperbottom-2017";
		robot.season      = "NEEDS-INPUT: no season";
		robot.description = "NEEDS-INPUT: the live page has no content";
		robot.specs       = "  NEEDS-INPUT: robot specifications are not published";
		robot.awards      = "NEEDS-INPUT: awards are not published";
		return robot;
	}
} // namespace

TEST_CASE("a robot page draws no section whose text is a marker")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	media_db                   media{":memory:"};

	live_images images{media};
	robot_page  page{gap_robot(), images, "https://northtownrobotics.com"};
	const auto  html = render(page);
	CHECK(html.find("NEEDS-INPUT") == std::string::npos);
	CHECK(html.find(">About<") == std::string::npos);
	CHECK(html.find(">Specifications<") == std::string::npos);
	CHECK(html.find(">Awards<") == std::string::npos);
	CHECK(html.find("robot-season") == std::string::npos);
	// The page is still the robot's.
	CHECK(html.find("Dennis Copperbottom (2017)") != std::string::npos);
}

TEST_CASE("a robot page's gallery heading needs a photo that resolves")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	media_db                   media{":memory:"};
	media.upsert_media_item(
	  {.year = 2017, .album = "dennis-copperbottom-2017", .caption = "", .asset_key = "robot.gone"});

	live_images images{media};
	robot_page  page{gap_robot(), images, "https://northtownrobotics.com"};
	CHECK(render(page).find(">Gallery<") == std::string::npos);
}
