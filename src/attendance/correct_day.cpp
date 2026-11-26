#include "attendance/correct_day.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <chrono>
#include <map>
#include <string>
#include <utility>

#include "admin/revocation.hpp"
#include "attendance/attendance_db.hpp"
#include "attendance/student_record_view.hpp"
#include "auth/user_db.hpp"
#include "text.hpp"
#include "widgets/ui_text.hpp"

namespace attendance
{
	namespace
	{
		constexpr std::string_view leaves_open = "This leaves the day with a sign-in that never signs out.";

		bool unpaired(const day_record& day) { return day.forgot_sign_out || day.open; }

		struct preview_parts
		{
			std::string after;
			std::string warning;
		};

		preview_parts preview_of(const day_record& before, const day_record& after, const display::date_format& formats,
		                         const time_zone* zone, preview_kind kind)
		{
			preview_parts out;
			out.after = (kind == preview_kind::adding ? "After saving: " : "After this: ") +
			            day_summary(after, formats, zone) + ".";
			// Setting aside never needs the warning: its own sentence says
			// "never signed out" when that is what it leaves.
			if(kind == preview_kind::adding && unpaired(after) && !unpaired(before))
			{
				out.warning = std::string{leaves_open};
			}
			return out;
		}

		std::unique_ptr<Wt::WLineEdit> line(const std::string& type, const std::string& value, int max_length = 0)
		{
			auto edit = std::make_unique<Wt::WLineEdit>();
			if(!type.empty())
			{
				edit->setAttributeValue("type", type);
			}
			edit->setText(Wt::WString::fromUTF8(value));
			if(max_length > 0)
			{
				edit->setMaxLength(max_length);
			}
			edit->setAttributeValue("autocomplete", "off");
			return edit;
		}

		std::string text_of(const form_field& field)
		{
			return text::trim_copy(field.control->valueText().toUTF8());
		}

		Wt::WContainerWidget* add_tag(Wt::WContainerWidget* parent, const char* tag, const std::string& style)
		{
			auto* const box = parent->addNew<Wt::WContainerWidget>();
			box->setHtmlTagName(tag);
			box->setStyleClass(style);
			return box;
		}

		Wt::WPushButton* add_button(Wt::WContainerWidget* parent, const std::string& id, const std::string& label,
		                            const std::string& style)
		{
			auto* const button = parent->addNew<Wt::WPushButton>();
			ui::set_plain_text(button, label);
			button->setId(id);
			button->setStyleClass(style);
			// The page is one form without JavaScript: no other field's
			// browser validation (a required reason) may stop this press.
			button->setAttributeValue("formnovalidate", "formnovalidate");
			return button;
		}

		std::string kind_label(const labelled_entry& e)
		{
			std::string label;
			switch(e.kind)
			{
			case entry_kind::signed_in:
				label = "Signed in";
				break;
			case entry_kind::signed_out:
				label = "Signed out";
				break;
			case entry_kind::pressed_again:
				label = "Pressed again (not counted)";
				break;
			case entry_kind::set_aside:
				label = "Set aside";
				break;
			}
			if(e.correction && !e.added_by.empty() && e.kind != entry_kind::set_aside)
			{
				label += ", added by " + e.added_by;
			}
			return label;
		}

		// What the reason field's label calls the entry: "the 5:57 pm sign-in".
		std::string noun_for(entry_kind kind)
		{
			switch(kind)
			{
			case entry_kind::signed_in:
				return "sign-in";
			case entry_kind::signed_out:
				return "sign-out";
			case entry_kind::pressed_again:
			case entry_kind::set_aside:
				break;
			}
			return "second press";
		}

		constexpr int max_reason_field = 200;
	} // namespace

