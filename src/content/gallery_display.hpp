#pragma once

#include <array>
#include <string>
#include <string_view>

// How a gallery section lays out its photos (section_entry::gallery_display).
// Stored as its spelling, in the section table, content/*.json and every
// snapshot; anything else, a missing key included, reads as automatic, so a
// snapshot from before the setting existed (History, a draft, a working copy,
// an old export) is the gallery it always was.
namespace content
{
	enum class gallery_display
	{
		// A grid, or a strip when there are more photos than the screen
		// has room for (the stylesheet decides, by width, from the count).
		automatic,
		// Every photo in one 4:3 frame.
		grid,
		// One row at a fixed height, each photo whole, sliding sideways.
		strip
	};

	struct gallery_display_option
	{
		gallery_display  value;
		std::string_view spelling;
		std::string_view label;
	};

	// In the order the editor's Display select offers them.
	inline constexpr std::array<gallery_display_option, 3> gallery_displays{{
	  {gallery_display::automatic, "automatic", "Automatic"},
	  {gallery_display::grid, "grid", "Grid"},
	  {gallery_display::strip, "strip", "Strip"},
	}};

	inline constexpr std::string_view to_string(gallery_display d)
	{
		for(const auto& option: gallery_displays)
		{
			if(option.value == d)
			{
				return option.spelling;
			}
		}
		return "automatic";
	}

	inline constexpr gallery_display gallery_display_of(std::string_view spelling)
	{
		for(const auto& option: gallery_displays)
		{
			if(option.spelling == spelling)
			{
				return option.value;
			}
		}
		return gallery_display::automatic;
	}

	// The stored spelling for whatever was read: a known one as it is,
	// anything else "automatic".
	inline std::string normalize_gallery_display(std::string_view spelling)
	{
		return std::string{to_string(gallery_display_of(spelling))};
	}
} // namespace content
