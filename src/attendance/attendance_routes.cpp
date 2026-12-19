#include "attendance/attendance_routes.hpp"

#include <array>
#include <charconv>
#include <vector>

#include "auth/capability.hpp"
#include "paths.hpp"

namespace attendance
{
	namespace
	{
		struct column_slug
		{
			sort_column      column;
			std::string_view slug;
		};

		constexpr std::array<column_slug, 4> column_slugs{{
		  {sort_column::name, "name"},
		  {sort_column::hours, "hours"},
		  {sort_column::days, "days"},
		  {sort_column::unknown_days, "unknown"},
		}};

		constexpr std::string_view descending_suffix = "-desc";

		// The last segment of a record's path when its day list is open.
		constexpr std::string_view days_segment = "days";
		// The segment that names the day page (correct_day).
		constexpr std::string_view day_segment = "day";

		std::vector<std::string_view> split(std::string_view rest)
		{
			std::vector<std::string_view> out;
			while(!rest.empty())
			{
				const auto slash = rest.find('/');
				out.push_back(rest.substr(0, slash));
				if(slash == std::string_view::npos)
				{
					break;
				}
				rest.remove_prefix(slash + 1);
				if(rest.empty())
				{
					// A trailing slash names the same screen.
					break;
				}
			}
			return out;
		}

		// A positive id, digits only: "/attendance/student/42x" names nothing.
		long long id_from(std::string_view digits)
		{
			if(digits.empty() || digits.size() > 18)
			{
				return 0;
			}
			for(const char c: digits)
			{
				if(c < '0' || c > '9')
				{
					return 0;
				}
			}
			long long value = 0;
			std::from_chars(digits.data(), digits.data() + digits.size(), value);
			return value;
		}

		// A schedule's, meeting's or student's id: id_from, and no leading
		// zero either, so each id has one spelling ("012" names nothing).
		long long strict_id_from(std::string_view digits)
		{
			if(digits.starts_with('0'))
			{
				return 0;
			}
			return id_from(digits);
		}

		constexpr std::string_view schedules_segment = "schedules";
		constexpr std::string_view meetings_segment  = "meetings";
		constexpr std::string_view students_segment  = "students";
		constexpr std::string_view extra_segment     = "extra";

		// The parts after "schedules", exactly the shapes the path builders
		// print; anything else nullopt (the 404).
		std::optional<schedule_route> schedule_route_from(const std::vector<std::string_view>& parts)
		{
			using page = schedule_route::page;
			if(parts.empty())
			{
				return schedule_route{.what = page::list};
			}
			if(parts.size() == 1 && parts[0] == "new")
			{
				return schedule_route{.what = page::new_schedule};
			}
			const auto id = strict_id_from(parts[0]);
			if(id <= 0)
			{
				return std::nullopt;
			}
			if(parts.size() == 1)
			{
				return schedule_route{.what = page::schedule, .schedule_id = id};
			}
			if(parts.size() == 2 && parts[1] == "edit")
			{
				return schedule_route{.what = page::edit, .schedule_id = id};
			}
			if(parts.size() == 2 && parts[1] == "dates")
			{
				return schedule_route{.what = page::dates, .schedule_id = id};
			}
			if(parts.size() != 3)
			{
				return std::nullopt;
			}
			if(parts[1] == meetings_segment)
			{
				if(parts[2] == "new")
				{
					return schedule_route{.what = page::meeting_new, .schedule_id = id};
				}
				if(parts[2] == "pattern")
				{
					return schedule_route{.what = page::pattern, .schedule_id = id};
				}
				const auto meeting = strict_id_from(parts[2]);
				if(meeting <= 0)
				{
					return std::nullopt;
				}
				return schedule_route{.what = page::meeting, .schedule_id = id, .meeting_id = meeting};
			}
			if(parts[1] == extra_segment)
			{
				if(parts[2] == "new")
				{
					return schedule_route{.what = page::extra_new, .schedule_id = id};
				}
				const auto extra = strict_id_from(parts[2]);
				if(extra <= 0)
				{
					return std::nullopt;
				}
				return schedule_route{.what = page::extra, .schedule_id = id, .extra_id = extra};
			}
			if(parts[1] == students_segment)
			{
				if(parts[2] == "assign")
				{
					return schedule_route{.what = page::assign, .schedule_id = id};
				}
				const auto user = strict_id_from(parts[2]);
				if(user <= 0)
				{
					return std::nullopt;
				}
				return schedule_route{.what = page::student, .schedule_id = id, .user_id = user};
			}
			return std::nullopt;
		}

