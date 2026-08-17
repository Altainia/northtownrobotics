#pragma once

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>

#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "db/immediate_sqlite3.hpp"
#include "task.hpp"

namespace tasks
{
	// Why a write failed. `stale` is the whole point of this sub-project's
	// concurrency position: it means someone else wrote first, and the caller
	// must show that rather than overwrite it.
	enum class task_error
	{
		none,
		not_found,
		stale,
		// The caller already holds a transaction on this session, so
		// BEGIN IMMEDIATE cannot be requested and the read-compare-write
		// would run unprotected. Call these at the top level.
		nested_transaction,
		invalid_status,
	};

	// The outcome of a refused write: what the row looks like NOW, so the
	// caller can show the truth instead of a bare failure.
	struct write_conflict
	{
		task_entry current;
	};

	// The only class that touches the tasks tables.
	class task_db
	{
	public:
		explicit task_db(const std::string& db_path);

		// ── Reads ─────────────────────────────────────────────────────────
		std::optional<task_entry>    find_task(long long id);
		std::vector<task_entry>      list_tasks(bool include_archived);
		std::vector<task_type_entry> list_types();
		std::vector<task_event_entry> events_for(long long task_id); // oldest first
		settings_entry               settings();

		// ── Writes ────────────────────────────────────────────────────────
		long long create_task(const create_fields& fields, long long actor_id);
		bool      set_archived(long long id, bool archived, long long actor_id);

		long long create_type(const std::string& name, const std::string& color);
		bool      update_type(long long id, const std::string& name, const std::string& color);
		// Tasks carrying the type are set back to type_id 0, never deleted.
		// A cascade here would delete work because someone tidied a dropdown.
		bool      delete_type(long long id);

		// Every assignment row for this user. Returns how many were removed.
		// Called from auth::user_db's removal hook, inside that removal's own
		// transaction, so the account and its assignments go together.
		std::size_t purge_assignments_for_user(long long user_id);

		// Both writes are conditional on `expected_version` — the version the
		// caller was looking at when they decided. If the row has moved on,
		// nothing is written and task_error::stale comes back; the caller
		// shows the truth (via current_state) rather than overwriting it.
		//
		// Both take BEGIN IMMEDIATE before their read, so read-compare-write
		// is atomic. Both refuse with nested_transaction if the caller
		// already holds one: acting anyway would run the guard unprotected.
		std::expected<task_entry, task_error> update_task(long long            id,
		                                                  const update_fields& fields,
		                                                  int                  expected_version,
		                                                  long long            actor_id);

		// target_index is the position within the destination column, 0-based
		// and clamped. The column is renumbered inside this transaction.
		std::expected<task_entry, task_error> move_task(long long id,
		                                                status    new_status,
		                                                int       target_index,
		                                                int       expected_version,
		                                                long long actor_id);

		// The row as it stands now — what a refused caller shows instead of
		// their stale copy. Delegates to find_task(), which opens an ordinary
		// DEFERRED transaction — so calling this after a guarded write clobbers
		// last_transaction_was_immediate() for anyone still meaning to inspect
		// that write's own transaction. Read it before calling current_state().
		std::optional<task_entry> current_state(long long id) { return find_task(id); }

		int schema_version();

		// Transaction-mode inspection, for tests: whether a transaction opened
		// IMMEDIATE is invisible from every return value, and that difference
		// is the entire correctness argument for the version guard.
		bool in_transaction() const;
		bool last_transaction_was_immediate() const;

		// Opens a transaction on this task_db's own session. For a caller
		// that must compose several task_db calls atomically — and for the
		// tests that verify update_task and move_task refuse when one is
		// already open. Mirrors auth::user_db::transaction_scope; see its
		// comment for the full reasoning, repeated here only in brief:
		//
		//  1. Destroying a scope WITHOUT calling commit() rolls back —
		//     deliberately the inverse of Wt::Dbo::Transaction, whose
		//     destructor commits unless an exception is in flight.
		//  2. The transaction is DEFERRED, so update_task() and move_task()
		//     refuse with task_error::nested_transaction inside one. It
		//     composes calls atomically; it does not confer the guarded
		//     functions' own write-lock-first ordering.
		//  3. Scopes do NOT nest: the constructor throws std::logic_error if
		//     a transaction is already open on this connection.
		class transaction_scope
		{
		public:
			// Throws std::logic_error if db.in_transaction() is already true.
			explicit transaction_scope(task_db& db);
			~transaction_scope();
			transaction_scope(const transaction_scope&)            = delete;
			transaction_scope& operator=(const transaction_scope&) = delete;

			void commit();

		private:
			// Runs before m_transaction exists, so the nesting refusal can
			// throw without a half-built Wt::Dbo::Transaction destructing on
			// the way out and tearing down the caller's transaction.
			static std::unique_ptr<Wt::Dbo::Transaction> open_on(task_db& db);

			std::unique_ptr<Wt::Dbo::Transaction> m_transaction;
		};

	private:
		Wt::Dbo::Session       m_dbo;
		// Non-owning: m_dbo owns the connection via setConnection(). Lets the
		// guarded writes request BEGIN IMMEDIATE for their own transaction
		// without changing locking for every other (read-only) transaction.
		db::immediate_sqlite3* m_conn{nullptr};

		// Assumes the caller holds a transaction.
		task_entry entry_from_locked(const Wt::Dbo::ptr<task_record>& row);
		long long  record_event_locked(long long          task_id,
		                               long long          actor_id,
		                               const std::string& event_type);

		// Renumbers `column` to 0,1,2,... in its current order, having first
		// placed `moved_id` at `target_index`. Assumes a transaction.
		void renumber_column_locked(status column, long long moved_id, int target_index);

		// Appends a field_change row per differing field. Assumes a transaction.
		void record_changes_locked(long long                                  event_id,
		                           const std::vector<field_change_entry>&      changes);
	};
} // namespace tasks
