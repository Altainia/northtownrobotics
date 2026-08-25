#include <catch2/catch_test_macros.hpp>

#include <iostream>
#include <sstream>
#include <string>

#include "mail/config.hpp"
#include "mail/mail_service.hpp"

TEST_CASE("an unconfigured service does not start, and says so rather than throwing")
{
	// The state today's deployment and every development machine are in. It
	// must be uneventful: no thread, no error, nothing for a caller to guard.
	//
	// db_path deliberately points at a directory that does not exist, rather
	// than ":memory:" — a path any real database open would fail loudly on.
	// That makes this a behavioural check, not just a check of the running()
	// flag: if the unconfigured guard at the top of tick_now() were ever
	// removed, tick_now() would try to open this path.
	mail::config cfg; // no smtp_host
	mail::service service{cfg, "/nonexistent-directory-for-mail-test/mail.db", "https://northtownrobotics.com"};

	CHECK_NOTHROW(service.start());
	CHECK_FALSE(service.running());

	// tick_now() catches every std::exception itself, so a missing guard
	// would not surface here as a thrown exception — it would surface as an
	// attempt to open db_path, which fails and gets logged to stderr and
	// swallowed. CHECK_NOTHROW alone cannot tell "the guard ran" apart from
	// "the guard was skipped, the open failed, and the failure was caught",
	// so capture stderr around the call and require it stayed silent — that
	// is the one difference the guard's removal would actually produce.
	std::ostringstream captured;
	auto* const         old_buf = std::cerr.rdbuf(captured.rdbuf());
	CHECK_NOTHROW(service.tick_now());
	std::cerr.rdbuf(old_buf);
	CHECK(captured.str().empty());

	CHECK_FALSE(service.running());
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
