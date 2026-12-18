#pragma once

// Searching tasks: what a typed query is, and whether a task matches it. Pure:
// no Wt, no database, so the board, the Archive and the tests read one copy.
//
// Every word of the query (or one of its plural forms) must be found, at the
// start of a word or inside one, in the task's title, description or
// checklists. A word found in the title scores 3, any other place 1.

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace tasks
{
	// The query as it is kept in the address and the box: trimmed, each run of
	// ASCII whitespace one space, otherwise as typed.
	inline std::string search_query_text(std::string_view typed)
	{
		std::string out;
		bool        pending_space = false;
		for(const char c: typed)
		{
			if(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v')
			{
				pending_space = !out.empty();
				continue;
			}
			if(pending_space)
			{
				out += ' ';
				pending_space = false;
			}
			out += c;
		}
		return out;
	}

	// ASCII letters lower-cased, every other ASCII character that is not a
	// letter or digit a space, Unicode spaces and punctuation (U+00A0, U+00AB,
	// U+00B7, U+00BB, U+1680, U+2000-U+206F, U+3000) a space each, and every
	// other non-ASCII character (and any byte that is not UTF-8) kept as typed.
	std::string search_text(std::string_view text);

	// The word and its plural forms, the word first. A derived form shorter
	// than 3 characters is dropped.
	std::vector<std::string> word_forms(std::string_view word);

	struct search_query
	{
		// One entry per distinct word, each holding that word's forms.
		std::vector<std::vector<std::string>> words;

		bool empty() const { return words.empty(); }
	};

	search_query parse_query(std::string_view typed);

	struct search_hit
	{
		bool matched{false};
		int  score{0};
		bool in_title{false};
		bool in_description{false};
		bool in_checklist{false};

		friend bool operator==(const search_hit&, const search_hit&) = default;
	};

	// An empty query matches with score 0 and no places.
	search_hit match_task(const search_query& query, std::string_view title, std::string_view description,
	                      std::string_view checklists);

	// "Found in the title and a checklist."; empty when it matched nowhere.
	std::string found_in_text(const search_hit& hit);

	// "1 task found." / "N tasks found."
	std::string found_count_text(std::size_t n);

	// No tasks match “<query>”.
	std::string no_match_text(std::string_view query);
}
