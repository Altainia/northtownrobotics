#include "attendance/schedules_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>

#include <functional>
#include <optional>
#include <utility>

#include "attendance/attendance_db.hpp"
#include "auth/capability.hpp"
#include "display/date_format.hpp"
#include "widgets/button.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/form_field.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/status_region.hpp"
#include "widgets/ui_text.hpp"

namespace attendance
{
	schedule_form_fields add_schedule_form(Wt::WContainerWidget* parent, const std::string& name, int threshold)
	{
		schedule_form_fields out;

		auto name_edit = std::make_unique<Wt::WLineEdit>();
		name_edit->setAttributeValue("autocomplete", "off");
		out.name = name_edit.get();
		const auto name_field =
		  add_form_field(parent, "attendance-schedule-name", "Name", std::move(name_edit), false);
		out.name->setValueText(Wt::WString::fromUTF8(name));
		out.name_error = name_field.error;

		auto threshold_edit = std::make_unique<Wt::WLineEdit>();
		threshold_edit->setAttributeValue("inputmode", "numeric");
		threshold_edit->setAttributeValue("autocomplete", "off");
		out.threshold = threshold_edit.get();
		const auto threshold_field =
		  add_form_field(parent, "attendance-schedule-threshold", "Share of scheduled time needed to letter (%)",
		                 std::move(threshold_edit), false);
		out.threshold->setValueText(Wt::WString::fromUTF8(std::to_string(threshold)));
		out.threshold_error = threshold_field.error;
		return out;
	}

	std::string mark_schedule_refusal(const schedule_form_fields& fields, schedule_error e)
	{
		const form_field name{fields.name, fields.name_error};
		const form_field threshold{fields.threshold, fields.threshold_error};
		clear_field_error(name);
		clear_field_error(threshold);
		auto sentence = schedule_refusal(e);
		switch(e)
		{
		case schedule_error::blank_name:
		case schedule_error::name_too_long:
		case schedule_error::name_taken:
			set_field_error(name, sentence);
			break;
		case schedule_error::bad_threshold:
			set_field_error(threshold, sentence);
			break;
		default:
			break;
		}
		return sentence;
	}

	press_check check_schedules_press(const ui::actor_check& check)
	{
		const auto held = check();
		if(!held)
		{
			return {.what = press_check::verdict::signed_out, .sentence = {}};
		}
		if(!auth::can(*held, auth::capability::view_attendance))
		{
			return {.what = press_check::verdict::refused, .sentence = std::string{schedules_refused_sentence}};
		}
		if(!team_zone().has_value())
		{
			return {.what = press_check::verdict::refused, .sentence = std::string{schedules_no_zone_sentence}};
		}
		return {};
	}

	std::vector<risk_row> risk_rows_for(schedule_db& schedules, attendance_db& store, auth::user_db& users,
	                                    const schedule_entry& s, sys_seconds now, const time_zone* zone)
	{
		const auto            meetings = schedules.meetings_of(s.id);
		std::vector<risk_row> rows;
		for(const auto& a: schedules.assignments_of(s.id))
		{
			risk_row row{.user_id = a.user_id, .name = person_name(users, a.user_id), .f = {}, .s = {}};
			if(!meetings.empty())
			{
				// meetings_of is by day: the whole of the first meeting's day
				// to the end of the last's, so derive_day sees each day whole.
				const auto from    = day_bounds(meetings.front().day, zone).first;
				const auto to      = day_bounds(meetings.back().day, zone).second;
				const auto entries = store.entries_for(a.user_id, from, to);
				row.f              = figures_of(results_for(meetings, a.from, entries, now, zone));
			}
			row.s = standing_of(row.f, s.threshold);
			rows.push_back(std::move(row));
		}
		return rows;
	}

	namespace
	{
		using ui::add_cell;
		using ui::add_heading;
		using ui::add_paragraph;
		using ui::add_row;

		constexpr std::string_view schedule_heading_id = "attendance-schedule-heading";

		bool scripted()
		{
			return Wt::WApplication::instance()->environment().ajax();
		}

		// What every schedules screen keeps from the render_context, which is
		// a stack local that dies when the render returns.
		struct schedules_deps
		{
			attendance_db&                             store;
			auth::user_db&                             users;
			const display::date_format&                formats;
			now_fn                                     now;
			ui::actor_check                            check;
			std::function<void(admin::carried_notice)> carry_notice;
		};

		schedules_deps deps_of(const render_context& ctx, now_fn now)
		{
			return schedules_deps{.store        = *ctx.attendance,
			                      .users        = ctx.users,
			                      .formats      = ctx.formats,
			                      .now          = std::move(now),
			                      .check        = ui::make_actor_check(ctx),
			                      .carry_notice = ctx.carry_notice};
		}

