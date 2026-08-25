#include "mail/mail_service.hpp"

#include <chrono>
#include <iostream>
#include <utility>

#include "contact/contact_db.hpp"
#include "mail/contact_digest.hpp"
#include "mail/scheduler.hpp"

namespace mail
{
	service::service(config cfg, std::string db_path, std::string site_url):
	  m_config{std::move(cfg)},
	  m_db_path{std::move(db_path)},
	  m_site_url{std::move(site_url)}
	{
	}

	service::~service() { stop(); }

	void service::start()
	{
		if(!m_config.configured())
		{
			// Said once, at startup, so an operator who expected mail can see
			// why there is none — and said as information, not as an error,
			// because running without mail is a supported way to run.
			std::cout << "mail: no SMTP host configured; outbound email is disabled\n";
			return;
		}
		if(m_running)
		{
			return;
		}

		m_running = true;
		m_thread  = std::thread{[this] { loop(); }};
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
			m_running = false;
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
			tick_now();

			// Waits on the condition variable rather than sleeping, so stop()
			// returns promptly instead of after up to fifteen minutes. A
			// shutdown that hangs for a quarter of an hour looks exactly like
			// a crash to whoever is watching it.
			std::unique_lock<std::mutex> lock{m_wake_mutex};
			m_wake.wait_for(lock, std::chrono::minutes{tick_minutes}, [this] { return !m_running; });
		}
	}

	void service::tick_now()
	{
		if(!m_config.configured())
		{
			return;
		}

		try
		{
			queue q{m_db_path};

			// The contact digest goes to a team address, which has no
			// preferences of its own — so it uses the configured time rather
			// than a per-recipient one. Part D's per-member times use the same
			// is_due rule with a preference read per recipient.
			const auto at = minutes_from_midnight(m_config.contact_digest_at);
			if(at.has_value() && !m_config.contact_notify_to.empty())
			{
				const auto now       = local_now(m_config.digest_timezone);
				const auto watermark = q.digest_watermark(m_config.contact_notify_to);

				if(is_due(now, *at, watermark))
				{
					contact_db submissions{m_db_path};
					const auto since = submissions_since(submissions.list_submissions(false), watermark);
					const auto composed = compose_contact_digest(since, m_config.contact_notify_to, m_site_url);

					if(composed.has_value())
					{
						q.enqueue(*composed);
					}

					// Advanced even when nothing was composed. Otherwise a
					// quiet week leaves the recipient permanently "due", and
					// every tick rebuilds an empty digest for nothing.
					q.set_digest_watermark(m_config.contact_notify_to, now);
				}
			}

			smtp_transport transport{m_config};
			sender         s{q, transport};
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
} // namespace mail
