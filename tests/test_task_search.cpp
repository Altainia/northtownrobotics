#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "tasks/task_search.hpp"

using Words = std::vector<std::string>;

TEST_CASE("search: the query's spelling and the normalised text", "[task_search]")
{
	CHECK(tasks::search_query_text("  zip \t  ties ") == "zip ties");
	CHECK(tasks::search_text("**Zip-ties** (100) \xC3\x97"
	                         "4") == "  zip ties    100  \xC3\x97"
	                                 "4");
	CHECK(tasks::word_forms("batteries") == Words{"batteries", "battery", "batterie"});
	CHECK(tasks::word_forms("glasses") == Words{"glasses", "glass", "glasse"});
	CHECK(tasks::word_forms("wheels") == Words{"wheels", "wheel"});
	CHECK(tasks::word_forms("battery") == Words{"battery", "batteries"});
	CHECK(tasks::word_forms("is") == Words{"is"});
	CHECK(tasks::word_forms("class") == Words{"class"});
}

TEST_CASE("search: every word must be found, in any field", "[task_search]")
{
	const auto hit =
	  tasks::match_task(tasks::parse_query("omni Spares"), "Order omni wheels", "", "Spares\nZip ties");
	CHECK(hit.matched);
	CHECK(hit.score == 4);
	CHECK(hit.in_title);
	CHECK_FALSE(hit.in_description);
	CHECK(hit.in_checklist);
	CHECK_FALSE(
	  tasks::match_task(tasks::parse_query("omni bearings"), "Order omni wheels", "", "Spares\nZip ties").matched);
}

TEST_CASE("search: the start of a word or inside one, never across two", "[task_search]")
{
	CHECK(tasks::match_task(tasks::parse_query("heel"), "Wheels", "", "").matched);
	CHECK(tasks::match_task(tasks::parse_query("zip ties"), "Zip-ties", "", "").matched);
	CHECK_FALSE(tasks::match_task(tasks::parse_query("pties"), "zip ties", "", "").matched);
}

TEST_CASE("search: plain plurals both ways, and short words stay whole", "[task_search]")
{
	CHECK(tasks::match_task(tasks::parse_query("batteries"), "AA battery", "", "").matched);
	CHECK(tasks::match_task(tasks::parse_query("battery"), "AA batteries", "", "").matched);
	CHECK(tasks::match_task(tasks::parse_query("wheels"), "omni wheel", "", "").matched);
	CHECK(tasks::match_task(tasks::parse_query("glasses"), "safety glass", "", "").matched);
	CHECK(tasks::match_task(tasks::parse_query("is"), "This list", "", "").matched);
	CHECK_FALSE(tasks::match_task(tasks::parse_query("is"), "Drill", "", "").matched);
}

TEST_CASE("search: a word typed twice counts once", "[task_search]")
{
	CHECK(tasks::match_task(tasks::parse_query("wheel wheel"), "Wheels", "", "").score == 3);
}

TEST_CASE("search: Markdown symbols are spaces", "[task_search]")
{
	const std::string description = "[Buy](https://example.com/zip) **now**";
	CHECK(tasks::match_task(tasks::parse_query("buy now"), "", description, "").matched);
	CHECK(tasks::match_task(tasks::parse_query("example"), "", description, "").matched);
}

TEST_CASE("search: other letters are compared as typed", "[task_search]")
{
	CHECK(tasks::match_task(tasks::parse_query("\xC3\x9Cnion"), "\xC3\x9Cnion Pacific", "", "").matched);
	CHECK_FALSE(tasks::match_task(tasks::parse_query("\xC3\xBCnion"), "\xC3\x9Cnion Pacific", "", "").matched);
}

TEST_CASE("search: a query of punctuation alone matches everything", "[task_search]")
{
	const auto query = tasks::parse_query("#?");
	CHECK(query.empty());
	const auto hit = tasks::match_task(query, "Anything", "", "");
	CHECK(hit.matched);
	CHECK(hit.score == 0);
	CHECK_FALSE(hit.in_title);
}

TEST_CASE("search: where it matched, in words", "[task_search]")
{
	CHECK(tasks::found_in_text({true, 3, true, false, false}) == "Found in the title.");
	CHECK(tasks::found_in_text({true, 3, true, false, true}) == "Found in the title and a checklist.");
	CHECK(tasks::found_in_text({true, 3, true, true, true}) ==
	      "Found in the title, the description and a checklist.");
	CHECK(tasks::found_in_text({true, 0, false, false, false}).empty());
	CHECK(tasks::found_count_text(1) == "1 task found.");
	CHECK(tasks::found_count_text(4) == "4 tasks found.");
	CHECK(tasks::no_match_text("wheels") == "No tasks match \xE2\x80\x9Cwheels\xE2\x80\x9D.");
}

