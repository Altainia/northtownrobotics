#include "attendance/schedule_page.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WJavaScript.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <iterator>
#include <optional>
#include <utility>

#include "attendance/lettering.hpp"
#include "attendance/lettering_card.hpp"
#include "attendance/student_record_view.hpp"
#include "attendance/team_clock.hpp"
#include "auth/display_name.hpp"
#include "auth/role.hpp"
#include "text.hpp"
#include "display/date_format.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/form_switch.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/ui_text.hpp"

namespace attendance
{
	namespace
	{
		using ui::add_cell;
		using ui::add_heading;
		using ui::add_paragraph;
		using ui::add_row;

		constexpr std::string_view edit_title         = "Edit name and threshold";
		constexpr std::string_view meeting_form_id    = "attendance-meeting-form";
		constexpr std::string_view change_form_id     = "attendance-assigned-form";
		constexpr std::string_view delete_id          = "attendance-schedule-delete";
		constexpr std::string_view remove_id          = "attendance-meeting-remove";
		constexpr std::string_view pattern_title      = "Add meetings from a pattern";
		constexpr std::string_view meeting_new_title  = "Add one meeting";
		constexpr std::string_view meeting_edit_title = "Edit meeting";
		constexpr std::string_view meetings_heading   = "attendance-meetings-heading";
		constexpr std::string_view enter_a_time       = "Enter a time.";

		// Monday first, as the form lists them; each with its id's ending.
		constexpr std::array<std::pair<std::chrono::weekday, std::string_view>, 7> week{{
		  {std::chrono::Monday, "mon"},
		  {std::chrono::Tuesday, "tue"},
		  {std::chrono::Wednesday, "wed"},
		  {std::chrono::Thursday, "thu"},
		  {std::chrono::Friday, "fri"},
		  {std::chrono::Saturday, "sat"},
		  {std::chrono::Sunday, "sun"},
		}};

		// "15:00", as a time field holds it.
		std::string hh_mm(std::chrono::minutes at)
		{
			return std::format("{:02}:{:02}", at.count() / 60, at.count() % 60);
		}

		std::string count_of(std::size_t n, std::string_view one, std::string_view many)
		{
			return std::to_string(n) + " " + std::string{n == 1 ? one : many};
		}

		// A time field's text as minutes from midnight (seconds dropped).
		std::optional<std::chrono::minutes> minutes_from(const std::string& text)
		{
			return parse_clock(text).transform(
			  [](std::chrono::seconds at) { return std::chrono::floor<std::chrono::minutes>(at); });
		}

		// A press's refusals: each marked on its field, the first kept for the
		// summary.
		struct first_refusal
		{
			std::string sentence;

			void on(const form_field& field, const std::string& why)
			{
				set_field_error(field, why);
				if(sentence.empty())
				{
					sentence = why;
				}
			}
		};

		// The Students' ids: a student's row and its two buttons.
		std::string assigned_id(long long uid, std::string_view suffix = {})
		{
			return "attendance-assigned-" + std::to_string(uid) + std::string{suffix};
		}

		constexpr std::string_view assign_title     = "Assign students";
		constexpr std::string_view students_heading = "attendance-students-heading";
		constexpr std::string_view unassign_id      = "attendance-assignment-remove";

		std::string change_title(const std::string& name)
		{
			return "Change the from date for " + name;
		}

		// By name ignoring ASCII case, then id.
		template<class Row>
		void sort_by_name(std::vector<Row>& rows)
		{
			std::ranges::sort(rows, [](const Row& a, const Row& b) {
				const auto ka = text::to_lower(a.name);
				const auto kb = text::to_lower(b.name);
				return ka != kb ? ka < kb : a.user_id < b.user_id;
			});
		}

		std::string text_of(const form_field& field)
		{
			return field.control->valueText().toUTF8();
		}

		// A field drawn as a WLineEdit of `type` holding `value`.
		form_field add_typed_field(Wt::WContainerWidget* parent, const std::string& id, const std::string& label,
		                           const std::string& type, const std::string& value)
		{
			auto edit = std::make_unique<Wt::WLineEdit>();
			edit->setAttributeValue("type", type);
			edit->setValueText(Wt::WString::fromUTF8(value));
			return add_form_field(parent, id, label, std::move(edit), false);
		}

		// "It runs 3:00 pm – 6:00 pm.", after the overlap's sentence.
		std::string overlap_sentence(const meeting& other, const display::date_format& formats)
		{
			return schedule_refusal(schedule_error::overlaps) + " It runs " +
			       display::clock(std::chrono::seconds{other.start}, formats) + " – " +
			       display::clock(std::chrono::seconds{other.end}, formats) + ".";
		}

		// " 1 date was skipped: its start time does not exist that day (the
		// clocks go forward).", or "is skipped" before Add; nothing for 0.
		std::string no_time_text(int n, bool done)
		{
			if(n <= 0)
			{
				return {};
			}
			if(n == 1)
			{
				return std::string{" 1 date "} + (done ? "was" : "is") +
				       " skipped: its start time does not exist that day (the clocks go forward).";
			}
			return " " + std::to_string(n) + " dates " + (done ? "were" : "are") +
			       " skipped: their start times do not exist those days (the clocks go forward).";
		}

		// A pattern refused: nothing_to_add says why there is nothing (the
		// clocks' gap, overlaps, or both), from the dates tallied again.
		std::string pattern_refusal(schedule_error e, const pattern& p, const std::vector<meeting>& existing,
		                            const time_zone* zone)
		{
			if(e != schedule_error::nothing_to_add)
			{
				return schedule_refusal(e);
			}
			const auto tally = tally_pattern(p, existing, zone);
			return nothing_to_add_sentence(tally.skipped, tally.no_time);
		}

		std::string pattern_added_text(const pattern_added& a)
		{
			auto out = "Added " + count_of(static_cast<std::size_t>(a.added), "meeting", "meetings") + ".";
			if(a.skipped == 1)
			{
				out += " 1 was skipped: it overlaps a meeting already in the schedule.";
			}
			else if(a.skipped > 1)
			{
				out += " " + std::to_string(a.skipped) + " were skipped: they overlap meetings already in the schedule.";
			}
			return out + no_time_text(a.no_time, true);
		}

		Wt::WAnchor* add_back_link(Wt::WContainerWidget* parent)
		{
			auto* const back = parent->addNew<Wt::WAnchor>(ui::page_link(std::string{schedules_root}));
			back->setId("attendance-schedule-back");
			ui::set_plain_text(back, "All schedules");
			return back;
		}

		constexpr std::string_view at_risk_fold = "attendance-at-risk-fold";
		constexpr std::string_view fold_style   = "attendance-fold";

		// "attendance-meetings-2026-12", a month's heading id; its fold's is
		// that and "-fold".
		std::string month_id(std::chrono::year_month month)
		{
			return std::format("attendance-meetings-{:04}-{:02}", static_cast<int>(month.year()),
			                   static_cast<unsigned>(month.month()));
		}

		// At risk's fold, or a month's (any valid month: what the browser
		// reports names one drawn, and nothing else is kept).
		bool is_schedule_fold(std::string_view id)
		{
			if(id == at_risk_fold)
			{
				return true;
			}
			constexpr std::string_view head = "attendance-meetings-";
			constexpr std::string_view tail = "-fold";
			if(!id.starts_with(head) || !id.ends_with(tail))
			{
				return false;
			}
			const auto ym = id.substr(head.size(), id.size() - head.size() - tail.size());
			if(ym.size() != 7 || ym[4] != '-' ||
			   !std::ranges::all_of(ym.substr(0, 4), [](char c) { return c >= '0' && c <= '9'; }) ||
			   !std::ranges::all_of(ym.substr(5), [](char c) { return c >= '0' && c <= '9'; }))
			{
				return false;
			}
			const int month = (ym[5] - '0') * 10 + (ym[6] - '0');
			return month >= 1 && month <= 12;
		}

		// What section_drag.js's toggle listener reports, and how the fold was
		// drawn, so its arrival open is not reported back.
		void mark_fold(Wt::WContainerWidget* body, bool open)
		{
			auto* const fold = body->parent();
			fold->setAttributeValue("data-schedule-fold", "");
			fold->setAttributeValue("data-schedule-fold-open", open ? "1" : "0");
		}

		// window.ntrScheduleFoldToggle(foldId, open), section_drag.js's one
		// toggle listener's report for a schedule's folds: defined here when
		// the session runs scripts and again on the Ajax upgrade (never a
		// JSlot, CLAUDE.md), then the toggles made before it existed are sent
		// (window.ntrToggleFlush). Built once with the screen, outside what a
		// redraw replaces.
		class schedule_fold_bridge: public Wt::WContainerWidget
		{
		public:
			schedule_fold_bridge()
			{
				setId("attendance-schedule-fold-bridge");
				if(Wt::WApplication::instance()->environment().ajax())
				{
					define_function();
				}
			}

