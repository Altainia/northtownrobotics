#include <catch2/catch_test_macros.hpp>

#include "admin/draft_payload.hpp"

TEST_CASE("placements round-trip through JSON", "[draft_payload]")
{
	std::vector<admin::placement> v;
	v.push_back({"section:12", "photo.2026-12-01-1", "A \"robot\"\nin a pit", "Credit <b>", "", true});
	v.push_back({"album:frc-2026", "robot.frc.2026.a", "Alt", "", "Caption text", false});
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
