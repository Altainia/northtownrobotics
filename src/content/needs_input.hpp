#pragma once

#include <string_view>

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
} // namespace content
