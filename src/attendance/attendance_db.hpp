#pragma once

#include <Wt/Dbo/Session.h>

#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "attendance/visits.hpp"
#include "auth/role.hpp"
#include "db/immediate_sqlite3.hpp"
#include "db/shared_connection.hpp"

namespace auth
{
	class user_db;
}

// The attendance domain (attendance spec §2): student numbers, who held each
// number when, and the roster change log the door terminal syncs from. Later
// work adds entries, visits and corrections on top of the same tables.
namespace attendance
{
	// The attendance domain's newest schema version. 2 added
	// attendance_schedule, attendance_meeting and attendance_schedule_student;
	// 3 added attendance_extra_credit.
	inline constexpr int attendance_schema_version = 3;

	// A student's school ID: exactly six ASCII digits (global constraint).
	// Kept as typed, so leading zeros survive ("004211").
	inline constexpr std::size_t number_digits = 6;
	bool                         valid_number(std::string_view number);

	// A terminal's id for an entry: a UUID in its 36-character text form, hex
	// digits in either case. The only shape a terminal entry may carry, so it
	// can never match a correction's "correction-<row id>".
	bool                              valid_entry_id(std::string_view id);
	inline constexpr std::string_view correction_id_prefix = "correction-";

	// What assign_number needs to know about an account, from auth. Injected
	// rather than read from user_db directly so the lookup is one function a
	// test can replace, and so this class holds no reference to a user_db.
	struct person
	{
		// The name the terminal greets with: the display name, or the
		// username when there is none.
		std::string name;
		bool        student{false};
	};
	using person_lookup = std::function<std::optional<person>(long long user_id)>;

	// The production lookup. The name goes through auth::display_name_for,
	// and a blank display name falls back to the username (spec §2, "Names
	// sent to the terminal").
	person_lookup people_from(auth::user_db& users);

	enum class roster_kind
	{
		upsert,
		remove,
	};
	std::string_view to_string(roster_kind kind);

	struct roster_change
	{
		long long   seq{0};
		roster_kind kind{roster_kind::upsert};
		std::string number;
		// Empty for a remove.
		std::string name;
	};

	// One reply's worth of the terminal's list. `full` means "replace your
	// list with these", and every change is then an upsert. `through` is the
	// latest seq the site has written, which the terminal names next time.
	struct roster_page
	{
		bool                       full{false};
		long long                  through{0};
		std::vector<roster_change> changes;
	};

	enum class entry_source
	{
		terminal,
		correction,
	};
	std::string_view to_string(entry_source source);

	// An entry to record. A terminal entry carries the terminal's id and its
	// own id for the entry (a UUID); a correction carries neither.
	struct new_entry
	{
		long long                  user_id{0};
		std::chrono::sys_seconds   occurred_at{};
		std::chrono::sys_seconds   received_at{};
		std::optional<long long>   terminal_id;
		std::optional<std::string> client_entry_id;
		entry_source               source{entry_source::terminal};
	};

	struct added_entry
	{
		long long id{0};
		// A terminal already sent this client_entry_id (any terminal): it
		// was recorded once, `id` is that first entry, and nothing was
		// written now (spec §2).
		bool duplicate{false};
	};

	// ── Terminals (attendance spec §2, §4) ───────────────────────────────

	// A registered door terminal. Its key is never here: only its hash is
	// stored, and the plaintext exists once, in registered_terminal.
	struct terminal_entry
	{
		long long                  id{0};
		std::string                name;
		sys_seconds                registered_at{};
		std::optional<sys_seconds> revoked_at;
		// Never, until the terminal's first authenticated request.
		std::optional<sys_seconds> last_seen_at;
	};

	// What register_terminal hands back, exactly once. The key is 32 random
	// bytes, base64url-encoded without padding: 43 characters.
	struct registered_terminal
	{
		long long   id{0};
		std::string plaintext_key;
	};

	// The four answers an entry can get (global constraints), spelled as the
	// terminal reads them.
	enum class entry_status
	{
		arrived,
		left,
		duplicate,
		refused,
	};
	std::string_view to_string(entry_status status);

	enum class refusal_reason
	{
		unknown_number,
		before_terminal_registered,
		in_future,
		malformed,
	};
	std::string_view              to_string(refusal_reason reason);
	std::optional<refusal_reason> refusal_reason_named(std::string_view name);

	// How far ahead of the server's clock an entry may be (global
	// constraints). Further is a terminal whose clock is wrong.
	inline constexpr std::chrono::minutes future_tolerance{5};

	struct record_result
	{
		entry_status status{entry_status::refused};
		// The name the terminal greets the student by (the one the roster
		// last sent for them), for arrived, left and duplicate; empty for a
		// refusal.
		std::string name;
		// Set exactly when status is refused.
		std::optional<refusal_reason> reason;
	};

