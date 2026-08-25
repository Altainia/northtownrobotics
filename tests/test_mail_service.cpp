#include <catch2/catch_test_macros.hpp>

#include <string>

#include "mail/config.hpp"
#include "mail/mail_service.hpp"

TEST_CASE("an unconfigured service does not start, and says so rather than throwing")
{
	// The state today's deployment and every development machine are in. It
	// must be uneventful: no thread, no error, nothing for a caller to guard.
	mail::config cfg; // no smtp_host
	mail::service service{cfg, ":memory:", "https://northtownrobotics.com"};

	CHECK_NOTHROW(service.start());
	CHECK_FALSE(service.running());
	CHECK_NOTHROW(service.tick_now());
	CHECK_NOTHROW(service.stop());
}

TEST_CASE("a configured service starts and stops cleanly")
{
	mail::config cfg;
	cfg.smtp_host         = "127.0.0.1";
	cfg.smtp_port         = 1; // nothing listens; the tick must not hang
	cfg.from_address      = "site@example.org";
	cfg.contact_notify_to = "team@example.org";

	mail::service service{cfg, ":memory:", "https://northtownrobotics.com"};

	service.start();
	CHECK(service.running());

	service.stop();
	CHECK_FALSE(service.running());

	// Stopping twice is not an error: main() may stop a service that already
	// stopped itself, and a crash on shutdown is the worst time to have one.
	CHECK_NOTHROW(service.stop());
}