		// What a page without JavaScript, or a popup that navigated, left for
		// this screen: said as a toast, and the focus put where it was
		// carried. Plain HTML has no script to move the focus, so a page load
		// reads autofocus.
		void say_carried(attendance_frame& frame, Wt::WContainerWidget& root, const render_context& ctx)
		{
			if(ctx.carried_notice.empty())
			{
				return;
			}
			frame.status().announce(ctx.carried_notice, ctx.carried_note);
			if(ctx.carried_focus.empty())
			{
				return;
			}
			auto* const target = root.findById(ctx.carried_focus);
			if(target == nullptr)
			{
				return;
			}
			if(dynamic_cast<Wt::WFormWidget*>(target) == nullptr && dynamic_cast<Wt::WAnchor*>(target) == nullptr)
			{
				target->setAttributeValue("tabindex", "-1");
			}
			if(scripted())
			{
				ui::focus_in_place({ctx.carried_focus});
				return;
			}
			target->setAttributeValue("autofocus", "autofocus");
		}

		// After a refusal of the whole press, the frame's summary says why.
		void close_toward_summary(ui::modal_dialog* dialog, attendance_frame& frame)
		{
			if(dialog == nullptr || !dialog->is_open())
			{
				return;
			}
			if(frame.status().summary() != nullptr)
			{
				dialog->return_focus_to(*frame.status().summary());
			}
			dialog->close();
		}

		// A schedules screen whose body is drawn again, into a new container
		// each time (a rebuild may hold buttons, which Wt draws reliably only
		// inside a container that is itself new), under the frame's status.
		class schedules_screen_base: public attendance_frame
		{
		public:
			schedules_screen_base(schedules_deps deps, const std::string& status_id):
			  attendance_frame{tab::schedules, std::nullopt, status_id},
			  m_deps{std::move(deps)},
			  m_db{m_deps.store, people_from(m_deps.users)}
			{
				m_outer = body()->addNew<Wt::WContainerWidget>();
			}

		protected:
			virtual void draw(Wt::WContainerWidget* host) = 0;

			void rebuild()
			{
				m_outer->clear();
				draw(m_outer->addNew<Wt::WContainerWidget>());
			}

			// The press's re-check. False when the press must stop: signed out
			// (nothing more may be touched), or refused, in which case the
			// popup (when open) is closed, the screen redrawn without its
			// controls and the summary says why.
			bool may_write(ui::modal_dialog* dialog)
			{
				const auto checked = check_schedules_press(m_deps.check);
				if(checked.what == press_check::verdict::signed_out)
				{
					return false;
				}
				if(checked.what == press_check::verdict::refused)
				{
					close_toward_summary(dialog, *this);
					m_controls = false;
					rebuild();
					report(checked.sentence);
					return false;
				}
				return true;
			}

			// Created: the schedule's page says so (carried across the
			// navigation, since a toast raised before a path change is
			// dropped with it) and focuses its heading.
			void go_to_created(long long id, ui::modal_dialog* dialog)
			{
				const auto made = m_db.find(id);
				if(m_deps.carry_notice)
				{
					m_deps.carry_notice({.text     = "Created “" + (made ? made->name : std::string{}) + "”.",
					                     .focus_id = std::string{schedule_heading_id},
					                     .note     = {}});
				}
				if(dialog != nullptr && dialog->is_open())
				{
					dialog->close();
				}
				// Emits internalPathChanged: the schedule's page is drawn in
				// place of this screen (without JavaScript, the post is
				// answered with a redirect to it).
				Wt::WApplication::instance()->setInternalPath(schedule_path(id), true);
			}

			schedules_deps m_deps;
			schedule_db    m_db;
			// False once a press found view_attendance or the zone gone: the
			// screen is drawn without anything that writes.
			bool                  m_controls{true};
			Wt::WContainerWidget* m_outer{nullptr};
		};

		// The form's actions: Cancel (a close request in the popup, a link
		// back to the list on the page), then Create schedule.
		Wt::WPushButton* add_create_actions(Wt::WContainerWidget* parent, bool popup)
		{
			auto* const actions = ui::add_form_actions(parent);
			if(popup)
			{
				auto* const cancel =
				  ui::add_button(actions, "Cancel", ui::button_kind::secondary, "attendance-schedule-cancel");
				cancel->setAttributeValue("type", "button");
				cancel->setAttributeValue("data-dialog-action", "request-close");
			}
			else
			{
				auto* const back = actions->addNew<Wt::WAnchor>(ui::page_link(std::string{schedules_root}));
				back->setId("attendance-schedule-cancel");
				ui::set_plain_text(back, "Cancel");
				ui::style_as_button(back, ui::button_kind::secondary);
			}
			auto* const create =
			  ui::add_button(actions, "Create schedule", ui::button_kind::primary, "attendance-schedule-create");
			return create;
		}

