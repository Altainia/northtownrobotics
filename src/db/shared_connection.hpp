#pragma once

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>

#include <sys/stat.h>

#include <cerrno>

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "db/immediate_sqlite3.hpp"
#include "db/immediate_transaction.hpp"

// One Wt::Dbo::Session and connection per (database, domain) per thread
// (spec 2026-12-11-shared-connections-design.md).
//
// Every Wt session used to make all ten stores, each opening its own
// immediate_sqlite3: about thirty open files per visitor, whatever the
// visitor read, and a visitor without JavaScript keeps them for the whole
// session timeout. The live site ran out of files at about a hundred
// sessions. Now a store object is per session and opens nothing of its own:
// it borrows the current thread's session for its domain, opened the first
// time that thread asks and kept for the thread's life. Every Wt event runs
// on one of Wt's pool threads, so the count is bounded by threads × domains,
// never by sessions.
//
// What makes it safe, and what must stay true:
//  - A session and its connection are only ever used by the thread that
//    owns them (thread_local below). No pool is shared between threads.
//  - Nothing keeps a Wt::Dbo::ptr, collection, query or open Transaction from
//    one call to the next: every store method opens and closes its own
//    transaction, and a transaction_scope begins and ends in one call chain
//    on one thread. A transaction left open would be the next visitor's on
//    that thread.
//  - Two store objects of one domain on one thread are one connection, so a
//    write through one inside the other's open transaction nests in it (and
//    a guarded write refuses as nested) where it used to wait on a second
//    connection's lock and fail with SQLITE_BUSY after the busy timeout.
//  - Write-lock-first is unchanged: request_immediate_next_transaction marks
//    this connection, which is the one the next Transaction on this session
//    takes, on this thread.
namespace db
{
	struct domain_connection
	{
		Wt::Dbo::Session session;
		// Non-owning: `session` owns it.
		immediate_sqlite3* conn{nullptr};
		// content_db's "a transaction_scope is open", which belongs to the
		// connection a scope holds, not to one of the store objects that
		// share it.
		bool scope_open{false};
		// The file opened, so a store constructed after the file was replaced
		// (a test that deletes and recreates its database) opens the new one.
		dev_t device{0};
		ino_t inode{0};
	};

	// Connects, maps and migrates the session (db::open_domain), and creates
	// the domain's indexes: what a store's constructor used to do. Called once
	// per thread per (database, key), on that thread.
	using domain_opener = std::function<void(Wt::Dbo::Session&, std::unique_ptr<immediate_sqlite3>)>;

	namespace detail
	{
		inline std::atomic<long long>& opened_total()
		{
			static std::atomic<long long> count{0};
			return count;
		}

		// (database, key) → a slot number, the same on every thread.
		inline std::size_t slot_for(const std::string& path, const std::string& key)
		{
			static std::mutex                                   lock;
			static std::unordered_map<std::string, std::size_t> slots;
			const std::lock_guard                               held{lock};
			auto                                                name = path;
			name.push_back('\0');
			name += key;
			const auto [at, added] = slots.try_emplace(std::move(name), slots.size());
			return at->second;
		}

		inline std::vector<std::unique_ptr<domain_connection>>& thread_slots()
		{
			thread_local std::vector<std::unique_ptr<domain_connection>> slots;
			return slots;
		}

		// Whether the file `c` opened is no longer the one at `path`: another
		// file is there now, or none is (a test deleting its database between
		// Catch2 sections; a connection kept on the unlinked file can only
		// answer "attempt to write a readonly database"). A stat that fails
		// any other way (EACCES, EIO) is no evidence, and keeps the connection.
		inline bool replaced(const domain_connection& c, const std::string& path)
		{
			struct stat now{};
			if(::stat(path.c_str(), &now) != 0)
			{
				return errno == ENOENT;
			}
			return now.st_dev != c.device || now.st_ino != c.inode;
		}
	} // namespace detail

	// How many shared connections this thread holds open.
	inline std::size_t shared_connections_on_this_thread()
	{
		std::size_t n = 0;
		for(const auto& c: detail::thread_slots())
		{
			n += c ? 1 : 0;
		}
		return n;
	}