			Wt::JSignal<std::string, int>& toggled() { return m_toggle; }

		protected:
			void enableAjax() override
			{
				Wt::WContainerWidget::enableAjax();
				define_function();
			}

		private:
			void define_function()
			{
				Wt::WApplication::instance()->doJavaScript("window.ntrScheduleFoldToggle=function(f,o){" +
				                                           m_toggle.createCall({"f", "o"}) +
				                                           "};if(window.ntrToggleFlush){window.ntrToggleFlush();}");
			}

			Wt::JSignal<std::string, int> m_toggle{this, "scheduleFoldToggle"};
		};
	} // namespace

	schedule_page::schedule_page(schedules_deps deps, const render_context& ctx, long long id, mode m,
	                             long long item):
	  schedules_screen_base{std::move(deps), "attendance-schedule"}, m_id{id}, m_mode{m}
	{
		if(m == mode::assign && team_zone().has_value())
		{
			m_assign.from = iso_day(today());
		}
		if(m == mode::student)
		{
			for(const auto& found: m_db.assignments_of(m_id))
			{
				if(found.user_id == item)
				{
					m_change =
					  change_draft{.user_id = item, .name = person_name(m_deps.users, item), .from = iso_day(found.from)};
				}
			}
		}
		if(m == mode::meeting)
		{
			for(const auto& found: m_db.meetings_of(m_id))
			{
				if(found.id == item)
				{
					m_meeting = meeting_draft{.meeting_id = found.id,
					                          .date       = iso_day(found.day),
					                          .start      = hh_mm(found.start),
					                          .end        = hh_mm(found.end)};
				}
			}
		}
		// Built once with the screen, whether or not this page runs scripts
		// yet (a page load upgrades to Ajax after its first response): a
		// <dialog> is not a tag Wt can create in an Ajax update.
		m_dialog  = body()->addNew<ui::modal_dialog>("attendance-schedule-dialog", std::string{edit_title});
		m_confirm = body()->addNew<ui::confirm_popup>("attendance-schedule-confirm");
		body()->addNew<schedule_fold_bridge>()->toggled().connect(
		  this, [this](const std::string& fold, int open) { fold_toggled(fold, open); });
		rebuild();
		say_schedules_carried(*this, *this, ctx);
	}

	std::string schedule_page::summary_text() const
	{
		const auto* const summary = status().summary();
		return summary == nullptr || summary->isHidden() ? std::string{} : summary->text().toUTF8();
	}

	void schedule_page::draw(Wt::WContainerWidget* host)
	{
		m_edit_open   = nullptr;
		m_delete_open = nullptr;
		const auto s  = m_db.find(m_id);
		if(s.has_value())
		{
			m_name = s->name;
		}
		add_heading(host, "h2", m_name)->setId(std::string{schedule_heading_id});
		if(!s.has_value())
		{
			add_back_link(host);
			return;
		}
		if(in_popup())
		{
			add_paragraph(host, facts_text(*s))->setId("attendance-schedule-facts");
		}
		add_back_link(host)->setStyleClass("attendance-schedule-back");

		// The zone unset since the page was drawn (a press found it).
		if(!team_zone().has_value())
		{
			add_no_zone(host);
			return;
		}
		if(m_mode == mode::edit)
		{
			draw_edit_form(host, *s);
			return;
		}
		if(m_mode == mode::assign || m_mode == mode::student)
		{
			const auto title = m_mode == mode::assign ? std::string{assign_title} : change_title(m_change.name);
			add_heading(host, "h3", title)->setId("attendance-students-form-heading");
			if(!m_controls)
			{
				return;
			}
			if(m_mode == mode::student)
			{
				// Removed since: the summary says so, and there is nothing to change.
				const auto assigned = m_db.assignments_of(m_id);
				if(std::ranges::find(assigned, m_change.user_id, &assignment::user_id) == assigned.end())
				{
					return;
				}
			}
			auto* const form = host->addNew<Wt::WContainerWidget>();
			if(m_mode == mode::assign)
			{
				draw_assign_form(form);
			}
			else
			{
				draw_change_form(form);
			}
			return;
		}
		if(!in_popup())
		{
			const auto title = m_mode == mode::pattern       ? pattern_title
			                   : m_mode == mode::meeting_new ? meeting_new_title
			                                                 : meeting_edit_title;
			add_heading(host, "h3", title)->setId("attendance-meeting-form-heading");
			if(!m_controls)
			{
				return;
			}
			if(m_mode == mode::meeting)
			{
				// Removed since: the summary says so, and there is nothing to
				// edit (as a student's page does).
				const auto meetings = m_db.meetings_of(m_id);
				if(std::ranges::find(meetings, m_meeting.meeting_id, &meeting::id) == meetings.end())
				{
					return;
				}
			}
			auto* const form = host->addNew<Wt::WContainerWidget>();
			if(m_mode == mode::pattern)
			{
				draw_pattern_form(form);
			}
			else
			{
				draw_meeting_form(form);
			}
			return;
		}
		if(m_controls)
		{
			draw_actions(host, *s);
		}
		add_view_tabs(host, "Schedule views",
		              {{"attendance-schedule-tab-students", "Students", schedule_path(m_id), m_mode == mode::page},
		               {"attendance-schedule-tab-dates", "Dates", schedule_dates_path(m_id), m_mode == mode::dates}});
		if(m_mode == mode::dates)
		{
			draw_dates_tab(host);
		}
		else
		{
			draw_students_tab(host, *s);
		}
	}

	void schedule_page::draw_students_tab(Wt::WContainerWidget* host, const schedule_entry& s)
	{
		draw_at_risk(host, s);
		draw_students(host, s);
	}

	void schedule_page::draw_dates_tab(Wt::WContainerWidget* host)
	{
		draw_meetings(host);
	}

	std::string schedule_page::facts_text(const schedule_entry& s)
	{
		std::string out      = "Needs " + std::to_string(s.threshold) + "% of scheduled time · ";
		const auto  meetings = m_db.meetings_of(s.id);
		if(meetings.empty())
		{
			return out + "No meetings yet";
		}
		const auto first = display::short_date(meetings.front().day, m_deps.formats, true);
		const auto last  = display::short_date(meetings.back().day, m_deps.formats, true);
		out += first == last ? first : first + " to " + last;
		const auto count = meetings.size();
		return out + " · " + std::to_string(count) + (count == 1 ? " meeting" : " meetings");
	}

	void schedule_page::draw_actions(Wt::WContainerWidget* host, const schedule_entry& s)
	{
		auto* const actions = host->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("attendance-schedule-actions");
		auto* const edit_slot = actions->addNew<ui::scripted_slot>(
		  [this](Wt::WContainerWidget* slot) {
			  auto* const open = ui::add_button(slot, "Edit name and threshold…", ui::button_kind::secondary,
			                                    "attendance-schedule-edit-open");
			  open->clicked().connect([this] { open_edit(); });
			  m_edit_open = open;
		  },
		  [this](Wt::WContainerWidget* slot) {
			  auto* const link = slot->addNew<Wt::WAnchor>(ui::page_link(schedule_edit_path(m_id)));
			  link->setId("attendance-schedule-edit-open");
			  ui::set_plain_text(link, "Edit name and threshold…");
			  ui::style_as_button(link, ui::button_kind::secondary);
			  m_edit_open = link;
		  });
		edit_slot->setInline(true);

		m_delete_open =
		  ui::add_button(actions, "Delete schedule…", ui::button_kind::destructive, "attendance-schedule-delete-open");
		m_delete_open->clicked().connect([this] { delete_pressed(); });

		if(m_asking_delete)
		{
			auto question      = delete_question(s.name);
			question.on_cancel = [this] {
				m_asking_delete = false;
				rebuild();
				if(m_delete_open != nullptr)
				{
					m_delete_open->setAttributeValue("autofocus", "autofocus");
				}
			};
			ui::add_inline_confirmation(host, std::move(question), ui::inline_focus::safe);
		}
	}

	void schedule_page::draw_edit_form(Wt::WContainerWidget* host, const schedule_entry& s)
	{
		add_heading(host, "h3", edit_title)->setId("attendance-schedule-edit-heading");
		if(!m_controls)
		{
			return;
		}
		auto* const form    = host->addNew<Wt::WContainerWidget>();
		m_fields            = add_schedule_form(form, s.name, s.threshold);
		auto* const actions = ui::add_form_actions(form);
		auto* const cancel  = actions->addNew<Wt::WAnchor>(ui::page_link(schedule_path(m_id)));
		cancel->setId("attendance-schedule-cancel");
		ui::set_plain_text(cancel, "Cancel");
		ui::style_as_button(cancel, ui::button_kind::secondary);
		auto* const save = ui::add_button(actions, "Save", ui::button_kind::primary, "attendance-schedule-save");
		follow_schedule_form(save, "Save");
		const auto pressed = [this] { save_pressed(); };
		save->clicked().connect(pressed);
		m_fields.name->enterPressed().connect(pressed);
		m_fields.threshold->enterPressed().connect(pressed);
	}

