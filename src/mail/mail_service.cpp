#include "mail/mail_service.hpp"

#include <chrono>
#include <iostream>
#include <optional>
#include <utility>
#include <vector>

#include "contact/contact_db.hpp"
#include "mail/contact_digest.hpp"
#include "mail/scheduler.hpp"
#include "db/shared_connection.hpp"

namespace mail
{
	namespace
	{
		// The row key a task digest's watermark is stored under — PREFIXED,
		// never the bare address.
		//
		// email_digest_watermark is keyed on `recipient`, and the contact
		// digest already stores a row under NORTHTOWN_CONTACT_NOTIFY_TO. That
		// is a team address a coach plausibly also holds as their personal
		// member address — and a coach is the most likely person to turn a
		// task digest on. Sharing one row would make each digest advance the
		// other's watermark, so each would silently suppress the other
		// roughly every other day: the contact digest goes out, stamps the
		// row, and the task digest reads it as "already sent today".
		//
		// A prefix rather than a second table, so this stays a change of key
		// and needs no `email` migration.
		std::string task_watermark_key(const std::string& address)
		{
			return "task:" + address;
		}
	} // namespace

	service::service(config cfg, std::string db_path, std::string site_url):
	  m_config{std::move(cfg)}, m_db_path{std::move(db_path)}, m_site_url{std::move(site_url)}
	{
	}

	service::~service()
	{
		stop();
	}

	void service::start()
	{
		if(!m_config.configured())
		{
			// Said once, at startup, so an operator who expected mail can see
			// why there is none — and said as information, not as an error,
			// because running without mail is a supported way to run. Also
			// why the queue is built below this check, not above it: an
			// unconfigured service must open no database at all.
			std::cout << "mail: no SMTP host configured; outbound email is disabled\n";
			return;
		}
		if(m_running)
		{
			return;
		}

		// Built here, on the caller's thread, before the background thread
		// exists — see the member's comment in mail_service.hpp for why that
		// matters: this constructor runs db::migrator::run(), and a fresh
		// database's createTables() has no business racing live Wt sessions
		// on the background thread.
		if(!m_queue)
		{
			m_queue = std::make_unique<queue>(m_db_path);
		}

		// Cleared here, before the thread is spawned, so a service that was
		// previously stopped and is now being restarted is not born already
		// stopping — a stale m_stopping = true from an earlier stop() would
		// make the very first tick's drain bail out immediately.
		m_stopping = false;
		m_running  = true;
		m_thread   = std::thread{[this] { loop(); }};
	}

	void service::stop()
	{
		if(!m_running)
		{
			return;
		}
		{
			// The store must happen under the same mutex loop() locks before
			// it waits, or the two can interleave so the notify lands before
			// loop() is registered as a waiter: loop() finishes tick_now(),
			// stop() stores false and notifies into an empty wait, and only
			// then does loop() call wait_for and see a stale true — blocking
			// for the full fifteen minutes, exactly the "shutdown looks like
			// a crash" failure this class exists to avoid. m_running stays
			// atomic so loop()'s while-condition and running() can still read
			// it without the lock.
			std::lock_guard<std::mutex> lock{m_wake_mutex};
			m_stopping = true;
			m_running  = false;
		}
		m_wake.notify_all();
		if(m_thread.joinable())
		{
			m_thread.join();
		}
	}

	void service::loop()
	{
		while(m_running)
		{
			m_wake_requested = false;
			// The stores a tick makes (the contact and task digests') borrow
			// this thread's sessions: put back to rest after the last tick
			// (db/shared_connection.hpp).
			db::settle_this_thread();
			tick_now();

			std::unique_lock<std::mutex> lock{m_wake_mutex};
			// Two terms, not one. m_stopping means leave; m_wake_requested
			// means an immediate message is waiting and fifteen minutes is too
			// long to hold it. Without the second term wait_for re-waits and
			// send_now's notify is swallowed.
			m_wake.wait_for(lock, std::chrono::minutes{tick_minutes},
			                [this] { return m_stopping.load() || m_wake_requested.load(); });
		}
	}

