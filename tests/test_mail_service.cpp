#include <catch2/catch_test_macros.hpp>

#include <Wt/WDateTime.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include "contact/contact_db.hpp"
#include "mail/config.hpp"
#include "mail/mail_queue.hpp"
#include "mail/mail_service.hpp"
#include "mail/scheduler.hpp"
#include "temp_path.hpp"

namespace
{
	// A real file, not ":memory:" — these tests need a second connection
	// (a fresh mail::queue or contact_db) to read back what the service
	// wrote, the same way northtown.db is shared by every domain in
	// production. One path per call (test_support::unique_temp_path), so parallel ctest runs
	// cannot collide.
	std::filesystem::path unique_temp_db_path(const std::string& stem)
	{
		auto path = test_support::unique_temp_path(stem);
		path += ".sqlite3";
		return path;
	}

	mail::config configured_digest_cfg(const std::string& contact_notify_to = "team@example.org")
	{
		mail::config cfg;
		cfg.smtp_host         = "127.0.0.1";
		cfg.smtp_port         = 1; // nothing listens; the tick must not hang
		cfg.from_address      = "site@example.org";
		cfg.contact_notify_to = contact_notify_to;
		cfg.digest_timezone   = "America/Chicago"; // a real, nonzero UTC offset
		// Due at any hour of the test's day, and that is what makes these
		// tests deterministic rather than a coin flip on when they run.
		//
		// The default is 07:30. is_due() answers false while now_local is
		// before today's scheduled instant, so every test that seeds a
		// watermark and then expects a digest to be SENT passed after 07:30
		// America/Chicago and failed before it -- reproduced at 06:22 CDT,
		// where "a digest excludes what an earlier one already covered"
		// failed on pending.size() == 0. Midnight removes the wall clock
		// from the answer.
		//
		// Tests that seed no watermark are unaffected either way: a nullopt
		// watermark takes mail_service's stamp-and-send-nothing branch, which
		// never consults is_due at all.
		cfg.contact_digest_at = "00:00";
		return cfg;
	}

	contact_submission_entry make_submission(const std::string& name, const Wt::WDateTime& received_at)
	{
		contact_submission_entry e;
		e.name        = name;
		e.email       = name + "@example.org";
		e.subject     = "A question";
		e.body        = "Body text.";
		e.received_at = received_at;
		return e;
	}

	// Everything the outbox holds for one address, whether it is still
	// pending or has been abandoned. This file has no fake transport — the
	// configured host is 127.0.0.1:1, so every drain fails TEMPORARILY and
	// leaves the row where it is — so "was this person mailed" is read off
	// the queue rather than off a transport spy.
	std::vector<mail::queued_message> queued_for(const std::filesystem::path& db_path, const std::string& address)
	{
		mail::queue                       check{db_path.string()};
		std::vector<mail::queued_message> out;
		for(const auto& m: check.pending(100))
		{
			if(m.msg.to == address)
			{
				out.push_back(m);
			}
		}
		for(const auto& m: check.failures())
		{
			if(m.msg.to == address)
			{
				out.push_back(m);
			}
		}
		return out;
	}

	// The fixture's substitute for controlling "now".
	//
	// mail::service reads the clock itself, but the ZONE it reads it in is
	// ours, and the zones span twenty-six hours of offset — so one of these
	// always puts this instant somewhere in the first half of its own local
	// day. That is what lets a test place a digest time reliably BEFORE or
	// AFTER "now" without faking a clock or being flaky for one minute a day
	// around a fixed zone's midnight.
	//
	// Self-verifying: it asks mail::local_now, the very function the service
	// uses, so a zone this build has no tzdata for (to_local falls back to
	// UTC) is judged on the time it actually yields, not the one its name
	// implies.
	std::string morning_zone()
	{
		static const char* const candidates[] = {"UTC",
		                                         "America/Chicago",
		                                         "Asia/Tokyo",
		                                         "Europe/Berlin",
		                                         "Pacific/Auckland",
		                                         "America/Los_Angeles",
		                                         "Asia/Kolkata",
		                                         "Pacific/Kiritimati",
		                                         "Pacific/Midway",
		                                         "America/Sao_Paulo",
		                                         "Asia/Dubai",
		                                         "Australia/Adelaide"};
		for(const char* const zone: candidates)
		{
			const auto local   = mail::local_now(zone);
			const int  minutes = local.time().hour() * 60 + local.time().minute();
			// An hour clear of midnight at either end of the window, so the
			// test's own "an hour later today" arithmetic cannot wrap.
			if(minutes >= 60 && minutes <= 660)
			{
				return zone;
			}
		}
		return "UTC"; // unreachable: the candidates above cover every hour
	}

	int local_minutes_now(const std::string& zone)
	{
		const auto local = mail::local_now(zone);
		return local.time().hour() * 60 + local.time().minute();
	}

