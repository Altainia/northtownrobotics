#include <catch2/catch_test_macros.hpp>

#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

#include <filesystem>
#include <string>

#include <unistd.h>

#include "held_write.hpp"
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

// mark_sent, mark_attempt_failed, mark_permanently_failed and
// set_digest_watermark each find a row and then write it. Under a deferred
// BEGIN, with another connection writing (a Wt session enqueuing a reset mail,
// say), the write got SQLITE_BUSY at once (tests/held_write.hpp). A mark_sent
// that threw after the SMTP send had succeeded left the row pending, and the
// next tick sent the mail again. They take the write lock first.
TEST_CASE("the outbox's find-then-writes wait for another connection's write")
{
	// Each on a database of its own, so one write's failure cannot leave
	// state behind for the next.
	const auto fresh = [](const std::string& stem) {
		const auto path =
		  (std::filesystem::temp_directory_path() / (stem + "-" + std::to_string(::getpid()) + ".sqlite3")).string();
		std::filesystem::remove(path);
		return path;
	};

	SECTION("mark_sent")
	{
		const auto  path = fresh("ntr-test-mail-held-sent");
		mail::queue q{path};
		const auto  id      = q.enqueue(make_message("a@example.org", "Sent"));
		const auto  outcome = run_under_held_write(path, [&] { q.mark_sent(id); });
		INFO(outcome.what);
		CHECK_FALSE(outcome.threw);
		CHECK(q.pending(10).empty());
		std::filesystem::remove(path);
	}
	SECTION("mark_attempt_failed")
	{
		const auto  path = fresh("ntr-test-mail-held-attempt");
		mail::queue q{path};
		const auto  id      = q.enqueue(make_message("b@example.org", "Retried"));
		const auto  outcome = run_under_held_write(path, [&] { q.mark_attempt_failed(id, "timed out"); });
		INFO(outcome.what);
		CHECK_FALSE(outcome.threw);
		const auto pending = q.pending(10);
		REQUIRE(pending.size() == 1);
		CHECK(pending.front().attempts == 1);
		std::filesystem::remove(path);
	}
	SECTION("mark_permanently_failed")
	{
		const auto  path = fresh("ntr-test-mail-held-abandon");
		mail::queue q{path};
		const auto  id      = q.enqueue(make_message("c@example.org", "Abandoned"));
		const auto  outcome = run_under_held_write(path, [&] { q.mark_permanently_failed(id, "550"); });
		INFO(outcome.what);
		CHECK_FALSE(outcome.threw);
		REQUIRE(q.failures().size() == 1);
		CHECK(q.failures().front().id == id);
		std::filesystem::remove(path);
	}
	SECTION("set_digest_watermark, first and again")
	{
		const auto  path = fresh("ntr-test-mail-held-watermark");
		mail::queue q{path};
		const auto  first  = Wt::WDateTime{Wt::WDate{2026, 11, 27}, Wt::WTime{7, 0}};
		const auto  second = Wt::WDateTime{Wt::WDate{2026, 11, 28}, Wt::WTime{7, 0}};
		const auto  insert = run_under_held_write(path, [&] { q.set_digest_watermark("team@example.org", first); });
		INFO("insert: " << insert.what);
		CHECK_FALSE(insert.threw);
		const auto update = run_under_held_write(path, [&] { q.set_digest_watermark("team@example.org", second); });
		INFO("update: " << update.what);
		CHECK_FALSE(update.threw);
		CHECK(q.digest_watermark("team@example.org") == second);
		std::filesystem::remove(path);
	}
}

namespace
{
	std::string fresh_db(const std::string& stem)
	{
		const auto path =
		  (std::filesystem::temp_directory_path() / (stem + "-" + std::to_string(::getpid()) + ".sqlite3")).string();
		std::filesystem::remove(path);
		return path;
	}

	// An injected failure on the watermark half: every update of a watermark
	// row aborts, as a lock wait past busy_timeout would.
	void set_watermark_updates_refused(const std::string& path, bool refused)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{session};
		session.execute(refused ? "create trigger refuse_watermark before update on email_digest_watermark "
		                          "begin select raise(abort, 'injected watermark failure'); end"
		                        : "drop trigger refuse_watermark");
		t.commit();
	}
} // namespace

