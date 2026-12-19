#include "attendance/lettering_card.hpp"

#include <Wt/WString.h>
#include <Wt/WText.h>
#include <Wt/WWebWidget.h>

#include <algorithm>
#include <string>

#include "attendance/attendance_frame.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/icons.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/ui_text.hpp"

namespace attendance
{
	display::event_span span_of(const meeting& m)
	{
		return display::event_span{.start_day  = m.day,
		                           .start_time = std::chrono::seconds{m.start},
		                           .end_time   = std::chrono::seconds{m.end},
		                           .end_day    = std::nullopt};
	}

	display::event_span span_of(const extra_credit& w)
	{
		return display::event_span{.start_day  = w.day,
		                           .start_time = std::chrono::seconds{w.start},
		                           .end_time   = std::chrono::seconds{w.end},
		                           .end_day    = std::nullopt};
	}

	std::string percent(std::optional<int> value, std::string_view none)
	{
		return value.has_value() ? std::to_string(*value) + "%" : std::string{none};
	}

	namespace
	{
		// `words` in the pill of standing `s`: the pill and the count share
		// one look.
		Wt::WText* add_pill(Wt::WContainerWidget* parent, standing s, const std::string& words)
		{
			auto* const pill =
			  ui::add_text(parent, words, "lettering-standing lettering-standing-" + std::string{standing_slug(s)});
			if(s == standing::met)
			{
				// Met's check is decoration: the words carry the standing. The
				// space is the check's own, so plain text reads "✓ Met" while
				// the accessible name is "Met". The words are escaped and the
				// rest is a constant, so XHTML is safe here.
				pill->setTextFormat(Wt::TextFormat::XHTML);
				pill->setText(
				  Wt::WString::fromUTF8(R"(<span class="lettering-standing-check" aria-hidden="true">✓ </span>)" +
				                        Wt::WWebWidget::escapeText(Wt::WString::fromUTF8(words)).toUTF8()));
			}
			return pill;
		}
	} // namespace

	Wt::WText* add_standing_pill(Wt::WContainerWidget* parent, standing s, const figures& f, int threshold)
	{
		return add_pill(parent, s, standing_text(s, f, threshold));
	}

	Wt::WText* add_standing_count(Wt::WContainerWidget* parent, standing s, int count)
	{
		return add_pill(parent, s, std::to_string(count) + " " + std::string{standing_label(s)});
	}

	namespace
	{
		std::string meetings_count(std::size_t n)
		{
			return n == 1 ? std::string{"1 meeting"} : std::to_string(n) + " meetings";
		}

		// A meeting's day in a headline: "Nov 27", with the year outside this
		// year.
		std::string headline_day(year_month_day day, const display::date_format& formats, std::chrono::year this_year)
		{
			return display::short_date(day, formats, day.year() != this_year);
		}

		// "Nov 23 to Nov 27, 2026", the year said once when both share it.
		std::string span_text(year_month_day first, year_month_day last, const display::date_format& formats)
		{
			if(first == last)
			{
				return display::short_date(first, formats, true);
			}
			if(first.year() != last.year())
			{
				return display::short_date(first, formats, true) + " to " + display::short_date(last, formats, true);
			}
			if(formats.order == display::date_order::year_first)
			{
				return display::short_date(first, formats, true) + " to " + display::short_date(last, formats, false);
			}
			return display::short_date(first, formats, false) + " to " + display::short_date(last, formats, true);
		}

		// What the bar's label says after the meeting's line.
		std::string bar_words(const meeting_result& r)
		{
			switch(r.phase)
			{
			case meeting_phase::to_come:
				return "still to come";
			case meeting_phase::in_progress:
				return "in progress";
			case meeting_phase::ended:
				break;
			}
			if(r.needs_sign_out)
			{
				return "needs a sign-out, " + format_hours(r.credited) + " counted";
			}
			if(r.absent())
			{
				return "absent";
			}
			return format_hours(r.credited) + " of " + format_hours(r.length) + ", " + percent(r.share_percent());
		}

		// The table's Credited cell: "1 h · 33%", "1 h · 33% · Needs a
		// sign-out", "Absent · 0%", "In progress", "Still to come".
		std::string credited_text(const meeting_result& r)
		{
			switch(r.phase)
			{
			case meeting_phase::to_come:
				return "Still to come";
			case meeting_phase::in_progress:
				return "In progress";
			case meeting_phase::ended:
				break;
			}
			if(r.needs_sign_out)
			{
				return format_hours(r.credited) + " · " + percent(r.share_percent()) + " · Needs a sign-out";
			}
			if(r.absent())
			{
				return "Absent · 0%";
			}
			return format_hours(r.credited) + " · " + percent(r.share_percent());
		}

