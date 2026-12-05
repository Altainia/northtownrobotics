#include "attendance/attendance_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WEvent.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "attendance/attendance_db.hpp"
#include "attendance/day_chart.hpp"
#include "attendance/visits.hpp"
#include "build_version.hpp"
#include "text.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/focus.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"
#include "widgets/scroll_region.hpp"

namespace attendance
{
	namespace
	{
		struct student_totals
		{
			long long   id{0};
			std::string name;
			totals      sum;
		};

		// Every person with entries in the range, each with their days
		// derived: what both screens are built from.
		std::map<long long, std::vector<day_record>> days_by_person(attendance_db&        store,
		                                                            const resolved_range& range,
		                                                            sys_seconds           now,
		                                                            const time_zone*      zone)
		{
			const auto [from, to] = range_bounds(range, zone);
			std::map<long long, std::vector<day_record>> out;
			for(const auto& [user_id, entries]: store.entries_between(from, to))
			{
				out.emplace(user_id, derive_days(entries, now, zone));
			}
			return out;
		}

		// The order a column is first sorted in: names A to Z, numbers most
		// first.
		sort_order first_order(sort_column column)
		{
			return sort_order{.column = column, .descending = column != sort_column::name};
		}

		bool before(const student_totals& a, const student_totals& b, sort_order order)
		{
			const auto by_name = [](const student_totals& x) { return std::tuple{text::to_lower(x.name), x.id}; };
			const auto key     = [&order](const student_totals& x) -> long long {
				switch(order.column)
				{
				case sort_column::hours:
					return x.sum.hours.count();
				case sort_column::days:
					return x.sum.days;
				case sort_column::unknown_days:
					return x.sum.unknown_days;
				case sort_column::name:
					return 0;
				}
				return 0;
			};
			if(order.column == sort_column::name)
			{
				return order.descending ? by_name(b) < by_name(a) : by_name(a) < by_name(b);
			}
			if(key(a) != key(b))
			{
				return order.descending ? key(b) < key(a) : key(a) < key(b);
			}
			// Ties by name, A to Z, whichever way the column runs.
			return by_name(a) < by_name(b);
		}

		std::string column_id(sort_column column)
		{
			switch(column)
			{
			case sort_column::name:
				return "sort-name";
			case sort_column::hours:
				return "sort-hours";
			case sort_column::days:
				return "sort-days";
			case sort_column::unknown_days:
				return "sort-unknown";
			}
			return "sort-name";
		}

		// "1.5", "2": one decimal place, and none when it is a whole number.
		std::string average(int students, int days)
		{
			auto text = std::format("{:.1f}", static_cast<double>(students) / days);
			if(text.ends_with(".0"))
			{
				text.resize(text.size() - 2);
			}
			return text;
		}

		class attendance_screen: public attendance_frame
		{
		public:
			attendance_screen(const render_context& ctx, const route& r, const now_fn& now):
			  attendance_frame{r.kind == screen_kind::by_day ? tab::by_day : tab::students, usable_range(r.range),
			                   "attendance"},
			  m_store{*ctx.attendance},
			  m_users{ctx.users},
			  m_formats{ctx.formats},
			  m_check{ui::make_actor_check(ctx)},
			  m_route{r},
			  m_sort{r.sort}
			{
				const auto zone = team_zone();
				if(!zone.has_value())
				{
					add_no_zone(body());
					return;
				}
				const auto at    = now_from(now);
				const auto range = resolve_range(r.range, at, *zone, m_formats);
				// When the path's range was refused, the school year is what is
				// showing, and what every link carries.
				m_carried = range.carried;

				const bool by_day = r.kind == screen_kind::by_day;
				ui::add_heading(body(), "h2", by_day ? "Team by day" : "Students");
				// The order now showing, which a sort in place changes.
				m_season = add_range_form(body(), range, status(), [this, by_day](const std::optional<range_text>& chosen) {
					return by_day ? by_day_path(chosen) : table_path(chosen, m_sort);
				});

				const auto days = days_by_person(m_store, range, at, *zone);
				if(by_day)
				{
					build_by_day(days, range);
				}
				else
				{
					build_table(days, range);
				}
			}

