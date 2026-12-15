#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <vector>

#include "diff/word_diff.hpp"

// diff::word_diff — the pure layer under the draft changes view.

namespace
{

	using diff::op;
	using diff::run;

	bool same_runs(const std::vector<run>& got, const std::vector<run>& want)
	{
		if(got.size() != want.size())
		{
			return false;
		}
		for(std::size_t i = 0; i < got.size(); ++i)
		{
			if(got[i].kind != want[i].kind || got[i].text != want[i].text)
			{
				return false;
			}
		}
		return true;
	}

} // namespace

TEST_CASE("tokens keeps words and whitespace runs apart, punctuation with its word", "[word_diff]")
{
	const std::vector<std::string> want{"Hello,", " ", "world.", "\n\n", "Bye"};
	CHECK(diff::tokens("Hello, world.\n\nBye") == want);
	CHECK(diff::tokens("").empty());
	CHECK(diff::tokens("  a") == std::vector<std::string>{"  ", "a"});
}

TEST_CASE("tokens treats tabs and line breaks as whitespace, a mixed run as one token", "[word_diff]")
{
	const std::vector<std::string> want{"a", "\t", "b", "\r\n", "c", " \t\n ", "d"};
	CHECK(diff::tokens("a\tb\r\nc \t\n d") == want);
	CHECK(diff::tokens("\n") == std::vector<std::string>{"\n"});
	CHECK(diff::tokens("x\t") == std::vector<std::string>{"x", "\t"});
}

TEST_CASE("tokens leaves a UTF-8 word whole", "[word_diff]")
{
	const std::vector<std::string> want{"Ava", " ", "Mart\xC3\xADnez"};
	CHECK(diff::tokens("Ava Mart\xC3\xADnez") == want);
}

TEST_CASE("a changed word is a removed run then an added run", "[word_diff]")
{
	const auto got = diff::word_diff("placed fourth at", "placed third at");
	CHECK(same_runs(got, {{op::same, "placed "}, {op::removed, "fourth"}, {op::added, "third"}, {op::same, " at"}}));
}

TEST_CASE("identical text is one same run", "[word_diff]")
{
	CHECK(same_runs(diff::word_diff("a b c", "a b c"), {{op::same, "a b c"}}));
}

TEST_CASE("an empty before is one added run, an empty after one removed run", "[word_diff]")
{
	CHECK(same_runs(diff::word_diff("", "new text"), {{op::added, "new text"}}));
	CHECK(same_runs(diff::word_diff("old text", ""), {{op::removed, "old text"}}));
	CHECK(diff::word_diff("", "").empty());
}

TEST_CASE("a word added at the end", "[word_diff]")
{
	CHECK(same_runs(diff::word_diff("we won", "we won gold"), {{op::same, "we won"}, {op::added, " gold"}}));
}

TEST_CASE("a changed UTF-8 name is replaced whole", "[word_diff]")
{
	const auto got = diff::word_diff("Ava Mart\xC3\xADnez", "Ava Mart\xC3\xA9z");
	CHECK(same_runs(got, {{op::same, "Ava "}, {op::removed, "Mart\xC3\xADnez"}, {op::added, "Mart\xC3\xA9z"}}));
}

TEST_CASE("runs rebuild both texts", "[word_diff]")
{
	const std::string before = "one two three four five";
	const std::string after  = "one 2 three five six";
	std::string       b;
	std::string       a;
	for(const auto& r: diff::word_diff(before, after))
	{
		if(r.kind != op::added)
		{
			b += r.text;
		}
		if(r.kind != op::removed)
		{
			a += r.text;
		}
	}
	CHECK(b == before);
	CHECK(a == after);
}

TEST_CASE("whitespace_only", "[word_diff]")
{
	CHECK(diff::whitespace_only("a  b", "a b"));
	CHECK(diff::whitespace_only("a b", "a\n\tb "));
	CHECK(diff::whitespace_only("same", "same"));
	CHECK_FALSE(diff::whitespace_only("a b", "a c"));
	CHECK_FALSE(diff::whitespace_only("a b", "ab"));
}

TEST_CASE("whitespace_only ignores leading and trailing whitespace", "[word_diff]")
{
	CHECK(diff::whitespace_only("  a b", "a b"));
	CHECK(diff::whitespace_only("a b\n", "a b"));
	CHECK(diff::whitespace_only("\ta b ", " a  b\n\n"));
	CHECK(diff::whitespace_only("", "  \n"));
	CHECK_FALSE(diff::whitespace_only(" a", "a b "));
	CHECK_FALSE(diff::whitespace_only("", "a"));
}

TEST_CASE("a 2,000-word text with one change is quick", "[word_diff]")
{
	std::string before;
	for(int i = 0; i < 2000; ++i)
	{
		before += "word" + std::to_string(i) + " ";
	}
	std::string after = before;
	after.replace(after.find("word1000 "), 9, "changed ");
	const auto start = std::chrono::steady_clock::now();
	const auto got   = diff::word_diff(before, after);
	const auto took  = std::chrono::steady_clock::now() - start;
	CHECK(took < std::chrono::seconds(1));
	CHECK(got.size() == 4);
}

namespace
{