		Wt::WContainerWidget* add_box(Wt::WContainerWidget* parent, const char* tag, const std::string& style)
		{
			auto* const box = parent->addNew<Wt::WContainerWidget>();
			box->setHtmlTagName(tag);
			box->setStyleClass(style);
			return box;
		}

		// "h3" → "h4": one level below, never past h6.
		std::string child_tag(const char* tag)
		{
			std::string out{tag};
			if(out.size() == 2 && out[0] == 'h' && out[1] >= '1' && out[1] < '6')
			{
				++out[1];
			}
			return out;
		}

		// A window's Credited cell: the hours earned, never a share of
		// anything: "1 h 20 min", "0 min · Needs a sign-out".
		std::string earned_text(const extra_result& x)
		{
			return x.needs_sign_out ? format_hours(x.earned) + " · Needs a sign-out" : format_hours(x.earned);
		}

		// A window the card lists: ended, and it earned something or needs
		// a sign-out.
		bool listed(const extra_result& x)
		{
			return x.phase == meeting_phase::ended && (x.earned.count() > 0 || x.needs_sign_out);
		}

		// A row of a card's table: a meeting or a listed window.
		struct card_row
		{
			const meeting_result* meeting{nullptr};
			const extra_result*   extra{nullptr};

			year_month_day       day() const { return meeting != nullptr ? meeting->m.day : extra->w.day; }
			std::chrono::minutes start() const { return meeting != nullptr ? meeting->m.start : extra->w.start; }
		};

		// The meetings `take` keeps and the listed windows, oldest first by
		// (day, start), a meeting before a window at the same time.
		template<class Take>
		std::vector<card_row> merged_rows(const card_input& in, Take take)
		{
			std::vector<card_row> rows;
			for(const auto& r: in.results)
			{
				if(take(r))
				{
					rows.push_back(card_row{.meeting = &r, .extra = nullptr});
				}
			}
			for(const auto& x: in.extras)
			{
				if(listed(x))
				{
					rows.push_back(card_row{.meeting = nullptr, .extra = &x});
				}
			}
			std::ranges::stable_sort(rows, [](const card_row& a, const card_row& b) {
				const auto da = std::chrono::sys_days{a.day()};
				const auto db = std::chrono::sys_days{b.day()};
				return da != db ? da < db : a.start() < b.start();
			});
			return rows;
		}

		void add_figures(Wt::WContainerWidget* card, const std::string& prefix, const figures& f)
		{
			auto* const list = add_box(card, "ul", "lettering-figures");
			list->setId(prefix + "-figures");
			const auto figure = [list, &prefix](const char* label, const std::string& value, const char* id) {
				auto* const li = add_box(list, "li", "lettering-figure");
				ui::add_text(li, label, "lettering-figure-label");
				ui::add_text(li, value, "lettering-figure-value")->setId(prefix + "-" + id);
			};
			const auto best = best_possible_percent(f);
			figure("Scheduled so far", format_hours(f.scheduled_so_far), "scheduled");
			figure("Credited", format_hours(f.credited), "credited");
			figure("Still to come", format_hours(f.still_to_come), "to-come");
			figure("Best possible", percent(best), "best");
		}

