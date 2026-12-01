#include "schedule_section.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WDateTime.h>
#include <Wt/WText.h>

#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "content/needs_input.hpp"
#include "widgets/date_text.hpp"
#include "widgets/section_heading.hpp"
#include "widgets/ui_text.hpp"

namespace
{
	// title_tag varies by caller because heading levels must not skip and must
	// not repeat a level for different things: "upcoming" nests event titles
	// directly under the section's heading, "schedule" under a season heading,
	// and both move up one when the section has no heading of its own
	// (ui::child_heading_tag).
	void add_event_list(Wt::WContainerWidget*           parent,
	                    const std::vector<event_entry>& events,
	                    const std::string&              title_tag,
	                    const display::date_format&     formats)
	{
		auto* const list = parent->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("event-list");

		for(const auto& event: events)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("event");

			// <time> with a machine-readable datetime, so the date is available
			// to assistive technology and to anything parsing the page.
			// The wall time the editor typed: its own date, no zone.
			auto* const when = item->addNew<Wt::WText>(
			  Wt::WString::fromUTF8(display::long_date(ui::calendar_day(event.starts_at.date()), formats)));
			when->setInline(true);
			when->setHtmlTagName("time");
			when->setAttributeValue("datetime", event.starts_at.toString("yyyy-MM-dd").toUTF8());
			when->setStyleClass("event-date");

			auto* const title = item->addNew<Wt::WText>(event.title);
			title->setInline(false);
			title->setHtmlTagName(title_tag);

			if(content::is_shown_text(event.location))
			{
				auto* const where = item->addNew<Wt::WText>(event.location);
				where->setInline(false);
				where->setStyleClass("event-location");
			}

			if(content::is_shown_text(event.description))
			{
				auto* const description = item->addNew<Wt::WText>(event.description);
				description->setInline(false);
			}
		}
	}

	// An event's title identifies it: one whose title is blank or a
	// NEEDS-INPUT marker is not listed at all.
	std::vector<event_entry> visible(std::vector<event_entry> events)
	{
		std::erase_if(events, [](const event_entry& event) { return !content::is_shown_text(event.title); });
		return events;
	}

	void add_empty_state(Wt::WContainerWidget* parent, const std::string& message)
	{
		auto* const text = parent->addNew<Wt::WText>(message);
		text->setInline(false);
		text->setStyleClass("empty-state");
	}
} // namespace

namespace
{
	// `now` as the wall time in `zone` (UTC's when there is none), in the same
	// zoneless form as an event's starts_at, so the two compare as wall times.
	Wt::WDateTime wall_clock(std::chrono::sys_seconds now, const std::chrono::time_zone* zone)
	{
		using namespace std::chrono;
		const auto local = zone != nullptr ? zone->to_local(now) : local_seconds{now.time_since_epoch()};
		const auto day   = floor<days>(local);
		const year_month_day date{day};
		const hh_mm_ss       time{local - day};
		return Wt::WDateTime{Wt::WDate{static_cast<int>(date.year()), static_cast<int>(static_cast<unsigned>(date.month())),
		                               static_cast<int>(static_cast<unsigned>(date.day()))},
		                     Wt::WTime{static_cast<int>(time.hours().count()), static_cast<int>(time.minutes().count()),
		                               static_cast<int>(time.seconds().count())}};
	}
} // namespace

std::unique_ptr<Wt::WWidget> make_schedule_section(const section_entry& section, content_db& content,
                                                   const display::date_format& formats, const std::chrono::time_zone* zone,
                                                   std::chrono::sys_seconds now)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-schedule");

	const bool has_heading = ui::add_section_heading(container.get(), section);

	if(section.type == "upcoming")
	{
		const auto events = visible(content.load_upcoming_events(wall_clock(now, zone)));
		if(events.empty())
		{
			add_empty_state(container.get(), "No upcoming events are scheduled right now. Check back soon.");
		}
		else
		{
			add_event_list(container.get(), events, ui::child_heading_tag(has_heading), formats);
		}
		return container;
	}

	// A season whose events are all hidden is not drawn, heading included.
	std::vector<std::pair<int, std::vector<event_entry>>> seasons;
	for(auto& [season, events]: content.load_events_by_season())
	{
		if(auto shown = visible(std::move(events)); !shown.empty())
		{
			seasons.emplace_back(season, std::move(shown));
		}
	}
	if(seasons.empty())
	{
		add_empty_state(container.get(), "The season schedule has not been published yet.");
		return container;
	}

	for(const auto& [season, events]: seasons)
	{
		ui::add_heading(container.get(), ui::child_heading_tag(has_heading), std::to_string(season) + " Season");
		add_event_list(container.get(), events, ui::child_heading_tag(has_heading, 2), formats);
	}
	return container;
}