	std::string day_summary(const day_record& day, const display::date_format& formats, const time_zone* zone)
	{
		if(day.visits.empty())
		{
			return "no visits";
		}
		std::string out;
		for(std::size_t i = 0; i < day.visits.size(); ++i)
		{
			const auto& v       = day.visits[i];
			const auto  arrived = clock_time(v.arrived, zone, formats);
			const auto  text    = v.left.has_value() ? arrived + " to " + clock_time(*v.left, zone, formats)
			                      : day.forgot_sign_out ? "signed in " + arrived + ", never signed out"
			                                            : "signed in " + arrived + ", still signed in";
			out += i == 0 ? text : ", then " + text;
		}
		const bool counted = std::chrono::duration_cast<std::chrono::minutes>(day.counted).count() > 0;
		if(day.forgot_sign_out)
		{
			out += counted ? ": " + format_hours(day.counted) + " and unknown hours" : std::string{": unknown hours"};
		}
		else if(day.open)
		{
			if(counted)
			{
				out += ": " + format_hours(day.counted) + " so far";
			}
		}
		else
		{
			out += ", " + format_hours(day.counted);
		}
		return out;
	}

	std::string preview_sentence(const day_record& before, const day_record& after,
	                             const display::date_format& formats, const time_zone* zone, preview_kind kind)
	{
		const auto parts = preview_of(before, after, formats, zone, kind);
		return parts.warning.empty() ? parts.after : parts.after + " " + parts.warning;
	}

	correct_day::correct_day(correct_day_context ctx, std::optional<year_month_day> day, bool ask_date,
	                         correct_day_mode mode, status_region& status, saved_fn on_saved, chosen_fn on_chosen):
	  m_ctx{std::move(ctx)},
	  m_day{day},
	  m_mode{mode},
	  m_status{status},
	  m_on_saved{std::move(on_saved)},
	  m_on_chosen{std::move(on_chosen)}
	{
		setStyleClass("correct-day");
		if(ask_date || !day.has_value())
		{
			auto* const ask = add_tag(this, "div", "correct-date-row");
			m_date = add_form_field(ask, "correct-date", "Date",
			                        line("date", day.has_value() ? iso_day(*day) : std::string{}), false);
			m_first = m_date.control;
			if(m_mode == correct_day_mode::popup)
			{
				// Each change shows that day below, the field kept, so a
				// date typed a digit at a time never loses its place.
				m_date.control->changed().connect([this] { choose_date(false); });
			}
			else
			{
				add_button(ask, "correct-continue", "Continue", "button button-primary")->clicked().connect([this] {
					choose_date(true);
				});
			}
		}
		m_day_host = addNew<Wt::WContainerWidget>();
		m_day_host->setStyleClass("correct-day-body");
		build_day();
	}

	void correct_day::choose_date(bool from_continue)
	{
		const auto chosen = parse_iso_day(text_of(m_date));
		if(!chosen.has_value())
		{
			if(from_continue)
			{
				set_field_error(m_date, "Choose a date.");
				m_status.report("Choose the day to correct first.");
				m_date.control->setFocus();
			}
			return;
		}
		clear_field_error(m_date);
		m_status.clear();
		if(m_mode == correct_day_mode::popup)
		{
			m_day = chosen;
			build_day();
		}
		if(m_on_chosen)
		{
			m_on_chosen(*chosen);
		}
	}

	void correct_day::build_day()
	{
		m_day_host->clear();
		m_rows.clear();
		m_time        = {};
		m_reason      = {};
		m_preview     = nullptr;
		m_warning     = nullptr;
		m_preview_box = nullptr;
		m_confirm     = nullptr;
		m_pending.reset();
		m_previewed_time.reset();
		m_entries.clear();
		if(!m_day.has_value())
		{
			return;
		}

		const auto [start, end] = day_bounds(*m_day, m_ctx.zone);
		m_entries               = m_ctx.store.entries_for(m_ctx.student, start, end);
		const auto before       = derive_day(*m_day, m_entries, now_from(m_ctx.now), m_ctx.zone);

		ui::add_paragraph(m_day_host,
		                  m_ctx.name + " · " +
		                    (m_entries.empty() ? std::string{"nothing recorded on this day"}
		                                       : "now " + day_summary(before, m_ctx.formats, m_ctx.zone)),
		                  "correct-now")
		  ->setId("correct-now");

		build_entries(m_day_host, m_entries, before);
		build_add(m_day_host, m_entries, before);
	}

