#include "attendance/year_calendar.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <map>
#include <optional>

#include "attendance/attendance_frame.hpp"
#include "display/date_format.hpp"
#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"
#include "widgets/scroll_region.hpp"

namespace attendance
{
	namespace
	{
		using std::chrono::days;
		using std::chrono::sys_days;

		square step_for(std::chrono::seconds counted)
		{
			using std::chrono::hours;
			if(counted < hours{1})
			{
				return square::under_1h;
			}
			if(counted < hours{2})
			{
				return square::h1_2;
			}
			if(counted < hours{3})
			{
				return square::h2_3;
			}
			return square::h3_plus;
		}

		calendar_day square_for(year_month_day day, const day_record* record, year_month_day today,
		                        const display::date_format& formats)
		{
			calendar_day out{.day = day};
			const auto   named = [&](const std::string& what) { return display::long_date(day, formats) + ": " + what; };
			if(record != nullptr)
			{
				// In the day list, whatever the day turned out to be.
				out.link = true;
				if(record->open)
				{
					out.state = square::here_now;
					out.label = named("here now");
				}
				else if(record->forgot_sign_out)
				{
					out.state = square::forgot;
					out.label = named("forgot to sign out, hours unknown");
				}
				else if(record->visits.empty())
				{
					out.state = square::none;
					out.label = named("no visit, every sign-in and sign-out set aside");
				}
				else
				{
					out.state = step_for(record->counted);
					out.label = named(format_hours(record->counted));
				}
				return out;
			}
			if(sys_days{day} > sys_days{today})
			{
				out.state = square::future;
				out.label = named("not yet");
				return out;
			}
			out.state = square::none;
			out.label = named("no visit");
			return out;
		}

		// The class a square is drawn with, and the legend's swatch for it.
		std::string state_class(square state)
		{
			switch(state)
			{
			case square::outside:
				return "cal-outside";
			case square::none:
				return "cal-none";
			case square::under_1h:
				return "cal-step-1";
			case square::h1_2:
				return "cal-step-2";
			case square::h2_3:
				return "cal-step-3";
			case square::h3_plus:
				return "cal-step-4";
			case square::forgot:
				return "cal-forgot";
			case square::here_now:
				return "cal-here-now";
			case square::future:
				return "cal-future";
			}
			return "cal-outside";
		}

		Wt::WContainerWidget* add_box(Wt::WContainerWidget* parent, const char* tag, const std::string& style)
		{
			auto* const box = parent->addNew<Wt::WContainerWidget>();
			box->setHtmlTagName(tag);
			box->setStyleClass(style);
			return box;
		}

		Wt::WContainerWidget* add_hidden(Wt::WContainerWidget* parent, const char* tag, const std::string& style)
		{
			auto* const box = add_box(parent, tag, style);
			box->setAttributeValue("aria-hidden", "true");
			return box;
		}
	} // namespace

	std::vector<calendar_year> build_calendar(year_month_day first, year_month_day last,
	                                          const std::vector<day_record>& records, year_month_day today,
	                                          const display::date_format& formats)
	{
		std::vector<calendar_year> out;
		if(!first.ok() || !last.ok() || sys_days{last} < sys_days{first})
		{
			return out;
		}
		std::map<sys_days, const day_record*> by_day;
		for(const auto& record: records)
		{
			by_day.emplace(sys_days{record.day}, &record);
		}

		auto start = sys_days{first};
		while(start <= sys_days{last})
		{
			const auto season = season_of(year_month_day{start});
			const auto end    = std::min(sys_days{season.last}, sys_days{last});

			calendar_year year{.name = season.name, .first = year_month_day{start}, .last = year_month_day{end}};
			std::optional<std::chrono::month> labelled;
			const auto                        monday = start - (std::chrono::weekday{start} - std::chrono::Monday);
			for(auto week = monday; week <= end; week += days{7})
			{
				std::array<calendar_day, 7>       squares;
				std::optional<std::chrono::month> first_month;
				for(int i = 0; i < 7; ++i)
				{
					const auto day = week + days{i};
					if(day < start || day > end)
					{
						squares[i] = calendar_day{.day = year_month_day{day}};
						continue;
					}
					const auto found  = by_day.find(day);
					const auto record = found == by_day.end() ? nullptr : found->second;
					squares[i]        = square_for(year_month_day{day}, record, today, formats);
					if(record != nullptr)
					{
						year.days_attended += record->visits.empty() ? 0 : 1;
						year.unknown_days += record->forgot_sign_out ? 1 : 0;
					}
					if(!first_month.has_value())
					{
						first_month = year_month_day{day}.month();
					}
				}
				// A month's name sits above the first week whose first day in
				// the range is in that month.
				if(first_month.has_value() && first_month != labelled)
				{
					year.month_starts.emplace_back(year.weeks.size(), display::short_month_name(*first_month));
					labelled = first_month;
				}
				year.weeks.push_back(squares);
			}
			// Two names a week apart overlap: a range starting in a month's
			// last few days names the next month only.
			if(year.month_starts.size() >= 2 && year.month_starts[1].first == 1)
			{
				year.month_starts.erase(year.month_starts.begin());
			}
			out.push_back(std::move(year));
			start = end + days{1};
		}
		return out;
	}

