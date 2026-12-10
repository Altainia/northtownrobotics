#pragma once

#include <string_view>

#include "content/page.hpp"
#include "content/robot.hpp"
#include "text.hpp"

namespace content
{
	// The marker the recreation uses for something the live site does not
	// publish. Spelled once, here: the public renderers hide text that is a
	// marker, and admin::needs_input_marker (the overview's count, README.md's
	// grep) is this same constant.
	inline constexpr std::string_view needs_input_marker = "NEEDS-INPUT";

	// True when `text`, trimmed, starts with the marker. A marker later in
	// real prose does not count: hiding that body would hide real text.
	inline constexpr bool is_needs_input(std::string_view text)
	{
		return text::trim(text).starts_with(needs_input_marker);
	}

	// Text a visitor may see: not blank, and not a marker. Every public
	// renderer asks this before it prints a field, so the site's bookkeeping
	// never reaches a public page; the admin worklists are where it shows.
	inline constexpr bool is_shown_text(std::string_view text)
	{
		return !text::is_blank(text) && !is_needs_input(text);
	}
	// Whether a visitor may reach this page: published, and titled with text a
	// visitor may see — the title is the page's h1, its tab title and its
	// identity, so a page titled with a marker is the ordinary 404, exactly as
	// an unpublished one is (an administrator still previews it). The nav
	// also leaves out a page whose nav label is not shown text (nav::build).
	inline bool is_for_visitors(const page_entry& page)
	{
		return page.published && !is_needs_input(page.title);
	}

	// The banner an administrator previewing the page reads, saying why a
	// visitor cannot see it; empty when a visitor can. Text, not a color: a
	// coach who cannot tell a hidden page from a live one fixes the wrong thing.
	inline std::string_view why_hidden_from_visitors(const page_entry& page)
	{
		const bool marked = is_needs_input(page.title);
		if(!page.published && marked)
		{
			return "Not published, and its title is still marked NEEDS-INPUT — only administrators can see this page.";
		}
		if(!page.published)
		{
			return "Not published — only administrators can see this page.";
		}
		if(marked)
		{
			return "Its title is still marked NEEDS-INPUT, so visitors get “page not found” — only administrators "
			       "can see this page.";
		}
		return {};
	}

	// Whether a visitor may reach this robot's page: published (Live, not Not
	// on site), and named with text. A robot's name is its page's h1 and
	// identity, so one named with a marker is the ordinary 404 too.
	inline bool is_for_visitors(const robot_entry& robot)
	{
		return robot.published && !is_needs_input(robot.name);
	}
} // namespace content
