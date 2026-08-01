#include <catch2/catch_test_macros.hpp>

#include <string>

#include "auth/password_rules.hpp"

TEST_CASE("a password shorter than the floor is rejected")
{
	CHECK(auth::check_password("short7c", "alice") == auth::password_problem::too_short);
	CHECK(auth::check_password("", "alice") == auth::password_problem::too_short);
}

TEST_CASE("a password exactly at the floor is accepted")
{
	// Boundary: 8 characters is the NIST minimum and must pass, not fail.
	const std::string exactly_eight = "hj3knw2q";
	REQUIRE(exactly_eight.size() == auth::min_password_length);
	CHECK(auth::check_password(exactly_eight, "alice") == auth::password_problem::none);
}

TEST_CASE("a common password is rejected however it is capitalised")
{
	CHECK(auth::check_password("password", "alice") == auth::password_problem::too_common);
	CHECK(auth::check_password("PASSWORD", "alice") == auth::password_problem::too_common);
	CHECK(auth::check_password("Password", "alice") == auth::password_problem::too_common);
	CHECK(auth::check_password("12345678", "alice") == auth::password_problem::too_common);
	CHECK(auth::check_password("qwertyui", "alice") == auth::password_problem::too_common);
}

TEST_CASE("a password containing the username is rejected regardless of case")
{
	CHECK(auth::check_password("alice-and-bob", "alice") == auth::password_problem::contains_username);
	CHECK(auth::check_password("xxALICExx-99", "alice") == auth::password_problem::contains_username);
	CHECK(auth::check_password("my-Alice-key", "ALICE") == auth::password_problem::contains_username);
}

TEST_CASE("there are no composition rules")
{
	// NIST SP 800-63B: composition rules produce weaker passwords, not
	// stronger ones. A long all-lowercase passphrase must pass. If someone
	// "improves" this by demanding a digit or a symbol, this test is what
	// tells them the omission was deliberate.
	CHECK(auth::check_password("correct horse battery staple", "alice") == auth::password_problem::none);
	CHECK(auth::check_password("thequickbrownfoxjumps", "alice") == auth::password_problem::none);
}

TEST_CASE("an empty username does not reject every password")
{
	// A guard against the substring check degenerating: every string contains
	// the empty string, so an unguarded find("") would reject everything.
	CHECK(auth::check_password("a-fine-passphrase", "") == auth::password_problem::none);
}

TEST_CASE("every problem has a non-empty message except none")
{
	CHECK(auth::password_message(auth::password_problem::none).empty());

	for(const auto p: {auth::password_problem::too_short,
	                   auth::password_problem::too_common,
	                   auth::password_problem::contains_username})
	{
		CHECK_FALSE(auth::password_message(p).empty());
	}
}
