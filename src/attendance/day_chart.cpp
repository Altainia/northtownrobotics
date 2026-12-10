#include "attendance/day_chart.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WString.h>

#include <algorithm>
#include <array>
#include <format>

#include "display/date_format.hpp"
#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"
#include "widgets/scroll_region.hpp"

namespace attendance
{
	namespace
	{
		using std::chrono::sys_days;

		// Full month names under the bars: a month holds several bars, and
		// one cut short by the next is clipped, never overlapped.
		std::string month_name(year_month_day day)
		{
			return display::month_name(day.month());
		}

		std::string students(int n)
		{
			return std::to_string(n) + (n == 1 ? " student" : " students");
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

		// "41.667%": a share of the plot's height, to three places.
		std::string percent(int value, int of)
		{
			return std::format("{:.3f}%", 100.0 * value / of);
		}
	} // namespace

	day_chart build_day_chart(const std::vector<std::pair<year_month_day, int>>& counts,
	                          const display::date_format&                        formats)
	{
		day_chart                                   out;
		std::vector<std::pair<year_month_day, int>> present;
		for(const auto& [day, n]: counts)
		{
			if(n > 0)
			{
				present.emplace_back(day, n);
			}
		}
		std::ranges::sort(present, {}, [](const auto& p) { return sys_days{p.first}; });

		int fewest = 0;
		int most   = 0;
		for(const auto& [day, n]: present)
		{
			const auto weekday = std::chrono::weekday{sys_days{day}};
			if(out.bars.empty() || out.bars.back().day.month() != day.month() ||
			   out.bars.back().day.year() != day.year())
			{
				out.month_starts.emplace_back(out.bars.size(), month_name(day));
			}
			out.bars.push_back(chart_bar{.day      = day,
			                             .students = n,
			                             .weekend  = weekday == std::chrono::Saturday || weekday == std::chrono::Sunday,
			                             .label    = display::long_date(day, formats) + ": " + students(n),
			                             .anchor   = "day-" + iso_day(day)});
			fewest = out.bars.size() == 1 ? n : std::min(fewest, n);
			most   = std::max(most, n);
		}
		out.axis_max = std::max(3, (most + 2) / 3 * 3);

		if(out.bars.size() == 1)
		{
			out.description = "Students on one day, " + display::plain_date(out.bars.front().day, formats) + ": " +
			                  std::to_string(most) + ".";
		}
		else if(!out.bars.empty())
		{
			out.description = "Students at each of " + std::to_string(out.bars.size()) + " days, " +
			                  display::date_range(out.bars.front().day, out.bars.back().day, formats) + ". Fewest " +
			                  std::to_string(fewest) + ", most " + std::to_string(most) + ".";
		}
		return out;
	}

	void add_day_chart(Wt::WContainerWidget* parent, std::string_view labelled_by, const day_chart& chart,
	                   const std::function<std::string(const chart_bar&)>& href_for)
	{
		const auto columns = "--chart-bars: " + std::to_string(std::max<std::size_t>(chart.bars.size(), 1));

		// The tooltips are placed against this frame, outside the box that
		// scrolls, so they are never clipped by it.
		auto* const frame = add_box(parent, "div", "chart-frame");

		// The axis's numbers, top to bottom, beside the box that scrolls so
		// they stay in view: decoration, since the group's sentence and each
		// bar's name say the counts.
		auto* const axis = add_hidden(frame, "div", "chart-y");
		for(int third = 3; third >= 0; --third)
		{
			ui::add_text(axis, std::to_string(chart.axis_max / 3 * third));
		}

		// Named by the heading AND the chart's own sentence (the group's
		// aria-label, which aria-labelledby reads): the section the heading
		// names is a region too, and two regions of one name are one
		// landmark twice (axe: landmark-unique).
		const auto  group_id = std::string{labelled_by} + "-graph";
		auto* const scroll   = ui::add_scroll_region(frame, std::string{labelled_by} + " " + group_id, "chart-scroll");
		// A group, not an image: its bars are links, and an image's children
		// are presentational (axe: nested-interactive).
		auto* const group = add_box(scroll, "div", "chart");
		group->setId(group_id);
		group->setAttributeValue("role", "group");
		group->setAttributeValue("aria-label", Wt::WString::fromUTF8(chart.description));
		group->setAttributeValue("style", columns);

		// Gridlines at each third are the plot's background; the axis line
		// its bottom edge.
		auto* const plot = add_box(group, "div", "chart-plot");
		for(const auto& bar: chart.bars)
		{
			auto* const link = ui::add_tooltip_link(plot, Wt::WLink{Wt::LinkType::Url, href_for(bar)}, bar.label);
			link->addStyleClass(bar.weekend ? "chart-bar chart-bar-weekend" : "chart-bar");
			link->setAttributeValue("style", "height: " + percent(bar.students, chart.axis_max));
		}

		auto* const months = add_hidden(group, "div", "chart-months");
		for(std::size_t i = 0; i < chart.month_starts.size(); ++i)
		{
			const auto& [start, name] = chart.month_starts[i];
			const auto  end   = i + 1 < chart.month_starts.size() ? chart.month_starts[i + 1].first : chart.bars.size();
			auto* const label = ui::add_text(months, name);
			label->setAttributeValue("style", "grid-column: " + std::to_string(start + 1) + " / span " +
			                                    std::to_string(std::max<std::size_t>(end - start, 1)));
		}

		auto* const legend = add_box(parent, "ul", "chart-legend");
		legend->setId("by-day-chart-legend");
		const std::array<std::pair<const char*, const char*>, 2> keys{{
		  {"chart-swatch", "weeknight practice"},
		  {"chart-swatch chart-swatch-weekend", "Saturday or Sunday"},
		}};
		for(const auto& [style, words]: keys)
		{
			auto* const item = add_box(legend, "li", "chart-legend-item");
			add_hidden(item, "span", style)->setInline(true);
			ui::add_text(item, words);
		}
	}
} // namespace attendance