		std::string with_range(std::string base, const std::optional<range_text>& range)
		{
			if(range.has_value())
			{
				base += "/range/" + range->from + "/" + range->to;
			}
			return base;
		}
	} // namespace

	std::string sort_slug(sort_order order)
	{
		for(const auto& [column, slug]: column_slugs)
		{
			if(column == order.column)
			{
				return std::string{slug} + (order.descending ? std::string{descending_suffix} : std::string{});
			}
		}
		return "name";
	}

	std::optional<sort_order> sort_named(std::string_view slug)
	{
		bool descending = false;
		if(slug.ends_with(descending_suffix))
		{
			descending = true;
			slug.remove_suffix(descending_suffix.size());
		}
		for(const auto& [column, name]: column_slugs)
		{
			if(name == slug)
			{
				return sort_order{.column = column, .descending = descending};
			}
		}
		return std::nullopt;
	}

	route parse_route(std::string_view path)
	{
		if(path == paths::attendance_path)
		{
			return route{.kind = screen_kind::table};
		}
		if(!path.starts_with(paths::attendance_prefix))
		{
			return {};
		}
		const auto parts = split(path.substr(paths::attendance_prefix.size()));
		if(parts.empty())
		{
			return route{.kind = screen_kind::table};
		}

		route       r;
		std::size_t at = 0;
		if(parts[0] == "me")
		{
			if(parts.size() == 1)
			{
				return route{.kind = screen_kind::own_record};
			}
			if(parts.size() == 2 && parts[1] == days_segment)
			{
				return route{.kind = screen_kind::own_record, .days_open = true};
			}
			return {};
		}
		if(parts[0] == schedules_segment)
		{
			auto schedule = schedule_route_from({parts.begin() + 1, parts.end()});
			if(!schedule.has_value())
			{
				return {};
			}
			return route{.kind = screen_kind::schedules, .schedule = schedule};
		}
		if(parts[0] == "terminals")
		{
			if(parts.size() != 1)
			{
				return {};
			}
			return route{.kind = screen_kind::terminals};
		}
		if(parts[0] == "by-day")
		{
			r.kind = screen_kind::by_day;
			at     = 1;
		}
		else if(parts[0] == "student")
		{
			if(parts.size() < 2 || id_from(parts[1]) <= 0)
			{
				return {};
			}
			r.kind       = screen_kind::record;
			r.student_id = id_from(parts[1]);
			at           = 2;
			// "day", then at most a real date, and nothing else: no range
			// and no "days".
			if(at < parts.size() && parts[at] == day_segment)
			{
				r.kind = screen_kind::correct_day;
				if(parts.size() == at + 1)
				{
					return r;
				}
				const auto day = parts.size() == at + 2 ? parse_iso_day(parts[at + 1]) : std::nullopt;
				if(!day.has_value())
				{
					return {};
				}
				r.day = day;
				return r;
			}
		}
		else
		{
			r.kind = screen_kind::table;
		}

		// Then "range/<from>/<to>", then (the table only) "sort/<column>" or
		// (a record or Team by day) "days", each at most once and in that
		// order.
		if(at < parts.size() && parts[at] == "range")
		{
			if(at + 2 >= parts.size() || parts[at + 1].empty() || parts[at + 2].empty())
			{
				return {};
			}
			r.range = range_text{.from = std::string{parts[at + 1]}, .to = std::string{parts[at + 2]}};
			at += 3;
		}
		if(at < parts.size() && parts[at] == "sort" && r.kind == screen_kind::table)
		{
			if(at + 1 >= parts.size())
			{
				return {};
			}
			const auto order = sort_named(parts[at + 1]);
			if(!order.has_value())
			{
				return {};
			}
			r.sort = *order;
			at += 2;
		}
		if(at < parts.size() && parts[at] == days_segment &&
		   (r.kind == screen_kind::record || r.kind == screen_kind::by_day))
		{
			r.days_open = true;
			++at;
		}
		if(at != parts.size())
		{
			return {};
		}
		return r;
	}

