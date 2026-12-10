#include "attendance/team_clock.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <mutex>
#include <stdexcept>

#include "text.hpp"

namespace attendance
{
	namespace
	{
		// Written once at startup and read on every request thereafter; the
		// mutex is for the tests that set it more than once, and costs
		// nothing next to the zone lookup.
		std::mutex& zone_mutex()
		{
			static std::mutex m;
			return m;
		}

		std::string& zone_name()
		{
			static std::string name;
			return name;
		}
	} // namespace

	std::optional<const time_zone*> zone_named(std::string_view name)
	{
		const auto trimmed = text::trim(name);
		if(trimmed.empty())
		{
			return std::nullopt;
		}
		try
		{
			return std::chrono::locate_zone(trimmed);
		}
		catch(const std::runtime_error&)
		{
			// An unknown name, or no zone database at all (an image built
			// without tzdata): the same answer either way, never UTC.
			return std::nullopt;
		}
	}

	void set_team_zone_name(std::string name)
	{
		const std::lock_guard lock{zone_mutex()};
		zone_name() = std::move(name);
	}

	std::optional<const time_zone*> team_zone()
	{
		std::string name;
		{
			const std::lock_guard lock{zone_mutex()};
			name = zone_name();
		}
		return zone_named(name);
	}

	year_month_day local_day(sys_seconds at, const time_zone* zone)
	{
		const auto local = zone->to_local(at);
		return year_month_day{std::chrono::floor<std::chrono::days>(local)};
	}

	std::pair<sys_seconds, sys_seconds> day_bounds(year_month_day day, const time_zone* zone)
	{
		// choose::earliest settles an ambiguous midnight, and for one that
		// does not exist to_sys gives the transition instant either way.
		const auto start_of = [zone](std::chrono::local_days d) {
			return std::chrono::time_point_cast<std::chrono::seconds>(
			  zone->to_sys(std::chrono::local_seconds{d}, std::chrono::choose::earliest));
		};
		const std::chrono::local_days first{day};
		return {start_of(first), start_of(first + std::chrono::days{1})};
	}

	std::string iso_day(year_month_day day)
	{
		return std::format("{:%F}", std::chrono::sys_days{day});
	}

	std::optional<year_month_day> parse_iso_day(std::string_view text)
	{
		if(text.size() != 10 || text[4] != '-' || text[7] != '-')
		{
			return std::nullopt;
		}
		const auto digits = [](std::string_view part, auto& out) {
			if(!std::ranges::all_of(part, [](char c) { return c >= '0' && c <= '9'; }))
			{
				return false;
			}
			const auto [end, ec] = std::from_chars(part.data(), part.data() + part.size(), out);
			return ec == std::errc{} && end == part.data() + part.size();
		};
		int      y = 0;
		unsigned m = 0;
		unsigned d = 0;
		if(!digits(text.substr(0, 4), y) || !digits(text.substr(5, 2), m) || !digits(text.substr(8, 2), d))
		{
			return std::nullopt;
		}
		const year_month_day day{std::chrono::year{y}, std::chrono::month{m}, std::chrono::day{d}};
		if(!day.ok())
		{
			return std::nullopt;
		}
		return day;
	}

	season_range current_season(sys_seconds now, const time_zone* zone)
	{
		return season_of(local_day(now, zone));
	}

	season_range season_of(year_month_day day)
	{
		const auto start = day.month() >= season_start_month ? day.year() : day.year() - std::chrono::years{1};
		const auto end   = start + std::chrono::years{1};

		season_range season;
		season.first = start / season_start_month / 1;
		// The day before the next season's first.
		season.last = year_month_day{std::chrono::sys_days{end / season_start_month / 1} - std::chrono::days{1}};
		season.name = std::format("{}–{:02}", static_cast<int>(start), static_cast<int>(end) % 100);
		return season;
	}
} // namespace attendance