TEST_CASE("enqueue_digest queues the message and moves the watermark together")
{
	const auto  path = fresh_db("ntr-test-mail-digest-both");
	mail::queue q{path};
	const auto  when = Wt::WDateTime{Wt::WDate{2026, 11, 28}, Wt::WTime{7, 0}};

	const auto outcome = run_under_held_write(
	  path, [&] { q.enqueue_digest(make_message("a@example.org", "Digest"), "task:a@example.org", when); });
	INFO(outcome.what);
	CHECK_FALSE(outcome.threw);

	mail::queue check{path};
	REQUIRE(check.pending(10).size() == 1);
	CHECK(check.pending(10).front().msg.subject == "Digest");
	CHECK(check.digest_watermark("task:a@example.org") == when);
	std::filesystem::remove(path);
}

TEST_CASE("an enqueue_digest whose watermark fails leaves neither half, now or at the next write")
{
	const auto  path = fresh_db("ntr-test-mail-digest-neither");
	mail::queue q{path};
	const auto  before = Wt::WDateTime{Wt::WDate{2026, 11, 27}, Wt::WTime{7, 0}};
	const auto  after  = Wt::WDateTime{Wt::WDate{2026, 11, 28}, Wt::WTime{7, 0}};
	q.set_digest_watermark("team@example.org", before);
	(void)q.digest_watermark("team@example.org"); // the row is now in q's session

	set_watermark_updates_refused(path, true);
	CHECK_THROWS(q.enqueue_digest(make_message("team@example.org", "Digest"), "team@example.org", after));
	set_watermark_updates_refused(path, false);

	// The same session's next transaction must not write the refused value
	// back on its own: Wt::Dbo keeps a rolled-back modification queued.
	CHECK(q.pending(10).empty());
	q.enqueue(make_message("someone@example.org", "Unrelated"));

	mail::queue check{path};
	CHECK(check.pending(10).size() == 1);
	CHECK(check.digest_watermark("team@example.org") == before);
	CHECK(q.digest_watermark("team@example.org") == before);
	std::filesystem::remove(path);
}

namespace
{
	// An injected failure on the outbox row: every update and delete of one
	// aborts, as a lock wait past busy_timeout would.
	void set_outbox_writes_refused(const std::string& path, bool refused)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{session};
		if(refused)
		{
			session.execute("create trigger refuse_outbox_update before update on email_message "
			                "begin select raise(abort, 'injected outbox failure'); end");
			session.execute("create trigger refuse_outbox_delete before delete on email_message "
			                "begin select raise(abort, 'injected outbox failure'); end");
		}
		else
		{
			session.execute("drop trigger refuse_outbox_update");
			session.execute("drop trigger refuse_outbox_delete");
		}
		t.commit();
	}
} // namespace

// Wt::Dbo's rollback leaves a modified or removed row queued for the
// session's next flush, so a failed mark_* that was caught would be written
// by the next, unrelated write on the same long-lived queue.
TEST_CASE("a failed mark_* is not written later by the same queue's next write")
{
	const auto path = fresh_db("ntr-test-mail-mark-rollback");

	SECTION("mark_attempt_failed")
	{
		mail::queue q{path};
		const auto  id = q.enqueue(make_message("a@example.org", "Retried"));
		set_outbox_writes_refused(path, true);
		CHECK_THROWS(q.mark_attempt_failed(id, "timed out"));
		set_outbox_writes_refused(path, false);
		q.enqueue(make_message("someone@example.org", "Unrelated"));

		mail::queue check{path};
		const auto  pending = check.pending(10);
		REQUIRE(pending.size() == 2);
		CHECK(pending.front().attempts == 0);
		CHECK(pending.front().last_error.empty());
	}
	SECTION("mark_permanently_failed")
	{
		mail::queue q{path};
		const auto  id = q.enqueue(make_message("b@example.org", "Abandoned"));
		set_outbox_writes_refused(path, true);
		CHECK_THROWS(q.mark_permanently_failed(id, "550"));
		set_outbox_writes_refused(path, false);
		q.enqueue(make_message("someone@example.org", "Unrelated"));

		mail::queue check{path};
		CHECK(check.failures().empty());
		const auto pending = check.pending(10);
		REQUIRE(pending.size() == 2);
		CHECK(pending.front().msg.body == "Body text.");
	}
	SECTION("mark_sent")
	{
		mail::queue q{path};
		const auto  id = q.enqueue(make_message("c@example.org", "Sent"));
		set_outbox_writes_refused(path, true);
		CHECK_THROWS(q.mark_sent(id));
		set_outbox_writes_refused(path, false);
		q.enqueue(make_message("someone@example.org", "Unrelated"));

		// Still pending, as the failed mark_sent left it: the outbox's
		// at-least-once, not a delete some later write made on its behalf.
		mail::queue check{path};
		const auto  pending = check.pending(10);
		REQUIRE(pending.size() == 2);
		CHECK(pending.front().id == id);
	}
	std::filesystem::remove(path);
}
