#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "db/immediate_sqlite3.hpp"
#include "db/shared_connection.hpp"
#include "documents/document.hpp"

namespace documents
{
	struct heading_record
	{
		std::string title;
		int         position{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, title, "title");
			Wt::Dbo::field(a, position, "position");
		}
	};

	struct document_record
	{
		long long   heading_id{0};
		std::string title;
		std::string description;
		std::string display_name;
		std::string kind;
		long long   size_bytes{0};
		// documents::role_set, one bit per auth::role.
		int           roles{0};
		int           position{0};
		Wt::WDateTime uploaded_at;
		long long     uploaded_by{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, heading_id, "heading_id");
			Wt::Dbo::field(a, title, "title");
			Wt::Dbo::field(a, description, "description");
			Wt::Dbo::field(a, display_name, "display_name");
			Wt::Dbo::field(a, kind, "kind");
			Wt::Dbo::field(a, size_bytes, "size_bytes");
			Wt::Dbo::field(a, roles, "roles");
			Wt::Dbo::field(a, position, "position");
			Wt::Dbo::field(a, uploaded_at, "uploaded_at");
			Wt::Dbo::field(a, uploaded_by, "uploaded_by");
		}
	};

	// The only class that touches document_heading and document (domain
	// "documents", from createTables() at its baseline). Every
	// read-then-write takes the write lock first (db::read_then_write), so it
	// waits out another writer for db::busy_timeout_ms rather than failing at
	// once on promoting a read lock. **No write throws a Wt::Dbo::Exception**:
	// one raised anywhere in it, a COMMIT that cannot get the exclusive lock
	// among them, is rolled back with the session's queued changes forgotten
	// (db::read_then_write::rollback) and answered busy (the lock not had) or
	// failed (anything else), so a write reported as failed is never flushed
	// by this long-lived session's next transaction. Positions are unique
	// within their scope (the headings; a heading's documents) and may have
	// gaps.
	// Selects document_db's read-only constructor: find() only, no
	// migration. A tag a call site must name, as auth::read_only_session_lookup.
	struct read_only_lookup_t
	{
	};
	inline constexpr read_only_lookup_t read_only_lookup{};

	class document_db
	{
	public:
		explicit document_db(const std::string& db_path);

		// For /document/<id>, opened per request on an httpd worker thread:
		// maps the two tables and never runs db::migrator::run (two
		// transactions and DDL on every download otherwise). Safe because
		// main opens the full constructor at startup, before the server
		// accepts a request, so the tables are there and up to date. Only
		// find() is meant for it.
		document_db(const std::string& db_path, read_only_lookup_t);

		// By position.
		std::vector<heading_entry> headings();
		// By their heading's position, then their own.
		std::vector<document_entry>   documents();
		std::optional<document_entry> find(long long id);

		// Appended last. Titles are trimmed; an empty one is empty_title.
		std::expected<long long, document_error> add_heading(std::string_view title);
		std::expected<void, document_error>      rename_heading(long long id, std::string_view title);
		// At an end: no change, no error.
		std::expected<void, document_error> move_heading(long long id, move m);
		// A heading dragged (resources/js/document_headings_drag.js), taking
		// its documents with it: to 0-based place `index` of the headings as
		// drawn (`drawn`, a list_stamp of their ids in order), counted with it
		// taken out, landing just after the heading drawn before that place
		// (list_order::place_in_list, list_placement.hpp). Under the write lock, refused as
		// list_changed only when that place is gone (the headings drawn
		// either side of it deleted or swapped since, or a stamp the screen
		// never writes); a heading added or moved elsewhere refuses nothing.
		// heading_not_found for no heading `id`. True when the order
		// changed; false, nothing written, for a drop back in its own place.
		std::expected<bool, document_error> move_heading_to(long long id, int index, std::string_view drawn);
		// heading_not_empty while any document remains under it.
		std::expected<void, document_error> delete_heading(long long id);

		// A new heading appends it last there.
		std::expected<void, document_error> update_document(long long id, const document_fields& f);
		// One place: within its heading, or from a heading's first document
		// up to the end of the heading above and from its last down to the
		// start of the heading below (empty or not). At the very top and the
		// very bottom, no change and no error.
		std::expected<void, document_error> move_document(long long id, move m);
		// To place `index` (0-based, counted with the document taken out,
		// held to the list) under `heading_id`, its own or another, empty or
		// not; both headings' documents renumbered from 1. not_found,
		// heading_not_found. With `expected`, checked under the same lock
		// against the document's own heading's list and the target's:
		// list_changed when either is not as stamped (other headings may have
		// changed freely).
		std::expected<void, document_error> move_document(long long id, long long heading_id, int index,
		                                                  const std::optional<list_stamps>& expected = std::nullopt);

		// The row half of document_store's add_document, in one transaction
		// under the write lock: checks the fields (empty_title, no_roles,
		// heading_not_found), inserts the row last under its heading,
		// uploaded now, flushes for its id, then calls `place_file(id)` and
		// commits only when it answered true. A false answers file_failed and
		// rolls the row back, so no other connection ever sees a row without
		// its file. Without `place_file`, just the row. A database failure
		// after `place_file` ran (the commit's among them) answers busy or
		// failed with the row rolled back; the caller removes the file
		// `place_file` placed.
		std::expected<long long, document_error> insert_document(
		  const document_fields& f, std::string_view display_name, std::string_view kind, std::int64_t size_bytes,
		  long long uploaded_by, const std::function<bool(long long)>& place_file = {});

		// The row half of document_store's remove_document: deletes row `id`
		// and commits, answering the row as it was so the caller can remove
		// its file AFTER the commit (a row is never left naming a file already
		// gone). not_found when there is no row.
		std::expected<document_entry, document_error> remove_row(long long id);

	private:
		// This thread's connection for the documents domain, shared with every other
		// document_db on the same file (db/shared_connection.hpp); this object opens
		// nothing of its own. Guarded writes ask it for BEGIN IMMEDIATE
		// (db::read_then_write) before their transaction opens.
		db::shared_domain m_shared;

		Wt::Dbo::Session&      dbo() const { return m_shared.dbo(); }
		db::immediate_sqlite3& conn() const { return m_shared.conn(); }
	};
} // namespace documents