	void schedule_page::draw_at_risk(Wt::WContainerWidget* host, const schedule_entry& s)
	{
		auto* const section = host->addNew<Wt::WContainerWidget>();
		section->setHtmlTagName("section");
		section->setId("attendance-at-risk");
		section->setAttributeValue("aria-labelledby", "attendance-at-risk-heading");

		auto rows = risk_rows_for(m_db, m_deps.store, m_deps.users, s, now_from(m_deps.now), *team_zone());
		if(rows.empty())
		{
			add_heading(section, "h3", "At risk")->setId("attendance-at-risk-heading");
			add_paragraph(section, "No students are assigned yet.")->setId("attendance-at-risk-empty");
			return;
		}
		sort_worst_first(rows, s.threshold);
		std::vector<standing> standings;
		standings.reserve(rows.size());
		for(const auto& row: rows)
		{
			standings.push_back(row.s);
		}
		const auto counts = standing_counts(standings);
		// A fold (spec 2026-12-18-schedule-tabs-design.md, goal 4), open when
		// anyone is Close: its summary is the h3 and a pill per standing
		// present. The hidden suffix only reserves the pills' slot.
		const std::string fold_id{at_risk_fold};
		const bool        open = fold_open(fold_id, at_risk_drawn_open(counts));
		auto* const       fold = ui::add_disclosure(section, fold_id, std::string{fold_style}, "At risk", open, ",");
		mark_fold(fold, open);
		auto* const title = ui::disclosure_summary(fold);
		title->setHtmlTagName("h3");
		title->setInline(false);
		title->setId("attendance-at-risk-heading");
		if(auto* const pills = ui::disclosure_suffix_box(fold))
		{
			pills->setStyleClass("attendance-fold-counts");
			pills->setId("attendance-at-risk-counts");
			for(const auto& [standing, n]: counts)
			{
				add_standing_count(pills, standing, n);
			}
		}
		auto* const body =
		  ui::add_scrolling_table(fold, "Every assigned student, the furthest behind first",
		                          {"Student", "So far", "Best possible", "Needs of what's left", "Standing"},
		                          "admin-table attendance-at-risk-table");
		for(const auto& row: rows)
		{
			auto* const tr = add_row(body);
			tr->setId("attendance-at-risk-" + std::to_string(row.user_id));
			add_row_header_link(tr, record_path(row.user_id), row.name);
			add_cell(tr, percent(so_far_percent(row.f), "No meetings yet"));
			add_cell(tr, percent(best_possible_percent(row.f)));
			add_cell(tr, needs_text(row.f, s.threshold));
			add_standing_pill(ui::add_data_cell(tr), row.s, row.f, s.threshold);
		}
	}

	void schedule_page::open_edit()
	{
		if(!may_write(nullptr))
		{
			return;
		}
		const auto s = m_db.find(m_id);
		if(!s.has_value())
		{
			schedule_gone(nullptr);
			return;
		}
		m_dialog->set_title(std::string{edit_title});
		auto* const holder  = refill_popup();
		m_fields            = add_schedule_form(holder, s->name, s->threshold);
		auto* const actions = ui::add_form_actions(holder);
		auto* const cancel =
		  ui::add_button(actions, "Cancel", ui::button_kind::secondary, "attendance-schedule-cancel");
		cancel->setAttributeValue("type", "button");
		cancel->setAttributeValue("data-dialog-action", "request-close");
		auto* const save = ui::add_button(actions, "Save", ui::button_kind::primary, "attendance-schedule-save");
		follow_schedule_form(save, "Save");
		const auto pressed = [this] { save_pressed(); };
		save->clicked().connect(pressed);
		m_fields.name->enterPressed().connect(pressed);
		m_fields.threshold->enterPressed().connect(pressed);
		m_dialog->open();
		m_fields.name->setFocus();
	}

	void schedule_page::save_pressed()
	{
		auto* const dialog = in_popup() ? m_dialog : nullptr;
		if(!may_write(dialog))
		{
			return;
		}
		const auto saved =
		  m_db.update(m_id, m_fields.name->valueText().toUTF8(), m_fields.threshold->valueText().toUTF8());
		if(!saved)
		{
			if(saved.error() == schedule_error::not_found)
			{
				schedule_gone(dialog);
				return;
			}
			const auto sentence = mark_schedule_refusal(m_fields, saved.error());
			if(dialog != nullptr)
			{
				m_dialog_status.report(sentence);
			}
			else
			{
				report(sentence);
			}
			return;
		}
		if(m_mode == mode::edit)
		{
			go_to(schedule_path(m_id), "Saved.", schedule_heading_id, nullptr);
			return;
		}
		rebuild();
		if(m_edit_open != nullptr)
		{
			m_dialog->return_focus_to(*m_edit_open);
		}
		m_dialog->close();
		announce("Saved.");
	}

	void schedule_page::delete_pressed()
	{
		if(!may_write(nullptr))
		{
			return;
		}
		const auto s = m_db.find(m_id);
		if(!s.has_value())
		{
			schedule_gone(nullptr);
			return;
		}
		if(!schedules_scripted())
		{
			m_asking_delete = true;
			rebuild();
			return;
		}
		m_confirm->ask(delete_question(s->name), *m_delete_open);
	}

	ui::confirmation schedule_page::delete_question(const std::string& name)
	{
		return ui::confirmation{.question = "Delete " + name + "?",
		                        .explanation =
		                          "Its meetings and assignments are removed. Attendance entries are not touched.",
		                        .safe_label   = "Cancel",
		                        .action_label = "Delete schedule",
		                        .action_kind  = ui::button_kind::destructive,
		                        .id           = std::string{delete_id},
		                        .must_type    = std::nullopt,
		                        .on_confirm   = [this](const std::string&) { delete_confirmed(); },
		                        .on_cancel    = {},
		                        .details      = {}};
	}

	void schedule_page::delete_for_test()
	{
		if(m_delete_open != nullptr)
		{
			m_delete_open->clicked().emit(Wt::WMouseEvent{});
		}
	}

	void schedule_page::confirm_for_test()
	{
		auto* const action = dynamic_cast<Wt::WPushButton*>(findById(std::string{delete_id} + "-action"));
		if(action != nullptr)
		{
			action->clicked().emit(Wt::WMouseEvent{});
		}
	}

	void schedule_page::delete_confirmed()
	{
		// Every refusal below redraws the opener away while the question is
		// still open: its close sends the focus to the summary (the heading
		// when there is none). Nothing, when the question was asked in place.
		const auto refused_focus = [this] {
			m_asking_delete = false;
			m_confirm->focus_after(status(), findById(std::string{schedule_heading_id}));
		};
		if(!may_write(nullptr))
		{
			refused_focus();
			return;
		}
		const auto name    = m_db.find(m_id).transform([](const schedule_entry& s) { return s.name; });
		const auto removed = m_db.remove(m_id);
		if(!removed)
		{
			if(removed.error() == schedule_error::not_found)
			{
				m_asking_delete = false;
				schedule_gone(nullptr);
			}
			else
			{
				m_asking_delete = false;
				rebuild();
				report(schedule_refusal(removed.error()));
			}
			refused_focus();
			return;
		}
		go_to(std::string{schedules_root}, "Deleted “" + name.value_or(m_name) + "”.", schedules_heading_id, nullptr);
	}

	void schedule_page::schedule_gone(ui::modal_dialog* dialog)
	{
		close_toward_summary(dialog);
		m_controls = false;
		rebuild();
		report(schedule_refusal(schedule_error::not_found));
	}
	// ---- Meetings ----------------------------------------------------------