		private:
			void build_table(const std::map<long long, std::vector<day_record>>& days, const resolved_range& range)
			{
				std::vector<student_totals> rows;
				for(const auto& [user_id, records]: days)
				{
					rows.push_back(student_totals{.id = user_id, .name = person_name(m_users, user_id), .sum = sum(records)});
				}
				if(rows.empty())
				{
					ui::add_paragraph(body(), "Nobody has any attendance entries in " + range.label + ".")
					  ->setId("attendance-empty");
					return;
				}
				m_rows = std::move(rows);
				sort_rows();

				// Wider than a phone with a long name, and a <table>'s own
				// overflow-x does nothing: it scrolls inside its own region,
				// named by its caption.
				auto* const table = ui::add_scrolling_table(body(), "Attendance by student, " + range.label, &m_header,
				                                            "admin-table", "attendance-table-scroll");
				table->parent()->setId(std::string{table_id});
				m_tbody = table;
				build_header();
				build_rows();
			}

		protected:
			// Progressive bootstrap: even a scripted visitor's first response
			// is plain HTML, whose sort links are page loads. On the upgrade
			// they become controls that sort in place.
			void enableAjax() override
			{
				attendance_frame::enableAjax();
				if(m_header != nullptr)
				{
					build_header();
				}
			}

		private:
			void sort_rows()
			{
				std::ranges::sort(m_rows, [order = m_sort](const student_totals& a, const student_totals& b) {
					return before(a, b, order);
				});
			}

			// Where a sort link goes: the table's path for that order, landing
			// on the table (table_id) when it is followed as a page load,
			// without JavaScript or into a new tab (ui::bookmark_url: no ?wtd=).
			std::string sort_href(sort_order order) const
			{
				return ui::bookmark_url(table_path(m_carried, order)) + "#" + std::string{table_id};
			}

			// The column headers, built again after a sort in place: each one
			// says which way it now sorts (aria-sort, only on the column in
			// effect) and where its next press goes.
			void build_header()
			{
				m_header->clear();
				const bool scripted = Wt::WApplication::instance()->environment().ajax();
				const std::array<std::pair<sort_column, const char*>, 4> columns{{
				  {sort_column::name, "Name"},
				  {sort_column::hours, "Total hours"},
				  {sort_column::days, "Days attended"},
				  {sort_column::unknown_days, "Days with unknown hours"},
				}};
				for(const auto& [column, label]: columns)
				{
					auto* const cell = m_header->addNew<Wt::WContainerWidget>();
					cell->setHtmlTagName("th");
					cell->setAttributeValue("scope", "col");
					const bool current = m_sort.column == column;
					const auto next =
					  current ? sort_order{.column = column, .descending = !m_sort.descending} : first_order(column);
					if(current)
					{
						cell->setAttributeValue("aria-sort", m_sort.descending ? "descending" : "ascending");
					}
					auto* const link = cell->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::Url, sort_href(next)});
					link->setId(column_id(column));
					ui::set_plain_text(link, label);
					if(current)
					{
						// Decoration: aria-sort is what a screen reader hears.
						auto* const arrow = link->addNew<Wt::WText>();
						ui::set_plain_text(arrow, m_sort.descending ? " ↓" : " ↑");
						arrow->setAttributeValue("aria-hidden", "true");
					}
					if(scripted)
					{
						// No page load on a plain click: a load (or Wt's own
						// internal-path change, which rebuilds the screen)
						// puts the reader back at the top of the page.
						// in_session.js prevents the plain click's default
						// only, so a Ctrl- or Cmd-click still opens the
						// sorted table in a new tab, and this answers only
						// the plain one.
						ui::in_place(link);
						link->clicked().connect([this, next](const Wt::WMouseEvent& event) {
							if(event.modifiers().empty())
							{
								sort_in_place(next);
							}
						});
					}
				}
			}

