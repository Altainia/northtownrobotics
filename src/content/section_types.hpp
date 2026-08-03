#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace content
{
	// Which of section_entry's editable columns a type actually uses.
	enum class section_field : std::uint8_t
	{
		heading   = 1U << 0,
		body      = 1U << 1,
		asset_key = 1U << 2,
	};

	constexpr std::uint8_t to_bits(section_field f)
	{
		return static_cast<std::uint8_t>(f);
	}

	struct section_type_info
	{
		std::string_view id;
		// Shown in the editor's type picker.
		std::string_view label;
		// What the asset_key column means for THIS type. Meaningless when
		// the type does not use the field.
		std::string_view asset_key_label;
		std::string_view asset_key_help;
		std::uint8_t     fields{0};
	};

	// Every section type the renderer knows, and what each one edits.
	//
	// This replaces a chain of string comparisons in section_renderers.cpp
	// whose only inventory was a header comment — which would have drifted
	// the first time someone added a renderer without updating it. The
	// editor needs to enumerate types anyway, so there is now one list and
	// both read it.
	//
	// The per-field labels matter more than they look. `gallery` overloads
	// asset_key to name an ALBUM, which it hands to media_db::load_album;
	// it is not an asset key at all. An editor that assumed one meaning for
	// the column would silently mislabel that field, and a coach who typed
	// a real asset key into it would get an empty gallery with no error.
	inline constexpr std::array<section_type_info, 11> section_types{{
	  {"hero", "Hero", "Asset key", "Key of the image shown above the heading.",
	   to_bits(section_field::heading) | to_bits(section_field::body) | to_bits(section_field::asset_key)},

	  {"text", "Text", "Asset key", "Key of an image shown below the body. Optional.",
	   to_bits(section_field::heading) | to_bits(section_field::body) | to_bits(section_field::asset_key)},

	  {"cards", "Cards", "Asset key", "Key of an image shown with the cards. Optional.",
	   to_bits(section_field::heading) | to_bits(section_field::body) | to_bits(section_field::asset_key)},

	  {"gallery", "Gallery", "Album",
	   "Name of the album to show, matching the album field on media items in the media manifest.",
	   to_bits(section_field::heading) | to_bits(section_field::body) | to_bits(section_field::asset_key)},

	  {"schedule", "Season schedule", "", "", to_bits(section_field::heading)},
	  {"upcoming", "Upcoming events", "", "", to_bits(section_field::heading)},
	  {"alumni", "Alumni list", "", "", to_bits(section_field::heading)},
	  {"staff", "Staff list", "", "", to_bits(section_field::heading)},
	  {"sponsors", "Sponsor list", "", "", to_bits(section_field::heading)},
	  {"contact_form", "Contact form", "", "", to_bits(section_field::heading)},
	  {"members_gate", "Members gate", "", "", to_bits(section_field::heading)},
	}};

	constexpr bool uses_field(const section_type_info& info, section_field f)
	{
		return (info.fields & to_bits(f)) != 0;
	}

	// Null for anything not in the table. An unknown type renders nothing
	// and logs, so a bad value degrades to a missing section rather than a
	// broken page.
	constexpr const section_type_info* find_section_type(std::string_view id)
	{
		for(const auto& info: section_types)
		{
			if(info.id == id)
			{
				return &info;
			}
		}
		return nullptr;
	}

	// The sponsor tiers sponsors_section.cpp renders, in display order.
	//
	// Sponsor.tier is free text in the fixtures, and a sponsor whose tier
	// does not match one of these strings renders NOWHERE — no error, no
	// warning, just absent. The editor offers a picker over this list so an
	// unrenderable value cannot be entered by hand.
	inline constexpr std::array<std::string_view, 3> sponsor_tiers{"Business", "Foundations", "Education"};
} // namespace content
