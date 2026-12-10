#include "schedule_section.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WDateTime.h>
#include <Wt/WText.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "content/needs_input.hpp"
#include "display/event_when.hpp"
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
	void add_event_list(Wt::WContainerWidget* parent, const std::vector<event_entry>& events,
	                    const std::string& title_tag, const display::date_format& formats,
	                    std::chrono::year this_year)
	{
		auto* const list = parent->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("event-list");

		for(const auto& event: events)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("event");

			// <time> with a machine-readable datetime (the start: its date, and
			// its time unless all day), so it is available to assistive
			// technology and to anything parsing the page. The wall times the
			// editor typed: their own dates, no zone.
			auto* const when = item->addNew<Wt::WText>();
			ui::set_plain_text(when, display::event_when(event, formats, this_year));
			when->setInline(true);
			when->setHtmlTagName("time");
			when->setAttributeValue(
			  "datetime", event.starts_at.toString(event.all_day ? "yyyy-MM-dd" : "yyyy-MM-ddTHH:mm").toUTF8());
			when->setStyleClass("event-date");

			auto* const title = item->addNew<Wt::WText>();
			// Plain, before the text: stored text a person typed, shown as
			// typed, never as markup (ui_text.hpp).
			ui::set_plain_text(title, event.title);
			title->setInline(false);
			title->setHtmlTagName(title_tag);

			if(content::is_shown_text(event.location))
			{
				auto* const where = item->addNew<Wt::WText>();
				ui::set_plain_text(where, event.location);
				where->setInline(false);
				where->setStyleClass("event-location");
			}

			if(content::is_shown_text(event.description))
			{
				auto* const description = item->addNew<Wt::WText>();
				ui::set_plain_text(description, event.description);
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

	// `event` into `events`, which is ordered by starts_at, after any that
	// start at the same time (the query's order keeps ties as stored).
	void insert_by_start(std::vector<event_entry>& events, const event_entry& event)
	{
		const auto at = std::ranges::find_if(
		  events, [&event](const event_entry& listed) { return listed.starts_at > event.starts_at; });
		events.insert(at, event);
	}

	void add_empty_state(Wt::WContainerWidget* parent, const std::string& message)
	{
		auto* const text = parent->addNew<Wt::WText>(message);
		text->setInline(false);
		text->setStyleClass("empty-state");
	}
} // namespace

std::unique_ptr<Wt::WWidget> make_schedule_section(const section_entry& section, content_db& content,
                                                   const display::date_format&   formats,
                                                   const std::chrono::time_zone* zone,
                                                   std::chrono::sys_seconds      now,
                                                   std::optional<event_entry>    replacement)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-schedule");

	const bool has_heading = ui::add_section_heading(container.get(), section);
	// A date outside the team's current year carries its year
	// (display::event_when), so a December reader is not told a January
	// event, or one next school year, is this year's.
	const auto this_year = std::chrono::year{ui::wall_clock(now, zone).date().year()};

	if(section.type == "upcoming")
	{
		const auto wall_now = ui::wall_clock(now, zone);
		auto       listed   = content.load_upcoming_events(wall_now);
		if(replacement.has_value())
		{
			std::erase_if(listed, [&replacement](const event_entry& event) { return event.id == replacement->id; });
			if(content::phase_of(*replacement, wall_now) != content::event_phase::ended)
			{
				insert_by_start(listed, *replacement);
			}
		}
		// Started and not ended is "Happening now", never under an
		// "upcoming" heading: when any is on, both lists get a heading of
		// their own. With none on, the list is drawn as it always was.
		// Each list keeps the query's order.
		std::vector<event_entry> happening;
		std::vector<event_entry> events;
		for(auto& event: visible(std::move(listed)))
		{
			auto& into = content::phase_of(event, wall_now) == content::event_phase::happening ? happening : events;
			into.push_back(std::move(event));
		}
		const auto empty_message = "No upcoming events are scheduled right now. Check back soon.";
		if(happening.empty())
		{
			if(events.empty())
			{
				add_empty_state(container.get(), empty_message);
			}
			else
			{
				add_event_list(container.get(), events, ui::child_heading_tag(has_heading), formats, this_year);
			}
			return container;
		}
		ui::add_heading(container.get(), ui::child_heading_tag(has_heading), "Happening now");
		add_event_list(container.get(), happening, ui::child_heading_tag(has_heading, 2), formats, this_year);
		ui::add_heading(container.get(), ui::child_heading_tag(has_heading), "Coming up");
		if(events.empty())
		{
			add_empty_state(container.get(), empty_message);
		}
		else
		{
			add_event_list(container.get(), events, ui::child_heading_tag(has_heading, 2), formats, this_year);
		}
		return container;
	}

	// A season whose events are all hidden is not drawn, heading included.
	auto by_season = content.load_events_by_season();
	if(replacement.has_value())
	{
		for(auto& [season, events]: by_season)
		{
			std::erase_if(events, [&replacement](const event_entry& event) { return event.id == replacement->id; });
		}
		// Newest season first, as load_events_by_season orders them.
		auto at = std::ranges::find_if(
		  by_season, [&replacement](const auto& group) { return group.first <= replacement->season; });
		if(at == by_season.end() || at->first != replacement->season)
		{
			at = by_season.emplace(at, replacement->season, std::vector<event_entry>{});
		}
		insert_by_start(at->second, *replacement);
	}

	std::vector<std::pair<int, std::vector<event_entry>>> seasons;
	for(auto& [season, events]: by_season)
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
		add_event_list(container.get(), events, ui::child_heading_tag(has_heading, 2), formats, this_year);
	}
	return container;
}