TEST_CASE("search: a description-only match scores 1 and names only the description", "[task_search]")
{
	const auto hit = tasks::match_task(tasks::parse_query("solder"), "Wire the board", "Use solder here", "");
	CHECK(hit.matched);
	CHECK(hit.score == 1);
	CHECK(hit.in_description);
	CHECK_FALSE(hit.in_title);
	CHECK_FALSE(hit.in_checklist);
}

TEST_CASE("search: a word found in every place scores 3, not more", "[task_search]")
{
	const auto hit = tasks::match_task(tasks::parse_query("solder"), "Solder", "solder it", "Solder iron");
	CHECK(hit == tasks::search_hit{true, 3, true, true, true});
}

TEST_CASE("search: every place combination in words", "[task_search]")
{
	CHECK(tasks::found_in_text({true, 1, false, true, false}) == "Found in the description.");
	CHECK(tasks::found_in_text({true, 1, false, false, true}) == "Found in a checklist.");
	CHECK(tasks::found_in_text({true, 4, true, true, false}) == "Found in the title and the description.");
	CHECK(tasks::found_in_text({true, 2, false, true, true}) == "Found in the description and a checklist.");
}

TEST_CASE("search: empty and blank input, and counts", "[task_search]")
{
	CHECK(tasks::parse_query("").empty());
	CHECK(tasks::parse_query("   ").empty());
	CHECK(tasks::search_query_text("").empty());
	CHECK(tasks::search_query_text("   ").empty());
	CHECK(tasks::search_query_text("a\nb") == "a b");
	CHECK(tasks::found_count_text(0) == "0 tasks found.");
}

TEST_CASE("search: forms of words ending in ies and es", "[task_search]")
{
	// "ty" is shorter than 3 and dropped, but the form without its "s" stays.
	CHECK(tasks::word_forms("ties") == Words{"ties", "tie"});
	CHECK(tasks::word_forms("pies") == Words{"pies", "pie"});
	CHECK(tasks::match_task(tasks::parse_query("ties"), "Zip tie", "", "").matched);
	CHECK(tasks::word_forms("boxes") == Words{"boxes", "box", "boxe"});
}

TEST_CASE("search: es is taken off only after s, x, z, ch, sh or o", "[task_search]")
{
	CHECK(tasks::word_forms("batches") == Words{"batches", "batch", "batche"});
	CHECK(tasks::word_forms("brushes") == Words{"brushes", "brush", "brushe"});
	CHECK(tasks::word_forms("heroes") == Words{"heroes", "hero", "heroe"});
	// Otherwise only the "s": "not" and "tim" are words of their own.
	CHECK(tasks::word_forms("notes") == Words{"notes", "note"});
	CHECK(tasks::word_forms("times") == Words{"times", "time"});
	CHECK(tasks::word_forms("lines") == Words{"lines", "line"});
	// After an o only when a stem of 4 or more is left: never "sho".
	CHECK(tasks::word_forms("shoes") == Words{"shoes", "shoe"});
	CHECK_FALSE(tasks::match_task(tasks::parse_query("notes"), "We cannot do it", "", "").matched);
	CHECK_FALSE(tasks::match_task(tasks::parse_query("times"), "Tim's wiring", "", "").matched);
	CHECK(tasks::match_task(tasks::parse_query("notes"), "Meeting note", "", "").matched);
}

TEST_CASE("search: Unicode spaces and punctuation are spaces, letters stay as typed", "[task_search]")
{
	// U+2019 right single quote, U+00A0 no-break space, U+201C / U+201D, U+2014.
	CHECK(tasks::search_text("Driver\xE2\x80\x99s\xC2\xA0station") == "driver s station");
	CHECK(tasks::search_text("\xE2\x80\x9C"
	                         "fast\xE2\x80\x9D\xE2\x80\x94now") == " fast  now");
	CHECK(tasks::search_text("\xC2\xAB"
	                         "a\xC2\xBB\xC2\xB7"
	                         "b") == " a  b");
	CHECK(tasks::search_text("\xC3\x9Cnion") == "\xC3\x9Cnion");
	CHECK(tasks::match_task(tasks::parse_query("driver\xE2\x80\x99s"), "Driver's station", "", "").matched);
	CHECK(tasks::match_task(tasks::parse_query("drivers"), "Driver\xE2\x80\x99s station", "", "").matched);
	CHECK(tasks::match_task(tasks::parse_query("O\xE2\x80\x99"
	                                           "Brien"),
	                        "Call O'Brien", "", "")
	        .matched);
	CHECK(tasks::parse_query("\xE2\x80\x94 \xE2\x80\x9C").empty());
}
