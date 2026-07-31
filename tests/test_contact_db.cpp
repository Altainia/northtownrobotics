#include <Wt/WDateTime.h>

#include <catch2/catch_test_macros.hpp>

#include "contact/contact_db.hpp"

TEST_CASE("a submission round-trips")
{
	contact_db db{":memory:"};
	REQUIRE(db.submission_count() == 0);

	contact_submission_entry entry;
	entry.name        = "A. Parent";
	entry.email       = "parent@example.com";
	entry.subject     = "Joining the team";
	entry.body        = "How does my student join?";
	entry.received_at = Wt::WDateTime::currentDateTime();
	entry.source_ip   = "203.0.113.10";

	REQUIRE(db.record(entry) > 0);
	REQUIRE(db.submission_count() == 1);
}

TEST_CASE("submission text is stored verbatim, never interpreted")
{
	// Contact input is the only untrusted content in the system. It must reach
	// the database exactly as typed, so escaping is decided at render time
	// rather than guessed at write time.
	contact_db db{":memory:"};

	contact_submission_entry entry;
	entry.name        = "<script>alert('x')</script>";
	entry.email       = "attacker@example.com";
	entry.body        = "**not markdown** <img src=x onerror=alert(1)>";
	entry.received_at = Wt::WDateTime::currentDateTime();

	const auto id = db.record(entry);
	REQUIRE(id > 0);

	const auto stored = db.find(id);
	REQUIRE(stored.has_value());
	REQUIRE(stored->name == "<script>alert('x')</script>");
	REQUIRE(stored->body == "**not markdown** <img src=x onerror=alert(1)>");
}

TEST_CASE("submissions start unhandled")
{
	contact_db db{":memory:"};

	contact_submission_entry entry;
	entry.name        = "A. Parent";
	entry.email       = "parent@example.com";
	entry.body        = "Hello";
	entry.received_at = Wt::WDateTime::currentDateTime();

	const auto stored = db.find(db.record(entry));
	REQUIRE(stored.has_value());
	REQUIRE_FALSE(stored->handled);
}
