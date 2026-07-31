#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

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
	const std::vector<std::string> legacy{
	  "robbie-14", "guido-15", "tim-16", "dennis-copperbottom-17", "king-scott-18", "tim-v2-19-1", "heckroot-copperbot-20", "ritter-critter-22", "win-nguyen-23-1", "louis-the-xvi-v-24-1", "unnamed-robot-25-1"};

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
