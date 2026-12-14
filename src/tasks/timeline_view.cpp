#include "timeline_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WEnvironment.h>
#include <Wt/WEvent.h>
#include <Wt/WText.h>

#include <chrono>
#include <memory>
#include <string>
#include <utility>

#include "auth/capability.hpp"
#include "auth/display_name.hpp"
#include "tasks/task_editor.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/focus.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		Wt::WContainerWidget* add_tag(Wt::WContainerWidget* parent, const std::string& tag, const std::string& style)
		{
			auto* const element = parent->addNew<Wt::WContainerWidget>();
			element->setHtmlTagName(tag);
			if(!style.empty())
			{
				element->setStyleClass(style);
			}
			return element;
		}

		// A link to one of the timeline's own views: a page link (no ?wtd=,
		// works without JavaScript and in a new tab) that, on a plain click
		// with JavaScript, changes the view in this session without moving
		// the reader to the top; focus comes back to the pressed link by its
		// id, or to Today when the update removed it.
		Wt::WAnchor* add_view_link(Wt::WContainerWidget* parent, const timeline_spec& spec, const std::string& label,
		                           const std::string& id)
		{
			const auto  path = timeline_path(spec);
			auto* const link = parent->addNew<Wt::WAnchor>(ui::page_link(path));
			ui::set_plain_text(link, label);
			link->setId(id);
			ui::in_session(link, path, "timeline-today");
			return link;
		}

		// A chip: the one in force is marked, for sight and for a screen
		// reader both.
		void style_chip(Wt::WAnchor* link, bool current)
		{
			ui::style_as_filter_chip(link, current);
			if(current)
			{
				link->setAttributeValue("aria-current", "page");
			}
		}

		std::chrono::year_month_day day_of(const Wt::WDate& date)
		{
			return ui::calendar_day(date);
		}

		std::string caption_suffix(const timeline_filter& filter, const std::string& person_name)
		{
			switch(filter.who)
			{
			case timeline_filter::mine:
				return ", your tasks";
			case timeline_filter::unassigned:
				return ", unassigned tasks";
			case timeline_filter::person:
				return ", " + person_name + "'s tasks";
			case timeline_filter::all:
				break;
			}
			return {};
		}
	} // namespace

	timeline_view::timeline_view(task_db& db, auth::user_db& users, ui::actor_check check, long long viewer_id,
	                             timeline_options options):
	  m_db{db}, m_users{users}, m_check{std::move(check)}, m_viewer_id{viewer_id}, m_options{std::move(options)}
	{
		setStyleClass("timeline-view");

		// Today in the team's zone, never the server's local date: late in
		// the team's evening the two are different days.
		m_today = m_options.today.value_or(today_in(m_options.zone));
		if(m_options.spec.from.has_value())
		{
			const auto& from = *m_options.spec.from;
			m_from = Wt::WDate{static_cast<int>(from.year()), static_cast<int>(static_cast<unsigned>(from.month())),
			                   static_cast<int>(static_cast<unsigned>(from.day()))};
		}
		else
		{
			m_from = week_start(m_today);
		}

		// Whom the select offers, and whose name a person view's caption
		// carries: the board's users as they stand now. render_tasks_screen
		// answers the 404 for an id not among them; one constructed directly
		// with such an id says "a removed member".
		const auto board_users =
		  m_users.list_users_with_capability(auth::actor::user(m_viewer_id), auth::capability::use_task_board);
		if(m_options.spec.filter.who == timeline_filter::person)
		{
			m_person_name = std::string{auth::removed_member_name};
			for(const auto& holder: board_users)
			{
				if(holder.id == m_options.spec.filter.person_id)
				{
					m_person_name = holder.display_name;
				}
			}
		}

		// A live region created once and never rebuilt, for the quick look's
		// "… was archived." and "… is no longer on the timeline.".
		m_status.attach(this, "timeline-summary");

		build_controls(board_users);

		m_region = addNew<Wt::WContainerWidget>();
		m_region->setStyleClass("timeline-region");

		// The quick look's popup, built once with the screen: a <dialog> is
		// not a tag Wt can create in an Ajax update (DomElement.C), so it
		// must not be rebuilt with the table.
		m_dialog = addNew<ui::modal_dialog>("timeline-dialog", "Task");
		m_dialog->set_wide(true);
		// The quick look's confirmations ("Revert changes…", a comment's
		// Delete), built with the screen for the same reason, and opened
		// over the quick look. After the dialog: the question's close puts
		// focus back in the editor, and must run after the editor's own
		// changes in the same update (widgets' scripts run in tree order).
		m_confirm    = addNew<ui::confirm_popup>("timeline-confirm");
		m_quick_look = std::make_unique<quick_look>(
		  *m_dialog,
		  quick_look_deps{.db        = m_db,
		                  .users     = m_users,
		                  .check     = m_check,
		                  .viewer_id = m_viewer_id,
		                  .media_dir = m_options.media_dir,
		                  .site_url  = m_options.site_url,
		                  .formats   = m_options.formats,
		                  .zone      = m_options.zone,
		                  .on_viewed = m_options.on_viewed,
		                  .confirm   = m_confirm},
		  quick_look_host{
		    .where    = "timeline",
		    .redraw   = [this] { redraw(); },
		    .link_for = [this](long long task_id) -> Wt::WWidget* {
			    const auto found = m_name_links.find(task_id);
			    return found == m_name_links.end() ? nullptr : found->second;
		    },
		    // A task whose dates or people moved it off this view has no name
		    // to return to: Today, which every view has.
		    .fallback_focus = [this]() -> const Wt::WWidget& { return *m_today_link; },
		    .announce       = [this](const std::string& words) { m_status.announce(words); },
		    .alert          = [this](const std::string& words) { m_status.alert(words); },
		    .held           = {},
		    // A task deleted outright is named as this view last drew it.
		    .known_title = [this](long long task_id) -> std::optional<std::string> {
			    const auto found = m_titles.find(task_id);
			    return found == m_titles.end() ? std::nullopt : std::optional{found->second};
		    },
		    .focused = {},
		  });

		redraw();
	}

	// Out of line: quick_look is complete here.
	timeline_view::~timeline_view() = default;

	void timeline_view::open_quick_look_for_test(long long task_id)
	{
		m_quick_look->open(task_id);
	}

	task_editor* timeline_view::quick_look_for_test() const
	{
		return m_quick_look->editor();
	}

	void timeline_view::close_dialog_for_test()
	{
		m_dialog->browser_closed().emit(m_dialog->open_serial());
	}

	const std::string& timeline_view::focus_returned_to_for_test() const
	{
		return m_quick_look->focus_returned_to_for_test();
	}

	void timeline_view::build_controls(const std::vector<auth::capability_holder>& board_users)
	{
		const auto& spec     = m_options.spec;
		auto* const controls = add_tag(this, "div", "timeline-controls");

		// Previous / Today / Next: by the window's length from its first day;
		// Today drops the date, so it is this week's Monday whenever followed.
		auto* const steps = add_tag(controls, "div", "timeline-steps");
		auto        moved = [&](int by) {
      timeline_spec next = spec;
      next.from          = day_of(m_from.addDays(by));
      return next;
		};
		ui::style_as_button(add_view_link(steps, moved(-spec.days), "Previous", "timeline-previous"),
		                    ui::button_kind::secondary);
		timeline_spec today = spec;
		today.from.reset();
		m_today_link = add_view_link(steps, today, "Today", "timeline-today");
		ui::style_as_button(m_today_link, ui::button_kind::secondary);
		ui::style_as_button(add_view_link(steps, moved(spec.days), "Next", "timeline-next"),
		                    ui::button_kind::secondary);

		// The window's length: links, the current one marked. No Apply.
		auto* const window = add_tag(controls, "div", "timeline-window");
		window->setAttributeValue("role", "group");
		window->setAttributeValue("aria-labelledby", "timeline-window-label");
		ui::add_text(window, "Window", "timeline-controls-label")->setId("timeline-window-label");
		auto* const sizes = add_tag(window, "ul", "timeline-chips");
		for(const auto days: timeline_window_sizes)
		{
			timeline_spec sized = spec;
			sized.days          = days;
			auto* const item    = add_tag(sizes, "li", "");
			auto* const link =
			  add_view_link(item, sized, std::to_string(days) + " days", "timeline-days-" + std::to_string(days));
			style_chip(link, days == spec.days);
		}

		// Whose tasks: chips keeping the window, then anyone else by name.
		auto* const whose = add_tag(controls, "div", "timeline-whose");
		whose->setAttributeValue("role", "group");
		whose->setAttributeValue("aria-labelledby", "timeline-whose-label");
		ui::add_text(whose, "Whose", "timeline-controls-label")->setId("timeline-whose-label");
		auto* const chips = add_tag(whose, "ul", "timeline-chips");
		const auto  chip  = [&](enum timeline_filter::who who, const std::string& label, const std::string& id) {
      timeline_spec filtered = spec;
      filtered.filter        = {who, 0};
      auto* const item       = add_tag(chips, "li", "");
      auto* const link       = add_view_link(item, filtered, label, "timeline-who-" + id);
      style_chip(link, who == spec.filter.who);
		};
		chip(timeline_filter::all, "Everyone", "all");
		chip(timeline_filter::mine, "Mine", "mine");
		chip(timeline_filter::unassigned, "Unassigned", "unassigned");

		auto* const person_box = add_tag(whose, "div", "timeline-person");
		auto* const select     = person_box->addNew<Wt::WComboBox>();
		select->setId("timeline-person");
		// Named by the group's own label: "Whose", then the choice.
		select->setAttributeValue("aria-labelledby", "timeline-whose-label");
		auto ids = std::make_shared<std::vector<long long>>();
		select->addItem(Wt::WString::fromUTF8("Someone else…"));
		ids->push_back(0);
		for(const auto& holder: board_users)
		{
			select->addItem(Wt::WString::fromUTF8(holder.display_name));
			ids->push_back(holder.id);
			if(spec.filter.who == timeline_filter::person && spec.filter.person_id == holder.id)
			{
				select->setCurrentIndex(static_cast<int>(ids->size()) - 1);
			}
		}

		// Show, for everyone, as the board's type filter has Apply: a select
		// that navigated on change would redraw the timeline on every arrow
		// key (Chrome and Firefox fire change per step), dropping a keyboard
		// user's place (WCAG 3.2.2).
		auto* const show = ui::add_button(person_box, "Show", ui::button_kind::secondary, "timeline-person-show");
		show->clicked().connect([this, select, ids] {
			const auto index = select->currentIndex();
			if(index <= 0 || static_cast<std::size_t>(index) >= ids->size())
			{
				return;
			}
			show_person((*ids)[static_cast<std::size_t>(index)]);
		});
	}

	void timeline_view::show_person(long long person_id)
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		timeline_spec next = m_options.spec;
		// Oneself is Mine: /person/<own id> is not a second spelling of it
		// that the select would hand out.
		next.filter      = person_id == m_viewer_id ? timeline_filter{timeline_filter::mine, 0}
		                                            : timeline_filter{timeline_filter::person, person_id};
		const auto  path = timeline_path(next);
		auto* const app  = Wt::WApplication::instance();
		if(app->environment().ajax())
		{
			app->setInternalPath(path, true);
			// The redraw removed the pressed Show: focus its successor, not
			// whatever Wt.js's focus history holds. Not when handle_path found
			// the sign-in ended and already sent the tab to /members (the
			// path no longer being this one is how that shows here).
			if(app->internalPath() == path)
			{
				ui::focus_in_place({"timeline-person-show", "timeline-today"});
			}
		}
		else
		{
			// A form post: a redirect, so the address bar (and a bookmark of
			// it) names the view the timeline now shows. Absolute: bookmarkUrl
			// is relative to this page, as deep as /tasks/timeline/mine/from/
			// <date>/days/7, and resolved against it lands on the 404.
			app->redirect(app->makeAbsoluteUrl(ui::bookmark_url(path)));
		}
	}

	void timeline_view::redraw()
	{
		// Again at each redraw (a quick look's close, a vanished task): a
		// page left open past midnight marks the new day, not the one it was
		// built on. The window itself stays the one its path names.
		if(!m_options.today.has_value())
		{
			m_today = today_in(m_options.zone);
		}
		m_region->clear();
		m_name_links.clear();
		m_titles.clear();
		// One new container, so everything below it is written as HTML in an
		// Ajax update (the quick look's close redraws here).
		auto* const region = m_region->addNew<Wt::WContainerWidget>();

		const int  days       = m_options.spec.days;
		const auto window_end = m_from.addDays(days - 1);
		const auto layout     = layout_timeline(m_db.list_tasks(/*include_archived=*/false), m_db.list_types(), m_from,
		                                        days, m_options.spec.filter, m_viewer_id, m_today);

		// One column per day: wider than a phone at thirty days. It scrolls
		// inside its own region, never the page (a <table>'s own overflow-x
		// does nothing).
		Wt::WContainerWidget* header_row = nullptr;
		auto* const           first_body = ui::add_scrolling_table(
      region,
      "Timeline, " + display::date_range(day_of(m_from), day_of(window_end), m_options.formats) +
        caption_suffix(m_options.spec.filter, m_person_name),
      &header_row, "timeline-table");
		auto* const table = dynamic_cast<Wt::WContainerWidget*>(first_body->parent());
		// Each type is its own <tbody>; the empty one add_table made goes.
		table->removeWidget(first_body);

		// Explicit roles throughout: the narrow layout changes every
		// element's display, and in some browsers that drops the implicit
		// ones.
		table->setAttributeValue("role", "table");
		std::string style = "--days: " + std::to_string(days);
		if(layout.today_column.has_value())
		{
			style += "; --today-column: " + std::to_string(*layout.today_column);
		}
		table->setAttributeValue("style", style);

		dynamic_cast<Wt::WContainerWidget*>(header_row->parent())->setAttributeValue("role", "rowgroup");
		header_row->setAttributeValue("role", "row");

		auto* const task_head = add_tag(header_row, "th", "timeline-task-head");
		task_head->setAttributeValue("scope", "col");
		task_head->setAttributeValue("role", "columnheader");
		ui::add_text(task_head, "Task");

		for(int day = 0; day < days; ++day)
		{
			const auto  date = day_of(m_from.addDays(day));
			auto* const cell = add_tag(header_row, "th", "timeline-day");
			cell->setAttributeValue("scope", "col");
			cell->setAttributeValue("role", "columnheader");
			if(layout.today_column == day)
			{
				cell->addStyleClass("timeline-today");
				ui::add_text(cell, "Today", "timeline-today-label");
				// A space, so the header reads "Today Mon 7", not "TodayMon 7";
				// the stylesheet puts the label on its own line.
				ui::add_text(cell, " ");
			}
			// "Mon 30" wide, "M / 30" narrow: the weekday's first letter, the
			// rest in a span the narrow layout hides. The day of the month
			// carries no order, so this is the same in every setting.
			const auto  name    = display::short_weekday_name(std::chrono::weekday{std::chrono::sys_days{date}});
			auto* const weekday = add_tag(cell, "span", "timeline-weekday");
			ui::add_text(weekday, name.substr(0, 1));
			ui::add_text(weekday, name.substr(1), "timeline-weekday-rest");
			ui::add_text(cell, " ");
			ui::add_text(cell, std::to_string(static_cast<unsigned>(date.day())), "timeline-date");
		}

		for(const auto& group: layout.groups)
		{
			auto* const body = add_tag(table, "tbody", "timeline-section");
			body->setAttributeValue("role", "rowgroup");
			// The type's color, validated by layout_timeline (a stored color
			// with a `;` would inject CSS), for the heading's swatch and every
			// bar in the section.
			body->setAttributeValue("style", "--bar-color: " + group.color);

			auto* const heading_row = add_tag(body, "tr", "timeline-group");
			heading_row->setAttributeValue("role", "row");
			auto* const heading = add_tag(heading_row, "th", "");
			heading->setAttributeValue("scope", "rowgroup");
			heading->setAttributeValue("role", "rowheader");
			heading->setAttributeValue("colspan", std::to_string(days + 1));
			auto* const swatch = add_tag(heading, "span", "timeline-swatch");
			swatch->setAttributeValue("aria-hidden", "true");
			// A type's name is person-typed.
			ui::add_text(heading, group.name + " (" + std::to_string(group.rows.size()) + ")");

			for(const auto& entry: group.rows)
			{
				auto* const row = add_tag(body, "tr", "timeline-row");
				row->setAttributeValue("role", "row");
				// --bar-start and --bar-span repeat what colspan says, for the
				// stylesheet: on the row, so the narrow layout can place the
				// gaps on either side of the bar as well as the bar itself.
				row->setAttributeValue("style", "--bar-start: " + std::to_string(entry.start) +
				                                  "; --bar-span: " + std::to_string(entry.span));

				auto* const name = add_tag(row, "th", "timeline-name");
				name->setAttributeValue("scope", "row");
				name->setAttributeValue("role", "rowheader");
				// A page link, never an InternalPath one (that carries this
				// tab's ?wtd= without cookies, and a new tab is refused).
				auto* const link = name->addNew<Wt::WAnchor>(ui::page_link(task_path(entry.task_id)));
				ui::set_plain_text(link, entry.title);
				link->setStyleClass("timeline-task-link");
				m_name_links[entry.task_id] = link;
				m_titles[entry.task_id]     = entry.title;
				// With JavaScript, a plain click opens the quick look over the
				// timeline (no page load, no history entry); a modified click
				// follows the href, which in_session.js leaves alone, and the
				// handler ignores it too. Without JavaScript the link is the
				// task page. Not gated on environment().ajax(): progressive
				// bootstrap renders plain HTML first.
				ui::in_place(link);
				link->clicked().connect([this, task_id = entry.task_id](const Wt::WMouseEvent& event) {
					if(event.modifiers().empty())
					{
						m_quick_look->open(task_id);
					}
				});

				// Leading filler, so the bar's colspan lands under its own days.
				if(entry.start > 0)
				{
					auto* const before = ui::add_data_cell(row, "timeline-gap");
					before->setAttributeValue("role", "cell");
					before->setAttributeValue("colspan", std::to_string(entry.start));
				}

				auto* const bar = ui::add_data_cell(row, "timeline-bar");
				bar->setAttributeValue("role", "cell");
				bar->setAttributeValue("colspan", std::to_string(entry.span));
				if(entry.clipped_start)
				{
					bar->addStyleClass("is-clipped-start");
				}
				if(entry.clipped_end)
				{
					bar->addStyleClass("is-clipped-end");
				}
				// The task's real dates, not the clipped ones, in words.
				std::string words =
				  display::date_range(day_of(entry.real_start), day_of(entry.real_end), m_options.formats);
				if(entry.clipped_start)
				{
					words += ", starts before this window";
				}
				if(entry.clipped_end)
				{
					words += ", continues after this window";
				}
				ui::add_text(bar, words, "visually-hidden");

				const int trailing = days - entry.start - entry.span;
				if(trailing > 0)
				{
					auto* const after = ui::add_data_cell(row, "timeline-gap");
					after->setAttributeValue("role", "cell");
					after->setAttributeValue("colspan", std::to_string(trailing));
				}
			}
		}

		if(layout.undated > 0)
		{
			// A counted note, never a silent drop.
			ui::add_paragraph(region, layout.undated == 1
			                            ? "1 task has no dates and is not shown"
			                            : std::to_string(layout.undated) + " tasks have no dates and are not shown");
		}
	}
} // namespace tasks
