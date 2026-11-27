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

// Fix round 1: a letter is a whole grapheme cluster in every script the
// table accepts -- vowel signs, viramas and Hangul jamo stay with their base.

TEST_CASE("an Indic vowel sign stays with its consonant", "[initials]")
{
	// किरण शर्मा: क + ि (vowel sign I), then श.
	CHECK(ui::initials_of("\xE0\xA4\x95\xE0\xA4\xBF\xE0\xA4\xB0\xE0\xA4\xA3 "
	                      "\xE0\xA4\xB6\xE0\xA4\xB0\xE0\xA5\x8D\xE0\xA4\xAE\xE0\xA4\xBE") ==
	      "\xE0\xA4\x95\xE0\xA4\xBF\xE0\xA4\xB6");
}

TEST_CASE("an Indic conjunct is kept whole", "[initials]")
{
	// श्री: श + ् (virama) + र + ी -- one conjunct, kept whole.
	CHECK(ui::initials_of("\xE0\xA4\xB6\xE0\xA5\x8D\xE0\xA4\xB0\xE0\xA5\x80") ==
	      "\xE0\xA4\xB6\xE0\xA5\x8D\xE0\xA4\xB0\xE0\xA5\x80");
}

TEST_CASE("a Thai vowel mark stays with its consonant", "[initials]")
{
	// กิตติ: ก + ิ (sara i), then more of the same word.
	CHECK(ui::initials_of("\xE0\xB8\x81\xE0\xB8\xB4\xE0\xB8\x95\xE0\xB8\x95\xE0\xB8\xB4") ==
	      "\xE0\xB8\x81\xE0\xB8\xB4");
}

TEST_CASE("decomposed Hangul keeps its whole syllable", "[initials]")
{
	// 한 김 as conjoining jamo: L V T, then L V T.
	CHECK(ui::initials_of("\xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB \xE1\x84\x80\xE1\x85\xB5\xE1\x86\xB7") ==
	      "\xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB\xE1\x84\x80\xE1\x85\xB5\xE1\x86\xB7");
	// A precomposed LV syllable followed by a trailing jamo: one cluster.
	CHECK(ui::initials_of("\xEA\xB0\x80\xE1\x86\xA8") == "\xEA\xB0\x80\xE1\x86\xA8");
}

TEST_CASE("a decomposed Latin accent stays with its letter", "[initials]")
{
	// "A" + U+030A RING ABOVE, then "sa Berg".
	CHECK(ui::initials_of("A\xCC\x8Asa Berg") == "A\xCC\x8A" "B");
}

TEST_CASE("flags and emoji sequences are skipped whole, never split", "[initials]")
{
	// A regional-indicator pair (a flag), then a name.
	CHECK(ui::initials_of("\xF0\x9F\x87\xBA\xF0\x9F\x87\xB8 Sam") == "S");
	// A ZWJ sequence whose last part is followed by a letter in the same word.
	CHECK(ui::initials_of("\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB Ann") == "A");
}