	mail::digest_item some_item()
	{
		mail::digest_item d;
		d.task_id     = 7;
		d.task_title  = "Wire the elevator";
		d.actor_name  = "Grace";
		d.kind        = "commented";
		d.occurred_at = Wt::WDateTime::currentDateTime().addSecs(-600);
		return d;
	}

	mail::task_digest_recipient due_recipient(const std::string& address)
	{
		mail::task_digest_recipient r;
		r.address           = address;
		r.digest_at_minutes = 0; // midnight: due at any hour of the test's day
		r.items             = {some_item()};
		return r;
	}

	// Corrupts ONE address's watermark lookup, and only that one.
	//
	// The fixture has no transport to make refuse a single address, and
	// nothing in compose_task_digest can fail — so the per-recipient failure
	// is injected where a per-recipient failure actually lives: the watermark
	// read. email_digest_watermark has no unique index on `recipient`, and
	// queue::digest_watermark uses resultValue(), which throws
	// NoUniqueResultException when a duplicate row exists. A real database
	// anomaly, isolated to one recipient — exactly what the per-recipient try
	// exists for.
	void duplicate_watermark_rows(const std::filesystem::path& db_path, const std::string& key)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
		session.mapClass<mail::digest_watermark_record>("email_digest_watermark");

		Wt::Dbo::Transaction t{session};
		for(int i = 0; i < 2; ++i)
		{
			auto row          = std::make_unique<mail::digest_watermark_record>();
			row->recipient    = key;
			row->sent_through = Wt::WDateTime::currentDateTime().addDays(-2);
			session.add(std::move(row));
		}
		t.commit();
	}
} // namespace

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
	mail::config  cfg; // no smtp_host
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
	auto* const        old_buf = std::cerr.rdbuf(captured.rdbuf());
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

TEST_CASE("tick_now() called directly actually drains the queue, not just enqueues")
{
	// Finding 2: tick_now() used to pass `[this] { return !m_running; }` as
	// drain_once()'s cancellation predicate. m_running is only ever true
	// while the loop thread is running, so for a call made directly — the
	// seam tick_now()'s own header comment documents it as being, "the seam
	// a test drives instead of waiting fifteen minutes" — m_running is false
	// from the very first instant, so the predicate was already true and
	// drain_once() stopped before attempting even the first message. The
	// documented seam could enqueue a digest but never actually send it.
	//
	// A host that refuses the connection (127.0.0.1:1) proves the transport
	// was genuinely reached: the message fails TEMPORARILY (see
	// test_smtp_transport.cpp) rather than being sent, so it stays pending
	// but its attempts counter moves from 0 to 1. That only happens if
	// drain_once() actually ran past its should_stop check — which is
	// exactly what a short-circuited predicate prevents.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-direct-drain");
	std::filesystem::remove(db_path);

	{
		mail::queue   seed{db_path.string()};
		mail::message m;
		m.to      = "someone@example.org";
		m.subject = "direct drain test";
		m.body    = "Body.";
		seed.enqueue(m);
	}

	mail::config cfg;
	cfg.smtp_host    = "127.0.0.1";
	cfg.smtp_port    = 1; // nothing listens; the send fails temporarily, not permanently
	cfg.from_address = "site@example.org";
	// contact_notify_to left empty: this test is about whether drain_once()
	// runs against a message already sitting in the queue, not about digest
	// composition, which the other tests in this file already cover.

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.tick_now();

	mail::queue check{db_path.string()};
	const auto  pending = check.pending(10);
	REQUIRE(pending.size() == 1);
	CHECK(pending.front().attempts == 1);

	std::filesystem::remove(db_path);
}

TEST_CASE("the first tick for a fresh recipient stamps the watermark and sends nothing")
{
	// Finding 2: submissions_since(all, nullopt) returns EVERY submission the
	// site has ever recorded, so if a fresh recipient's nullopt watermark
	// were treated as "due", the very first tick after enabling mail would
	// send one message naming every person who ever used the contact form.
	// A submission already sitting in the database (recorded before mail was
	// ever configured) is exactly the trap: proves the guard, not just an
	// empty inbox that would pass either way.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-first-tick");
	std::filesystem::remove(db_path);

	{
		contact_db seed{db_path.string()};
		seed.record(make_submission("ada", Wt::WDateTime::currentDateTime().addSecs(-3600)));
	}

	mail::service service{configured_digest_cfg(), db_path.string(), "https://northtownrobotics.com"};
	// tick_now() directly, on this thread — the documented seam, and the
	// only reliable way to force exactly one tick: start() immediately
	// followed by stop() races the background thread's very first loop
	// iteration and can join it before tick_now() ever runs.
	service.tick_now();

	mail::queue check{db_path.string()};
	CHECK(check.pending(10).empty());
	CHECK(check.digest_watermark("team@example.org").has_value());

	std::filesystem::remove(db_path);
}

