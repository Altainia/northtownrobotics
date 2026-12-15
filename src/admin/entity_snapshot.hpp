#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "content/event.hpp"
#include "content/page.hpp"
#include "content/robot.hpp"
#include "content/sponsor.hpp"

namespace admin
{
	// Which tier-1 entity a revision describes.
	//
	// Tier-2 is deliberately absent. A revision retains what a row used to
	// say, which for staff, alumni and media items means retaining a
	// person's name or photo caption after they have asked to be removed —
	// quietly breaking the guarantee README.md makes in as many words.
	// Tier-2 gets timestamped manifest backups instead (Part B).
	enum class entity_kind
	{
		page,
		robot,
		sponsor,
		event,
	};

	std::string_view           to_string(entity_kind kind);
	std::optional<entity_kind> entity_kind_from_string(std::string_view text);

	// A page and its sections as one unit. Reverting a section
	// independently of the page that orders it produces states that never
	// existed, so the snapshot is the pair.
	struct page_snapshot
	{
		page_entry                 page;
		std::vector<section_entry> sections;
	};

	// The same format seed_loader.cpp reads, so a snapshot and an exported
	// fixture are the same text.
	inline constexpr const char* datetime_format = "yyyy-MM-ddTHH:mm";
	// The shapes an event's date and time pickers take (and a browser with
	// no picker asks to be typed), quoted in every refusal, so the message
	// names the thing the coach has to type.
	inline const std::string date_example = "2026-03-12";
	inline const std::string time_example = "18:30";

	std::string to_json(const page_snapshot& snap);
	// A page's snapshot as a draft or a working copy holds it: everything
	// to_json writes but nav_order, which only the Pages list sets (toasts
	// and drag batch §6). page_from_json reads an old payload that still
	// holds an order; every reader of a draft takes the live order instead.
	std::string to_draft_json(const page_snapshot& snap);
	std::string to_json(const robot_entry& e);
	std::string to_json(const sponsor_entry& e);
	std::string to_json(const event_entry& e);
	// An item as a draft or a working copy holds it: a sponsor's is
	// everything to_json writes but sort_order, which only the Sponsors list
	// sets (sponsors drag design, Part 1); sponsor_from_json reads an old
	// payload that still holds one, and nothing that writes a draft to the
	// live row uses it (content_db::update_sponsor keeps the stored order). A
	// robot's and an event's are their to_json, so draft_item_editor writes
	// every kind one way.
	std::string to_draft_json(const robot_entry& e);
	std::string to_draft_json(const sponsor_entry& e);
	std::string to_draft_json(const event_entry& e);

	// nullopt for anything that does not parse. A corrupted snapshot must
	// not restore as a default-constructed entity: that would blank a page
	// and record the blanking as a successful revert.
	std::optional<page_snapshot> page_from_json(const std::string& text);
	std::optional<robot_entry>   robot_from_json(const std::string& text);
	std::optional<sponsor_entry> sponsor_from_json(const std::string& text);
	std::optional<event_entry>   event_from_json(const std::string& text);
} // namespace admin
