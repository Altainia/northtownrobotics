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

TEST_CASE("the inbox lists submissions newest first", "[contact_db]")
{
	contact_db store{":memory:"};

	contact_submission_entry older;
	older.name        = "Older";
	older.email       = "a@example.com";
	older.subject     = "First";
	older.body        = "one";
	older.received_at = Wt::WDateTime{Wt::WDate{2026, 1, 1}, Wt::WTime{9, 0}};
	const auto older_id = store.record(older);

	contact_submission_entry newer;
	newer.name        = "Newer";
	newer.email       = "b@example.com";
	newer.subject     = "Second";
	newer.body        = "two";
	newer.received_at = Wt::WDateTime{Wt::WDate{2026, 2, 1}, Wt::WTime{9, 0}};
	const auto newer_id = store.record(newer);

	const auto all = store.list_submissions(false);
	REQUIRE(all.size() == 2);
	// Newest first: an inbox opened to answer today's mail should not have to
	// scroll past two years of it.
	CHECK(all[0].id == newer_id);
	CHECK(all[1].id == older_id);
	CHECK(all[0].subject == "Second");
}

TEST_CASE("marking a submission handled takes it out of the unhandled view", "[contact_db]")
{
	contact_db store{":memory:"};

	contact_submission_entry entry;
	entry.name        = "Someone";
	entry.email       = "s@example.com";
	entry.subject     = "Question";
	entry.body        = "text";
	entry.received_at = Wt::WDateTime{Wt::WDate{2026, 3, 1}, Wt::WTime{9, 0}};
	const auto id     = store.record(entry);

	CHECK(store.unhandled_count() == 1);
	CHECK(store.list_submissions(true).size() == 1);

	REQUIRE(store.set_handled(id, true));
	CHECK(store.unhandled_count() == 0);
	CHECK(store.list_submissions(true).empty());
	// Still there — marking handled is not deleting.
	CHECK(store.list_submissions(false).size() == 1);
	CHECK(store.find(id).value().handled);

	// And it goes back, because "handled" is a judgement someone can revise.
	REQUIRE(store.set_handled(id, false));
	CHECK(store.unhandled_count() == 1);
}

TEST_CASE("deleting a submission removes it entirely", "[contact_db]")
{
	contact_db store{":memory:"};

	contact_submission_entry entry;
	entry.name        = "Please Remove Me";
	entry.email       = "r@example.com";
	entry.subject     = "Takedown";
	entry.body        = "remove my message";
	entry.received_at = Wt::WDateTime{Wt::WDate{2026, 4, 1}, Wt::WTime{9, 0}};
	const auto id     = store.record(entry);

	REQUIRE(store.remove_submission(id));
	// A hard delete, for the same reason every other person-identifying record
	// on this site gets one: someone who wrote in asking to be removed should
	// not have their message retained.
	CHECK_FALSE(store.find(id).has_value());
	CHECK(store.submission_count() == 0);

	// A second delete is not an error worth throwing over, but it must report
	// that it did nothing.
	CHECK_FALSE(store.remove_submission(id));
}
