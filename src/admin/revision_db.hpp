#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <optional>
#include <string>
#include <vector>

#include "db/migrator.hpp"
#include "entity_snapshot.hpp"

namespace admin
{
	struct revision_entry
	{
		long long     id{0};
		entity_kind   kind{entity_kind::page};
		long long     entity_id{0};
		int           revision_no{0};
		std::string   snapshot_json;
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
	// is just another revert and nothing can remove history from the UI.
	class revision_db
	{
	public:
		explicit revision_db(const std::string& db_path);

		// Returns the new revision's id. revision_no is assigned per
		// (kind, entity_id) inside the same transaction as the insert, so
		// two concurrent saves cannot both claim the same number.
		long long record(entity_kind        kind,
		                  long long          entity_id,
		                  const std::string& snapshot_json,
		                  long long          actor_id,
		                  const std::string& summary);

		// Newest first.
		std::vector<revision_entry> history_for(entity_kind kind, long long entity_id);
		std::vector<revision_entry> recent(int limit);

		std::optional<revision_entry> find_revision(long long revision_id);

		int schema_version();

	private:
		Wt::Dbo::Session m_dbo;
	};
} // namespace admin
