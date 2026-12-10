// test_mentions — the @display name parser. Display names are person-typed,
// contain spaces, are not unique, and change; every one of those is a case
// below rather than an assumption.
#include <catch2/catch_test_macros.hpp>

#include "tasks/mentions.hpp"

namespace
{
	const std::vector<tasks::roster_entry> roster{
	  {1, "Alice Nguyen"},     {2, "Ben Okoro"},
	  {3, "Alex Smith"},       {4, "Alex Smithers"}, // a superstring of another name
	  {5, "Alex Smith"},                             // a genuine duplicate of id 3
	  {6, "Alex Smith-Jones"},                       // longest-match still decides here: '-' is a boundary
	};

	std::vector<long long> parse(const std::string& body, long long author = 99)
	{
		return tasks::parse_mentions(body, roster, author);
	}
} // namespace

TEST_CASE("a plain mention resolves", "[mentions]")
{
	CHECK(parse("@Alice Nguyen can you check this") == std::vector<long long>{1});
}

TEST_CASE("longest match wins over a shorter prefix", "[mentions]")
{
	// "Alex Smith" is a prefix of "Alex Smith-Jones"; at that position, both are
	// live candidates (boundary check passes for both: '-' and EOF are non-alphanumeric).
	// The longer name must win or the wrong person is notified.
	CHECK(parse("@Alex Smith-Jones") == std::vector<long long>{6});
}

TEST_CASE("a registered name that is a superstring of another resolves to itself", "[mentions]")
{
	// id 4 is "Alex Smithers", a superstring of "Alex Smith" (id 3, 5).
	// The boundary check is what decides this one — "Alex Smith" is followed by 'e',
	// an alphanumeric, so it never becomes a live candidate. Longest-match is not
	// involved; see the Smith-Jones case for that rule. This test pins the boundary
	// check behavior where a shorter registered name fails to match due to what
	// follows it.
	CHECK(parse("@Alex Smithers took this") == std::vector<long long>{4});
}

TEST_CASE("a display name shared by two accounts mentions both", "[mentions]")
{
	// Picking one silently would be a coin flip that reaches the wrong
	// person. Both, or the sender has no idea who heard them.
	CHECK(parse("@Alex Smith") == std::vector<long long>{3, 5});
	CHECK(parse("@Alex Smith took this") == std::vector<long long>{3, 5});
	CHECK(parse("@Alex Smith.") == std::vector<long long>{3, 5});
}

TEST_CASE("a self-mention is dropped", "[mentions]")
{
	CHECK(parse("@Alice Nguyen and @Ben Okoro", /*author=*/1) == std::vector<long long>{2});
}

TEST_CASE("an unmatched mention resolves to nobody", "[mentions]")
{
	// The silent-failure case. parse_mentions returning empty is what makes
	// the comment_thread's "Mentioned:" line absent, which is the only
	// signal the author gets that they typed the name wrong.
	CHECK(parse("@Alice Ngyuen check this").empty());
	CHECK(parse("@Nobody At All").empty());
}

TEST_CASE("the same person mentioned twice appears once", "[mentions]")
{
	CHECK(parse("@Ben Okoro and again @Ben Okoro") == std::vector<long long>{2});
}

TEST_CASE("several mentions come back in order of first appearance", "[mentions]")
{
	CHECK(parse("@Ben Okoro then @Alice Nguyen") == std::vector<long long>{2, 1});
}

TEST_CASE("matching is case-insensitive", "[mentions]")
{
	CHECK(parse("@alice nguyen") == std::vector<long long>{1});
	CHECK(parse("@ALICE NGUYEN") == std::vector<long long>{1});
}

TEST_CASE("a mention inside a code fence still resolves", "[mentions]")
{
	// Deliberate. Parsing reads the RAW body, so an @name in a fence
	// mentions. A false positive costs one unwanted notification; a missed
	// mention costs the thing mentions exist for.
	CHECK(parse("```\n@Alice Nguyen\n```") == std::vector<long long>{1});
}

TEST_CASE("degenerate input does not crash or match", "[mentions]")
{
	CHECK(parse("").empty());
	CHECK(parse("@").empty());
	CHECK(parse("no at sign here").empty());
	CHECK(parse("email@example.com").empty());
	CHECK(parse("@Alice Nguy").empty());                           // truncated, matches nothing
	CHECK(tasks::parse_mentions("@Alice Nguyen", {}, 99).empty()); // empty roster
}

TEST_CASE("a mention flush against the end of the body resolves", "[mentions]")
{
	CHECK(parse("ping @Ben Okoro") == std::vector<long long>{2});
}

TEST_CASE("word boundaries prevent matching unregistered superstrings", "[mentions]")
{
	// "@Alex Smith" should not match the prefix in "@Alex Smithsonian's project".
	// The 'i' in "Smithsonian" is alphanumeric, so it breaks the boundary.
	CHECK(parse("please loop in @Alex Smithsonian's project").empty());
}

TEST_CASE("word boundaries work with apostrophes", "[mentions]")
{
	// Apostrophe is non-alphanumeric, so "@Alice Nguyen's" resolves.
	CHECK(parse("@Alice Nguyen's bracket") == std::vector<long long>{1});
}

TEST_CASE("word boundaries work with commas", "[mentions]")
{
	// Comma is non-alphanumeric, so "@Ben Okoro," resolves.
	CHECK(parse("@Ben Okoro, can you check this") == std::vector<long long>{2});
}

// ── The names the browser's suggestions offer (mention_suggest.js) ─────────

TEST_CASE("mention_names_json lists every display name but the viewer's, as a JSON array", "[mentions][roster]")
{
	// Roster order, the viewer (3) left out but the other "Alex Smith" (5)
	// kept: the list offers names, and both accounts share that one.
	CHECK(tasks::mention_names_json(roster, 3) ==
	      R"(["Alice Nguyen","Ben Okoro","Alex Smithers","Alex Smith","Alex Smith-Jones"])");
	CHECK(tasks::mention_names_json({}, 1) == "[]");
}

TEST_CASE("mention_names_json escapes what would end a JSON string", "[mentions][roster]")
{
	const std::vector<tasks::roster_entry> odd{{1, R"(Sam "The Hammer")"}, {2, R"(back\slash)"}, {3, "Zoë"}};
	CHECK(tasks::mention_names_json(odd, 0) == R"(["Sam \"The Hammer\"","back\\slash","Zoë"])");
}
