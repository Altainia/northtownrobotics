#pragma once

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "db/immediate_sqlite3.hpp"
#include "db/shared_connection.hpp"
#include "event.hpp"
#include "page.hpp"
#include "robot.hpp"
#include "sponsor.hpp"

class content_db
{
public:
	explicit content_db(const std::string& db_path);

	long long add_page(const page_entry& e);
	long long add_section(const section_entry& e);

	std::vector<page_entry>    load_pages(bool published_only);
	std::optional<page_entry>  find_page(const std::string& slug);
	std::vector<section_entry> load_sections(long long page_id);
	std::size_t                page_count();
	// The published pages holding at least one section of `type`, each once,
	// with its id, slug, title, nav label and published flag filled (nothing
	// else): one query, no section bodies read. contact::contact_in_use asks
	// it on every header refresh and tests the titles itself. Live tables
	// only, so a draft's sections never count.
	std::vector<page_entry> published_pages_with_section(const std::string& type);

	long long add_robot(const robot_entry& e);
	long long add_sponsor(const sponsor_entry& e);
	long long add_event(const event_entry& e);

	// Every robot, Live or Not on site: the admin and export read.
	std::vector<robot_entry> load_robots(); // newest year first

	// ── Public reads, and the one form for an unfiltered one ──────────────
	// Each takes `published_only`, defaulting to true, as load_pages takes
	// it: a visitor's read leaves the default and sees only Live rows (Not
	// on site is the ordinary 404 for a robot, and absent from a list); an
	// administrator's preview, or an admin screen that must find a Not-on-
	// site row by slug, passes false. One spelling for "unfiltered", so a
	// reader never has to know a second function exists.
	std::optional<robot_entry> find_robot(const std::string& slug, bool published_only = true);
	std::vector<sponsor_entry> load_sponsors_by_tier(const std::string& tier, bool published_only = true);

	// Events not yet ended at `now` (the team's wall clock), soonest first:
	// those happening now and those still to come (content::phase_of).
	// Backs /upcoming-events.
	std::vector<event_entry> load_upcoming_events(const Wt::WDateTime& now, bool published_only = true);

	// (season, events) newest season first, events chronological within a
	// season. Backs /schedule, which retains past events.
	std::vector<std::pair<int, std::vector<event_entry>>> load_events_by_season(bool published_only = true);

	// Every non-empty image key mentioned by tier 1 content, sorted and
	// de-duplicated — never a gallery section's album name
	// (content::section_asset_key_is_image). Paired with media::find_unresolved
	// for startup's report of fixtures pointing at images the media store does
	// not provide. Keys only, and tier 1 only: the dashboard needs to know
	// WHERE each reference is and to count gallery entries and alumni photos
	// too, so it uses admin::collect_image_references instead.
	std::vector<std::string> referenced_asset_keys();

	// ── Writes ────────────────────────────────────────────────────────────
	// Every one matches on the entry's `id` and returns false when no row
	// has it — an update must never turn into an insert, or a stale editor
	// tab resurrects a page a coach deleted.
	//
	// Each writes every field of the entry, `published` included, as
	// update_page does: a caller changing other fields starts from the row as
	// read, so a Save never puts a Not-on-site item on the site.
	bool update_page(const page_entry& e);
	bool update_section(const section_entry& e);
	bool update_robot(const robot_entry& e);
	// Keeps the sponsor's stored sort_order whatever `e` holds, or puts it
	// after the last of a new tier (sponsor_order_for): only the Sponsors
	// list orders sponsors (reorder_sponsors).
	bool update_sponsor(const sponsor_entry& e);
	bool update_event(const event_entry& e);

	// delete_page cascades to the page's sections: nothing loads a section
	// except through its page, so an orphan is invisible until an id is
	// reused and it reappears under someone else's page.
	bool delete_page(long long page_id);
	bool delete_section(long long section_id);
	// Recreate a deleted entity under the id it used to have.
	//
	// The id is the whole point, and why these are not add_*(): every revision
	// in the history is keyed on the entity id, so restoring under a NEW one
	// would leave that history pointing at nothing and silently fork it.
	// admin::revert_to refused deleted entities outright until these existed,
	// for exactly that reason.
	//
	// False, writing nothing, when the id is already taken. That is not a
	// theoretical case: SQLite hands the highest rowid back out after a
	// delete (see delete_page's own comment about sections reappearing under
	// whatever page next takes that id), so an entity deleted before newer
	// ones were added can genuinely find its id occupied by a live row —
	// which restoring over would destroy.
	//
	// The `entry`'s own id field is ignored; `id` is the one that counts. A
	// snapshot describes what a row SAID, never which row it was.
	bool restore_page(const page_entry& e, long long id);
	bool restore_robot(const robot_entry& e, long long id);
	bool restore_sponsor(const sponsor_entry& e, long long id);
	bool restore_event(const event_entry& e, long long id);

	bool delete_robot(long long robot_id);
	bool delete_sponsor(long long sponsor_id);
	bool delete_event(long long event_id);

	// The main navigation's order: every page's nav_order rewritten as 1..N
	// in the order given, in one transaction. False, writing nothing, unless
	// `ids_in_order` names every page exactly once. The caller holds a
	// transaction_scope over its read of the order and this write, so the
	// order it computed from is the one replaced.
	bool reorder_pages(const std::vector<long long>& ids_in_order);

