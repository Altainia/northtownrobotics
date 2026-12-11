#pragma once

#include <Wt/WContainerWidget.h>

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

// /admin/media/people's cards (docs/superpowers/specs/
// 2026-12-11-people-cards-used-in-design.md, §2): one grid per section, a
// card per person, its picture or the person placeholder and the name on one
// line. With JavaScript a card is a tile button opening the person popup;
// without, a link to the person's own page. Tier 2: the name is text and an
// accessible name, never an address.
namespace admin
{
	struct person_card
	{
		// person_card_anchor's: a Used in link lands on it.
		std::string id;
		std::string name;
		// "<name>, position 2 of 7" or "<name>, Class of 2024".
		std::string accessible_name;
		// The picture's address, or empty for the placeholder.
		std::string picture;
		bool        on_site{true};
		// The person's index in the manifest's array.
		std::size_t index{0};
		// Their page without JavaScript.
		std::string page_path;
	};

	// The grid `grid_id` in `parent`, drawn whole into a new container (Wt
	// 4.15 cannot create a <button> container inside a rendered one in an
	// Ajax update). `open` gets a card's `index`. The list carries
	// data-people-grid and data-drag, "on" with scripts and two or more
	// cards, else "off".
	void add_people_grid(Wt::WContainerWidget* parent, const std::string& grid_id,
	                     const std::vector<person_card>& cards, const std::function<void(std::size_t index)>& open);
} // namespace admin