	// An entry the site would not record, as the terminals screen lists it.
	struct refused_entry
	{
		long long id{0};
		// As typed, or as much of it as was readable; empty when none was.
		std::string                number;
		std::optional<sys_seconds> occurred_at;
		long long                  terminal_id{0};
		refusal_reason             reason{refusal_reason::malformed};
		sys_seconds                received_at{};
	};

	// ── Corrections (attendance spec §1, §5) ─────────────────────────────

	// Whether an account holds edit_attendance right now. Injected, like
	// person_lookup, so this class holds no reference to a user_db; asked
	// inside every correction's write, never answered from a session.
	using editor_lookup = std::function<bool(long long actor_id)>;

	// The production lookup: user_db::is_attendance_editor, a fresh read of
	// the actor's row (a stored grant on a role that may not hold it reads
	// false there).
	editor_lookup editors_from(auth::user_db& users);

	// What assign_number_as and remove_number_as say to an actor who does
	// not hold edit_attendance.
	inline constexpr std::string_view numbers_refused = "You cannot change attendance numbers.";

	// A correction's reason is a sentence, not a document.
	inline constexpr std::size_t max_reason_length = 500;

	enum class correction_action
	{
		added,
		voided,
	};
	std::string_view to_string(correction_action action);

	// One row of attendance_correction_log, as the record screen shows it.
	struct correction_log_entry
	{
		long long id{0};
		// Who made it. May name an account since removed.
		long long         actor_id{0};
		sys_seconds       at{};
		correction_action action{correction_action::added};
		long long         entry_id{0};
		// The time of the entry it added or set aside.
		sys_seconds entry_at{};
		// The local day the entry is on.
		year_month_day day{};
		// Empty for an entry added without one.
		std::string reason;
	};

	// An entry set aside, and why.
	struct void_view
	{
		long long   entry_id{0};
		long long   voided_by{0};
		sys_seconds voided_at{};
		std::string reason;
	};

	class attendance_db
	{
	public:
		using clock_fn = std::function<std::chrono::sys_seconds()>;

		// Opens the `attendance` domain in the same file as every other
		// domain (northtown.db in production). assign_number refuses every
		// account until a person lookup is given, here or by set_people.
		explicit attendance_db(const std::string& db_path, person_lookup people = {});

		void set_people(person_lookup people);
		// For tests: what "now" is for assign_number and remove_number. The
		// static hooks below are handed their time by whoever installs them;
		// see install_hooks.
		void set_clock(clock_fn clock);

		// An error sentence, or nullopt when the account now holds `number`.
		// Refuses an account that is not a student, a number that is not exactly 6
		// digits, and a number another account holds (naming them). Assigning
		// the number an account already holds changes nothing and writes
		// nothing. A change from one number to another closes the old history
		// row and writes a roster remove for the old number before the upsert
		// for the new one: the terminal must stop welcoming the old number.
		std::optional<std::string> assign_number(long long user_id, const std::string& number);

		// Closes the history and writes a roster remove. Does nothing for an
		// account with no number.
		void remove_number(long long user_id);

		// What a screen calls: assign_number and remove_number with the
		// actor's edit_attendance re-checked through the editor lookup INSIDE
		// the write's immediate transaction, as add_correction does, so a
		// grant removed after the page was drawn writes nothing. A refused
		// actor (or no editor lookup) gets numbers_refused. The two forms
		// above take no actor, for setup and tests.
		std::optional<std::string> assign_number_as(long long actor, long long user_id, const std::string& number);
		std::optional<std::string> remove_number_as(long long actor, long long user_id);

		// Who held `number` at `at`, from the history: [from, until).
		std::optional<long long> holder_at(const std::string& number, std::chrono::sys_seconds at);

		std::optional<std::string> number_of(long long user_id);

		// Every change after `seq`, oldest first. A seq of 0 or less, or one
		// beyond the latest, gives `full`: the current list as upserts, each
		// with the seq of the upsert it comes from.
		roster_page roster_after(long long seq);

		// Records one entry, exactly as given, and returns its id. A terminal
		// entry whose client_entry_id is already recorded, under any terminal,
		// is a resend: nothing is written, and the result says `duplicate`. A
		// correction is given a client_entry_id of its own ("correction-<id>")
		// when it has none, so the unique index never sees two alike.
		// Throws std::invalid_argument for a terminal entry missing either
		// id, naming terminal 0 or below (where corrections are filed), or
		// carrying a correction's id, and for a correction that names a
		// terminal; std::logic_error inside an
		// open transaction.
		added_entry add_entry(const new_entry& entry);

		// ── Terminals ────────────────────────────────────────────────────

		// Registers a terminal under `name` (trimmed; std::invalid_argument
		// when blank) and returns its id and its key. Only the key's SHA-256
		// is stored, so this is the one time anyone sees it. Ids start at 1
		// and are never 0: terminal 0 is where corrections are filed.
		registered_terminal register_terminal(const std::string& name);