TEST_CASE("the digest watermark it stores is the true UTC instant, not the site's local wall-clock reading")
{
	// Finding 1: mail_service used to stamp the watermark from local_now(),
	// a WDateTime built from the zone's wall-clock fields, and store THAT.
	// contact_submission_entry::received_at is a genuine UTC instant
	// (Wt::WDateTime::currentDateTime()). On America/Chicago the two differ
	// by five or six hours, so every later comparison against received_at
	// was comparing a UTC instant against a value that was really six hours
	// earlier than it claimed to be — which is exactly what makes a digest
	// re-list whatever arrived in that gap since the one before it.
	//
	// Proven here without waiting on a real day boundary: bound the stored
	// watermark against the wall-clock instant captured immediately before
	// and after the tick. A value shifted by the zone's offset falls hours
	// outside that window; the fix falls inside it regardless of what zone
	// is configured.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-watermark-utc");
	std::filesystem::remove(db_path);

	// A couple of seconds of slack either side, not for the timezone skew
	// (Chicago is five or six hours — four orders of magnitude past this
	// margin) but because Wt::Dbo round-trips WDateTime through SQLite at
	// whole-second precision: an in-memory `before` a few hundred
	// milliseconds newer than the truncated-on-storage instant compares as
	// LATER even when nothing is actually wrong, and a naive bound would flag
	// that as a failure.
	const auto before = Wt::WDateTime::currentDateTime().addSecs(-2);

	{
		mail::service service{configured_digest_cfg(), db_path.string(), "https://northtownrobotics.com"};
		service.tick_now();
	}

	const auto after = Wt::WDateTime::currentDateTime().addSecs(2);

	mail::queue check{db_path.string()};
	const auto  stored = check.digest_watermark("team@example.org");
	REQUIRE(stored.has_value());
	CHECK(*stored >= before);
	CHECK(*stored <= after);

	std::filesystem::remove(db_path);
}

TEST_CASE("a digest excludes what an earlier one already covered and includes only what is new")
{
	// End-to-end proof that submissions_since receives the RAW UTC
	// watermark, never a locally-converted one: a submission timestamped
	// exactly at the watermark ("the previous digest already reported this")
	// must not reappear, while one after it must.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-no-rereport");
	std::filesystem::remove(db_path);

	const auto now_utc            = Wt::WDateTime::currentDateTime();
	const auto previous_watermark = now_utc.addDays(-2); // dwarfs any zone offset

	{
		contact_db seed{db_path.string()};
		// Already covered by the previous digest: at, not after, the
		// watermark — submissions_since is strictly-after.
		seed.record(make_submission("ada", previous_watermark));
		// New since the previous digest.
		seed.record(make_submission("grace", previous_watermark.addSecs(3600)));
	}
	{
		mail::queue seed_watermark{db_path.string()};
		seed_watermark.set_digest_watermark("team@example.org", previous_watermark);
	}

	mail::service service{configured_digest_cfg(), db_path.string(), "https://northtownrobotics.com"};
	service.tick_now();

	mail::queue check{db_path.string()};
	const auto  pending = check.pending(10);
	REQUIRE(pending.size() == 1);
	CHECK(pending.front().msg.body.find("grace") != std::string::npos);
	CHECK(pending.front().msg.body.find("ada") == std::string::npos);

	std::filesystem::remove(db_path);
}

TEST_CASE("send_now enqueues and asks the loop to wake")
{
	// message_kind::immediate shipped inert in Part A: the loop's wait_for
	// re-waits when its predicate is false, so a bare notify does nothing and
	// an immediate message waits up to fifteen minutes. A verification link
	// that arrives a quarter of an hour after someone pressed a button is a
	// broken form — they will press it again.
	mail::config cfg;
	cfg.smtp_host         = "127.0.0.1";
	cfg.smtp_port         = 1; // nothing listens; the drain fails temporarily
	cfg.from_address      = "site@example.org";
	cfg.contact_notify_to = "team@example.org";

	mail::service service{cfg, ":memory:", "https://northtownrobotics.com"};

	mail::message m;
	m.to      = "member@example.org";
	m.subject = "Confirm your email address";
	m.body    = "Follow this link.";
	m.kind    = mail::message_kind::immediate;

	service.send_now(m);

	CHECK(service.wake_requested_for_test());
}

TEST_CASE("wake asks the loop to send what another domain already queued, and only when configured")
{
	// A sign-in notice is queued inside auth::user_db's own transaction
	// (mail::enqueue_on); the caller wakes the loop once it has committed.
	mail::config cfg;
	cfg.smtp_host    = "127.0.0.1";
	cfg.smtp_port    = 1;
	cfg.from_address = "site@example.org";

	mail::service configured{cfg, ":memory:", "https://northtownrobotics.com"};
	CHECK_FALSE(configured.wake_requested_for_test());
	configured.wake();
	CHECK(configured.wake_requested_for_test());

	mail::service unconfigured{mail::config{}, ":memory:", "https://northtownrobotics.com"};
	unconfigured.wake();
	CHECK_FALSE(unconfigured.wake_requested_for_test());
}