	std::string table_path(const std::optional<range_text>& range, sort_order sort)
	{
		auto path = with_range(std::string{paths::attendance_path}, range);
		if(sort != sort_order{})
		{
			path += "/sort/" + sort_slug(sort);
		}
		// Bare, it is the one form Wt's httpd will not route (see
		// table_root).
		return path == paths::attendance_path ? std::string{table_root} : path;
	}

	std::string by_day_path(const std::optional<range_text>& range)
	{
		return with_range(std::string{paths::attendance_prefix} + "by-day", range);
	}

	std::string by_day_days_path(const std::optional<range_text>& range)
	{
		return by_day_path(range) + "/" + std::string{days_segment};
	}

	std::string record_path(long long student_id, const std::optional<range_text>& range)
	{
		return with_range(std::string{paths::attendance_prefix} + "student/" + std::to_string(student_id), range);
	}

	std::string record_days_path(long long student_id, const std::optional<range_text>& range)
	{
		return record_path(student_id, range) + "/" + std::string{days_segment};
	}

	std::string schedule_path(long long id)
	{
		return std::string{schedules_root} + "/" + std::to_string(id);
	}

	std::string schedule_edit_path(long long id)
	{
		return schedule_path(id) + "/edit";
	}

	std::string schedule_dates_path(long long id)
	{
		return schedule_path(id) + "/dates";
	}

	std::string meeting_new_path(long long id)
	{
		return schedule_path(id) + "/" + std::string{meetings_segment} + "/new";
	}

	std::string pattern_path(long long id)
	{
		return schedule_path(id) + "/" + std::string{meetings_segment} + "/pattern";
	}

	std::string meeting_path(long long id, long long meeting_id)
	{
		return schedule_path(id) + "/" + std::string{meetings_segment} + "/" + std::to_string(meeting_id);
	}

	std::string extra_new_path(long long id)
	{
		return schedule_path(id) + "/" + std::string{extra_segment} + "/new";
	}

	std::string extra_path(long long id, long long extra_id)
	{
		return schedule_path(id) + "/" + std::string{extra_segment} + "/" + std::to_string(extra_id);
	}

	std::string assign_path(long long id)
	{
		return schedule_path(id) + "/" + std::string{students_segment} + "/assign";
	}

	std::string assigned_path(long long id, long long user_id)
	{
		return schedule_path(id) + "/" + std::string{students_segment} + "/" + std::to_string(user_id);
	}

	std::string day_page_path(long long student_id, std::optional<year_month_day> day)
	{
		auto path = record_path(student_id) + "/" + std::string{day_segment};
		if(day.has_value())
		{
			path += "/" + iso_day(*day);
		}
		return path;
	}

	bool may_view_team(const auth::session_data& session)
	{
		return session.logged_in && auth::can(session.capabilities, auth::capability::view_attendance);
	}

	bool may_view_record(const auth::session_data& session, long long student_id)
	{
		if(may_view_team(session))
		{
			return true;
		}
		// The owner rule (spec §1): a student, and only their own. A mentor
		// who was once a student sees none, their own past included.
		return session.logged_in && session.user_role == auth::role::student && session.user_id == student_id &&
		       student_id > 0;
	}

	bool may_correct_record(const auth::session_data& session, long long student_id)
	{
		return session.logged_in && session.user_id != student_id && student_id > 0 &&
		       auth::can(session.capabilities, auth::capability::edit_attendance);
	}

