#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

#include <optional>
#include <string>

struct event_entry
{
	long long     id{0};
	std::string   title;
	Wt::WDateTime starts_at;
	Wt::WDateTime ends_at;
	std::string   location;
	std::string   description;
	int           season{0};
	std::string   kind;
	// As robot_entry::published.
	bool          published{true};
	// Which parts of the event are set (content migration version 3).
	// starts_at holds the date, and the start time unless all_day (then
	// midnight). ends_at holds whichever end parts are set: the end date at
	// midnight with has_end_date alone, the start's date at the end time
	// with has_end_time alone, both with both, and nothing with neither.
	bool          all_day{false};
	bool          has_end_time{false};
	bool          has_end_date{false};
};

struct event_record
{
	std::string   title;
	Wt::WDateTime starts_at;
	Wt::WDateTime ends_at;
	std::string   location;
	std::string   description;
	int           season{0};
	std::string   kind;
	bool          published{true};
	bool          all_day{false};
	bool          has_end_time{false};
	bool          has_end_date{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, title, "title");
		Wt::Dbo::field(a, starts_at, "starts_at");
		Wt::Dbo::field(a, ends_at, "ends_at");
		Wt::Dbo::field(a, location, "location");
		Wt::Dbo::field(a, description, "description");
		Wt::Dbo::field(a, season, "season");
		Wt::Dbo::field(a, kind, "kind");
		Wt::Dbo::field(a, published, "published");
		Wt::Dbo::field(a, all_day, "all_day");
		Wt::Dbo::field(a, has_end_time, "has_end_time");
		Wt::Dbo::field(a, has_end_date, "has_end_date");
	}
};

namespace content
{
	// The flags of an event stored before they existed (a row before content
	// migration version 3, or event JSON with none of the keys: a draft, an
	// working copy, a History snapshot, an old export), worked out from its
	// times and never defaulted to false, which would drop an end date and
	// an end time on the next publish or revert. The migration and every
	// JSON reader call this; nothing else may guess.
	inline void derive_event_flags(event_entry& e)
	{
		e.all_day      = false;
		e.has_end_time = e.ends_at.isValid();
		e.has_end_date = e.ends_at.isValid() && e.starts_at.isValid() && e.ends_at.date() > e.starts_at.date();
	}

	enum class event_phase { upcoming, happening, ended };

	// The instant the event ends, in the same wall-clock time as its fields:
	// its end time when it has one; otherwise the end of its last day (the
	// next day's midnight), the last day being the end date when it has one
	// and the start's date when not. nullopt for an event with no start.
	inline std::optional<Wt::WDateTime> event_end(const event_entry& e)
	{
		if(!e.starts_at.isValid())
		{
			return std::nullopt;
		}
		if(e.has_end_time && !e.all_day && e.ends_at.isValid())
		{
			return e.ends_at;
		}
		const auto last_day = e.has_end_date && e.ends_at.isValid() ? e.ends_at.date() : e.starts_at.date();
		return Wt::WDateTime{last_day.addDays(1), Wt::WTime{0, 0}};
	}

	// Where an event stands at a wall-clock time: not yet started
	// ("upcoming"), started and not ended ("Happening now"), or ended (in
	// neither list, still in the season schedule). `now_wall` is the team's
	// wall clock (ui::wall_clock), never UTC, because the event's own times
	// are the wall times its editor typed. An event with no start is ended:
	// it is never listed as coming or on.
	inline event_phase phase_of(const event_entry& e, const Wt::WDateTime& now_wall)
	{
		const auto end = event_end(e);
		if(!end.has_value() || now_wall >= *end)
		{
			return event_phase::ended;
		}
		return now_wall < e.starts_at ? event_phase::upcoming : event_phase::happening;
	}
} // namespace content
