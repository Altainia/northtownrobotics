#include <catch2/catch_test_macros.hpp>

#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

#include <string>

#include "mail/mail_queue.hpp"

namespace
{
	mail::message make_message(const std::string& to, const std::string& subject)
	{
		mail::message m;
		m.to      = to;
		m.subject = subject;
		m.body    = "Body text.";
		m.kind    = mail::message_kind::digest;
		return m;
	}
} // namespace

TEST_CASE("a fresh mail database is stamped at the email domain's version")
{
	mail::queue q{":memory:"};
	CHECK(q.schema_version() == 1);
}

TEST_CASE("an enqueued message comes back as pending, intact")
{
	mail::queue q{":memory:"};
	const auto  id = q.enqueue(make_message("team@example.org", "3 new messages"));
	REQUIRE(id > 0);

	const auto pending = q.pending(10);
	REQUIRE(pending.size() == 1);
	CHECK(pending.front().id == id);
	CHECK(pending.front().msg.to == "team@example.org");
	CHECK(pending.front().msg.subject == "3 new messages");
	CHECK(pending.front().msg.body == "Body text.");
	CHECK(pending.front().msg.kind == mail::message_kind::digest);
	CHECK(pending.front().attempts == 0);
}

TEST_CASE("a sent message is deleted, not retained")
{
	// A queued message can carry a live account-takeover link (Part C), so it
	// exists in the database only as long as delivery takes.
	mail::queue q{":memory:"};
	const auto  id = q.enqueue(make_message("team@example.org", "Subject"));

	q.mark_sent(id);

	CHECK(q.pending(10).empty());
	CHECK(q.failures().empty());
}

TEST_CASE("a failed attempt stays pending, with its attempt counted")
{
	mail::queue q{":memory:"};
	const auto  id = q.enqueue(make_message("team@example.org", "Subject"));

	q.mark_attempt_failed(id, "connection refused");

	const auto pending = q.pending(10);
	REQUIRE(pending.size() == 1);
	CHECK(pending.front().attempts == 1);
	CHECK(pending.front().last_error == "connection refused");
	// Still carries its body: this one will be tried again.
	CHECK(pending.front().msg.body == "Body text.");
}

TEST_CASE("a permanently failed message keeps its envelope and LOSES its body")
{
	// The redaction that lets /admin show what did not go out without
	// retaining the link it would have carried.
	mail::queue q{":memory:"};
	const auto  id = q.enqueue(make_message("team@example.org", "3 new messages"));

	q.mark_permanently_failed(id, "550 mailbox unavailable");

	CHECK(q.pending(10).empty());

	const auto failures = q.failures();
	REQUIRE(failures.size() == 1);
	CHECK(failures.front().failed);
	CHECK(failures.front().msg.to == "team@example.org");
	CHECK(failures.front().msg.subject == "3 new messages");
	CHECK(failures.front().last_error == "550 mailbox unavailable");
	CHECK(failures.front().msg.body.empty());
}

TEST_CASE("a recipient with no digest watermark reads as nullopt, not as the epoch")
{
	// nullopt and "1970" are different answers: the first means "never sent",
	// which is what a brand-new recipient is, and coercing it to a timestamp
	// would make their first digest cover all of recorded history.
	mail::queue q{":memory:"};
	CHECK_FALSE(q.digest_watermark("team@example.org").has_value());
}

TEST_CASE("a digest watermark round-trips and advances")
{
	mail::queue q{":memory:"};

	const Wt::WDateTime first{Wt::WDate{2026, 3, 1}, Wt::WTime{7, 30}};
	q.set_digest_watermark("team@example.org", first);
	REQUIRE(q.digest_watermark("team@example.org").has_value());
	CHECK(*q.digest_watermark("team@example.org") == first);

	const Wt::WDateTime second{Wt::WDate{2026, 3, 2}, Wt::WTime{7, 30}};
	q.set_digest_watermark("team@example.org", second);
	CHECK(*q.digest_watermark("team@example.org") == second);

	// Per recipient, not global.
	CHECK_FALSE(q.digest_watermark("someone-else@example.org").has_value());
}
