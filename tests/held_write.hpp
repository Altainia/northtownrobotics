#pragma once

#include <Wt/Dbo/Call.h>
#include <Wt/Dbo/Query.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <atomic>
#include <chrono>
#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <thread>

// Runs `write` on a thread of its own while another session holds the
// database's write lock (an uncommitted write), releases the lock `hold`
// later (200 ms unless asked), and reports what the write did. A hold longer
// than db::busy_timeout_ms is how a test sees a writer that gives up waiting.
// A write that reads first under a deferred BEGIN cannot promote its read
// lock while the other session holds the write lock, and SQLite answers
// SQLITE_BUSY ("database is locked") at once — the session-ending exception
// db::read_then_write exists to prevent.
// The thread only records; the caller asserts after this returns, because
// Catch2's assertions are not thread-safe.
struct held_write_outcome
{
	bool        threw{false};
	std::string what;
};

inline held_write_outcome run_under_held_write(const std::string&           db_path,
                                               const std::function<void()>& write,
                                               std::chrono::milliseconds    hold = std::chrono::milliseconds{200})
{
	Wt::Dbo::Session other;
	other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
	Wt::Dbo::Transaction held{other};
	other.execute("create table if not exists held_write_probe (x integer)");
	other.execute("insert into held_write_probe (x) values (1)");

	held_write_outcome outcome;
	std::atomic<bool>  started{false};
	std::thread        writer{[&] {
		started.store(true, std::memory_order_release);
		try
		{
			write();
		}
		catch(const std::exception& e)
		{
			outcome.threw = true;
			outcome.what  = e.what();
		}
		catch(...)
		{
			outcome.threw = true;
			outcome.what  = "non-std::exception";
		}
	}};
	while(!started.load(std::memory_order_acquire))
	{
		std::this_thread::yield();
	}
	std::this_thread::sleep_for(hold);
	held.commit();
	writer.join();
	return outcome;
}

// As run_under_held_write, but the other session holds only a READ: a
// deferred transaction that has read, so SQLite's SHARED lock, released
// `hold` later. A writer takes its write lock (BEGIN IMMEDIATE) and writes
// beside it, and only its COMMIT, which needs the exclusive lock, waits; past
// db::busy_timeout_ms the COMMIT fails with SQLITE_BUSY after every statement
// of the write has run. That is a failure at commit, not at BEGIN, which is
// the case where the session already holds flushed changes.
inline held_write_outcome run_under_held_read(const std::string&           db_path,
                                              const std::function<void()>& write,
                                              std::chrono::milliseconds    hold)
{
	Wt::Dbo::Session other;
	other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
	Wt::Dbo::Transaction held{other};
	other.query<int>("select count(*) from sqlite_master").resultValue();

	held_write_outcome outcome;
	std::atomic<bool>  started{false};
	std::thread        writer{[&] {
		started.store(true, std::memory_order_release);
		try
		{
			write();
		}
		catch(const std::exception& e)
		{
			outcome.threw = true;
			outcome.what  = e.what();
		}
		catch(...)
		{
			outcome.threw = true;
			outcome.what  = "non-std::exception";
		}
	}};
	while(!started.load(std::memory_order_acquire))
	{
		std::this_thread::yield();
	}
	std::this_thread::sleep_for(hold);
	held.commit();
	writer.join();
	return outcome;
}
