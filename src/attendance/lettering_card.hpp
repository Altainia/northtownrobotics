#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "attendance/lettering.hpp"
#include "attendance/schedule_db.hpp"
#include "display/date_format.hpp"

// A student's progress against one lettering schedule (spec
// 2026-12-17-attendance-lettering-design.md, "A student's progress"): the
// headline, the coach's standing pill, four figures, a chart with a bar per
// meeting and the running percentage, and its text, a table of the recent
// meetings and every meeting behind "Show all N meetings". The coach's view
// of a record draws one per schedule; the student's own record draws the
// same card without the pill, the standing words or Correct….
//
// Built on the server, like day_chart.cpp: the bars are grid columns sized by
// custom properties, and the running line an SVG path through Wt's XHTML
// filter, so it works without scripts.
namespace attendance
{
	// A meeting as display::event_when takes it: its day and its two wall
	// times ("Mon, Nov 23 · 3:00 pm – 6:00 pm").
	display::event_span span_of(const meeting& m);
	// An extra-credit window the same way.
	display::event_span span_of(const extra_credit& w);

	struct lettering_bar
	{
		long long          meeting_id{0};
		int                share{0}; // 0..100, height
		bool               ended{false}, absent{false}, needs_sign_out{false};
		bool               to_come{false}; // in progress included
		std::optional<int> running;        // running_percent
		// "Mon, Jan 4 · 3:00 pm – 6:00 pm: 1 h of 3 h, 33%, running 33%" /
		// "…: needs a sign-out, 1 h counted, running 25%" / "…: absent,
		// running 20%" / "…: in progress" / "…: still to come"; an ended
		// meeting's ends with the running percentage after it, as the line
		// draws it
		std::string label;
	};

	struct lettering_chart
	{
		std::vector<lettering_bar> bars;
		int                        threshold{80};
		// SVG path data in a viewBox "0 0 <bars> 100": "M0.5 0 L1.5 50 …",
		// one point at the middle of each ended meeting's column; empty with
		// no ended meeting.
		std::string running_path;
		// "Share of each of 32 meetings attended, Jan 4 to Mar 18, 2027.
		// Needs 80%."
		std::string description;
		// An ended window earned something, so the running line includes
		// extra credit (the legend says so).
		bool includes_extra{false};
	};

	// "80%"; `none` for no figure yet ("—" by default, "No meetings yet" in
	// the at-risk table). Every percentage the card and the at-risk table
	// show is spelled here.
	std::string percent(std::optional<int> value, std::string_view none = "—");

	// The coach's standing pill (standing_text in the colors of its
	// standing): the card and the at-risk table draw the same one, so a coach
	// comparing the two reads one rule.
	Wt::WText* add_standing_pill(Wt::WContainerWidget* parent, standing s, const figures& f, int threshold);
	// A count of one standing in the same pill: "2 Close", "3 Met" (the
	// schedule's At risk summary).
	Wt::WText* add_standing_count(Wt::WContainerWidget* parent, standing s, int count);

	// `extras` join the running line as running_percent's two-argument form
	// places them; the bars stay one per meeting.
	lettering_chart build_lettering_chart(const std::vector<meeting_result>& results, int threshold,
	                                      const display::date_format& formats, std::chrono::year this_year,
	                                      const std::vector<extra_result>& extras = {});

	enum class card_viewer
	{
		coach,
		student,
	};

	// A row Correct… is drawn on: the day it corrects (corrections are per
	// day, never per meeting or window), the control's id
	// ("lettering-<schedule>-correct-<meeting id>", or
	// "…-correct-extra-<window id>") and the row's when, which names it.
	struct correct_row
	{
		year_month_day day{};
		std::string    id;
		std::string    when;
	};

	struct card_input
	{
		schedule_entry              schedule;
		assignment                  assigned;
		std::vector<meeting_result> results;
		// The schedule's extra-credit windows from the from date on
		// (extra_results_for); an ended one that earned something, or needs
		// a sign-out, is listed with the meetings.
		std::vector<extra_result> extras;
		card_viewer               viewer{card_viewer::coach};
		display::date_format      formats{};
		std::chrono::year         this_year{};
		// Correct… for a meeting that has started, or a listed window, drawn
		// into its row's actions cell: nullptr draws none (a student, or no
		// edit_attendance). Never called for a student's card.
		std::function<void(Wt::WContainerWidget* cell, const correct_row& row)> add_correct;
	};

	// A section#lettering-<schedule id>.lettering-card, its heading at level
	// `heading_tag` ("h3") and the chart's and table's one below it.
	Wt::WContainerWidget* add_lettering_card(Wt::WContainerWidget* parent, const card_input& in,
	                                         const char* heading_tag);

	// The student's cards, read for `user_id`: assignments_for (by schedule
	// name), each schedule's meetings and extra-credit windows, and one
	// entries_for over the span of every meeting and window. A card ignores the record's range: a schedule has its
	// own. add_correct is left empty for the caller.
	std::vector<card_input> cards_for(schedule_db& schedules, attendance_db& store, long long user_id,
	                                  card_viewer viewer, sys_seconds now, const time_zone* zone,
	                                  const display::date_format& formats);
} // namespace attendance
