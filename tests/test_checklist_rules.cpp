// test_checklist_rules — a checklist's name and items as typed, a pasted list,
// the card's mark and every refusal's sentence (tasks/checklist_rules.hpp).
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "tasks/checklist_rules.hpp"

TEST_CASE("checklist_rules: checklist names and items are one trimmed line, held to their length in characters",
          "[checklist_rules]")
{
	CHECK(tasks::checklist_name_from("  Shopping \t").value() == "Shopping");
	CHECK(tasks::checklist_name_from("   ").error() == tasks::checklist_error::blank_name);
	CHECK(tasks::checklist_name_from(std::string(80, 'a')).has_value());
	CHECK(tasks::checklist_name_from(std::string(81, 'a')).error() == tasks::checklist_error::name_too_long);
	// 80 two-byte letters are 80 characters, not 160
	std::string e80;
	for(int i = 0; i < 80; ++i)
	{
		e80 += "\xC3\xA9";
	}
	CHECK(tasks::checklist_name_from(e80).has_value());
	CHECK(tasks::checklist_name_from(e80 + "\xC3\xA9").error() == tasks::checklist_error::name_too_long);
	CHECK(tasks::checklist_name_from("Line\none").value() == "Line one");
	CHECK(tasks::checklist_item_from("Zip ties\r\n(100)").value() == "Zip ties  (100)");
	CHECK(tasks::checklist_item_from("\t\r\n").error() == tasks::checklist_error::blank_item);
	CHECK(tasks::checklist_item_from(std::string(200, 'x')).has_value());
	CHECK(tasks::checklist_item_from(std::string(201, 'x')).error() == tasks::checklist_error::item_too_long);
	// 200 two-byte letters are 200 characters; 201 are too many
	std::string e200;
	for(int i = 0; i < 200; ++i)
	{
		e200 += "\xC3\xA9";
	}
	CHECK(tasks::checklist_item_from(e200).has_value());
	CHECK(tasks::checklist_item_from(e200 + "\xC3\xA9").error() == tasks::checklist_error::item_too_long);
}

TEST_CASE("checklist_rules: every line or page break becomes a space", "[checklist_rules]")
{
	CHECK(tasks::checklist_item_from("a\vb\fc").value() == "a b c");
	CHECK(tasks::checklist_item_from("a\xC2\x85"
	                                 "b")
	        .value() == "a b");
	CHECK(tasks::checklist_item_from("a\xE2\x80\xA8"
	                                 "b\xE2\x80\xA9"
	                                 "c")
	        .value() == "a b c");
	CHECK(tasks::checklist_name_from("\xE2\x80\xA8 List \xC2\x85").value() == "List");
	CHECK(tasks::checklist_name_from("\v\f\xE2\x80\xA9").error() == tasks::checklist_error::blank_name);
	// Other characters sharing those lead bytes are kept.
	CHECK(tasks::checklist_item_from("\xE2\x80\x94").value() == "\xE2\x80\x94");
}

TEST_CASE("checklist_rules: a pasted list is one item per non-blank line", "[checklist_rules]")
{
	CHECK(tasks::pasted_items("Zip ties\r\n\n  AA batteries \r2\" omni wheels\n   \n") ==
	      std::vector<std::string>{"Zip ties", "AA batteries", "2\" omni wheels"});
	CHECK(tasks::pasted_items("").empty());
	CHECK(tasks::pasted_items("one") == std::vector<std::string>{"one"});
}

TEST_CASE("checklist_rules: the count, the card's mark and its label", "[checklist_rules]")
{
	CHECK(tasks::checklist_count_text(3, 8) == "3 of 8");
	CHECK(tasks::checklist_card_mark({3, 8}) == "\xE2\x98\x91 3/8");
	CHECK(tasks::checklist_card_mark({0, 0}).empty());
	CHECK(tasks::checklist_card_label({3, 8}) == "Checklist: 3 of 8 done");
	CHECK(tasks::checklist_card_label({0, 0}).empty());
}

