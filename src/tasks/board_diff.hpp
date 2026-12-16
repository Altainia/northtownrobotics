#pragma once

#include <string>
#include <vector>

#include "tasks/task.hpp"

// What changed on the task board between what a tab drew and a fresh load
// (spec 2026-12-15-dynamic-updates-design.md, "The board, updating in
// place"). Pure: no widget, no database read.
namespace tasks
{
	// A card as the board drew it: its column, its place in that column
	// (0 at the top), and everything else it draws as one string, so a
	// change the card does not draw (a description, a comment) is no change.
	struct drawn_card
	{
		long long   id{0};
		status      column{status::todo};
		int         position{0};
		std::string fingerprint;
	};

	// Each list is in ascending id order.
	//   added    in the fresh load only (created, unarchived, now matching
	//            the board's filter);
	//   removed  in the drawing only (archived, deleted, no longer matching);
	//   moved    in another column, or out of order among the cards of its
	//            column that were there before (the fewest such: the cards
	//            that only closed up or made room are not moved);
	//   changed  neither moved nor gone, with a different fingerprint.
	struct board_changes
	{
		std::vector<long long> added;
		std::vector<long long> removed;
		std::vector<long long> moved;
		std::vector<long long> changed;
	};

	board_changes diff_board(const std::vector<drawn_card>& before, const std::vector<drawn_card>& after);
} // namespace tasks
