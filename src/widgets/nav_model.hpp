#pragma once

#include <algorithm>
#include <ranges>
#include <string>
#include <vector>

#include "content/needs_input.hpp"
#include "content/page.hpp"

struct nav_item
{
	std::string slug;
	std::string label;
};

namespace nav
{
	// Navigation is derived from the page table rather than hard-coded, so it
	// cannot drift out of sync with the pages that exist. A published page with
	// an empty nav_label is reachable by URL but absent from the menu.
	inline std::vector<nav_item> build(const std::vector<page_entry>& pages)
	{
		std::vector<page_entry> visible;
		for(const auto& p: pages)
		{
			// A page visitors cannot reach (unpublished, or titled with a
			// NEEDS-INPUT marker) is not offered, nor one whose label is a
			// marker: the menu would print it.
			if(content::is_for_visitors(p) && content::is_shown_text(p.nav_label))
			{
				visible.push_back(p);
			}
		}
		// Stable: pages with the same order keep load_pages' (by id).
		std::ranges::stable_sort(visible,
		                         [](const page_entry& a, const page_entry& b) { return a.nav_order < b.nav_order; });

		std::vector<nav_item> out;
		out.reserve(visible.size());
		for(const auto& p: visible)
		{
			out.push_back(nav_item{p.slug, p.nav_label});
		}
		return out;
	}
} // namespace nav