		void add_chart(Wt::WContainerWidget* card, const std::string& prefix, const lettering_chart& chart,
		               const std::string& sub_heading)
		{
			auto* const block = add_box(card, "div", "lettering-chart-block");
			ui::add_heading(block, sub_heading, "Time attended at each meeting", "visually-hidden")
			  ->setId(prefix + "-chart-heading");
			ui::add_paragraph(block, chart.description, "visually-hidden")->setId(prefix + "-chart-description");

			auto* const region = ui::add_scroll_region(block, prefix + "-chart-heading", "lettering-chart-scroll");
			region->setAttributeValue("aria-describedby", prefix + "-chart-description");
			auto* const graph = add_box(region, "div", "lettering-chart");
			graph->setAttributeValue("style", "--bars: " + std::to_string(std::max<std::size_t>(chart.bars.size(), 1)) +
			                                    "; --threshold: " + std::to_string(chart.threshold));

			auto* const plot = add_box(graph, "div", "lettering-plot");
			for(const auto& bar: chart.bars)
			{
				std::string style = "lettering-bar";
				if(bar.needs_sign_out)
				{
					style += " is-needs-sign-out";
				}
				else if(bar.absent)
				{
					style += " is-absent";
				}
				if(bar.to_come)
				{
					style += " is-to-come";
				}
				auto* const column = add_box(plot, "span", style);
				column->setInline(true);
				column->setAttributeValue("style", "--share: " + std::to_string(bar.share));
				ui::add_text(column, bar.label, "visually-hidden");
				ui::add_tooltip_beside(column, bar.label);
			}

			auto* const threshold = add_box(graph, "div", "lettering-threshold");
			threshold->setAttributeValue("aria-hidden", "true");

			if(!chart.running_path.empty())
			{
				auto* const line = graph->addNew<Wt::WText>();
				line->setInline(false);
				line->setStyleClass("lettering-running-holder");
				// XHTML, never UnsafeXHTML: Wt's filter keeps svg and path
				// (as the icons and the QR rely on), and the path is digits.
				line->setTextFormat(Wt::TextFormat::XHTML);
				line->setText(Wt::WString::fromUTF8(
				  R"(<svg class="lettering-running" viewBox="0 0 )" + std::to_string(chart.bars.size()) +
				  R"( 100" preserveAspectRatio="none" aria-hidden="true" focusable="false"><path d=")" +
				  chart.running_path + R"("/></svg>)"));
			}

			auto* const legend = add_box(block, "ul", "lettering-legend");
			legend->setId(prefix + "-legend");
			const std::string                         needed = "Needed: " + percent(chart.threshold);
			const std::pair<const char*, std::string> keys[]{
			  {"lettering-swatch lettering-swatch-bar", "Time attended at each meeting"},
			  {"lettering-swatch lettering-swatch-running", "Running percentage"},
			  {"lettering-swatch lettering-swatch-needs-sign-out",
			   "Needs a sign-out (time after it counts 0 until fixed)"},
			  {"lettering-swatch lettering-swatch-to-come", "Still to come"},
			  {"lettering-swatch lettering-swatch-threshold", needed},
			};
			for(const auto& [swatch, words]: keys)
			{
				auto* const item = add_box(legend, "li", "lettering-legend-item");
				auto* const mark = add_box(item, "span", swatch);
				mark->setInline(true);
				mark->setAttributeValue("aria-hidden", "true");
				ui::add_text(item, words);
			}
			if(chart.includes_extra)
			{
				// Words alone: what the running line holds, not a mark.
				auto* const item = add_box(legend, "li", "lettering-legend-item");
				ui::add_text(item, "Includes extra credit");
			}
		}

		// Whether a table of `rows` lists a window, so its caption names both.
		bool lists_extra(const std::vector<card_row>& rows)
		{
			return std::ranges::any_of(rows, [](const card_row& row) { return row.extra != nullptr; });
		}

		// A table of `rows` (the chart's text): Meeting, Scheduled, Credited,
		// and, when `correct` is given, Correct… on each meeting that has
		// started and each window. A window's Scheduled cell is "Extra
		// credit": it adds to credited time, never to scheduled time.
		void add_meetings_table(Wt::WContainerWidget* parent, const std::string& prefix, const std::string& caption,
		                        const std::vector<card_row>& rows, const card_input& in,
		                        const std::function<void(Wt::WContainerWidget*, const correct_row&)>* correct)
		{
			Wt::WContainerWidget* header = nullptr;
			auto* const body = ui::add_scrolling_table(parent, caption, &header, "admin-table lettering-table");
			for(const char* label: {"Meeting", "Scheduled", "Credited"})
			{
				ui::add_header_cell(header, label);
			}
			if(correct != nullptr)
			{
				ui::add_header_cell(header, "Correct");
			}
			for(const auto& row: rows)
			{
				auto* const tr = ui::add_row(body);
				if(const auto* const r = row.meeting; r != nullptr)
				{
					const auto when = display::event_when(span_of(r->m), in.formats, in.this_year);
					ui::add_row_header(tr, when);
					ui::add_cell(tr, format_hours(r->length));
					ui::add_cell(tr, credited_text(*r));
					if(correct != nullptr)
					{
						auto* const cell = ui::add_data_cell(tr, "lettering-actions");
						if(r->phase != meeting_phase::to_come)
						{
							(*correct)(
							  cell,
							  correct_row{.day = r->m.day, .id = prefix + "-correct-" + std::to_string(r->m.id), .when = when});
						}
					}
					continue;
				}
				const auto& x    = *row.extra;
				const auto  when = display::event_when(span_of(x.w), in.formats, in.this_year);
				ui::add_row_header(tr, when);
				ui::add_cell(tr, "Extra credit");
				ui::add_cell(tr, earned_text(x));
				if(correct != nullptr)
				{
					auto* const cell = ui::add_data_cell(tr, "lettering-actions");
					(*correct)(
					  cell,
					  correct_row{.day = x.w.day, .id = prefix + "-correct-extra-" + std::to_string(x.w.id), .when = when});
				}
			}
		}
	} // namespace