TEST_CASE("an unconfigured service ignores send_now without throwing")
{
	// Same rule as everything else in this class: with no SMTP host there is
	// no thread, no database, and nothing for a caller to guard against.
	mail::config  cfg; // no smtp_host
	mail::service service{cfg, "/nonexistent-directory-for-mail-test/mail.db", "https://northtownrobotics.com"};

	mail::message m;
	m.to      = "member@example.org";
	m.subject = "Confirm your email address";
	m.body    = "Follow this link.";
	m.kind    = mail::message_kind::immediate;

	CHECK_NOTHROW(service.send_now(m));
	CHECK_FALSE(service.wake_requested_for_test());
}

TEST_CASE("send_now returns promptly even while the loop is mid-drain on a slow connect")
{
	// Finding C1: send_now() used to take m_tick_mutex, the SAME mutex
	// tick_now() holds across the whole of sender::drain_once() — up to 25
	// blocking Wt::Mail::Client sends, no connect timeout of their own (see
	// sender.hpp). An SMTP host that is merely unreachable (127.0.0.1:1, the
	// host every other test in this file uses) fails instantly, which is
	// exactly why it is safe for a test suite to depend on — but it means it
	// cannot exercise THIS bug: a refused connection returns before the
	// drain is ever "mid" anything, so send_now would look prompt whether or
	// not it shared the lock.
	//
	// So this stands up a real, tiny TCP listener instead: it accepts one
	// connection and then holds it open and silent for `slow_hold` before
	// closing it — standing in for "connect timeouts", C1's actual
	// production trigger, without waiting out a real unreachable host's SYN
	// timeout (which sender.hpp documents as roughly two minutes) or
	// depending on how fast this environment's kernel refuses a closed
	// port. Wt::Mail::Client::connect() blocks reading the server's initial
	// greeting line as part of connecting (Wt/Mail/Client.C), so the
	// service's background thread blocks for the full `slow_hold` once it
	// reaches our fake server — with the C1 bug, that is also how long
	// send_now() would block behind it.
	const int listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
	REQUIRE(listen_fd >= 0);
	const int reuse = 1;
	::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

	sockaddr_in addr{};
	addr.sin_family      = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port        = 0; // let the OS pick a free port
	REQUIRE(::bind(listen_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);

	socklen_t bound_len = sizeof(addr);
	REQUIRE(::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&addr), &bound_len) == 0);
	const int bound_port = ntohs(addr.sin_port);
	REQUIRE(::listen(listen_fd, 1) == 0);

	constexpr auto slow_hold = std::chrono::milliseconds{1500};

	std::thread fake_server{[listen_fd, slow_hold] {
		const int client_fd = ::accept(listen_fd, nullptr, nullptr);
		if(client_fd >= 0)
		{
			// Silence, not a banner: the client is left blocked reading one
			// for the whole of slow_hold before the connection goes away.
			std::this_thread::sleep_for(slow_hold);
			::close(client_fd);
		}
		::close(listen_fd);
	}};

	mail::config cfg;
	cfg.smtp_host    = "127.0.0.1";
	cfg.smtp_port    = bound_port;
	cfg.from_address = "site@example.org";

	const auto db_path = unique_temp_db_path("ntr-test-mail-service-send-now-not-blocked");
	std::filesystem::remove(db_path);

	{
		// Queued before the service ever starts, so the loop's very first
		// tick has something to drain against our slow fake server right
		// away.
		mail::queue   seed{db_path.string()};
		mail::message m;
		m.to      = "someone@example.org";
		m.subject = "queued before start";
		m.body    = "Body.";
		seed.enqueue(m);
	}

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.start();

	// Give the background thread time to reach the slow connect. TCP
	// handshake and the DNS-free loopback resolve are on the order of
	// microseconds; this margin is generous even on a loaded machine, and
	// it is comfortably inside slow_hold, so the drain is still in
	// progress (with the C1 bug, still holding m_tick_mutex) when send_now
	// runs below.
	std::this_thread::sleep_for(std::chrono::milliseconds{300});

	mail::message immediate;
	immediate.to      = "member@example.org";
	immediate.subject = "Confirm your email address";
	immediate.body    = "Follow this link.";
	immediate.kind    = mail::message_kind::immediate;

	const auto before = std::chrono::steady_clock::now();
	service.send_now(immediate);
	const auto elapsed = std::chrono::steady_clock::now() - before;

	// Comfortably under slow_hold (the drain's remaining hold time), and
	// comfortably above what send_now legitimately costs — opening its own
	// mail::queue and writing one row. The C1 bug made this call wait out
	// the rest of the drain by sharing m_tick_mutex with tick_now(); this
	// bound catches that without being so tight a slow CI box trips it on
	// nothing but its own overhead.
	CHECK(elapsed < std::chrono::milliseconds{1000});

	service.stop();
	fake_server.join();

	std::filesystem::remove(db_path);
}

