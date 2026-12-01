#include <catch2/catch_test_macros.hpp>

#include <Wt/Mail/Client.h>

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

TEST_CASE("encryption_from maps the three recognised names, case-insensitively")
{
	CHECK(mail::encryption_from("starttls") == Wt::Mail::TransportEncryption::StartTLS);
	CHECK(mail::encryption_from("StartTLS") == Wt::Mail::TransportEncryption::StartTLS);
	CHECK(mail::encryption_from("STARTTLS") == Wt::Mail::TransportEncryption::StartTLS);

	CHECK(mail::encryption_from("tls") == Wt::Mail::TransportEncryption::TLS);
	CHECK(mail::encryption_from("TLS") == Wt::Mail::TransportEncryption::TLS);

	CHECK(mail::encryption_from("none") == Wt::Mail::TransportEncryption::None);
	CHECK(mail::encryption_from("None") == Wt::Mail::TransportEncryption::None);
}

TEST_CASE("encryption_from falls back to starttls, never to none, on an unrecognised value")
{
	// The one failure mode that must cost security rather than function: a
	// typo ("STARTTSL", an empty string from some future misconfiguration)
	// must never silently downgrade to an unencrypted connection.
	CHECK(mail::encryption_from("") == Wt::Mail::TransportEncryption::StartTLS);
	CHECK(mail::encryption_from("ssl") == Wt::Mail::TransportEncryption::StartTLS);
	CHECK(mail::encryption_from("STARTTSL") == Wt::Mail::TransportEncryption::StartTLS);
}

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

TEST_CASE("a recipient or subject with a line break is refused PERMANENTLY, before any connection")
{
	// The last line of defence against SMTP command injection: Wt::Mail
	// writes the recipient into "RCPT TO:<...>\r\n" and the To header, and
	// the subject into its header, escaping nothing. A queued row written
	// before addresses were checked, or a future caller that forgets to
	// check, must never reach the server. Permanent, because no retry will
	// ever make the message safe to send.
	//
	// The unreachable server is the proof that the refusal comes first: a
	// message that got as far as connecting would fail TEMPORARILY.
	mail::smtp_transport transport{unreachable_config()};

	for(const std::string to: {"x@y>\r\nRCPT TO:<victim@example.org", "x@y\nDATA", "x@y\r"})
	{
		auto m = make_message();
		m.to   = to;

		const auto result = transport.send(m);

		CHECK_FALSE(result.ok);
		CHECK(result.permanent);
	}

	auto m    = make_message();
	m.subject = "Hello\r\nBcc: victim@example.org";

	const auto result = transport.send(m);

	CHECK_FALSE(result.ok);
	CHECK(result.permanent);
}

TEST_CASE("sending never throws, whatever the network does")
{
	// This runs on the sending thread. An exception escaping here takes that
	// thread down and every queued message with it, including ones that would
	// have gone out fine once the server came back.
	mail::smtp_transport transport{unreachable_config()};

	CHECK_NOTHROW(transport.send(make_message()));
}
