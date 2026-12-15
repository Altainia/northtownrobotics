#pragma once

#include <string>
#include <string_view>
#include <vector>

// A word-by-word diff of two texts. Pure: no Wt, no project headers.
namespace diff
{

	enum class op
	{
		same,
		removed,
		added
	};

	struct run
	{
		op          kind;
		std::string text;
	};

	// Words and whitespace runs are separate tokens; punctuation attached to a word stays with it.
	// Whitespace is ASCII (space, tab, line breaks); UTF-8 bytes always belong to a word.
	std::vector<std::string> tokens(std::string_view text);

	// Adjacent runs of one kind merged; a removed run always precedes the added run it pairs with. A short shared
	// stretch between two changes is folded into them (see word_diff.cpp), so a sentence replaced whole reads as
	// one removal and one addition rather than fragments around the few words the two happen to share.
	std::vector<run> word_diff(std::string_view before, std::string_view after);

	// The same diff before that folding: every token the two texts share is a same run. md_diff reads its format
	// notes from this, so a shared word folded away for display still has its bold or link change named; show
	// word_diff's runs, never these.
	std::vector<run> raw_word_diff(std::string_view before, std::string_view after);

	// True when the two differ only in whitespace (spaces, tabs, line breaks): the same words in the same
	// order. "a b" and "ab" are not, since a word was joined.
	bool whitespace_only(std::string_view before, std::string_view after);

} // namespace diff