		// /attendance/schedules: every schedule, and "+ New schedule".
		class schedules_list_screen: public schedules_screen_base
		{
		public:
			schedules_list_screen(schedules_deps deps, const render_context& ctx):
			  schedules_screen_base{std::move(deps), "attendance-schedules"}
			{
				// Built once with the screen, whether or not this page runs
				// scripts yet (a page load upgrades to Ajax after its first
				// response): a <dialog> is not a tag Wt can create in an Ajax
				// update.
				m_dialog = body()->addNew<ui::modal_dialog>("attendance-schedule-dialog", "New schedule");
				rebuild();
				say_carried(*this, *this, ctx);
			}

		private:
			void draw(Wt::WContainerWidget* host) override
			{
				add_heading(host, "h2", "Schedules")->setId("attendance-schedules-heading");
				// The zone unset since the page was drawn (a press found it).
				const auto zone = team_zone();
				if(!zone.has_value())
				{
					add_no_zone(host);
					return;
				}
				if(m_controls)
				{
					auto* const slot = host->addNew<ui::scripted_slot>(
					  [this](Wt::WContainerWidget* slot) {
						  auto* const open =
						    ui::add_button(slot, "+ New schedule", ui::button_kind::primary, "attendance-schedule-new-open");
						  open->clicked().connect([this] { open_new(); });
					  },
					  [](Wt::WContainerWidget* slot) {
						  auto* const link = slot->addNew<Wt::WAnchor>(ui::page_link(std::string{new_schedule_path}));
						  link->setId("attendance-schedule-new-open");
						  ui::set_plain_text(link, "+ New schedule");
						  ui::style_as_button(link, ui::button_kind::primary);
					  });
					slot->setStyleClass("attendance-schedules-actions");
				}

				const auto all = m_db.schedules();
				if(all.empty())
				{
					add_paragraph(host, "There are no schedules yet. A schedule holds the meetings students are expected at "
					                    "and who is measured against them.")
					  ->setId("attendance-schedules-empty");
					return;
				}
				const auto now  = now_from(m_deps.now);
				auto*      rows = ui::add_scrolling_table(
          host, "Lettering schedules",
          {"Schedule", "First meeting", "Last meeting", "Students", "Close or can't reach"},
          "admin-table attendance-schedules-list");
				for(const auto& summary: all)
				{
					auto* const tr = add_row(rows);
					tr->setId("attendance-schedule-row-" + std::to_string(summary.schedule.id));
					auto* const name = tr->addNew<Wt::WContainerWidget>();
					name->setHtmlTagName("th");
					name->setAttributeValue("scope", "row");
					auto* const link = name->addNew<Wt::WAnchor>(ui::page_link(schedule_path(summary.schedule.id)));
					link->setId("attendance-schedule-link-" + std::to_string(summary.schedule.id));
					ui::set_plain_text(link, summary.schedule.name);

					const auto day = [this](const std::optional<meeting>& m) {
						return m.has_value() ? display::short_date(m->day, m_deps.formats, true) : std::string{"None yet"};
					};
					add_cell(tr, day(summary.first));
					add_cell(tr, day(summary.last));
					add_cell(tr, std::to_string(summary.students));
					int at_risk = 0;
					if(summary.students > 0)
					{
						for(const auto& row: risk_rows_for(m_db, m_deps.store, m_deps.users, summary.schedule, now, *zone))
						{
							if(row.s == standing::close || row.s == standing::cant_reach)
							{
								++at_risk;
							}
						}
					}
					add_cell(tr, std::to_string(at_risk));
				}
			}

			void open_new()
			{
				auto* const content = m_dialog->content();
				content->clear();
				// A fresh div each time: the popup is refilled, never rebuilt.
				auto* const holder = content->addNew<Wt::WContainerWidget>();
				m_dialog_status.attach(holder, "attendance-schedule-dialog-summary", false);
				m_fields            = add_schedule_form(holder, "", default_threshold);
				auto* const create  = add_create_actions(holder, true);
				const auto  pressed = [this] { create_pressed(); };
				create->clicked().connect(pressed);
				m_fields.name->enterPressed().connect(pressed);
				m_fields.threshold->enterPressed().connect(pressed);
				m_dialog->open();
				m_fields.name->setFocus();
			}

			void create_pressed()
			{
				if(!may_write(m_dialog))
				{
					return;
				}
				const auto made =
				  m_db.create(m_fields.name->valueText().toUTF8(), m_fields.threshold->valueText().toUTF8());
				if(!made)
				{
					m_dialog_status.report(mark_schedule_refusal(m_fields, made.error()));
					return;
				}
				go_to_created(*made, m_dialog);
			}