		// Stops the terminal's key working, at once. True when it was live
		// until now; false for an unknown or already revoked terminal. The
		// row stays, so its entries and refusals still name it.
		bool revoke_terminal(long long id);

		// The live terminal a key belongs to: nullopt for an empty, unknown
		// or revoked key. Looked up by the key's hash on an index, so the key
		// itself is never compared, stored or logged.
		std::optional<terminal_entry> terminal_for_key(const std::string& key);

		// Every terminal, revoked ones included, in the order registered.
		std::vector<terminal_entry> terminals();

		// Stamps the terminal's last_seen_at: every authenticated request,
		// an empty roster poll included.
		void mark_seen(long long terminal_id, sys_seconds at);

		// Records one well-formed terminal entry (spec §4), in one immediate
		// transaction: the resend check, the holder lookup and the insert see
		// the same database, so a reassignment cannot land between "who held
		// it" and "credit them".
		//
		// - client id already recorded, under any terminal: duplicate,
		//   nothing written (so a resend under a rotated key is safe).
		// - client id already refused, under any terminal: the same refusal
		//   again, nothing written — a resend after a lost reply is stored
		//   once.
		// - occurred_at before the terminal was registered:
		//   before_terminal_registered.
		// - occurred_at more than future_tolerance after received_at:
		//   in_future.
		// - a number that is not exactly 6 digits: malformed.
		// - nobody held the number at occurred_at: unknown_number.
		// - otherwise the entry is credited to whoever held the number AT
		//   occurred_at (not whoever holds it now), and the student's day in
		//   `zone` is derived again: arrived when the entry starts a visit,
		//   left when it ends one, duplicate when it is a double press.
		//
		// A refusal is stored in attendance_refused. std::invalid_argument
		// for an unknown terminal or a client id that is not a UUID (the
		// endpoint never sends either), std::logic_error inside an open transaction.
		record_result record(long long terminal_id, const std::string& client_entry_id, const std::string& number,
		                     sys_seconds occurred_at, sys_seconds received_at, const time_zone* zone);

		// Stores an entry the endpoint could not read (a missing or bad id,
		// number or time) as a malformed refusal and returns it. With a
		// client id, a resend is answered like record() answers one: an
		// entry already recorded under that id is a duplicate, and one
		// already refused is not stored twice.
		record_result refuse_malformed(long long terminal_id, const std::string& client_entry_id,
		                               const std::string& number, std::optional<sys_seconds> occurred_at,
		                               sys_seconds received_at);

		// The most recent refusals, newest first, at most `limit` of them.
		std::vector<refused_entry> refused_entries(std::size_t limit);
		long long                  refused_count();
		// Refusals received at or after `since`: the admin overview's
		// "Refused terminal entries" tile counts the last 7 days with it.
		// Derived from each refusal's received_at, so nothing new is stored.
		long long refused_since(sys_seconds since);

		// One student's entries with occurred_at in [from, to), oldest first,
		// voided ones included and marked.
		std::vector<entry_view> entries_for(long long user_id, std::chrono::sys_seconds from,
		                                    std::chrono::sys_seconds to);

		// Every student's entries with occurred_at in [from, to), by student,
		// each list oldest first: what the coach table and Team by day build
		// from. Voided ones included and marked, as in entries_for.
		std::map<long long, std::vector<entry_view>> entries_between(std::chrono::sys_seconds from,
		                                                             std::chrono::sys_seconds to);

		// Whether the account has any entry at all, set aside or not: what
		// makes a former student's record still a record after their role
		// changed (their entries are kept, spec §2).
		bool has_entries(long long user_id);

		// The voids of one student's entries with occurred_at in [from, to).
		std::vector<void_view> voids_for(long long user_id, std::chrono::sys_seconds from,
		                                 std::chrono::sys_seconds to);

		// ── Corrections ──────────────────────────────────────────────────
		// Both re-check edit_attendance through the editor lookup INSIDE the
		// write's immediate transaction, so a grant removed after the page
		// was drawn — or never held, by a request built by hand — is refused
		// at the write and nothing is written (Review Focus 4). Both write
		// attendance_correction_log in the same transaction. Both refuse
		// while the team's time zone is not configured (the log names the
		// local day). std::logic_error inside an open transaction.

		// Adds an entry at `at` for `user_id`, as a correction (terminal 0,
		// "correction-<id>"), and returns its id. 0 when refused: the actor
		// does not hold edit_attendance now, no editor lookup was given, the
		// account does not exist or is neither a student nor someone with
		// entries already (a former student; attendance is only ever about
		// students, spec §1-2), `at` is after now, the reason is longer
		// than max_reason_length, or the time zone is unset. The reason is
		// optional and stored trimmed.
		long long add_correction(long long actor, long long user_id, std::chrono::sys_seconds at, std::string reason);