	void service::tick_now()
	{
		if(!m_config.configured())
		{
			return;
		}

		// m_queue's Wt::Dbo::Session is not thread-safe, and tick_now() is
		// the documented seam a caller can invoke directly at any time —
		// including while the loop thread is mid-tick. This mutex is what
		// makes that safe: it serialises the loop's own tick against any
		// direct call, so the two can never share the session concurrently,
		// and the lazy `if(!m_queue)` build just below cannot race the one
		// in start().
		std::lock_guard<std::mutex> tick_lock{m_tick_mutex};

		try
		{
			// tick_now() can be called directly by a test without going
			// through start() (see its header comment); build the queue here
			// too, on whichever thread that is, so it still works. In
			// production the only caller is loop(), and start() has already
			// built it on the main thread by the time loop() ever runs.
			if(!m_queue)
			{
				m_queue = std::make_unique<queue>(m_db_path);
			}
			queue& q = *m_queue;

			// One instant, used both for the local time-of-day comparison
			// below and for whatever gets stamped as the watermark. Reading
			// it twice (once local, once not) is what let the watermark end
			// up in the wrong clock base in the first place.
			const auto now_utc = Wt::WDateTime::currentDateTime();

			// The contact digest goes to a team address, which has no
			// preferences of its own — so it uses the configured time rather
			// than a per-recipient one. Part D's per-member times use the same
			// is_due rule with a preference read per recipient.
			const auto at = minutes_from_midnight(m_config.contact_digest_at);
			if(at.has_value() && !m_config.contact_notify_to.empty())
			{
				const auto watermark = q.digest_watermark(m_config.contact_notify_to);

				if(!watermark.has_value())
				{
					// nullopt is not the epoch — a new recipient is owed
					// their next digest, not every message the site has ever
					// recorded (which submissions_since(all, nullopt) would
					// otherwise return in full). Stamp now and let the next
					// tick report whatever arrives after this instant.
					q.set_digest_watermark(m_config.contact_notify_to, now_utc);
				}
				else
				{
					// Watermarks are stored as UTC instants; converted to
					// local ONLY here, for the time-of-day comparison. Never
					// pass a local value to submissions_since() below, which
					// compares against received_at — a genuine UTC instant.
					const auto now_local       = to_local(now_utc, m_config.digest_timezone);
					const auto watermark_local = to_local(*watermark, m_config.digest_timezone);

					if(is_due(now_local, *at, watermark_local))
					{
						contact_db submissions{m_db_path};
						const auto since = submissions_since(submissions.list_submissions(false), watermark);
						const auto composed =
						  // The site's default format, always: the address is
						  // the team's, not one account with a setting.
						  compose_contact_digest(since, m_config.contact_notify_to, m_site_url, m_config.digest_timezone,
						                         display::date_format{});

						// The digest and its watermark in one write
						// (enqueue_digest): queued without the watermark
						// moving, the next tick would queue it again.
						if(composed.has_value())
						{
							q.enqueue_digest(*composed, m_config.contact_notify_to, now_utc);
						}
						else
						{
							// Advanced even when nothing was composed.
							// Otherwise a quiet week leaves the recipient
							// permanently "due", and every tick rebuilds an
							// empty digest for nothing.
							q.set_digest_watermark(m_config.contact_notify_to, now_utc);
						}
					}
				}
			}

			// Per-member task digests. Deliberately after the contact half and
			// before the drain: whatever is enqueued here goes out on this
			// same tick rather than waiting fifteen minutes for the next one.
			if(m_task_digest_source)
			{
				const auto& zone = m_config.digest_timezone;
				// The instant read at the top of this tick, converted — not a
				// second reading of the clock. Reading it twice is what let a
				// stamped watermark end up in a different clock base from the
				// comparison that guards it.
				const auto now_local = to_local(now_utc, zone);

				// The question the source cannot answer for itself: it is an
				// adapter over task_db and user_db, and neither the clock nor
				// the watermark table is anywhere near it. Handing it in — as
				// opposed to filtering the finished list below — is what stops
				// a member's whole watch list being scanned on ticks before
				// their chosen time and on ticks after a digest has gone out
				// to them, including the extra ones send_now() provokes when
				// somebody asks for a password-reset link. It does not save
				// the scan for a member who is due and has nothing unread —
				// see the empty-digest branch below, which deliberately leaves
				// their watermark unadvanced.
				//
				// now_local and zone are captured BY VALUE — a WDateTime and a
				// std::string, both cheap — so a copy of this closure that
				// outlived the tick would still read the right instant rather
				// than a dangling one. q stays by reference because a queue is
				// not copyable; what keeps that safe is the contract on
				// digest_due_predicate (called on this thread, during this
				// call, never stored), not the capture list.
				const digest_due_predicate due = [&q, now_local, zone](const std::string& address, int digest_at_minutes) {
					const auto stored = q.digest_watermark(task_watermark_key(address));
					// Stored as a UTC instant, compared as local: is_due takes a
					// wall-clock time of day, and handing it a raw UTC watermark
					// against a local `now` is exactly the mix that let a digest
					// re-report what the previous one already covered.
					const std::optional<Wt::WDateTime> watermark_local =
					  stored.has_value() ? std::optional<Wt::WDateTime>{to_local(*stored, zone)} : std::nullopt;
					return is_due(now_local, digest_at_minutes, watermark_local);
				};

				// Its own try, and NOT the outer one: building this list opens
				// a task_db and a user_db of its own, which runs the migrator,
				// so a throw here is a real possibility rather than a
				// hypothetical one. Left to the outer catch it would skip
				// sender::drain_once() entirely, and an immediate message — a
				// password reset somebody is waiting on — would sit in the
				// outbox another fifteen minutes for a reason that has nothing
				// to do with it.
				std::vector<task_digest_recipient> recipients;
				try
				{
					recipients = m_task_digest_source(due);
				}
				catch(const std::exception& e)
				{
					std::cerr << "mail: building the task digest list failed: " << e.what() << "\n";
				}

				for(const auto& r: recipients)
				{
					// Each recipient in its own try: one bad address, or one
					// corrupt row, must not stop everyone after it in the list
					// from being mailed.
					try
					{
						const auto key = task_watermark_key(r.address);

						// Kept, though the source was given `due` above and a
						// well-behaved one returns only recipients it said yes
						// to. It is not redundant work of the expensive kind:
						// this is one indexed row read for a member already
						// known to be owed a digest, against the watch-list
						// scan the predicate saves for everyone who is not. And
						// it is the only thing standing between an injected
						// source that ignores the predicate — every fake in
						// tests/test_mail_service.cpp does — and four digests
						// an hour. The two agree by construction: `due` closes
						// over the same now_local and the same q as this does.
						if(!due(r.address, r.digest_at_minutes))
						{
							continue;
						}

						const auto composed = compose_task_digest(r.items, r.address, m_site_url, zone, r.formats);
						if(!composed.has_value())
						{
							// Nothing unread. The watermark is deliberately
							// NOT advanced: advancing it here would mean the
							// items that arrive later today are treated as
							// already covered by a digest that was never sent.
							//
							// Unlike the contact half, that costs nothing —
							// a task digest's contents are bounded by the
							// member's read marks, not by "every row since the
							// watermark", so a member who is never due-and-
							// empty-then-busy is not at risk of one enormous
							// first mail.
							continue;
						}

						// One write: see the contact half above.
						q.enqueue_digest(*composed, key, now_utc);
					}
					catch(const std::exception& e)
					{
						std::cerr << "mail: task digest for one recipient failed: " << e.what() << "\n";
					}
				}
			}

			smtp_transport transport{m_config};
			// should_stop lets a shutdown mid-drain bail out between
			// messages rather than block on a dead SMTP host's connect for
			// each one — see sender.hpp. Deliberately m_stopping, not
			// m_running: m_running is false for the whole duration of any
			// direct tick_now() call (it is only ever true while the loop
			// thread runs), so using it here made a direct call's drain
			// give up after its very first message — silently defeating the
			// seam tick_now() is documented as being.
			sender s{q, transport, 5, [this] { return m_stopping.load(); }};
			s.drain_once();
		}
		catch(const std::exception& e)
		{
			// The loop must outlive one bad pass. A locked database or a
			// malformed row should cost this tick, not every message from now
			// until the next restart.
			std::cerr << "mail: tick failed: " << e.what() << "\n";
		}
	}

