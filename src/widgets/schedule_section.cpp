#include "schedule_section.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WDateTime.h>
#include <Wt/WText.h>

#include <chrono>

namespace
{
	// title_tag varies by caller because heading levels must not skip and must
	// not repeat a level for different things: "upcoming" nests event titles
	// directly under the section h2, so they are h3; "schedule" nests them
	// under a season h3, so they are h4.
	void add_event_list(Wt::WContainerWidget*           parent,
	                    const std::vector<event_entry>& events,
	                    const char*                     title_tag,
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
			const auto  date = event.starts_at.date();
			auto* const when = item->addNew<Wt::WText>(Wt::WString::fromUTF8(
			  display::long_date(std::chrono::year{date.year()} / date.month() / date.day(), formats)));
			when->setInline(true);
			when->setHtmlTagName("time");
			when->setAttributeValue("datetime", event.starts_at.toString("yyyy-MM-dd").toUTF8());
			when->setStyleClass("event-date");

			auto* const title = item->addNew<Wt::WText>(event.title);
			title->setInline(false);
			title->setHtmlTagName(title_tag);

			if(!event.location.empty())
			{
				auto* const where = item->addNew<Wt::WText>(event.location);
				where->setInline(false);
				where->setStyleClass("event-location");
			}

			if(!event.description.empty())
			{
				auto* const description = item->addNew<Wt::WText>(event.description);
				description->setInline(false);
			}
		}
	}

	void add_empty_state(Wt::WContainerWidget* parent, const std::string& message)
	{
		auto* const text = parent->addNew<Wt::WText>(message);
		text->setInline(false);
		text->setStyleClass("empty-state");
	}
} // namespace

std::unique_ptr<Wt::WWidget> make_schedule_section(const section_entry& section, content_db& content,
                                                   const display::date_format& formats)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-schedule");

	if(!section.heading.empty())
	{
		auto* const heading = container->addNew<Wt::WText>(section.heading);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	if(section.type == "upcoming")
	{
		const auto events = content.load_upcoming_events(Wt::WDateTime::currentDateTime());
		if(events.empty())
		{
			add_empty_state(container.get(), "No upcoming events are scheduled right now. Check back soon.");
		}
		else
		{
			// Section heading is h2, so event titles are h3.
			add_event_list(container.get(), events, "h3", formats);
		}
		return container;
	}

	const auto seasons = content.load_events_by_season();
	if(seasons.empty())
	{
		add_empty_state(container.get(), "The season schedule has not been published yet.");
		return container;
	}

	for(const auto& [season, events]: seasons)
	{
		auto* const season_heading = container->addNew<Wt::WText>(std::to_string(season) + " Season");
		season_heading->setInline(false);
		season_heading->setHtmlTagName("h3");

		// Season heading is h3, so event titles nested under it are h4.
		add_event_list(container.get(), events, "h4", formats);
	}
	return container;
}
