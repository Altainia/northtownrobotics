#include "attendance/attendance_view.hpp"

#include <Wt/WAnchor.h>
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
#include "attendance/visits.hpp"
#include "text.hpp"
#include "widgets/ui_text.hpp"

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
			  m_route{r}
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
				add_range_form(body(), range, status(), [by_day, sort = r.sort](const std::optional<range_text>& chosen) {
					return by_day ? by_day_path(chosen) : table_path(chosen, sort);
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
				std::ranges::sort(rows, [order = m_route.sort](const student_totals& a, const student_totals& b) {
					return before(a, b, order);
				});

				Wt::WContainerWidget* header = nullptr;
				auto* const           table  = ui::add_table(body(), "Attendance by student, " + range.label, &header);
				table->parent()->setId("attendance-table");

				const std::array<std::pair<sort_column, const char*>, 4> columns{{
				  {sort_column::name, "Name"},
				  {sort_column::hours, "Total hours"},
				  {sort_column::days, "Days attended"},
				  {sort_column::unknown_days, "Days with unknown hours"},
				}};
				for(const auto& [column, label]: columns)
				{
					auto* const cell = header->addNew<Wt::WContainerWidget>();
					cell->setHtmlTagName("th");
					cell->setAttributeValue("scope", "col");
					const bool current = m_route.sort.column == column;
					const auto next    = current ? sort_order{.column = column, .descending = !m_route.sort.descending}
					                             : first_order(column);
					if(current)
					{
						cell->setAttributeValue("aria-sort", m_route.sort.descending ? "descending" : "ascending");
					}
					auto* const link =
					  cell->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, table_path(m_carried, next)});
					link->setId(column_id(column));
					ui::set_plain_text(link, label);
					if(current)
					{
						// Decoration: aria-sort is what a screen reader hears.
						auto* const arrow = link->addNew<Wt::WText>();
						ui::set_plain_text(arrow, m_route.sort.descending ? " ↓" : " ↑");
						arrow->setAttributeValue("aria-hidden", "true");
					}
				}

				for(const auto& row: rows)
				{
					const auto  id = std::to_string(row.id);
					auto* const tr = ui::add_row(table);
					tr->setId("attendance-row-" + id);
					tr->setStyleClass("attendance-row");
					auto* const name_cell = tr->addNew<Wt::WContainerWidget>();
					name_cell->setHtmlTagName("th");
					name_cell->setAttributeValue("scope", "row");
					auto* const name = name_cell->addNew<Wt::WAnchor>(
					  Wt::WLink{Wt::LinkType::InternalPath, record_path(row.id, m_carried)});
					name->setId("attendance-name-" + id);
					ui::set_plain_text(name, row.name);
					ui::add_cell(tr, total_hours_text(row.sum.hours, row.sum.unknown_days))->setId("attendance-hours-" + id);
					ui::add_cell(tr, std::to_string(row.sum.days))->setId("attendance-days-" + id);
					ui::add_cell(tr, std::to_string(row.sum.unknown_days))->setId("attendance-unknown-" + id);
				}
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

				auto* const rows = ui::add_table(body(), "Students per day, " + range.label, {"Day", "Students"});
				rows->parent()->setId("by-day-table");
				// Monday is ISO weekday 1, Sunday 7.
				std::array<int, 8> students_on{};
				std::array<int, 8> days_on{};
				for(const auto& [day, count]: per_day)
				{
					const year_month_day ymd{day};
					auto* const          tr = ui::add_row(rows);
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

			attendance_db&            m_store;
			auth::user_db&            m_users;
			display::date_format      m_formats;
			route                     m_route;
			std::optional<range_text> m_carried;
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
