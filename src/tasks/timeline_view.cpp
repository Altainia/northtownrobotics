#include "timeline_view.hpp"

#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <ranges>
#include <array>
#include <chrono>
#include <map>
#include <string>

#include "widgets/date_text.hpp"
#include "widgets/form_field.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		// The three window sizes the spec's Open Questions leaves to
		// implementation, exposed through the combo box in this order.
		constexpr std::array<int, 3> window_size_choices{7, 14, 30};

		// A neutral fallback so every bar still draws something when its
		// task has no type (type_id 0, or a type deleted out from under it —
		// task_editor's combo shows a synthetic entry for exactly that race,
		// but the timeline has no equivalent slot to show it in, so the bar
		// just falls back to this rather than an empty --bar-color).
		constexpr std::string_view default_bar_color = "#94a3b8";

		int index_for_window_days(int days)
		{
			if(const auto found = std::ranges::find(window_size_choices, days);
			   found != window_size_choices.end())
			{
				return static_cast<int>(std::ranges::distance(window_size_choices.begin(), found));
			}
			// A window_days that is not one of the three offered choices is
			// only reachable through the constructor's raw int parameter
			// (tests exercise it directly, e.g. with 7, which IS a choice).
			// WComboBox::setCurrentIndex(-1) "works only if JavaScript is
			// available" per its own doc, and this site does not require
			// JavaScript, so an unmatched value falls back to the middle
			// choice (14 days, index 1) rather than leaving nothing visibly
			// selected. Pressing Apply without touching the combo would then
			// snap the window to 14 days — a visible, recoverable surprise,
			// not a broken control.
			return 1;
		}
	} // namespace

	Wt::WDate week_start(const Wt::WDate& today) { return today.addDays(-(today.dayOfWeek() - 1)); }

	timeline_view::timeline_view(task_db& db, Wt::WDate window_start, int window_days,
	                             display::date_format formats, ui::actor_check check):
	  m_db{db},
	  m_window_start{std::move(window_start)},
	  m_window_days{window_days},
	  m_formats{formats},
	  m_check{std::move(check)}
	{
		setStyleClass("timeline-view");

		auto* const controls = addNew<Wt::WContainerWidget>();
		controls->setStyleClass("timeline-controls");

		auto* const previous = controls->addNew<Wt::WPushButton>("Previous");
		previous->setStyleClass("button");
		previous->clicked().connect(this, &timeline_view::go_previous);

		auto* const today = controls->addNew<Wt::WPushButton>("Today");
		today->setStyleClass("button");
		today->clicked().connect(this, &timeline_view::go_today);

		auto* const next = controls->addNew<Wt::WPushButton>("Next");
		next->setStyleClass("button");
		next->clicked().connect(this, &timeline_view::go_next);

		auto size_control = std::make_unique<Wt::WComboBox>();
		for(const auto days: window_size_choices)
		{
			size_control->addItem(std::to_string(days) + " days");
		}
		auto field =
		  add_form_field(controls, "timeline-window-size", "Window size", std::move(size_control), false);
		m_window_size = dynamic_cast<Wt::WComboBox*>(field.control);
		m_window_size->setCurrentIndex(index_for_window_days(m_window_days));

		auto* const apply = controls->addNew<Wt::WPushButton>("Apply");
		apply->setId("timeline-apply");
		apply->setStyleClass("button button-primary");
		// Deliberately NOT the combo's changed() event: WCAG 3.2.2 says a
		// control's value must not by itself cause a context change, so
		// picking "30 days" only stages a value — Apply is the only thing
		// that reads it. Same reasoning as the board's move menu being a
		// button rather than an onchange handler.
		apply->clicked().connect(this, &timeline_view::apply_window_size);

		m_region = addNew<Wt::WContainerWidget>();
		m_region->setStyleClass("timeline-region");

		rebuild();
	}

	void timeline_view::go_previous()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_window_start = m_window_start.addDays(-m_window_days);
		rebuild();
	}

	void timeline_view::go_next()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_window_start = m_window_start.addDays(m_window_days);
		rebuild();
	}

	void timeline_view::go_today()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_window_start = week_start(Wt::WDate::currentDate());
		rebuild();
	}

	void timeline_view::apply_window_size()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		const auto index = m_window_size->currentIndex();
		if(index >= 0 && static_cast<std::size_t>(index) < window_size_choices.size())
		{
			m_window_days = window_size_choices[static_cast<std::size_t>(index)];
		}
		rebuild();
	}

	void timeline_view::rebuild()
	{
		m_region->clear();

		// Inclusive: a 7-day window starting on window_start ends 6 days
		// later, not 7 — the same "span is an inclusive day count" rule the
		// bars themselves follow.
		const auto window_end = m_window_start.addDays(m_window_days - 1);

		// The first column header is the row-header column's own heading:
		// every task row's th scope="row" lives under this, not under any of
		// the day columns. The day columns are appended after, because their
		// count and their labels both depend on the window.
		Wt::WContainerWidget* header_row = nullptr;
		// One column per day: wider than a phone at any window, and than a
		// laptop at thirty days. It scrolls inside its own region, never the
		// page (a <table>'s own overflow-x does nothing).
		auto* const           tbody      = ui::add_scrolling_table(m_region,
                                                "Timeline, " + display::date_range(ui::calendar_day(m_window_start),
                                                                                   ui::calendar_day(window_end), m_formats),
                                                &header_row,
                                                "timeline-table");

		ui::add_header_cell(header_row, "Task");
		for(int day = 0; day < m_window_days; ++day)
		{
			const auto date = ui::calendar_day(m_window_start.addDays(day));
			// "Mon 30": the day of the month carries no order, so this is the
			// same in every setting.
			ui::add_header_cell(header_row,
			                    display::short_weekday_name(std::chrono::weekday{std::chrono::sys_days{date}}) + " " +
			                      std::to_string(static_cast<unsigned>(date.day())));
		}

		std::map<long long, task_type_entry> types;
		for(const auto& t: m_db.list_types())
		{
			types.emplace(t.id, t);
		}

		auto all = m_db.list_tasks(/*include_archived=*/false);
		// Chronological, not board sort_order: sort_order is a column
		// position and has no meaning here, where every row is dated.
		std::ranges::stable_sort(all, [](const task_entry& a, const task_entry& b) {
			return a.start_date < b.start_date;
		});

		std::size_t undated = 0;
		for(const auto& task: all)
		{
			// Both dates required, not just one: a task with only a start or
			// only an end has nothing to draw a bar between, and showing a
			// one-sided bar would invent a date the task was never given.
			// Counted the same as fully undated — the note's job is "how
			// much work this view cannot place," and a half-dated task is
			// exactly that.
			if(!task.start_date.isValid() || !task.end_date.isValid())
			{
				++undated;
				continue;
			}
			// Overlap test: skip anything that ends before the window opens
			// or starts after it closes. This is the whole of what keeps a
			// "Far future" task off a "this week" render.
			if(task.end_date < m_window_start || task.start_date > window_end)
			{
				continue;
			}

			const auto clamped_start = std::max(task.start_date, m_window_start);
			const auto clamped_end   = std::min(task.end_date, window_end);
			const int  bar_start     = m_window_start.daysTo(clamped_start);
			const int  bar_span      = clamped_start.daysTo(clamped_end) + 1;

			auto* const row = ui::add_row(tbody);

			// A task title is person-typed; add_row_header sets Plain before
			// text, which is the ordering this branch has shipped wrong five
			// times when it was written out by hand.
			ui::add_row_header(row, task.title);

			// Leading filler so the bar's colspan lands in the columns that
			// actually match its dates — without it, a bar starting mid-window
			// would render under the FIRST day column instead of its own.
			if(bar_start > 0)
			{
				ui::add_data_cell(row)->setAttributeValue("colspan", std::to_string(bar_start));
			}

			auto* const bar = ui::add_data_cell(row, "timeline-bar");
			bar->setAttributeValue("colspan", std::to_string(bar_span));

			std::string color = std::string{default_bar_color};
			std::string type_name;
			if(const auto it = types.find(task.type_id); it != types.end())
			{
				// is_valid_type_color guards this render site the same way
				// board_view.cpp's build_card guards --card-type-color: a
				// colour containing `;` would terminate the custom-property
				// declaration early and inject arbitrary CSS. create_type
				// and update_type both refuse to write anything else now,
				// but a row saved before that check existed could still be
				// sitting in the database, so this falls back to the same
				// neutral default rather than trust it.
				if(is_valid_type_color(it->second.color))
				{
					color = it->second.color;
				}
				type_name = it->second.name;
			}
			// --bar-start and --bar-span duplicate what colspan already
			// says structurally; CSS reads them to draw the bar itself
			// (rounded ends, background) since a <td>'s box alone does not
			// expose "which of my colspan-many columns is this" to a
			// stylesheet. --bar-color is the type's colour, the third
			// property the spec asks for.
			bar->setAttributeValue("style", "--bar-start: " + std::to_string(bar_start) +
			                                "; --bar-span: " + std::to_string(bar_span) +
			                                "; --bar-color: " + color);

			if(!type_name.empty())
			{
				// The type's NAME, as text, inside the bar — matching
				// board_view's card ("The colour below only reinforces it")
				// and the spec's own WCAG 1.4.1 rule that a task's type must
				// be conveyed as text, not by colour alone. A task with no
				// type draws an empty bar, same as a board card with no
				// type shows no label at all.
				ui::add_text(bar, type_name);
			}

			const int trailing = m_window_days - bar_start - bar_span;
			if(trailing > 0)
			{
				ui::add_data_cell(row)->setAttributeValue("colspan", std::to_string(trailing));
			}
		}

		if(undated > 0)
		{
			// A counted note, never a silent drop: altinf omits these
			// entirely, so its timeline quietly disagrees with its board
			// about how much work exists.
			ui::add_paragraph(m_region,
			                  undated == 1 ? "1 task has no dates and is not shown"
			                               : std::to_string(undated) + " tasks have no dates and are not shown");
		}
	}
} // namespace tasks