	// The Sponsors list's order within `tier`: every sponsor of that tier
	// rewritten as 1..N in the order given, in one transaction, the other
	// tiers untouched. False, writing nothing, unless `ids_in_order` names
	// every sponsor of the tier exactly once. As reorder_pages, the caller
	// holds a transaction_scope over its read of the order and this write.
	// Nothing else writes sort_order once a sponsor exists: update_sponsor
	// keeps it (sponsor_order_for).
	bool reorder_sponsors(const std::string& tier, const std::vector<long long>& ids_in_order);

	// The sort_order update_sponsor writes for sponsor `sponsor_id` saved in
	// `tier`: its stored order when that is its stored tier, else one after
	// the last of `tier` (1 for an empty tier), so a sponsor whose published
	// tier changes goes to the end of its new tier; 0 for no such sponsor. A
	// preview draws a draft's sponsor where Publish will put it with this.
	int sponsor_order_for(long long sponsor_id, const std::string& tier);

	// Rewrite this page's section ordinals to 1..n in their current order.
	// Called after a delete or a reorder, because the editor asks a coach to
	// type an ordinal and gaps make that arithmetic behave unpredictably.
	void renumber_sections(long long page_id);

	// ── Reads the editors need ────────────────────────────────────────────
	std::optional<page_entry>    find_page_by_id(long long id);
	std::optional<robot_entry>   find_robot_by_id(long long id);
	std::optional<sponsor_entry> find_sponsor_by_id(long long id);
	std::optional<event_entry>   find_event_by_id(long long id);

	// Every sponsor, ordered by tier then sort_order. load_sponsors_by_tier
	// would silently omit a sponsor whose tier is a typo — which is exactly
	// the row someone opened the editor to fix.
	std::vector<sponsor_entry> load_sponsors_all();

	// Every event, newest first. Deliberately unlike load_upcoming_events:
	// a past event must stay editable after it passes.
	std::vector<event_entry> load_events_all();

	// ── Composing several writes into one ─────────────────────────────────
	// Spans a single transaction across several of the calls above, for a
	// caller whose work is not safe to interrupt half-way.
	//
	// admin::revert_to is the reason it exists. Restoring a page's section
	// SET means deleting every section and re-adding the snapshot's, and
	// between those two loops the page has ZERO sections. As five separate
	// transactions, a throw, a crash or a lock error in that window leaves a
	// blanked page — precisely the outcome content history exists to prevent,
	// with the revert's own revision already recorded as if it had worked.
	// No other write path opens a window that wide: page_editor::save
	// updates sections in place and never empties the page.
	//
	// Wt::Dbo nests Transaction objects on one session and only the outermost
	// one commits, so every method above keeps its own transaction and needs
	// no change to participate.
	//
	// Two things about it are not what a reader of Wt::Dbo::Transaction would
	// assume. Both match auth::user_db::transaction_scope, which is the
	// precedent and carries the longer account:
	//
	//  1. Destroying a scope WITHOUT calling commit() rolls back. This
	//     inverts Wt::Dbo::Transaction, whose destructor commits unless an
	//     exception is in flight — a scope whose owner returned early would
	//     otherwise persist exactly the partial work it was opened to
	//     prevent.
	//  2. Scopes do NOT nest: the constructor throws std::logic_error if one
	//     is already open on this content_db. Wt's Transaction::commit() is a
	//     no-op for an inner transaction and leaves it active, so an inner
	//     scope's destructor would roll the OUTER scope's work back after its
	//     own commit() had already reported success to its caller.
	//
	// Unlike user_db's, this connection is a plain Sqlite3 rather than a
	// db::immediate_sqlite3, so there is no write lock to take up front and
	// no nested_transaction refusal for callers to handle. It also means a
	// scope holds SQLite's write lock from its first write until commit, so
	// callers must keep one short and must not perform work on ANOTHER
	// connection to the same file inside one — see admin::revert_to, which
	// records its revision before opening a scope for that reason.
	class transaction_scope
	{
	public:
		// Throws std::logic_error if db.in_transaction() is already true.
		explicit transaction_scope(content_db& db);
		~transaction_scope();
		transaction_scope(const transaction_scope&)            = delete;
		transaction_scope& operator=(const transaction_scope&) = delete;

		void commit();

	private:
		// Runs before m_transaction exists, so the nesting refusal can throw
		// without a half-built Wt::Dbo::Transaction destructing on the way out
		// and tearing down the caller's transaction — the exact damage the
		// refusal prevents.
		static std::unique_ptr<Wt::Dbo::Transaction> open_on(content_db& db);

		content_db&                           m_db;
		std::unique_ptr<Wt::Dbo::Transaction> m_transaction;
	};

	// Whether a transaction_scope is currently open on this content_db.
	bool in_transaction() const;

	// The session this content_db borrows: its thread's, shared with every
	// other content_db on the same file (db/shared_connection.hpp). For
	// tests; nothing in src/ calls it.
	Wt::Dbo::Session& session_for_test() { return dbo(); }

private:
	// This thread's connection for the content domain, shared with every
	// other content_db on the same file (db/shared_connection.hpp). It also
	// holds whether a transaction_scope is open, which belongs to the
	// connection a scope holds and not to this object: tracked rather than
	// asked of the connection because the question is "is another SCOPE
	// open", not "is any transaction open", and every method above opens and
	// closes its own transaction within the call. The connection lets a
	// transaction_scope take the write lock at its start (BEGIN IMMEDIATE)
	// while every other call keeps the cheaper deferred BEGIN.
	db::shared_domain m_shared;

	Wt::Dbo::Session&      dbo() const { return m_shared.dbo(); }

	// sponsor_order_for inside a transaction already open.
	int                    sponsor_order_locked(long long sponsor_id, const std::string& tier);
	db::immediate_sqlite3& conn() const { return m_shared.conn(); }
};
