#pragma once

#include <Wt/Dbo/backend/Sqlite3.h>

#include <string>

// A Wt::Dbo::backend::Sqlite3 connection that can be told, for exactly the
// next transaction it opens, to issue "BEGIN IMMEDIATE" instead of Wt::Dbo's
// default deferred BEGIN.
//
// Wt::Dbo::Transaction always issues a plain (deferred) "begin transaction"
// (Sqlite3::startTransaction(), see the vendored Wt source). A deferred
// transaction takes no lock at BEGIN, and a read inside it takes only a
// SHARED lock, which any number of connections may hold at once. A
// check-then-write sequence run this way — read some state, decide, then
// write based on what was read — lets two connections both read the same
// state before either commits. SQLite's own busy timeout only delays the
// second writer's commit; it does not make it re-read, so the staleness
// survives the delay.
//
// BEGIN IMMEDIATE closes that window by acquiring a RESERVED lock at the
// START of the transaction rather than on first write. Only one connection
// can hold RESERVED at a time, so a second caller's BEGIN IMMEDIATE blocks on
// the first caller's entire transaction — read, decide, write and commit —
// rather than racing partway through it.
//
// Session::execute() cannot be used to slip "BEGIN IMMEDIATE" in ahead of
// Wt::Dbo's own deferred BEGIN: Session::getStatement() calls
// connection(true) — which itself opens the transaction — before the raw SQL
// is even prepared, so by the time a raw statement would run, Dbo's own
// deferred BEGIN has already gone first. Overriding startTransaction() is the
// only seam that lets a caller choose IMMEDIATE for one call.
//
// The override is one-shot and off by default: every ordinary transaction on
// this connection keeps the cheaper deferred BEGIN, and only a caller that
// explicitly asks via request_immediate_next_transaction() pays for the
// write lock.
//
// It also tracks whether a backend transaction is currently open, which is
// what lets a caller refuse to request IMMEDIATE from inside a transaction
// that is already open (BEGIN IMMEDIATE cannot be slipped in after a
// transaction has already started deferred). Note what is deliberately NOT
// done: no depth counting inside startTransaction(). Wt::Dbo treats several
// Wt::Dbo::Transaction objects on one session as nested and only the
// outermost ever reaches the connection (Wt/Dbo/Transaction.C,
// Transaction::Impl::open()), so a nested Transaction never calls
// startTransaction() and counting there could not see it. That is also
// exactly why the one-shot flag must be cleared on both commit and rollback:
// startTransaction / commitTransaction / rollbackTransaction are each called
// once per OUTERMOST transaction, so a single bool tracks that reliably.
//
// That same fact is what makes transactions_opened() meaningful, and it is
// NOT the depth counting ruled out above: because a nested Wt::Dbo
// Transaction never reaches this class, the counter counts OUTERMOST
// transactions and nothing else. Which is precisely the question a test
// wants to ask of a method that must write several rows as one fact -- did
// this call open one transaction, or two? Two means a window in which the
// first half is durable and the second has not happened, and for a write
// with no undo (task_db::remove_attachment: a row deleted and a file
// unlinked, permanently) that window is the whole correctness argument.
namespace db
{
	// How long a connection waits for another's write lock before SQLite
	// gives up with SQLITE_BUSY ("database is locked"). Wt's Sqlite3 sets
	// 1000 ms (Sqlite3.C, init()), which a full e2e run's load can outlast
	// even for a BEGIN IMMEDIATE that is waiting correctly; an exception
	// there is fatal to the Wt session. Every connection this site opens
	// is an immediate_sqlite3 (db::open_domain makes one for a path), so
	// this constructor is the one place it is set.
	inline constexpr int busy_timeout_ms = 5000;

	class immediate_sqlite3 final: public Wt::Dbo::backend::Sqlite3
	{
	public:
		explicit immediate_sqlite3(const std::string& db): Wt::Dbo::backend::Sqlite3(db)
		{
			executeSql("pragma busy_timeout = " + std::to_string(busy_timeout_ms));
		}

		void startTransaction() override
		{
			m_in_transaction = true;
			++m_transactions_opened;
			if(m_next_is_immediate)
			{
				m_next_is_immediate  = false;
				m_last_was_immediate = true;
				executeSql("begin immediate transaction");
				return;
			}
			m_last_was_immediate = false;
			Wt::Dbo::backend::Sqlite3::startTransaction();
		}

		void commitTransaction() override
		{
			// Cleared before delegating, not after: if the commit throws, the
			// transaction is over as far as this connection is concerned, and
			// leaving the flag set would make every later call believe it was
			// nested.
			m_in_transaction = false;
			Wt::Dbo::backend::Sqlite3::commitTransaction();
		}

		void rollbackTransaction() override
		{
			// Same ordering, and it matters more here: a BEGIN IMMEDIATE that
			// lost the write lock throws out of startTransaction(), and the
			// rollback Wt then issues fails too ("no transaction is active").
			// The flag must still come back down.
			m_in_transaction = false;
			Wt::Dbo::backend::Sqlite3::rollbackTransaction();
		}

		// Callers ask BEFORE opening their transaction. Returning false is
		// what lets a caller refuse to act rather than run its guard under a
		// transaction that is already open (deferred, and therefore already
		// past the point where the write lock could have been taken first).
		bool request_immediate_next_transaction()
		{
			if(m_in_transaction)
			{
				return false;
			}
			m_next_is_immediate = true;
			return true;
		}

		// Withdraws a request no transaction took up (db::settle_this_thread,
		// between events).
		void clear_immediate_request() { m_next_is_immediate = false; }

		bool in_transaction() const { return m_in_transaction; }
		bool pending_immediate_request() const { return m_next_is_immediate; }
		bool last_transaction_was_immediate() const { return m_last_was_immediate; }

		// How many OUTERMOST transactions this connection has ever opened.
		// Monotonic and never reset: a test takes the delta across the one
		// call it is interrogating. See the header comment for why a nested
		// transaction cannot inflate this.
		long long transactions_opened() const { return m_transactions_opened; }

	private:
		bool      m_next_is_immediate{false};
		bool      m_last_was_immediate{false};
		bool      m_in_transaction{false};
		long long m_transactions_opened{0};
	};
} // namespace db
