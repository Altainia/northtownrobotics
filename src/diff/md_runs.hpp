#pragma once

#include "diff/word_diff.hpp"

#include <string>
#include <string_view>
#include <vector>

// Markdown read as styled words, and the diff of two such texts. Pure: no Wt (uses cmark).
namespace diff
{

	struct style
	{
		bool        bold{};
		bool        italic{};
		bool        code{};
		std::string link;
		int         heading{0};

		bool operator==(const style&) const = default;
	};

	// A token with the style it is drawn in.
	struct styled_word
	{
		std::string text;
		style       st;
	};

	// Via cmark's AST; block breaks become "\n\n" tokens, so no Markdown syntax appears in any text.
	std::vector<styled_word> md_words(std::string_view markdown);

	struct md_change
	{
		std::vector<run>         runs;
		std::vector<std::string> format_notes;
	};

	// runs: the word diff of the plain text. format_notes: one sentence per span whose words are the same
	// but whose style changed, e.g. "“third” made bold".
	md_change md_diff(std::string_view before, std::string_view after);

} // namespace diff