	void correct_day::build_entries(Wt::WContainerWidget* parent, const std::vector<entry_view>& entries,
	                                const day_record& before)
	{
		auto* const section = add_tag(parent, "section", "correct-entries-section");
		section->setAttributeValue("aria-labelledby", "correct-entries-heading");
		ui::add_heading(section, "h3", "Sign-ins and sign-outs")->setId("correct-entries-heading");
		if(entries.empty())
		{
			ui::add_paragraph(section, "None yet: add the first one below.", "correct-none");
			return;
		}

		std::map<long long, std::string> reasons;
		const auto [start, end] = day_bounds(*m_day, m_ctx.zone);
		for(const auto& v: m_ctx.store.voids_for(m_ctx.student, start, end))
		{
			reasons.emplace(v.entry_id, v.reason);
		}
		std::map<long long, std::string> added_by;
		for(const auto& logged: m_ctx.store.log_for(m_ctx.student))
		{
			if(logged.action == correction_action::added)
			{
				added_by.emplace(logged.entry_id, person_name(m_ctx.users, logged.actor_id));
			}
		}

		auto* const list = add_tag(section, "ul", "correct-entries");
		for(const auto& e: label_entries(*m_day, entries, m_ctx.zone, added_by, reasons))
		{
			const auto  id   = std::to_string(e.id);
			const auto  time = clock_time(e.at, m_ctx.zone, m_ctx.formats);
			const auto  from = e.correction ? std::string{"correction"} : std::string{"door terminal"};
			auto* const li   = add_tag(list, "li", "correct-entry");
			li->setId("correct-entry-" + id);
			auto* const said = add_tag(li, "div", "correct-entry-line");
			auto* const what = add_tag(said, "span", "correct-entry-text");
			what->setId("correct-entry-" + id + "-text");
			ui::add_text(what, kind_label(e), "correct-entry-kind");
			if(e.kind == entry_kind::set_aside)
			{
				// Struck through, and the words say it too (<s> is silent
				// in most screen readers). Not <del>: Wt cannot create that
				// tag in an Ajax update (widgets/disclosure.hpp).
				ui::add_text(what, " ");
				ui::add_tagged(what, "s", time, "correct-entry-time")->setInline(true);
				ui::add_text(what, " " + from, "correct-entry-source");
				ui::add_paragraph(li, "Reason: " + e.reason, "correct-entry-reason");
				continue;
			}
			ui::add_text(what, " ");
			ui::add_text(what, time, "correct-entry-time");
			ui::add_text(what, " " + from, "correct-entry-source");

			row_form row{.entry = e.id, .at = e.at};
			if(m_mode == correct_day_mode::popup)
			{
				row.open = add_button(said, "correct-void-open-" + id, "Set aside…", "button button-secondary");
				row.open->setAttributeValue("aria-describedby", "correct-entry-" + id + "-text");
				row.open->setAttributeValue("aria-expanded", "false");
				row.open->setAttributeValue("aria-controls", "correct-void-" + id);
				row.open->clicked().connect([this, entry = e.id] { open_row(entry); });
				if(m_first == nullptr)
				{
					m_first = row.open;
				}
			}

			row.panel = add_tag(li, "div", "correct-void");
			row.panel->setId("correct-void-" + id);
			row.reason = add_form_field(row.panel, "correct-void-reason-" + id,
			                            "Why set aside the " + time + " " + noun_for(e.kind) + "?",
			                            line("", "", max_reason_field), true);
			auto* const actions = add_tag(row.panel, "div", "correct-void-actions");
			auto* const save    = add_button(actions, "correct-void-save-" + id, "Set aside", "button button-primary");
			save->setAttributeValue("aria-describedby", "correct-entry-" + id + "-text");
			save->clicked().connect([this, entry = e.id] {
				for(const auto& r: m_rows)
				{
					if(r.entry == entry)
					{
						set_aside_now(r);
						return;
					}
				}
			});
			if(m_mode == correct_day_mode::popup)
			{
				add_button(actions, "correct-void-cancel-" + id, "Cancel", "button button-secondary")
				  ->clicked()
				  .connect([this] { open_row(0); });
				row.panel->hide();
			}
			// What the day becomes without it: computed now, since it
			// needs nothing typed, so the page shows it too.
			auto without = entries;
			for(auto& candidate: without)
			{
				if(candidate.id == e.id)
				{
					candidate.voided = true;
				}
			}
			const auto after = derive_day(*m_day, without, now_from(m_ctx.now), m_ctx.zone);
			ui::add_paragraph(row.panel,
			                  preview_sentence(before, after, m_ctx.formats, m_ctx.zone, preview_kind::setting_aside),
			                  "correct-preview-line")
			  ->setId("correct-void-after-" + id);
			m_rows.push_back(row);
		}
	}