	void check_rebuilds(const std::string& before, const std::string& after, const std::vector<run>& runs)
	{
		std::string b;
		std::string a;
		for(const auto& r: runs)
		{
			if(r.kind != op::added)
			{
				b += r.text;
			}
			if(r.kind != op::removed)
			{
				a += r.text;
			}
		}
		CHECK(b == before);
		CHECK(a == after);
	}

	std::string numbered(const std::string& stem, int words)
	{
		std::string out;
		for(int i = 0; i < words; ++i)
		{
			out += stem + std::to_string(i) + " ";
		}
		return out;
	}

} // namespace

TEST_CASE("two wholly different 2,000-word texts are still quick and rebuild", "[word_diff]")
{
	const auto before = numbered("a", 2000);
	const auto after  = numbered("b", 2000);
	const auto start  = std::chrono::steady_clock::now();
	const auto got    = diff::word_diff(before, after);
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
	CHECK(got.size() == 3); // past the cap: removed, added, the shared trailing space
	check_rebuilds(before, after, got);
}

TEST_CASE("a middle far over the cap falls back to one removed and one added run", "[word_diff]")
{
	const auto before = numbered("a", 10000);
	const auto after  = numbered("b", 10000);
	const auto start  = std::chrono::steady_clock::now();
	const auto got    = diff::word_diff(before, after);
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
	CHECK(got.size() == 3); // removed, added, the shared trailing space
	check_rebuilds(before, after, got);
}

// The semantic cleanup: a short shared stretch between two changes is folded into them.

TEST_CASE("a sentence replaced whole is one removed run and one added run", "[word_diff]")
{
	const std::string before = "NEEDS-INPUT: no meta description is published for this page on the live site";
	const std::string after  = "Our main team, 5098, is the FRC team for North Kansas City High School.";
	CHECK(same_runs(diff::word_diff(before, after), {{op::removed, before}, {op::added, after}}));
}

TEST_CASE("one word changed in a long sentence stays a one-word diff", "[word_diff]")
{
	const auto got = diff::word_diff("The team placed fourth at the regional competition in Kansas City last spring",
	                                 "The team placed third at the regional competition in Kansas City last spring");
	CHECK(same_runs(got, {{op::same, "The team placed "},
	                      {op::removed, "fourth"},
	                      {op::added, "third"},
	                      {op::same, " at the regional competition in Kansas City last spring"}}));
}

TEST_CASE("two changed words keep the long shared middle between them", "[word_diff]")
{
	const auto got =
	  diff::word_diff("Our robot won the regional award for excellence in engineering design this year",
	                  "The robot won the regional award for excellence in engineering design this season");
	CHECK(same_runs(got, {{op::removed, "Our"},
	                      {op::added, "The"},
	                      {op::same, " robot won the regional award for excellence in engineering design this "},
	                      {op::removed, "year"},
	                      {op::added, "season"}}));
}

TEST_CASE("a shared word as long as the changes beside it is kept", "[word_diff]")
{
	const auto got = diff::word_diff("placed fourth at regionals", "placed third at regional");
	CHECK(same_runs(got, {{op::same, "placed "},
	                      {op::removed, "fourth"},
	                      {op::added, "third"},
	                      {op::same, " at "},
	                      {op::removed, "regionals"},
	                      {op::added, "regional"}}));
}

TEST_CASE("whitespace or punctuation alone between two changes is folded into them", "[word_diff]")
{
	CHECK(same_runs(diff::word_diff("a b", "x y"), {{op::removed, "a b"}, {op::added, "x y"}}));
	CHECK(same_runs(diff::word_diff("a - b", "x - y"), {{op::removed, "a - b"}, {op::added, "x - y"}}));
	CHECK(same_runs(diff::word_diff("keep a b", "keep x y"),
	                {{op::same, "keep "}, {op::removed, "a b"}, {op::added, "x y"}}));
}

TEST_CASE("folded runs still rebuild both texts", "[word_diff]")
{
	const std::string before = "NEEDS-INPUT: no meta description is published for this page on the live site";
	const std::string after  = "Our main team, 5098, is the FRC team for North Kansas City High School.";
	check_rebuilds(before, after, diff::word_diff(before, after));
	check_rebuilds("one two three four five six", "uno two tres four cinco six",
	               diff::word_diff("one two three four five six", "uno two tres four cinco six"));
}

TEST_CASE("a fold that lengthens the change before a shared stretch folds that stretch too", "[word_diff]")
{
	// " y " folds first (its changes are 6 and 16 long); the change it makes is long enough that " xx ", kept
	// beside the 6-long change, folds as well: a cascade leftwards.
	const std::string before = "aaaaaaaaaaaaaaaa xx bbbbbb y cccccccccccccccc";
	const std::string after  = "dddddddddddddddd xx eeeeee y ffffffffffffffff";
	CHECK(same_runs(diff::word_diff(before, after), {{op::removed, before}, {op::added, after}}));
}

TEST_CASE("raw_word_diff keeps every shared token as a same run", "[word_diff]")
{
	const auto got = diff::raw_word_diff("a b", "x b");
	CHECK(same_runs(got, {{op::removed, "a"}, {op::added, "x"}, {op::same, " b"}}));
	const auto split = diff::raw_word_diff("a b", "x y");
	CHECK(same_runs(split,
	                {{op::removed, "a"}, {op::added, "x"}, {op::same, " "}, {op::removed, "b"}, {op::added, "y"}}));
}
