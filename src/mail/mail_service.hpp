#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "mail/config.hpp"
#include "mail/mail_queue.hpp"
#include "mail/sender.hpp"
#include "mail/smtp_transport.hpp"
#include "mail/task_digest.hpp"

namespace mail
{
	// Owns the background thread: wake on the tick, send whoever is due, drain
	// the outbox, sleep again.
	//
	// It holds no policy of its own. Who is due is scheduler.hpp's rule, what
	// to retry is sender.cpp's, and what a digest says is contact_digest.cpp's
	// — all three are testable without a thread, which is the point of keeping
	// this class as thin as it is.
	class service
	{
	public:
		// db_path is northtown.db: the outbox lives in the same file as
		// everything else, so a queued message survives a restart exactly as a
		// task or a contact submission does.
		service(config cfg, std::string db_path, std::string site_url);
		~service();

		service(const service&)            = delete;
		service& operator=(const service&) = delete;

		// No-op when unconfigured. That is the supported state today's
		// deployment is in, so it must be uneventful rather than an error a
		// caller has to guard.
		void start();
		void stop();
		bool running() const { return m_running; }

		// Whether this instance has anywhere to send mail at all. m_config
		// already answers this internally (start(), send_now() and tick_now()
		// all consult it before doing anything) — exposed here so a caller
		// that enqueues nothing itself, like members_section's confirmation
		// link, can tell "the link is on its way" apart from "there is no
		// possible way to deliver it", rather than claiming the former in
		// the site's most common configuration (unconfigured, in production
		// today and on every development machine).
		bool configured() const { return m_config.configured(); }

		// Called once per tick, only when mail is configured. Not set in
		// tests that do not care; an unset source is a no-op, not an error.
		//
		// The source is handed a due-predicate built from this tick's clock
		// and this queue's watermark rows, and is expected to ask it before
		// doing any per-member work: building one recipient means scanning
		// every task that member watches, and on most of the day's 96 ticks
		// that scan is thrown away. (Most, not 95 of 96: a member who is due
		// and has nothing unread keeps their old watermark on purpose, so the
		// predicate keeps saying yes and they are rescanned until midnight —
		// see mail::digest_due_predicate.) Neither the clock nor the watermark
		// can live in the source — it is an adapter over task_db and user_db —
		// so the question travels in rather than the answer travelling out.
		//
		// Set it BEFORE start(): it is read by the tick, and this setter takes
		// no lock (m_tick_mutex is held across a whole drain, which on an
		// unreachable host is minutes — a setter that waited for it would
		// stall its caller for exactly that long).
		void set_task_digest_source(
		  std::function<std::vector<task_digest_recipient>(const digest_due_predicate&)> source);

		// One pass, on the calling thread. The seam a test drives instead of
		// waiting fifteen minutes for a thread to wake up.
		void tick_now();

		// Enqueue a message and ask the loop to send it NOW rather than at the
		// next quarter-hour tick.
		//
		// This is what makes message_kind::immediate mean anything. The loop
		// waits with a predicate, and wait_for RE-WAITS when that predicate is
		// false — so a bare notify_all() does not wake it. m_wake_requested is
		// the predicate's other term, and this is what sets it.
		//
		// A no-op when unconfigured, like every other entry point here.
		void send_now(const message& m);

		// Ask the loop to send NOW what someone else already queued: a
		// message written into the outbox inside another domain's
		// transaction (mail::enqueue_on, auth::user_db's sign-in notices),
		// called once that transaction has committed. send_now's second
		// half. A no-op when unconfigured.
		void wake();

		// Whether a wake has been asked for and not yet consumed. Exists
		// because "the loop was asked to wake" has no other observable form in
		// a test that does not want to wait fifteen minutes for the
		// alternative.
		bool wake_requested_for_test() const { return m_wake_requested; }

	private:
		void loop();

		config      m_config;
		std::string m_db_path;
		std::string m_site_url;

		// Built once, on the main thread, in start() — before the
		// background thread is spawned. Building it lazily on the first
		// tick would run db::migrator::run() (createTables() on a fresh
		// database) on the background thread, concurrently with live Wt
		// sessions holding their own connections to the same SQLite file,
		// risking the DDL exceeding the busy timeout: the domain gets
		// stamped but the tables never get created, and mail fails
		// permanently with "no such table". Left null when unconfigured,
		// so an unconfigured service still opens no database at all.
		std::unique_ptr<queue> m_queue;

		std::atomic<bool>       m_running{false};

		// Set true (alongside m_running = false) by stop(), under
		// m_wake_mutex, and cleared by start() before the thread is spawned.
		// Distinct from m_running: m_running means "the loop thread is
		// alive", which is false for the whole duration of any direct
		// tick_now() call — using it as the drain's should_stop predicate
		// made drain_once() give up after its first iteration whenever
		// tick_now() was called directly, silently defeating the seam this
		// class documents tick_now() as being. m_stopping means "abort work
		// now", which is only ever true once stop() has actually been asked
		// for.
		std::atomic<bool>       m_stopping{false};

		// Set by send_now, cleared by the loop when it wakes. Separate from
		// m_stopping because "wake up and work" and "wake up and exit" are
		// different instructions and the loop must be able to tell them apart.
		std::atomic<bool> m_wake_requested{false};

		std::thread             m_thread;
		std::mutex              m_wake_mutex;
		std::condition_variable m_wake;

		// Who is owed a task digest, and what it should say. Empty until
		// main.cpp injects the adapter over task_db and user_db; see
		// set_task_digest_source above.
		std::function<std::vector<task_digest_recipient>(const digest_due_predicate&)> m_task_digest_source;

		// m_queue is a single Wt::Dbo::Session, which is not thread-safe.
		// tick_now() is documented as callable directly by a test (or,
		// someday, another caller) while the loop thread may also be
		// running its own tick — this mutex serialises the two so they can
		// never share that session concurrently, and so the lazy
		// `if(!m_queue)` build in tick_now() cannot race the one in
		// start(). Held for the whole body of tick_now(); see its .cpp.
		std::mutex m_tick_mutex;
	};
} // namespace mail
