#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "mail/config.hpp"
#include "mail/mail_queue.hpp"
#include "mail/sender.hpp"
#include "mail/smtp_transport.hpp"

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

		// One pass, on the calling thread. The seam a test drives instead of
		// waiting fifteen minutes for a thread to wake up.
		void tick_now();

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
		std::thread             m_thread;
		std::mutex              m_wake_mutex;
		std::condition_variable m_wake;
	};
} // namespace mail
