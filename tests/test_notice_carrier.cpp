#include <catch2/catch_test_macros.hpp>

#include "admin/notice_carrier.hpp"

// What an admin page without JavaScript leaves for the list it goes back to
// (the people editor's Add). northtown_app takes it at the top of every
// handle_path and forgets it when a sign-in ends, so it is said by the next
// screen or by none: a notice left by one account never reaches another
// signing in on the same tab.

TEST_CASE("a carried notice is taken once", "[notice_carrier]")
{
	admin::notice_carrier carrier;
	CHECK_FALSE(carrier.take().has_value());

	carrier.leave("Added Jane Doe.", "staff-publish-3");
	const auto first = carrier.take();
	REQUIRE(first.has_value());
	CHECK(first->text == "Added Jane Doe.");
	CHECK(first->focus_id == "staff-publish-3");
	CHECK_FALSE(carrier.take().has_value());
}

TEST_CASE("a forgotten notice is never said", "[notice_carrier]")
{
	admin::notice_carrier carrier;
	carrier.leave("Added Jane Doe.", "staff-publish-3");
	carrier.forget();
	CHECK_FALSE(carrier.take().has_value());
}

TEST_CASE("an empty notice is no notice", "[notice_carrier]")
{
	admin::notice_carrier carrier;
	carrier.leave("", "staff-publish-3");
	CHECK_FALSE(carrier.take().has_value());
}

TEST_CASE("a carried notice keeps the note the screen says in place beside it", "[notice_carrier]")
{
	admin::notice_carrier carrier;
	carrier.leave("Saved.", "people-staff-heading", "Their previous photo was kept because a draft uses it: X.");
	const auto taken = carrier.take();
	REQUIRE(taken.has_value());
	CHECK(taken->text == "Saved.");
	CHECK(taken->note == "Their previous photo was kept because a draft uses it: X.");

	carrier.leave("Added Jane Doe.", "staff-publish-3");
	CHECK(carrier.take()->note.empty());
}
