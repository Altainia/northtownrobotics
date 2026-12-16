#pragma once

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>

#include <memory>
#include <optional>
#include <utility>

#include "db/immediate_sqlite3.hpp"

// A transaction that has already taken SQLite's write lock, or nothing at all.
//
// db::immediate_sqlite3 is careful, well-documented work, but its usage
// protocol was not enforced by its type. Eight call sites wrote this out:
//
//     if(!m_conn->request_immediate_next_transaction())
//     {
//         return std::unexpected{task_error::nested_transaction};
//     }
//     Wt::Dbo::Transaction t{m_dbo};
//
// Omitting the guard does not crash and does not fail a test. It leaves a
// read-compare-write running under a plain deferred transaction, which takes
// no lock at BEGIN — which is precisely the lost-update window
// immediate_sqlite3 exists to close, and it only ever shows under two sessions
// racing. A pair of lines whose absence is invisible is a pair of lines that
// belongs inside a type.
//
// begin() returns nullopt when the connection is ALREADY inside a transaction,
// because BEGIN IMMEDIATE cannot be slipped in after a deferred BEGIN has
// gone first. Callers turn that into their own domain's refusal
// (tasks::task_error::nested_transaction, and revision_db's bare 0) — which is
// why this returns std::optional and never an std::expected carrying somebody
// else's error enum.
namespace db
{
	// immediate_transaction::rollback and read_then_write::rollback: flush
	// what is queued (best effort), roll back, then forget the session's
	// cached changes. See immediate_transaction::rollback.
	//
	// discardUnflushed() deletes the C object behind every loaded ptr (it is
	// read again at the next access), so a C& or C* taken from a ptr before
	// this call (operator*, operator->, modify()) dangles after it: hold
	// ptrs, never references, across a rollback.
	//
	// A failed flush stops at the object that failed and leaves every object
	// queued after it, which discardUnflushed() does not drop when it is a
	// new add(): the flush is repeated, each failure taking its object out of
	// the queue, until one goes through (or flush_passes have failed), so
	// everything queued is inside the transaction its rollback undoes.
	inline constexpr int flush_passes = 64;

	inline void rollback_and_forget(Wt::Dbo::Transaction& transaction, Wt::Dbo::Session& session) noexcept
	{
		for(int pass = 0; pass < flush_passes; ++pass)
		{
			try
			{
				session.flush();
				break;
			}
			catch(...)
			{
				// That object is out of the queue; flush what follows it.
			}
		}
		try
		{
			transaction.rollback();
		}
		catch(...)
		{
			// Already inactive (a commit that threw): nothing left to undo.
		}
		try
		{
			session.discardUnflushed();
		}
		catch(...)
		{
			// Nothing more to drop.
		}
	}

	// After a write that failed: drops what the session still has queued for
	// it, so no later query, in this event or the next, writes it. With no
	// transaction open (the failed write's own has ended) that is
	// rollback_and_forget over a transaction of its own: what is queued is
	// flushed into it and rolled back, then every loaded object re-read, which
	// also reaches a new object a failed flush left queued behind the one
	// that failed (a bare discardUnflushed() re-reads only persisted objects,
	// and leaves that one for the next flush). Inside a caller's transaction
	// it only re-reads: rolling back would end the caller's transaction, whose
	// own end (a guard's rollback) forgets the rest. Never throws.
	inline void forget_failed_write(Wt::Dbo::Session& session) noexcept
	{
		try
		{
			if(session.transactionCount() == 0)
			{
				Wt::Dbo::Transaction t{session};
				rollback_and_forget(t, session);
				return;
			}
			session.discardUnflushed();
		}
		catch(...)
		{
			// Nothing more to drop.
		}
	}

	class immediate_transaction
	{
		// Only begin_immediate can name this, so only begin_immediate can
		// construct one — while the constructor itself stays public, which is
		// what lets std::optional build it in place despite the type being
		// immovable. The guard cannot be skipped by constructing directly.
		struct passkey
		{
			explicit passkey() = default;
		};
		friend std::optional<immediate_transaction> begin_immediate(immediate_sqlite3&, Wt::Dbo::Session&);

