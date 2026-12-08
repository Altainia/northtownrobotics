#include <catch2/catch_test_macros.hpp>

#include "admin/draft_payload.hpp"

TEST_CASE("placements round-trip through JSON", "[draft_payload]")
{
	std::vector<admin::placement> v;
	v.push_back({"section:12", "photo.2026-12-01-1", "A \"robot\"\nin a pit", "Credit <b>", "", true});
	v.push_back({"album:frc-2026", "robot.frc.2026.a", "Alt", "", "Caption text", false});
	v.push_back({"section:3", "robot.hero", "New words", "", "", false, "The words it was chosen with"});
	CHECK(admin::placements_from_json(admin::placements_to_json(v)) == v);
	CHECK(admin::placements_from_json(admin::placements_to_json({})).empty());
}

TEST_CASE("album changes round-trip through JSON", "[draft_payload]")
{
	std::vector<admin::album_change> v;
	v.push_back({"frc-2026", "photo.2026-12-01-1", true, "A caption"});
	v.push_back({"frc-2026", "robot.frc.2026.a", false, ""});
	CHECK(admin::album_changes_from_json(admin::album_changes_to_json(v)) == v);
}

TEST_CASE("malformed payload JSON reads as empty and never throws", "[draft_payload]")
{
	for(const char* bad: {"", "not json", "{", "{}", "[1,2,3]", "[{\"key\":", "\"text\"", "[null]", "[[]]"})
	{
		CHECK_NOTHROW(admin::placements_from_json(bad));
		CHECK_NOTHROW(admin::album_changes_from_json(bad));
		CHECK(admin::placements_from_json(bad).empty());
		CHECK(admin::album_changes_from_json(bad).empty());
	}
}

TEST_CASE("a placement saved before Decorative reads as not decorative, and Decorative round-trips", "[draft_payload]")
{
	const auto v = admin::placements_from_json(
	  R"([{"where":"section:1","key":"k","alt_text":"A","credit":"","caption":"","from_tray":false,"base_alt":"A"}])");
	REQUIRE(v.size() == 1);
	CHECK_FALSE(v.front().decorative);
	CHECK(v.front().alt_text == "A");

	const std::vector<admin::placement> decorative{{.where = "robot-hero", .key = "k", .credit = "Ava", .decorative = true}};
	CHECK(admin::placements_from_json(admin::placements_to_json(decorative)) == decorative);
	CHECK(decorative.front().words() == media::place_words{.alt_text = {}, .credit = "Ava", .decorative = true});
}
