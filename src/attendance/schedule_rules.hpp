#pragma once

#include <chrono>
#include <cstddef>
#include <expected>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "attendance/lettering.hpp"

// Schedules (spec 2026-12-17-attendance-lettering-design.md): what a
// schedule's name and threshold may be, when two meetings overlap, and the
// planner that turns a weekly pattern into meetings. Pure: no Wt and no
// database. A meeting here is wall times on a local date; its instants go
// through window_of in the zone a caller hands in (the planner's, to find a
// date the spring change empties), or are the write's to check.
namespace attendance
{
	inline constexpr std::size_t schedule_name_max = 80, meetings_per_schedule_max = 1000;
	inline constexpr int         default_threshold = 80, max_pattern_days = 366;
	// Extra-credit windows a schedule may hold, apart from its meetings.
	inline constexpr int extra_credit_max = 1000;

	enum class schedule_error
	{
		not_found,
		blank_name,
		name_too_long,
		name_taken,
		bad_threshold,
		bad_times,
		bad_date,
		overlaps,
		meeting_gone,
		too_many_meetings,
		no_days,
		dates_reversed,
		pattern_too_long,
		nothing_to_add,
		not_a_student,
		not_assigned,
		window_bad_times,
		all_in_meetings,
		too_many_windows,
		window_gone,
		failed,
	};

	std::string schedule_refusal(schedule_error e);

	// A pattern that adds nothing: with no date in the clocks' gap,
	// schedule_refusal(nothing_to_add); with every date in it, "No meetings
	// to add: every date falls in the hour the clocks skip."; with both,
	// a sentence naming both counts.
	std::string nothing_to_add_sentence(int overlapping, int in_clock_gap);

	// The Dates tab's month folds: today's month is drawn open, and the next
	// month too when today and the six days after it reach into it.
	bool month_drawn_open(std::chrono::year_month month, std::chrono::year_month_day today);

	// Tabs, CR and LF read as spaces, the ends trimmed and every run of
	// spaces one; then 1 to schedule_name_max code points.
	std::expected<std::string, schedule_error> schedule_name_from(std::string_view typed);

	// A whole number 1 to 100, surrounding spaces and one trailing '%'
	// allowed ("80", " 80 ", "80%").
	std::expected<int, schedule_error> threshold_from(std::string_view typed);

	// ASCII lower-case: names are unique under this key.
	std::string name_key(std::string_view name);

	// Same day, and each starts before the other ends: touching is no overlap.
	bool overlaps(const meeting& a, const meeting& b);

	// The first meeting in `existing` (ignoring the one whose id is
	// `except_id`, when not 0) that `m` overlaps.
	std::optional<meeting> first_overlap(const meeting& m, const std::vector<meeting>& existing,
	                                     long long except_id = 0);

	// Every wall minute of the window is inside one of the meetings on its
	// day (meetings on other days ignored): it would add no extra credit.
	// The one rule for "inside meetings": decided on wall minutes, as the
	// store refuses a window, never on instants.
	bool all_inside_meetings(const extra_credit& w, const std::vector<meeting>& meetings);

	// A row of the Dates tab: a meeting (meetings[index]) or a window
	// (windows[index]) of the lists given to dates_order.
	struct dates_row
	{
		bool        window = false;
		std::size_t index  = 0;

		friend bool operator==(const dates_row&, const dates_row&) = default;
	};

	// The Dates tab's one order of meetings and windows: by day, then start;
	// at one minute a meeting before a window, then by id. The tab draws its
	// rows in it and the focus after a remove follows it.
	std::vector<dates_row> dates_order(const std::vector<meeting>&      meetings,
	                                   const std::vector<extra_credit>& windows);

	// bad_times when a time is outside 0..1439 or end <= start.
	std::optional<schedule_error> meeting_refusal(const meeting& m);

	// bad_date for a day that is not a date; window_bad_times when a time is
	// outside 0..1439, end <= start, or (given a zone) the spring change
	// makes the window no time at all (collapses, below).
	std::optional<schedule_error> window_refusal(const extra_credit& w, const time_zone* zone = nullptr);

	// std::chrono::weekday has no operator<, so a set of them needs an
	// order: Sunday first, as c_encoding() counts.
	struct weekday_order
	{
		bool operator()(std::chrono::weekday a, std::chrono::weekday b) const
		{
			return a.c_encoding() < b.c_encoding();
		}
	};
	using weekday_set = std::set<std::chrono::weekday, weekday_order>;

	struct pattern
	{
		weekday_set          days;
		std::chrono::minutes start{0}, end{0};
		year_month_day       first{}, last{};
	};

	// A meeting the spring daylight-saving change makes no time at all: both
	// its wall times inside the skipped hour, which window_of puts at the
	// same transition instant (a start in the gap and an end after it is a
	// real, shorter meeting). False without a zone: nothing to check.
	bool collapses(const meeting& m, const time_zone* zone);

	struct pattern_plan
	{
		std::vector<meeting> to_add;
		int                  skipped{0}; // overlapping a meeting already there
		int                  no_time{0}; // collapses in `zone`: the clocks went forward
	};

	// The pattern's dates sorted as plan_pattern sorts them (to_add, skipped,
	// no_time), with none of its refusals: for saying why a plan that
	// refused nothing_to_add has nothing.
	pattern_plan tally_pattern(const pattern& p, const std::vector<meeting>& existing,
	                           const time_zone* zone = nullptr);

	// The pattern's meetings, oldest first, each with id 0. A date whose
	// meeting collapses in `zone` is skipped and counted in no_time (checked
	// first, so such a date is never also an overlap); a date whose meeting
	// overlaps one in `existing` is skipped and counted in skipped. Refuses
	// no_days, bad_times, dates_reversed, pattern_too_long (more than
	// max_pattern_days counting both ends), nothing_to_add (no date on the
	// chosen days, or every one is skipped) and too_many_meetings (existing
	// plus to_add over meetings_per_schedule_max).
	std::expected<pattern_plan, schedule_error> plan_pattern(const pattern& p, const std::vector<meeting>& existing,
	                                                         const time_zone* zone = nullptr);
} // namespace attendance