TEST_CASE("a due recipient with unread activity is sent a digest")
{
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-task-digest-due");
	std::filesystem::remove(db_path);

	auto cfg            = configured_digest_cfg(""); // contact digest off: this is about tasks
	cfg.digest_timezone = morning_zone();

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.set_task_digest_source([](const mail::digest_due_predicate&) {
		return std::vector<mail::task_digest_recipient>{due_recipient("ada@example.org")};
	});
	service.tick_now();

	const auto sent = queued_for(db_path, "ada@example.org");
	REQUIRE(sent.size() == 1);
	CHECK(sent.front().msg.body.find("Wire the elevator") != std::string::npos);
	// The digest lane, never the immediate one: a task digest must not be
	// able to wake the loop out of turn.
	CHECK(sent.front().msg.kind == mail::message_kind::digest);

	std::filesystem::remove(db_path);
}

TEST_CASE("a recipient with nothing unread is sent nothing, and their watermark does not move")
{
	// compose_task_digest returns nullopt, and the tick must treat that as
	// "no message", not as an error and not as an empty send.
	//
	// The watermark half matters as much as the send half: advancing it here
	// would mean whatever arrives LATER today is treated as already covered
	// by a digest that was never sent, and is silently never mailed.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-task-digest-empty");
	std::filesystem::remove(db_path);

	auto cfg            = configured_digest_cfg("");
	cfg.digest_timezone = morning_zone();

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.set_task_digest_source([](const mail::digest_due_predicate&) {
		mail::task_digest_recipient r;
		r.address           = "ada@example.org";
		r.digest_at_minutes = 0;
		r.items             = {};
		return std::vector<mail::task_digest_recipient>{r};
	});
	service.tick_now();

	CHECK(queued_for(db_path, "ada@example.org").empty());

	mail::queue check{db_path.string()};
	CHECK_FALSE(check.digest_watermark("task:ada@example.org").has_value());

	std::filesystem::remove(db_path);
}

TEST_CASE("a recipient who is empty at their time and busy later the same day is still mailed, once")
{
	// The sequence the rest of this file misses. due-then-empty and
	// due-then-full are both covered above; this is empty-THEN-full, and it is
	// the case where the two deliberate decisions in this feature compose:
	// nothing is composed and NOTHING IS STAMPED at the member's chosen time
	// (see "a recipient with nothing unread..."), and is_due goes on returning
	// true for every tick once today's instant has passed. So the member stays
	// due all day and is mailed at the first tick after something appears —
	// which is why the chosen time is the EARLIEST a digest can arrive rather
	// than the expected one (README, and docs/known-issues.md under "The task
	// digest (Part D)").
	//
	// Exactly once is the other half: the send stamps the watermark, so the
	// afternoon's remaining ticks must add nothing.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-task-digest-empty-then-busy");
	std::filesystem::remove(db_path);

	auto cfg            = configured_digest_cfg("");
	cfg.digest_timezone = morning_zone();

	// Midnight, so "their time" has passed on every tick of the test's day —
	// the same device due_recipient() uses.
	bool busy = false;

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.set_task_digest_source([&busy](const mail::digest_due_predicate&) {
		auto r  = due_recipient("ada@example.org");
		r.items = busy ? std::vector<mail::digest_item>{some_item()} : std::vector<mail::digest_item>{};
		return std::vector<mail::task_digest_recipient>{r};
	});

	// Their chosen time, caught up: no mail, and nothing stamped.
	service.tick_now();
	REQUIRE(queued_for(db_path, "ada@example.org").empty());
	{
		// CHECK, not REQUIRE: this is the mechanism, and the mail below is the
		// consequence. Aborting here would hide whether the consequence
		// actually follows.
		mail::queue check{db_path.string()};
		CHECK_FALSE(check.digest_watermark("task:ada@example.org").has_value());
	}

	// Later the same day, something lands. Without the unstamped watermark
	// above this member would already read as "done for today" and this
	// activity would never be mailed at all.
	busy = true;
	service.tick_now();
	CHECK(queued_for(db_path, "ada@example.org").size() == 1);

	// And still just the one, however many ticks are left in the day.
	service.tick_now();
	service.tick_now();
	CHECK(queued_for(db_path, "ada@example.org").size() == 1);

	std::filesystem::remove(db_path);
}

TEST_CASE("a second tick the same day sends the task digest nothing more")
{
	// The whole reason the watermark exists: the loop ticks every fifteen
	// minutes, and without this a member gets four digests an hour.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-task-digest-once");
	std::filesystem::remove(db_path);

	auto cfg            = configured_digest_cfg("");
	cfg.digest_timezone = morning_zone();

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.set_task_digest_source([](const mail::digest_due_predicate&) {
		return std::vector<mail::task_digest_recipient>{due_recipient("ada@example.org")};
	});
	service.tick_now();
	service.tick_now();
	service.tick_now();

	CHECK(queued_for(db_path, "ada@example.org").size() == 1);

	std::filesystem::remove(db_path);
}