	decision decide(const route& r, const auth::session_data& session)
	{
		using kind = decision::kind;
		switch(r.kind)
		{
		case screen_kind::table:
		case screen_kind::by_day:
		case screen_kind::schedules:
			return decision{.what = may_view_team(session) ? kind::render : kind::not_found};
		case screen_kind::record:
			return decision{.what = may_view_record(session, r.student_id) ? kind::render : kind::not_found};
		case screen_kind::correct_day:
			return decision{.what = may_correct_record(session, r.student_id) ? kind::render : kind::not_found};
		case screen_kind::own_record:
			if(session.logged_in && session.user_role == auth::role::student)
			{
				return decision{.what = kind::redirect,
				                .redirect_to =
				                  r.days_open ? record_days_path(session.user_id) : record_path(session.user_id)};
			}
			if(may_view_team(session))
			{
				return decision{.what = kind::redirect, .redirect_to = std::string{table_root}};
			}
			return {};
		case screen_kind::terminals:
		case screen_kind::not_found:
			return {};
		}
		return {};
	}

	std::string member_link_path(const std::string& path, const auth::session_data& session)
	{
		// The same condition northtown_app uses to give a student the
		// own_record_path link rather than the coach table's.
		if(!session.logged_in || session.user_role != auth::role::student || may_view_team(session) ||
		   session.user_id <= 0)
		{
			return path;
		}
		const auto own = record_path(session.user_id);
		if(path == own)
		{
			return std::string{own_record_path};
		}
		if(path.starts_with(own + "/"))
		{
			return std::string{own_record_path} + path.substr(own.size());
		}
		return path;
	}

	std::string long_day(year_month_day day, const display::date_format& formats)
	{
		return display::long_date(day, formats);
	}

	std::string short_day(year_month_day day, const display::date_format& formats)
	{
		return display::plain_date(day, formats);
	}

	resolved_range resolve_range(const std::optional<range_text>& range, sys_seconds now, const time_zone* zone,
	                             const display::date_format& formats)
	{
		const auto     season = current_season(now, zone);
		resolved_range out{.first  = season.first,
		                   .last   = season.last,
		                   .season = true,
		                   .label  = "the " + season.name + " school year, " + short_day(season.first, formats) +
		                            " to " + short_day(season.last, formats)};
		if(!range.has_value())
		{
			return out;
		}

		const auto from = parse_iso_day(range->from);
		const auto to   = parse_iso_day(range->to);
		if(!from.has_value() || !to.has_value())
		{
			out.problem = "That range is not two dates written as year-month-day, so this shows " + out.label + ".";
			return out;
		}
		if(std::chrono::sys_days{*to} < std::chrono::sys_days{*from})
		{
			out.problem = "That range ends before it starts, so this shows " + out.label + ".";
			return out;
		}
		if(range_too_long(*from, *to))
		{
			out.problem = "That range is longer than four years, so this shows " + out.label + ".";
			return out;
		}

		out.first   = *from;
		out.last    = *to;
		out.season  = false;
		out.carried = range;
		out.label =
		  *from == *to ? short_day(*from, formats) : short_day(*from, formats) + " to " + short_day(*to, formats);
		return out;
	}

	std::optional<range_text> usable_range(const std::optional<range_text>& range)
	{
		if(!range.has_value())
		{
			return std::nullopt;
		}
		const auto from = parse_iso_day(range->from);
		const auto to   = parse_iso_day(range->to);
		if(!from.has_value() || !to.has_value() || std::chrono::sys_days{*to} < std::chrono::sys_days{*from} ||
		   range_too_long(*from, *to))
		{
			return std::nullopt;
		}
		return range;
	}

	bool range_too_long(year_month_day first, year_month_day last)
	{
		const auto days_counting_both_ends = (std::chrono::sys_days{last} - std::chrono::sys_days{first}).count() + 1;
		return days_counting_both_ends > max_range_days;
	}

	std::pair<sys_seconds, sys_seconds> range_bounds(const resolved_range& range, const time_zone* zone)
	{
		return {day_bounds(range.first, zone).first, day_bounds(range.last, zone).second};
	}
} // namespace attendance
