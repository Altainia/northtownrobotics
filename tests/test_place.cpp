#include <catch2/catch_test_macros.hpp>
#include <string>

#include "media/place.hpp"

TEST_CASE("a place key reads each of the three kinds", "[place]")
{
	const auto section = media::parse_place_key("section:12");
	REQUIRE(section.has_value());
	CHECK(section->kind == media::place_kind::section);
	CHECK(section->id == 12);

	const auto robot = media::parse_place_key("robot:3");
	REQUIRE(robot.has_value());
	CHECK(robot->kind == media::place_kind::robot);
	CHECK(robot->id == 3);

	const auto sponsor = media::parse_place_key("sponsor:7");
	REQUIRE(sponsor.has_value());
	CHECK(sponsor->kind == media::place_kind::sponsor);
	CHECK(sponsor->id == 7);
}

TEST_CASE("a place key is written the way it is read", "[place]")
{
	CHECK(media::to_string(media::place_key{media::place_kind::section, 12}) == "section:12");
	CHECK(media::to_string(media::place_key{media::place_kind::robot, 3}) == "robot:3");
	CHECK(media::to_string(media::place_key{media::place_kind::sponsor, 7}) == "sponsor:7");

	for(const auto* const text: {"section:1", "robot:42", "sponsor:9000000000"})
	{
		const auto key = media::parse_place_key(text);
		REQUIRE(key.has_value());
		CHECK(media::to_string(*key) == text);
	}
}

TEST_CASE("a malformed place key is refused", "[place]")
{
	for(const auto* const text:
	    {"section:", "section:-1", "x:1", "section:1a", "", ":1", "section", "section:+1", "Section:1", "section: 1",
	     "section:1 ", "section:0", "section:012", "section:99999999999999999999"})
	{
		INFO(text);
		CHECK_FALSE(media::parse_place_key(text).has_value());
	}
}

TEST_CASE("a place is described by alt text or by Decorative", "[place]")
{
	CHECK_FALSE(media::place_words{}.described());
	CHECK_FALSE(media::place_words{.alt_text = "  "}.described());
	CHECK_FALSE(media::place_words{.alt_text = "\t\n", .credit = "A photographer"}.described());
	CHECK(media::place_words{.alt_text = "The team at kickoff"}.described());
	CHECK(media::place_words{.decorative = true}.described());
}

TEST_CASE("place keys compare by kind and id", "[place]")
{
	const media::place_key a{media::place_kind::section, 1};
	CHECK(a == media::place_key{media::place_kind::section, 1});
	CHECK_FALSE(a == media::place_key{media::place_kind::robot, 1});
	CHECK_FALSE(a == media::place_key{media::place_kind::section, 2});
}
