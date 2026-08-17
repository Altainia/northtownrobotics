#pragma once

#include <Wt/Dbo/Session.h>

#include <expected>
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

		int schema_version();

		// Transaction-mode inspection, for tests: whether a transaction opened
		// IMMEDIATE is invisible from every return value, and that difference
		// is the entire correctness argument for the version guard.
		bool in_transaction() const;
		bool last_transaction_was_immediate() const;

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
	};
} // namespace tasks