	void schedule_page::draw_meetings(Wt::WContainerWidget* host)
	{
		m_pattern_open      = nullptr;
		m_meeting_new_open  = nullptr;
		auto* const section = host->addNew<Wt::WContainerWidget>();
		section->setHtmlTagName("section");
		section->setId("attendance-meetings");
		section->setAttributeValue("aria-labelledby", std::string{meetings_heading});
		auto* const heading = add_heading(section, "h3", "Meetings");
		heading->setId(std::string{meetings_heading});
		// A focus target once the last meeting of a month is removed.
		heading->setAttributeValue("tabindex", "-1");

		if(m_controls)
		{
			auto* const actions = section->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("attendance-meetings-actions");
			const auto opener = [this, actions](std::string_view label, std::string_view id, std::string path,
			                                    std::function<void()> open, Wt::WWidget*& out) {
				auto* const slot = actions->addNew<ui::scripted_slot>(
				  [label, id, open, &out](Wt::WContainerWidget* holder) {
					  auto* const button = ui::add_button(holder, label, ui::button_kind::secondary, id);
					  button->clicked().connect([open] { open(); });
					  out = button;
				  },
				  [label, id, path, &out](Wt::WContainerWidget* holder) {
					  auto* const link = holder->addNew<Wt::WAnchor>(ui::page_link(path));
					  link->setId(std::string{id});
					  ui::set_plain_text(link, label);
					  ui::style_as_button(link, ui::button_kind::secondary);
					  out = link;
				  });
				slot->setInline(true);
			};
			opener(
			  "Add meetings from a pattern…", "attendance-pattern-open", pattern_path(m_id), [this] { open_pattern(); },
			  m_pattern_open);
			opener(
			  "Add one meeting…", "attendance-meeting-new-open", meeting_new_path(m_id), [this] { open_meeting(0); },
			  m_meeting_new_open);
		}

		const auto meetings = m_db.meetings_of(m_id);
		if(meetings.empty())
		{
			add_paragraph(section, "There are no meetings yet.")->setId("attendance-meetings-empty");
			return;
		}
		const auto* const zone = *team_zone();
		const auto        now  = today();
		// meetings_of is by day: each month's meetings are together.
		std::vector<meeting> month;
		for(const auto& m: meetings)
		{
			if(!month.empty() &&
			   (month.front().day.year() != m.day.year() || month.front().day.month() != m.day.month()))
			{
				draw_month(section, month, zone, now);
				month.clear();
			}
			month.push_back(m);
		}
		draw_month(section, month, zone, now);
	}

	void schedule_page::draw_month(Wt::WContainerWidget* section, const std::vector<meeting>& month,
	                               const time_zone* zone, year_month_day today)
	{
		const auto first     = month.front().day;
		const auto this_year = today.year();
		const auto ym        = first.year() / first.month();
		const auto name = display::month_name(first.month()) + " " + std::to_string(static_cast<int>(first.year()));
		// A fold (goal 5): today's month open, and the next when the coming
		// week reaches into it; a month whose meeting's Remove is asked in
		// place (without JavaScript) open too, so the question's row shows.
		const auto  fold_id = month_id(ym) + "-fold";
		const bool  asked   = std::ranges::any_of(month, [this](const meeting& m) { return m.id == m_asking_remove; });
		const bool  open    = asked || fold_open(fold_id, month_drawn_open(ym, today));
		auto* const fold    = ui::add_disclosure(section, fold_id, std::string{fold_style}, name, open,
		                                         " (" + count_of(month.size(), "meeting", "meetings") + ")");
		mark_fold(fold, open);
		auto* const title = ui::disclosure_summary(fold);
		title->setHtmlTagName("h4");
		title->setInline(false);
		title->setId(month_id(ym));
		if(auto* const count = ui::disclosure_suffix(fold))
		{
			count->setStyleClass("attendance-fold-count");
		}
		auto* const    rows   = ui::add_scrolling_table(fold, "Meetings in " + name, {"Meeting", "Length", "Actions"},
		                                                "admin-table attendance-meetings-table");
		const meeting* asking = nullptr;
		// Goal 6: with no meeting today, a row says so in today's place.
		const bool today_here = ym == today.year() / today.month();
		bool       today_said =
		  !today_here || std::ranges::any_of(month, [today](const meeting& m) { return m.day == today; });
		const auto say_today = [&rows, &today_said] {
			auto* const tr = add_row(rows);
			tr->setId("attendance-meetings-today");
			tr->setStyleClass("attendance-meeting-today");
			auto* const cell = ui::add_data_cell(tr);
			cell->setAttributeValue("colspan", "3");
			ui::add_text(cell, "Today — no meeting");
			today_said = true;
		};
		for(const auto& m: month)
		{
			if(!today_said && m.day > today)
			{
				say_today();
			}
			const auto  mid = std::to_string(m.id);
			auto* const tr  = add_row(rows);
			tr->setId("attendance-meeting-" + mid);
			if(m.day == today)
			{
				tr->setStyleClass("attendance-meeting-today");
				auto* const when = ui::add_data_cell(tr);
				ui::add_text(when, "Today", "attendance-today-tag");
				ui::add_text(when, ", ", "visually-hidden");
				ui::add_text(when, display::event_when(span_of(m), m_deps.formats, this_year));
			}
			else
			{
				add_cell(tr, display::event_when(span_of(m), m_deps.formats, this_year));
			}
			const auto window = window_of(m, zone);
			add_cell(tr, format_hours(std::chrono::duration_cast<std::chrono::seconds>(window.end - window.start)));
			auto* const actions = ui::add_data_cell(tr, "attendance-meeting-actions");
			if(!m_controls)
			{
				continue;
			}
			const auto  on   = "the meeting on " + display::short_date(m.day, m_deps.formats, true);
			auto* const edit = actions->addNew<ui::scripted_slot>(
			  [this, mid, on, id = m.id](Wt::WContainerWidget* holder) {
				  auto* const button = ui::add_button(holder, "Edit", ui::button_kind::secondary,
				                                      "attendance-meeting-" + mid + "-edit", ui::button_size::small);
				  ui::set_button_label(button, "Edit", on);
				  button->clicked().connect([this, id] { open_meeting(id); });
			  },
			  [this, mid, on, id = m.id](Wt::WContainerWidget* holder) {
				  auto* const link = holder->addNew<Wt::WAnchor>(ui::page_link(meeting_path(m_id, id)));
				  link->setId("attendance-meeting-" + mid + "-edit");
				  ui::set_link_label(link, "Edit", on);
				  ui::style_as_button(link, ui::button_kind::secondary, ui::button_size::small);
			  });
			edit->setInline(true);
			auto* const remove = ui::add_button(actions, "Remove", ui::button_kind::destructive,
			                                    "attendance-meeting-" + mid + "-remove", ui::button_size::small);
			ui::set_button_label(remove, "Remove", on);
			remove->clicked().connect([this, id = m.id] { remove_pressed(id); });
			if(m.id == m_asking_remove)
			{
				asking = &m;
			}
		}
		if(!today_said)
		{
			say_today();
		}
		if(asking != nullptr)
		{
			auto question      = remove_question(*asking);
			question.on_cancel = [this, id = asking->id] {
				m_asking_remove = 0;
				rebuild();
				if(auto* const remove = findById("attendance-meeting-" + std::to_string(id) + "-remove"))
				{
					remove->setAttributeValue("autofocus", "autofocus");
				}
			};
			ui::add_inline_confirmation(section, std::move(question), ui::inline_focus::safe);
		}
	}

	Wt::WContainerWidget* schedule_page::refill_popup()
	{
		auto* const content = m_dialog->content();
		content->clear();
		// A fresh div each time: the popup is refilled, never rebuilt.
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		m_dialog_status.attach(holder, "attendance-schedule-dialog-summary", false);
		return holder;
	}

	void schedule_page::fold_toggled(const std::string& fold_id, int open)
	{
		// Nothing is written, so nothing is re-checked: this only says how
		// the next redraw draws the fold. It wins over the default for the
		// screen's life, even when the default would now differ.
		if(is_schedule_fold(fold_id))
		{
			m_folds[fold_id] = open != 0;
		}
	}

	bool schedule_page::fold_open(const std::string& fold_id, bool by_default) const
	{
		const auto found = m_folds.find(fold_id);
		return found != m_folds.end() ? found->second : by_default;
	}

	year_month_day schedule_page::today() const
	{
		return local_day(now_from(m_deps.now), *team_zone());
	}

	std::chrono::year schedule_page::this_year() const
	{
		return today().year();
	}

	void schedule_page::redraw_form(void (schedule_page::*draw_form)(Wt::WContainerWidget*))
	{
		if(!in_popup())
		{
			rebuild();
			return;
		}
		(this->*draw_form)(refill_popup());
	}

	void schedule_page::report_form(const std::string& sentence)
	{
		if(in_popup())
		{
			m_dialog_status.report(sentence);
		}
		else
		{
			report(sentence);
		}
	}

	// The form's Cancel: a close request in the popup, a link back to the
	// schedule on its page.
	namespace
	{
		void add_cancel(Wt::WContainerWidget* actions, bool popup, const std::string& back)
		{
			if(popup)
			{
				auto* const cancel =
				  ui::add_button(actions, "Cancel", ui::button_kind::secondary, "attendance-schedule-cancel");
				cancel->setAttributeValue("type", "button");
				cancel->setAttributeValue("data-dialog-action", "request-close");
				return;
			}
			auto* const cancel = actions->addNew<Wt::WAnchor>(ui::page_link(back));
			cancel->setId("attendance-schedule-cancel");
			ui::set_plain_text(cancel, "Cancel");
			ui::style_as_button(cancel, ui::button_kind::secondary);
		}
	} // namespace