	void service::set_task_digest_source(
	  std::function<std::vector<task_digest_recipient>(const digest_due_predicate&)> source)
	{
		m_task_digest_source = std::move(source);
	}

	void service::send_now(const message& m)
	{
		if(!m_config.configured())
		{
			return;
		}

		// Deliberately NOT m_queue, and NOT m_tick_mutex. tick_now() holds
		// m_tick_mutex across the whole of sender::drain_once(), which can
		// perform up to 25 blocking Wt::Mail::Client sends with no timeout —
		// when the configured host is unreachable, that is minutes. This
		// function runs on a request thread (a member pressing Save), and
		// sharing m_tick_mutex here would make their page hang behind
		// whatever the drain is doing, exactly the failure the queue-and-
		// return design exists to prevent. A queue of its own — opened,
		// written to, and destructed within this call — touches no state the
		// drain holds a lock on, so it cannot be blocked by one in progress.
		{
			queue q{m_db_path};
			q.enqueue(m);
		}
		wake();
	}

	void service::wake()
	{
		if(!m_config.configured())
		{
			return;
		}
		{
			// Under m_wake_mutex — the mutex the loop actually waits on, NOT
			// m_tick_mutex above: a flag stored outside it can be set between
			// the loop's predicate check and its wait, and the notify then
			// lands on a thread that is not yet waiting.
			std::lock_guard<std::mutex> lock{m_wake_mutex};
			m_wake_requested = true;
		}
		m_wake.notify_all();
	}
} // namespace mail
