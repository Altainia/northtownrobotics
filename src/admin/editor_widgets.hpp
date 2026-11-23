#pragma once

#include <charconv>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "admin/entity_snapshot.hpp"
#include "text.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	// What is left of this header after the generic pieces moved out.
	//
	// The widget builders (set_plain_text, add_cell, add_table, add_paragraph,
	// add_heading and the rest) now live in widgets/ui_text.hpp, and trim()
	// in text.hpp. They were never admin-specific; being in this namespace was
	// what kept tasks/, widgets/ and pages/ from using them, so those modules
	// wrote the same calls out by hand 82 times instead. paths.hpp carries the
	// same note about a hand-maintained list that drifted twice before it was
	// made the single source.
	//
	// The `using` declarations below mean no call site in admin/ changed when
	// they moved. What remains defined here is the part that genuinely is
	// about this module: an entity kind's display word, and a revision summary.

	using ui::add_cell;
	using ui::add_header_cell;
	using ui::add_heading;
	using ui::add_paragraph;
	using ui::add_row;
	using ui::add_row_header;
	using ui::add_table;
	using ui::add_tagged;
	using ui::add_text;
	using ui::set_plain_text;

	// Leading and trailing whitespace off a person-typed field. A slug typed
	// with a trailing space is not the slug the coach believes they typed.
	//
	// Forwards to text::trim_copy rather than text::trim: every caller here
	// passes a temporary (`trim(control->valueText().toUTF8())`), and the
	// view-returning overload is deleted for exactly that argument — see the
	// note on text::trim about what it would otherwise return a view into.
	inline std::string trim(std::string_view value) { return text::trim_copy(value); }

	// from_chars rather than stoi: a numeric field is free text a coach types,
	// and stoi throws on "" and on "abc". A malformed number must leave the
	// stored value alone, not abort the save with an exception escaping into a
	// Wt event handler — where it becomes a 500 rather than a message.
	inline int parse_int(std::string_view value, int fallback)
	{
		const auto trimmed = text::trim(value);
		int        result  = 0;
		const auto begin   = trimmed.data();
		const auto end     = begin + trimmed.size();
		const auto parsed  = std::from_chars(begin, end, result);
		if(parsed.ec != std::errc{} || parsed.ptr != end)
		{
			return fallback;
		}
		return result;
	}

	// An entity kind as a table cell reads it.
	//
	// Sentence case, and separate from to_string(): that one is the spelling
	// stored in the database and in a snapshot's discriminator, and it must
	// not move because a screen wanted a capital letter. Shared by the history
	// screen and the dashboard, which show the same rows — two copies of this
	// mapping would let one screen call something a "Page" while the other
	// called it a "page", which reads as two different things.
	inline std::string kind_word(entity_kind kind)
	{
		switch(kind)
		{
			case entity_kind::page:
				return "Page";
			case entity_kind::robot:
				return "Robot";
			case entity_kind::sponsor:
				return "Sponsor";
			case entity_kind::event:
				return "Event";
		}
		return "Unknown";
	}

	// A revision summary from the list of fields a save moved.
	//
	// Never empty, and that is the rule rather than an accident: a save that
	// changed nothing is worth seeing, because "someone pressed Save and
	// nothing moved" is itself the answer to "why does this still look wrong".
	// An empty history cell reads as a bug instead.
	//
	// Not text::join: the last separator is " and ", not the one between the
	// others, because this is a sentence rather than a list.
	inline std::string describe_changes(const std::vector<std::string>& changed)
	{
		if(changed.empty())
		{
			return "Saved with no changes";
		}

		std::string out = "Changed ";
		for(std::size_t i = 0; i < changed.size(); ++i)
		{
			if(i > 0)
			{
				out += i + 1 == changed.size() ? " and " : ", ";
			}
			out += changed[i];
		}
		return out;
	}

	// One field of a before/after pair, named if it moved.
	//
	// The four describe_*_change functions wrote this out as a four-line `if`
	// once per field — about 25 times between them. Aligned as one call per
	// line, the whole field list is visible at once, which is what makes a
	// MISSING line noticeable: a field added to an entry struct and not to its
	// describe function silently reports "Saved with no changes" forever.
	template<class T>
	void note_if_changed(std::vector<std::string>& changed,
	                     const T&                  before,
	                     const T&                  after,
	                     std::string_view          label)
	{
		if(before != after)
		{
			changed.emplace_back(label);
		}
	}
} // namespace admin