	void schedule_page::draw_pattern_form(Wt::WContainerWidget* holder)
	{
		const bool counted = m_pending.has_value();
		auto&      f       = m_pattern_fields;
		f                  = pattern_fields{};

		auto* const days = holder->addNew<Wt::WContainerWidget>();
		days->setHtmlTagName("fieldset");
		days->setId("attendance-pattern-days");
		days->setStyleClass("field attendance-pattern-days");
		days->setAttributeValue("aria-describedby", "attendance-pattern-days-error");
		ui::add_tagged(days, "legend", "Days");
		for(const auto& [day, slug]: week)
		{
			auto* const box = ui::add_switch(days, "attendance-pattern-day-" + std::string{slug},
			                                 display::weekday_name(day), m_pattern.days.contains(day));
			box->setDisabled(counted);
			f.days.emplace_back(day, box);
		}
		f.days_error = days->addNew<Wt::WText>();
		f.days_error->setTextFormat(Wt::TextFormat::Plain);
		f.days_error->setId("attendance-pattern-days-error");
		f.days_error->setInline(false);
		f.days_error->setStyleClass("field-error");

		f.start = add_typed_field(holder, "attendance-pattern-start", "Starts at", "time", m_pattern.start);
		f.end   = add_typed_field(holder, "attendance-pattern-end", "Ends at", "time", m_pattern.end);
		f.first = add_typed_field(holder, "attendance-pattern-first", "First date", "date", m_pattern.first);
		f.last  = add_typed_field(holder, "attendance-pattern-last", "Last date", "date", m_pattern.last);

		if(!counted)
		{
			auto* const actions = ui::add_form_actions(holder);
			add_cancel(actions, in_popup(), schedule_dates_path(m_id));
			auto* const next = ui::add_button(actions, "Next", ui::button_kind::primary, "attendance-pattern-next");
			next->clicked().connect([this] { pattern_next(); });
			return;
		}

		for(const auto* const field: {&f.start, &f.end, &f.first, &f.last})
		{
			dynamic_cast<Wt::WLineEdit*>(field->control)->setReadOnly(true);
		}
		const auto& plan  = m_plan;
		const auto  first = display::short_date(plan.to_add.front().day, m_deps.formats, true);
		const auto  last  = display::short_date(plan.to_add.back().day, m_deps.formats, true);
		auto        count = "This adds " + count_of(plan.to_add.size(), "meeting", "meetings") +
		             (plan.to_add.size() == 1 ? ", on " + first : ", from " + first + " to " + last) + ".";
		if(plan.skipped == 1)
		{
			count += " 1 date is skipped: it overlaps a meeting already in the schedule.";
		}
		else if(plan.skipped > 1)
		{
			count +=
			  " " + std::to_string(plan.skipped) + " dates are skipped: they overlap meetings already in the schedule.";
		}
		count += no_time_text(plan.no_time, false);
		// Before the actions, which it explains.
		ui::add_paragraph(holder, count)->setId("attendance-pattern-count");

		auto* const step_actions = ui::add_form_actions(holder);
		auto* const back = ui::add_button(step_actions, "Back", ui::button_kind::secondary, "attendance-pattern-back");
		back->clicked().connect([this] { pattern_back(); });
		auto* const add = ui::add_button(step_actions, "Add " + count_of(plan.to_add.size(), "meeting", "meetings"),
		                                 ui::button_kind::primary, "attendance-pattern-add");
		add->clicked().connect([this] { pattern_add(); });
	}

	void schedule_page::capture_pattern()
	{
		if(m_pending.has_value() || m_pattern_fields.start.control == nullptr)
		{
			// Step 2's fields are read-only: the draft already holds them.
			return;
		}
		m_pattern.days.clear();
		for(const auto& [day, box]: m_pattern_fields.days)
		{
			if(box->isChecked())
			{
				m_pattern.days.insert(day);
			}
		}
		m_pattern.start = text_of(m_pattern_fields.start);
		m_pattern.end   = text_of(m_pattern_fields.end);
		m_pattern.first = text_of(m_pattern_fields.first);
		m_pattern.last  = text_of(m_pattern_fields.last);
	}

	void schedule_page::fill_pattern_for_test(weekday_set days, std::string start, std::string end,
	                                          std::string first, std::string last)
	{
		for(const auto& [day, box]: m_pattern_fields.days)
		{
			box->setChecked(days.contains(day));
		}
		m_pattern_fields.start.control->setValueText(Wt::WString::fromUTF8(start));
		m_pattern_fields.end.control->setValueText(Wt::WString::fromUTF8(end));
		m_pattern_fields.first.control->setValueText(Wt::WString::fromUTF8(first));
		m_pattern_fields.last.control->setValueText(Wt::WString::fromUTF8(last));
	}

	void schedule_page::open_pattern()
	{
		if(!may_write(nullptr))
		{
			return;
		}
		if(!m_db.find(m_id).has_value())
		{
			schedule_gone(nullptr);
			return;
		}
		m_pattern = pattern_draft{};
		m_pending.reset();
		m_dialog->set_title(std::string{pattern_title});
		redraw_form(&schedule_page::draw_pattern_form);
		m_dialog->open();
		m_pattern_fields.days.front().second->setFocus();
	}

	void schedule_page::pattern_next()
	{
		auto* const dialog = in_popup() ? m_dialog : nullptr;
		if(!may_write(dialog))
		{
			return;
		}
		capture_pattern();
		auto& f = m_pattern_fields;
		f.days_error->setText("");
		for(const auto* const field: {&f.start, &f.end, &f.first, &f.last})
		{
			clear_field_error(*field);
		}

		const auto    start = minutes_from(m_pattern.start);
		const auto    end   = minutes_from(m_pattern.end);
		const auto    first = parse_iso_day(m_pattern.first);
		const auto    last  = parse_iso_day(m_pattern.last);
		first_refusal refused;
		if(!start)
		{
			refused.on(f.start, std::string{enter_a_time});
		}
		if(!end)
		{
			refused.on(f.end, std::string{enter_a_time});
		}
		if(!first)
		{
			refused.on(f.first, schedule_refusal(schedule_error::bad_date));
		}
		if(!last)
		{
			refused.on(f.last, schedule_refusal(schedule_error::bad_date));
		}
		if(!refused.sentence.empty())
		{
			report_form(refused.sentence);
			return;
		}

		const pattern p{.days = m_pattern.days, .start = *start, .end = *end, .first = *first, .last = *last};
		// The team's zone, as Add plans it under the lock, so the count is
		// what Add adds.
		const auto existing = m_db.meetings_of(m_id);
		const auto zone     = team_zone().value_or(nullptr);
		const auto plan     = plan_pattern(p, existing, zone);
		if(!plan)
		{
			const auto why = pattern_refusal(plan.error(), p, existing, zone);
			switch(plan.error())
			{
			case schedule_error::no_days:
				f.days_error->setText(Wt::WString::fromUTF8(why));
				break;
			case schedule_error::bad_times:
				set_field_error(f.end, why);
				break;
			case schedule_error::dates_reversed:
			case schedule_error::pattern_too_long:
				set_field_error(f.last, why);
				break;
			default:
				break;
			}
			report_form(why);
			return;
		}
		m_pending = p;
		m_plan    = *plan;
		redraw_form(&schedule_page::draw_pattern_form);
		if(schedules_scripted())
		{
			ui::focus_in_place({"attendance-pattern-add"});
		}
		else if(auto* const add = findById("attendance-pattern-add"))
		{
			add->setAttributeValue("autofocus", "autofocus");
		}
	}

	void schedule_page::pattern_back()
	{
		auto* const dialog = in_popup() ? m_dialog : nullptr;
		if(!may_write(dialog))
		{
			return;
		}
		m_pending.reset();
		redraw_form(&schedule_page::draw_pattern_form);
		if(schedules_scripted())
		{
			ui::focus_in_place({"attendance-pattern-next"});
		}
		else if(auto* const next = findById("attendance-pattern-next"))
		{
			next->setAttributeValue("autofocus", "autofocus");
		}
	}

	void schedule_page::pattern_add()
	{
		auto* const dialog = in_popup() ? m_dialog : nullptr;
		if(!may_write(dialog))
		{
			return;
		}
		if(!m_pending.has_value())
		{
			return;
		}
		const auto added = m_db.add_pattern(m_id, *m_pending);
		if(!added)
		{
			if(added.error() == schedule_error::not_found)
			{
				schedule_gone(dialog);
				return;
			}
			// Planned again under the lock and refused (another tab filled
			// it, or took it past the limit): back to the first step.
			const auto why =
			  pattern_refusal(added.error(), *m_pending, m_db.meetings_of(m_id), team_zone().value_or(nullptr));
			m_pending.reset();
			redraw_form(&schedule_page::draw_pattern_form);
			report_form(why);
			return;
		}
		const auto text = pattern_added_text(*added);
		m_pending.reset();
		if(!in_popup())
		{
			go_to(schedule_dates_path(m_id), text, "attendance-pattern-open", nullptr);
			return;
		}
		rebuild();
		if(m_pattern_open != nullptr)
		{
			m_dialog->return_focus_to(*m_pattern_open);
		}
		m_dialog->close();
		announce(text);
	}