TEST_CASE("checklist_rules: every refusal has its sentence", "[checklist_rules]")
{
	using tasks::checklist_error;
	using tasks::checklist_refusal;
	CHECK(checklist_refusal(checklist_error::too_many_items, 3) ==
	      "A checklist can have at most 200 items; this one has room for 3 more.");
	CHECK(checklist_refusal(checklist_error::too_many_items, 1) ==
	      "A checklist can have at most 200 items; this one has room for 1 more.");
	CHECK(checklist_refusal(checklist_error::too_many_items, 0) ==
	      "A checklist can have at most 200 items; this one is full.");
	CHECK(checklist_refusal(checklist_error::stale) == "This checklist changed since it was shown.");
	CHECK(checklist_refusal(checklist_error::stale) == tasks::checklist_stale_sentence);
	CHECK(checklist_refusal(checklist_error::not_found) == "That task no longer exists.");
	CHECK(checklist_refusal(checklist_error::archived) == "This task is archived, so its checklists are read-only.");
	CHECK(checklist_refusal(checklist_error::review_locked) == "A review task has no checklists.");
	CHECK(checklist_refusal(checklist_error::blank_name) == "Enter a name for the checklist.");
	CHECK(checklist_refusal(checklist_error::name_too_long) == "A checklist's name can be at most 80 characters.");
	CHECK(checklist_refusal(checklist_error::blank_item) == "Enter the item's text.");
	CHECK(checklist_refusal(checklist_error::item_too_long) == "An item can be at most 200 characters.");
	CHECK(checklist_refusal(checklist_error::too_many_checklists) == "A task can have at most 20 checklists.");
	CHECK(checklist_refusal(checklist_error::nested_transaction) ==
	      "The checklist could not be saved. Try again in a moment.");
	CHECK(checklist_refusal(checklist_error::failed) == "The checklist could not be saved. Try again in a moment.");
}

TEST_CASE("checklist_rules: a pasted line keeps its own line number", "[checklist_rules]")
{
	const auto lines = tasks::pasted_lines("a\n\nb\r\n   \rc\n\xE2\x80\x8B\nd");
	REQUIRE(lines.size() == 4);
	CHECK(lines[0].text == "a");
	CHECK(lines[0].line == 1);
	CHECK(lines[1].text == "b");
	CHECK(lines[1].line == 3);
	CHECK(lines[2].text == "c");
	CHECK(lines[2].line == 5);
	CHECK(lines[3].text == "d");
	CHECK(lines[3].line == 7);
}

TEST_CASE("checklist_rules: text that draws nothing is blank", "[checklist_rules]")
{
	using tasks::checklist_error;
	// U+200B zero-width space, U+00A0 no-break space, U+3000 ideographic space.
	CHECK(tasks::checklist_item_from("\xE2\x80\x8B").error() == checklist_error::blank_item);
	CHECK(tasks::checklist_item_from("\xC2\xA0").error() == checklist_error::blank_item);
	CHECK(tasks::checklist_item_from("\xE3\x80\x80").error() == checklist_error::blank_item);
	CHECK(tasks::checklist_item_from("\x01\x7F").error() == checklist_error::blank_item);
	CHECK(tasks::checklist_item_from(" \xE2\x80\x8B\xC2\xA0\t\xE3\x80\x80\xEF\xBB\xBF ").error() ==
	      checklist_error::blank_item);
	CHECK(tasks::checklist_name_from("\xE2\x80\x8B\xC2\xA0").error() == checklist_error::blank_name);
	// Drawn text among them is kept as typed.
	CHECK(tasks::checklist_item_from("\xC2\xA0"
	                                 "Bolts")
	        .value() == "\xC2\xA0"
	                    "Bolts");
	// A pasted line of them alone is no line.
	CHECK(tasks::pasted_items("a\n\xE2\x80\x8B\xE3\x80\x80\nb") == std::vector<std::string>{"a", "b"});
}
