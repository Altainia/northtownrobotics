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
// planner that turns a weekly pattern into meetings. Pure: no Wt, no
// database, and no zone. A meeting here is wall times on a local date; its
// instants (and a meeting the spring change makes zero seconds long) are the
// write's to check, through window_of.
namespace attendance
{
	inline constexpr std::size_t schedule_name_max = 80, meetings_per_schedule_max = 1000;
	inline constexpr int         default_threshold = 80, max_pattern_days = 366;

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
		failed,
	};

	std::string schedule_refusal(schedule_error e);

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

	// bad_times when a time is outside 0..1439 or end <= start.
	std::optional<schedule_error> meeting_refusal(const meeting& m);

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

	struct pattern_plan
	{
		std::vector<meeting> to_add;
		int                  skipped{0};
	};

	// The pattern's meetings, oldest first, each with id 0. A date whose
	// meeting overlaps one in `existing` is skipped and counted. Refuses
	// no_days, bad_times, dates_reversed, pattern_too_long (more than
	// max_pattern_days counting both ends), nothing_to_add (no date on the
	// chosen days, or every one overlaps) and too_many_meetings (existing
	// plus to_add over meetings_per_schedule_max).
	std::expected<pattern_plan, schedule_error> plan_pattern(const pattern& p, const std::vector<meeting>& existing);
} // namespace attendance
