#include <catch2/catch_test_macros.hpp>

#include <string>

#include "mail/reset_mail.hpp"

TEST_CASE("a reset mail carries a working link and nothing else identifying")
{
	const auto m = mail::compose_password_reset("ada@example.org", "deadbeef",
	                                            "https://northtownrobotics.com");

	CHECK(m.to == "ada@example.org");
	CHECK(m.kind == mail::message_kind::immediate);
	CHECK(m.body.find("https://northtownrobotics.com/claim/deadbeef") != std::string::npos);
}

TEST_CASE("a reset mail never names the account it is for")
{
	// The recipient knows which account is theirs. Naming the username in the
	// mail hands it to anyone who reads over their shoulder, or to whoever
	// receives a forwarded copy — and a username is half of a credential.
	const auto m = mail::compose_password_reset("ada@example.org", "deadbeef",
	                                            "https://northtownrobotics.com");

	CHECK(m.subject.find("ada") == std::string::npos);
	// The address IS the To: header, unavoidably — but it must not be
	// repeated into the body, where a forwarded copy would carry it further.
	CHECK(m.body.find("ada@example.org") == std::string::npos);
}

TEST_CASE("a reset mail says what to do if you did not ask for it")
{
	// Somebody who receives one they did not request needs to know that
	// ignoring it is safe and sufficient — otherwise the honest response to
	// an unexpected reset mail is alarm.
	const auto m = mail::compose_password_reset("ada@example.org", "deadbeef",
	                                            "https://northtownrobotics.com");

	CHECK(m.body.find("did not") != std::string::npos);
	CHECK(m.body.find("ignore") != std::string::npos);
}

TEST_CASE("a reset mail says how long the link lasts")
{
	// A link that silently stops working is a support request. auth's
	// claim_lifetime_days is 7.
	const auto m = mail::compose_password_reset("ada@example.org", "deadbeef",
	                                            "https://northtownrobotics.com");

	CHECK(m.body.find("7 days") != std::string::npos);
}

TEST_CASE("the link is built from the site url it was given, not a hardcoded host")
{
	// A hardcoded host is a link that works in production and silently points
	// at the wrong place everywhere else.
	const auto m = mail::compose_password_reset("ada@example.org", "tok",
	                                            "https://staging.example.org");

	CHECK(m.body.find("https://staging.example.org/claim/tok") != std::string::npos);
	CHECK(m.body.find("northtownrobotics.com") == std::string::npos);
}
