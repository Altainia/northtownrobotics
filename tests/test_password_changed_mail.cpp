#include <catch2/catch_test_macros.hpp>

#include <string>

#include "mail/password_changed_mail.hpp"

TEST_CASE("compose_password_changed says when and what to do, and carries no secret")
{
	const auto m = mail::compose_password_changed("ada@example.org", "Nov 28, 2:05 pm",
	                                              "https://northtownrobotics.com");

	CHECK(m.to == "ada@example.org");
	CHECK(m.kind == mail::message_kind::immediate);
	CHECK(m.subject == "Your Northtown Robotics password was changed");
	CHECK(m.body.find("Nov 28, 2:05 pm") != std::string::npos);
	CHECK(m.body.find("https://northtownrobotics.com/members") != std::string::npos);
	CHECK(m.body.find("Forgot your password?") != std::string::npos);
	CHECK(m.body.find("claim/") == std::string::npos);
}