TEST_CASE("a recipient whose time has not come today is not sent yet")
{
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-task-digest-not-yet");
	std::filesystem::remove(db_path);

	auto cfg            = configured_digest_cfg("");
	cfg.digest_timezone = morning_zone();

	// An hour from now in the site's zone — still today, so this is "not
	// yet", not "already passed". morning_zone() guarantees the hour does
	// not wrap past midnight.
	const int later_today = local_minutes_now(cfg.digest_timezone) + 60;
	REQUIRE(later_today < 24 * 60);

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.set_task_digest_source([later_today](const mail::digest_due_predicate&) {
		auto r              = due_recipient("ada@example.org");
		r.digest_at_minutes = later_today;
		return std::vector<mail::task_digest_recipient>{r};
	});
	service.tick_now();

	CHECK(queued_for(db_path, "ada@example.org").empty());
	// Not due is not the same as done: nothing may be stamped, or this
	// afternoon's digest never goes out.
	mail::queue check{db_path.string()};
	CHECK_FALSE(check.digest_watermark("task:ada@example.org").has_value());

	std::filesystem::remove(db_path);
}

TEST_CASE("the tick hands the source a due-predicate it can trust")
{
	// The predicate is the whole of Part D's cleanup: without it the source
	// scans every opted-in member's watch list on all 96 of the day's ticks
	// and throws 95 of those scans away. A predicate that always said yes
	// would still pass every other test in this file — the guard below the
	// source's own call would suppress the extra sends — so this pins the
	// answers themselves.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-task-digest-predicate");
	std::filesystem::remove(db_path);

	auto cfg            = configured_digest_cfg("");
	cfg.digest_timezone = morning_zone();

	// An hour from now in the site's zone — still today, so this is "not
	// yet" rather than "already passed". morning_zone() guarantees the hour
	// does not wrap past midnight.
	const int later_today = local_minutes_now(cfg.digest_timezone) + 60;
	REQUIRE(later_today < 24 * 60);

	std::vector<bool> answers;

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.set_task_digest_source([&answers, later_today](const mail::digest_due_predicate& due) {
		// Midnight, so their time has passed on every tick of the test's day
		// — the same device due_recipient() uses.
		answers.push_back(due("ada@example.org", 0));
		// The same member, at a time that has not come today.
		answers.push_back(due("ada@example.org", later_today));

		std::vector<mail::task_digest_recipient> out;
		if(answers[0])
		{
			out.push_back(due_recipient("ada@example.org"));
		}
		return out;
	});

	service.tick_now();

	REQUIRE(answers.size() == 2);
	CHECK(answers[0]);       // no watermark row yet, and midnight has passed
	CHECK_FALSE(answers[1]); // this afternoon has not
	CHECK(queued_for(db_path, "ada@example.org").size() == 1);

	// The send stamped the watermark, so the same question now answers no —
	// which is exactly what lets a source skip the scan for the rest of the
	// day rather than build a digest the tick would then discard.
	answers.clear();
	service.tick_now();

	REQUIRE(answers.size() == 2);
	CHECK_FALSE(answers[0]);
	CHECK(queued_for(db_path, "ada@example.org").size() == 1);

	std::filesystem::remove(db_path);
}

TEST_CASE("with mail unconfigured the task digest source is never even asked")
{
	// tick_now returns before any of this when !configured(). Asking the
	// source anyway would run two database queries on every tick of a site
	// that has no mail at all — today's production.
	mail::config  cfg; // no smtp_host
	mail::service service{cfg, "/nonexistent-directory-for-mail-test/mail.db", "https://northtownrobotics.com"};

	bool asked = false;
	service.set_task_digest_source([&asked](const mail::digest_due_predicate&) {
		asked = true;
		return std::vector<mail::task_digest_recipient>{};
	});
	service.tick_now();

	CHECK_FALSE(asked);
}

TEST_CASE("no task digest source set is not an error")
{
	// main.cpp sets one, but tick_now is a documented seam a test can call
	// directly, and every other test in this file constructs a service
	// without one.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-task-digest-unset");
	std::filesystem::remove(db_path);

	mail::service service{configured_digest_cfg(""), db_path.string(), "https://northtownrobotics.com"};
	CHECK_NOTHROW(service.tick_now());

	std::filesystem::remove(db_path);
}

