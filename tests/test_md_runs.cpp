#include "diff/md_runs.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace
{
	std::string joined(const std::vector<diff::run>& runs)
	{
		std::string out;
		for(const auto& r: runs)
		{
			out += r.text;
		}
		return out;
	}

	bool all_same(const std::vector<diff::run>& runs)
	{
		for(const auto& r: runs)
		{
			if(r.kind != diff::op::same)
			{
				return false;
			}
		}
		return true;
	}
}

TEST_CASE("md_runs: words carry their style")
{
	const auto words = diff::md_words("**third** place");
	REQUIRE(words.size() == 3);
	CHECK(words[0].text == "third");
	CHECK(words[0].st.bold);
	CHECK(words[2].text == "place");
	CHECK_FALSE(words[2].st.bold);
}

TEST_CASE("md_runs: blocks are separated by a blank-line token")
{
	const auto  words = diff::md_words("# Title\n\nBody text");
	std::string text;
	for(const auto& w: words)
	{
		text += w.text;
	}
	CHECK(text == "Title\n\nBody text");
	CHECK(words[0].st.heading == 1);
}

TEST_CASE("md_runs: making a word bold is a note, not a run change")
{
	const auto c = diff::md_diff("third place", "**third** place");
	CHECK(all_same(c.runs));
	REQUIRE(c.format_notes.size() == 1);
	CHECK(c.format_notes[0] == "“third” made bold");
}

TEST_CASE("md_runs: removing bold")
{
	const auto c = diff::md_diff("**third** place", "third place");
	CHECK(all_same(c.runs));
	REQUIRE(c.format_notes.size() == 1);
	CHECK(c.format_notes[0] == "“third” no longer bold");
}

TEST_CASE("md_runs: a link added")
{
	const auto c = diff::md_diff("our sponsors", "our [sponsors](https://x.org)");
	CHECK(all_same(c.runs));
	REQUIRE(c.format_notes.size() == 1);
	CHECK(c.format_notes[0] == "“sponsors” made a link to https://x.org");
}

TEST_CASE("md_runs: consecutive words of one change are one note")
{
	const auto c = diff::md_diff("see our sponsors now", "see [our sponsors](https://x.org) now");
	REQUIRE(c.format_notes.size() == 1);
	CHECK(c.format_notes[0] == "“our sponsors” made a link to https://x.org");
}

TEST_CASE("md_runs: a word change inside bold is a run change and no note")
{
	const auto c = diff::md_diff("**third place**", "**second place**");
	CHECK_FALSE(all_same(c.runs));
	CHECK(c.format_notes.empty());
	CHECK(joined(c.runs).find("**") == std::string::npos);
}

TEST_CASE("md_runs: a heading change")
{
	const auto c = diff::md_diff("Title", "# Title");
	CHECK(all_same(c.runs));
	REQUIRE(c.format_notes.size() == 1);
	CHECK(c.format_notes[0] == "“Title” made a heading");
}

TEST_CASE("md_runs: raw markers never appear in runs")
{
	const auto c = diff::md_diff("a *b* `c`", "a **b** `d` [e](https://x.org)");
	CHECK(joined(c.runs).find('*') == std::string::npos);
	CHECK(joined(c.runs).find('`') == std::string::npos);
	CHECK(joined(c.runs).find('[') == std::string::npos);
}