	void schedule_page::draw_meeting_form(Wt::WContainerWidget* holder)
	{
		auto& f = m_meeting_fields;
		f.date  = add_typed_field(holder, "attendance-meeting-date", "Date", "date", m_meeting.date);
		f.start = add_typed_field(holder, "attendance-meeting-start", "Starts at", "time", m_meeting.start);
		f.end   = add_typed_field(holder, "attendance-meeting-end", "Ends at", "time", m_meeting.end);
		auto* const actions = ui::add_form_actions(holder);
		add_cancel(actions, in_popup(), schedule_dates_path(m_id));
		auto* const save =
		  m_meeting.meeting_id == 0
		    ? ui::add_button(actions, "Add meeting", ui::button_kind::primary, "attendance-meeting-add")
		    : ui::add_button(actions, "Save", ui::button_kind::primary, "attendance-meeting-save");
		if(m_meeting.meeting_id != 0)
		{
			// A meeting's edit: Save while something differs from the
			// meeting as it was opened. Add meeting has nothing to compare.
			ui::track_dirty(holder, std::string{meeting_form_id});
			ui::follow_dirty(save, std::string{meeting_form_id}, "Save", "attendance-meeting-date");
		}
		save->clicked().connect([this] { save_meeting(); });
	}

	void schedule_page::capture_meeting()
	{
		if(m_meeting_fields.date.control == nullptr)
		{
			return;
		}
		m_meeting.date  = text_of(m_meeting_fields.date);
		m_meeting.start = text_of(m_meeting_fields.start);
		m_meeting.end   = text_of(m_meeting_fields.end);
	}

	void schedule_page::fill_meeting_for_test(std::string date, std::string start, std::string end)
	{
		m_meeting_fields.date.control->setValueText(Wt::WString::fromUTF8(date));
		m_meeting_fields.start.control->setValueText(Wt::WString::fromUTF8(start));
		m_meeting_fields.end.control->setValueText(Wt::WString::fromUTF8(end));
	}

	void schedule_page::open_meeting(long long mid)
	{
		if(!may_write(nullptr))
		{
			return;
		}
		if(!m_db.find(m_id).has_value())
		{
			schedule_gone(nullptr);
			return;
		}
		m_meeting = meeting_draft{};
		if(mid != 0)
		{
			const auto meetings = m_db.meetings_of(m_id);
			const auto found    = std::ranges::find(meetings, mid, &meeting::id);
			if(found == meetings.end())
			{
				meeting_gone(nullptr);
				return;
			}
			m_meeting = meeting_draft{
			  .meeting_id = mid, .date = iso_day(found->day), .start = hh_mm(found->start), .end = hh_mm(found->end)};
		}
		m_dialog->set_title(std::string{mid == 0 ? meeting_new_title : meeting_edit_title});
		draw_meeting_form(refill_popup());
		m_dialog->open();
		m_meeting_fields.date.control->setFocus();
	}

	void schedule_page::save_meeting()
	{
		auto* const dialog = in_popup() ? m_dialog : nullptr;
		if(!may_write(dialog))
		{
			return;
		}
		capture_meeting();
		auto& f = m_meeting_fields;
		for(const auto* const field: {&f.date, &f.start, &f.end})
		{
			clear_field_error(*field);
		}
		const auto    day   = parse_iso_day(m_meeting.date);
		const auto    start = minutes_from(m_meeting.start);
		const auto    end   = minutes_from(m_meeting.end);
		first_refusal refused;
		if(!day)
		{
			refused.on(f.date, schedule_refusal(schedule_error::bad_date));
		}
		if(!start)
		{
			refused.on(f.start, std::string{enter_a_time});
		}
		if(!end)
		{
			refused.on(f.end, std::string{enter_a_time});
		}
		if(!refused.sentence.empty())
		{
			report_form(refused.sentence);
			return;
		}
		const meeting m{.id = m_meeting.meeting_id, .day = *day, .start = *start, .end = *end};
		if(meeting_refusal(m).has_value())
		{
			refused.on(f.end, schedule_refusal(schedule_error::bad_times));
			report_form(refused.sentence);
			return;
		}
		const auto existing = m_db.meetings_of(m_id);
		if(m.id != 0 && std::ranges::find(existing, m.id, &meeting::id) == existing.end())
		{
			meeting_gone(dialog);
			return;
		}
		if(const auto other = first_overlap(m, existing, m.id))
		{
			refused.on(f.start, overlap_sentence(*other, m_deps.formats));
			report_form(refused.sentence);
			return;
		}

		const auto written =
		  m.id == 0 ? m_db.add_meeting(m_id, m).transform([](long long) {}) : m_db.update_meeting(m_id, m);
		if(!written)
		{
			switch(written.error())
			{
			case schedule_error::not_found:
				schedule_gone(dialog);
				return;
			case schedule_error::meeting_gone:
				meeting_gone(dialog);
				return;
			case schedule_error::overlaps:
			{
				// Another tab's meeting, added since the read above.
				const auto other = first_overlap(m, m_db.meetings_of(m_id), m.id);
				refused.on(f.start,
				           other ? overlap_sentence(*other, m_deps.formats) : schedule_refusal(schedule_error::overlaps));
				break;
			}
			case schedule_error::bad_times:
				refused.on(f.end, schedule_refusal(schedule_error::bad_times));
				break;
			default:
				refused.sentence = schedule_refusal(written.error());
				break;
			}
			report_form(refused.sentence);
			return;
		}

		const auto text     = m.id == 0 ? std::string{"Added the meeting."} : std::string{"Saved."};
		const auto focus_id = m.id == 0 ? std::string{"attendance-meeting-new-open"}
		                                : "attendance-meeting-" + std::to_string(m.id) + "-edit";
		if(!in_popup())
		{
			go_to(schedule_dates_path(m_id), text, focus_id, nullptr);
			return;
		}
		rebuild();
		if(auto* const target = findById(focus_id))
		{
			m_dialog->return_focus_to(*target);
		}
		m_dialog->close();
		announce(text);
	}

	ui::confirmation schedule_page::remove_question(const meeting& m)
	{
		return ui::confirmation{
		  .question    = "Remove the meeting on " + display::event_when(span_of(m), m_deps.formats, this_year()) + "?",
		  .explanation = "Every assigned student's figures are worked out again without it. Attendance entries are "
		                 "not touched.",
		  .safe_label  = "Cancel",
		  .action_label = "Remove meeting",
		  .action_kind  = ui::button_kind::destructive,
		  .id           = std::string{remove_id},
		  .must_type    = std::nullopt,
		  .on_confirm   = [this, id = m.id](const std::string&) { remove_confirmed(id); },
		  .on_cancel    = {},
		  .details      = {}};
	}

	void schedule_page::remove_pressed(long long mid)
	{
		if(!may_write(nullptr))
		{
			return;
		}
		const auto meetings = m_db.meetings_of(m_id);
		const auto found    = std::ranges::find(meetings, mid, &meeting::id);
		if(found == meetings.end())
		{
			if(!m_db.find(m_id).has_value())
			{
				schedule_gone(nullptr);
			}
			else
			{
				meeting_gone(nullptr);
			}
			return;
		}
		auto* const opener = findById("attendance-meeting-" + std::to_string(mid) + "-remove");
		if(!schedules_scripted() || opener == nullptr)
		{
			m_asking_remove = mid;
			rebuild();
			return;
		}
		m_confirm->ask(remove_question(*found), *opener);
	}

	void schedule_page::remove_confirmed(long long mid)
	{
		m_asking_remove = 0;
		// Where the focus goes once the row has gone: the month's next row's
		// Edit, else the section's heading; the summary when a refusal shows.
		const auto focus_on = [this](const std::string& id) { focus_after_question(id, meetings_heading); };
		if(!may_write(nullptr))
		{
			focus_on({});
			return;
		}
		const auto  meetings = m_db.meetings_of(m_id);
		std::string next;
		if(const auto at = std::ranges::find(meetings, mid, &meeting::id); at != meetings.end())
		{
			const auto following = std::next(at);
			if(following != meetings.end() && following->day.year() == at->day.year() &&
			   following->day.month() == at->day.month())
			{
				next = "attendance-meeting-" + std::to_string(following->id) + "-edit";
			}
		}
		const auto removed = m_db.remove_meeting(m_id, mid);
		if(!removed)
		{
			if(removed.error() == schedule_error::not_found)
			{
				schedule_gone(nullptr);
			}
			else
			{
				rebuild();
				report(schedule_refusal(removed.error()));
			}
			focus_on({});
			return;
		}
		rebuild();
		announce("Removed the meeting.");
		focus_on(next);
	}

	void schedule_page::focus_after_question(const std::string& id, std::string_view fallback)
	{
		auto* target = id.empty() ? nullptr : findById(id);
		if(target == nullptr)
		{
			target = findById(std::string{fallback});
		}
		if(schedules_scripted())
		{
			m_confirm->focus_after(status(), target);
		}
		else if(target != nullptr)
		{
			target->setAttributeValue("autofocus", "autofocus");
		}
	}