			void build_rows()
			{
				m_tbody->clear();
				for(const auto& row: m_rows)
				{
					const auto  id = std::to_string(row.id);
					auto* const tr = ui::add_row(m_tbody);
					tr->setId("attendance-row-" + id);
					tr->setStyleClass("attendance-row");
					auto* const name_cell = tr->addNew<Wt::WContainerWidget>();
					name_cell->setHtmlTagName("th");
					name_cell->setAttributeValue("scope", "row");
					auto* const name = name_cell->addNew<Wt::WAnchor>(
					  ui::page_link(record_path(row.id, m_carried)));
					name->setId("attendance-name-" + id);
					ui::set_plain_text(name, row.name);
					ui::add_cell(tr, total_hours_text(row.sum.hours, row.sum.unknown_days))->setId("attendance-hours-" + id);
					ui::add_cell(tr, std::to_string(row.sum.days))->setId("attendance-days-" + id);
					ui::add_cell(tr, std::to_string(row.sum.unknown_days))->setId("attendance-unknown-" + id);
				}
			}

			// A sort with JavaScript: the same table, its rows reordered, and
			// the URL saying so (so a reload shows the same order) without
			// the internal-path change that would rebuild the screen.
			void sort_in_place(sort_order order)
			{
				// The sort is calculated on the server, from every student's
				// hours: the sign-in first (ui::actor_check's call-site rule).
				const auto held = m_check();
				if(!held)
				{
					return;
				}
				if(!auth::can(*held, auth::capability::view_attendance))
				{
					// No longer this viewer's table: the sorted path, through
					// the router, which answers as it would any other visit.
					Wt::WApplication::instance()->setInternalPath(table_path(m_carried, order), true);
					return;
				}
				m_sort = order;
				sort_rows();
				build_header();
				build_rows();
				if(m_season != nullptr)
				{
					const auto season_path = table_path(std::nullopt, m_sort);
					m_season->setLink(ui::page_link(season_path));
					ui::in_session(m_season, season_path, "attendance-range-label");
				}
				Wt::WApplication::instance()->setInternalPath(table_path(m_carried, m_sort), false);
				// The header was built again: keep the reader on the column
				// they pressed, in this update (never setFocus: see
				// focus_in_place for the jump to the top it let through).
				ui::focus_in_place({column_id(order.column)});
			}

