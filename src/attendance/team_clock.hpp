#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

// The team's time zone, and the calendar arithmetic attendance does in it
// (attendance spec §3). A day is a calendar date in the team's zone, never
// UTC: a visit that ends at 7 p.m. in Chicago is on that evening's day, not
// the next morning's.
//
// No Wt here, and no database: everything below is pure but for the one
// process-wide setting.
namespace attendance
{
	using std::chrono::sys_seconds;
	using std::chrono::time_zone;
	using std::chrono::year_month_day;

	// The setting's name, for every sentence that has to name it.
	inline constexpr std::string_view timezone_setting = "NORTHTOWN_TIMEZONE";

	// The zone an IANA name names, or nullopt when the name is blank or not
	// one the zone database knows. Never throws.
	std::optional<const time_zone*> zone_named(std::string_view name);

	// Set once at startup, from NORTHTOWN_TIMEZONE (environment, then
	// wt_config.xml; see main.cpp). Tests call it too.
	void set_team_zone_name(std::string name);

	// The team's zone: nullopt when the setting is unset or unknown. There
	// is deliberately no UTC fallback — every caller refuses with a sentence
	// naming the setting instead (spec §3).
	std::optional<const time_zone*> team_zone();

	// The calendar date `at` falls on in `zone`.
	year_month_day local_day(sys_seconds at, const time_zone* zone);

	// [start, end) of a local day, as instants. Not always 24 hours apart:
	// the spring-forward day is 23 and the fall-back day 25. A local
	// midnight that does not exist (a zone whose change is at midnight) is
	// the instant the day actually began.
	std::pair<sys_seconds, sys_seconds> day_bounds(year_month_day day, const time_zone* zone);

	// A day as "YYYY-MM-DD", and back. The parse is strict — exactly that
	// shape, and a real date — and nullopt for anything else.
	std::string                   iso_day(year_month_day day);
	std::optional<year_month_day> parse_iso_day(std::string_view text);

	// The season runs 1 August to 31 July (global constraints). One constant,
	// so a team whose year turns over elsewhere changes one line.
	inline constexpr std::chrono::month season_start_month = std::chrono::August;

	struct season_range
	{
		year_month_day first;
		year_month_day last; // inclusive
		std::string    name; // "2026–27", with an en dash
	};

	// The season `day` falls in.
	season_range season_of(year_month_day day);

	// The season `now` falls in, by its local day.
	season_range current_season(sys_seconds now, const time_zone* zone);
} // namespace attendance
