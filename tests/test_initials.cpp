#include <catch2/catch_test_macros.hpp>

#include "widgets/initials.hpp"

// ui::initials_of: the letters in a person's badge on the board and on My
// account. Display names are typed by whoever provisioned the account, so
// these are the shapes a real roster turns up.

TEST_CASE("a plain name gives the first letter of each of its first two words", "[initials]")
{
	CHECK(ui::initials_of("Ava Quill") == "AQ");
	CHECK(ui::initials_of("dev pell") == "DP");
	CHECK(ui::initials_of("  Ben   Tarrow  Junior ") == "BT");
	CHECK(ui::initials_of("Zoë Ñúñez-Østergaard Abernathy") == "ZÑ");
}

TEST_CASE("one word gives one letter", "[initials]")
{
	CHECK(ui::initials_of("Jun") == "J");
}

TEST_CASE("a leading parenthesis is never drawn, and a bracketed aside is not the name", "[initials]")
{
	CHECK(ui::initials_of("(Coach) Rivera") == "R");
	CHECK(ui::initials_of("[TA] Kim Lee") == "KL");
	CHECK(ui::initials_of("'Kai' Moss") == "KM");
	// The aside is all there is: its letters, rather than nothing.
	CHECK(ui::initials_of("(Coach)") == "C");
}

TEST_CASE("a title with a dot gives its letter, never the dot", "[initials]")
{
	CHECK(ui::initials_of("Dr. Sam Okafor") == "DS");
	CHECK(ui::initials_of(".Sam") == "S");
}

TEST_CASE("a combining accent stays with its letter", "[initials]")
{
	// "e" + U+0301 COMBINING ACUTE ACCENT, then "mile Zola".
	CHECK(ui::initials_of("e\xCC\x81mile Zola") == "E\xCC\x81Z");
	// Two marks on one letter: "a" + U+0308 + U+0301.
	CHECK(ui::initials_of("a\xCC\x88\xCC\x81 b") == "A\xCC\x88\xCC\x81" "B");
}

TEST_CASE("an emoji-only name gives nothing, and no emoji is ever split", "[initials]")
{
	// U+1F44B WAVING HAND.
	CHECK(ui::initials_of("\xF0\x9F\x91\x8B").empty());
	// A family: man ZWJ woman ZWJ girl.
	CHECK(ui::initials_of("\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7").empty());
	// A thumbs-up with a skin-tone modifier, then a name.
	CHECK(ui::initials_of("\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD Sam") == "S");
}

TEST_CASE("whitespace only gives nothing", "[initials]")
{
	CHECK(ui::initials_of("   \t ").empty());
}

TEST_CASE("an empty name gives nothing", "[initials]")
{
	CHECK(ui::initials_of("").empty());
}

TEST_CASE("malformed UTF-8 is skipped, never copied into the badge", "[initials]")
{
	CHECK(ui::initials_of("\xFF\xFE Ann") == "A");
	CHECK(ui::initials_of("\xC3").empty());
}