	// How many shared connections the process has ever opened, every thread.
	inline long long shared_connections_opened()
	{
		return detail::opened_total().load();
	}

	// Puts this thread's sessions back to rest between events: called at the
	// start of every Wt event (northtown_app::notify), every mounted
	// resource's request and every pass of the mail thread, before any store
	// is used.
	//
	// A write whose commit throws leaves its modified objects queued in the
	// session (Wt's rollback keeps them dirty), and an immediate request whose
	// transaction never reached the database leaves the flag set. Both belong
	// to the event that failed; with one session per thread the next event,
	// often another visitor's, would flush the failed write (and fail again,
	// for good, on a constraint) or take the write lock for a read. Each slot
	// with no transaction open forgets both (through rollback_and_forget,
	// which db::forget_failed_write wraps: the one way this codebase drops a
	// failed write's queue); a slot that cannot is closed, and
	// reopens at its next use. Never from get(): a Dbo transaction reaches the
	// connection only at its first statement, so in_transaction() is false
	// inside a live Transaction that has not yet run one.
	inline void settle_this_thread() noexcept
	{
		for(auto& slot: detail::thread_slots())
		{
			if(!slot || slot->conn->in_transaction())
			{
				continue;
			}
			try
			{
				slot->conn->clear_immediate_request();
				// forget_failed_write's own way (rollback_and_forget over a
				// transaction of its own), never a bare discardUnflushed(): a
				// new add() a failed flush left queued behind the object
				// that failed is in the session's dirty set, where no
				// re-read reaches it, and the next transaction would write
				// it. Flushed inside a transaction that is rolled back, it
				// is gone; with nothing queued no statement runs, and the
				// transaction never reaches the database.
				Wt::Dbo::Transaction t{slot->session};
				rollback_and_forget(t, slot->session);
			}
			catch(...)
			{
				slot.reset();
			}
		}
	}

	// A store's handle on its domain's connection: per store object, holding
	// nothing open itself.
	class shared_domain
	{
	public:
		// Opens on the constructing thread at once, so a bad database (one
		// stamped above this build) still fails where the store is made:
		// startup's `fatal:`, not a visitor's session.
		shared_domain(std::string path, const std::string& key, domain_opener open):
		  m_path{std::move(path)}, m_open{std::move(open)}
		{
			// ":memory:" is a new database per connection, which every test
			// that made a store on it relied on: such a store keeps its own,
			// as every store once did, and shares nothing.
			if(m_path == ":memory:")
			{
				m_own = make_connection();
				return;
			}
			m_slot      = detail::slot_for(m_path, key);
			auto& slots = detail::thread_slots();
			if(m_slot < slots.size() && slots[m_slot] && !slots[m_slot]->conn->in_transaction() &&
			   detail::replaced(*slots[m_slot], m_path))
			{
				slots[m_slot].reset();
			}
			(void)get();
		}

		domain_connection& get() const
		{
			if(m_own)
			{
				return *m_own;
			}
			auto& slots = detail::thread_slots();
			if(m_slot < slots.size() && slots[m_slot])
			{
				return *slots[m_slot];
			}
			return open_here(slots);
		}

		Wt::Dbo::Session&  dbo() const { return get().session; }
		immediate_sqlite3& conn() const { return *get().conn; }

	private:
		std::unique_ptr<domain_connection> make_connection() const
		{
			auto made       = std::make_unique<domain_connection>();
			auto connection = std::make_unique<immediate_sqlite3>(m_path);
			made->conn      = connection.get();
			m_open(made->session, std::move(connection));
			return made;
		}

		domain_connection& open_here(std::vector<std::unique_ptr<domain_connection>>& slots) const
		{
			auto        made = make_connection();
			struct stat file{};
			if(::stat(m_path.c_str(), &file) == 0)
			{
				made->device = file.st_dev;
				made->inode  = file.st_ino;
			}
			if(slots.size() <= m_slot)
			{
				slots.resize(m_slot + 1);
			}
			slots[m_slot] = std::move(made);
			++detail::opened_total();
			return *slots[m_slot];
		}

		std::string                        m_path;
		domain_opener                      m_open;
		std::size_t                        m_slot{0};
		std::unique_ptr<domain_connection> m_own;
	};
} // namespace db