TEST_CASE("one recipient's failure does not stop the next")
{
	// Two recipients, the first of whose watermark row has been duplicated
	// so the lookup throws (see duplicate_watermark_rows). The second must
	// still be enqueued: a digest loop that gives up on the first bad
	// recipient silently stops mailing everyone after it.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-task-digest-one-bad");
	std::filesystem::remove(db_path);

	{
		// Creates the tables the corruption below writes into.
		mail::queue seed{db_path.string()};
		(void)seed.pending(1);
	}
	duplicate_watermark_rows(db_path, "task:ada@example.org");

	auto cfg            = configured_digest_cfg("");
	cfg.digest_timezone = morning_zone();

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.set_task_digest_source([](const mail::digest_due_predicate&) {
		return std::vector<mail::task_digest_recipient>{due_recipient("ada@example.org"),
		                                                due_recipient("bob@example.org")};
	});

	// The failure is logged, not thrown; keep it out of the test's output.
	std::ostringstream captured;
	auto* const        old_buf = std::cerr.rdbuf(captured.rdbuf());
	service.tick_now();
	std::cerr.rdbuf(old_buf);

	CHECK(queued_for(db_path, "ada@example.org").empty());
	CHECK(queued_for(db_path, "bob@example.org").size() == 1);
	CHECK(captured.str().find("task digest") != std::string::npos);

	std::filesystem::remove(db_path);
}

TEST_CASE("a member whose address is also the contact-notify address gets both digests")
{
	// email_digest_watermark is keyed on `recipient`, and the CONTACT digest
	// already stores a row under NORTHTOWN_CONTACT_NOTIFY_TO — a team address
	// a coach plausibly also holds as their personal member address, and a
	// coach is the most likely person to turn a task digest on. Keyed on the
	// bare address, the two digests would share one row, each advancing the
	// other's watermark, and each would silently suppress the other roughly
	// every other day. The task digest's key is prefixed for exactly this.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-task-digest-shared-address");
	std::filesystem::remove(db_path);

	const std::string coach = "coach@example.org";

	const auto previous_watermark = Wt::WDateTime::currentDateTime().addDays(-2);
	{
		contact_db seed{db_path.string()};
		seed.record(make_submission("ada", previous_watermark.addSecs(3600)));
	}
	{
		// A contact digest that is genuinely due: a stamped watermark from two
		// days ago, with a submission after it.
		mail::queue seed{db_path.string()};
		seed.set_digest_watermark(coach, previous_watermark);
	}

	auto cfg            = configured_digest_cfg(coach);
	cfg.digest_timezone = morning_zone();

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.set_task_digest_source([coach](const mail::digest_due_predicate&) {
		return std::vector<mail::task_digest_recipient>{due_recipient(coach)};
	});
	service.tick_now();

	const auto sent = queued_for(db_path, coach);
	REQUIRE(sent.size() == 2);

	bool saw_contact = false;
	bool saw_task    = false;
	for(const auto& m: sent)
	{
		saw_task    = saw_task || m.msg.body.find("Wire the elevator") != std::string::npos;
		saw_contact = saw_contact || m.msg.body.find("ada") != std::string::npos;
	}
	CHECK(saw_task);
	CHECK(saw_contact);

	// Two rows, not one: the proof the keys never collided.
	mail::queue check{db_path.string()};
	CHECK(check.digest_watermark(coach).has_value());
	CHECK(check.digest_watermark("task:" + coach).has_value());

	std::filesystem::remove(db_path);
}

TEST_CASE("a throwing task digest source costs the digest, not the drain")
{
	// The source builds its own task_db and user_db on every tick, which runs
	// the migrator each time — so a throw here is a real possibility, not a
	// hypothetical one. Left to the tick's outer catch it would skip
	// sender::drain_once() entirely, and an immediate message somebody is
	// waiting on (a password reset) would sit in the outbox another fifteen
	// minutes for a reason that has nothing to do with it.
	//
	// "The drain ran" is read the way this file's direct-drain test reads it:
	// against a host that refuses the connection, a pending message's attempts
	// counter moves from 0 to 1 only if drain_once() was actually reached.
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-task-digest-throws");
	std::filesystem::remove(db_path);

	{
		mail::queue   seed{db_path.string()};
		mail::message m;
		m.to      = "someone@example.org";
		m.subject = "queued before the tick";
		m.body    = "Body.";
		seed.enqueue(m);
	}

	auto cfg            = configured_digest_cfg("");
	cfg.digest_timezone = morning_zone();

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.set_task_digest_source(
	  [](const mail::digest_due_predicate&) -> std::vector<mail::task_digest_recipient> {
		  throw std::runtime_error{"the digest list could not be built"};
	  });

	std::ostringstream captured;
	auto* const        old_buf = std::cerr.rdbuf(captured.rdbuf());
	CHECK_NOTHROW(service.tick_now());
	std::cerr.rdbuf(old_buf);

	CHECK(captured.str().find("task digest list") != std::string::npos);

	mail::queue check{db_path.string()};
	const auto  pending = check.pending(10);
	REQUIRE(pending.size() == 1);
	CHECK(pending.front().attempts == 1);

	std::filesystem::remove(db_path);
}