			void build_by_day(const std::map<long long, std::vector<day_record>>& days, const resolved_range& range)
			{
				// Students who came, per day: a day with only a forgotten
				// sign-out counts, one whose entries were all set aside does
				// not (the same rule as "days attended").
				std::map<std::chrono::sys_days, int> per_day;
				for(const auto& [user_id, records]: days)
				{
					for(const auto& record: records)
					{
						if(!record.visits.empty())
						{
							++per_day[std::chrono::sys_days{record.day}];
						}
					}
				}
				if(per_day.empty())
				{
					ui::add_paragraph(body(), "Nobody came in " + range.label + ".")->setId("by-day-empty");
					return;
				}

				build_chart(per_day, range);

				const auto days_text =
				  std::to_string(per_day.size()) + (per_day.size() == 1 ? " day" : " days");
				auto* const disclosure = ui::add_disclosure(body(), "by-day-days-holder", "by-day-days",
				                                            "Show the table (" + days_text + ")", m_route.days_open);
				auto* const rows =
				  ui::add_table(disclosure, "Students per day, " + range.label, {"Day", "Students"});
				rows->parent()->setId("by-day-table");
				// Monday is ISO weekday 1, Sunday 7.
				std::array<int, 8> students_on{};
				std::array<int, 8> days_on{};
				for(const auto& [day, count]: per_day)
				{
					const year_month_day ymd{day};
					auto* const          tr = ui::add_row(rows);
					// A bar's target: focusable by script, so a bar that
					// opens the table can move focus to its row.
					tr->setId("day-" + iso_day(ymd));
					tr->setAttributeValue("tabindex", "-1");
					ui::add_row_header(tr, long_day(ymd, m_formats));
					ui::add_cell(tr, std::to_string(count))->setId("by-day-count-" + iso_day(ymd));
					const auto weekday = std::chrono::weekday{day}.iso_encoding();
					students_on[weekday] += count;
					++days_on[weekday];
				}

				ui::add_paragraph(body(),
				                  "The average counts only the days the team met: a weekday nobody came on says so "
				                  "rather than averaging to nothing.");
				auto* const averages = ui::add_table(body(), "Average students by weekday, " + range.label,
				                                     {"Weekday", "Days met", "Average students"});
				averages->parent()->setId("weekday-table");
				for(unsigned iso = 1; iso <= 7; ++iso)
				{
					const std::chrono::weekday weekday{iso % 7};
					const auto                 label = display::weekday_name(weekday);
					const auto                 slug  = text::to_lower(label);
					auto* const                tr    = ui::add_row(averages);
					ui::add_row_header(tr, label);
					ui::add_cell(tr, std::to_string(days_on[iso]))->setId("weekday-days-" + slug);
					ui::add_cell(tr, days_on[iso] == 0 ? "No days" : average(students_on[iso], days_on[iso]))
					  ->setId("weekday-average-" + slug);
				}
			}

			// The chart above the table (spec: "Team by day"): a bar per day
			// anybody came, each a link to its row through the /days form,
			// which draws the table open.
			void build_chart(const std::map<std::chrono::sys_days, int>& per_day, const resolved_range& range)
			{
				std::vector<std::pair<year_month_day, int>> counts;
				for(const auto& [day, count]: per_day)
				{
					counts.emplace_back(year_month_day{day}, count);
				}
				const auto chart = build_day_chart(counts, m_formats);

				auto* const section = body()->addNew<Wt::WContainerWidget>();
				section->setHtmlTagName("section");
				section->setStyleClass("by-day-chart");
				section->setId("by-day-chart");
				ui::add_heading(section, "h3", "Students each day")->setId("by-day-chart-heading");
				section->setAttributeValue("aria-labelledby", "by-day-chart-heading");

				const auto days_url = ui::bookmark_url(by_day_days_path(range.carried));
				add_day_chart(section, "by-day-chart-heading", chart,
				              [&days_url](const chart_bar& bar) { return days_url + "#" + bar.anchor; });
				ui::add_paragraph(section,
				                  "Hover over or focus a bar to see its day and count; choose it to open that day in "
				                  "the table below.",
				                  "by-day-chart-hint");
				// With JavaScript, a bar opens the table where it is instead of
				// loading the page again (the record's calendar does the same).
				Wt::WApplication::instance()->require("/js/calendar.js?v=" BUILD_VERSION);
			}

			attendance_db&              m_store;
			auth::user_db&              m_users;
			display::date_format        m_formats;
			// The sign-in re-check the in-place sort runs first.
			ui::actor_check             m_check;
			route                       m_route;
			sort_order                  m_sort;
			std::optional<range_text>   m_carried;
			std::vector<student_totals> m_rows;
			Wt::WContainerWidget*       m_header{nullptr};
			Wt::WContainerWidget*       m_tbody{nullptr};
			Wt::WAnchor*                m_season{nullptr};
		};
	} // namespace

	std::unique_ptr<Wt::WWidget> make_attendance_view(const render_context& ctx, const route& r, now_fn now)
	{
		if(ctx.attendance == nullptr || (r.kind != screen_kind::table && r.kind != screen_kind::by_day))
		{
			return nullptr;
		}
		return std::make_unique<attendance_screen>(ctx, r, now);
	}
} // namespace attendance
