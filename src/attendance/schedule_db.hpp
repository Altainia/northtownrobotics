#pragma once

#include <Wt/Dbo/Session.h>

#include <chrono>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "attendance/attendance_db.hpp"
#include "attendance/lettering.hpp"
#include "attendance/schedule_rules.hpp"

// Lettering schedules (spec 2026-12-17-attendance-lettering-design.md): the
// schedules, their meetings and the students assigned to them, on the
// attendance domain's connection (attendance v2). Nothing about credit is
// stored here: lettering.hpp works it out on every read.
//
// Every write takes the write lock first (db::begin_immediate; already inside
// a transaction, `failed` and nothing written), then reads again under it
// what it depends on: the schedule (`not_found`), the other names
// (`name_taken`), the schedule's meetings (`overlaps`, `too_many_meetings`,
// `meeting_gone`, and a pattern planned again), the assignment
// (`not_assigned`) and each student's role, through the person lookup. A
// Wt::Dbo::Exception is logged, rolled back and answered `failed`.
//
// A meeting's wall times go through the team's zone when it is set: one the
// spring daylight-saving change makes zero seconds long (both times inside the
// skipped hour) is refused `bad_times`, and a pattern skips that date and
// counts it apart from the dates it skipped for overlapping (no_time). While
// the zone is unset nothing can be checked, and every schedules screen
// refuses anyway.
namespace attendance
{
	struct schedule_entry
	{
		long long   id{0};
		std::string name;
		int         threshold{default_threshold};
		friend bool operator==(const schedule_entry&, const schedule_entry&) = default;
	};

	// A student assigned to a schedule, counted from `from` on.
	struct assignment
	{
		long long      user_id{0};
		year_month_day from{};
		friend bool    operator==(const assignment&, const assignment&) = default;
	};

	// The list screen's row: the schedule, its first and last meetings (none
	// without meetings) and how many students are assigned.
	struct schedule_summary
	{
		schedule_entry         schedule;
		std::optional<meeting> first, last;
		int                    students{0};
	};

	// What a pattern actually added under the lock, and how many of its dates
	// it skipped: overlapping a meeting, and apart, empty at the spring change.
	struct pattern_added
	{
		int added{0};
		int skipped{0};
		int no_time{0};
	};

	// An assign refused: not_a_student names the first account that is not a
	// Student now; otherwise user_id is 0.
	struct assign_refused
	{
		schedule_error error{schedule_error::failed};
		long long      user_id{0};
	};

	class schedule_db
	{
	public:
		schedule_db(attendance_db& store, person_lookup people);

		// Every schedule, by name ignoring ASCII case.
		std::vector<schedule_summary> schedules();
		std::optional<schedule_entry> find(long long id);
		// By day, then start, then id.
		std::vector<meeting> meetings_of(long long schedule_id);
		// By user id.
		std::vector<assignment> assignments_of(long long schedule_id);
		// The student's schedules, by name ignoring ASCII case.
		std::vector<std::pair<schedule_entry, assignment>> assignments_for(long long user_id);

		// The name and threshold as typed (schedule_name_from, threshold_from).
		std::expected<long long, schedule_error> create(std::string_view name, std::string_view threshold);
		std::expected<void, schedule_error> update(long long id, std::string_view name, std::string_view threshold);
		// The schedule, its meetings and its assignments, in one write.
		std::expected<void, schedule_error> remove(long long id);

		// m.id is ignored; answers the new meeting's id.
		std::expected<long long, schedule_error> add_meeting(long long schedule_id, const meeting& m);
		// plan_pattern again over the meetings read under the lock.
		std::expected<pattern_added, schedule_error> add_pattern(long long schedule_id, const pattern& p);
		// m.id names the meeting, which must be this schedule's.
		std::expected<void, schedule_error> update_meeting(long long schedule_id, const meeting& m);
		std::expected<void, schedule_error> remove_meeting(long long schedule_id, long long meeting_id);

		// Extra-credit windows (attendance v3), by day, start, id. A window is
		// never a meeting: schedules()' first and last never see one.
		std::vector<extra_credit> extra_credit_of(long long schedule_id);
		// w.id is ignored; answers the new window's id.
		std::expected<long long, schedule_error> add_extra_credit(long long schedule_id, const extra_credit& w);
		// w.id names the window, which must be this schedule's.
		std::expected<void, schedule_error> update_extra_credit(long long schedule_id, const extra_credit& w);
		std::expected<void, schedule_error> remove_extra_credit(long long schedule_id, long long window_id);

		// All or nothing: the first account that is not a Student now refuses
		// the whole assign, naming it. Anyone already assigned is skipped,
		// their from date kept. Answers how many were newly assigned.
		std::expected<int, assign_refused>  assign(long long schedule_id, const std::vector<long long>& users,
		                                           year_month_day from);
		std::expected<void, schedule_error> change_from(long long schedule_id, long long user_id, year_month_day from);
		std::expected<void, schedule_error> unassign(long long schedule_id, long long user_id);

		// The attendance domain's session on this thread, for a test that
		// holds a transaction open around a write. Nothing in src/ calls this.
		Wt::Dbo::Session& session_for_test() { return dbo(); }

	private:
		Wt::Dbo::Session&      dbo() const { return m_store.dbo(); }
		db::immediate_sqlite3& conn() const { return m_store.conn(); }

		attendance_db& m_store;
		person_lookup  m_people;
	};
} // namespace attendance