	std::string calendar_description(const std::string& range, int days_attended, int unknown_days)
	{
		return "Calendar of " + range + ": " + std::to_string(days_attended) +
		       (days_attended == 1 ? " day" : " days") + " attended, " + std::to_string(unknown_days) +
		       " with unknown hours.";
	}

	void add_calendar(Wt::WContainerWidget* parent, std::string_view labelled_by,
	                  const std::vector<calendar_year>&                       years,
	                  const std::function<std::string(const calendar_year&)>& range_for,
	                  const std::function<std::string(year_month_day)>&       href_for)
	{
		for(std::size_t index = 0; index < years.size(); ++index)
		{
			const auto& year   = years[index];
			auto* const holder = add_box(parent, "div", "cal-year");
			auto        label  = std::string{labelled_by};
			if(years.size() > 1)
			{
				const auto year_heading = label + "-year-" + std::to_string(index);
				ui::add_heading(holder, "h4", year.name, "cal-year-name")->setId(year_heading);
				label += " " + year_heading;
			}
			// The tooltips are placed against this frame, outside the box
			// that scrolls, so they are never clipped by it.
			auto* const frame = add_box(holder, "div", "cal-frame");
			// Named by the heading(s) AND the calendar's own sentence (the
			// group's aria-label, which aria-labelledby reads): the section
			// the heading names is a region too, and two regions of one name
			// are one landmark twice (axe: landmark-unique).
			const auto  group_id = std::string{labelled_by} + "-cal-" + std::to_string(index);
			auto* const scroll   = ui::add_scroll_region(frame, label + " " + group_id, "cal-scroll");
			// A group, not an image: its squares are links, and an image's
			// children are presentational (axe: nested-interactive).
			auto* const calendar = add_box(scroll, "div", "cal");
			calendar->setId(group_id);
			calendar->setAttributeValue("role", "group");
			calendar->setAttributeValue("aria-label", Wt::WString::fromUTF8(calendar_description(
			                                            range_for(year), year.days_attended, year.unknown_days)));

			auto* const weekdays = add_hidden(calendar, "div", "cal-weekdays");
			for(const char* name: {"", "Mon", "", "Wed", "", "Fri", "", ""})
			{
				ui::add_text(weekdays, name);
			}

			auto* const body   = add_box(calendar, "div", "cal-body");
			auto* const months = add_hidden(body, "div", "cal-months");
			months->setAttributeValue("style", "--cal-weeks: " + std::to_string(year.weeks.size()));
			for(const auto& [week, name]: year.month_starts)
			{
				auto* const label = ui::add_text(months, name);
				label->setAttributeValue("style", "grid-column: " + std::to_string(week + 1) + " / span 2");
			}

			auto* const grid = add_box(body, "div", "cal-grid");
			for(const auto& week: year.weeks)
			{
				for(const auto& day: week)
				{
					const auto style = "cal-square " + state_class(day.state);
					if(day.link)
					{
						auto* const link =
						  ui::add_tooltip_link(grid, Wt::WLink{Wt::LinkType::Url, href_for(day.day)}, day.label);
						link->addStyleClass(style);
						continue;
					}
					// Decoration: the group's description and the day list
					// say what these squares do. A day in the range still
					// names its date to a pointer hovering it, never as a tab
					// stop (the whole square is aria-hidden, tooltip and all).
					if(day.label.empty())
					{
						add_hidden(grid, "span", style)->setInline(true);
						continue;
					}
					auto* const blank = add_hidden(grid, "span", style + " hover-tooltip");
					blank->setInline(true);
					ui::add_text(blank, day.label)->setStyleClass("icon-tooltip");
					ui::detail::require_tooltip_script(); // so Escape dismisses it
				}
			}
		}

		auto* const legend = add_box(parent, "ul", "cal-legend");
		legend->setId("record-calendar-legend");
		const std::array<std::pair<square, const char*>, 8> keys{{
		  {square::none, "No visit"},
		  {square::under_1h, "Under 1 hour"},
		  {square::h1_2, "1 to 2 hours"},
		  {square::h2_3, "2 to 3 hours"},
		  {square::h3_plus, "3 hours or more"},
		  {square::forgot, "Forgot to sign out (hours unknown)"},
		  {square::here_now, "Here now"},
		  {square::future, "Not yet"},
		}};
		for(const auto& [state, words]: keys)
		{
			auto* const item = add_box(legend, "li", "cal-legend-item");
			add_hidden(item, "span", "cal-square " + state_class(state))->setInline(true);
			ui::add_text(item, words);
		}
	}
} // namespace attendance
