#include "board_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEnvironment.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLabel.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <format>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "auth/display_name.hpp"
#include "auth/user_db.hpp"
#include "tasks/new_task_form.hpp"
#include "tasks/task_editor.hpp"
#include "widgets/date_text.hpp"
#include "widgets/form_field.hpp"
#include "widgets/icons.hpp"
#include "widgets/initials.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/outside_press.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		// Mirrors timeline_view.cpp's identical default_bar_color: a stored
		// colour that fails is_valid_type_color() falls back to this rather
		// than reach the `style` attribute unchecked — see build_card's
		// comment for why that can still happen even though create_type and
		// update_type both refuse to write anything else now.
		constexpr std::string_view default_card_type_color = "#94a3b8";

		// A literal, and the ONLY XHTML-formatted text this widget produces
		// outside the icon helpers. Safe precisely because it is a
		// compile-time constant with nothing interpolated into it.
		//
		// aria-hidden because the badge's own text already says "N
		// blockers"; announcing the glyph as well would say it twice. That
		// text is the accessible signal, exactly as .card-type's NAME is and
		// its colour is not — see _tasks.scss.
		constexpr std::string_view blocked_icon_svg =
		  R"(<svg class="card-blocked-icon" viewBox="0 0 16 16" width="14" height="14" )"
		  R"(aria-hidden="true" focusable="false"><circle cx="8" cy="8" r="6.5" fill="none" )"
		  R"(stroke="currentColor" stroke-width="2"/><line x1="3.6" y1="12.4" x2="12.4" y2="3.6" )"
		  R"(stroke="currentColor" stroke-width="2"/></svg>)";

		// An up arrow on a bar: the holding-up badge's own shape, so the two
		// marks differ by more than colour. Same rules as the icon above.
		constexpr std::string_view holding_up_icon_svg =
		  R"(<svg class="card-holding-up-icon" viewBox="0 0 16 16" width="14" height="14" )"
		  R"(aria-hidden="true" focusable="false"><line x1="8" y1="14" x2="8" y2="3" )"
		  R"(stroke="currentColor" stroke-width="2"/><polyline points="3.5,7.5 8,3 12.5,7.5" )"
		  R"(fill="none" stroke="currentColor" stroke-width="2"/></svg>)";

		constexpr std::size_t shown_initials = 3;

		Wt::WContainerWidget* add_tag(Wt::WContainerWidget* parent, const char* tag, const std::string& style)
		{
			auto* const box = parent->addNew<Wt::WContainerWidget>();
			box->setHtmlTagName(tag);
			box->setStyleClass(style);
			return box;
		}

		std::string assigned_sentence(const std::vector<std::string>& names)
		{
			if(names.empty())
			{
				return {};
			}
			std::string out = "Assigned to " + names.front();
			for(std::size_t i = 1; i < names.size(); ++i)
			{
				out += (i + 1 == names.size() ? " and " : ", ") + names[i];
			}
			return out;
		}
	} // namespace

	task_card_meta card_meta_for(const task_entry& task, std::chrono::year_month_day today,
	                             std::optional<std::chrono::year_month_day> finished,
	                             const std::vector<std::optional<std::string>>& assignee_names,
	                             const display::date_format& formats)
	{
		task_card_meta meta;
		const auto     short_day = [&](std::chrono::year_month_day day) {
			return display::short_date(day, formats, day.year() != today.year());
		};

		if(task.task_status == status::done)
		{
			if(finished.has_value())
			{
				meta.due = "Finished " + short_day(*finished);
			}
		}
		else if(task.end_date.isValid())
		{
			const auto end = ui::calendar_day(task.end_date);
			if(std::chrono::sys_days{end} < std::chrono::sys_days{today})
			{
				meta.due     = "Overdue · " + short_day(end);
				meta.overdue = true;
			}
			else
			{
				meta.due = "Due " + short_day(end);
			}
		}

		std::vector<std::string> names;
		for(const auto& name: assignee_names)
		{
			names.push_back(auth::display_name_or_removed(name));
			if(!name.has_value())
			{
				continue;
			}
			if(meta.initials.size() < shown_initials)
			{
				meta.initials.push_back(ui::initials_of(*name));
			}
			else
			{
				++meta.more;
			}
		}
		meta.assigned_to = assigned_sentence(names);
		return meta;
	}

	board_view::board_view(task_db& db, auth::user_db& users, permissions viewer_permissions,
	                       auth::capability_set viewer_capabilities, ui::actor_check check, long long viewer_id,
	                       board_options options):
	  m_db{db},
	  m_users{users},
	  m_permissions{std::move(viewer_permissions)},
	  m_viewer_capabilities{viewer_capabilities},
	  m_check{std::move(check)},
	  m_viewer_id{viewer_id},
	  m_options{std::move(options)}
	{
		setStyleClass("board");

		// role="status" + aria-live="polite", through status_region, whose
		// announce() makes the same words twice (two cards of one title moved
		// in a row) a change the browser still sends. Created once and never
		// rebuilt: a live region replaced wholesale is a NEW element as far as
		// the accessibility tree is concerned, and its content is then not
		// announced at all.
		m_status.attach(this, "board-summary");

		build_create_control(m_options.header_actions != nullptr ? m_options.header_actions : this);
		build_filters();

		m_no_match = addNew<Wt::WContainerWidget>();
		m_no_match->setStyleClass("board-no-match");
		m_columns = addNew<Wt::WContainerWidget>();
		m_columns->setStyleClass("board-columns");

		// One popup for every create and every quick look, built once with
		// the screen and for every viewer (anyone on the board may look at a
		// task): a <dialog> is not a tag Wt can create in an Ajax update
		// (DomElement.C), so it must not be rebuilt with the columns. See
		// widgets/disclosure.hpp.
		m_dialog = addNew<ui::modal_dialog>("board-dialog", "New task");

		// A press outside the open "⋯" menu closes it, leaving focus where
		// the press put it.
		m_move_outside.pressed().connect([this] { close_move_menu(false); });

		rebuild();
	}

	std::string board_view::live_message() const { return m_status.live()->text().toUTF8(); }

	std::string board_view::focus_target_id() const { return m_focus_target_id; }

	std::string board_view::move_button_id_for(long long task_id) const
	{
		const auto it = m_move_button_ids.find(task_id);
		return it == m_move_button_ids.end() ? std::string{} : it->second;
	}

	void board_view::move_for_test(long long task_id, status destination) { perform_move(task_id, destination); }

	bool board_view::dialog_open_for_test() const { return m_dialog != nullptr && m_dialog->is_open(); }

	std::string board_view::dialog_title_for_test() const { return m_dialog->title(); }

	void board_view::close_dialog_for_test() { m_dialog->browser_closed().emit(m_dialog->open_serial()); }

	std::chrono::year_month_day board_view::today() const
	{
		if(m_options.today.has_value())
		{
			return *m_options.today;
		}
		const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
		if(m_options.zone != nullptr)
		{
			return std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(m_options.zone->to_local(now))};
		}
		return std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(now)};
	}

	std::optional<std::chrono::year_month_day> board_view::local_day(const Wt::WDateTime& at) const
	{
		if(!at.isValid())
		{
			return std::nullopt;
		}
		const std::chrono::sys_seconds instant{std::chrono::seconds{at.toTime_t()}};
		if(m_options.zone != nullptr)
		{
			return std::chrono::year_month_day{
			  std::chrono::floor<std::chrono::days>(m_options.zone->to_local(instant))};
		}
		return std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(instant)};
	}

	const std::optional<std::string>& board_view::name_of(long long user_id)
	{
		auto found = m_names.find(user_id);
		if(found == m_names.end())
		{
			const auto user = m_users.find_user_by_id(user_id);
			found = m_names.emplace(user_id, user.has_value() ? std::optional{user->display_name} : std::nullopt).first;
		}
		return found->second;
	}

	bool board_view::matches(const task_entry& task) const
	{
		const auto& f = m_options.filter;
		if(f.type_id.has_value() && task.type_id != *f.type_id)
		{
			return false;
		}
		switch(f.who)
		{
		case board_filter::mine:
			return std::ranges::contains(task.assignee_ids, m_viewer_id);
		case board_filter::unassigned:
			return task.assignee_ids.empty();
		case board_filter::all:
			break;
		}
		return true;
	}

	void board_view::build_create_control(Wt::WContainerWidget* parent)
	{
		if(!m_permissions.create_tasks)
		{
			return;
		}
		// With JavaScript, a button that opens the popup; without, a link to
		// the same form as a page. Never both, never a dead button.
		parent->addNew<ui::scripted_slot>(
		  [this](Wt::WContainerWidget* slot) {
			  auto* const press = slot->addNew<Wt::WPushButton>();
			  ui::set_plain_text(press, "+ New task");
			  press->setId("board-new-task");
			  press->setStyleClass("button button-primary board-new-task");
			  press->clicked().connect([this] { open_new_task(std::nullopt); });
			  m_new_task_button = press;
		  },
		  [](Wt::WContainerWidget* slot) {
			  auto* const link =
			    slot->addNew<Wt::WAnchor>(ui::page_link(new_task_path(std::nullopt)));
			  ui::set_plain_text(link, "+ New task");
			  link->setId("board-new-task");
			  link->setStyleClass("button button-primary board-new-task");
		  })
		  ->setStyleClass("board-new-task-slot");
	}

	void board_view::build_filters()
	{
		const auto& current = m_options.filter;
		auto* const bar     = add_tag(this, "div", "board-filters");
		bar->setAttributeValue("role", "group");
		bar->setAttributeValue("aria-labelledby", "board-filters-label");
		ui::add_text(bar, "Show", "board-filters-label")->setId("board-filters-label");

		// Links, not toggle buttons: each is a URL (a bookmark, a new tab,
		// no JavaScript needed), and the one in force is the current page.
		auto* const chips = add_tag(bar, "ul", "board-filter-chips");
		const auto  chip  = [&](enum board_filter::who who, const std::string& label) {
			auto* const item = add_tag(chips, "li", "");
			const auto  path = board_path({who, current.type_id});
			auto* const link = item->addNew<Wt::WAnchor>(ui::page_link(path));
			ui::set_plain_text(link, label);
			link->setStyleClass("board-filter-chip");
			if(who == current.who)
			{
				link->addStyleClass("is-current");
				link->setAttributeValue("aria-current", "page");
			}
		};
		chip(board_filter::all, "All");
		chip(board_filter::mine, "Mine");
		chip(board_filter::unassigned, "Unassigned");

		auto* const type_box = add_tag(bar, "div", "board-type-filter");
		auto* const label    = type_box->addNew<Wt::WLabel>();
		ui::set_plain_text(label, "Type");
		auto* const select = type_box->addNew<Wt::WComboBox>();
		select->setId("board-type-filter");
		label->setBuddy(select);

		auto ids = std::make_shared<std::vector<std::optional<long long>>>();
		select->addItem("Any type");
		ids->push_back(std::nullopt);
		bool found = !current.type_id.has_value();
		for(const auto& t: m_db.list_types())
		{
			select->addItem(Wt::WString::fromUTF8(t.name));
			ids->push_back(t.id);
			if(current.type_id == t.id)
			{
				select->setCurrentIndex(static_cast<int>(ids->size()) - 1);
				found = true;
			}
		}
		if(!found)
		{
			// A bookmark to a type since deleted: say so in place, rather
			// than show "Any type" over a board that is still filtered.
			select->addItem("(a deleted type)");
			ids->push_back(current.type_id);
			select->setCurrentIndex(static_cast<int>(ids->size()) - 1);
		}

		// Apply, for everyone: a select that navigated on change would
		// redraw the board on every arrow key (Chrome and Firefox fire
		// change per step), dropping a keyboard user's place (WCAG 3.2.2).
		const auto apply = [select, ids, who = current.who] {
			const auto index = select->currentIndex();
			if(index < 0 || static_cast<std::size_t>(index) >= ids->size())
			{
				return;
			}
			const auto path = board_path({who, (*ids)[index]});
			auto* const app = Wt::WApplication::instance();
			if(app->environment().ajax())
			{
				app->setInternalPath(path, true);
			}
			else
			{
				// A form post: a redirect, so the address bar (and a
				// bookmark of it) names the filter the board now shows.
				app->redirect(app->bookmarkUrl(path));
			}
		};
		auto* const go = type_box->addNew<Wt::WPushButton>();
		ui::set_plain_text(go, "Apply");
		go->setId("board-type-apply");
		go->setStyleClass("button button-secondary");
		go->clicked().connect(apply);
	}

	void board_view::rebuild()
	{
		m_columns->clear();
		m_no_match->clear();
		// The cards are rebuilt, so no menu is open any more.
		m_move_outside.disarm();
		m_open_move.reset();
		m_move_menus.clear();
		m_move_button_ids.clear();
		m_move_buttons.clear();
		m_add_buttons.clear();
		m_card_titles.clear();
		m_rendered.clear();
		m_names.clear();

		const auto all = m_db.list_tasks(/*include_archived=*/false);
		for(const auto& t: all)
		{
			m_rendered.emplace(t.id, t);
		}
		const auto shown = all | std::views::filter([this](const task_entry& t) { return matches(t); }) |
		                   std::ranges::to<std::vector>();

		m_live_blockers = m_db.live_blockers();
		m_holding_up    = m_db.holding_up();
		m_finished      = m_db.finished_at();

		std::map<long long, task_type_entry> types;
		for(const auto& t: m_db.list_types())
		{
			types.emplace(t.id, t);
		}

		const bool filtered = m_options.filter != board_filter{};
		if(filtered && shown.empty())
		{
			ui::add_paragraph(m_no_match, "No tasks match these filters.", "board-no-match-text");
			auto* const back =
			  m_no_match->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::tasks_path}));
			ui::set_plain_text(back, "Show all tasks");
			back->setStyleClass("board-no-match-link");
		}

		for(const auto column: all_statuses)
		{
			build_column(column, shown, types);
		}
	}

	void board_view::build_column(status column, const std::vector<task_entry>& shown,
	                              const std::map<long long, task_type_entry>& types)
	{
		// ranges::to rather than copy_if into a back_inserter: `shown` is a
		// plain vector, not a Wt::Dbo collection, so the range algorithms
		// apply here. (They do not on a query result — see db/collect.hpp.)
		const auto mine = shown | std::views::filter([column](const task_entry& t) { return t.task_status == column; }) |
		                  std::ranges::to<std::vector>();

		auto* const section = m_columns->addNew<Wt::WContainerWidget>();
		section->setHtmlTagName("section");
		section->setStyleClass("board-column");

		// The count is in the heading, not a separate badge: a screen-reader
		// user navigating by heading learns how much is in the column without
		// entering it.
		ui::add_heading(section, "h2", std::format("{} ({})", status_label(column), mine.size()));

		auto* const list = add_tag(section, "ul", "board-cards");
		for(const auto& task: mine)
		{
			build_card(list, task, types);
		}

		build_add_control(section, column);
	}

	void board_view::build_add_control(Wt::WContainerWidget* section, status column)
	{
		if(!m_permissions.create_tasks)
		{
			return;
		}
		const auto id    = "board-add-" + std::string{to_string(column)};
		const auto label = "+ Add to " + std::string{status_label(column)};
		section->addNew<ui::scripted_slot>(
		  [this, column, id, label](Wt::WContainerWidget* slot) {
			  auto* const press = slot->addNew<Wt::WPushButton>();
			  ui::set_plain_text(press, label);
			  press->setId(id);
			  press->setStyleClass("board-add");
			  press->clicked().connect([this, column] { open_new_task(column); });
			  m_add_buttons[column] = press;
		  },
		  [column, id, label](Wt::WContainerWidget* slot) {
			  auto* const link =
			    slot->addNew<Wt::WAnchor>(ui::page_link(new_task_path(column)));
			  ui::set_plain_text(link, label);
			  link->setId(id);
			  link->setStyleClass("board-add");
		  })
		  ->setStyleClass("board-add-slot");
	}

	void board_view::build_card(Wt::WContainerWidget* list, const task_entry& task,
	                            const std::map<long long, task_type_entry>& types)
	{
		auto* const item = add_tag(list, "li", "board-card");
		auto* const head = add_tag(item, "div", "card-head");

		// A real link, not a click handler on a div: it works with JS off and
		// it is middle-clickable. A page link, never an InternalPath one:
		// without cookies that carries this tab's ?wtd= session id, and a
		// card opened in a new tab is then refused with a 403.
		auto* const title = head->addNew<Wt::WAnchor>(ui::page_link(task_path(task.id)));
		// Format before text: a task title is person-typed, and WAnchor's
		// default TextFormat is XHTML.
		ui::set_plain_text(title, task.title);
		title->setStyleClass("card-title");
		m_card_titles[task.id] = title;
		// With JavaScript, a plain click opens the quick look in place (no
		// page load, no history entry); a modified click still follows the
		// href, which in_session.js leaves alone, and the handler ignores
		// it too, because Wt reports every click. Without JavaScript neither
		// the script nor the handler runs, and the link is the task page.
		// Not gated on environment().ajax(): progressive bootstrap renders
		// plain HTML first, and the gate would leave every card without it.
		ui::in_place(title);
		title->clicked().connect([this, task_id = task.id](const Wt::WMouseEvent& event) {
			if(event.modifiers().empty())
			{
				open_quick_look(task_id);
			}
		});

		if(m_permissions.move_cards)
		{
			// The "⋯" and its menu need JavaScript: a type="button" posts
			// nothing. Without it the card offers "Move…", a link to the task
			// page, whose Status select moves the task without JavaScript.
			// Built on the Ajax upgrade for a scripted visitor (progressive
			// bootstrap renders plain HTML first), so everything the builder
			// captures is by value: it may run after this function returns.
			const auto task_id     = task.id;
			const auto task_title  = task.title;
			const auto task_status = task.task_status;
			head->addNew<ui::scripted_slot>(
			      [this, item, task_id, task_title, task_status](Wt::WContainerWidget* slot) {
				      build_move_menu(slot, item, task_id, task_title, task_status);
			      },
			      [task_id, task_title](Wt::WContainerWidget* slot) {
				      auto* const link = slot->addNew<Wt::WAnchor>(ui::page_link(task_path(task_id)));
				      ui::set_plain_text(link, "Move…");
				      // .script-needed: a scripted visitor never sees it before the upgrade.
				      link->setStyleClass("card-move-link script-needed");
				      // The accessible name starts with the visible words
				      // (WCAG 2.5.3), then says which card.
				      link->setAttributeValue("aria-label", Wt::WString::fromUTF8("Move… " + task_title));
			      })
			  ->setStyleClass("card-move-slot");
		}

		auto* const meta = add_tag(item, "div", "card-meta");

		if(const auto type = types.find(task.type_id); type != types.end())
		{
			auto* const label = ui::add_text(meta, type->second.name, "card-type");
			// is_valid_type_color guards this the same way it guards
			// create_type/update_type's own writes: a colour containing `;`
			// would terminate the custom-property declaration early and
			// inject arbitrary CSS. A row saved before that check existed
			// could still be in the database, so this render site checks
			// again rather than trust it.
			label->setAttributeValue("style",
			                         "--card-type-color: " + (is_valid_type_color(type->second.color)
			                                                     ? type->second.color
			                                                     : std::string{default_card_type_color}));
		}

		if(const auto blockers = m_live_blockers.find(task.id); blockers != m_live_blockers.end())
		{
			item->addStyleClass("is-blocked");
			auto* const badge = add_tag(meta, "span", "card-blocked");
			auto* const icon  = badge->addNew<Wt::WText>();
			icon->setTextFormat(Wt::TextFormat::XHTML);
			icon->setText(std::string{blocked_icon_svg});
			ui::add_text(badge, blocker_mark(static_cast<int>(blockers->second.size())));
		}

		if(const auto holding = m_holding_up.find(task.id); holding != m_holding_up.end())
		{
			auto* const badge = add_tag(meta, "span", "card-holding-up");
			auto* const icon  = badge->addNew<Wt::WText>();
			icon->setTextFormat(Wt::TextFormat::XHTML);
			icon->setText(std::string{holding_up_icon_svg});
			ui::add_text(badge, holding_up_mark(holding->second));
		}

		std::vector<std::optional<std::string>> names;
		for(const auto id: task.assignee_ids)
		{
			names.push_back(name_of(id));
		}
		const auto finished = m_finished.find(task.id);
		const auto card     = card_meta_for(task, today(),
		                                    finished == m_finished.end() ? std::nullopt : local_day(finished->second),
		                                    names, m_options.formats);

		if(!card.assigned_to.empty())
		{
			// One tooltip for the whole group, naming everyone (the sentence
			// itself), and one keyboard stop per card rather than one per
			// badge. The letters are for the eye; the sentence is the group's
			// name, what a screen reader gets, once, never the letters alone.
			auto* const people = ui::add_tooltip_group(meta, card.assigned_to);
			people->addStyleClass("card-people");
			auto* const faces = add_tag(people, "span", "card-initials");
			faces->setAttributeValue("aria-hidden", "true");
			for(const auto& initials: card.initials)
			{
				// A name with no letter to draw (an emoji, punctuation) gets
				// the person icon rather than an empty circle.
				if(initials.empty())
				{
					auto* const face = add_tag(faces, "span", "card-initial");
					ui::add_icon(face, ui::icon::person);
				}
				else
				{
					ui::add_text(faces, initials, "card-initial");
				}
			}
			if(card.more > 0)
			{
				ui::add_text(faces, "+" + std::to_string(card.more), "card-initial card-more");
			}
		}

		// Last, and on a line of its own (_tasks.scss), on every card: beside
		// the type it moved to the next line or not by how long the type's
		// name and the badges were.
		if(!card.due.empty())
		{
			ui::add_text(meta, card.due, card.overdue ? "card-due is-overdue" : "card-due");
		}
	}

	void board_view::build_move_menu(Wt::WContainerWidget* slot, Wt::WContainerWidget* item, long long task_id,
	                                 const std::string& task_title, status task_status)
	{
		// "⋯", named for its card: "Move" repeated on every card is a list of
		// identical controls to anyone navigating by control. The tooltip
		// says only "Move"; the card says which.
		auto* const move = ui::add_icon_button(slot, ui::icon::ellipsis, "Move " + task_title, "Move");
		move->addStyleClass("card-move");
		move->setAttributeValue("aria-expanded", "false");
		m_move_button_ids[task_id] = move->id();
		m_move_buttons[task_id]    = move;

		// Absolutely positioned against the card (.board-card), so its place
		// in the slot does not move it.
		auto* const menu = add_tag(slot, "ul", "card-move-menu");
		menu->hide();
		for(const auto destination: all_statuses)
		{
			if(destination == task_status)
			{
				continue;
			}
			auto* const entry  = add_tag(menu, "li", "");
			auto* const choice = entry->addNew<Wt::WPushButton>(std::string{status_label(destination)});
			choice->setStyleClass("card-move-choice");
			choice->clicked().connect([this, task_id, destination] { perform_move(task_id, destination); });
		}
		move->setAttributeValue("aria-controls", menu->id());
		m_move_menus[task_id] = {slot, menu};

		move->clicked().connect([this, task_id] {
			if(m_open_move == task_id)
			{
				close_move_menu(false);
			}
			else
			{
				open_move_menu(task_id);
			}
		});

		// Escape closes the menu and returns focus to the "⋯" that opened it.
		// Bound on `item`, not `menu`: immediately after the click that opens
		// it, focus is still on the button (a sibling of menu, not a
		// descendant), and keydown bubbles to `item` either way.
		item->keyWentDown().connect([this, task_id](const Wt::WKeyEvent& event) {
			if(event.key() == Wt::Key::Escape && m_open_move == task_id)
			{
				close_move_menu(true);
			}
		});
	}

	void board_view::open_move_menu(long long task_id)
	{
		const auto found = m_move_menus.find(task_id);
		if(found == m_move_menus.end())
		{
			return;
		}
		// One menu open at a time: opening another card's closes this one,
		// by keyboard as well as by the press outside that a pointer makes.
		close_move_menu(false);
		found->second.menu->show();
		if(const auto button = m_move_buttons.find(task_id); button != m_move_buttons.end())
		{
			button->second->setAttributeValue("aria-expanded", "true");
		}
		m_open_move = task_id;
		// A press anywhere outside the "⋯" and its menu closes it.
		m_move_outside.arm(*found->second.slot);
	}

	void board_view::close_move_menu(bool focus_button)
	{
		m_move_outside.disarm();
		if(!m_open_move.has_value())
		{
			return;
		}
		const auto task_id = *m_open_move;
		m_open_move.reset();
		if(const auto found = m_move_menus.find(task_id); found != m_move_menus.end())
		{
			found->second.menu->hide();
		}
		if(const auto button = m_move_buttons.find(task_id); button != m_move_buttons.end())
		{
			button->second->setAttributeValue("aria-expanded", "false");
			// Escape returns focus to the "⋯"; a press outside leaves it
			// where that press put it.
			if(focus_button)
			{
				button->second->setFocus(true);
			}
		}
	}

	bool board_view::move_menu_open_for_test(long long task_id) const
	{
		const auto found = m_move_menus.find(task_id);
		return found != m_move_menus.end() && !found->second.menu->isHidden() && m_open_move == task_id;
	}

	void board_view::open_new_task(std::optional<status> column)
	{
		if(!m_permissions.create_tasks)
		{
			return;
		}
		// The form is drawn from the server (the types, the people, who may
		// assign whom): the sign-in first, and the capabilities it reads are
		// what the form is drawn for. ui::actor_check's call-site rule.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		// A use still showing ends first (its close handler retires a quick
		// look's editor), so the content cleared below holds nothing a
		// handler still names. Then the editor a quick look left is released:
		// nothing of it is on the stack here, a board press.
		if(m_dialog->is_open())
		{
			m_dialog->close();
		}
		m_retired_editor.reset();
		m_opened_from = column;
		m_dialog->set_title("New task");
		m_dialog->set_wide(false);
		auto* const content = m_dialog->content();
		content->clear();
		m_form = nullptr;
		// One new div, so everything below it is written as HTML (the
		// disclosure in the form cannot be created element by element).
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		m_dialog_status.attach(holder, "board-dialog-summary", false);
		m_form = holder->addNew<new_task_form>(
		  new_task_context{.db           = m_db,
		                   .users        = m_users,
		                   .capabilities = m_viewer_capabilities,
		                   .check        = m_check,
		                   .viewer_id    = m_viewer_id},
		  column, new_task_mode::popup, m_dialog_status, [this](long long id, bool open) { created(id, open); });
		m_dialog->open();
		if(auto* const first = dynamic_cast<Wt::WFormWidget*>(m_form->first_control()))
		{
			first->setFocus();
		}
	}

	void board_view::open_quick_look(long long task_id)
	{
		// The editor is drawn from the server for the account as it now
		// stands: the sign-in first (ui::actor_check's call-site rule), and
		// the permissions derived fresh from what it holds and the settings.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		const auto fresh      = permissions_for(*held, m_db.settings());

		const auto task = m_db.find_task(task_id);
		if(!task.has_value() || task->is_archived)
		{
			// Archived (or gone) since this board was drawn: nothing to open,
			// and the board catches up.
			const auto known = m_rendered.find(task_id);
			const auto title = task.has_value()          ? task->title
			                   : known != m_rendered.end() ? known->second.title
			                                               : std::string{"That task"};
			rebuild();
			m_status.announce(title + " is no longer on the board.");
			// The title pressed went with the rebuild: focus goes where an
			// archive's close sends it, in this update (no dialog closes to
			// carry it).
			const auto& target = focus_elsewhere();
			m_focus_target_id  = target.id();
			ui::focus_in_place({m_focus_target_id});
			return;
		}

		// Opening it is viewing the task, as its page is: the viewer's
		// notifications on it are read, then the bell and the sub-nav follow.
		m_db.mark_task_viewed(m_viewer_id, task_id);
		if(m_options.on_viewed)
		{
			m_options.on_viewed();
		}

		// As in open_new_task: end a use still showing, then release the
		// editor a previous quick look left (not on the stack: this is a
		// board press).
		if(m_dialog->is_open())
		{
			m_dialog->close();
		}
		m_retired_editor.reset();
		m_form = nullptr;
		m_archived_title.reset();
		m_quick_look_title = task->title;

		m_dialog->set_title(task->title);
		m_dialog->set_wide(true);
		auto* const content = m_dialog->content();
		content->clear();
		// One new div, so everything below it is written as HTML (the editor
		// holds disclosures and its own archive <dialog>).
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		popup_host hooks{
		  .title_changed =
		    [this](const std::string& title) {
			    m_quick_look_title = title;
			    m_dialog->set_title(title);
		    },
		  // Called from inside the editor's own archive handler: closing runs
		  // quick_look_closed, which retires the editor rather than
		  // destroying it.
		  .archived =
		    [this] {
			    m_archived_title = m_quick_look_title;
			    m_dialog->close();
		    },
		};
		auto* const editor = holder->addNew<task_editor>(
		  m_db, task_id, fresh, *held, m_check, m_viewer_id, m_users, m_options.media_dir, m_options.site_url,
		  m_options.formats, m_options.zone, editor_host::popup, std::move(hooks));
		m_quick_look = editor;
		// After each write: when nothing typed is left unused, a close
		// request closes without asking.
		editor->settled().connect([this, editor] {
			if(!editor->has_unsaved_work())
			{
				m_dialog->mark_clean();
			}
		});
		m_dialog->on_next_close([this, task_id, holder] { quick_look_closed(task_id, holder); });
		m_dialog->open();
		if(auto* const first = editor->first_control())
		{
			first->setFocus();
		}
	}

	void board_view::quick_look_closed(long long task_id, Wt::WWidget* holder)
	{
		// Retire, never destroy: this may be running inside the editor's own
		// archive handler (popup_host::archived). Moved out of the dialog, it
		// is gone from the page; it is released at the next open, or with
		// the board.
		m_quick_look        = nullptr;
		m_retired_editor    = m_dialog->content()->removeWidget(holder);
		const auto archived = std::exchange(m_archived_title, std::nullopt);

		// The board is redrawn from the database: the sign-in first
		// (ui::actor_check's call-site rule), nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;

		// What the quick look changed (a status, a title, an archive) shows
		// on the board, and m_rendered is what a later Move is checked
		// against, so it must be the row as it now stands.
		rebuild();

		if(archived.has_value())
		{
			m_status.announce(*archived + " was archived.");
			m_dialog->return_focus_to(focus_elsewhere());
			return;
		}
		// The card in its new place; a card the filters now hide has none.
		if(const auto found = m_card_titles.find(task_id); found != m_card_titles.end())
		{
			m_dialog->return_focus_to(*found->second);
		}
		else
		{
			m_dialog->return_focus_to(focus_elsewhere());
		}
	}

	const Wt::WWidget& board_view::focus_elsewhere() const
	{
		if(m_new_task_button != nullptr)
		{
			return *m_new_task_button;
		}
		// The live region holds the words just announced; dialog.js and
		// ui::focus_in_place make it focusable (tabindex -1) at that moment.
		return *m_status.live();
	}

	void board_view::created(long long id, bool open)
	{
		if(open)
		{
			m_dialog->close();
			Wt::WApplication::instance()->setInternalPath("/tasks/" + std::to_string(id), true);
			return;
		}

		rebuild();
		// The column's "+ Add" that opened this was redrawn with the column:
		// focus goes to its replacement, never to a removed element.
		if(m_opened_from.has_value())
		{
			if(const auto found = m_add_buttons.find(*m_opened_from); found != m_add_buttons.end())
			{
				m_dialog->return_focus_to(*found->second);
			}
		}
		else if(m_new_task_button != nullptr)
		{
			m_dialog->return_focus_to(*m_new_task_button);
		}
		m_dialog->close();

		const auto task = m_db.find_task(id);
		m_status.announce(task.has_value() && !matches(*task) ? "Created. The current filters hide it." : "Created.");
	}

	void board_view::perform_move(long long task_id, status destination)
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;

		// Re-read rather than trusting anything the render captured. A board
		// rendered before a coach tightened the toggles, or before the coach
		// was made a student, must not act under the old rules — the spec's
		// re-derive-at-write-time requirement.
		const auto fresh = permissions_for(*held, m_db.settings());
		if(!fresh.move_cards)
		{
			m_status.announce("You are no longer permitted to move cards.");
			rebuild();
			return;
		}

		// The version guard checks against what THIS board last rendered, not
		// a fresh read: a fresh read would always agree with the database's
		// current row and could never come back stale.
		const auto before_it = m_rendered.find(task_id);
		if(before_it == m_rendered.end())
		{
			m_status.announce("That task no longer exists. The board has been updated.");
			rebuild();
			return;
		}
		const auto before = before_it->second;

		const auto result = m_db.move_task(task_id, destination, /*target_index=*/0, before.version, m_viewer_id);

		if(!result)
		{
			const auto now = m_db.current_state(task_id);
			if(result.error() == task_error::stale && now)
			{
				// task_error::stale fires on ANY version bump, and
				// update_task shares the version column with move_task — so
				// only say "moved to X" when the column actually changed,
				// never invent a destination the card never left.
				if(now->task_status != before.task_status)
				{
					m_status.announce(before.title + " was not moved: someone else moved it to " +
					                std::string{status_label(now->task_status)} + ". The board has been updated.");
				}
				else
				{
					m_status.announce(before.title +
					                " was not moved: someone else changed it while you were "
					                "looking. The board has been updated.");
				}
			}
			else
			{
				m_status.announce(before.title + " could not be moved. The board has been updated.");
			}
			rebuild();
			return;
		}

		m_status.announce(result->title + " moved to " + std::string{status_label(destination)} + ".");

		rebuild();

		// Focus follows the card into its new column. Wt rebuilds every
		// widget on a move, so the pointer is looked up from the NEW map,
		// never one remembered from before the rebuild — a remembered
		// pointer would dangle.
		if(const auto it = m_move_buttons.find(task_id); it != m_move_buttons.end())
		{
			m_focus_target_id = m_move_button_ids.at(task_id);
			it->second->setFocus(true);
		}
	}
} // namespace tasks
