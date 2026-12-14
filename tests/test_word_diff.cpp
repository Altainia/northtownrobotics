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

TEST_CASE("two wholly different 2,000-word texts are still quick", "[word_diff]")
{
	std::string before;
	std::string after;
	for(int i = 0; i < 2000; ++i)
	{
		before += "a" + std::to_string(i) + " ";
		after += "b" + std::to_string(i) + " ";
	}
	const auto start = std::chrono::steady_clock::now();
	const auto got   = diff::word_diff(before, after);
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
	CHECK_FALSE(got.empty());
}
