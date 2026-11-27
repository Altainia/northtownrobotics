#include "board_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <format>
#include <ranges>
#include <string>
#include <string_view>

#include "widgets/form_field.hpp"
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

		// A literal, and the ONLY XHTML-formatted text this widget produces.
		// Safe precisely because it is a compile-time constant with nothing
		// interpolated into it — the moment a person-typed value has to
		// reach an icon, this stops being safe and the icon has to become
		// something else.
		//
		// aria-hidden because the badge's own text already says "N
		// blockers"; announcing the glyph as well would say it twice. That text is
		// the accessible signal, exactly as .card-type's NAME is and its
		// colour is not — see _tasks.scss.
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
	} // namespace

	board_view::board_view(task_db& db, permissions viewer_permissions,
	                       auth::capability_set viewer_capabilities, long long viewer_id):
	  m_db{db},
	  m_permissions{std::move(viewer_permissions)},
	  m_viewer_capabilities{viewer_capabilities},
	  m_viewer_id{viewer_id}
	{
		setStyleClass("board");

		// role="status" + aria-live="polite", already correct in the shared
		// helper. Created once and never rebuilt: a live region replaced
		// wholesale is a NEW element as far as the accessibility tree is
		// concerned, and its content is then not announced at all.
		m_live = add_live_region(this);

		build_new_task_control(this);

		m_columns = addNew<Wt::WContainerWidget>();
		m_columns->setStyleClass("board-columns");

		rebuild();
	}

	std::string board_view::live_message() const { return m_live->text().toUTF8(); }

	std::string board_view::focus_target_id() const { return m_focus_target_id; }

	std::string board_view::move_button_id_for(long long task_id) const
	{
		const auto it = m_move_button_ids.find(task_id);
		return it == m_move_button_ids.end() ? std::string{} : it->second;
	}

	void board_view::move_for_test(long long task_id, status destination)
	{
		perform_move(task_id, destination);
	}

	permissions board_view::permissions_for_current() const
	{
		// Settings are re-read fresh; capabilities come from the session this
		// widget was built with, which northtown_app rebuilds per request. A
		// board rendered before a coach tightened the toggles must not act
		// under the old rules.
		return permissions_for(m_viewer_capabilities, m_db.settings());
	}

	void board_view::build_new_task_control(Wt::WContainerWidget* parent)
	{
		if(!m_permissions.create_tasks)
		{
			return;
		}

		auto* const group = parent->addNew<Wt::WContainerWidget>();
		group->setStyleClass("board-new-task");

		// "task-title" is not this widget's own choice: Task 11's Playwright
		// fixtures address this control by that id, and add_form_field is
		// what gives it the same label/aria-describedby wiring as every other
		// form on the site.
		m_new_task_field =
		  add_form_field(group, "task-title", "Task title", std::make_unique<Wt::WLineEdit>(), true);

		auto* const add = group->addNew<Wt::WPushButton>("Add task");
		add->setStyleClass("button button-primary");
		add->clicked().connect(this, &board_view::perform_create);
	}

	void board_view::perform_create()
	{
		// Re-read rather than trusting the permissions this widget was built
		// with. A board rendered before a coach tightened the toggles must
		// not act under the old rules — the spec's re-derive-at-write-time
		// requirement, applied here exactly as perform_move applies it.
		const auto fresh = permissions_for_current();
		if(!fresh.create_tasks)
		{
			set_field_error(m_new_task_field, "You are no longer permitted to create tasks.");
			return;
		}

		const auto title = m_new_task_field.control->valueText().toUTF8();
		if(title.empty())
		{
			set_field_error(m_new_task_field, "Title is required.");
			return;
		}
		clear_field_error(m_new_task_field);

		create_fields fields;
		fields.title  = title;
		fields.status = status::todo;

		const auto id = m_db.create_task(fields, m_viewer_id);

		Wt::WApplication::instance()->setInternalPath("/tasks/" + std::to_string(id), true);
	}

	void board_view::rebuild()
	{
		m_columns->clear();
		m_move_button_ids.clear();
		m_move_buttons.clear();
		m_rendered.clear();

		const auto all = m_db.list_tasks(/*include_archived=*/false);
		for(const auto& t: all)
		{
			m_rendered.emplace(t.id, t);
		}

		m_live_blockers = m_db.live_blockers();
		m_holding_up    = m_db.holding_up();

		std::map<long long, task_type_entry> types;
		for(const auto& t: m_db.list_types())
		{
			types.emplace(t.id, t);
		}

		for(const auto column: all_statuses)
		{
			build_column(column, all, types);
		}
	}

	void board_view::build_column(status                                      column,
	                              const std::vector<task_entry>&              all,
	                              const std::map<long long, task_type_entry>& types)
	{
		// ranges::to rather than copy_if into a back_inserter: `all` is a plain
		// vector, not a Wt::Dbo collection, so the range algorithms apply here.
		// (They do not on a query result — see db/collect.hpp for why.)
		const auto mine = all | std::views::filter([column](const task_entry& t) { return t.task_status == column; })
		                | std::ranges::to<std::vector>();

		auto* const section = m_columns->addNew<Wt::WContainerWidget>();
		section->setHtmlTagName("section");
		section->setStyleClass("board-column");

		// The count is in the heading, not a separate badge: a screen-reader
		// user navigating by heading learns how much is in the column without
		// entering it.
		ui::add_heading(section, "h2", std::format("{} ({})", status_label(column), mine.size()));

		auto* const list = section->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("board-cards");

		for(const auto& task: mine)
		{
			build_card(list, task, types);
		}
	}

	void board_view::build_card(Wt::WContainerWidget*                       list,
	                            const task_entry&                           task,
	                            const std::map<long long, task_type_entry>& types)
	{
		auto* const item = list->addNew<Wt::WContainerWidget>();
		item->setHtmlTagName("li");
		item->setStyleClass("board-card");

		// A real link, not a click handler on a div: it works with JS off and
		// it is middle-clickable. altinf's card is neither.
		auto* const title = item->addNew<Wt::WAnchor>(
		  Wt::WLink(Wt::LinkType::InternalPath, "/tasks/" + std::to_string(task.id)));
		// Format before text: a task title is person-typed. WAnchor's default
		// TextFormat is XHTML (see Wt/WAnchor.C), which would let a title
		// containing markup render as that markup instead of literal text —
		// the same ordering bug src/widgets/form_field.hpp records shipping
		// four times on this branch, matching the fix in
		// src/admin/page_editor.cpp and src/admin/event_editor.cpp.
		ui::set_plain_text(title, task.title);
		title->setStyleClass("card-title");

		if(const auto type = types.find(task.type_id); type != types.end())
		{
			auto* const label = item->addNew<Wt::WText>();
			label->setInline(false);
			label->setStyleClass("card-type");
			label->setTextFormat(Wt::TextFormat::Plain);
			// The NAME, as text. The colour below only reinforces it.
			label->setText(type->second.name);
			// is_valid_type_color guards this the same way it guards
			// create_type/update_type's own writes: a colour containing `;`
			// would terminate the custom-property declaration early and
			// inject arbitrary CSS into the page. Both call sites already
			// refuse to WRITE anything else, but a row saved before that
			// check existed could still be sitting in the database, so this
			// render site checks again rather than trust it.
			label->setAttributeValue("style",
			                        "--card-type-color: " + (is_valid_type_color(type->second.color)
			                                                    ? type->second.color
			                                                    : std::string{default_card_type_color}));
		}

		if(const auto blockers = m_live_blockers.find(task.id); blockers != m_live_blockers.end())
		{
			item->addStyleClass("is-blocked");

			auto* const badge = item->addNew<Wt::WContainerWidget>();
			badge->setInline(false);
			badge->setStyleClass("card-blocked");

			auto* const icon = badge->addNew<Wt::WText>();
			icon->setTextFormat(Wt::TextFormat::XHTML);
			icon->setText(std::string{blocked_icon_svg});

			// The words, and they are what a screen reader gets. Plain
			// before setText, as everywhere else on this board — though
			// nothing here is person-typed, the ordering rule is not
			// conditional on that.
			ui::add_text(badge, blocker_mark(static_cast<int>(blockers->second.size())));
		}

		if(const auto holding = m_holding_up.find(task.id); holding != m_holding_up.end())
		{
			auto* const badge = item->addNew<Wt::WContainerWidget>();
			badge->setInline(false);
			badge->setStyleClass("card-holding-up");

			auto* const icon = badge->addNew<Wt::WText>();
			icon->setTextFormat(Wt::TextFormat::XHTML);
			icon->setText(std::string{holding_up_icon_svg});

			ui::add_text(badge, holding_up_mark(holding->second));
		}

		if(!m_permissions.move_cards)
		{
			return;
		}

		auto* const move = item->addNew<Wt::WPushButton>("Move");
		move->setStyleClass("card-move");
		// The accessible name says WHICH card. "Move" repeated on every card
		// is a list of identical controls to anyone navigating by control.
		// setAttributeValue always HTML-escapes attribute values regardless
		// of any widget's TextFormat — unlike WText/WAnchor's own setText(),
		// there is no ordering hazard here — but fromUTF8 matches the
		// convention page_editor.cpp and event_editor.cpp use for
		// person-typed text going into an aria-label.
		move->setAttributeValue("aria-label", Wt::WString::fromUTF8("Move " + task.title));
		move->setAttributeValue("aria-expanded", "false");
		m_move_button_ids[task.id] = move->id();
		m_move_buttons[task.id]    = move;

		auto* const menu = item->addNew<Wt::WContainerWidget>();
		menu->setStyleClass("card-move-menu");
		menu->setHtmlTagName("ul");
		menu->hide();

		for(const auto destination: all_statuses)
		{
			if(destination == task.task_status)
			{
				continue;
			}
			auto* const entry = menu->addNew<Wt::WContainerWidget>();
			entry->setHtmlTagName("li");

			auto* const choice =
			  entry->addNew<Wt::WPushButton>(std::string{status_label(destination)});
			choice->setStyleClass("card-move-choice");
			const auto task_id = task.id;
			choice->clicked().connect([this, task_id, destination] { perform_move(task_id, destination); });
		}

		move->clicked().connect([menu, move] {
			const bool opening = menu->isHidden();
			menu->setHidden(!opening);
			move->setAttributeValue("aria-expanded", opening ? "true" : "false");
		});

		// Escape closes the menu and returns focus to the Move button that
		// opened it — Task 11's e2e asserts this. Bound on `item`, not
		// `menu`: immediately after the click that opens it, focus is still
		// on the Move button itself (a sibling of menu, not a descendant), so
		// a listener on menu alone would miss that keypress. `item` is an
		// ancestor of both, and DOM keydown events bubble up to it either
		// way. Guarded on the menu actually being open so this does nothing
		// while it is closed.
		item->keyWentDown().connect([menu, move](const Wt::WKeyEvent& event) {
			if(event.key() == Wt::Key::Escape && !menu->isHidden())
			{
				menu->hide();
				move->setAttributeValue("aria-expanded", "false");
				move->setFocus(true);
			}
		});
	}

	void board_view::perform_move(long long task_id, status destination)
	{
		// Re-read rather than trusting anything the render captured. A board
		// rendered before a coach tightened the toggles must not act under
		// the old rules — the spec's re-derive-at-write-time requirement.
		const auto fresh = permissions_for_current();
		if(!fresh.move_cards)
		{
			m_live->setText("You are no longer permitted to move cards.");
			rebuild();
			return;
		}

		// The version guard checks against what THIS board last rendered, not
		// a fresh read: a fresh read would always agree with the database's
		// current row and could never come back stale.
		const auto before_it = m_rendered.find(task_id);
		if(before_it == m_rendered.end())
		{
			m_live->setText("That task no longer exists. The board has been updated.");
			rebuild();
			return;
		}
		const auto& before = before_it->second;

		const auto result = m_db.move_task(task_id, destination, /*target_index=*/0,
		                                   before.version, m_viewer_id);

		if(!result)
		{
			const auto now = m_db.current_state(task_id);
			if(result.error() == task_error::stale && now)
			{
				// The truth, not a bare failure: the point of refusing rather
				// than clobbering is that the person learns what happened.
				// But task_error::stale fires on ANY version bump, and
				// update_task shares the version column with move_task — an
				// edit to the title, with the column untouched, bumps the
				// version exactly like a move does. Comparing the current
				// status against what THIS board last rendered is the only
				// way to tell those apart: only say "moved to X" when the
				// column actually changed, never invent a destination the
				// card never left. A screen-reader user reading this out of
				// the live region has no way to see the board and catch a
				// wrong claim themselves.
				if(now->task_status != before.task_status)
				{
					m_live->setText(before.title + " was not moved: someone else moved it to " +
					                std::string{status_label(now->task_status)} +
					                ". The board has been updated.");
				}
				else
				{
					m_live->setText(before.title +
					                " was not moved: someone else changed it while you were "
					                "looking. The board has been updated.");
				}
			}
			else
			{
				m_live->setText(before.title + " could not be moved. The board has been updated.");
			}
			rebuild();
			return;
		}

		m_live->setText(result->title + " moved to " + std::string{status_label(destination)} + ".");

		rebuild();

		// Focus follows the card into its new column. Wt rebuilds every
		// widget on a move, so the pointer is looked up from the NEW map,
		// never one remembered from before the rebuild — a remembered
		// pointer would dangle, and Wt's find()/findById() only search
		// objectName, not DOM id, so neither exists as an alternative.
		if(const auto it = m_move_buttons.find(task_id); it != m_move_buttons.end())
		{
			m_focus_target_id = m_move_button_ids.at(task_id);
			it->second->setFocus(true);
		}
	}
} // namespace tasks
