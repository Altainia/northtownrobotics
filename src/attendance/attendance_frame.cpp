#include "attendance/attendance_frame.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>

#include "auth/display_name.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/form_field.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace attendance
{
	sys_seconds now_from(const now_fn& now)
	{
		return now ? now() : std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::system_clock::now());
	}

	std::string format_hours(std::chrono::seconds length)
	{
		const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(length).count();
		const auto h       = minutes / 60;
		const auto m       = minutes % 60;
		if(h == 0)
		{
			return std::to_string(m) + " min";
		}
		if(m == 0)
		{
			return std::to_string(h) + " h";
		}
		return std::to_string(h) + " h " + std::to_string(m) + " min";
	}

	std::string total_hours_text(std::chrono::seconds hours, int unknown_days)
	{
		if(std::chrono::duration_cast<std::chrono::minutes>(hours).count() == 0 && unknown_days > 0)
		{
			return "None known";
		}
		return format_hours(hours);
	}

	namespace
	{
		std::chrono::seconds since_local_midnight(sys_seconds at, const time_zone* zone)
		{
			const auto local = zone->to_local(at);
			return local - std::chrono::floor<std::chrono::days>(local);
		}
	} // namespace

	std::string clock_time(sys_seconds at, const time_zone* zone, const display::date_format& formats)
	{
		return display::clock(since_local_midnight(at, zone), formats);
	}

	std::string date_and_time(sys_seconds at, const time_zone* zone, const display::date_format& formats)
	{
		return display::date_time(local_day(at, zone), since_local_midnight(at, zone), formats);
	}

	std::string person_name(auth::user_db& users, long long user_id)
	{
		const auto user = users.find_user_by_id(user_id);
		if(!user.has_value())
		{
			return std::string{auth::removed_member_name};
		}
		return auth::name_or_username(user->display_name, user->username);
	}

	Wt::WAnchor* add_row_header_link(Wt::WContainerWidget* row, const std::string& path, const std::string& label)
	{
		auto* const cell = row->addNew<Wt::WContainerWidget>();
		cell->setHtmlTagName("th");
		cell->setAttributeValue("scope", "row");
		auto* const link = cell->addNew<Wt::WAnchor>(ui::page_link(path));
		ui::set_plain_text(link, label);
		return link;
	}

	Wt::WAnchor* add_view_tabs(Wt::WContainerWidget* parent, std::string_view aria_label,
	                           const std::vector<view_tab>& tabs)
	{
		Wt::WAnchor* current = nullptr;

		auto* const navigation = parent->addNew<Wt::WContainerWidget>();
		navigation->setHtmlTagName("nav");
		navigation->setStyleClass("admin-nav");
		navigation->setAttributeValue("aria-label", Wt::WString::fromUTF8(std::string{aria_label}));
		auto* const list = navigation->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		for(const auto& tab: tabs)
		{
			auto* const li = list->addNew<Wt::WContainerWidget>();
			li->setHtmlTagName("li");
			// A page link (a new tab, a bookmark, no ?wtd=) that a plain
			// click follows in place, so the page keeps its scroll; an
			// internal-path link would put it back at the top.
			auto* const link = li->addNew<Wt::WAnchor>(ui::page_link(tab.path));
			link->setId(tab.id);
			ui::in_session(link, tab.path);
			ui::set_plain_text(link, tab.label);
			// The bold width reserved by _admin.scss's ::after.
			link->setAttributeValue("data-label", Wt::WString::fromUTF8(tab.label));
			if(tab.current)
			{
				link->setAttributeValue("aria-current", "page");
				link->addStyleClass("is-active");
				current = link;
			}
		}
		return current;
	}

	attendance_frame::attendance_frame(tab current, const std::optional<range_text>& range,
	                                   const std::string& status_id)
	{
		setStyleClass("admin attendance");

		// The page's only <h1>, here so no screen can forget it or add a
		// second.
		ui::add_heading(this, "h1", "Attendance", "admin-title");

		if(current != tab::none)
		{
			m_current_tab = add_view_tabs(
			  this, "Attendance views",
			  {{"attendance-tab-students", "Students", table_path(range), current == tab::students},
			   {"attendance-tab-by-day", "Team by day", by_day_path(range), current == tab::by_day},
			   // A schedule has its own span, so no range is carried here.
			   {"attendance-tab-schedules", "Schedules", std::string{schedules_root}, current == tab::schedules}});
		}

		m_body = addNew<Wt::WContainerWidget>();
		m_body->setStyleClass("admin-body");
		m_status.attach(m_body, status_id + "-summary");
	}

	void attendance_frame::set_sub_tabs_drawn(bool drawn)
	{
		if(m_current_tab != nullptr)
		{
			m_current_tab->setAttributeValue("aria-current", drawn ? "true" : "page");
		}
	}

	void add_no_zone(Wt::WContainerWidget* parent)
	{
		ui::add_paragraph(parent,
		                  "Attendance cannot be shown until " + std::string{timezone_setting} +
		                    " is set to the team's time zone, as an IANA name such as America/Chicago. Days are "
		                    "counted in that zone, so nothing is shown in its place.",
		                  "delete-warning")
		  ->setId("attendance-no-zone");
	}

	Wt::WAnchor* add_range_form(Wt::WContainerWidget* parent, const resolved_range& range, status_region& status,
	                            std::function<std::string(const std::optional<range_text>&)> path_for)
	{
		if(range.problem.has_value())
		{
			ui::add_paragraph(parent, *range.problem, "delete-warning")->setId("attendance-range-problem");
		}

		auto* const form = parent->addNew<Wt::WContainerWidget>();
		form->setStyleClass("attendance-range");
		ui::add_paragraph(form, "Showing " + range.label + ".")->setId("attendance-range-label");

		// Not `required`: without JavaScript the whole page is one form, and
		// an empty required field would block every other button on it.
		const auto date_field = [form](const std::string& id, const std::string& label, year_month_day value) {
			auto edit = std::make_unique<Wt::WLineEdit>();
			edit->setAttributeValue("type", "date");
			edit->setPlaceholderText("YYYY-MM-DD");
			edit->setText(iso_day(value));
			return add_form_field(form, id, label, std::move(edit), false);
		};
		const auto from = date_field("range-from", "From", range.first);
		const auto to   = date_field("range-to", "To", range.last);

		auto* const show = ui::add_button(form, "Show", ui::button_kind::primary, "range-show");
		// The page is one form without JavaScript: no other field's browser
		// validation may stop this press.
		show->setAttributeValue("formnovalidate", "formnovalidate");
		show->clicked().connect([from, to, &status, path_for] {
			clear_field_error(from);
			clear_field_error(to);
			const auto first = parse_iso_day(text::trim_copy(from.control->valueText().toUTF8()));
			const auto last  = parse_iso_day(text::trim_copy(to.control->valueText().toUTF8()));
			if(!first.has_value() || !last.has_value())
			{
				const auto& bad = first.has_value() ? to : from;
				set_field_error(bad, "Write the date as year-month-day, such as 2026-09-01.");
				status.report("Nothing changed: both dates must be real dates, written as year-month-day.");
				bad.control->setFocus();
				return;
			}
			if(std::chrono::sys_days{*last} < std::chrono::sys_days{*first})
			{
				set_field_error(to, "The range must end on or after the day it starts.");
				status.report("Nothing changed: that range ends before it starts.");
				to.control->setFocus();
				return;
			}
			if(range_too_long(*first, *last))
			{
				set_field_error(to, "The range can be at most four years long.");
				status.report("Nothing changed: that range is longer than four years.");
				to.control->setFocus();
				return;
			}
			Wt::WApplication::instance()->setInternalPath(
			  path_for(range_text{.from = iso_day(*first), .to = iso_day(*last)}), true);
		});

		if(!range.season)
		{
			const auto  season_path = path_for(std::nullopt);
			auto* const season      = form->addNew<Wt::WAnchor>(ui::page_link(season_path));
			season->setId("range-season");
			// In place, keeping the scroll. The season has no "Show this
			// school year", so focus goes to the sentence saying what is shown.
			ui::in_session(season, season_path, "attendance-range-label");
			ui::set_plain_text(season, "Show this school year");
			return season;
		}
		return nullptr;
	}
} // namespace attendance