	void correct_day::open_row(long long entry)
	{
		for(auto& row: m_rows)
		{
			const bool opening = row.entry == entry;
			if(row.panel == nullptr || row.open == nullptr)
			{
				continue;
			}
			const bool was_open = !row.panel->isHidden();
			row.panel->setHidden(!opening);
			row.open->setAttributeValue("aria-expanded", opening ? "true" : "false");
			if(opening)
			{
				row.reason.control->setFocus();
			}
			else if(was_open && entry == 0)
			{
				// Cancel: back to the button that opened it.
				row.open->setFocus();
			}
		}
	}

	void correct_day::build_add(Wt::WContainerWidget* parent, const std::vector<entry_view>&, const day_record&)
	{
		auto* const section = add_tag(parent, "section", "correct-add");
		section->setAttributeValue("aria-labelledby", "correct-add-heading");
		ui::add_heading(section, "h3", "Add a missing sign-in or sign-out")->setId("correct-add-heading");
		auto* const fields = add_tag(section, "div", "correct-add-fields");
		m_time             = add_form_field(fields, "correct-add-time", "Time", line("time", ""), false);
		m_reason = add_form_field(fields, "correct-add-reason", "Reason (optional)", line("", "", max_reason_field),
		                          false);
		if(m_first == nullptr)
		{
			m_first = m_time.control;
		}

		if(m_mode == correct_day_mode::popup)
		{
			// The preview, recomputed by derive_day as the time changes.
			// Polite, so a screen reader hears what the day would become.
			m_preview_box = add_tag(section, "div", "correct-preview");
			m_preview_box->setId("correct-add-preview");
			m_preview_box->setAttributeValue("aria-live", "polite");
			m_preview = ui::add_paragraph(m_preview_box, "", "correct-preview-line");
			m_preview->setId("correct-add-after");
			m_warning = ui::add_paragraph(m_preview_box, "", "correct-warning");
			m_warning->setId("correct-add-warning");
			m_warning->hide();
			m_preview_box->hide();
			m_time.control->changed().connect([this] { update_preview(); });
		}

		auto* const actions = add_tag(section, "div", "correct-add-actions");
		add_button(actions, "correct-add", "Add", "button button-primary")->clicked().connect([this] { add_now(); });

		if(m_mode == correct_day_mode::page)
		{
			// Add's second step, shown once Add has checked the time: what
			// the day becomes, and Confirm, which saves it.
			m_preview_box = add_tag(section, "div", "correct-preview");
			m_preview_box->setId("correct-add-preview");
			m_preview = ui::add_paragraph(m_preview_box, "", "correct-preview-line");
			m_preview->setId("correct-add-after");
			m_warning = ui::add_paragraph(m_preview_box, "", "correct-warning");
			m_warning->setId("correct-add-warning");
			m_warning->hide();
			auto* const confirm_row = add_tag(m_preview_box, "div", "correct-add-actions");
			m_confirm = add_button(confirm_row, "correct-add-confirm", "Confirm", "button button-primary");
			m_confirm->setAttributeValue("aria-describedby", "correct-add-after correct-add-warning");
			m_confirm->clicked().connect([this] { confirm_now(); });
			m_preview_box->hide();
		}
	}

