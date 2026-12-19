#include "attendance/schedule_rules.hpp"

#include <algorithm>
#include <iterator>
#include <tuple>

#include "auth/display_name_rules.hpp"
#include "text.hpp"

namespace attendance
{
	std::string schedule_refusal(schedule_error e)
	{
		switch(e)
		{
		case schedule_error::not_found:
			return "That schedule no longer exists.";
		case schedule_error::blank_name:
			return "Enter a name for the schedule.";
		case schedule_error::name_too_long:
			return "A schedule's name can be at most 80 characters.";
		case schedule_error::name_taken:
			return "Another schedule already has that name.";
		case schedule_error::bad_threshold:
			return "Enter a whole percentage from 1 to 100.";
		case schedule_error::bad_times:
			return "A meeting must end after it starts, on the same day.";
		case schedule_error::bad_date:
			return "Enter a date.";
		case schedule_error::overlaps:
			return "This meeting overlaps another meeting on the same day.";
		case schedule_error::meeting_gone:
			return "That meeting is no longer in the schedule.";
		case schedule_error::too_many_meetings:
			return "A schedule can have at most 1,000 meetings.";
		case schedule_error::no_days:
			return "Choose at least one day of the week.";
		case schedule_error::dates_reversed:
			return "The last date must be on or after the first.";
		case schedule_error::pattern_too_long:
			return "Choose a first and last date within a year of each other.";
		case schedule_error::nothing_to_add:
			return "There is no meeting to add: no date in that range is on the days chosen, or each one overlaps "
			       "a meeting already in the schedule.";
		case schedule_error::not_a_student:
			return "Only students can be assigned.";
		case schedule_error::not_assigned:
			return "That student is no longer assigned to this schedule.";
		case schedule_error::window_bad_times:
			return "An extra-credit window must end after it starts, on the same day.";
		case schedule_error::all_in_meetings:
			return "This time is all inside meetings, so it adds no extra credit.";
		case schedule_error::too_many_windows:
			return "A schedule can have at most 1,000 extra-credit windows.";
		case schedule_error::window_gone:
			return "That extra-credit window no longer exists.";
		case schedule_error::failed:
			break;
		}
		return "The schedule could not be saved. Try again in a moment.";
	}

	std::string nothing_to_add_sentence(int overlapping, int in_clock_gap)
	{
		if(in_clock_gap <= 0)
		{
			return schedule_refusal(schedule_error::nothing_to_add);
		}
		if(overlapping <= 0)
		{
			return "No meetings to add: every date falls in the hour the clocks skip.";
		}
		const auto overlap =
		  overlapping == 1 ? std::string{"1 date overlaps"} : std::to_string(overlapping) + " dates overlap";
		const auto gap = std::to_string(in_clock_gap) + (in_clock_gap == 1 ? " falls" : " fall");
		return "No meetings to add: " + overlap + " a meeting already in the schedule and " + gap +
		       " in the hour the clocks skip.";
	}

	bool month_drawn_open(std::chrono::year_month month, std::chrono::year_month_day today)
	{
		const std::chrono::year_month this_month{today.year(), today.month()};
		if(month == this_month)
		{
			return true;
		}
		const std::chrono::year_month_day week_end{std::chrono::sys_days{today} + std::chrono::days{6}};
		return month == this_month + std::chrono::months{1} &&
		       std::chrono::year_month{week_end.year(), week_end.month()} == month;
	}

	std::expected<std::string, schedule_error> schedule_name_from(std::string_view typed)
	{
		std::string collapsed;
		collapsed.reserve(typed.size());
		for(const char c: typed)
		{
			const bool space = c == ' ' || c == '\t' || c == '\r' || c == '\n';
			if(space)
			{
				if(!collapsed.empty() && collapsed.back() != ' ')
				{
					collapsed += ' ';
				}
			}
			else
			{
				collapsed += c;
			}
		}
		if(!collapsed.empty() && collapsed.back() == ' ')
		{
			collapsed.pop_back();
		}
		// Nothing a reader would see (zero-width, bidi or control characters
		// alone, or Unicode spaces) is as blank as nothing typed.
		if(auth::draws_no_text(collapsed))
		{
			return std::unexpected(schedule_error::blank_name);
		}
		std::size_t points = 0;
		for(std::size_t at = 0; at < collapsed.size(); at += text::decode_utf8(collapsed, at).length)
		{
			++points;
		}
		if(points > schedule_name_max)
		{
			return std::unexpected(schedule_error::name_too_long);
		}
		return collapsed;
	}

	std::expected<int, schedule_error> threshold_from(std::string_view typed)
	{
		auto digits = text::trim(typed);
		if(digits.ends_with('%'))
		{
			digits.remove_suffix(1);
			digits = text::trim(digits);
		}
		if(digits.empty() || digits.size() > 3)
		{
			return std::unexpected(schedule_error::bad_threshold);
		}
		int value = 0;
		for(const char c: digits)
		{
			if(!text::is_ascii_digit(c))
			{
				return std::unexpected(schedule_error::bad_threshold);
			}
			value = value * 10 + (c - '0');
		}
		if(value < 1 || value > 100)
		{
			return std::unexpected(schedule_error::bad_threshold);
		}
		return value;
	}

	std::string name_key(std::string_view name)
	{
		std::string key{name};
		for(auto& c: key)
		{
			c = text::to_lower(c);
		}
		return key;
	}

