#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "admin/list_order.hpp"

// The order of the pages on /admin/pages, which is the order of the main
// navigation (docs/superpowers/specs/2026-12-13-toasts-drag-batch-design.md,
// §6). Pure: no Wt, no database. The rules are list_order.hpp's, shared with
// the Sponsors list; these are the Pages list's names for them.
namespace admin
{
	// A drafter's move of a page that is on the site now.
	inline constexpr std::string_view live_page_move_sentence =
	  "That page is on the site now; only a coach can move it.";

	inline std::string page_list_stamp(const std::vector<long long>& ids)
	{
		return list_stamp(ids);
	}

	inline std::optional<std::vector<long long>> parse_page_stamp(std::string_view stamp)
	{
		return parse_list_stamp(stamp);
	}

	inline std::optional<std::vector<long long>> place_page(const std::vector<long long>& current,
	                                                        const std::vector<long long>& drawn, long long id,
	                                                        std::size_t index)
	{
		return place_in_list(current, drawn, id, index);
	}
} // namespace admin
