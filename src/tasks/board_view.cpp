#include "board_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEnvironment.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLabel.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "auth/display_name.hpp"
#include "auth/user_db.hpp"
#include "tasks/checklist_rules.hpp"
#include "tasks/new_task_form.hpp"
#include "tasks/task_editor.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_field.hpp"
#include "widgets/icons.hpp"
#include "widgets/initials.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/outside_press.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/toast.hpp"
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

		// How long a card another tab changed keeps its outline.
		constexpr std::chrono::milliseconds tint_lasts{2000};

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
			return "Assigned to " + text::join_and(names);
		}
	} // namespace

	task_card_meta card_meta_for(const task_entry& task, std::chrono::year_month_day today,
	                             std::optional<std::chrono::year_month_day>     finished,
	                             const std::vector<std::optional<std::string>>& assignee_names,
	                             const display::date_format&                    formats)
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
	  m_options{std::move(options)},
	  m_query{parse_query(m_options.filter.query)}
	{
		setStyleClass("board");

		// A move or a create is confirmed in a toast (status_region's
		// announce); a refused move is said here, in the board's summary
		// (alert, the focus left where the drop or the menu put it). Created
		// once and never rebuilt, so a refusal survives the rebuild it
		// causes.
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
		// The quick look's confirmations ("Revert changes…", a comment's
		// Delete), built with the screen for the same reason, and opened
		// over the quick look. After the dialog: the question's close puts
		// focus back in the editor, and must run after the editor's own
		// changes in the same update (widgets' scripts run in tree order).
		m_confirm    = addNew<ui::confirm_popup>("board-confirm");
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
		    .where    = "board",
		    .redraw   = [this] { rebuild(); },
		    .link_for = [this](long long task_id) -> Wt::WWidget* {
			    const auto found = m_card_titles.find(task_id);
			    return found == m_card_titles.end() ? nullptr : found->second;
		    },
		    .fallback_focus = [this]() -> const Wt::WWidget& { return focus_elsewhere(); },
		    .announce       = [this](const std::string& words) { m_status.announce(words); },
		    .alert          = [this](const std::string& words) { m_status.alert(words); },
		    .held           = [this](const auth::capability_set& held) { m_viewer_capabilities = held; },
		    // A task deleted outright is named as this board last drew it.
		    .known_title = [this](long long task_id) -> std::optional<std::string> {
			    const auto known = m_rendered.find(task_id);
			    return known == m_rendered.end() ? std::nullopt : std::optional{known->second.title};
		    },
		    .focused = [this](const std::string& id) { m_focus_target_id = id; },
		  });

		// A press outside the open "⋯" menu closes it, leaving focus where
		// the press put it.
		m_move_outside.pressed().connect([this] { close_move_menu(false); });

		m_drop.connect(this, &board_view::on_drop);
		if(Wt::WApplication::instance()->environment().ajax())
		{
			define_drop_function();
		}

		rebuild();
	}

	// A JSlot's function would be defined when its widget first renders, and a
	// page load renders plain HTML before upgrading to Ajax, so it would never
	// reach the browser. doJavaScript runs once the session does scripts.
	void board_view::define_drop_function()
	{
		Wt::WApplication::instance()->doJavaScript("window.ntrBoardDrop=function(t,s){" +
		                                           m_drop.createCall({"t", "s"}) + "};");
	}

	void board_view::enableAjax()
	{
		Wt::WContainerWidget::enableAjax();
		define_drop_function();
	}

	void board_view::on_drop(const std::string& task_id, const std::string& status_text)
	{
		long long id            = 0;
		const auto [end, error] = std::from_chars(task_id.data(), task_id.data() + task_id.size(), id);
		if(error != std::errc{} || end != task_id.data() + task_id.size())
		{
			return;
		}
		const auto destination = status_from_string(status_text);
		if(!destination.has_value())
		{
			return;
		}
		if(const auto known = m_rendered.find(id);
		   known != m_rendered.end() && known->second.task_status == *destination)
		{
			return;
		}
		perform_move(id, *destination, move_origin::drag);
	}

	std::string board_view::focus_target_id() const
	{
		return m_focus_target_id;
	}

	std::string board_view::move_button_id_for(long long task_id) const
	{
		const auto it = m_move_button_ids.find(task_id);
		return it == m_move_button_ids.end() ? std::string{} : it->second;
	}

	std::string board_view::card_title_id_for(long long task_id) const
	{
		const auto it = m_card_titles.find(task_id);
		return it == m_card_titles.end() ? std::string{} : it->second->id();
	}

	std::string board_view::column_heading_id_for(status column) const
	{
		const auto it = m_column_parts.find(column);
		return it == m_column_parts.end() ? std::string{} : it->second.heading->id();
	}

	void board_view::move_for_test(long long task_id, status destination)
	{
		perform_move(task_id, destination);
	}

	bool board_view::dialog_open_for_test() const
	{
		return m_dialog != nullptr && m_dialog->is_open();
	}

	std::string board_view::dialog_title_for_test() const
	{
		return m_dialog->title();
	}

	void board_view::close_dialog_for_test()
	{
		m_dialog->browser_closed().emit(m_dialog->open_serial());
	}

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
			return std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(m_options.zone->to_local(instant))};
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
			if(!std::ranges::contains(task.assignee_ids, m_viewer_id))
			{
				return false;
			}
			break;
		case board_filter::unassigned:
			if(!task.assignee_ids.empty())
			{
				return false;
			}
			break;
		case board_filter::all:
			break;
		}
		if(m_query.empty())
		{
			return true;
		}
		const auto checklists = m_checklist_text.find(task.id);
		return match_task(m_query, task.title, task.description,
		                  checklists == m_checklist_text.end() ? std::string_view{} : checklists->second)
		  .matched;
	}

	void board_view::build_create_control(Wt::WContainerWidget* parent)
	{
		if(!m_permissions.create_tasks)
		{
			return;
		}
		// With JavaScript, a button that opens the popup; without, a link to
		// the same form as a page. Never both, never a dead button.
		m_create_slot = parent->addNew<ui::scripted_slot>(
		  [this](Wt::WContainerWidget* slot) {
			  auto* const press = ui::add_button(slot, "+ New task", ui::button_kind::primary, "board-new-task");
			  press->addStyleClass("board-new-task");
			  press->clicked().connect([this] { open_new_task(std::nullopt); });
			  m_new_task_button = press;
		  },
		  [](Wt::WContainerWidget* slot) {
			  auto* const link = slot->addNew<Wt::WAnchor>(ui::page_link(new_task_path(std::nullopt)));
			  ui::set_plain_text(link, "+ New task");
			  link->setId("board-new-task");
			  ui::style_as_button(link, ui::button_kind::primary);
			  link->addStyleClass("board-new-task");
		  });
		m_create_slot->setStyleClass("board-new-task-slot");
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
		// Each keeps the type and the search (relink_chips, as the search is
		// typed).
		auto* const chips = add_tag(bar, "ul", "board-filter-chips");
		const auto  chip  = [&](enum board_filter::who who, const std::string& label) {
      auto* const item = add_tag(chips, "li", "");
      auto        to   = addressable_filter();
      to.who           = who;
      auto* const link = item->addNew<Wt::WAnchor>(ui::page_link(board_path(to)));
      m_chips.push_back({who, label, link});
      ui::set_plain_text(link, label);
      ui::style_as_filter_chip(link, who == current.who);
      if(who == current.who)
      {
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
		// It reads the filter at the press, so the search typed since the
		// board was drawn goes with it.
		const auto apply = [this, select, ids] {
			const auto index = select->currentIndex();
			if(index < 0 || static_cast<std::size_t>(index) >= ids->size())
			{
				return;
			}
			auto to          = addressable_filter();
			to.type_id       = (*ids)[index];
			const auto  path = board_path(to);
			auto* const app  = Wt::WApplication::instance();
			if(app->environment().ajax())
			{
				app->setInternalPath(path, true);
			}
			else
			{
				// A form post: a redirect, so the address bar (and a
				// bookmark of it) names the filter the board now shows.
				// It takes the posted search too: Wt posts every field
				// with any press.
				redirect_plain(to, m_search->text().toUTF8());
			}
		};
		auto* const go = ui::add_button(type_box, "Apply", ui::button_kind::secondary, "board-type-apply");
		go->clicked().connect(apply);

		// The search: filters in place as it is typed, as Accounts' does.
		auto* const find         = add_tag(bar, "div", "board-search");
		auto* const search_label = find->addNew<Wt::WLabel>();
		ui::set_plain_text(search_label, "Search tasks");
		search_label->setStyleClass("visually-hidden");
		m_search = find->addNew<search_box>(Wt::WString::fromUTF8(current.query));
		m_search->setId("board-search");
		m_search->setAttributeValue("type", "search");
		m_search->setAttributeValue("autocomplete", "off");
		m_search->setPlaceholderText("Search tasks…");
		search_label->setBuddy(m_search);
		m_search->textInput().connect(this, [this] { search_typed(); });
		// The address follows on Enter and on leaving the box, never per
		// keystroke: each write is a history entry (Wt has no replace).
		m_search->enterPressed().connect(this, [this] { write_address(); });
		m_search->blurred().connect(this, [this] { write_address(); });
		m_search->posted = [this](const std::string& typed) { search_posted(typed); };
		// Without JavaScript, a Search that goes to the address; nothing with
		// it, since typing already filtered.
		find
		  ->addNew<ui::scripted_slot>([](Wt::WContainerWidget*) {},
		                              [this](Wt::WContainerWidget* slot) {
			                              auto* const search = ui::add_button(slot, "Search", ui::button_kind::secondary,
			                                                                  "board-search-submit");
			                              search->clicked().connect([this] { search_submitted(); });
		                              })
		  ->setStyleClass("board-search-slot");

		// The count, spoken: hiding cards in place is otherwise silent.
		m_search_status = ui::add_paragraph(this, "", "board-search-status");
		m_search_status->setId("board-search-status");
		m_search_status->setAttributeValue("role", "status");
		m_search_status->setAttributeValue("aria-live", "polite");
	}

	board_filter board_view::addressable_filter() const
	{
		auto filter = m_options.filter;
		if(!query_is_addressable(filter.query))
		{
			filter.query.clear();
		}
		return filter;
	}

	void board_view::relink_chips()
	{
		for(const auto& chip: m_chips)
		{
			auto to = addressable_filter();
			to.who  = chip.who;
			chip.link->setLink(ui::page_link(board_path(to)));
		}
	}

	void board_view::search_typed()
	{
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		auto query            = search_query_text(m_search->text().toUTF8());
		// A space added or taken away changes nothing drawn: no rebuild,
		// which would send the whole board again and close an open menu.
		if(query == m_options.filter.query)
		{
			return;
		}
		m_options.filter.query = std::move(query);
		m_query                = parse_query(m_options.filter.query);
		rebuild();
		relink_chips();
	}

	void board_view::write_address()
	{
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		auto* const app  = Wt::WApplication::instance();
		const auto  path = board_path(addressable_filter());
		if(app->internalPath() != path)
		{
			app->setInternalPath(path, false);
		}
	}

	void board_view::search_submitted()
	{
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		redirect_plain(m_options.filter, m_search->text().toUTF8());
	}

	void board_view::search_posted(const std::string& typed)
	{
		// No sign-in re-check here: this runs while Wt reads the post, where
		// retiring the screen is not safe, and a redirect to the board's own
		// address is routed (and re-checked) like any other request.
		if(search_query_text(typed) != m_options.filter.query)
		{
			redirect_plain(m_options.filter, typed);
		}
	}

	void board_view::redirect_plain(board_filter to, const std::string& typed)
	{
		to.query = search_query_text(typed);
		if(!query_is_addressable(to.query))
		{
			to.query.clear();
		}
		// Absolute: bookmarkUrl is relative to this page, and from
		// /tasks/mine it would resolve to /tasks/tasks/... (the 404).
		auto* const app = Wt::WApplication::instance();
		m_redirected    = app->makeAbsoluteUrl(ui::bookmark_url(board_path(to)));
		app->redirect(m_redirected);
	}

	void board_view::draw_search_marks(const std::vector<drawn_card>& drawn)
	{
		// A query with no words ("?", "&") filters nothing, so nothing is
		// "found": the board reads as unsearched, the text kept in the box.
		const bool searching = !m_query.empty();
		for(const auto& [column, parts]: m_column_parts)
		{
			const bool none = !std::ranges::contains(drawn, column, &drawn_card::column);
			const bool show = searching && none;
			if(parts.empty->isHidden() == show)
			{
				parts.empty->setHidden(!show);
			}
		}
		const auto words = searching ? found_count_text(drawn.size()) : std::string{};
		if(m_search_status->text().toUTF8() != words)
		{
			ui::set_plain_text(m_search_status, words);
		}
	}

	void board_view::rebuild()
	{
		m_columns->clear();
		m_no_match->clear();
		m_no_match_shown = false;
		// The cards are rebuilt, so no menu is open any more.
		m_move_outside.disarm();
		m_open_move.reset();
		m_move_menus.clear();
		m_move_button_ids.clear();
		m_move_buttons.clear();
		m_add_buttons.clear();
		m_card_titles.clear();
		m_locked_cards.clear();
		m_column_parts.clear();
		m_card_items.clear();
		m_card_controls.clear();
		m_card_people.clear();
		m_card_checklists.clear();
		m_tinted.clear();

		// Whether a card may be lifted, for the drag script and its styles:
		// always present, "on" or "off", set on every rebuild because a
		// refused press can change it. Wt cannot remove an attribute, and a
		// bare [data-drag] selector would match an "off", so the value says it.
		setAttributeValue("data-drag", m_permissions.move_cards ? "on" : "off");

		const auto loaded = read_board();
		draw_no_match(loaded.shown.empty());
		for(const auto column: all_statuses)
		{
			build_column(column, loaded);
		}

		// What this board drew, so a tick after a press of this tab finds
		// its own change already drawn, and tints nothing.
		m_drawn          = drawn_of(loaded);
		m_drawn_revision = loaded.revision;
		m_drawn_day      = today();
		draw_search_marks(m_drawn);
	}

	board_view::board_load board_view::read_board()
	{
		board_load out;
		// Before any read: a write committed after this is drawn by the next
		// tick, never missed (board_revision.hpp).
		out.revision = m_db.board_revision();

		const auto all = m_db.list_tasks(/*include_archived=*/false);
		// Only while searching: matches() reads it, and nothing else does.
		m_checklist_text.clear();
		if(!m_query.empty())
		{
			m_checklist_text = m_db.checklist_text();
		}
		m_rendered.clear();
		for(const auto& t: all)
		{
			m_rendered.emplace(t.id, t);
		}
		out.shown = all | std::views::filter([this](const task_entry& t) { return matches(t); }) |
		            std::ranges::to<std::vector>();

		m_live_blockers = m_db.live_blockers();
		m_holding_up    = m_db.holding_up();
		m_checklists    = m_db.checklist_totals();
		m_finished      = m_db.finished_at();
		m_names.clear();

		std::map<long long, task_type_entry> types;
		for(const auto& t: m_db.list_types())
		{
			types.emplace(t.id, t);
		}
		for(const auto& task: out.shown)
		{
			out.faces.emplace(task.id, face_of(task, types));
		}
		return out;
	}

	std::vector<drawn_card> board_view::drawn_of(const board_load& loaded) const
	{
		std::vector<drawn_card> out;
		for(const auto column: all_statuses)
		{
			int position = 0;
			for(const auto& task: loaded.shown)
			{
				if(task.task_status == column)
				{
					out.push_back(drawn_card{.id          = task.id,
					                         .column      = column,
					                         .position    = position++,
					                         .fingerprint = fingerprint_of(loaded.faces.at(task.id))});
				}
			}
		}
		return out;
	}

	board_view::card_face board_view::face_of(const task_entry&                           task,
	                                          const std::map<long long, task_type_entry>& types)
	{
		card_face face;
		face.title  = task.title;
		face.locked = task.review.has_value();
		if(const auto type = types.find(task.type_id); type != types.end())
		{
			face.type_name = type->second.name;
			// is_valid_type_color guards this the same way it guards
			// create_type/update_type's own writes: a colour containing `;`
			// would terminate the custom-property declaration early and
			// inject arbitrary CSS. A row saved before that check existed
			// could still be in the database, so this render site checks
			// again rather than trust it.
			face.type_color =
			  is_valid_type_color(type->second.color) ? type->second.color : std::string{default_card_type_color};
		}
		if(const auto blockers = m_live_blockers.find(task.id); blockers != m_live_blockers.end())
		{
			face.blockers = static_cast<int>(blockers->second.size());
		}
		if(const auto holding = m_holding_up.find(task.id); holding != m_holding_up.end())
		{
			face.holding_up = holding->second;
		}
		if(const auto checklist = m_checklists.find(task.id); checklist != m_checklists.end())
		{
			face.checklist = checklist->second;
		}
		std::vector<std::optional<std::string>> names;
		for(const auto id: task.assignee_ids)
		{
			names.push_back(name_of(id));
		}
		const auto finished = m_finished.find(task.id);
		face.meta =
		  card_meta_for(task, today(), finished == m_finished.end() ? std::nullopt : local_day(finished->second),
		                names, m_options.formats);
		return face;
	}

	std::string board_view::fingerprint_of(const card_face& face)
	{
		// One field after another, each ended by a unit separator, which no
		// title or name the board draws can hold as a field of its own.
		std::string out;
		const auto  field = [&out](std::string_view value) {
      out += value;
      out += '\x1f';
		};
		field(face.title);
		field(face.type_name);
		field(face.type_color);
		field(std::to_string(face.blockers));
		field(std::to_string(face.holding_up));
		// Not the checklist count: a tick elsewhere sets it in place, untinted
		// (set_card_checklist), so the outline means a change to the card itself.
		field(face.meta.due);
		field(face.meta.overdue ? "overdue" : "");
		for(const auto& initials: face.meta.initials)
		{
			field(initials);
		}
		field(std::to_string(face.meta.more));
		field(face.meta.assigned_to);
		field(face.locked ? "locked" : "");
		return out;
	}

	void board_view::draw_no_match(bool none)
	{
		// A query with no words is no filter (draw_search_marks).
		auto filters = m_options.filter;
		if(m_query.empty())
		{
			filters.query.clear();
		}
		const bool show = filters != board_filter{} && none;
		const auto words =
		  filters.query.empty() ? std::string{"No tasks match these filters."} : no_match_text(filters.query);
		if(show == m_no_match_shown && (!show || words == m_no_match_words))
		{
			return;
		}
		m_no_match_shown = show;
		m_no_match_words = words;
		m_no_match->clear();
		if(!show)
		{
			return;
		}
		ui::add_paragraph(m_no_match, words, "board-no-match-text");
		auto* const back = m_no_match->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::tasks_path}));
		ui::set_plain_text(back, "Show all tasks");
		back->setStyleClass("board-no-match-link");
	}

	void board_view::build_column(status column, const board_load& loaded)
	{
		// ranges::to rather than copy_if into a back_inserter: `shown` is a
		// plain vector, not a Wt::Dbo collection, so the range algorithms
		// apply here. (They do not on a query result — see db/collect.hpp.)
		const auto mine = loaded.shown |
		                  std::views::filter([column](const task_entry& t) { return t.task_status == column; }) |
		                  std::ranges::to<std::vector>();

		auto* const section = m_columns->addNew<Wt::WContainerWidget>();
		section->setHtmlTagName("section");
		section->setStyleClass("board-column");
		// What the drag script reads: which column this is, and the words it
		// shows over it.
		section->setAttributeValue("data-status", std::string{to_string(column)});
		section->setAttributeValue("data-drop-label", std::string{status_label(column)});

		// The count is in the heading, not a separate badge: a screen-reader
		// user navigating by heading learns how much is in the column without
		// entering it.
		auto* const heading =
		  ui::add_heading(section, "h2", std::format("{} ({})", status_label(column), mine.size()));

		auto* const list = add_tag(section, "ul", "board-cards");
		for(const auto& task: mine)
		{
			build_card(list, -1, task, loaded.faces.at(task.id));
		}
		// Shown by draw_search_marks while a search leaves the column empty.
		auto* const empty = ui::add_paragraph(section, "No matching tasks.", "board-column-empty");
		empty->setHidden(true);
		m_column_parts[column] = {heading, list, empty};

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
		section
		  ->addNew<ui::scripted_slot>(
		    [this, column, id, label](Wt::WContainerWidget* slot) {
			    auto* const press = ui::add_family_button(slot, label, ui::button_family::add_link, id);
			    press->clicked().connect([this, column] { open_new_task(column); });
			    m_add_buttons[column] = press;
		    },
		    [column, id, label](Wt::WContainerWidget* slot) {
			    auto* const link = slot->addNew<Wt::WAnchor>(ui::page_link(new_task_path(column)));
			    ui::set_plain_text(link, label);
			    link->setId(id);
			    ui::style_as_family(link, ui::button_family::add_link);
		    })
		  ->setStyleClass("board-add-slot");
	}

	Wt::WContainerWidget* board_view::build_card(Wt::WContainerWidget* list, int index, const task_entry& task,
	                                             const card_face& face)
	{
		auto* const item =
		  index < 0 ? list->addNew<Wt::WContainerWidget>() : list->insertNew<Wt::WContainerWidget>(index);
		item->setHtmlTagName("li");
		item->setStyleClass("board-card");
		m_card_items[task.id] = item;
		item->setAttributeValue("data-task-id", std::to_string(task.id));
		item->setAttributeValue("data-status", std::string{to_string(task.task_status)});
		// A review task moves only with its draft: no "⋯" or "Move…" below,
		// and a drag of it is refused by the server (task_error::
		// review_locked), the card staying where it is.
		const bool locked = face.locked;
		if(locked)
		{
			item->setAttributeValue("data-locked", "review");
			m_locked_cards.insert(task.id);
		}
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
		m_card_titles[task.id]       = title;
		m_card_controls[title->id()] = {task.id, card_control::title};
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

		if(m_permissions.move_cards && !locked)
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
			head
			  ->addNew<ui::scripted_slot>(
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

		if(!face.type_name.empty())
		{
			auto* const label = ui::add_text(meta, face.type_name, "card-type");
			// face_of checked the colour (is_valid_type_color).
			label->setAttributeValue("style", "--card-type-color: " + face.type_color);
		}

		if(face.blockers > 0)
		{
			item->addStyleClass("is-blocked");
			auto* const badge = add_tag(meta, "span", "card-blocked");
			auto* const icon  = badge->addNew<Wt::WText>();
			icon->setTextFormat(Wt::TextFormat::XHTML);
			icon->setText(std::string{blocked_icon_svg});
			ui::add_text(badge, blocker_mark(face.blockers));
		}

		if(face.holding_up > 0)
		{
			auto* const badge = add_tag(meta, "span", "card-holding-up");
			auto* const icon  = badge->addNew<Wt::WText>();
			icon->setTextFormat(Wt::TextFormat::XHTML);
			icon->setText(std::string{holding_up_icon_svg});
			ui::add_text(badge, holding_up_mark(face.holding_up));
		}

		{
			auto& parts = m_card_checklists[task.id];
			parts       = card_checklist{.meta = meta};
			set_card_checklist(task.id, face.checklist);
		}

		const auto& card = face.meta;
		if(!card.assigned_to.empty())
		{
			// One tooltip for the whole group, naming everyone (the sentence
			// itself), and one keyboard stop per card rather than one per
			// badge. The letters are for the eye; the sentence is the group's
			// name, what a screen reader gets, once, never the letters alone.
			auto* const people = ui::add_tooltip_group(meta, card.assigned_to);
			people->addStyleClass("card-people");
			m_card_checklists[task.id].next = people;
			m_card_people[task.id]          = people->id();
			m_card_controls[people->id()]   = {task.id, card_control::people};
			auto* const faces               = add_tag(people, "span", "card-initials");
			faces->setAttributeValue("aria-hidden", "true");
			for(const auto& initials: card.initials)
			{
				// A name with no letter to draw (an emoji, punctuation) gets
				// the person icon rather than an empty circle.
				if(initials.empty())
				{
					auto* const face_box = add_tag(faces, "span", "card-initial");
					ui::add_icon(face_box, ui::icon::person);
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
			auto* const due = ui::add_text(meta, card.due, card.overdue ? "card-due is-overdue" : "card-due");
			if(auto& next = m_card_checklists[task.id].next; next == nullptr)
			{
				next = due;
			}
		}
		return item;
	}

	void board_view::build_move_menu(Wt::WContainerWidget* slot, Wt::WContainerWidget* item, long long task_id,
	                                 const std::string& task_title, status task_status)
	{
		// "⋯", named for its card: "Move" repeated on every card is a list of
		// identical controls to anyone navigating by control. The tooltip
		// says only "Move"; the card says which.
		auto* const move = ui::add_icon_button(slot, ui::icon::ellipsis, "Move " + task_title, "Move");
		ui::mute_icon_button(move);
		move->setAttributeValue("aria-expanded", "false");
		m_move_button_ids[task_id]  = move->id();
		m_move_buttons[task_id]     = move;
		m_card_controls[move->id()] = {task_id, card_control::move};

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
			auto* const choice = ui::add_menu_item(entry, status_label(destination));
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
		// Judged by what the account holds now, not the render: a holder of
		// the task grant made a parent, or whose grant was removed, in another
		// tab is refused here (Review Focus 4).
		if(const auto fresh = permissions_for(*held, m_db.settings()); !fresh.create_tasks)
		{
			refuse_create(fresh);
			return;
		}
		// A use still showing ends first (its close handler retires a quick
		// look's editor), so the content cleared below holds nothing a
		// handler still names. Then the editor a quick look left is released:
		// nothing of it is on the stack here, a board press.
		if(m_dialog->is_open())
		{
			m_dialog->close();
		}
		m_quick_look->release_retired();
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
		m_form = holder->addNew<new_task_form>(new_task_context{.db           = m_db,
		                                                        .users        = m_users,
		                                                        .capabilities = m_viewer_capabilities,
		                                                        .check        = m_check,
		                                                        .viewer_id    = m_viewer_id},
		                                       column, new_task_mode::popup, m_dialog_status,
		                                       [this](long long id, bool open) { created(id, open); });
		m_dialog->open();
		if(auto* const first = dynamic_cast<Wt::WFormWidget*>(m_form->first_control()))
		{
			first->setFocus();
		}
	}

	void board_view::refuse_create(const permissions& fresh)
	{
		m_permissions = fresh;
		if(m_create_slot != nullptr)
		{
			// The pressed control goes with it, so nothing names it after.
			m_new_task_button = nullptr;
			m_create_slot->removeFromParent();
			m_create_slot = nullptr;
		}
		m_status.alert("You are no longer permitted to create tasks.");
		rebuild();
		// The pressed "+ New task" or "+ Add" is gone: the summary, which
		// holds the refusal, takes the focus without a scroll.
		ui::focus_in_place({focus_elsewhere().id()});
	}

	void board_view::open_quick_look(long long task_id)
	{
		m_quick_look->open(task_id);
		// The dialog's content was replaced, the New task form with it; and
		// when nothing opened (the task gone since), a New task form closed
		// earlier is no longer one to wait for (live_waits).
		m_form = nullptr;
	}

	const Wt::WWidget& board_view::focus_elsewhere() const
	{
		if(m_new_task_button != nullptr)
		{
			return *m_new_task_button;
		}
		// A refusal just said: its summary (focusable, tabindex -1).
		auto* const summary = m_status.summary();
		if(!summary->isHidden() || m_options.heading == nullptr)
		{
			return *summary;
		}
		// Else the page's heading, made focusable without joining the tab
		// order; never <body>.
		m_options.heading->setAttributeValue("tabindex", "-1");
		return *m_options.heading;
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

	void board_view::perform_move(long long task_id, status destination, move_origin origin)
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
			m_permissions = fresh;
			m_status.alert("You are no longer permitted to move cards.");
			rebuild();
			focus_after_drop(task_id, origin);
			return;
		}

		// The version guard checks against what THIS board last rendered, not
		// a fresh read: a fresh read would always agree with the database's
		// current row and could never come back stale.
		const auto before_it = m_rendered.find(task_id);
		if(before_it == m_rendered.end())
		{
			m_status.alert("That task no longer exists. The board has been updated.");
			rebuild();
			focus_after_drop(task_id, origin);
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
					m_status.alert(before.title + " was not moved: someone else moved it to " +
					               std::string{status_label(now->task_status)} + ". The board has been updated.");
				}
				else
				{
					m_status.alert(before.title + " was not moved: someone else changed it while you were "
					                              "looking. The board has been updated.");
				}
			}
			else if(result.error() == task_error::review_locked)
			{
				m_status.alert(review_locked_sentence);
			}
			else
			{
				m_status.alert(before.title + " could not be moved. The board has been updated.");
			}
			rebuild();
			focus_after_drop(task_id, origin);
			return;
		}

		m_status.announce(result->title + " moved to " + std::string{status_label(destination)} + ".");

		rebuild();

		// Focus follows the card into its new column. Wt rebuilds every
		// widget on a move, so the pointer is looked up from the NEW map,
		// never one remembered from before the rebuild — a remembered
		// pointer would dangle.
		if(origin == move_origin::menu)
		{
			if(const auto it = m_move_buttons.find(task_id); it != m_move_buttons.end())
			{
				m_focus_target_id = m_move_button_ids.at(task_id);
				it->second->setFocus(true);
			}
			return;
		}
		focus_after_drop(task_id, origin);
	}

	// After a drop, moved or refused: the card's "⋯" if the rebuilt board
	// still shows it, else focus_elsewhere(), always through
	// ui::focus_in_place. The rebuild removed whatever the press had focused,
	// and without a focus in this same update Wt.js focuses the last element
	// it saw focused (a tab or chip at the top of the page) with a scroll;
	// setFocus would scroll to the card. A drag must leave the page where the
	// person put it. Never reached after a sign-out (perform_move returns
	// before anything else).
	void board_view::focus_after_drop(long long task_id, move_origin origin)
	{
		if(origin != move_origin::drag)
		{
			return;
		}
		if(const auto it = m_move_button_ids.find(task_id); it != m_move_button_ids.end())
		{
			m_focus_target_id = it->second;
		}
		else if(const auto title = m_card_titles.find(task_id);
		        title != m_card_titles.end() && m_locked_cards.contains(task_id))
		{
			// A review card, refused: it is where it was, and has no "⋯".
			m_focus_target_id = title->second->id();
		}
		else
		{
			// A filter hides the card, it is gone, or the viewer may no
			// longer move cards: the New task button stands in, else the
			// summary holding a refusal, else the page's heading.
			m_focus_target_id = focus_elsewhere().id();
		}
		ui::focus_in_place({m_focus_target_id});
	}

	void board_view::set_card_checklist(long long task_id, const checklist_total& total)
	{
		const auto found = m_card_checklists.find(task_id);
		if(found == m_card_checklists.end() || found->second.meta == nullptr)
		{
			return;
		}
		auto& parts = found->second;
		if(parts.badge != nullptr && parts.drawn == total)
		{
			return;
		}
		parts.drawn = total;
		if(total.total == 0)
		{
			if(parts.badge != nullptr)
			{
				parts.badge->removeFromParent();
				parts.badge = nullptr;
				parts.mark  = nullptr;
			}
			return;
		}
		if(parts.badge == nullptr)
		{
			// The mark is the picture; the label is the name, so a screen
			// reader hears "Checklist: 3 of 8 done", not "3/8". Before the
			// people (else the due date), as a card draws it.
			const int at = parts.next != nullptr ? parts.meta->indexOf(parts.next) : parts.meta->count();
			parts.badge  = parts.meta->insertNew<Wt::WContainerWidget>(at < 0 ? parts.meta->count() : at);
			parts.badge->setHtmlTagName("span");
			parts.badge->setStyleClass("card-checklist");
			parts.badge->setAttributeValue("role", "img");
			parts.mark = ui::add_text(parts.badge, "");
		}
		parts.badge->setAttributeValue("aria-label", checklist_card_label(total));
		ui::set_plain_text(parts.mark, checklist_card_mark(total));
	}

	void board_view::forget_card(long long task_id)
	{
		if(const auto item = m_card_items.find(task_id); item != m_card_items.end())
		{
			item->second->removeFromParent();
			m_card_items.erase(item);
		}
		m_card_titles.erase(task_id);
		m_move_button_ids.erase(task_id);
		m_move_buttons.erase(task_id);
		m_move_menus.erase(task_id);
		m_locked_cards.erase(task_id);
		m_card_people.erase(task_id);
		m_card_checklists.erase(task_id);
		std::erase(m_tinted, task_id);
		std::erase_if(m_card_controls, [task_id](const auto& entry) { return entry.second.first == task_id; });
	}

	bool board_view::live_waits() const
	{
		// A "⋯" menu open: redrawing its card would take the menu from under
		// the person choosing in it.
		if(m_open_move.has_value())
		{
			return true;
		}
		// The New task popup holding typing, by dialog.js's own rule (the
		// browser says so with the tick). A quick look, or a clean New task,
		// does not hold the board behind it.
		return m_form != nullptr && m_dialog->is_open() && current_live_facts().dialog_dirty(m_dialog->id());
	}

	void board_view::live_update()
	{
		// A drag in progress needs no wait here: live_updates.js sends no
		// tick while html.board-drag-active is set, board_drag.js lifts no
		// card while a tick is in flight (so this answer never lands under a
		// drag), and the server holds no drag of its own until the drop.
		if(live_waits())
		{
			return;
		}
		// Once the last update's tint has had its two seconds (the browser
		// took it off), the server's copy of the class goes too, at the next
		// tick whatever it finds, so no later render of the card (a reload of
		// the page) puts it back.
		if(!m_tinted.empty() && std::chrono::steady_clock::now() - m_tinted_at >= tint_lasts)
		{
			for(const auto id: m_tinted)
			{
				if(const auto item = m_card_items.find(id); item != m_card_items.end())
				{
					item->second->removeStyleClass("board-card-updated");
				}
			}
			m_tinted.clear();
		}

		// The quick look over the board is never redrawn by a tick. Its own
		// check of the task it shows goes here, before the board's revision
		// is compared: a description edit changes the open task without
		// moving the board.
		m_quick_look->live_check(current_live_facts());

		// While a query is in force every tick reads the board: a description
		// edit moves no board revision, yet may change what the search finds.
		const auto day = today();
		if(m_query.empty() && m_db.board_revision() == m_drawn_revision && m_drawn_day == day)
		{
			return;
		}

		// Where the focus was when the browser sent the tick, if on a card.
		std::optional<std::pair<long long, card_control>> focused;
		if(const auto& id = current_live_facts().focused_id; !id.empty())
		{
			if(const auto found = m_card_controls.find(id); found != m_card_controls.end())
			{
				focused = found->second;
			}
		}
		const auto before        = m_drawn;
		const auto before_titles = [this] {
			std::map<long long, std::string> titles;
			for(const auto& [id, task]: m_rendered)
			{
				titles.emplace(id, task.title);
			}
			return titles;
		}();

		const auto                             loaded  = read_board();
		const auto                             after   = drawn_of(loaded);
		const auto                             changes = diff_board(before, after);
		std::map<long long, const task_entry*> shown;
		for(const auto& task: loaded.shown)
		{
			shown.emplace(task.id, &task);
		}
		std::map<long long, const drawn_card*> placed;
		for(const auto& card: after)
		{
			placed.emplace(card.id, &card);
		}

		// Gone or going elsewhere: off the board first.
		for(const auto id: changes.removed)
		{
			forget_card(id);
		}
		for(const auto id: changes.moved)
		{
			forget_card(id);
		}
		// Changed: drawn again where it is.
		for(const auto id: changes.changed)
		{
			const auto  item  = m_card_items.find(id);
			auto* const list  = m_column_parts.at(placed.at(id)->column).list;
			const int   index = item == m_card_items.end() ? -1 : list->indexOf(item->second);
			forget_card(id);
			build_card(list, index, *shown.at(id), loaded.faces.at(id));
			m_tinted.push_back(id);
		}
		// New and moved: inserted at their places, top first, so every card
		// above each is already where it belongs.
		std::vector<const drawn_card*> arriving;
		for(const auto id: changes.added)
		{
			arriving.push_back(placed.at(id));
		}
		for(const auto id: changes.moved)
		{
			arriving.push_back(placed.at(id));
		}
		std::ranges::sort(arriving, {}, [](const drawn_card* c) { return std::pair{c->column, c->position}; });
		for(const auto* card: arriving)
		{
			build_card(m_column_parts.at(card->column).list, card->position, *shown.at(card->id),
			           loaded.faces.at(card->id));
			m_tinted.push_back(card->id);
		}

		// The checklist counts that moved on cards drawn as they were: in place,
		// untinted (a card drawn again above already shows its count).
		for(const auto& task: loaded.shown)
		{
			set_card_checklist(task.id, loaded.faces.at(task.id).checklist);
		}

		// The counts in the headings, where they moved.
		for(const auto column: all_statuses)
		{
			const auto count = std::ranges::count(after, column, &drawn_card::column);
			const auto words = std::format("{} ({})", status_label(column), count);
			auto*      h     = m_column_parts.at(column).heading;
			if(h->text().toUTF8() != words)
			{
				ui::set_plain_text(h, words);
			}
		}
		draw_no_match(loaded.shown.empty());
		draw_search_marks(after);

		m_drawn          = after;
		m_drawn_revision = loaded.revision;
		m_drawn_day      = day;

		// The tint: a static class for about two seconds, taken off by the
		// browser itself, never by a later tick.
		if(!m_tinted.empty())
		{
			m_tinted_at = std::chrono::steady_clock::now();
			std::string ids;
			for(const auto id: m_tinted)
			{
				m_card_items.at(id)->addStyleClass("board-card-updated");
				ids += (ids.empty() ? "" : ",") + Wt::WWebWidget::jsStringLiteral(m_card_items.at(id)->id());
			}
			Wt::WApplication::instance()->doJavaScript("setTimeout(function(){[" + ids +
			                                           "].forEach(function(i){var e=document.getElementById(i);"
			                                           "if(e){e.classList.remove('board-card-updated');}});}," +
			                                           std::to_string(tint_lasts.count()) + ");");
		}

		// The focused card follows itself: the same control in its new
		// place, or its column's heading once it has left the board, said in
		// one sentence when it changed column or was archived. Only while the
		// focus is still lost: the person may have moved it since the tick.
		if(focused.has_value())
		{
			const auto [task_id, control] = *focused;
			const auto in = [task_id](const std::vector<long long>& ids) { return std::ranges::contains(ids, task_id); };
			if(in(changes.moved) || in(changes.changed))
			{
				std::string target = card_title_id_for(task_id);
				if(control == card_control::move && m_move_button_ids.contains(task_id))
				{
					target = m_move_button_ids.at(task_id);
				}
				else if(control == card_control::people && m_card_people.contains(task_id))
				{
					target = m_card_people.at(task_id);
				}
				m_focus_target_id = target;
				ui::focus_in_place_if_lost({target});
				const auto was = std::ranges::find(before, task_id, &drawn_card::id);
				const auto now = placed.at(task_id)->column;
				if(was != before.end() && was->column != now)
				{
					// A toast, never announce(): a refusal still on show in
					// the summary is the person's own press's, and stays.
					ui::toast(shown.at(task_id)->title + " moved to " + std::string{status_label(now)} + ".");
				}
			}
			else if(in(changes.removed))
			{
				const auto was = std::ranges::find(before, task_id, &drawn_card::id);
				if(was != before.end())
				{
					m_focus_target_id = column_heading_id_for(was->column);
					ui::focus_in_place_if_lost({m_focus_target_id});
				}
				// Archived (or gone): not in the fresh load at all. A card
				// only filtered out (no longer "mine") is still live, and was
				// not archived.
				if(!m_rendered.contains(task_id))
				{
					if(const auto title = before_titles.find(task_id); title != before_titles.end())
					{
						ui::toast(title->second + " was archived.");
					}
				}
			}
		}
	}

	void board_view::search_typed_for_test(const std::string& typed)
	{
		m_search->setText(Wt::WString::fromUTF8(typed));
		search_typed();
	}

	void board_view::search_entered_for_test()
	{
		write_address();
	}

	std::string board_view::search_status_for_test() const
	{
		return m_search_status->text().toUTF8();
	}

	std::string board_view::chip_href_for_test(const std::string& label) const
	{
		const auto found = std::ranges::find(m_chips, label, &filter_chip::label);
		return found == m_chips.end() ? std::string{} : found->link->link().url();
	}
} // namespace tasks