	lettering_chart build_lettering_chart(const std::vector<meeting_result>& results, int threshold,
	                                      const display::date_format& formats, std::chrono::year this_year,
	                                      const std::vector<extra_result>& extras)
	{
		lettering_chart out;
		out.threshold = threshold;
		// Only when a window's credit joined a point of the line: with no
		// ended meeting there is no point for it to join (running_percent).
		out.includes_extra =
		  std::ranges::any_of(results, [](const meeting_result& r) { return r.phase == meeting_phase::ended; }) &&
		  std::ranges::any_of(
		    extras, [](const extra_result& x) { return x.phase == meeting_phase::ended && x.earned.count() > 0; });
		const auto running = running_percent(results, extras);
		for(std::size_t i = 0; i < results.size(); ++i)
		{
			const auto& r     = results[i];
			const bool  ended = r.phase == meeting_phase::ended;
			out.bars.push_back(
			  lettering_bar{.meeting_id     = r.m.id,
			                .share          = ended ? r.share_percent() : 0,
			                .ended          = ended,
			                .absent         = ended && r.absent(),
			                .needs_sign_out = ended && r.needs_sign_out,
			                .to_come        = !ended,
			                .running        = i < running.size() ? running[i] : std::nullopt,
			                .label = display::event_when(span_of(r.m), formats, this_year) + ": " + bar_words(r)});
			if(const auto& at = out.bars.back().running; at.has_value())
			{
				out.bars.back().label += ", running " + percent(*at);
				out.running_path += (out.running_path.empty() ? "M" : " L") + std::to_string(i) + ".5 " +
				                    std::to_string(100 - std::clamp(*at, 0, 100));
			}
		}
		if(!results.empty())
		{
			const auto first = results.front().m.day;
			const auto last  = results.back().m.day;
			out.description =
			  (results.size() == 1 ? std::string{"Share of the one meeting attended, "}
			                       : "Share of each of " + std::to_string(results.size()) + " meetings attended, ") +
			  span_text(first, last, formats) + ". Needs " + percent(threshold) + ".";
		}
		return out;
	}