		// Sets an entry aside with a reason, which must not be blank. False
		// when refused, as above, or when the entry does not exist or is
		// already set aside. The entry itself is never touched.
		bool void_entry(long long actor, long long entry_id, std::string reason);

		// One student's corrections, newest first.
		std::vector<correction_log_entry> log_for(long long user_id);

		// ── The forgotten sign-out notice (attendance spec §6) ───────────

		// Records that the student has seen the notice for `day` (they opened
		// it, or viewed that day on their record). True when this wrote the
		// row; false when it was already there, and then nothing is written.
		bool mark_notice_seen(long long user_id, year_month_day day);

		// The student's days, newest first, that have a forgotten sign-out
		// now and no seen row: what the bell's Attendance group shows.
		// Derived, never stored (spec §6), so a correction that supplies the
		// departure, or sets the arrival aside, clears its day at once.
		// Bounded to the current season (1 August onwards) up to the end of
		// today, because the bell asks this on every page a student opens:
		// two indexed reads, one student's season of entries and their seen
		// rows. A forgotten day from last season is no longer a notice.
		std::vector<year_month_day> unseen_forgotten_days(long long user_id, sys_seconds now, const time_zone* zone);

		// The editor lookup every correction asks. Until one is given, every
		// correction is refused.
		void set_editors(editor_lookup editors);

		int schema_version();

		// ── Hooks, run on auth::user_db's session inside its transaction ─────
		// Raw SQL, because that session has never mapped these tables; and on
		// that session, because it already holds the write lock (see
		// user_db::add_removal_hook). Each takes the time it stamps on what
		// it writes, so a hook and assign_number never write from two
		// different clocks.

		// The removal hook. Deletes the account's number, history, entries,
		// voids of those entries, correction-log rows about the account,
		// notice marks and the roster rows that carry its name, then writes a
		// roster remove when it held a number. Rows the account touched as an
		// actor on someone else's record stay; they name it by id only.
		static void purge_user(long long user_id, Wt::Dbo::Session& session, std::chrono::sys_seconds at);

		// The role-change hook: leaving the student role removes the number.
		// Entries stay (spec §2), so past seasons still count.
		static void on_role_change(long long user_id, auth::role from, auth::role to, Wt::Dbo::Session& session,
		                           std::chrono::sys_seconds at);

		// For whatever renames an account, when something does: nothing can
		// today (spec §2). Writes a roster upsert under the new name when the
		// account holds a number, so the terminal does not greet a stale one.
		// `name` is the terminal name (see person::name).
		static void on_rename(long long user_id, const std::string& name, Wt::Dbo::Session& session,
		                      std::chrono::sys_seconds at);

		// Adds purge_user and on_role_change to a user_db's hook lists, each
		// stamping the time `clock` gives (the system clock when empty).
		// Hand it the clock given to set_clock, if any.
		static void install_hooks(auth::user_db& users, clock_fn clock = {});

	private:
		// Lettering schedules write on this domain's connection.
		friend class schedule_db;

		std::chrono::sys_seconds now() const;

		// add_entry's body, on dbo() inside a transaction the caller already
		// holds (record() holds one across the holder lookup too).
		added_entry add_entry_locked(const new_entry& entry);
		// Whether `actor` may correct attendance, asked through m_editors
		// under the caller's write lock.
		bool may_correct_locked(long long actor) const;
		// assign_number's body; `actor`, when given, is re-checked under the
		// lock.
		std::optional<std::string> assign_number_checked(std::optional<long long> actor, long long user_id,
		                                                 const std::string& number);
		void write_correction_log(long long user_id, long long actor, sys_seconds at, correction_action action,
		                          long long entry_id, year_month_day day, const std::string& reason);
		// The resend and stored-refusal checks record() and
		// refuse_malformed() share, under the caller's lock.
		std::optional<record_result> answer_resend(const std::string& client_entry_id);
		record_result                store_refusal(long long terminal_id, const std::string& client_entry_id,
		                                           const std::string& number, std::optional<sys_seconds> occurred_at,
		                                           refusal_reason reason, sys_seconds received_at);

		// This thread's connection for the attendance domain, shared with every other
		// attendance_db on the same file (db/shared_connection.hpp); this object opens
		// nothing of its own. Guarded writes ask it for BEGIN IMMEDIATE
		// (db::read_then_write) before their transaction opens.
		db::shared_domain m_shared;

		Wt::Dbo::Session&      dbo() const { return m_shared.dbo(); }
		db::immediate_sqlite3& conn() const { return m_shared.conn(); }
		person_lookup          m_people;
		editor_lookup          m_editors;
		clock_fn               m_clock;
	};
} // namespace attendance
