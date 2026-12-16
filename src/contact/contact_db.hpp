#pragma once

#include <Wt/Dbo/Session.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

#include "contact.hpp"
#include "db/immediate_sqlite3.hpp"
#include "db/shared_connection.hpp"

// The mail icon's tick fingerprint of a member's new messages
// (contact_db::new_summary_for): how many, the newest id and the ids' sum, so
// one read while another arrives moves it although the count stays.
struct contact_new_summary
{
	std::size_t count{0};
	long long   newest_id{0};
	long long   id_sum{0};

	friend bool operator==(const contact_new_summary&, const contact_new_summary&) = default;
};

// Submissions are stored here and read by the admin inbox
// (src/admin/inbox_view.cpp). No outbound email: a form that silently fails to
// deliver is worse than one that visibly stores.
class contact_db
{
public:
	explicit contact_db(const std::string& db_path);

	long long                               record(const contact_submission_entry& entry);
	std::optional<contact_submission_entry> find(long long id);
	// Counted in SQL: the mail icon asks it (through contact::contact_in_use)
	// on every page an administrator opens.
	std::size_t submission_count();

	// Newest first. Whole entries rather than a summary row: the site's entire
	// submission history is a few hundred short messages, and a summary type
	// would be a second definition of "a submission" that the detail screen
	// then has to reconcile with this one.
	std::vector<contact_submission_entry> list_submissions(bool unhandled_only);

	// What the dashboard reports. Counted in SQL rather than by measuring
	// list_submissions(), so the dashboard does not load every message body to
	// print one number.
	std::size_t unhandled_count();

	// False when no row has that id — the caller decides whether that is worth
	// a message. Neither throws: both are reachable from a URL a visitor typed.
	bool set_handled(long long id, bool handled);
	// Takes the submission's read marks with it, in the same transaction.
	bool remove_submission(long long id);

	// ── Read marks ──────────────────────────────────────────────────────────
	// Per person, not a shared flag: one coach glancing at a message must not
	// hide it from every other coach's bell. "Handled" is the shared state
	// that says someone dealt with it, and it wins over both: a handled
	// message is never new to anyone, read or not.

	// Idempotent. One INSERT OR IGNORE against the (user_id, submission_id)
	// unique index, which is atomic on its own, so two sessions racing to
	// mark the same message leave one row without an immediate transaction.
	void mark_read(long long submission_id, long long user_id);

	// Unhandled, with no read mark of this user's. Counted in SQL.
	std::size_t new_count_for(long long user_id);

	// The newest `limit` of the same set as new_count_for, newest first (the
	// inbox's order). Id, sender, subject and arrival time only, limited in
	// SQL: the mail icon asks on every page an administrator opens, and must
	// not load every new message's body to show five subjects.
	std::vector<contact_notice> newest_new_for(long long user_id, std::size_t limit);

	// One aggregate over new_count_for's set, no rows loaded: what a tick
	// compares with what the mail icon last drew.
	contact_new_summary new_summary_for(long long user_id);

	bool is_read_by(long long submission_id, long long user_id);

	// Which of `submission_ids` this user has a read mark on: one query for
	// a whole list (the inbox's), in place of an is_read_by per row. Reads
	// the user's marks and keeps the listed ones, so the list's length never
	// meets SQLite's limit on bound values.
	std::unordered_set<long long> read_among(long long user_id, std::span<const long long> submission_ids);

	// How many times is_read_by and read_among have read the marks, between
	// them, since this object was made: a test hook, so a test of a screen
	// can tell one read for a whole list from one per row.
	std::size_t read_mark_reads() const { return m_read_mark_reads; }

	// A removed account's read marks, deleted on the session handed in --
	// auth::user_db's own, inside remove_user's transaction, holding the
	// write lock. Installed through user_db::add_removal_hook; see its
	// comment for why the session must be that one and not a contact_db's.
	// Raw SQL so src/auth needs nothing of src/contact, and the caller's
	// session need not map contact_read.
	static void purge_reads_of(long long user_id, Wt::Dbo::Session& session);

private:
	// This thread's connection for the contact domain, shared with every other
	// contact_db on the same file (db/shared_connection.hpp); this object opens
	// nothing of its own. Guarded writes ask it for BEGIN IMMEDIATE
	// (db::read_then_write) before their transaction opens.
	db::shared_domain m_shared;

	Wt::Dbo::Session&      dbo() const { return m_shared.dbo(); }
	db::immediate_sqlite3& conn() const { return m_shared.conn(); }
	std::size_t            m_read_mark_reads{0};
};
