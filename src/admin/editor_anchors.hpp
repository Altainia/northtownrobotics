#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// The ids a "Used in" link lands on (docs/superpowers/specs/
// 2026-12-11-people-cards-used-in-design.md, §1): each is drawn by its editor
// and named by media_worklist's use_anchor, from this one spelling, so the
// link and the element cannot drift apart. resources/js/scroll_to_use.js
// scrolls to the element and highlights it.
namespace admin
{
	// A page section's block in the page editor: section-<id>, or
	// section-new-<n> for one the draft added (its id -n). Its fields are
	// prefixed the same way (section-<id>-body, …).
	inline std::string section_anchor(long long section_id)
	{
		return section_id < 0 ? "section-new-" + std::to_string(-section_id) : "section-" + std::to_string(section_id);
	}

	// The page editor's Page details block (slug, title, meta description…).
	inline constexpr std::string_view page_details_anchor = "page-details";

	// The robot editor's hero image field, and its gallery's album block.
	inline constexpr std::string_view robot_hero_anchor = "robot-hero-image";
	// The album block's id, album_draft_editor's "<prefix>-album" for the
	// robot editor's prefix "robot-gallery".
	inline constexpr std::string_view robot_gallery_anchor = "robot-gallery-album";
	// The sponsor editor's logo image field.
	inline constexpr std::string_view sponsor_logo_anchor = "sponsor-logo-image";

	// A person's card on /admin/media/people, by their index in the
	// manifest's staff or alumni array: never their name.
	inline std::string person_card_anchor(bool staff, std::size_t index)
	{
		return (staff ? "staff-card-" : "alumni-card-") + std::to_string(index);
	}
} // namespace admin