namespace
{
	// Makes every write to email_digest_watermark fail, the way a lock wait
	// past busy_timeout or a full disk would fail it: a trigger that aborts
	// the statement. Installed after the tables exist; removed by
	// allow_watermark_writes. A failure injected in the database rather than
	// through a hook in mail::queue, so the code under test is the shipped
	// code.
	void refuse_watermark_writes(const std::filesystem::path& db_path)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
		Wt::Dbo::Transaction t{session};
		session.execute("create trigger refuse_watermark_insert before insert on email_digest_watermark "
		                "begin select raise(abort, 'injected watermark failure'); end");
		session.execute("create trigger refuse_watermark_update before update on email_digest_watermark "
		                "begin select raise(abort, 'injected watermark failure'); end");
		t.commit();
	}

	void allow_watermark_writes(const std::filesystem::path& db_path)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
		Wt::Dbo::Transaction t{session};
		session.execute("drop trigger refuse_watermark_insert");
		session.execute("drop trigger refuse_watermark_update");
		t.commit();
	}

	std::size_t outbox_size(const std::filesystem::path& db_path)
	{
		mail::queue check{db_path.string()};
		return check.pending(100).size() + check.failures().size();
	}
} // namespace

// A digest's row and its watermark are one write. As two, a failure between
// them (a crash, a lock wait over busy_timeout) left the digest queued with
// the watermark unmoved, and the next tick queued the same digest again.
TEST_CASE("a task digest whose watermark cannot be written is not queued, and is queued once later")
{
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-task-digest-atomic");
	std::filesystem::remove(db_path);
	// A watermark row that exists and is due, so the failed write is an
	// UPDATE of a row the service's session has loaded: the case where
	// Wt::Dbo keeps the refused value queued for the next flush (a failed
	// INSERT of a new row is simply dropped).
	const auto previous_watermark = Wt::WDateTime::currentDateTime().addDays(-2);
	{
		mail::queue seed{db_path.string()};
		seed.set_digest_watermark("task:ada@example.org", previous_watermark);
	}
	refuse_watermark_writes(db_path);

	auto cfg            = configured_digest_cfg("");
	cfg.digest_timezone = morning_zone();

	mail::service service{cfg, db_path.string(), "https://northtownrobotics.com"};
	service.set_task_digest_source([](const mail::digest_due_predicate&) {
		return std::vector<mail::task_digest_recipient>{due_recipient("ada@example.org")};
	});

	std::ostringstream captured;
	auto* const        old_buf = std::cerr.rdbuf(captured.rdbuf());
	service.tick_now();
	std::cerr.rdbuf(old_buf);

	// Neither half: no digest without the watermark that says it went.
	CHECK(queued_for(db_path, "ada@example.org").empty());
	{
		mail::queue check{db_path.string()};
		CHECK(check.digest_watermark("task:ada@example.org") == previous_watermark);
	}

	// Once the write can succeed, the next ticks queue it exactly once.
	allow_watermark_writes(db_path);
	service.tick_now();
	service.tick_now();
	CHECK(queued_for(db_path, "ada@example.org").size() == 1);
	mail::queue check{db_path.string()};
	REQUIRE(check.digest_watermark("task:ada@example.org").has_value());
	CHECK(*check.digest_watermark("task:ada@example.org") > previous_watermark);

	std::filesystem::remove(db_path);
}

TEST_CASE("a contact digest whose watermark cannot be written is not queued, and is queued once later")
{
	const auto db_path = unique_temp_db_path("ntr-test-mail-service-contact-digest-atomic");
	std::filesystem::remove(db_path);

	const auto previous_watermark = Wt::WDateTime::currentDateTime().addDays(-2);
	{
		contact_db seed{db_path.string()};
		seed.record(make_submission("grace", previous_watermark.addSecs(3600)));
	}
	{
		mail::queue seed{db_path.string()};
		seed.set_digest_watermark("team@example.org", previous_watermark);
	}
	refuse_watermark_writes(db_path);

	mail::service service{configured_digest_cfg(), db_path.string(), "https://northtownrobotics.com"};

	std::ostringstream captured;
	auto* const        old_buf = std::cerr.rdbuf(captured.rdbuf());
	service.tick_now();
	std::cerr.rdbuf(old_buf);

	CHECK(outbox_size(db_path) == 0);
	{
		mail::queue check{db_path.string()};
		CHECK(check.digest_watermark("team@example.org") == previous_watermark);
	}

	allow_watermark_writes(db_path);
	service.tick_now();
	service.tick_now();
	CHECK(outbox_size(db_path) == 1);
	mail::queue check{db_path.string()};
	REQUIRE(check.digest_watermark("team@example.org").has_value());
	CHECK(*check.digest_watermark("team@example.org") > previous_watermark);

	std::filesystem::remove(db_path);
}
