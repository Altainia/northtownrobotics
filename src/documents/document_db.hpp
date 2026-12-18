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
		// v2: null when unset (see document_entry).
		Wt::WDateTime highlighted_at;
		Wt::WDateTime highlight_until;
		// v3: a link's address; "" for a file (see document_entry).
		std::string url;

		bool is_link() const { return kind == link_kind; }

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
			// Last, so a database migrated to v2 (ALTER TABLE appends) has
			// its columns in the order createTables() gives a fresh one.
			Wt::Dbo::field(a, highlighted_at, "highlighted_at");
			Wt::Dbo::field(a, highlight_until, "highlight_until");
			// v3, last for the same reason.
			Wt::Dbo::field(a, url, "url");
		}
	};

	// When a highlight reached one role ticked on a document (v2): one per
	// (document_id, role), the unique index idx_document_highlight_role_doc_role.
	struct highlight_role_record
	{
		long long     document_id{0};
		int           role{0}; // auth::role
		Wt::WDateTime since;
		long long     by_user_id{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, document_id, "document_id");
			Wt::Dbo::field(a, role, "role");
			Wt::Dbo::field(a, since, "since");
			Wt::Dbo::field(a, by_user_id, "by_user_id");
		}
	};

	// When a person last opened /documents (v2): one per user_id, the unique
	// index idx_document_seen_user.
	struct seen_record
	{
		long long     user_id{0};
		Wt::WDateTime seen_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, seen_at, "seen_at");
		}
	};

	// What /documents, the Documents link and the bell's document notice read:
	// every document, every highlight role and the viewer's last visit.
	// northtown_app reads them once per event (document_counts_now) and hands
	// the same to the page (documents::read_documents reads them for a
	// caller with none).
	struct documents_reads
	{
		std::vector<document_entry>       documents;
		std::vector<highlight_role_entry> roles;
		std::optional<Wt::WDateTime>      seen_at;
	};

	// Selects document_db's read-only constructor: find() only, no
	// migration. A tag a call site must name, as auth::read_only_session_lookup.
	struct read_only_lookup_t
	{
	};
	inline constexpr read_only_lookup_t read_only_lookup{};

	// The only class that touches document_heading, document,
	// document_highlight_role and document_seen (domain "documents", at
	// version 3: v2 the highlight columns and tables, v3 document.url). Every
	// read-then-write takes the write lock first (db::read_then_write), so it
	// waits out another writer for db::busy_timeout_ms rather than failing at
	// once on promoting a read lock. **No write throws a Wt::Dbo::Exception**:
	// one raised anywhere in it, a COMMIT that cannot get the exclusive lock
	// among them, is rolled back with the session's queued changes forgotten
	// (db::read_then_write::rollback) and answered busy (the lock not had) or
	// failed (anything else), so a write reported as failed is never flushed
	// by the next transaction on this thread's shared session. Positions are
	// unique within their scope (the headings; a heading's documents) and may
	// have gaps.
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

		// A new heading appends it last there. For a link, f.url is checked
		// as insert_link checks it (bad_address, nothing written) and
		// written; for a file it is ignored and url stays "". The kind is
		// never written. On a document highlighted now
		// (highlight.hpp, at `now`), in the same transaction: a role row for
		// each role newly ticked (since `now`, by `actor`) and the rows of
		// the roles unticked deleted; the roles kept keep theirs. A document
		// not highlighted now gets no role rows.
		std::expected<void, document_error> update_document(long long id, const document_fields& f, long long actor,
		                                                    const Wt::WDateTime& now);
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

		// A link (kind link_kind, no file): checks the fields as
		// insert_document does (empty_title, no_roles, heading_not_found),
		// then bad_address unless link_address_from(f.url) == f.url (the
		// address already in its stored form). Placed last under its
		// heading, added now by `added_by`, size 0 and no display name.
		std::expected<long long, document_error> insert_link(const document_fields& f, long long added_by);

		// The row half of document_store's remove_document: deletes row `id`
		// and commits, answering the row as it was so the caller can remove
		// its file AFTER the commit (a row is never left naming a file already
		// gone). not_found when there is no row.
		std::expected<document_entry, document_error> remove_row(long long id);

		// Highlighting (spec 2026-12-15-document-highlights-design.md).
		// On a document not highlighted now: becomes highlighted at `now`,
		// ending at `until` (nullopt: indefinitely), its role rows replaced by
		// one per role ticked on it (since `now`, by `actor`). On one
		// highlighted now: only the end changes, so nobody is told again.
		// not_found for no row.
		std::expected<void, document_error> set_highlight(long long id, std::optional<Wt::WDateTime> until,
		                                                  long long actor, const Wt::WDateTime& now);
		// Not highlighted: both columns null and the role rows deleted.
		// not_found for no row.
		std::expected<void, document_error> stop_highlight(long long id);
		// Every document's role rows.
		std::vector<highlight_role_entry> highlight_roles();

		// When `user_id` last opened /documents; nullopt for never.
		std::optional<Wt::WDateTime> seen_at(long long user_id);
		// Records that `user_id` opened /documents at `now`. False on a
		// failure, which is logged and rolled back; never throws.
		bool mark_seen(long long user_id, const Wt::WDateTime& now);

		// A removed account's last-seen row, deleted on the session handed
		// in: auth::user_db's own, inside remove_user's transaction, holding
		// the write lock. Installed through user_db::add_removal_hook (see
		// its comment for why the session must be that one). Raw SQL, so the
		// caller's session need not map document_seen; nothing when the
		// table is not there (a database the documents domain never opened).
		static void purge_seen_of(long long user_id, Wt::Dbo::Session& session);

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

namespace Wt::Dbo
{
	// No optimistic-locking version column: each is written only under the
	// write lock, by this store.
	template<>
	struct dbo_traits<documents::highlight_role_record>: public dbo_default_traits
	{
		static const char* versionField() { return nullptr; }
	};

	template<>
	struct dbo_traits<documents::seen_record>: public dbo_default_traits
	{
		static const char* versionField() { return nullptr; }
	};
} // namespace Wt::Dbo
