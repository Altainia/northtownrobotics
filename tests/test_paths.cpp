#include <catch2/catch_test_macros.hpp>

#include "paths.hpp"

TEST_CASE("take_segment consumes leading segment and strips slashes")
{
	std::string_view sv{"/robots/tim-v2-2019"};
	REQUIRE(paths::take_segment(sv) == "robots");
	REQUIRE(sv == "tim-v2-2019");
	REQUIRE(paths::take_segment(sv) == "tim-v2-2019");
	REQUIRE(sv.empty());
	REQUIRE(paths::take_segment(sv).empty());
}

TEST_CASE("slugify lowercases and hyphenates")
{
	REQUIRE(paths::slugify("Dennis Copperbottom '17") == "dennis-copperbottom-17");
	REQUIRE(paths::slugify("Louis The XVI.V '24") == "louis-the-xvi-v-24");
	REQUIRE(paths::slugify("Win-Nguyen '23") == "win-nguyen-23");
}

TEST_CASE("slugify collapses runs and trims edges")
{
	REQUIRE(paths::slugify("  Tim   V2  ") == "tim-v2");
	REQUIRE(paths::slugify("---Robbie---") == "robbie");
	REQUIRE(paths::slugify("") == "");
	REQUIRE(paths::slugify("!!!") == "");
}

TEST_CASE("the claim prefix is a distinct path segment")
{
	// It must not collide with a page slug, and it must have a trailing slash
	// so take_segment splits it the same way the robot prefix does.
	CHECK(paths::claim_prefix == "/claim/");
	CHECK(paths::claim_prefix.front() == '/');
	CHECK(paths::claim_prefix.back() == '/');
	CHECK(paths::claim_prefix != paths::media_prefix);
	CHECK(paths::claim_prefix != paths::robot_prefix);
}
