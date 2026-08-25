#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "mail/mail_queue.hpp"
#include "mail/sender.hpp"
#include "mail/transport.hpp"

namespace
{
	// A transport that records what it was asked to send and answers however
	// the test needs. This is the whole reason transport is an interface: the
	// retry, abandon and redaction paths are the ones most worth testing and
	// the least reachable through a real SMTP server.
	class fake_transport: public mail::transport
	{
	public:
		mail::send_result next{true, false, ""};

		mail::send_result send(const mail::message& m) override
		{
			sent.push_back(m);
			return next;
		}

		std::vector<mail::message> sent;
	};

	mail::message make_message()
	{
		mail::message m;
		m.to      = "team@example.org";
		m.subject = "3 new messages";
		m.body    = "Body text.";
		m.kind    = mail::message_kind::digest;
		return m;
	}
} // namespace

TEST_CASE("a successful send hands the message to the transport and clears the row")
{
	mail::queue    q{":memory:"};
	fake_transport t;
	mail::sender   s{q, t};

	q.enqueue(make_message());

	const auto report = s.drain_once();

	CHECK(report.sent == 1);
	REQUIRE(t.sent.size() == 1);
	CHECK(t.sent.front().to == "team@example.org");
	CHECK(t.sent.front().subject == "3 new messages");
	CHECK(q.pending(10).empty());
}

TEST_CASE("a temporary failure leaves the message pending for another pass")
{
	// SMTP being down for a minute must not lose a password reset. The row
	// stays, with its body, and the next drain tries again.
	mail::queue    q{":memory:"};
	fake_transport t;
	t.next = mail::send_result{false, false, "connection refused"};
	mail::sender s{q, t};

	q.enqueue(make_message());

	const auto report = s.drain_once();

	CHECK(report.sent == 0);
	CHECK(report.retried == 1);
	CHECK(report.abandoned == 0);

	const auto pending = q.pending(10);
	REQUIRE(pending.size() == 1);
	CHECK(pending.front().attempts == 1);
	CHECK(pending.front().msg.body == "Body text.");
}

TEST_CASE("a permanent failure abandons the message at once, without burning retries")
{
	// A rejected address will be rejected again. Retrying it four more times
	// delays every other message in the queue behind it for nothing.
	mail::queue    q{":memory:"};
	fake_transport t;
	t.next = mail::send_result{false, true, "550 mailbox unavailable"};
	mail::sender s{q, t};

	q.enqueue(make_message());

	const auto report = s.drain_once();

	CHECK(report.abandoned == 1);
	CHECK(q.pending(10).empty());

	const auto failures = q.failures();
	REQUIRE(failures.size() == 1);
	CHECK(failures.front().last_error == "550 mailbox unavailable");
	// Redacted by the queue — asserted here too, because this is the path
	// that actually reaches it in production.
	CHECK(failures.front().msg.body.empty());
}

TEST_CASE("a message is abandoned after max_attempts temporary failures")
{
	mail::queue    q{":memory:"};
	fake_transport t;
	t.next = mail::send_result{false, false, "connection refused"};
	mail::sender s{q, t, /*max_attempts=*/3};

	q.enqueue(make_message());

	CHECK(s.drain_once().retried == 1);
	CHECK(s.drain_once().retried == 1);
	// The third failure reaches the cap and abandons rather than retrying
	// forever: a queue that never gives up is a queue that never drains.
	const auto third = s.drain_once();
	CHECK(third.retried == 0);
	CHECK(third.abandoned == 1);

	CHECK(q.pending(10).empty());
	REQUIRE(q.failures().size() == 1);
	CHECK(q.failures().front().msg.body.empty());
}

TEST_CASE("a should_stop predicate that goes true stops the drain early, leaving the rest pending")
{
	// Finding 5: Wt::Mail::Client has no connect timeout, so a firewalled-off
	// SMTP host blocks each connect for the kernel's SYN timeout — roughly
	// two minutes. Without a way to bail out mid-batch, stop() joining a
	// drain of up to 25 such messages can run far longer than a deployment's
	// shutdown grace period. should_stop is checked before every message, so
	// a shutdown in progress can cut a drain short instead of finishing it.
	mail::queue    q{":memory:"};
	fake_transport t;

	q.enqueue(make_message());
	q.enqueue(make_message());
	q.enqueue(make_message());

	// True from the very first check: nothing should be sent at all.
	mail::sender s{q, t, /*max_attempts=*/5, [] { return true; }};

	const auto report = s.drain_once();

	CHECK(report.sent == 0);
	CHECK(report.retried == 0);
	CHECK(report.abandoned == 0);
	CHECK(t.sent.empty());
	CHECK(q.pending(10).size() == 3);
}

TEST_CASE("should_stop is checked before every message, not just once before the batch")
{
	mail::queue    q{":memory:"};
	fake_transport t;

	q.enqueue(make_message());
	q.enqueue(make_message());
	q.enqueue(make_message());

	int checks = 0;
	// False the first time (one message goes out), true from then on — so
	// the drain must stop after the first message, proving the check runs
	// on every iteration rather than being read once up front.
	mail::sender s{q, t, /*max_attempts=*/5, [&checks] { return checks++ >= 1; }};

	const auto report = s.drain_once();

	CHECK(report.sent == 1);
	CHECK(t.sent.size() == 1);
	CHECK(q.pending(10).size() == 2);
}

TEST_CASE("an empty queue is not an error and touches no transport")
{
	mail::queue    q{":memory:"};
	fake_transport t;
	mail::sender   s{q, t};

	const auto report = s.drain_once();

	CHECK(report.sent == 0);
	CHECK(report.retried == 0);
	CHECK(report.abandoned == 0);
	CHECK(t.sent.empty());
}
