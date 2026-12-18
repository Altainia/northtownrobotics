#include "attendance/schedule_page.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <optional>
#include <utility>

#include "attendance/lettering.hpp"
#include "display/date_format.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/form_actions.hpp"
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

		constexpr std::string_view edit_title = "Edit name and threshold";
		constexpr std::string_view delete_id  = "attendance-schedule-delete";

		std::string percent_or(const std::optional<int>& value, std::string_view none)
		{
			return value.has_value() ? std::to_string(*value) + "%" : std::string{none};
		}

		Wt::WAnchor* add_back_link(Wt::WContainerWidget* parent)
		{
			auto* const back = parent->addNew<Wt::WAnchor>(ui::page_link(std::string{schedules_root}));
			back->setId("attendance-schedule-back");
			ui::set_plain_text(back, "All schedules");
			return back;
		}
	} // namespace

	schedule_page::schedule_page(schedules_deps deps, const render_context& ctx, long long id, mode m):
	  schedules_screen_base{std::move(deps), "attendance-schedule"}, m_id{id}, m_mode{m}
	{
		// Built once with the screen, whether or not this page runs scripts
		// yet (a page load upgrades to Ajax after its first response): a
		// <dialog> is not a tag Wt can create in an Ajax update.
		m_dialog  = body()->addNew<ui::modal_dialog>("attendance-schedule-dialog", std::string{edit_title});
		m_confirm = body()->addNew<ui::confirm_popup>("attendance-schedule-confirm");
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
		if(m_mode == mode::page)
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
		if(m_controls)
		{
			draw_actions(host, *s);
		}
		draw_at_risk(host, *s);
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
			ui::confirmation question{.question = "Delete " + s.name + "?",
			                          .explanation =
			                            "Its meetings and assignments are removed. Attendance entries are not touched.",
			                          .safe_label   = "Cancel",
			                          .action_label = "Delete schedule",
			                          .action_kind  = ui::button_kind::destructive,
			                          .id           = std::string{delete_id},
			                          .must_type    = std::nullopt,
			                          .on_confirm   = [this](const std::string&) { delete_confirmed(); },
			                          .on_cancel =
			                            [this] {
				                            m_asking_delete = false;
				                            rebuild();
				                            if(m_delete_open != nullptr)
				                            {
					                            m_delete_open->setAttributeValue("autofocus", "autofocus");
				                            }
			                            },
			                          .details = {}};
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
		auto* const save    = ui::add_button(actions, "Save", ui::button_kind::primary, "attendance-schedule-save");
		const auto  pressed = [this] { save_pressed(); };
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
		add_heading(section, "h3", "At risk")->setId("attendance-at-risk-heading");

		auto rows = risk_rows_for(m_db, m_deps.store, m_deps.users, s, now_from(m_deps.now), *team_zone());
		if(rows.empty())
		{
			add_paragraph(section, "No students are assigned yet.")->setId("attendance-at-risk-empty");
			return;
		}
		sort_worst_first(rows, s.threshold);
		auto* const body =
		  ui::add_scrolling_table(section, "Every assigned student, the furthest behind first",
		                          {"Student", "So far", "Best possible", "Needs of what's left", "Standing"},
		                          "admin-table attendance-at-risk-table");
		for(const auto& row: rows)
		{
			auto* const tr = add_row(body);
			tr->setId("attendance-at-risk-" + std::to_string(row.user_id));
			auto* const name = tr->addNew<Wt::WContainerWidget>();
			name->setHtmlTagName("th");
			name->setAttributeValue("scope", "row");
			auto* const link = name->addNew<Wt::WAnchor>(ui::page_link(record_path(row.user_id)));
			ui::set_plain_text(link, row.name);
			add_cell(tr, percent_or(so_far_percent(row.f), "No meetings yet"));
			add_cell(tr, percent_or(best_possible_percent(row.f), "—"));
			add_cell(tr, needs_text(row.f, s.threshold));
			auto* const standing_cell = ui::add_data_cell(tr);
			auto* const pill          = standing_cell->addNew<Wt::WText>();
			ui::set_plain_text(pill, standing_text(row.s, row.f, s.threshold));
			pill->setInline(true);
			pill->setStyleClass("lettering-standing lettering-standing-" + std::string{standing_slug(row.s)});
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
		auto* const content = m_dialog->content();
		content->clear();
		// A fresh div each time: the popup is refilled, never rebuilt.
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		m_dialog_status.attach(holder, "attendance-schedule-dialog-summary", false);
		m_fields            = add_schedule_form(holder, s->name, s->threshold);
		auto* const actions = ui::add_form_actions(holder);
		auto* const cancel =
		  ui::add_button(actions, "Cancel", ui::button_kind::secondary, "attendance-schedule-cancel");
		cancel->setAttributeValue("type", "button");
		cancel->setAttributeValue("data-dialog-action", "request-close");
		auto* const save    = ui::add_button(actions, "Save", ui::button_kind::primary, "attendance-schedule-save");
		const auto  pressed = [this] { save_pressed(); };
		save->clicked().connect(pressed);
		m_fields.name->enterPressed().connect(pressed);
		m_fields.threshold->enterPressed().connect(pressed);
		m_dialog->open();
		m_fields.name->setFocus();
	}

	void schedule_page::save_pressed()
	{
		auto* const dialog = m_mode == mode::page ? m_dialog : nullptr;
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
		m_confirm->ask(
		  ui::confirmation{.question = "Delete " + s->name + "?",
		                   .explanation =
		                     "Its meetings and assignments are removed. Attendance entries are not touched.",
		                   .safe_label   = "Cancel",
		                   .action_label = "Delete schedule",
		                   .action_kind  = ui::button_kind::destructive,
		                   .id           = std::string{delete_id},
		                   .must_type    = std::nullopt,
		                   .on_confirm   = [this](const std::string&) { delete_confirmed(); },
		                   .on_cancel    = {},
		                   .details      = {}},
		  *m_delete_open);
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
		if(!may_write(nullptr))
		{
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
				return;
			}
			m_asking_delete = false;
			rebuild();
			report(schedule_refusal(removed.error()));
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
} // namespace attendance
