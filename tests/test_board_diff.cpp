#include <catch2/catch_test_macros.hpp>

#include <vector>

#include "tasks/board_diff.hpp"

using tasks::board_changes;
using tasks::diff_board;
using tasks::drawn_card;
using tasks::status;

namespace
{
	drawn_card card(long long id, status column, int position, const char* fingerprint = "same")
	{
		return drawn_card{.id = id, .column = column, .position = position, .fingerprint = fingerprint};
	}

	bool empty(const board_changes& c)
	{
		return c.added.empty() && c.removed.empty() && c.moved.empty() && c.changed.empty();
	}
} // namespace

TEST_CASE("the same board is no change")
{
	const std::vector before{card(1, status::todo, 0), card(2, status::todo, 1), card(3, status::done, 0)};
	CHECK(empty(diff_board(before, before)));
	CHECK(empty(diff_board({}, {})));
}

TEST_CASE("a card in another column is moved")
{
	const std::vector before{card(1, status::todo, 0), card(2, status::todo, 1)};
	const std::vector after{card(2, status::todo, 0), card(1, status::review, 0)};
	const auto        changes = diff_board(before, after);
	CHECK(changes.moved == std::vector<long long>{1});
	// The card left behind only closed up: never tinted.
	CHECK(changes.changed.empty());
	CHECK(changes.added.empty());
	CHECK(changes.removed.empty());
}

TEST_CASE("a card reordered within its column is moved, and only that card")
{
	const std::vector before{card(1, status::todo, 0), card(2, status::todo, 1), card(3, status::todo, 2)};
	const std::vector after{card(3, status::todo, 0), card(1, status::todo, 1), card(2, status::todo, 2)};
	CHECK(diff_board(before, after).moved == std::vector<long long>{3});
}

TEST_CASE("cards that only close up or make room are not moved")
{
	// 2 leaves the column and 9 arrives at the top: 1 and 3 keep their
	// order, though their positions changed.
	const std::vector before{card(1, status::todo, 0), card(2, status::todo, 1), card(3, status::todo, 2)};
	const std::vector after{card(9, status::todo, 0), card(1, status::todo, 1), card(3, status::todo, 2),
	                        card(2, status::done, 0)};
	const auto        changes = diff_board(before, after);
	CHECK(changes.added == std::vector<long long>{9});
	CHECK(changes.moved == std::vector<long long>{2});
	CHECK(changes.changed.empty());
}

TEST_CASE("a new card is added, an archived or filtered-out one removed")
{
	const std::vector before{card(1, status::todo, 0), card(2, status::in_progress, 0)};
	// 2 was archived, or no longer matches the board's filter (no longer
	// "mine"): either way it is not in the fresh load.
	const std::vector after{card(1, status::todo, 0), card(5, status::in_progress, 0)};
	const auto        changes = diff_board(before, after);
	CHECK(changes.added == std::vector<long long>{5});
	CHECK(changes.removed == std::vector<long long>{2});
	CHECK(changes.moved.empty());
	CHECK(changes.changed.empty());
}

TEST_CASE("a card whose drawn fields differ is changed, in place")
{
	const std::vector before{card(1, status::todo, 0, "Old title"), card(2, status::todo, 1)};
	const std::vector after{card(1, status::todo, 0, "New title"), card(2, status::todo, 1)};
	const auto        changes = diff_board(before, after);
	CHECK(changes.changed == std::vector<long long>{1});
	CHECK(changes.moved.empty());
}

TEST_CASE("a moved card that also changed is moved, not both")
{
	const std::vector before{card(1, status::todo, 0, "a")};
	const std::vector after{card(1, status::done, 0, "b")};
	const auto        changes = diff_board(before, after);
	CHECK(changes.moved == std::vector<long long>{1});
	CHECK(changes.changed.empty());
}

TEST_CASE("a change the card does not draw is no change")
{
	// The fingerprint is what the card draws; a description edit leaves it
	// as it was, so nothing is redrawn and nothing is tinted.
	const std::vector before{card(1, status::todo, 0, "Mount|Mechanical|Due Dec 4")};
	const std::vector after{card(1, status::todo, 0, "Mount|Mechanical|Due Dec 4")};
	CHECK(empty(diff_board(before, after)));
}

TEST_CASE("each list is in ascending id order, whatever order the cards came in")
{
	const std::vector before{card(4, status::todo, 0), card(3, status::todo, 1)};
	const std::vector after{card(8, status::done, 1), card(7, status::done, 0)};
	const auto        changes = diff_board(before, after);
	CHECK(changes.added == std::vector<long long>{7, 8});
	CHECK(changes.removed == std::vector<long long>{3, 4});
}
