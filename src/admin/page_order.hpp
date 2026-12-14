#pragma once

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The order of the pages on /admin/pages, which is the order of the main
// navigation (docs/superpowers/specs/2026-12-13-toasts-drag-batch-design.md,
// §6). Pure: no Wt, no database.
//
// A move names a page and the place it takes in the list as drawn (its build:
// the drawn ids in order). What that place means is the pages either side of
// it there, so a move is refused as stale only when those neighbours (or the
// page itself) are gone, or no longer in that order; a page added since, or
// one moved elsewhere in the list, refuses nothing. Several people (and the
// e2e suite's parallel specs) add and move pages at once: a whole-list check
// would refuse a move for a change it does not touch.
namespace admin
{
	// The sentence a stale move is refused with, as the documents' is.
	inline constexpr std::string_view stale_list_sentence =
	  "This list changed since it was shown. Nothing was moved.";
	// A drafter's move of a page that is on the site now.
	inline constexpr std::string_view live_page_move_sentence =
	  "That page is on the site now; only a coach can move it.";
	// A move History could not record, or whose order could not be written.
	inline constexpr std::string_view order_not_saved_sentence =
	  "The new order could not be saved. Nothing was moved.";
	// The History summary of every move.
	inline constexpr std::string_view reorder_summary = "Reordered the pages";

	// The list as drawn: "5,6,9" ("" for none).
	inline std::string page_list_stamp(const std::vector<long long>& ids)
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

	// The ids a stamp names, in order; nullopt for anything page_list_stamp
	// does not write (an empty part, a sign, a repeat).
	inline std::optional<std::vector<long long>> parse_page_stamp(std::string_view stamp)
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

	// The list `current` (every page's id, in the order stored now) with page
	// `id` put at 0-based place `index` of `drawn` (the list as drawn, counted
	// with the page taken out), or nullopt when that place no longer exists:
	// `id` is not in both lists, `index` is past the end, or the page drawn
	// just before the place or just after it is gone or no longer before the
	// other. The page lands just after the one drawn before it (just before
	// the one drawn after it, for the first place); every other page keeps its
	// place relative to the rest.
	inline std::optional<std::vector<long long>> place_page(const std::vector<long long>& current,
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
		const auto at = [&](long long page) { return std::ranges::find(others, page); };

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
} // namespace admin
