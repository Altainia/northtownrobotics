#include <catch2/catch_test_macros.hpp>

#include <string>

#include "mail/config.hpp"
#include "mail/message.hpp"
#include "mail/smtp_transport.hpp"

namespace
{
	mail::config unreachable_config()
	{
		mail::config c;
		// Port 1 on the loopback: nothing listens there, so connect() fails
		// immediately rather than hanging a test for a network timeout.
		c.smtp_host    = "127.0.0.1";
		c.smtp_port    = 1;
		c.from_address = "site@example.org";
		return c;
	}

	mail::message make_message()
	{
		mail::message m;
		m.to      = "team@example.org";
		m.subject = "2 new contact submissions";
		m.body    = "Body.";
		return m;
	}
} // namespace

TEST_CASE("an unreachable server is a TEMPORARY failure, not a permanent one")
{
	// The distinction the whole retry policy rests on. A refused connection
	// means try again in a minute; marking it permanent would abandon a
	// password reset because SMTP restarted.
	mail::smtp_transport transport{unreachable_config()};

	const auto result = transport.send(make_message());

	CHECK_FALSE(result.ok);
	CHECK_FALSE(result.permanent);
	CHECK_FALSE(result.error.empty());
}

TEST_CASE("sending never throws, whatever the network does")
{
	// This runs on the sending thread. An exception escaping here takes that
	// thread down and every queued message with it, including ones that would
	// have gone out fine once the server came back.
	mail::smtp_transport transport{unreachable_config()};

	CHECK_NOTHROW(transport.send(make_message()));
}
