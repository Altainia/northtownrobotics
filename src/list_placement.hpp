#pragma once

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A list whose order is set by dragging and by Move up / Move down: the
// stamp a list is drawn with, and where a moved item lands among the items
// as stored now. Pure, domain-neutral: no Wt, no database, no screen. The
// Pages list, the Sponsors list (admin/list_order.hpp, which adds their
// History summaries and sentences) and the team documents' headings
// (documents/document_db.cpp) read it.
//
// A move names an item and the place it takes in the list as drawn (its
// stamp: the drawn ids in order). What that place means is the items either
// side of it there, so a move is refused as stale only when those neighbours
// (or the item itself) are gone, or no longer in that order; an item added
// since, or one moved elsewhere in the list, refuses nothing. Several people
// (and the e2e suite's parallel specs) add and move items at once: a
// whole-list check would refuse a move for a change it does not touch.
namespace list_order
{
	// The sentence a stale move is refused with, on every such list.
	inline constexpr std::string_view stale_list_sentence =
	  "This list changed since it was shown. Nothing was moved.";

	// The list as drawn: "5,6,9" ("" for none).
	inline std::string list_stamp(const std::vector<long long>& ids)
	{
		std::string stamp;
		for(const auto id: ids)
		{
			if(!stamp.empty())
			{
				stamp += ',';
			}
			stamp += std::to_string(id);
		}
		return stamp;
	}

	// The ids a stamp names, in order; nullopt for anything list_stamp does
	// not write (an empty part, a sign, a repeat).
	inline std::optional<std::vector<long long>> parse_list_stamp(std::string_view stamp)
	{
		std::vector<long long> ids;
		if(stamp.empty())
		{
			return ids;
		}
		while(true)
		{
			const auto comma = stamp.find(',');
			const auto part  = stamp.substr(0, comma);
			long long  id    = 0;
			const auto end   = part.data() + part.size();
			if(part.empty() || part.front() == '-' || part.front() == '+' ||
			   std::from_chars(part.data(), end, id).ptr != end || id <= 0 || std::ranges::contains(ids, id))
			{
				return std::nullopt;
			}
			ids.push_back(id);
			if(comma == std::string_view::npos)
			{
				return ids;
			}
			stamp.remove_prefix(comma + 1);
		}
	}

	// The list `current` (every item's id, in the order stored now) with item
	// `id` put at 0-based place `index` of `drawn` (the list as drawn, counted
	// with the item taken out), or nullopt when that place no longer exists:
	// `id` is not in both lists, `index` is past the end, or the item drawn
	// just before the place or just after it is gone or no longer before the
	// other. The item lands just after the one drawn before it (just before
	// the one drawn after it, for the first place); every other item keeps its
	// place relative to the rest, which is what lets a drafter place their own
	// item among live ones they may not move.
	inline std::optional<std::vector<long long>> place_in_list(const std::vector<long long>& current,
	                                                           const std::vector<long long>& drawn, long long id,
	                                                           std::size_t index)
	{
		if(!std::ranges::contains(current, id) || !std::ranges::contains(drawn, id))
		{
			return std::nullopt;
		}
		std::vector<long long> others_drawn;
		for(const auto other: drawn)
		{
			if(other != id)
			{
				others_drawn.push_back(other);
			}
		}
		if(index > others_drawn.size())
		{
			return std::nullopt;
		}
		std::vector<long long> others;
		for(const auto other: current)
		{
			if(other != id)
			{
				others.push_back(other);
			}
		}
		const auto at = [&](long long item) { return std::ranges::find(others, item); };

		const std::optional<long long> before =
		  index > 0 ? std::optional<long long>{others_drawn[index - 1]} : std::nullopt;
		const std::optional<long long> after =
		  index < others_drawn.size() ? std::optional<long long>{others_drawn[index]} : std::nullopt;
		if((before.has_value() && at(*before) == others.end()) || (after.has_value() && at(*after) == others.end()))
		{
			return std::nullopt;
		}
		if(before.has_value() && after.has_value() && at(*before) > at(*after))
		{
			return std::nullopt;
		}
		auto where = before.has_value() ? std::next(at(*before)) : after.has_value() ? at(*after) : others.end();
		others.insert(where, id);
		return others;
	}
} // namespace list_order
