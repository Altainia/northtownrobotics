#include <catch2/catch_test_macros.hpp>

#include <string>

#include "auth/display_name_rules.hpp"

// auth::normalize_display_name, display_name_refusal and display_name_key: what
// a display name is, every path that sets one (My account, Manage, the claim
// page, account creation, --create-admin) asks these.

TEST_CASE("normalizing trims the ends and collapses inner whitespace to one space", "[display-name]")
{
	CHECK(auth::normalize_display_name("  Sam   Lee ") == "Sam Lee");
	CHECK(auth::normalize_display_name("Sam\tLee") == "Sam Lee");
	CHECK(auth::normalize_display_name("Sam\n\nLee") == "Sam Lee");
	CHECK(auth::normalize_display_name("Sam \t\r\n Lee") == "Sam Lee");
	CHECK(auth::normalize_display_name("Sam Lee") == "Sam Lee");
}

TEST_CASE("a space nobody can tell from an ASCII one is normalized as one", "[display-name]")
{
	// U+00A0 NO-BREAK SPACE, U+2003 EM SPACE and U+3000 IDEOGRAPHIC SPACE: left
	// alone, "Sam<NBSP>Lee" would look exactly like "Sam Lee" with another key.
	CHECK(auth::normalize_display_name("Sam" "\xC2\xA0" "Lee") == "Sam Lee");
	CHECK(auth::normalize_display_name("\xE2\x80\x83" "Sam" "\xE3\x80\x80" "Lee" "\xC2\xA0") == "Sam Lee");
}

TEST_CASE("a name made only of whitespace normalizes to the empty name, which is refused", "[display-name]")
{
	CHECK(auth::normalize_display_name("   ").empty());
	CHECK(auth::normalize_display_name("\t" "\xC2\xA0" "\n").empty());
	CHECK(auth::display_name_refusal(auth::normalize_display_name("   ")).has_value());
}

TEST_CASE("an empty name is refused", "[display-name]")
{
	CHECK(auth::display_name_refusal("").has_value());
}

TEST_CASE("a name containing @ is refused", "[display-name]")
{
	CHECK(auth::display_name_refusal("a@b").has_value());
	CHECK(auth::display_name_refusal("@Sam").has_value());
}

TEST_CASE("a name longer than 40 code points is refused, and 40 is not", "[display-name]")
{
	std::string forty;
	for(int i = 0; i < 40; ++i)
	{
		forty += "\xC3\xA9"; // e with an acute accent, two bytes each: the count is code points, not bytes
	}
	CHECK_FALSE(auth::display_name_refusal(forty).has_value());
	CHECK(auth::display_name_refusal(forty + "\xC3\xA9").has_value());
	CHECK_FALSE(auth::display_name_refusal(std::string(40, 'a')).has_value());
	CHECK(auth::display_name_refusal(std::string(41, 'a')).has_value());
}

TEST_CASE("an invisible format character is refused", "[display-name]")
{
	CHECK(auth::display_name_refusal("Sam" "\xE2\x80\x8B" "Lee").has_value()); // ZERO WIDTH SPACE
	CHECK(auth::display_name_refusal("\xE2\x80\x8B").has_value());
	CHECK(auth::display_name_refusal("\xE2\x80\xAE" "evil").has_value()); // RIGHT-TO-LEFT OVERRIDE
	CHECK(auth::display_name_refusal("Sam" "\xC2\xAD" "Lee").has_value()); // SOFT HYPHEN
	CHECK(auth::display_name_refusal("Sam" "\xE2\x81\xA6" "Lee").has_value()); // LEFT-TO-RIGHT ISOLATE
	CHECK(auth::display_name_refusal("Sam" "\xEF\xBB\xBF").has_value()); // BYTE ORDER MARK
	CHECK(auth::display_name_refusal("Sam" "\xE2\x80\x8D" "Lee").has_value()); // ZERO WIDTH JOINER
	CHECK(auth::display_name_refusal("Sam" "\xEF\xBF\xB9").has_value()); // INTERLINEAR ANNOTATION ANCHOR
}

TEST_CASE("a control character is refused", "[display-name]")
{
	CHECK(auth::display_name_refusal("Sam\u0007").has_value()); // BEL
	CHECK(auth::display_name_refusal(std::string{"Sam\0Lee", 7}).has_value());
	CHECK(auth::display_name_refusal("Sam\u007F").has_value());
	CHECK(auth::display_name_refusal("Sam\u0090").has_value()); // a C1 control
}

TEST_CASE("text that is not valid UTF-8 is refused", "[display-name]")
{
	CHECK(auth::display_name_refusal("Sam\xFF").has_value());
	CHECK(auth::display_name_refusal("Sam\xC3").has_value()); // truncated
	CHECK(auth::display_name_refusal("Sam\xC0\xAF").has_value()); // overlong '/'
	CHECK(auth::display_name_refusal("Sam\xED\xA0\x80").has_value()); // a surrogate
}

TEST_CASE("ordinary names are accepted", "[display-name]")
{
	CHECK_FALSE(auth::display_name_refusal("Sam Lee").has_value());
	CHECK_FALSE(auth::display_name_refusal("Zo" "\xC3\xAB" " " "\xC3\x91\xC3\xBA\xC3\xB1" "ez-" "\xC3\x98" "stergaard").has_value());
	CHECK_FALSE(auth::display_name_refusal("(Coach) Rivera").has_value());
	CHECK_FALSE(auth::display_name_refusal("\xE6\x9D\x8E\xE5\xB0\x8F\xE9\xBE\x99").has_value());
}

TEST_CASE("the key folds ASCII letters to lower case and nothing else", "[display-name]")
{
	CHECK(auth::display_name_key("Sam Lee") == auth::display_name_key("sAM lEE"));
	CHECK(auth::display_name_key("Sam Lee") == "sam lee");
	CHECK(auth::display_name_key("Zo" "\xC3\xAB") == "zo" "\xC3\xAB");
	// Not folded: E with an acute accent is not ASCII, so its two cases are two keys.
	CHECK(auth::display_name_key("\xC3\x89" "lan") != auth::display_name_key("\xC3\xA9" "lan"));
}

TEST_CASE("the taken-name sentence never names the other account", "[display-name]")
{
	CHECK(auth::display_name_taken_sentence == "That name is already in use. Choose another.");
}
