#include <catch2/catch_test_macros.hpp>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "admin/photo_choices.hpp"

namespace
{
	// The uses a test names, every other key used by nothing.
	struct site
	{
		std::map<std::string, int> uses;
		std::set<std::string>      unlisted;

		admin::photo_save_choices choose(const std::string& saved, const std::string& now,
		                                 const std::vector<std::string>& chain) const
		{
			return admin::choices_for_save(
			  saved, now, chain,
			  [this](const std::string& key) {
				  const auto found = uses.find(key);
				  return found == uses.end() ? 0 : found->second;
			  },
			  [this](const std::string& key) { return !unlisted.contains(key); });
		}
	};
} // namespace

TEST_CASE("a changed photo used only by its person is offered as the previous photo", "[photo_choices]")
{
	const site s{.uses = {{"A", 1}}, .unlisted = {}};
	const auto c = s.choose("A", "C", {"C"});
	REQUIRE(c.previous.has_value());
	CHECK(*c.previous == "A");
	CHECK(c.replaced.empty());
	CHECK(c.any());
}

TEST_CASE("a photo replaced before saving is offered beside the previous one", "[photo_choices]")
{
	const site s{.uses = {{"A", 1}}, .unlisted = {}};
	const auto c = s.choose("A", "C", {"B", "C"});
	REQUIRE(c.previous.has_value());
	CHECK(*c.previous == "A");
	CHECK(c.replaced == std::vector<std::string>{"B"});
}

TEST_CASE("the saved photo put back asks only about the photos replaced on the way", "[photo_choices]")
{
	const site s{.uses = {{"A", 1}}, .unlisted = {}};
	// The saved photo stays, so there is no previous photo; B, uploaded and
	// then replaced by the saved photo again, is still a choice (spec §2:
	// the question is asked whenever any choice applies).
	const auto c = s.choose("A", "A", {"B", "A"});
	CHECK_FALSE(c.previous.has_value());
	CHECK(c.replaced == std::vector<std::string>{"B"});
	CHECK(c.any());
	// With nothing replaced on the way, an unchanged photo asks nothing.
	CHECK_FALSE(s.choose("A", "A", {}).any());
}

TEST_CASE("a key taken twice is offered once, in pick order", "[photo_choices]")
{
	const site s{.uses = {{"A", 1}}, .unlisted = {}};
	const auto c = s.choose("A", "C", {"B", "B", "D", "B", "C"});
	CHECK(c.replaced == std::vector<std::string>{"B", "D"});
}

TEST_CASE("a replaced photo something else uses is not offered", "[photo_choices]")
{
	const site s{.uses = {{"A", 1}, {"B", 1}}, .unlisted = {}};
	const auto c = s.choose("A", "C", {"B", "C"});
	CHECK(c.replaced.empty());
	CHECK(c.previous == std::optional<std::string>{"A"});
}

TEST_CASE("a previous photo used twice is not offered", "[photo_choices]")
{
	const site s{.uses = {{"A", 2}}, .unlisted = {}};
	const auto c = s.choose("A", "C", {"C"});
	CHECK_FALSE(c.previous.has_value());
	CHECK_FALSE(c.any());
}

TEST_CASE("a key the image list lacks is never offered", "[photo_choices]")
{
	const site s{.uses = {{"A", 1}}, .unlisted = {"A", "B"}};
	const auto c = s.choose("A", "C", {"B", "C"});
	CHECK_FALSE(c.previous.has_value());
	CHECK(c.replaced.empty());
	CHECK_FALSE(c.any());
}

TEST_CASE("a person with no saved photo is asked about the ones replaced", "[photo_choices]")
{
	const site s{.uses = {}, .unlisted = {}};
	const auto c = s.choose("", "C", {"B", "C"});
	CHECK_FALSE(c.previous.has_value());
	CHECK(c.replaced == std::vector<std::string>{"B"});
	CHECK(c.any());
}

TEST_CASE("a photo cleared and nothing replaced asks about the previous one only", "[photo_choices]")
{
	const site s{.uses = {{"A", 1}}, .unlisted = {}};
	const auto c = s.choose("A", "", {""});
	CHECK(c.previous == std::optional<std::string>{"A"});
	CHECK(c.replaced.empty());
}

TEST_CASE("an unchanged photo with no chain asks nothing", "[photo_choices]")
{
	const site s{.uses = {{"A", 1}}, .unlisted = {}};
	CHECK_FALSE(s.choose("A", "A", {}).any());
	CHECK_FALSE(s.choose("", "", {}).any());
}
