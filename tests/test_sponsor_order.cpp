#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "admin/list_order.hpp"
#include "admin/sponsor_order.hpp"

// The Sponsors list's order (docs/superpowers/specs/
// 2026-12-15-sponsors-drag-document-headings-design.md, Part 1): its tables,
// its stamps, a move's place and its sentences. Pure, no Wt.

TEST_CASE("a list's stamp is its ids in order, and only that reads back", "[list_order]")
{
	CHECK(admin::list_stamp({5, 6, 9}) == "5,6,9");
	CHECK(admin::list_stamp({}).empty());
	CHECK(admin::parse_list_stamp("5,6,9") == std::vector<long long>{5, 6, 9});
	CHECK(admin::parse_list_stamp("") == std::vector<long long>{});
	CHECK_FALSE(admin::parse_list_stamp("5,,6").has_value());
	CHECK_FALSE(admin::parse_list_stamp("5,5").has_value());
	CHECK_FALSE(admin::parse_list_stamp("+5").has_value());
	CHECK_FALSE(admin::parse_list_stamp("0").has_value());
}

TEST_CASE("place_in_list keeps the others' order, and refuses a place whose neighbours moved", "[list_order]")
{
	CHECK(admin::place_in_list({1, 2, 3}, {1, 2, 3}, 3, 0) == std::vector<long long>{3, 1, 2});
	// A drafter's sponsor among live ones: theirs moves, the rest keep order.
	CHECK(admin::place_in_list({1, 2, 9, 3}, {1, 2, 9, 3}, 9, 1) == std::vector<long long>{1, 9, 2, 3});
	// One added since at the end refuses nothing.
	CHECK(admin::place_in_list({1, 2, 3, 4}, {1, 2, 3}, 3, 0) == std::vector<long long>{3, 1, 2, 4});
	CHECK_FALSE(admin::place_in_list({2, 1, 3}, {1, 2, 3}, 3, 1).has_value());
	CHECK_FALSE(admin::place_in_list({1, 3}, {1, 2, 3}, 3, 1).has_value());
}

TEST_CASE("History's reorder summaries name the kind, and nothing else is one", "[list_order]")
{
	CHECK(admin::page_reorder_summary == "Reordered the pages");
	CHECK(admin::sponsor_reorder_summary == "Reordered the sponsors");
	CHECK(admin::is_reorder_summary("Reordered the pages"));
	CHECK(admin::is_reorder_summary("Reordered the sponsors"));
	CHECK_FALSE(admin::is_reorder_summary("Reordered the robots"));
	CHECK_FALSE(admin::is_reorder_summary("Edited the sponsor 'Acme'"));
	CHECK_FALSE(admin::is_reorder_summary(""));
}

TEST_CASE("the Sponsors list draws the public page's tiers first, then any other tier", "[sponsor_order]")
{
	CHECK(admin::sponsor_tables({"Education", "Business"}) ==
	      std::vector<admin::sponsor_table>{{"Business", "sponsors-tier-business"},
	                                        {"Education", "sponsors-tier-education"}});
	// A tier the site does not show, after the known ones, by name, each
	// once, numbered among the others (a typed tier is no id).
	CHECK(admin::sponsor_tables({"gold", "Foundations", "Bronze <b>", "gold", "Business"}) ==
	      std::vector<admin::sponsor_table>{{"Business", "sponsors-tier-business"},
	                                        {"Foundations", "sponsors-tier-foundations"},
	                                        {"Bronze <b>", "sponsors-tier-other-1"},
	                                        {"gold", "sponsors-tier-other-2"}});
	CHECK(admin::sponsor_tables({}).empty());
}

TEST_CASE("a sponsor's move is said with its tier", "[sponsor_order]")
{
	CHECK(admin::sponsor_moved_sentence("Acme", 2, 5, "Business") == "Moved Acme to position 2 of 5 in Business.");
	CHECK(admin::sponsor_stepped_sentence("Acme", true) == "Moved Acme up.");
	CHECK(admin::sponsor_stepped_sentence("Acme", false) == "Moved Acme down.");
	CHECK(admin::sponsor_order_note == "Sponsors appear on the site in this order within each tier.");
	CHECK(admin::sponsor_order_set_where == "The order is set on the Sponsors list.");
	CHECK(admin::live_sponsor_move_sentence == "That sponsor is on the site now; only a coach can move it.");
	CHECK(admin::stale_list_sentence == "This list changed since it was shown. Nothing was moved.");
}
