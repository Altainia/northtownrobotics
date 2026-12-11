#include <catch2/catch_test_macros.hpp>

#include "admin/draft_payload.hpp"

TEST_CASE("placements round-trip through JSON", "[draft_payload]")
{
	std::vector<admin::placement> v;
	v.push_back({"section:12", "photo.2026-12-01-1", "A \"robot\"\nin a pit", "Credit <b>", "", true});
	v.push_back({"album:frc-2026", "robot.frc.2026.a", "Alt", "", "Caption text", false});
	v.push_back({"section:3", "robot.hero", "", "", "", false, true});
	CHECK(admin::placements_from_json(admin::placements_to_json(v)) == v);
	CHECK(admin::placements_from_json(admin::placements_to_json({})).empty());
}

TEST_CASE("old album changes read from their JSON", "[draft_payload]")
{
	const auto v = admin::album_changes_from_json(
	  R"([{"album":"frc-2026","key":"photo.2026-12-01-1","add":true,"caption":"A caption"},)"
	  R"({"album":"frc-2026","key":"robot.frc.2026.a","add":false,"caption":""}])");
	CHECK(v == std::vector<admin::album_change>{{"frc-2026", "photo.2026-12-01-1", true, "A caption"},
	                                            {"frc-2026", "robot.frc.2026.a", false, ""}});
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

TEST_CASE("a placement saved before Decorative reads as not decorative, and Decorative round-trips",
          "[draft_payload]")
{
	const auto v = admin::placements_from_json(
	  R"([{"where":"section:1","key":"k","alt_text":"A","credit":"","caption":"","from_tray":false,"base_alt":"A"}])");
	REQUIRE(v.size() == 1);
	CHECK_FALSE(v.front().decorative);
	CHECK(v.front().alt_text == "A");

	const std::vector<admin::placement> decorative{
	  {.where = "robot-hero", .key = "k", .credit = "Ava", .decorative = true}};
	CHECK(admin::placements_from_json(admin::placements_to_json(decorative)) == decorative);
	CHECK(decorative.front().words() == media::place_words{.alt_text = {}, .credit = "Ava", .decorative = true});
}

TEST_CASE("raw fields round-trip through JSON, and none is no JSON at all", "[draft_payload][working]")
{
	const std::map<std::string, std::string> v{
	  {"event-starts-date", "2026-13-40"}, {"event-ends-time", "nine \"ish\"\n<b>"}, {"empty", ""}};
	CHECK(admin::raw_fields_from_json(admin::raw_fields_to_json(v)) == v);
	CHECK(admin::raw_fields_to_json({}).empty());
	CHECK(admin::raw_fields_from_json("").empty());
	for(const char* bad: {"not json", "{", "[]", "[1]", "{\"a\":1}", "\"text\""})
	{
		CHECK_NOTHROW(admin::raw_fields_from_json(bad));
	}
	// A value that is not text is not a raw field.
	CHECK(admin::raw_fields_from_json(R"({"a":"kept","b":1,"c":null})") ==
	      std::map<std::string, std::string>{{"a", "kept"}});
}

TEST_CASE("two payloads are equal only when their raw fields are too", "[draft_payload][working]")
{
	admin::draft_payload a;
	a.snapshot_json = "{}";
	auto b          = a;
	CHECK(a == b);
	b.raw_fields["event-starts-date"] = "2026-02-3";
	CHECK_FALSE(a == b);
}