	bool overlaps(const meeting& a, const meeting& b)
	{
		return a.day == b.day && a.start < b.end && b.start < a.end;
	}

	std::optional<meeting> first_overlap(const meeting& m, const std::vector<meeting>& existing, long long except_id)
	{
		for(const auto& other: existing)
		{
			if(except_id != 0 && other.id == except_id)
			{
				continue;
			}
			if(overlaps(m, other))
			{
				return other;
			}
		}
		return std::nullopt;
	}

	bool all_inside_meetings(const extra_credit& w, const std::vector<meeting>& meetings)
	{
		std::vector<meeting> that_day;
		std::ranges::copy_if(meetings, std::back_inserter(that_day),
		                     [&w](const meeting& m) { return m.day == w.day; });
		std::ranges::sort(that_day, {}, &meeting::start);
		// The first minute not yet covered, walked forward through the
		// meetings in start order.
		auto covered_to = w.start;
		for(const auto& m: that_day)
		{
			if(m.start > covered_to)
			{
				break;
			}
			covered_to = std::max(covered_to, m.end);
			if(covered_to >= w.end)
			{
				return true;
			}
		}
		return covered_to >= w.end;
	}

	std::vector<dates_row> dates_order(const std::vector<meeting>&      meetings,
	                                   const std::vector<extra_credit>& windows)
	{
		struct keyed
		{
			std::tuple<std::chrono::sys_days, std::chrono::minutes, bool, long long> key;
			dates_row                                                                row;
		};
		std::vector<keyed> rows;
		rows.reserve(meetings.size() + windows.size());
		for(std::size_t i = 0; i < meetings.size(); ++i)
		{
			const auto& m = meetings[i];
			rows.push_back({{std::chrono::sys_days{m.day}, m.start, false, m.id}, {.window = false, .index = i}});
		}
		for(std::size_t i = 0; i < windows.size(); ++i)
		{
			const auto& w = windows[i];
			rows.push_back({{std::chrono::sys_days{w.day}, w.start, true, w.id}, {.window = true, .index = i}});
		}
		std::ranges::stable_sort(rows, {}, &keyed::key);
		std::vector<dates_row> out;
		out.reserve(rows.size());
		std::ranges::transform(rows, std::back_inserter(out), &keyed::row);
		return out;
	}

	std::optional<schedule_error> meeting_refusal(const meeting& m)
	{
		using std::chrono::minutes;
		if(m.start < minutes{0} || m.end > minutes{1439} || m.end <= m.start)
		{
			return schedule_error::bad_times;
		}
		return std::nullopt;
	}

	std::optional<schedule_error> window_refusal(const extra_credit& w, const time_zone* zone)
	{
		if(!w.day.ok())
		{
			return schedule_error::bad_date;
		}
		const meeting shape{.id = w.id, .day = w.day, .start = w.start, .end = w.end};
		if(meeting_refusal(shape).has_value() || collapses(shape, zone))
		{
			return schedule_error::window_bad_times;
		}
		return std::nullopt;
	}

	bool collapses(const meeting& m, const time_zone* zone)
	{
		if(zone == nullptr)
		{
			return false;
		}
		const auto w = window_of(m, zone);
		return w.end <= w.start;
	}

	std::expected<pattern_plan, schedule_error> plan_pattern(const pattern& p, const std::vector<meeting>& existing,
	                                                         const time_zone* zone)
	{
		using std::chrono::sys_days;
		if(p.days.empty())
		{
			return std::unexpected(schedule_error::no_days);
		}
		if(meeting_refusal(meeting{0, p.first, p.start, p.end}))
		{
			return std::unexpected(schedule_error::bad_times);
		}
		if(!p.first.ok() || !p.last.ok())
		{
			return std::unexpected(schedule_error::bad_date);
		}
		const sys_days first{p.first};
		const sys_days last{p.last};
		if(last < first)
		{
			return std::unexpected(schedule_error::dates_reversed);
		}
		if((last - first).count() + 1 > max_pattern_days)
		{
			return std::unexpected(schedule_error::pattern_too_long);
		}
		auto plan = tally_pattern(p, existing, zone);
		if(plan.to_add.empty())
		{
			return std::unexpected(schedule_error::nothing_to_add);
		}
		if(existing.size() + plan.to_add.size() > meetings_per_schedule_max)
		{
			return std::unexpected(schedule_error::too_many_meetings);
		}
		return plan;
	}

	pattern_plan tally_pattern(const pattern& p, const std::vector<meeting>& existing, const time_zone* zone)
	{
		using std::chrono::days;
		using std::chrono::sys_days;
		pattern_plan plan;
		if(!p.first.ok() || !p.last.ok())
		{
			return plan;
		}
		const sys_days last{p.last};
		for(auto d = sys_days{p.first}; d <= last; d += days{1})
		{
			if(!p.days.contains(std::chrono::weekday{d}))
			{
				continue;
			}
			const meeting m{0, std::chrono::year_month_day{d}, p.start, p.end};
			if(collapses(m, zone))
			{
				++plan.no_time;
				continue;
			}
			if(first_overlap(m, existing))
			{
				++plan.skipped;
				continue;
			}
			plan.to_add.push_back(m);
		}
		return plan;
	}
} // namespace attendance
