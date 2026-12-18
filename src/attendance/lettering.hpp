#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "attendance/team_clock.hpp"
#include "attendance/visits.hpp"

// Lettering (spec 2026-12-17-attendance-lettering-design.md, "The rules"):
// a student's credit for each meeting of a schedule, the figures over those
// meetings, and the standing a coach sees. Nothing here is stored: credit is
// the overlap of the day's derived visits with the meeting, worked out again
// on every read, so a correction to the day changes the next read.
//
// No Wt and no database. Standing is decided on whole seconds and a whole
// percent, never a double, so a boundary never flips on rounding; a shown
// percentage rounds toward caution (so far and best possible down, needs up).
namespace attendance
{
	// A meeting: one local date, and a start and an end wall time on it.
	struct meeting
	{
		long long            id{0};
		year_month_day       day{};
		std::chrono::minutes start{0}; // wall time from local midnight
		std::chrono::minutes end{0};   // after start, same day
		friend bool          operator==(const meeting&, const meeting&) = default;
	};

	struct meeting_window
	{
		sys_seconds start{};
		sys_seconds end{};
	};

	// The meeting's instants. Each wall time goes through
	// zone->to_sys(local, choose::earliest): an ambiguous time is its first
	// occurrence, and a time the spring change skips is the transition
	// instant. So a meeting across a change is its real length.
	meeting_window window_of(const meeting& m, const time_zone* zone);

	// ended: end <= now; in_progress: start <= now < end (the half-open rule
	// derive_day uses for its days).
	enum class meeting_phase
	{
		to_come,
		in_progress,
		ended,
	};

	struct meeting_credit
	{
		std::chrono::seconds credited{0};
		// An unpaired arrival on a day that has ended (a forgotten sign-out)
		// that began before the meeting's end.
		bool needs_sign_out{false};
	};

	// The overlap rule over one day's visits (the day the meeting is on): a
	// paired visit credits its overlap with the window; a forgotten
	// sign-out's visit credits nothing, and marks the meeting when it began
	// before the meeting's end; an open visit (still in the building)
	// credits its overlap up to the meeting's end once the meeting has
	// ended, and nothing before.
	meeting_credit credit_for(const meeting_window& w, const day_record& day, sys_seconds now);

	struct meeting_result
	{
		meeting              m;
		meeting_window       window;
		std::chrono::seconds length{0}; // window.end - window.start: real elapsed time
		meeting_phase        phase{meeting_phase::to_come};
		std::chrono::seconds credited{0};           // 0 unless ended
		bool                 needs_sign_out{false}; // only when ended

		// Ended, nothing credited, and no forgotten sign-out to account for.
		bool absent() const;
		// floor(100 * credited / length); 0 unless ended.
		int share_percent() const;
	};

	// The meetings on or after `from`, ordered by (day, start, id), each with
	// its phase and credit. `entries` are one student's; derive_day runs once
	// per date.
	std::vector<meeting_result> results_for(const std::vector<meeting>& meetings, year_month_day from,
	                                        const std::vector<entry_view>& entries, sys_seconds now,
	                                        const time_zone* zone);

	struct figures
	{
		std::chrono::seconds scheduled_so_far{0};
		std::chrono::seconds credited{0};
		std::chrono::seconds still_to_come{0};
		int                  ended{0};
		int                  to_come{0}; // in-progress meetings included
		int                  needs_sign_out{0};
		friend bool          operator==(const figures&, const figures&) = default;
	};

	figures figures_of(const std::vector<meeting_result>& results);

	// credited ÷ scheduled so far, rounded down; nullopt while no meeting has
	// ended.
	std::optional<int> so_far_percent(const figures& f);
	// (credited + still to come) ÷ (scheduled so far + still to come),
	// rounded down; nullopt when there are no meetings.
	std::optional<int> best_possible_percent(const figures& f);
	// (threshold × total − credited) ÷ still to come, rounded up; may be 0 or
	// less (nothing more needed) or over 100 (more than is left); nullopt
	// when nothing is left.
	std::optional<int> needs_percent(const figures& f, int threshold);

	enum class standing
	{
		no_meetings,
		cant_reach,
		close,
		on_track,
		// Credit has reached the threshold: banked already while meetings
		// are to come, or at the end. Attendance never says a student
		// lettered, which weighs more than attendance.
		met,
		// The schedule has ended short of the threshold.
		not_met,
	};

	standing standing_of(const figures& f, int threshold);
	// "No meetings", "Can't reach", "Close", "On track", "Met", "Not met".
	std::string_view standing_label(standing s);
	// "none", "cant-reach", "close", "on-track", "met", "not-met".
	std::string_view standing_slug(standing s);
	// The schedules list's Behind: Close, Can't reach and Not met.
	bool is_behind(standing s);
	// How many of each standing, in the order Close, Can't reach, Not met, On
	// track, Met, No meetings, a standing with none left out.
	std::vector<std::pair<standing, int>> standing_counts(const std::vector<standing>& standings);
	// The at-risk fold is drawn open when anyone is Close: the one standing
	// a coach can still act on. `counts` is standing_counts', which holds no
	// standing with none.
	bool at_risk_drawn_open(const std::vector<std::pair<standing, int>>& counts);
	// The coach's pill: the label, and for Close " — needs N% of what's left".
	std::string standing_text(standing s, const figures& f, int threshold);
	// The at-risk column: "N%", "More than is left" (over 100), "Nothing
	// more" (0 or less), "—" (nothing left).
	std::string needs_text(const figures& f, int threshold);

	// After each ended meeting, cumulative credited ÷ cumulative scheduled,
	// rounded down; nullopt for a meeting not ended.
	std::vector<std::optional<int>> running_percent(const std::vector<meeting_result>& results);

	struct risk_row
	{
		long long   user_id{0};
		std::string name;
		figures     f;
		standing    s{standing::on_track};
	};

	// Worst first: Can't reach and Not met, then Close by needs
	// (highest first), then On track, then Met, then No
	// meetings; ties by so far (lowest first, none yet last), then name.
	void sort_worst_first(std::vector<risk_row>& rows, int threshold);
} // namespace attendance
