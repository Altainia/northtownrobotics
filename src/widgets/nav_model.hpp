#pragma once

#include <algorithm>
#include <string>
#include <vector>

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
			if(p.published && !p.nav_label.empty())
			{
				visible.push_back(p);
			}
		}
		std::sort(visible.begin(),
		          visible.end(),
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