	Wt::WContainerWidget* add_lettering_card(Wt::WContainerWidget* parent, const card_input& in,
	                                         const char* heading_tag)
	{
		const auto  prefix = "lettering-" + std::to_string(in.schedule.id);
		const bool  coach  = in.viewer == card_viewer::coach;
		const auto  sub    = child_tag(heading_tag);
		auto* const card   = add_box(parent, "section", "lettering-card");
		card->setId(prefix);
		card->setAttributeValue("aria-labelledby", prefix + "-heading");
		ui::add_heading(card, heading_tag, coach ? "Lettering: " + in.schedule.name : in.schedule.name)
		  ->setId(prefix + "-heading");

		const auto* const correct = coach && in.add_correct ? &in.add_correct : nullptr;

		if(in.results.empty())
		{
			ui::add_paragraph(card,
			                  "No meetings from " + display::short_date(in.assigned.from, in.formats, true) + " on.")
			  ->setId(prefix + "-none");
			// Extra credit with no meetings: still listed, newest first.
			auto rows = merged_rows(in, [](const meeting_result&) { return false; });
			if(!rows.empty())
			{
				std::ranges::reverse(rows);
				add_meetings_table(card, prefix, "Extra credit, newest first", rows, in, correct);
			}
			return card;
		}

		const auto f         = figures_of(in.results, in.extras);
		const auto threshold = in.schedule.threshold;
		const auto last_day  = in.results.back().m.day;
		const auto by        = headline_day(last_day, in.formats, in.this_year);

		auto* const summary = add_box(card, "div", "lettering-summary");
		std::string headline;
		if(f.still_to_come.count() == 0 && f.scheduled_so_far.count() > 0)
		{
			headline = "Finished " + by + ": " + percent(so_far_percent(f).value_or(0)) +
			           " of scheduled time · needed " + percent(threshold);
		}
		else
		{
			// Before any meeting has ended, extra credit already banked is
			// said in hours: there is no scheduled time to take a share of.
			const auto so_far = so_far_percent(f);
			const auto lead   = so_far.has_value() ? percent(*so_far) + " of scheduled time so far"
			                    : f.extra_credited.count() > 0 ? format_hours(f.extra_credited) + " of extra credit so far"
			                                                   : std::string{"No meetings yet"};
			headline          = lead + " · " +
			           (coach ? "needs " + percent(threshold) + " by " + by : percent(threshold) + " needed by " + by);
		}
		ui::add_paragraph(summary, headline, "lettering-headline")->setId(prefix + "-headline");
		if(coach)
		{
			add_standing_pill(summary, standing_of(f, threshold), f, threshold)->setId(prefix + "-standing");
		}

		add_figures(card, prefix, f);
		if(f.extra_credited.count() > 0)
		{
			ui::add_paragraph(card, "Includes " + format_hours(f.extra_credited) + " of extra credit.")
			  ->setId(prefix + "-extra");
		}
		add_chart(card, prefix, build_lettering_chart(in.results, threshold, in.formats, in.this_year, in.extras),
		          sub);

		// Recent meetings: the five latest rows that have started (listed
		// windows among them), newest first.
		ui::add_heading(card, sub, "Recent meetings")->setId(prefix + "-recent-heading");
		auto recent = merged_rows(in, [](const meeting_result& r) { return r.phase != meeting_phase::to_come; });
		std::ranges::reverse(recent);
		if(recent.size() > 5)
		{
			recent.resize(5);
		}
		if(recent.empty())
		{
			ui::add_paragraph(card, "No meeting has started yet.")->setId(prefix + "-recent-none");
		}
		else
		{
			add_meetings_table(card, prefix,
			                   lists_extra(recent) ? "Recent meetings and extra credit, newest first"
			                                       : "Recent meetings, newest first",
			                   recent, in, correct);
		}

		// Every meeting, oldest first (the chart's order), with the listed
		// windows: the chart's text. The summary counts meetings only.
		auto* const all   = ui::add_disclosure(card, prefix + "-all", "lettering-all",
		                                       "Show all " + meetings_count(in.results.size()), false);
		const auto  every = merged_rows(in, [](const meeting_result&) { return true; });
		add_meetings_table(all, prefix,
		                   lists_extra(every) ? "Every meeting and extra credit, oldest first"
		                                      : "Every meeting, oldest first",
		                   every, in, nullptr);
		return card;
	}

	std::vector<card_input> cards_for(schedule_db& schedules, attendance_db& store, long long user_id,
	                                  card_viewer viewer, sys_seconds now, const time_zone* zone,
	                                  const display::date_format& formats)
	{
		const auto                             assigned = schedules.assignments_for(user_id);
		std::vector<std::vector<meeting>>      meetings;
		std::vector<std::vector<extra_credit>> windows;
		std::optional<day_span>                span;
		for(const auto& [schedule, a]: assigned)
		{
			meetings.push_back(schedules.meetings_of(schedule.id));
			windows.push_back(schedules.extra_credit_of(schedule.id));
			span = days_spanned(meetings.back(), windows.back(), span);
		}
		// One read over every meeting's and window's day, each day whole, so
		// derive_day sees it as the record does.
		const auto entries   = span.has_value() ? store.entries_for(user_id, day_bounds(span->first, zone).first,
		                                                            day_bounds(span->last, zone).second)
		                                        : std::vector<entry_view>{};
		const auto this_year = local_day(now, zone).year();

		std::vector<card_input> out;
		for(std::size_t i = 0; i < assigned.size(); ++i)
		{
			const auto& [schedule, a] = assigned[i];
			out.push_back(card_input{.schedule  = schedule,
			                         .assigned  = a,
			                         .results   = results_for(meetings[i], a.from, entries, now, zone),
			                         .extras    = extra_results_for(windows[i], meetings[i], a.from, entries, now, zone),
			                         .viewer    = viewer,
			                         .formats   = formats,
			                         .this_year = this_year,
			                         .add_correct = {}});
		}
		return out;
	}
} // namespace attendance
