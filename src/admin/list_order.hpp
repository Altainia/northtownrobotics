#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "list_placement.hpp"

// A list whose order is set by dragging and by Move up / Move down, live at
// once and outside drafts: the Pages list's menu order
// (docs/superpowers/specs/2026-12-13-toasts-drag-batch-design.md, §6) and
// the Sponsors list's order within a tier
// (docs/superpowers/specs/2026-12-15-sponsors-drag-document-headings-design.md,
// Part 1): their History summaries and sentences. Pure: no Wt, no database.
// page_order.hpp and sponsor_order.hpp hold each list's own words; the rules
// that place an item are src/list_placement.hpp's, which the team documents'
// headings share.
//
// A move names an item and the place it takes in the list as drawn (its
// stamp: the drawn ids in order). What that place means is the items either
// side of it there, so a move is refused as stale only when those neighbours
// (or the item itself) are gone, or no longer in that order; an item added
// since, or one moved elsewhere in the list, refuses nothing. Several people
// (and the e2e suite's parallel specs) add and move items at once: a
// whole-list check would refuse a move for a change it does not touch.
namespace admin
{
	// The sentence a stale move is refused with, as the documents' is.
	using list_order::stale_list_sentence;
	// A move History could not record, or whose order could not be written.
	inline constexpr std::string_view order_not_saved_sentence =
	  "The new order could not be saved. Nothing was moved.";

	// The History summary of every move on a list, one per kind. A row with
	// one records the item as it stood, offers no Revert (an order is the
	// list's, never a revert's), is skipped by latest_revision_id (it changes
	// no content) and is the only row revision_db::withdraw_reorder removes.
	inline constexpr std::string_view page_reorder_summary    = "Reordered the pages";
	inline constexpr std::string_view sponsor_reorder_summary = "Reordered the sponsors";

	// Every one of them: is_reorder_summary and latest_revision_id's filter
	// both read this array, so a new list's summary is added here alone.
	inline constexpr std::array<std::string_view, 2> reorder_summaries{page_reorder_summary,
	                                                                   sponsor_reorder_summary};

	inline bool is_reorder_summary(std::string_view summary)
	{
		return std::ranges::find(reorder_summaries, summary) != reorder_summaries.end();
	}

	// The pure rules (list_stamp, parse_list_stamp, place_in_list) are the
	// neutral src/list_placement.hpp's, named here too for the admin screens.
	using list_order::list_stamp;
	using list_order::parse_list_stamp;
	using list_order::place_in_list;
} // namespace admin
