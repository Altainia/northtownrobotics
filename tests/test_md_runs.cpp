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

namespace
{
	std::vector<std::string> notes(std::string_view a, std::string_view b)
	{
		return diff::md_diff(a, b).format_notes;
	}
	using notes_t = std::vector<std::string>;
}

TEST_CASE("md_runs: a style boundary inside a token is named")
{
	CHECK(notes("(x)", "(**x**)") == notes_t{"“x” made bold"});
	CHECK(notes("Robotics", "**Robot**ics") == notes_t{"“Robot” made bold"});
	CHECK(notes("Robotics", "Robot**ics**") == notes_t{"“ics” made bold"});
}

TEST_CASE("md_runs: lists, quotes and code blocks")
{
	CHECK(notes("a\n\nb", "- a\n- b") == notes_t{"“a b” made a bullet list"});
	CHECK(notes("- a\n- b", "a\n\nb") == notes_t{"“a b” no longer a list"});
	CHECK(notes("- a", "1. a") == notes_t{"“a” made a numbered list"});
	CHECK(notes("a", "> a") == notes_t{"“a” made a quote"});
	CHECK(notes("> a", "a") == notes_t{"“a” no longer a quote"});
	CHECK(notes("a", "```\na\n```") == notes_t{"“a” made a code block"});
}

TEST_CASE("md_runs: images and link changes")
{
	CHECK(notes("![pic](a.png)", "![pic](b.png)") == notes_t{"“pic” image address changed from a.png to b.png"});
	CHECK(notes("![pic](a.png)", "pic") == notes_t{"“pic” no longer an image"});
	CHECK(notes("[x](https://a.org)", "[x](https://b.org)") ==
	      notes_t{"“x” link changed from https://a.org to https://b.org"});
}

TEST_CASE("md_runs: nested emphasis keeps the outer style")
{
	const auto w = diff::md_words("***a** b*");
	REQUIRE(w.size() == 3);
	CHECK(w[0].st.bold);
	CHECK(w[0].st.italic);
	CHECK_FALSE(w[2].st.bold);
	CHECK(w[2].st.italic);
}

TEST_CASE("md_runs: an unmodelled difference is still reported")
{
	CHECK(notes("a", "a\n\n---") == notes_t{"formatting changed"});
	CHECK(notes("a  b", "a b").empty());
}

TEST_CASE("md_runs: italic and code, made and undone")
{
	CHECK(notes("third place", "*third* place") == notes_t{"“third” made italic"});
	CHECK(notes("*third* place", "third place") == notes_t{"“third” no longer italic"});
	CHECK(notes("run x now", "run `x` now") == notes_t{"“x” made code"});
	CHECK(notes("run `x` now", "run x now") == notes_t{"“x” no longer code"});
}

TEST_CASE("md_runs: an unmodelled block change beside a word change is still reported")
{
	// A thematic break added while a word changed.
	CHECK(notes("a\n\nb", "a\n\n---\n\nc") == notes_t{"formatting changed"});
	// A numbered list's start number.
	CHECK(notes("1. a\n2. b", "3. a\n4. c") == notes_t{"formatting changed"});
	// A tight list made loose.
	CHECK(notes("- a\n- b", "- a\n\n- c") == notes_t{"formatting changed"});
	// An HTML block added.
	CHECK(notes("a\n\nb", "a\n\n<div>\nx\n</div>\n\nc") == notes_t{"formatting changed"});
	// A heading made while its words changed: no word is the same, so no note names it.
	CHECK(notes("Title", "# New title") == notes_t{"formatting changed"});
}

TEST_CASE("md_runs: a named change is not also reported as formatting")
{
	CHECK(notes("third place", "**third** prize") == notes_t{"“third” made bold"});
	CHECK(notes("a b", "a c").empty());
	CHECK(notes("- a\n- b", "- a\n- c").empty());
}

TEST_CASE("md_runs: an image with no alt text names its address change")
{
	CHECK(notes("![](a.png)", "![](b.png)") == notes_t{"image changed from a.png to b.png"});
	CHECK(notes("x ![](a.png)", "y ![](b.png)") == notes_t{"image changed from a.png to b.png"});
	CHECK(notes("a", "a ![](b.png)") == notes_t{"formatting changed"});
}

TEST_CASE("md_runs: adding or removing a paragraph or a list item is not formatting")
{
	CHECK(notes("a", "a\n\nb").empty());
	CHECK(notes("a\n\nb", "a").empty());
	CHECK(notes("- a", "- a\n- b").empty());
	CHECK(notes("- a\n- b", "- a").empty());
	CHECK(notes("# T\n\nx", "x").empty());
	CHECK(notes("> a\n> \n> b", "> a").empty());
	// A block that changed kind where nothing was added or removed still is.
	CHECK(notes("Title", "# New title") == notes_t{"formatting changed"});
	CHECK(notes("- a\n- b", "- a\n- # c") == notes_t{"formatting changed"});
}

TEST_CASE("md_runs: deeply nested blocks are compared without exhausting the stack")
{
	const std::string deep(100000, '>');
	CHECK(notes(deep + " a", deep + " b").empty());
}

// The notes come from the words the two texts share, before the runs are folded for display: a short
// shared word folded into the changes either side still has its format change named.
TEST_CASE("md_runs: a link's new target is named though its word is folded into the change")
{
	CHECK(notes("Read the [rules](https://a) before the event starts",
	            "Please read our new [rules](https://b) carefully before kickoff") ==
	      notes_t{"“rules” link changed from https://a to https://b"});
}

TEST_CASE("md_runs: a word made bold is named though its word is folded into the change")
{
	const auto c = diff::md_diff("We placed fourth at the big regional this spring",
	                             "Our team finished at **the** state championship last weekend");
	CHECK(c.format_notes == notes_t{"“the” made bold"});
}

// A nested list's kind is named like a top-level one: its words carry it. A list whose items hold only
// another list has no words of its own to carry it, so it is named by the words inside it.
TEST_CASE("md_runs: a nested list's kind change is named")
{
	CHECK(notes("- a\n  - b", "- a\n  1. b") == notes_t{"“b” made a numbered list"});
	CHECK(notes("- a\n  1. b", "- a\n  - b") == notes_t{"“b” made a bullet list"});
	CHECK(notes("- a\n  - b", "1. a\n   - b") == notes_t{"“a” made a numbered list"});
	CHECK(notes("- - b", "1. - b") == notes_t{"the list around “b” made a numbered list"});
	CHECK(notes("1. - b\n   - c", "- - b\n  - c") == notes_t{"the list around “b c” made a bullet list"});
	CHECK(notes("- - b", "- - b").empty());
}
