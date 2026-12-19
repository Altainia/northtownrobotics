#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// The attendance domain's tables (attendance spec §2), all in northtown.db.
//
// Every one is mapped so that createTables() builds it on a fresh database,
// including the ones nothing in this file reads yet (entries, voids, the
// correction log, terminals, refusals, notice marks): attendance_db::purge_user
// deletes from them, and a DELETE against a table that does not exist fails
// the whole account removal.
//
// Reads and writes go through raw SQL on purpose (see attendance_db.cpp): the
// removal and role-change hooks run on auth::user_db's session, which has
// never mapped any of these classes, and one set of statements for both
// sessions is one set of statements to get right. The mapping is the schema.
//
// Times are UTC. A null WDateTime is SQL NULL: `until` on the current history
// row, `revoked_at` on a live terminal.
namespace attendance
{
	// attendance_number: one row per numbered student. Unique on user_id and
	// on number (the indexes are created by attendance_db's constructor).
	struct number_record
	{
		long long     user_id{0};
		std::string   number;
		Wt::WDateTime assigned_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, number, "number");
			Wt::Dbo::field(a, assigned_at, "assigned_at");
		}
	};

	// attendance_number_history: who held a number, from when until when. An
	// entry is credited to whoever held its number at occurred_at, so a
	// weekend of queued entries followed by a reassignment credits nobody
	// wrongly. `until` is null while current. Half-open: [from, until).
	struct number_history_record
	{
		std::string   number;
		long long     user_id{0};
		Wt::WDateTime from;
		Wt::WDateTime until;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, number, "number");
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, from, "held_from");
			Wt::Dbo::field(a, until, "held_until");
		}
	};

	// attendance_entry: one key press, exactly as it arrived. Never edited.
	// Unique on client_entry_id, across terminals, so a resent entry is recorded once whichever key it
	// comes under. source is "terminal" or "correction" (terminal_id 0 for the
	// latter).
	struct entry_record
	{
		long long     user_id{0};
		Wt::WDateTime occurred_at;
		Wt::WDateTime received_at;
		long long     terminal_id{0};
		std::string   client_entry_id;
		std::string   source;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, occurred_at, "occurred_at");
			Wt::Dbo::field(a, received_at, "received_at");
			Wt::Dbo::field(a, terminal_id, "terminal_id");
			Wt::Dbo::field(a, client_entry_id, "client_entry_id");
			Wt::Dbo::field(a, source, "source");
		}
	};

	// attendance_void: an entry set aside, with the reason. The entry stays.
	struct void_record
	{
		long long     entry_id{0};
		long long     voided_by{0};
		Wt::WDateTime voided_at;
		std::string   reason;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, entry_id, "entry_id");
			Wt::Dbo::field(a, voided_by, "voided_by");
			Wt::Dbo::field(a, voided_at, "voided_at");
			Wt::Dbo::field(a, reason, "reason");
		}
	};

	// attendance_correction_log: every correction. user_id is the student
	// whose record it is; actor_id who made it. action is "added" or
	// "voided"; day is the local day it belongs to, "YYYY-MM-DD".
	struct correction_log_record
	{
		long long     user_id{0};
		long long     actor_id{0};
		Wt::WDateTime at;
		std::string   action;
		long long     entry_id{0};
		std::string   day;
		std::string   reason;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, actor_id, "actor_id");
			Wt::Dbo::field(a, at, "at");
			Wt::Dbo::field(a, action, "action");
			Wt::Dbo::field(a, entry_id, "entry_id");
			Wt::Dbo::field(a, day, "day");
			Wt::Dbo::field(a, reason, "reason");
		}
	};

	// attendance_notice_seen: a forgotten sign-out notice the student has
	// opened. day is "YYYY-MM-DD", local.
	struct notice_seen_record
	{
		long long     user_id{0};
		std::string   day;
		Wt::WDateTime seen_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, day, "day");
			Wt::Dbo::field(a, seen_at, "seen_at");
		}
	};

	// attendance_terminal: a registered terminal. key_hash is the SHA-256 of
	// the key; the plaintext is shown once, at registration.
	struct terminal_record
	{
		std::string   name;
		std::string   key_hash;
		Wt::WDateTime registered_at;
		Wt::WDateTime revoked_at;
		Wt::WDateTime last_seen_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, name, "name");
			Wt::Dbo::field(a, key_hash, "key_hash");
			Wt::Dbo::field(a, registered_at, "registered_at");
			Wt::Dbo::field(a, revoked_at, "revoked_at");
			Wt::Dbo::field(a, last_seen_at, "last_seen_at");
		}
	};

	// attendance_roster_change: the terminal's list, as a numbered change log.
	// The row id IS the seq: SQLite AUTOINCREMENT never reuses one, even
	// after a delete, so seq is strictly increasing for the life of the file.
	//
	// kind is "upsert" or "remove". user_id is the account an upsert names,
	// never sent to the terminal: it is what lets a takedown delete the
	// rows that carry a removed student's name (attendance_db::purge_user),
	// and what ties the current list back to the log. A remove carries no
	// name, and user_id 0.
	struct roster_change_record
	{
		std::string   kind;
		std::string   number;
		std::string   name;
		long long     user_id{0};
		Wt::WDateTime at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, kind, "kind");
			Wt::Dbo::field(a, number, "number");
			Wt::Dbo::field(a, name, "name");
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, at, "at");
		}
	};

	// attendance_refused: an entry the site would not record, kept so an
	// admin can see it. The raw number as typed, not a user. occurred_at is
	// null when the entry's time could not be read.
	//
	// client_entry_id is the terminal's own id for the entry, or empty when it
	// sent none that could be read. With one, a resent refusal is stored once
	// (attendance_db::record looks it up under the write lock, and a partial
	// unique index on client_entry_id holds it, across terminals).
	struct refused_record
	{
		std::string   number;
		Wt::WDateTime occurred_at;
		long long     terminal_id{0};
		std::string   reason;
		Wt::WDateTime received_at;
		std::string   client_entry_id;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, number, "number");
			Wt::Dbo::field(a, occurred_at, "occurred_at");
			Wt::Dbo::field(a, terminal_id, "terminal_id");
			Wt::Dbo::field(a, reason, "reason");
			Wt::Dbo::field(a, received_at, "received_at");
			Wt::Dbo::field(a, client_entry_id, "client_entry_id");
		}
	};

	// ── Lettering schedules (attendance v2; schedule_db) ───────────────

	// attendance_schedule: a named set of meetings and the share of them a
	// student must attend to letter. name_key is the name ASCII lower-cased
	// (schedule_rules' name_key), unique under idx_attendance_schedule_name_key.
	struct schedule_record
	{
		std::string name;
		std::string name_key;
		int         threshold{80};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, name, "name");
			Wt::Dbo::field(a, name_key, "name_key");
			Wt::Dbo::field(a, threshold, "threshold");
		}
	};

	// attendance_meeting: one local date ("YYYY-MM-DD") and a start and end
	// wall time on it, in minutes from local midnight. Its instants are the
	// team's zone's, worked out on every read (lettering's window_of).
	struct meeting_record
	{
		long long   schedule_id{0};
		std::string day;
		int         start_minute{0};
		int         end_minute{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, schedule_id, "schedule_id");
			Wt::Dbo::field(a, day, "day");
			Wt::Dbo::field(a, start_minute, "start_minute");
			Wt::Dbo::field(a, end_minute, "end_minute");
		}
	};

	// attendance_extra_credit: an extra-credit window, stored exactly as a
	// meeting is (day, start and end minute) but never a meeting.
	struct extra_credit_record
	{
		long long   schedule_id{0};
		std::string day;
		int         start_minute{0};
		int         end_minute{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, schedule_id, "schedule_id");
			Wt::Dbo::field(a, day, "day");
			Wt::Dbo::field(a, start_minute, "start_minute");
			Wt::Dbo::field(a, end_minute, "end_minute");
		}
	};

	// attendance_schedule_student: a student assigned to a schedule from a
	// local date ("YYYY-MM-DD") on. Only ever a Student: the removal and
	// role-change hooks delete the rows.
	struct assignment_record
	{
		long long   schedule_id{0};
		long long   user_id{0};
		std::string from_day;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, schedule_id, "schedule_id");
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, from_day, "from_day");
		}
	};
} // namespace attendance