	public:
		immediate_transaction(passkey, immediate_sqlite3& connection, Wt::Dbo::Session& session):
		  m_connection{connection}, m_session{session}, m_transaction{std::in_place, session}
		{
		}
		// Non-copyable and non-movable: it owns a Wt::Dbo::Transaction, whose
		// lifetime IS the database transaction. Moving one would make it
		// possible to end the transaction somewhere other than where it was
		// begun, which is the property this type exists to remove.
		immediate_transaction(const immediate_transaction&)            = delete;
		immediate_transaction& operator=(const immediate_transaction&) = delete;
		immediate_transaction(immediate_transaction&&)                 = delete;
		immediate_transaction& operator=(immediate_transaction&&)      = delete;
		// A guard that ended before its first statement never reached the
		// database (Wt::Dbo begins lazily), so its request is still set: it
		// goes with the guard, or the next transaction on this connection,
		// another visitor's read on a shared connection, would take the write
		// lock. Cleared only once the transaction has ended (its end may run
		// the first statement, a flush, which must still BEGIN IMMEDIATE).
		~immediate_transaction()
		{
			m_transaction.reset();
			m_connection.clear_immediate_request();
		}

		// A bare Wt::Dbo::Transaction COMMITS on destruction when no exception
		// is in flight, and so does this: a refusal that returns after writing
		// must call rollback(), or what it wrote is kept.
		void commit()
		{
			m_transaction->commit();
			m_connection.clear_immediate_request();
		}

		// Undoes every write made through the session since the transaction
		// began, flushed or not, in the database AND in the session's cache:
		// what is still queued is flushed first (best effort), so that a
		// new object add()ed and never flushed is inside the transaction and
		// pruned by its rollback; then the database rolls back; then
		// discardUnflushed() re-reads every loaded object, because Wt::Dbo
		// marks a rolled-back modify() as needing a save again
		// (MetaDbo::doTransactionDone) and the session's next transaction
		// would otherwise write it anyway. When that first flush fails too
		// (the caller's own flush failing is often why it rolls back), a
		// never-flushed add() never reaches the database at all: it is not
		// pruned by the rollback but dropped from the session's queue by
		// discardUnflushed(), and its ptr stays a new, unsaved object that
		// nothing writes unless it is add()ed again. Either way the database
		// holds none of it. References taken from a ptr dangle afterwards
		// (rollback_and_forget says why). Never throws.
		void rollback()
		{
			db::rollback_and_forget(*m_transaction, m_session);
			m_connection.clear_immediate_request();
		}

		// The session, for the (many) calls that still need to name it.
		Wt::Dbo::Session& session() { return m_session; }

	private:
		immediate_sqlite3&                  m_connection;
		Wt::Dbo::Session&                   m_session;
		std::optional<Wt::Dbo::Transaction> m_transaction;
	};

	// Ask for the write lock, then open the transaction. Both, in that order,
	// or neither — see the header comment for why the order is not negotiable.
	inline std::optional<immediate_transaction> begin_immediate(immediate_sqlite3& connection,
	                                                            Wt::Dbo::Session&  session)
	{
		if(!connection.request_immediate_next_transaction())
		{
			return std::nullopt;
		}
		// in_place, because immediate_transaction is deliberately immovable:
		// optional's converting constructor would need a move.
		return std::optional<immediate_transaction>{std::in_place, immediate_transaction::passkey{}, connection,
		                                            session};
	}

	// The transaction of a write that reads first and has no refusal of its
	// own to give when a transaction is already open (an upsert, a
	// check-then-insert, a find-then-delete). Under a deferred BEGIN the read
	// takes a SHARED lock, and the write after it must promote that lock
	// while another session may hold the write lock; SQLite answers that with
	// SQLITE_BUSY ("database is locked") at once instead of waiting, because
	// waiting could deadlock, and the exception is fatal to the Wt session.
	// This takes the write lock first (BEGIN IMMEDIATE), so the call waits
	// out busy_timeout_ms like any writer. Inside a caller's own transaction
	// it rides that one, as a nested Wt::Dbo::Transaction always has. Built
	// in place: an immediate_transaction cannot be moved.
	struct read_then_write
	{
		read_then_write(immediate_sqlite3& connection, Wt::Dbo::Session& session):
		  immediate{begin_immediate(connection, session)}
		{
			if(!immediate)
			{
				nested.emplace(session);
			}
		}

		void commit()
		{
			if(immediate)
			{
				immediate->commit();
			}
			else
			{
				nested->commit();
			}
		}

		// Undoes what was written, for a refusal found after a write (the
		// destructor would commit it): exactly what
		// immediate_transaction::rollback undoes, in the database and in the
		// session's cache. In the nested case (inside a caller's own
		// transaction) it ends the caller's SHARED transaction: everything the
		// caller wrote before is rolled back too, and the caller's later
		// commit() returns false. Never throws.
		void rollback()
		{
			if(immediate)
			{
				immediate->rollback();
			}
			else
			{
				rollback_and_forget(*nested, nested->session());
			}
		}

		std::optional<immediate_transaction> immediate;
		std::optional<Wt::Dbo::Transaction>  nested;
	};
} // namespace db
