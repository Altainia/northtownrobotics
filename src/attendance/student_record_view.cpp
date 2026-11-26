#include "attendance/student_record_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <functional>
#include <map>
#include <set>
#include <string>

#include "admin/revocation.hpp"
#include "attendance/attendance_db.hpp"
#include "auth/capability.hpp"
#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "text.hpp"
#include "widgets/form_field.hpp"
#include "widgets/ui_text.hpp"

namespace attendance
{
	std::vector<day_record> record_days(attendance_db& store, long long user_id, year_month_day first,
	                                    year_month_day last, sys_seconds now, const time_zone* zone)
	{
		const auto from = day_bounds(first, zone).first;
		const auto to   = day_bounds(last, zone).second;
		return derive_days(store.entries_for(user_id, from, to), now, zone);
	}

	std::string day_anchor(year_month_day day) { return "day-" + iso_day(day); }

	std::string forgotten_sign_out_sentence(year_month_day day)
	{
		const std::chrono::sys_days d{day};
		return std::format("You didn't sign out on {:%A} {} {:%B}. Ask a coach to add your departure time.", d,
		                   static_cast<unsigned>(day.day()), d);
	}

	std::vector<attendance_notice> bell_notices(attendance_db& store, const auth::session_data& session,
	                                            long long owner_id, sys_seconds now)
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
			                                .sentence = forgotten_sign_out_sentence(day),
			                                .href     = record_path(owner_id) + "#" + day_anchor(day)});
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

		constexpr int max_reason_field = 200;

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

		std::string text_of(const form_field& field)
		{
			return text::trim_copy(field.control->valueText().toUTF8());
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

		// The fields of one "Add an entry" form.
		struct add_form
		{
			form_field date;
			form_field time;
			form_field reason;
		};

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
			  m_student{r.student_id},
			  m_name{std::move(name)},
			  m_range{r.range},
			  m_now{std::move(now)}
			{
				m_host = body()->addNew<Wt::WContainerWidget>();
				build();
			}

		private:
			bool own_record() const
			{
				return m_session.logged_in && m_session.user_id == m_student && !may_view_team(m_session);
			}

			// What decides whether the controls are drawn. Never what decides
			// whether a press is honoured: see may_correct_now.
			bool shows_controls() const
			{
				return m_session.logged_in && m_session.user_id != m_student &&
				       auth::can(m_session.capabilities, auth::capability::edit_attendance);
			}

			void build()
			{
				m_host->clear();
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
				const auto range = resolve_range(m_range, now, m_zone);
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
				auto days = derive_days(entries, now, m_zone);
				const auto total = sum(days);
				if(own_record())
				{
					mark_seen(days);
				}

				auto* const totals = add_tag(m_host, "ul", "record-totals");
				totals->setId("record-totals");
				const auto total_line = [totals](const std::string& label, const std::string& value,
				                                 const std::string& id) {
					auto* const li = add_tag(totals, "li");
					ui::add_text(li, label + ": ");
					ui::add_text(li, value)->setId(id);
				};
				total_line("Total hours", total_hours_text(total.hours, total.unknown_days), "record-hours");
				total_line("Days attended", std::to_string(total.days), "record-days");
				total_line("Days with unknown hours", std::to_string(total.unknown_days), "record-unknown");

				if(days.empty())
				{
					add_paragraph(m_host, "No attendance entries in " + range.label + ".")->setId("record-empty");
				}
				std::ranges::reverse(days);
				for(const auto& day: days)
				{
					build_day(day, entries, reasons);
				}

				if(shows_controls())
				{
					build_add_other();
					build_log();
				}
			}

			// The student has now seen every forgotten sign-out this page
			// shows (spec §6): their bell's notice for each day is cleared.
			// Opening a notice lands here, on the season, which holds every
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

			void build_day(const day_record&                     day,
			               const std::vector<entry_view>&        all,
			               const std::map<long long, std::string>& reasons)
			{
				auto* const section = add_tag(m_host, "section", "record-day");
				section->setId(day_anchor(day.day));
				add_heading(section, "h3", long_day(day.day));

				std::string summary;
				if(day.visits.empty())
				{
					summary = "No visits: every entry on this day was set aside.";
				}
				else
				{
					if(day.counted.count() > 0 || (!day.forgot_sign_out && !day.open))
					{
						summary = format_hours(day.counted);
					}
					if(day.forgot_sign_out)
					{
						summary += summary.empty() ? "unknown hours" : ", and unknown hours";
					}
					if(day.open)
					{
						summary += summary.empty() ? "still signed in" : ", and still signed in";
					}
				}
				add_paragraph(section, summary, "record-day-summary");

				if(!day.visits.empty())
				{
					auto* const visits = add_tag(section, "ul", "record-visits");
					for(const auto& v: day.visits)
					{
						std::string line = clock_time(v.arrived, m_zone);
						if(v.left.has_value())
						{
							line += " to " + clock_time(*v.left, m_zone) + ", " + format_hours(*v.left - v.arrived);
						}
						else if(day.forgot_sign_out)
						{
							line = "Arrived " + line + ", forgot to sign out: unknown hours";
						}
						else
						{
							line = "Arrived " + line + ", still signed in";
						}
						ui::add_text(add_tag(visits, "li", "record-visit"), line);
					}
				}

				// Every entry on the day, as recorded. Which ones count is the
				// derivation's call: a set-aside one never does, and a second
				// press within a minute is ignored.
				const auto [start, end] = day_bounds(day.day, m_zone);
				std::set<long long> counted;
				for(const auto& c: counting_entries(day.day, all, m_zone))
				{
					counted.insert(c.id);
				}
				add_heading(section, "h4", "Entries");
				auto* const list = add_tag(section, "ul", "record-entries");
				for(const auto& e: all)
				{
					if(e.at < start || e.at >= end)
					{
						continue;
					}
					auto* const li = add_tag(list, "li", "record-entry");
					li->setId("entry-" + std::to_string(e.id));
					const auto what =
					  clock_time(e.at, m_zone) + (e.terminal ? ", from the door terminal" : ", added by a coach");
					if(e.voided)
					{
						// Struck through, and the words say it too: <del> is
						// silent in most screen readers.
						ui::add_tagged(li, "del", what)->setInline(true);
						const auto reason = reasons.find(e.id);
						ui::add_text(li, " Set aside: " + (reason != reasons.end() ? reason->second : std::string{}),
						             "record-set-aside");
						continue;
					}
					ui::add_text(li, what);
					if(!counted.contains(e.id))
					{
						ui::add_text(li, ". Not counted: pressed again within a minute of the entry before.");
					}
					if(shows_controls())
					{
						build_set_aside(li, e);
					}
				}

				if(shows_controls())
				{
					build_add(section, day.day);
				}
			}

			void build_set_aside(Wt::WContainerWidget* li, const entry_view& e)
			{
				const auto  id   = std::to_string(e.id);
				const auto  time = clock_time(e.at, m_zone);
				auto* const form = add_tag(li, "div", "record-set-aside-form");
				const auto  reason =
				  add_form_field(form, "void-reason-" + id, "Reason for setting aside the " + time + " entry",
				                 line("", "", max_reason_field), false);
				auto* const button = form->addNew<Wt::WPushButton>("Set aside");
				button->setId("void-" + id);
				button->setStyleClass("button button-secondary");
				// The page is one form without JavaScript: no other field's
				// browser validation may stop this press.
				button->setAttributeValue("formnovalidate", "formnovalidate");
				button->clicked().connect([this, entry = e, reason] { set_aside_now(entry, reason); });
			}

			add_form add_fields(Wt::WContainerWidget* parent, const std::string& prefix,
			                    std::optional<year_month_day> day)
			{
				add_form f;
				f.date = add_form_field(parent, prefix + "-date", "Date (year-month-day)",
				                        line("date", day.has_value() ? iso_day(*day) : std::string{}), false);
				f.time = add_form_field(parent, prefix + "-time", "Time, on the 24-hour clock (hours:minutes)",
				                        line("time", ""), false);
				f.reason = add_form_field(parent, prefix + "-reason", "Reason (optional)", line("", "", max_reason_field),
				                          false);
				return f;
			}

			void build_add(Wt::WContainerWidget* section, year_month_day day)
			{
				const auto  prefix = "add-" + iso_day(day);
				auto* const set    = add_tag(section, "fieldset", "record-add");
				ui::add_tagged(set, "legend", "Add an entry on " + long_day(day));
				const auto fields = add_fields(set, prefix, day);
				auto* const button = set->addNew<Wt::WPushButton>("Add an entry");
				button->setId(prefix);
				button->setStyleClass("button button-secondary");
				// The page is one form without JavaScript: no other field's
				// browser validation may stop this press.
				button->setAttributeValue("formnovalidate", "formnovalidate");
				button->clicked().connect([this, fields, day] { add_now(fields, day); });
			}

			void build_add_other()
			{
				auto* const section = add_tag(m_host, "section", "record-add-other");
				add_heading(section, "h3", "Add an entry on another day");
				add_paragraph(section,
				              "For a day not listed above, such as one a student came in and never signed in at all.");
				const auto fields = add_fields(section, "add-other", std::nullopt);
				auto* const button = section->addNew<Wt::WPushButton>("Add an entry");
				button->setId("add-other");
				button->setStyleClass("button button-secondary");
				// The page is one form without JavaScript: no other field's
				// browser validation may stop this press.
				button->setAttributeValue("formnovalidate", "formnovalidate");
				button->clicked().connect([this, fields] { add_now(fields, std::nullopt); });
			}

			void build_log()
			{
				auto* const section = add_tag(m_host, "section", "record-log");
				section->setId("correction-log");
				add_heading(section, "h2", "Corrections");
				const auto log = m_store.log_for(m_student);
				if(log.empty())
				{
					add_paragraph(section, "Nobody has corrected this record.");
					return;
				}
				auto* const rows = add_table(section, "Corrections to " + m_name + "'s record, newest first",
				                             {"When", "By", "What", "Day", "Reason"});
				for(const auto& entry: log)
				{
					auto* const tr = add_row(rows);
					const auto  at = local_day(entry.at, m_zone);
					add_cell(tr, short_day(at) + ", " + clock_time(entry.at, m_zone));
					add_cell(tr, person_name(m_users, entry.actor_id));
					add_cell(tr, entry.action == correction_action::added
					               ? "Added an entry at " + clock_time(entry.entry_at, m_zone)
					               : "Set aside the " + clock_time(entry.entry_at, m_zone) + " entry");
					add_cell(tr, long_day(entry.day));
					add_cell(tr, entry.reason.empty() ? "None given" : entry.reason);
				}
			}

			// Re-reads the actor and answers whether they may correct
			// attendance now; when not, redraws (the controls go) and says why.
			// attendance_db asks again inside the write: this is what gives
			// the person a sentence, that is what holds.
			bool may_correct_now(const std::string& what_did_not_happen)
			{
				const auto actor = admin::refresh_actor(m_users, m_session, m_on_signed_out);
				if(actor == admin::actor_state::present &&
				   auth::can(m_session.capabilities, auth::capability::edit_attendance) && m_session.user_id != m_student)
				{
					return true;
				}
				build();
				report(actor == admin::actor_state::signed_out
				         ? admin::signed_out_message(what_did_not_happen)
				         : admin::access_changed_message(what_did_not_happen, "correct attendance"));
				return false;
			}

			void add_now(const add_form& fields, std::optional<year_month_day> day)
			{
				const auto date_text   = text_of(fields.date);
				const auto time_text   = text_of(fields.time);
				const auto reason_text = text_of(fields.reason);
				if(!may_correct_now("added"))
				{
					return;
				}
				clear_field_error(fields.date);
				clear_field_error(fields.time);
				clear_field_error(fields.reason);
				const auto refuse = [this](const form_field& field, const std::string& error,
				                           const std::string& sentence) {
					set_field_error(field, error);
					report("Nothing was added: " + sentence);
					field.control->setFocus();
				};

				const auto date = parse_iso_day(date_text);
				if(!date.has_value())
				{
					refuse(fields.date, "Write the date as year-month-day, such as 2026-11-20.",
					       "the date is not one.");
					return;
				}
				const auto time = parse_clock(time_text);
				if(!time.has_value())
				{
					refuse(fields.time, "Write the time as hours:minutes on the 24-hour clock, such as 18:30.",
					       "the time is not one.");
					return;
				}
				const auto at = resolve_local(*date, *time, m_zone);
				if(!at.has_value())
				{
					refuse(fields.time,
					       time_text + " does not exist on " + long_day(*date) + ": the clocks went forward past it.",
					       "that time does not exist on that day.");
					return;
				}
				if(day.has_value())
				{
					const auto [start, end] = day_bounds(*day, m_zone);
					if(*at < start || *at >= end)
					{
						refuse(fields.date, "This form adds to " + long_day(*day) + " only.",
						       time_text + " on " + long_day(*date) + " is not on " + long_day(*day) +
						         ". To add an entry on another day, use Add an entry on another day, below.");
						return;
					}
				}
				if(*at > now_from(m_now))
				{
					refuse(fields.time, "Give a time that has already happened.", "that time has not happened yet.");
					return;
				}
				if(reason_text.size() > max_reason_length)
				{
					refuse(fields.reason, "Keep the reason under " + std::to_string(max_reason_length) + " characters.",
					       "the reason is too long.");
					return;
				}

				const auto id = m_store.add_correction(m_session.user_id, m_student, *at, reason_text);
				build();
				if(id == 0)
				{
					report(m_users.is_attendance_editor(m_session.user_id)
					         ? std::string{"Nothing was added. Please try again."}
					         : admin::access_changed_message("added", "correct attendance"));
					return;
				}
				announce("Added an entry at " + clock_time(*at, m_zone) + " on " + long_day(local_day(*at, m_zone)) +
				         ".");
			}

			void set_aside_now(const entry_view& entry, const form_field& reason)
			{
				const auto why = text_of(reason);
				if(!may_correct_now("set aside"))
				{
					return;
				}
				clear_field_error(reason);
				if(why.empty() || why.size() > max_reason_length)
				{
					set_field_error(reason, why.empty() ? "Say why this entry is being set aside."
					                                    : "Keep the reason under " +
					                                        std::to_string(max_reason_length) + " characters.");
					report("Nothing was set aside: " +
					       std::string{why.empty() ? "a reason is needed." : "the reason is too long."});
					reason.control->setFocus();
					return;
				}

				const bool done = m_store.void_entry(m_session.user_id, entry.id, why);
				build();
				if(!done)
				{
					report(m_users.is_attendance_editor(m_session.user_id)
					         ? std::string{"Nothing was set aside: that entry was already set aside."}
					         : admin::access_changed_message("set aside", "correct attendance"));
					return;
				}
				announce("Set aside the " + clock_time(entry.at, m_zone) + " entry on " +
				         long_day(local_day(entry.at, m_zone)) + ".");
			}

			attendance_db&            m_store;
			auth::user_db&            m_users;
			// The live session, by reference: refresh_actor writes through it
			// before every press is honoured.
			auth::session_data&       m_session;
			std::function<void()>     m_on_signed_out;
			std::function<void()>     m_refresh_notifications;
			long long                 m_student;
			std::string               m_name;
			std::optional<range_text> m_range;
			now_fn                    m_now;
			const time_zone*          m_zone{nullptr};
			Wt::WContainerWidget*     m_host{nullptr};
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