	void schedule_page::meeting_gone(ui::modal_dialog* dialog)
	{
		close_toward_summary(dialog);
		rebuild();
		report(schedule_refusal(schedule_error::meeting_gone));
	}

	// ---- Students ----------------------------------------------------------

	namespace
	{
		struct named_assignment
		{
			long long      user_id{0};
			std::string    name;
			year_month_day from{};
		};

		struct named_student
		{
			long long   user_id{0};
			std::string name;
		};
	} // namespace

	void schedule_page::draw_students(Wt::WContainerWidget* host, const schedule_entry& s)
	{
		m_assign_open       = nullptr;
		auto* const section = host->addNew<Wt::WContainerWidget>();
		section->setHtmlTagName("section");
		section->setId("attendance-students");
		section->setAttributeValue("aria-labelledby", std::string{students_heading});
		auto* const heading = add_heading(section, "h3", "Students");
		heading->setId(std::string{students_heading});
		// A focus target once the last student is removed.
		heading->setAttributeValue("tabindex", "-1");

		if(m_controls)
		{
			auto* const slot = section->addNew<ui::scripted_slot>(
			  [this](Wt::WContainerWidget* holder) {
				  auto* const open =
				    ui::add_button(holder, "Assign students…", ui::button_kind::secondary, "attendance-assign-open");
				  open->clicked().connect([this] { open_assign(); });
				  m_assign_open = open;
			  },
			  [this](Wt::WContainerWidget* holder) {
				  auto* const link = holder->addNew<Wt::WAnchor>(ui::page_link(assign_path(m_id)));
				  link->setId("attendance-assign-open");
				  ui::set_plain_text(link, "Assign students…");
				  ui::style_as_button(link, ui::button_kind::secondary);
				  m_assign_open = link;
			  });
			slot->setStyleClass("attendance-students-actions");
		}

		std::vector<named_assignment> rows;
		for(const auto& a: m_db.assignments_of(m_id))
		{
			rows.push_back({.user_id = a.user_id, .name = person_name(m_deps.users, a.user_id), .from = a.from});
		}
		if(rows.empty())
		{
			add_paragraph(section, "No students are assigned yet.")->setId("attendance-students-empty");
			return;
		}
		sort_by_name(rows);
		auto* const body =
		  ui::add_scrolling_table(section, "Students measured against " + s.name, {"Student", "From", "Actions"},
		                          "admin-table attendance-students-table");
		const named_assignment* asking = nullptr;
		for(const auto& row: rows)
		{
			auto* const tr = add_row(body);
			tr->setId(assigned_id(row.user_id));
			ui::add_row_header(tr, row.name);
			add_cell(tr, display::short_date(row.from, m_deps.formats, true));
			auto* const actions = ui::add_data_cell(tr, "attendance-assigned-actions");
			if(!m_controls)
			{
				continue;
			}
			const auto  about  = "the from date for " + row.name;
			auto* const change = actions->addNew<ui::scripted_slot>(
			  [this, about, uid = row.user_id](Wt::WContainerWidget* holder) {
				  auto* const button = ui::add_button(holder, "Change…", ui::button_kind::secondary,
				                                      assigned_id(uid, "-change"), ui::button_size::small);
				  ui::set_button_label(button, "Change…", about);
				  button->clicked().connect([this, uid] { open_change(uid); });
			  },
			  [this, about, uid = row.user_id](Wt::WContainerWidget* holder) {
				  auto* const link = holder->addNew<Wt::WAnchor>(ui::page_link(assigned_path(m_id, uid)));
				  link->setId(assigned_id(uid, "-change"));
				  ui::set_link_label(link, "Change…", about);
				  ui::style_as_button(link, ui::button_kind::secondary, ui::button_size::small);
			  });
			change->setInline(true);
			auto* const remove = ui::add_button(actions, "Remove", ui::button_kind::destructive,
			                                    assigned_id(row.user_id, "-remove"), ui::button_size::small);
			ui::set_button_label(remove, "Remove", row.name);
			remove->clicked().connect([this, uid = row.user_id] { unassign_pressed(uid); });
			if(row.user_id == m_asking_unassign)
			{
				asking = &row;
			}
		}
		if(asking != nullptr)
		{
			auto question      = unassign_question(asking->user_id, asking->name, s.name);
			question.on_cancel = [this, uid = asking->user_id] {
				m_asking_unassign = 0;
				rebuild();
				if(auto* const remove = findById(assigned_id(uid, "-remove")))
				{
					remove->setAttributeValue("autofocus", "autofocus");
				}
			};
			ui::add_inline_confirmation(section, std::move(question), ui::inline_focus::safe);
		}
	}

	void schedule_page::draw_assign_form(Wt::WContainerWidget* holder)
	{
		auto& f = m_assign_fields;
		f       = assign_fields{};

		// Every Student not yet assigned, by name.
		const auto                 assigned = m_db.assignments_of(m_id);
		std::vector<named_student> candidates;
		// list_users answers only a manage_users holder (empty otherwise),
		// which every view_attendance role is today: were the two ever split,
		// this list would say "Every student is already assigned." to a coach
		// who may assign but not list accounts.
		for(const auto& user: m_deps.users.list_users(auth::actor::user(m_deps.viewer)))
		{
			if(user.user_role == auth::role::student &&
			   std::ranges::find(assigned, user.id, &assignment::user_id) == assigned.end())
			{
				candidates.push_back(
				  {.user_id = user.id, .name = auth::name_or_username(user.display_name, user.username)});
			}
		}
		sort_by_name(candidates);

		if(candidates.empty())
		{
			add_paragraph(holder, "Every student is already assigned.")->setId("attendance-assign-none");
			auto* const actions = ui::add_form_actions(holder);
			if(in_popup())
			{
				auto* const close =
				  ui::add_button(actions, "Close", ui::button_kind::secondary, "attendance-assign-close");
				close->setAttributeValue("type", "button");
				close->setAttributeValue("data-dialog-action", "request-close");
				return;
			}
			auto* const close = actions->addNew<Wt::WAnchor>(ui::page_link(schedule_path(m_id)));
			close->setId("attendance-assign-close");
			ui::set_plain_text(close, "Close");
			ui::style_as_button(close, ui::button_kind::secondary);
			return;
		}

		auto* const list = holder->addNew<Wt::WContainerWidget>();
		f.list           = list;
		list->setHtmlTagName("fieldset");
		list->setId("attendance-assign-list");
		list->setStyleClass("field attendance-assign-list");
		list->setAttributeValue("aria-describedby", "attendance-assign-list-error");
		ui::add_tagged(list, "legend", "Students not yet assigned");
		for(const auto& student: candidates)
		{
			auto* const box = ui::add_switch(list, "attendance-assign-student-" + std::to_string(student.user_id),
			                                 student.name, std::ranges::contains(m_assign.ticked, student.user_id));
			f.students.emplace_back(student.user_id, box);
		}
		f.list_error = list->addNew<Wt::WText>();
		f.list_error->setTextFormat(Wt::TextFormat::Plain);
		f.list_error->setId("attendance-assign-list-error");
		f.list_error->setInline(false);
		f.list_error->setStyleClass("field-error");

		f.from = add_typed_field(holder, "attendance-assign-from", "Measured from", "date", m_assign.from);
		f.from.control->setAttributeValue("aria-describedby",
		                                  "attendance-assign-from-hint attendance-assign-from-error");
		// The hint between the label and the field, as add_name_field's is.
		if(auto* const group = dynamic_cast<Wt::WContainerWidget*>(f.from.control->parent()))
		{
			auto* const hint =
			  add_paragraph(group, "Only meetings on or after this date count for the students ticked.", "field-help");
			hint->setId("attendance-assign-from-hint");
			auto owned = group->removeWidget(hint);
			group->insertWidget(group->indexOf(f.from.control), std::move(owned));
		}

		auto* const actions = ui::add_form_actions(holder);
		add_cancel(actions, in_popup(), schedule_path(m_id));
		auto* const save = ui::add_button(actions, "Assign", ui::button_kind::primary, "attendance-assign-save");
		save->clicked().connect([this] { assign_pressed(); });
	}

	void schedule_page::tick_student_for_test(long long uid, bool on)
	{
		for(const auto& [id, box]: m_assign_fields.students)
		{
			if(id == uid)
			{
				box->setChecked(on);
			}
		}
	}

	void schedule_page::set_from_for_test(const std::string& iso)
	{
		if(m_assign_fields.from.control != nullptr)
		{
			m_assign_fields.from.control->setValueText(Wt::WString::fromUTF8(iso));
		}
	}

