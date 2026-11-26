#include "attendance/student_record_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <charconv>
#include <functional>
#include <map>
#include <string>

#include "admin/revocation.hpp"
#include "attendance/attendance_db.hpp"
#include "attendance/correct_day.hpp"
#include "attendance/year_calendar.hpp"
#include "build_version.hpp"
#include "auth/capability.hpp"
#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "text.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace attendance
{
	std::string day_anchor(year_month_day day) { return "day-" + iso_day(day); }

	std::string forgotten_sign_out_sentence(year_month_day day, const display::date_format& formats)
	{
		return "You didn't sign out on " + display::bell_date(day, formats) +
		       ". Ask a coach to add your departure time.";
	}

	std::vector<attendance_notice> bell_notices(attendance_db& store, const auth::session_data& session,
	                                            long long owner_id, sys_seconds now,
	                                            const display::date_format& formats)
	{
		if(!session.logged_in || session.user_id != owner_id || session.user_role != auth::role::student)
		{
			return {};
		}
		const auto zone = team_zone();
		if(!zone.has_value())
		{
			return {};
		}
		std::vector<attendance_notice> out;
		for(const auto day: store.unseen_forgotten_days(owner_id, now, *zone))
		{
			out.push_back(attendance_notice{.date_iso = iso_day(day),
			                                .sentence = forgotten_sign_out_sentence(day, formats),
			                                .href     = record_days_path(owner_id) + "#" + day_anchor(day)});
		}
		return out;
	}

	std::optional<std::chrono::seconds> parse_clock(std::string_view text)
	{
		if(text.size() != 5 && text.size() != 8)
		{
			return std::nullopt;
		}
		const auto two = [&text](std::size_t at, int limit) -> std::optional<int> {
			const auto part = text.substr(at, 2);
			if(!std::ranges::all_of(part, [](char c) { return c >= '0' && c <= '9'; }))
			{
				return std::nullopt;
			}
			int value = 0;
			std::from_chars(part.data(), part.data() + 2, value);
			return value < limit ? std::optional{value} : std::nullopt;
		};
		if(text[2] != ':' || (text.size() == 8 && text[5] != ':'))
		{
			return std::nullopt;
		}
		const auto h = two(0, 24);
		const auto m = two(3, 60);
		const auto s = text.size() == 8 ? two(6, 60) : std::optional{0};
		if(!h || !m || !s)
		{
			return std::nullopt;
		}
		return std::chrono::hours{*h} + std::chrono::minutes{*m} + std::chrono::seconds{*s};
	}

	std::optional<sys_seconds> resolve_local(year_month_day day, std::chrono::seconds time, const time_zone* zone)
	{
		const auto local = std::chrono::local_seconds{std::chrono::local_days{day}} + time;
		const auto info  = zone->get_info(local);
		if(info.result == std::chrono::local_info::nonexistent)
		{
			return std::nullopt;
		}
		// Unique, or ambiguous: `first` is the offset in force before the
		// change, which makes the earlier of the two instants.
		return sys_seconds{local.time_since_epoch() - info.first.offset};
	}

	namespace
	{
		using ui::add_cell;
		using ui::add_heading;
		using ui::add_paragraph;
		using ui::add_row;
		using ui::add_table;

		Wt::WContainerWidget* add_tag(Wt::WContainerWidget* parent, const char* tag, const std::string& style = {})
		{
			auto* const box = parent->addNew<Wt::WContainerWidget>();
			box->setHtmlTagName(tag);
			if(!style.empty())
			{
				box->setStyleClass(style);
			}
			return box;
		}

		class record_screen: public attendance_frame
		{
		public:
			record_screen(const render_context& ctx, const route& r, now_fn now, std::string name):
			  attendance_frame{tab::none, usable_range(r.range), "record"},
			  m_store{*ctx.attendance},
			  m_users{ctx.users},
			  m_session{ctx.session},
			  m_on_signed_out{ctx.on_signed_out},
			  m_refresh_notifications{ctx.refresh_notifications},
			  m_formats{ctx.formats},
			  m_student{r.student_id},
			  m_name{std::move(name)},
			  m_range{r.range},
			  m_days_open{r.days_open},
			  m_now{std::move(now)}
			{
				m_host = body()->addNew<Wt::WContainerWidget>();
				// One popup for every day, built once with the screen and
				// never again: a <dialog> is not on Wt's list of tags it can
				// create in an Ajax update (DomElement.C), so it must not be
				// rebuilt with the list. Only its content is refilled, and
				// that is plain divs. See widgets/disclosure.hpp.
				if(shows_controls())
				{
					m_dialog = body()->addNew<ui::modal_dialog>("correct-dialog", "Correct a day");
				}
				build();
			}

		private:
			bool own_record() const
			{
				return m_session.logged_in && m_session.user_id == m_student && !may_view_team(m_session);
			}

			// What decides whether the controls are drawn. Never what decides
			// whether a press is honoured: see may_correct_now.
			bool shows_controls() const { return may_correct_record(m_session, m_student); }

			void build()
			{
				m_host->clear();
				m_correct_buttons.clear();
				m_add_missing = nullptr;
				const auto zone = team_zone();
				add_heading(m_host, "h2", own_record() ? "Your attendance" : m_name);
				if(may_view_team(m_session))
				{
					auto* const back = m_host->addNew<Wt::WAnchor>(
					  Wt::WLink{Wt::LinkType::InternalPath, table_path(usable_range(m_range))});
					back->setId("record-back");
					ui::set_plain_text(back, "All students");
				}
				if(!zone.has_value())
				{
					add_no_zone(m_host);
					return;
				}
				m_zone = *zone;

				const auto now   = now_from(m_now);
				const auto range = resolve_range(m_range, now, m_zone, m_formats);
				add_range_form(m_host, range, status(), [student = m_student](const std::optional<range_text>& chosen) {
					return record_path(student, chosen);
				});

				const auto [from, to] = range_bounds(range, m_zone);
				const auto entries    = m_store.entries_for(m_student, from, to);
				std::map<long long, std::string> reasons;
				for(const auto& v: m_store.voids_for(m_student, from, to))
				{
					reasons.emplace(v.entry_id, v.reason);
				}
				// Who added each correction, for its "added by" (the log's row
				// for the entry it added).
				std::map<long long, std::string> added_by;
				for(const auto& logged: m_store.log_for(m_student))
				{
					if(logged.action == correction_action::added)
					{
						added_by.emplace(logged.entry_id, person_name(m_users, logged.actor_id));
					}
				}
				auto days = derive_days(entries, now, m_zone);
				const auto total = sum(days);
				if(own_record())
				{
					mark_seen(days);
				}

				// The three totals, as figures.
				auto* const totals = add_tag(m_host, "ul", "record-totals");
				totals->setId("record-totals");
				const auto figure = [totals](const std::string& label, const std::string& value,
				                             const std::string& id) {
					auto* const li = add_tag(totals, "li", "record-figure");
					ui::add_text(li, label, "record-figure-label");
					ui::add_text(li, value, "record-figure-value")->setId(id);
				};
				figure("Total hours", total_hours_text(total.hours, total.unknown_days), "record-hours");
				figure("Days attended", std::to_string(total.days), "record-days");
				figure("Days with unknown hours", std::to_string(total.unknown_days), "record-unknown");

				build_calendar_section(range, days, now);

				if(days.empty())
				{
					add_paragraph(m_host, "No attendance entries in " + range.label + ".")->setId("record-empty");
				}
				else
				{
					// "Show each day": closed unless the path asked for it
					// (the /days form, which every link to one day uses) or
					// a correction was just made here.
					auto* const list = ui::add_disclosure(m_host, "record-day-list", "record-days",
					                                      "Show each day (" + std::to_string(days.size()) + ")",
					                                      m_days_open);
					std::ranges::reverse(days);
					for(const auto& day: days)
					{
						build_day(list, day, entries, added_by, reasons);
					}
				}

				if(shows_controls() && m_dialog != nullptr)
				{
					build_add_other();
					build_log();
				}
			}

			// The calendar of the range (spec: "The student record"), one
			// per school year it touches, each linked square opening the day
			// list at that day.
			void build_calendar_section(const resolved_range& range, const std::vector<day_record>& days,
			                            sys_seconds now)
			{
				const auto years = build_calendar(range.first, range.last, days, local_day(now, m_zone), m_formats);
				auto* const section = add_tag(m_host, "section", "record-calendar");
				section->setId("record-calendar");
				const auto heading = years.size() > 1 ? std::string{"Each day, by school year"}
				                     : range.season   ? "Each day of the " + years.front().name + " school year"
				                                      : "Each day, " + range.label;
				ui::add_heading(section, "h3", heading)->setId("record-calendar-heading");
				section->setAttributeValue("aria-labelledby", "record-calendar-heading");

				const bool several = years.size() > 1;
				const auto range_for = [this, &range, several](const calendar_year& year) {
					if(!several)
					{
						return range.label;
					}
					return year.first == year.last ? short_day(year.first, m_formats)
					                               : short_day(year.first, m_formats) + " to " +
					                                   short_day(year.last, m_formats);
				};
				auto* const app      = Wt::WApplication::instance();
				const auto  days_url = [app, path = record_days_path(m_student, range.carried)] {
					return app->environment().ajax() ? app->bookmarkUrl(path) : app->url(path);
				}();
				add_calendar(section, years, range_for,
				             [&days_url](year_month_day day) { return days_url + "#" + day_anchor(day); });
				if(!days.empty())
				{
					add_paragraph(section,
					              "Hover over or focus a square to see its day and hours; choose it to open that day "
					              "below.",
					              "record-calendar-hint");
					// With JavaScript, a square opens the list where it is
					// instead of loading the page again.
					app->require("/js/calendar.js?v=" BUILD_VERSION);
				}
			}

			// The student has now seen every forgotten sign-out this page
			// shows (spec §6): their bell's notice for each day is cleared.
			// Opening a notice lands here, on the school year, which holds every
			// day a notice is shown for; a range that leaves a day out leaves
			// its notice. The bell was refreshed before this screen was
			// built, so it is asked once more when anything was marked.
			void mark_seen(const std::vector<day_record>& days)
			{
				bool marked = false;
				for(const auto& day: days)
				{
					if(day.forgot_sign_out && m_store.mark_notice_seen(m_student, day.day))
					{
						marked = true;
					}
				}
				if(marked && m_refresh_notifications)
				{
					m_refresh_notifications();
				}
			}

			void build_day(Wt::WContainerWidget*                   parent,
			               const day_record&                       day,
			               const std::vector<entry_view>&          all,
			               const std::map<long long, std::string>& added_by,
			               const std::map<long long, std::string>& reasons)
			{
				auto* const section = add_tag(parent, "section", "record-day");
				section->setId(day_anchor(day.day));
				// Focusable by script, so a calendar square that opens the list
				// can move focus to the day it names.
				section->setAttributeValue("tabindex", "-1");
				add_heading(section, "h3", long_day(day.day, m_formats))->setId(day_anchor(day.day) + "-heading");
				build_day_summary(section, day);
				if(shows_controls() && m_dialog != nullptr)
				{
					build_correct_control(section, day.day);
				}

				// Every entry on the day, as recorded, saying what it was. Which
				// ones count is the derivation's call (label_entries uses the
				// same rule): a set-aside one never does, and a second press
				// within a minute is ignored.
				add_heading(section, "h4", "Sign-ins and sign-outs");
				auto* const list = add_tag(section, "ul", "record-entries");
				for(const auto& e: label_entries(day.day, all, m_zone, added_by, reasons))
				{
					auto* const li = add_tag(list, "li", "record-entry");
					li->setId("entry-" + std::to_string(e.id));
					const auto time   = clock_time(e.at, m_zone, m_formats);
					const auto source = !e.correction       ? std::string{", door terminal"}
					                    : e.added_by.empty() ? std::string{", correction"}
					                                         : ", added by " + e.added_by;
					switch(e.kind)
					{
					case entry_kind::set_aside:
						// Struck through, and the words say it too: <s> is
						// silent in most screen readers. Not <del>: Wt cannot
						// create that tag in an Ajax update (see
						// widgets/disclosure.hpp), and the rest of the
						// update after it would be lost.
						ui::add_tagged(li, "s", time + source)->setInline(true);
						ui::add_text(li, " Set aside: " + e.reason, "record-set-aside");
						continue;
					case entry_kind::pressed_again:
						ui::add_text(li, "Pressed again " + time + " (not counted)");
						break;
					case entry_kind::signed_in:
						ui::add_text(li, "Signed in " + time + source);
						break;
					case entry_kind::signed_out:
						ui::add_text(li, "Signed out " + time + source);
						break;
					}
				}
			}

			// "Correct this day": with JavaScript, a button opening the
			// popup on that day; without, a link to the day's own page. Its
			// name is the same on every day, so it is described by the
			// day's heading.
			void build_correct_control(Wt::WContainerWidget* section, year_month_day day)
			{
				const auto id = "correct-" + iso_day(day);
				// The scripted half may run later, on the Ajax upgrade, so it
				// records its button itself rather than through a local.
				section->addNew<ui::scripted_slot>(
				  [this, day, id](Wt::WContainerWidget* slot) {
					  auto* const press = slot->addNew<Wt::WPushButton>();
					  ui::set_plain_text(press, "Correct this day");
					  press->setId(id);
					  press->setStyleClass("button button-secondary record-correct");
					  press->setAttributeValue("aria-describedby", day_anchor(day) + "-heading");
					  press->clicked().connect([this, day] { open_correction(day); });
					  m_correct_buttons[day] = press;
				  },
				  [this, day, id](Wt::WContainerWidget* slot) {
					  auto* const link =
					    slot->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, day_page_path(m_student, day)});
					  ui::set_plain_text(link, "Correct this day");
					  link->setId(id);
					  link->setStyleClass("button button-secondary record-correct");
					  link->setAttributeValue("aria-describedby", day_anchor(day) + "-heading");
				  })->setStyleClass("record-correct-slot");
			}

			// The day's visits on one line, and its hours: "5:57 pm to 7:59 pm"
			// and "2 h 2 min"; "Signed in 6:18 pm, never signed out" and a
			// warning-coloured "Unknown" — never a guessed length.
			void build_day_summary(Wt::WContainerWidget* section, const day_record& day)
			{
				const auto  iso  = iso_day(day.day);
				auto* const line = add_tag(section, "div", "record-day-line");
				auto* const said = add_tag(line, "p", "record-day-visits");
				if(day.visits.empty())
				{
					ui::add_text(said, "No visits: every sign-in and sign-out on this day was set aside.");
					return;
				}
				for(std::size_t i = 0; i < day.visits.size(); ++i)
				{
					const auto& v       = day.visits[i];
					const auto  arrived = clock_time(v.arrived, m_zone, m_formats);
					const auto  text    = v.left.has_value()  ? arrived + " to " + clock_time(*v.left, m_zone, m_formats)
					                      : day.forgot_sign_out ? "Signed in " + arrived + ", never signed out"
					                                            : "Signed in " + arrived + ", still signed in";
					ui::add_text(said, i == 0 ? text : ", " + text, "record-visit");
				}

				const auto counted = std::chrono::duration_cast<std::chrono::minutes>(day.counted).count() > 0;
				Wt::WText* hours   = nullptr;
				if(day.forgot_sign_out)
				{
					hours = ui::add_text(line, counted ? format_hours(day.counted) + " + Unknown" : std::string{"Unknown"},
					                     "record-day-hours record-hours-unknown");
				}
				else if(day.open)
				{
					hours = ui::add_text(line, counted ? format_hours(day.counted) + " so far" : std::string{"Here now"},
					                     "record-day-hours");
				}
				else
				{
					hours = ui::add_text(line, format_hours(day.counted), "record-day-hours");
				}
				hours->setId("day-hours-" + iso);
			}

			void build_add_other()
			{
				auto* const section = add_tag(m_host, "section", "record-add-other");
				section->setId("record-add-other");
				add_heading(section, "h3", "Add a missing day");
				add_paragraph(section,
				              "For a day not listed above, such as one a student came in and never signed in at all.");
				section->addNew<ui::scripted_slot>(
				  [this](Wt::WContainerWidget* slot) {
					  auto* const press = slot->addNew<Wt::WPushButton>();
					  ui::set_plain_text(press, "Choose the day");
					  press->setId("add-missing-day");
					  press->setStyleClass("button button-secondary");
					  press->clicked().connect([this] { open_correction(std::nullopt); });
					  m_add_missing = press;
				  },
				  [this](Wt::WContainerWidget* slot) {
					  auto* const link = slot->addNew<Wt::WAnchor>(
					    Wt::WLink{Wt::LinkType::InternalPath, day_page_path(m_student, std::nullopt)});
					  ui::set_plain_text(link, "Choose the day");
					  link->setId("add-missing-day");
					  link->setStyleClass("button button-secondary");
				  });
			}

			// The popup, refilled for this use: "Correct <long date>", or
			// "Add a missing day" with its date field first.
			void open_correction(std::optional<year_month_day> day)
			{
				m_dialog->set_title(day.has_value() ? "Correct " + long_day(*day, m_formats)
				                                    : std::string{"Add a missing day"});
				auto* const content = m_dialog->content();
				content->clear();
				// One new div, so everything below it is written as HTML.
				auto* const holder = content->addNew<Wt::WContainerWidget>();
				m_dialog_status.attach(holder, "correct-dialog-summary", false);
				holder->addNew<correct_day>(
				  correct_day_context{.store         = m_store,
				                      .users         = m_users,
				                      .session       = m_session,
				                      .on_signed_out = m_on_signed_out,
				                      .formats       = m_formats,
				                      .zone          = m_zone,
				                      .now           = m_now,
				                      .student       = m_student,
				                      .name          = m_name},
				  day, !day.has_value(), correct_day_mode::popup, m_dialog_status,
				  [this](year_month_day changed, const std::string& announcement) { saved(changed, announcement); },
				  [this](year_month_day chosen) { m_dialog->set_title("Correct " + long_day(chosen, m_formats)); });
				m_dialog->open();
			}

			// A save in the popup went through: the day, the totals and the
			// calendar are drawn again with the list open, the popup closes,
			// and focus goes to that day's new "Correct this day" (the one
			// that opened it was rebuilt with the list).
			void saved(year_month_day day, const std::string& announcement)
			{
				m_days_open = true;
				build();
				if(const auto found = m_correct_buttons.find(day); found != m_correct_buttons.end())
				{
					m_dialog->return_focus_to(*found->second);
				}
				else if(m_add_missing != nullptr)
				{
					m_dialog->return_focus_to(*m_add_missing);
				}
				m_dialog->close();
				announce(announcement);
			}

			void build_log()
			{
				const auto  log     = m_store.log_for(m_student);
				auto* const section = ui::add_disclosure(m_host, "correction-log", "record-log",
				                                         "Corrections to this record (" +
				                                           std::to_string(log.size()) + ")",
				                                         false);
				if(log.empty())
				{
					add_paragraph(section, "Nobody has corrected this record.");
					return;
				}
				// Five columns are wider than a phone whatever the names, and
				// a <table>'s own overflow-x does nothing: the table scrolls
				// inside this box, which a keyboard can reach (it holds
				// nothing focusable) and a screen reader names.
				auto* const scroll = add_tag(section, "div", "record-log-scroll");
				scroll->setAttributeValue("tabindex", "0");
				scroll->setAttributeValue("role", "region");
				scroll->setAttributeValue("aria-label", "Corrections to this record, scrolls sideways");
				auto* const rows = add_table(scroll, "Corrections to " + m_name + "'s record, newest first",
				                             {"When", "By", "What", "Day", "Reason"});
				for(const auto& entry: log)
				{
					auto* const tr = add_row(rows);
					add_cell(tr, date_and_time(entry.at, m_zone, m_formats));
					add_cell(tr, person_name(m_users, entry.actor_id));
					add_cell(tr, entry.action == correction_action::added
					               ? "Added an entry at " + clock_time(entry.entry_at, m_zone, m_formats)
					               : "Set aside the " + clock_time(entry.entry_at, m_zone, m_formats) + " entry");
					add_cell(tr, long_day(entry.day, m_formats));
					add_cell(tr, entry.reason.empty() ? "None given" : entry.reason);
				}
			}

			attendance_db&            m_store;
			auth::user_db&            m_users;
			// The live session, by reference: refresh_actor writes through it
			// before every press is honoured.
			auth::session_data&       m_session;
			std::function<void()>     m_on_signed_out;
			std::function<void()>     m_refresh_notifications;
			// A copy: the screen is rebuilt on every navigation, and a saved
			// setting reaches the next one.
			display::date_format      m_formats;
			long long                 m_student;
			std::string               m_name;
			std::optional<range_text> m_range;
			// Whether "Show each day" is drawn open.
			bool                      m_days_open{false};
			now_fn                    m_now;
			const time_zone*          m_zone{nullptr};
			Wt::WContainerWidget*     m_host{nullptr};
			// The one popup (only for a holder of edit_attendance), and the
			// status its refusals are said on.
			ui::modal_dialog*         m_dialog{nullptr};
			status_region             m_dialog_status;
			// Each day's "Correct this day" as last drawn, for focus to go
			// back to after a save; and "Add a missing day"'s.
			std::map<year_month_day, Wt::WWidget*> m_correct_buttons;
			Wt::WWidget*              m_add_missing{nullptr};
		};
	} // namespace

	std::unique_ptr<Wt::WWidget> make_student_record_view(const render_context& ctx, const route& r, now_fn now)
	{
		if(ctx.attendance == nullptr || r.kind != screen_kind::record)
		{
			return nullptr;
		}
		// A student's record, or a former student's (their entries are kept
		// when their role changes, spec §2). Anyone else has no attendance
		// record at all, so the path is the ordinary 404 — not an empty page
		// a coach could start correcting an adult's attendance from.
		const auto user = ctx.users.find_user_by_id(r.student_id);
		if(!user.has_value() ||
		   (user->user_role != auth::role::student && !ctx.attendance->has_entries(r.student_id)))
		{
			return nullptr;
		}
		return std::make_unique<record_screen>(ctx, r, std::move(now), person_name(ctx.users, r.student_id));
	}
} // namespace attendance
