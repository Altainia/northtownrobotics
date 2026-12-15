#pragma once

#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "admin/list_order.hpp"
#include "content/section_types.hpp"
#include "text.hpp"

// The Sponsors list's order: one table per tier, each its own list, a sponsor
// moved within its tier only (docs/superpowers/specs/
// 2026-12-15-sponsors-drag-document-headings-design.md, Part 1). Pure: no Wt,
// no database. The move's rules (stamps, a place among the drawn neighbours)
// are list_order.hpp's, shared with the Pages list.
namespace admin
{
	// Above the tables.
	inline constexpr std::string_view sponsor_order_note =
	  "Sponsors appear on the site in this order within each tier.";
	// A "Reordered the sponsors" row's place for a Revert in History.
	inline constexpr std::string_view sponsor_order_set_where = "The order is set on the Sponsors list.";
	// A drafter's move of a sponsor that is on the site now.
	inline constexpr std::string_view live_sponsor_move_sentence =
	  "That sponsor is on the site now; only a coach can move it.";

	// One tier's table: its tier as stored and its element id.
	struct sponsor_table
	{
		std::string tier;
		std::string id;

		bool operator==(const sponsor_table&) const = default;
	};

	// The tables for the tiers in `tiers` (each sponsor's, repeats allowed),
	// in the order the public page draws its tiers (content::sponsor_tiers),
	// then any tier it does not show, by name. A known tier's table is
	// sponsors-tier-<its slug>; another's sponsors-tier-other-<n>, counted
	// from 1, because a typed tier's slug could match another's.
	inline std::vector<sponsor_table> sponsor_tables(const std::vector<std::string>& tiers)
	{
		const std::set<std::string> present{tiers.begin(), tiers.end()};
		std::vector<sponsor_table>  tables;
		for(const auto known: content::sponsor_tiers)
		{
			if(present.contains(std::string{known}))
			{
				tables.push_back({std::string{known}, "sponsors-tier-" + text::slugify(known)});
			}
		}
		std::size_t other = 0;
		for(const auto& tier: present)
		{
			if(!std::ranges::contains(content::sponsor_tiers, std::string_view{tier}))
			{
				tables.push_back({tier, "sponsors-tier-other-" + std::to_string(++other)});
			}
		}
		return tables;
	}

	// A drop's toast: "Moved Acme to position 2 of 5 in Business."
	inline std::string sponsor_moved_sentence(const std::string& name, std::size_t position, std::size_t count,
	                                          const std::string& tier)
	{
		return "Moved " + name + " to position " + std::to_string(position) + " of " + std::to_string(count) + " in " +
		       tier + ".";
	}

	// Move up / Move down's toast: "Moved Acme up."
	inline std::string sponsor_stepped_sentence(const std::string& name, bool up)
	{
		return "Moved " + name + (up ? " up." : " down.");
	}
} // namespace admin
