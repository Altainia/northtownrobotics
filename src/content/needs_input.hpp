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
	inline bool is_for_visitors(const page_entry& page) { return page.published && !is_needs_input(page.title); }

	// A robot's name is its page's h1 and identity: one named with a marker is
	// the ordinary 404.
	inline bool is_for_visitors(const robot_entry& robot) { return !is_needs_input(robot.name); }
} // namespace content