			ui::modal_dialog*    m_dialog{nullptr};
			status_region        m_dialog_status;
			schedule_form_fields m_fields;
		};

		// /attendance/schedules/new: the popup's form as a page, for a
		// browser without JavaScript.
		class new_schedule_screen: public schedules_screen_base
		{
		public:
			explicit new_schedule_screen(schedules_deps deps):
			  schedules_screen_base{std::move(deps), "attendance-schedule"}
			{
				rebuild();
			}

		private:
			void draw(Wt::WContainerWidget* host) override
			{
				add_heading(host, "h2", "New schedule")->setId("attendance-schedule-new-heading");
				if(!team_zone().has_value())
				{
					add_no_zone(host);
				}
				if(!m_controls || !team_zone().has_value())
				{
					auto* const back = host->addNew<Wt::WAnchor>(ui::page_link(std::string{schedules_root}));
					back->setId("attendance-schedule-back");
					ui::set_plain_text(back, "All schedules");
					return;
				}
				auto* const form    = host->addNew<Wt::WContainerWidget>();
				m_fields            = add_schedule_form(form, "", default_threshold);
				auto* const create  = add_create_actions(form, false);
				const auto  pressed = [this] { create_pressed(); };
				create->clicked().connect(pressed);
				m_fields.name->enterPressed().connect(pressed);
				m_fields.threshold->enterPressed().connect(pressed);
			}

			void create_pressed()
			{
				if(!may_write(nullptr))
				{
					return;
				}
				const auto made =
				  m_db.create(m_fields.name->valueText().toUTF8(), m_fields.threshold->valueText().toUTF8());
				if(!made)
				{
					report(mark_schedule_refusal(m_fields, made.error()));
					return;
				}
				go_to_created(*made, nullptr);
			}

			schedule_form_fields m_fields;
		};

		// /attendance/schedules/<id>: its name for now. The page's meetings,
		// students and at-risk table are drawn here as they arrive (plan
		// Tasks 6 to 8).
		class schedule_screen: public schedules_screen_base
		{
		public:
			schedule_screen(schedules_deps deps, const render_context& ctx, long long id):
			  schedules_screen_base{std::move(deps), "attendance-schedule"}, m_id{id}
			{
				rebuild();
				say_carried(*this, *this, ctx);
			}

		private:
			void draw(Wt::WContainerWidget* host) override
			{
				const auto s = m_db.find(m_id);
				add_heading(host, "h2", s ? s->name : std::string{})->setId(std::string{schedule_heading_id});
				auto* const back = host->addNew<Wt::WAnchor>(ui::page_link(std::string{schedules_root}));
				back->setId("attendance-schedule-back");
				ui::set_plain_text(back, "All schedules");
			}

			long long m_id;
		};

		// Any schedules screen while the team's zone is unset: its heading,
		// the sentence, and nothing that writes.
		std::unique_ptr<Wt::WWidget> no_zone_screen(const std::string& heading, const std::string& heading_id)
		{
			auto frame =
			  std::make_unique<attendance_frame>(attendance_frame::tab::schedules, std::nullopt, "attendance-schedules");
			add_heading(frame->body(), "h2", heading)->setId(heading_id);
			add_no_zone(frame->body());
			return frame;
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_schedules_view(const render_context& ctx, const route& r, now_fn now)
	{
		if(ctx.attendance == nullptr || r.kind != screen_kind::schedules || !r.schedule.has_value())
		{
			return nullptr;
		}
		const auto& which = *r.schedule;
		schedule_db schedules{*ctx.attendance, people_from(ctx.users)};
		std::string heading{"Schedules"};
		std::string heading_id{"attendance-schedules-heading"};
		using page = schedule_route::page;
		switch(which.what)
		{
		case page::list:
			break;
		case page::new_schedule:
			heading    = "New schedule";
			heading_id = "attendance-schedule-new-heading";
			break;
		case page::schedule:
		{
			const auto found = schedules.find(which.schedule_id);
			if(!found.has_value())
			{
				return nullptr;
			}
			heading    = found->name;
			heading_id = std::string{schedule_heading_id};
			break;
		}
		default:
			// Drawn by later tasks; until then the 404.
			return nullptr;
		}

		// Before any page is chosen: nothing that writes while the zone is
		// unset.
		if(!team_zone().has_value())
		{
			return no_zone_screen(heading, heading_id);
		}

		auto deps = deps_of(ctx, std::move(now));
		switch(which.what)
		{
		case page::list:
			return std::make_unique<schedules_list_screen>(std::move(deps), ctx);
		case page::new_schedule:
			return std::make_unique<new_schedule_screen>(std::move(deps));
		case page::schedule:
			return std::make_unique<schedule_screen>(std::move(deps), ctx, which.schedule_id);
		default:
			return nullptr;
		}
	}
} // namespace attendance
