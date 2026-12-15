#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <optional>
#include <string>
#include <vector>

#include "db/immediate_sqlite3.hpp"
#include "db/shared_connection.hpp"
#include "db/migrator.hpp"
#include "entity_snapshot.hpp"

namespace admin
{
	struct revision_entry
	{
		long long   id{0};
		entity_kind kind{entity_kind::page};
		long long   entity_id{0};
		int         revision_no{0};
		std::string snapshot_json;
		// The user who saved it, by id only — never a name, matching
		// auth_event. A removed account leaves revisions that say what
		// happened without saying who it was.
		long long     actor_id{0};
		Wt::WDateTime created_at;
		std::string   summary;
	};

	struct revision_record
	{
		// Stored as text, like role and event_type: this table is read by
		// hand, and 'sponsor' is legible where 3 is not.
		std::string   entity_kind_name;
		long long     entity_id{0};
		int           revision_no{0};
		std::string   snapshot_json;
		long long     actor_id{0};
		Wt::WDateTime created_at;
		std::string   summary;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, entity_kind_name, "entity_kind");
			Wt::Dbo::field(a, entity_id, "entity_id");
			Wt::Dbo::field(a, revision_no, "revision_no");
			Wt::Dbo::field(a, snapshot_json, "snapshot_json");
			Wt::Dbo::field(a, actor_id, "actor_id");
			Wt::Dbo::field(a, created_at, "created_at");
			Wt::Dbo::field(a, summary, "summary");
		}
	};

	// The only class that touches content_revision.
	//
	// History is append-only. A revert does not delete anything: it writes a
	// NEW revision whose snapshot is the old content, so reverting a revert
	// is just another revert and nothing can remove history from the UI. The
	// one row ever taken back is a Pages or Sponsors list move whose order
	// was never written (withdraw_reorder).
	class revision_db
	{
	public:
		explicit revision_db(const std::string& db_path);

		// Returns the new revision's id. revision_no is read-then-written
		// under a BEGIN IMMEDIATE transaction (db::immediate_sqlite3), so two
		// connections saving the same (kind, entity_id) at once cannot both
		// read the same max and commit the same number: the second caller's
		// BEGIN IMMEDIATE blocks until the first's entire transaction —
		// read, write and commit — has finished, rather than racing it.
		long long record(entity_kind kind, long long entity_id, const std::string& snapshot_json, long long actor_id,
		                 const std::string& summary);

		// Takes back the row record() wrote for a move on the Pages or
		// Sponsors list (a list_order.hpp reorder summary) whose order was then
		// never written, so History holds no reorder that did not happen.
		// True when it removed that row; false for any other row (content
		// History stays append-only), one already gone, or a failure (logged).
		bool withdraw_reorder(long long revision_id);

		// Newest first.
		std::vector<revision_entry> history_for(entity_kind kind, long long entity_id);
		std::vector<revision_entry> recent(int limit);

		std::optional<revision_entry> find_revision(long long revision_id);

		// The newest revision's id for that entity (what a draft is based on),
		// nullopt when it has none. A move on the Pages or Sponsors list
		// (list_order.hpp's reorder summaries) is not counted: it changes no
		// content.
		std::optional<long long> latest_revision_id(entity_kind kind, long long entity_id);

		int schema_version();

	private:
		// This thread's connection for the revision domain, shared with every other
		// revision_db on the same file (db/shared_connection.hpp); this object opens
		// nothing of its own. Guarded writes ask it for BEGIN IMMEDIATE
		// (db::read_then_write) before their transaction opens.
		db::shared_domain m_shared;

		Wt::Dbo::Session&      dbo() const { return m_shared.dbo(); }
		db::immediate_sqlite3& conn() const { return m_shared.conn(); }
	};
} // namespace admin