	void correct_day::update_preview()
	{
		if(m_preview_box == nullptr || !m_day.has_value() || m_mode != correct_day_mode::popup)
		{
			return;
		}
		const auto time_text = text_of(m_time);
		const auto time      = parse_clock(time_text);
		const auto at        = time.has_value() ? resolve_local(*m_day, *time, m_ctx.zone) : std::nullopt;
		if(!at.has_value())
		{
			m_previewed_time.reset();
			m_preview_box->hide();
			return;
		}
		m_previewed_time = time_text;
		const auto now    = now_from(m_ctx.now);
		const auto before = derive_day(*m_day, m_entries, now, m_ctx.zone);
		auto       with   = m_entries;
		with.push_back(entry_view{.id = 0, .at = *at, .terminal = false});
		const auto after = derive_day(*m_day, with, now, m_ctx.zone);
		const auto parts = preview_of(before, after, m_ctx.formats, m_ctx.zone, preview_kind::adding);
		ui::set_plain_text(m_preview, parts.after);
		ui::set_plain_text(m_warning, parts.warning);
		m_warning->setHidden(parts.warning.empty());
		m_preview_box->show();
	}

	bool correct_day::may_correct_now(const std::string& what_did_not_happen)
	{
		const auto actor = admin::refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out);
		if(actor == admin::actor_state::present && may_correct_record(m_ctx.session, m_ctx.student))
		{
			return true;
		}
		m_status.report(actor == admin::actor_state::signed_out
		                  ? admin::signed_out_message(what_did_not_happen)
		                  : admin::access_changed_message(what_did_not_happen, "correct attendance"));
		return false;
	}

	void correct_day::set_aside_now(const row_form& row)
	{
		const auto why = text_of(row.reason);
		if(!may_correct_now("set aside"))
		{
			return;
		}
		clear_field_error(row.reason);
		if(why.empty() || why.size() > max_reason_length)
		{
			const auto said = why.empty() ? std::string{"Give a reason for setting this aside."}
			                              : "Keep the reason under " + std::to_string(max_reason_length) +
			                                  " characters.";
			set_field_error(row.reason, said);
			m_status.report(said);
			row.reason.control->setFocus();
			return;
		}
		if(!m_ctx.store.void_entry(m_ctx.session.user_id, row.entry, why))
		{
			m_status.report(m_ctx.users.is_attendance_editor(m_ctx.session.user_id)
			                  ? std::string{"Nothing was set aside: that entry was already set aside."}
			                  : admin::access_changed_message("set aside", "correct attendance"));
			return;
		}
		finish("Set aside.");
	}

	void correct_day::finish(const std::string& announcement)
	{
		// LAST, and from copies. The host may redraw, which destroys this
		// widget — and with it m_on_saved and the closure it holds — while
		// the call is still running. A copy on the stack outlives that, so
		// the closure's captures are still there for whatever the host does
		// after its redraw (the page announces); nothing here is touched
		// once it has been called.
		const auto day  = *m_day;
		const auto done = m_on_saved;
		done(day, announcement);
	}

	std::optional<sys_seconds> correct_day::validated_add(const std::string& time_text,
	                                                     const std::string& reason_text)
	{
		clear_field_error(m_time);
		clear_field_error(m_reason);
		const auto refuse = [this](const form_field& field, const std::string& error, const std::string& sentence) {
			set_field_error(field, error);
			m_status.report("Nothing was added: " + sentence);
			field.control->setFocus();
		};
		const auto& formats = m_ctx.formats;
		const auto  time    = parse_clock(time_text);
		if(!time.has_value())
		{
			refuse(m_time,
			       "Choose a time, such as " +
			         display::clock(std::chrono::hours{18} + std::chrono::minutes{30}, formats) + ".",
			       "the time is not one.");
			return std::nullopt;
		}
		const auto at = resolve_local(*m_day, *time, m_ctx.zone);
		if(!at.has_value())
		{
			refuse(m_time,
			       display::clock(*time, formats) + " does not exist on " + long_day(*m_day, formats) +
			         ": the clocks went forward past it.",
			       "that time does not exist on that day.");
			return std::nullopt;
		}
		if(*at > now_from(m_ctx.now))
		{
			refuse(m_time, "Give a time that has already happened.", "that time has not happened yet.");
			return std::nullopt;
		}
		if(reason_text.size() > max_reason_length)
		{
			refuse(m_reason, "Keep the reason under " + std::to_string(max_reason_length) + " characters.",
			       "the reason is too long.");
			return std::nullopt;
		}
		return at;
	}

	void correct_day::add_now()
	{
		const auto time_text   = text_of(m_time);
		const auto reason_text = text_of(m_reason);
		if(!may_correct_now("added"))
		{
			return;
		}
		const auto at = validated_add(time_text, reason_text);
		if(!at.has_value())
		{
			return;
		}
		if(m_mode == correct_day_mode::page)
		{
			// Without a live preview, Add is the first of two steps: the
			// day as it would be, and Confirm (the anti-goal: no
			// correction saved without the editor seeing what the day
			// becomes).
			show_pending(*at, time_text, reason_text);
			return;
		}
		// The popup previews on changed(), but a time committed only on
		// blur, or typed and clicked at once, is posted with the click:
		// no preview of it was ever drawn. Draw it, and save nothing yet.
		if(m_previewed_time != time_text)
		{
			update_preview();
			m_status.report("Nothing was added yet: check what the day becomes, then Add.");
			return;
		}
		save_addition(*at, reason_text);
	}

	void correct_day::show_pending(sys_seconds at, const std::string& time_text, const std::string& reason_text)
	{
		m_pending = pending_add{.time = time_text, .reason = reason_text};
		const auto now    = now_from(m_ctx.now);
		const auto before = derive_day(*m_day, m_entries, now, m_ctx.zone);
		auto       with   = m_entries;
		with.push_back(entry_view{.id = 0, .at = at, .terminal = false});
		const auto parts = preview_of(before, derive_day(*m_day, with, now, m_ctx.zone), m_ctx.formats, m_ctx.zone,
		                              preview_kind::adding);
		ui::set_plain_text(m_preview, parts.after);
		ui::set_plain_text(m_warning, parts.warning);
		m_warning->setHidden(parts.warning.empty());
		m_preview_box->show();
		m_status.clear();
		m_confirm->setFocus();
	}

	void correct_day::confirm_now()
	{
		const auto time_text   = text_of(m_time);
		const auto reason_text = text_of(m_reason);
		if(!may_correct_now("added"))
		{
			return;
		}
		const auto at = validated_add(time_text, reason_text);
		if(!at.has_value())
		{
			return;
		}
		// Confirm saves only what the preview was of: a time or reason
		// changed since is previewed again instead.
		if(!m_pending.has_value() || m_pending->time != time_text || m_pending->reason != reason_text)
		{
			show_pending(*at, time_text, reason_text);
			m_status.report("Nothing was added yet: the time or reason changed. Check what the day becomes, then "
			                "Confirm.");
			return;
		}
		save_addition(*at, reason_text);
	}

	void correct_day::save_addition(sys_seconds at, const std::string& reason_text)
	{
		if(m_ctx.store.add_correction(m_ctx.session.user_id, m_ctx.student, at, reason_text) == 0)
		{
			m_status.report(m_ctx.users.is_attendance_editor(m_ctx.session.user_id)
			                  ? std::string{"Nothing was added. Please try again."}
			                  : admin::access_changed_message("added", "correct attendance"));
			return;
		}
		finish("Added.");
	}

	// ── The day page ─────────────────────────────────────────────────────

	namespace
	{
		class day_page: public attendance_frame
		{
		public:
			day_page(const render_context& ctx, const route& r, now_fn now, std::string name):
			  attendance_frame{tab::none, std::nullopt, "correct"},
			  m_store{*ctx.attendance},
			  m_users{ctx.users},
			  m_session{ctx.session},
			  m_on_signed_out{ctx.on_signed_out},
			  m_formats{ctx.formats},
			  m_student{r.student_id},
			  m_day{r.day},
			  m_name{std::move(name)},
			  m_now{std::move(now)}
			{
				m_host = body()->addNew<Wt::WContainerWidget>();
				m_host->setStyleClass("correct-page");
				build();
			}

		private:
			void build()
			{
				m_host->clear();
				ui::add_heading(m_host, "h2",
				                m_day.has_value() ? "Correct " + long_day(*m_day, m_formats)
				                                  : std::string{"Add a missing day"});
				const auto zone = team_zone();
				if(!zone.has_value())
				{
					add_no_zone(m_host);
					return;
				}

				// Back to the record at that day: its /days form, so the
				// list is open, anchored to the day.
				auto* const app  = Wt::WApplication::instance();
				const auto  path = m_day.has_value() ? record_days_path(m_student) : record_path(m_student);
				auto        url  = app->environment().ajax() ? app->bookmarkUrl(path) : app->url(path);
				if(m_day.has_value())
				{
					url += "#" + day_anchor(*m_day);
				}
				auto* const back = m_host->addNew<Wt::WAnchor>(Wt::WLink{url});
				back->setId("correct-back");
				back->setStyleClass("correct-back");
				ui::set_plain_text(back, "Back to " + m_name + "'s record");

				if(!m_day.has_value())
				{
					ui::add_paragraph(m_host, "Choose the day to correct, then Continue. A day that already has "
					                          "sign-ins and sign-outs shows them.");
				}
				m_host->addNew<correct_day>(
				  correct_day_context{.store         = m_store,
				                      .users         = m_users,
				                      .session       = m_session,
				                      .on_signed_out = m_on_signed_out,
				                      .formats       = m_formats,
				                      .zone          = *zone,
				                      .now           = m_now,
				                      .student       = m_student,
				                      .name          = m_name},
				  m_day, false, correct_day_mode::page, status(),
				  [this](year_month_day, const std::string& announcement) {
					  // The day as it now is, and what was done.
					  build();
					  announce(announcement);
				  },
				  [this](year_month_day day) {
					  auto* const app  = Wt::WApplication::instance();
					  const auto  path = day_page_path(m_student, day);
					  if(app->environment().ajax())
					  {
						  app->setInternalPath(path, true);
						  return;
					  }
					  // Without JavaScript, a form post answered in place
					  // would leave the address on the dayless form: a
					  // redirect makes it the day's own, so a reload or a
					  // bookmark is that day.
					  app->redirect(app->url(path));
				  });
			}

			attendance_db&                m_store;
			auth::user_db&                m_users;
			auth::session_data&           m_session;
			std::function<void()>         m_on_signed_out;
			display::date_format          m_formats;
			long long                     m_student;
			std::optional<year_month_day> m_day;
			std::string                   m_name;
			now_fn                        m_now;
			Wt::WContainerWidget*         m_host{nullptr};
		};
	} // namespace

	std::unique_ptr<Wt::WWidget> make_correct_day_page(const render_context& ctx, const route& r, now_fn now)
	{
		if(ctx.attendance == nullptr || r.kind != screen_kind::correct_day ||
		   !may_correct_record(ctx.session, r.student_id))
		{
			return nullptr;
		}
		// The record's own rule: a student, or a former student with
		// entries. Anyone else has no attendance to correct.
		const auto user = ctx.users.find_user_by_id(r.student_id);
		if(!user.has_value() ||
		   (user->user_role != auth::role::student && !ctx.attendance->has_entries(r.student_id)))
		{
			return nullptr;
		}
		return std::make_unique<day_page>(ctx, r, std::move(now), person_name(ctx.users, r.student_id));
	}
} // namespace attendance
