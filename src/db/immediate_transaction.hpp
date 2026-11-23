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
		immediate_transaction(passkey, Wt::Dbo::Session& session): m_session{session}, m_transaction{session} {}

		// Non-copyable and non-movable: it owns a Wt::Dbo::Transaction, whose
		// lifetime IS the database transaction. Moving one would make it
		// possible to end the transaction somewhere other than where it was
		// begun, which is the property this type exists to remove.
		immediate_transaction(const immediate_transaction&)            = delete;
		immediate_transaction& operator=(const immediate_transaction&) = delete;
		immediate_transaction(immediate_transaction&&)                 = delete;
		immediate_transaction& operator=(immediate_transaction&&)      = delete;
		~immediate_transaction()                                       = default;

		// Rolls back on destruction unless this is called, exactly as a bare
		// Wt::Dbo::Transaction does.
		void commit() { m_transaction.commit(); }

		// The session, for the (many) calls that still need to name it.
		Wt::Dbo::Session& session() { return m_session; }

	private:
		Wt::Dbo::Session&    m_session;
		Wt::Dbo::Transaction m_transaction;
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
		return std::optional<immediate_transaction>{std::in_place, immediate_transaction::passkey{}, session};
	}
} // namespace db