	void schedule_page::open_assign()
	{
		if(!may_write(nullptr))
		{
			return;
		}
		if(!m_db.find(m_id).has_value())
		{
			schedule_gone(nullptr);
			return;
		}
		m_assign = assign_draft{.ticked = {}, .from = iso_day(today())};
		m_dialog->set_title(std::string{assign_title});
		draw_assign_form(refill_popup());
		m_dialog->open();
		if(!m_assign_fields.students.empty())
		{
			m_assign_fields.students.front().second->setFocus();
		}
		else if(auto* const close = dynamic_cast<Wt::WPushButton*>(findById("attendance-assign-close")))
		{
			close->setFocus();
		}
	}

	void schedule_page::assign_pressed()
	{
		auto* const dialog = in_popup() ? m_dialog : nullptr;
		if(!may_write(dialog))
		{
			return;
		}
		auto& f = m_assign_fields;
		if(f.from.control == nullptr)
		{
			// Every student was already assigned: there is nothing to press.
			return;
		}
		m_assign.ticked.clear();
		for(const auto& [uid, box]: f.students)
		{
			if(box->isChecked())
			{
				m_assign.ticked.push_back(uid);
			}
		}
		m_assign.from = text_of(f.from);
		f.list_error->setText("");
		f.list->setAttributeValue("aria-invalid", "");
		clear_field_error(f.from);

		first_refusal refused;
		if(m_assign.ticked.empty())
		{
			refused.sentence = "Choose at least one student.";
			f.list_error->setText(Wt::WString::fromUTF8(refused.sentence));
			// As set_field_error marks a field: the words, and the list itself.
			f.list->setAttributeValue("aria-invalid", "true");
		}
		const auto from = parse_iso_day(m_assign.from);
		if(!from)
		{
			refused.on(f.from, schedule_refusal(schedule_error::bad_date));
		}
		if(!refused.sentence.empty())
		{
			report_form(refused.sentence);
			return;
		}

		const auto done = m_db.assign(m_id, m_assign.ticked, *from);
		if(!done)
		{
			switch(done.error().error)
			{
			case schedule_error::not_found:
				schedule_gone(dialog);
				return;
			case schedule_error::not_a_student:
			{
				// All or nothing: drawn again without them, the others still
				// ticked.
				const auto uid = done.error().user_id;
				std::erase(m_assign.ticked, uid);
				redraw_form(&schedule_page::draw_assign_form);
				report_form(person_name(m_deps.users, uid) + " is no longer a student. Nothing was assigned.");
				return;
			}
			default:
				report_form(schedule_refusal(done.error().error));
				return;
			}
		}
		// None newly assigned: every one ticked was assigned meanwhile (in
		// another tab), their from date kept.
		const auto text =
		  *done > 0 ? "Assigned " + count_of(static_cast<std::size_t>(*done), "student", "students") + "."
		  : m_assign.ticked.size() == 1 ? person_name(m_deps.users, m_assign.ticked.front()) + " was already assigned."
		                                : std::string{"They were already assigned."};
		if(!in_popup())
		{
			go_to(schedule_path(m_id), text, "attendance-assign-open", nullptr);
			return;
		}
		rebuild();
		if(m_assign_open != nullptr)
		{
			m_dialog->return_focus_to(*m_assign_open);
		}
		m_dialog->close();
		announce(text);
	}

	void schedule_page::draw_change_form(Wt::WContainerWidget* holder)
	{
		m_change_from = add_typed_field(holder, "attendance-assigned-from", "Measured from", "date", m_change.from);
		auto* const actions = ui::add_form_actions(holder);
		add_cancel(actions, in_popup(), schedule_path(m_id));
		auto* const save = ui::add_button(actions, "Save", ui::button_kind::primary, "attendance-assigned-save");
		ui::track_dirty(holder, std::string{change_form_id});
		ui::follow_dirty(save, std::string{change_form_id}, "Save", "attendance-assigned-from");
		save->clicked().connect([this] { save_change(); });
	}

	void schedule_page::open_change(long long uid)
	{
		if(!may_write(nullptr))
		{
			return;
		}
		if(!m_db.find(m_id).has_value())
		{
			schedule_gone(nullptr);
			return;
		}
		const auto assigned = m_db.assignments_of(m_id);
		const auto found    = std::ranges::find(assigned, uid, &assignment::user_id);
		if(found == assigned.end())
		{
			assignment_gone(nullptr);
			return;
		}
		m_change = change_draft{.user_id = uid, .name = person_name(m_deps.users, uid), .from = iso_day(found->from)};
		m_dialog->set_title(change_title(m_change.name));
		draw_change_form(refill_popup());
		m_dialog->open();
		m_change_from.control->setFocus();
	}

	void schedule_page::save_change()
	{
		auto* const dialog = in_popup() ? m_dialog : nullptr;
		if(!may_write(dialog))
		{
			return;
		}
		if(m_change_from.control == nullptr)
		{
			return;
		}
		m_change.from = text_of(m_change_from);
		clear_field_error(m_change_from);
		const auto from = parse_iso_day(m_change.from);
		if(!from)
		{
			const auto why = schedule_refusal(schedule_error::bad_date);
			set_field_error(m_change_from, why);
			report_form(why);
			return;
		}
		const auto changed = m_db.change_from(m_id, m_change.user_id, *from);
		if(!changed)
		{
			switch(changed.error())
			{
			case schedule_error::not_found:
				schedule_gone(dialog);
				return;
			case schedule_error::not_assigned:
				assignment_gone(dialog);
				return;
			default:
				report_form(schedule_refusal(changed.error()));
				return;
			}
		}
		const auto focus_id = assigned_id(m_change.user_id, "-change");
		if(!in_popup())
		{
			go_to(schedule_path(m_id), "Saved.", focus_id, nullptr);
			return;
		}
		rebuild();
		if(auto* const target = findById(focus_id))
		{
			m_dialog->return_focus_to(*target);
		}
		m_dialog->close();
		announce("Saved.");
	}

	ui::confirmation schedule_page::unassign_question(long long uid, const std::string& name,
	                                                  const std::string& schedule)
	{
		return ui::confirmation{
		  .question     = "Remove " + name + " from " + schedule + "?",
		  .explanation  = "They are no longer measured against this schedule. Their attendance entries are not "
		                  "touched.",
		  .safe_label   = "Cancel",
		  .action_label = "Remove",
		  .action_kind  = ui::button_kind::destructive,
		  .id           = std::string{unassign_id},
		  .must_type    = std::nullopt,
		  .on_confirm   = [this, uid](const std::string&) { unassign_confirmed(uid); },
		  .on_cancel    = {},
		  .details      = {}};
	}

	void schedule_page::unassign_pressed(long long uid)
	{
		if(!may_write(nullptr))
		{
			return;
		}
		const auto s = m_db.find(m_id);
		if(!s.has_value())
		{
			schedule_gone(nullptr);
			return;
		}
		const auto assigned = m_db.assignments_of(m_id);
		if(std::ranges::find(assigned, uid, &assignment::user_id) == assigned.end())
		{
			assignment_gone(nullptr);
			return;
		}
		auto* const opener = findById(assigned_id(uid, "-remove"));
		if(!schedules_scripted() || opener == nullptr)
		{
			m_asking_unassign = uid;
			rebuild();
			return;
		}
		m_confirm->ask(unassign_question(uid, person_name(m_deps.users, uid), s->name), *opener);
	}

	void schedule_page::unassign_confirmed(long long uid)
	{
		m_asking_unassign = 0;
		// Where the focus goes once the row has gone: the next row's
		// Change…, else the section's heading; the summary when a refusal
		// shows.
		const auto focus_on = [this](const std::string& id) { focus_after_question(id, students_heading); };
		if(!may_write(nullptr))
		{
			focus_on({});
			return;
		}
		const auto name     = person_name(m_deps.users, uid);
		const auto schedule = m_db.find(m_id).transform([](const schedule_entry& s) { return s.name; });
		std::vector<named_assignment> rows;
		for(const auto& a: m_db.assignments_of(m_id))
		{
			rows.push_back({.user_id = a.user_id, .name = person_name(m_deps.users, a.user_id), .from = a.from});
		}
		sort_by_name(rows);
		std::string next;
		if(const auto at = std::ranges::find(rows, uid, &named_assignment::user_id); at != rows.end())
		{
			if(const auto following = std::next(at); following != rows.end())
			{
				next = assigned_id(following->user_id, "-change");
			}
		}
		const auto removed = m_db.unassign(m_id, uid);
		if(!removed)
		{
			if(removed.error() == schedule_error::not_found)
			{
				schedule_gone(nullptr);
			}
			else
			{
				rebuild();
				report(schedule_refusal(removed.error()));
			}
			focus_on({});
			return;
		}
		rebuild();
		announce("Removed " + name + " from " + schedule.value_or(m_name) + ".");
		focus_on(next);
	}

	void schedule_page::assignment_gone(ui::modal_dialog* dialog)
	{
		close_toward_summary(dialog);
		rebuild();
		report(schedule_refusal(schedule_error::not_assigned));
	}
} // namespace attendance
