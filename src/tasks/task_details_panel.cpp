// The task page's side panel (layout overhaul, goal 3): Status, Type, Start
// and End, Assignees, Blocked by and Watchers, collapsed under "Details" on a
// phone. Part of task_editor; see task_editor.hpp for the page as a whole.

#include <Wt/WAnchor.h>
#include <Wt/WComboBox.h>
#include <Wt/WLineEdit.h>
#include <Wt/WText.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <ranges>
#include <set>
#include <string>

#include "auth/display_name.hpp"
#include "tasks/assignee_picker.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task_editor.hpp"
#include "tasks/tasks_routes.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/external_links.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		Wt::WContainerWidget* add_tag(Wt::WContainerWidget* parent, const char* tag, const std::string& style)
		{
			auto* const box = parent->addNew<Wt::WContainerWidget>();
			box->setHtmlTagName(tag);
			box->setStyleClass(style);
			return box;
		}

		// A date field: the browser's date picker, which posts yyyy-MM-dd
		// with or without JavaScript.
		std::unique_ptr<Wt::WLineEdit> date_input()
		{
			auto edit = std::make_unique<Wt::WLineEdit>();
			edit->setAttributeValue("type", "date");
			edit->setAttributeValue("autocomplete", "off");
			return edit;
		}

		std::string date_text(const Wt::WDate& d)
		{
			return d.isValid() ? d.toString("yyyy-MM-dd").toUTF8() : std::string{};
		}

		int status_index(status s)
		{
			const auto found = std::ranges::find(all_statuses, s);
			return found == all_statuses.end() ? 0 : static_cast<int>(found - all_statuses.begin());
		}
	} // namespace

	void task_editor::build_details(Wt::WContainerWidget* parent, const task_entry& loaded, bool editable)
	{
		auto* const side = add_tag(parent, "aside", "task-side");
		side->setAttributeValue("aria-label", "Details");

		// Shown only on a phone (_tasks.scss), where the panel starts
		// collapsed; from 64rem up the panel is always open beside the main
		// column and this is hidden. A server round trip, so it works the
		// same with JavaScript off.
		m_details_toggle = ui::add_family_button(side, "Details", ui::button_family::toggle, "task-details-toggle");
		m_details_toggle->setAttributeValue("aria-expanded", "false");
		m_details_toggle->setAttributeValue("aria-controls", "task-details-body");
		m_details_toggle->clicked().connect(this, &task_editor::toggle_details);

		m_details_body = add_tag(side, "div", "task-side-body");
		m_details_body->setId("task-details-body");

		build_status(m_details_body);

		// Type: built from the CURRENT type list. A task whose type was
		// deleted since it was last saved keeps a synthetic entry, so an
		// untouched Save does not silently change it; the version guard, not
		// this entry, is what stops a race with delete_type (which rewrites
		// the row and bumps its version).
		auto type_control = std::make_unique<Wt::WComboBox>();
		m_type_ids.push_back(0);
		type_control->addItem("No type");
		int  selected_index = 0;
		bool type_found     = loaded.type_id == 0;
		for(const auto& t: m_db.list_types())
		{
			m_type_ids.push_back(t.id);
			type_control->addItem(Wt::WString::fromUTF8(t.name));
			if(t.id == loaded.type_id)
			{
				selected_index = static_cast<int>(m_type_ids.size()) - 1;
				type_found     = true;
			}
		}
		if(!type_found)
		{
			m_type_ids.push_back(loaded.type_id);
			type_control->addItem("(a deleted type)");
			selected_index = static_cast<int>(m_type_ids.size()) - 1;
		}
		m_type = add_form_field(m_details_body, "task-editor-type", "Type", std::move(type_control), false);
		dynamic_cast<Wt::WComboBox*>(m_type.control)->setCurrentIndex(selected_index);
		m_type.control->changed().connect(this, &task_editor::refresh_unsaved);

		auto* const dates = add_tag(m_details_body, "div", "task-side-dates");
		m_start_date      = add_form_field(dates, "task-editor-start-date", "Start", date_input(), false);
		m_start_date.control->setValueText(Wt::WString::fromUTF8(date_text(loaded.start_date)));
		m_start_date.control->changed().connect(this, &task_editor::refresh_unsaved);
		m_end_date = add_form_field(dates, "task-editor-end-date", "End", date_input(), false);
		m_end_date.control->setValueText(Wt::WString::fromUTF8(date_text(loaded.end_date)));
		m_end_date.control->changed().connect(this, &task_editor::refresh_unsaved);

		if(!editable)
		{
			m_type.control->setEnabled(false);
			m_start_date.control->setEnabled(false);
			m_end_date.control->setEnabled(false);
		}

		build_assignees(m_details_body, loaded);
		build_blockers(m_details_body);

		auto* const watchers = add_tag(m_details_body, "div", "task-side-field");
		ui::add_text(watchers, "Watchers", "task-side-label")->setId("task-watchers-label");
		m_watchers = add_tag(watchers, "div", "task-watchers");
		m_watchers->setAttributeValue("aria-labelledby", "task-watchers-label");
		rebuild_watchers();
	}

	void task_editor::toggle_details()
	{
		auto* const side = dynamic_cast<Wt::WContainerWidget*>(m_details_body->parent());
		const bool  open = !side->hasStyleClass("is-open");
		side->toggleStyleClass("is-open", open);
		m_details_toggle->setAttributeValue("aria-expanded", open ? "true" : "false");
	}

	void task_editor::build_status(Wt::WContainerWidget* parent)
	{
		// A select only for a viewer who may move the task now: an archived
		// task cannot be moved by anyone, and the board's Move needs
		// move_cards. Everyone else reads the status.
		if(!m_permissions.move_cards || m_loaded_archived)
		{
			auto* const row = add_tag(parent, "div", "task-side-field");
			ui::add_text(row, "Status", "task-side-label");
			m_status_text = ui::add_text(row, status_label(m_loaded_status), "task-side-value");
			return;
		}

		auto combo = std::make_unique<Wt::WComboBox>();
		for(const auto s: all_statuses)
		{
			combo->addItem(std::string{status_label(s)});
		}
		combo->setCurrentIndex(status_index(m_loaded_status));
		auto field      = add_form_field(parent, "task-status", "Status", std::move(combo), false);
		m_status_select = dynamic_cast<Wt::WComboBox*>(field.control);
		// Not a change for Save changes (form_dirty.js): it has saved itself.
		m_status_select->setAttributeValue("data-dirty-ignore", "");
		// Acts at once, exactly as the board's Move does: nothing about it
		// waits for the save bar.
		m_status_select->changed().connect(this, &task_editor::change_status);

		// Without JavaScript a select's change reaches nobody: a button
		// beside it sends it. Never both.
		parent->addNew<ui::scripted_slot>([](Wt::WContainerWidget*) {},
		                                  [this](Wt::WContainerWidget* slot) {
			                                  auto* const apply = ui::add_button(slot, "Move",
			                                                                     ui::button_kind::secondary,
			                                                                     "task-status-apply");
			                                  apply->setAttributeValue("formnovalidate", "formnovalidate");
			                                  apply->clicked().connect(this, &task_editor::change_status);
		                                  })
		  ->setStyleClass("task-status-apply-slot");
	}

	void task_editor::reset_status_select()
	{
		if(m_status_select != nullptr)
		{
			m_status_select->setCurrentIndex(status_index(m_loaded_status));
		}
	}

	void task_editor::change_status()
	{
		if(m_status_select == nullptr)
		{
			return;
		}
		const auto index = m_status_select->currentIndex();
		if(index < 0 || static_cast<std::size_t>(index) >= all_statuses.size())
		{
			return;
		}
		const auto destination = all_statuses[static_cast<std::size_t>(index)];
		// A select's change and the no-JavaScript Move can both arrive for one
		// choice; the second finds nothing to do.
		if(destination == m_loaded_status)
		{
			return;
		}
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		change_status_checked(destination, *held);
		m_settled.emit();
	}

	void task_editor::change_status_checked(status destination, auth::capability_set held_caps)
	{
		m_status.clear();

		// Move's own permission, re-derived at the press as the board's is.
		const auto fresh = permissions_for(held_caps, m_db.settings());
		if(!fresh.move_cards)
		{
			m_permissions = fresh;
			reset_status_select();
			m_status.report("You are no longer permitted to move tasks between columns.");
			return;
		}

		// The end of the destination column, as the board's Move puts it
		// (move_task clamps the index).
		const auto result = m_db.move_task(m_task_id, destination, std::numeric_limits<int>::max(),
		                                   m_loaded_version, m_viewer_id);
		if(result.has_value())
		{
			// A move changes only the status and the version, so adopting the
			// row loses nothing typed: the unsaved fields still differ from
			// the same saved values they differed from before.
			adopt_current_state(*result);
			refresh_meta();
			refresh_unsaved();
			m_status.announce("Moved to " + std::string{status_label(destination)} + ".");
			return;
		}

		reset_status_select();
		switch(result.error())
		{
		case task_error::stale:
			// Not adopted: the page still holds the version its fields were
			// loaded at, so a Save after this is told about the change too.
			m_status.report("The status was not changed: someone else changed this task while you had it open. "
			                "Reload the page to see their version, then choose the status again.");
			break;
		case task_error::archived:
			m_status.report("The status was not changed: this task has been archived. Reload the page to see it "
			                "as it now stands.");
			break;
		default:
			m_status.report("The status could not be changed.");
			break;
		}
	}

	void task_editor::build_assignees(Wt::WContainerWidget* parent, const task_entry& loaded)
	{
		const bool nobody_assigned = loaded.assignee_ids.empty();

		// Whether this viewer may add or remove each person, by the board's
		// toggles: self_assign_unassigned / self_assign_assigned / abandon
		// cover only the viewer's OWN id (which self toggle depends on
		// whether anyone held the task when the page loaded); reassign covers
		// everyone else's. The freeze outranks all four. save() asks again,
		// fresh, at the press.
		const auto may_change = [&](long long id) {
			if(m_loaded_archived)
			{
				return false;
			}
			if(id != m_viewer_id)
			{
				return m_permissions.reassign;
			}
			if(std::ranges::contains(loaded.assignee_ids, id))
			{
				return m_permissions.abandon;
			}
			return nobody_assigned ? m_permissions.self_assign_unassigned : m_permissions.self_assign_assigned;
		};

		std::vector<assignee_option> options;
		for(const auto& member:
		    m_users.list_users_with_capability(auth::actor::user(m_viewer_id), auth::capability::use_task_board))
		{
			options.push_back(assignee_option{.id         = member.id,
			                                  .name       = member.display_name,
			                                  .may_change = may_change(member.id)});
		}

		// A currently-assigned id that use_task_board no longer covers (a
		// removed account, or one demoted since) keeps a place, or the next
		// save would drop it without anyone asking. Never a stored name: it
		// resolves to nothing, so it is "a removed member".
		for(const auto id: loaded.assignee_ids)
		{
			if(std::ranges::contains(options, id, &assignee_option::id))
			{
				continue;
			}
			options.push_back(assignee_option{.id         = id,
			                                  .name       = std::string{auth::removed_member_name},
			                                  .may_change = may_change(id)});
		}

		m_assignees = parent->addNew<assignee_picker>("task-editor-assignees", std::move(options), loaded.assignee_ids);
		m_assignees->addStyleClass("task-side-field");
		m_assignees->changed().connect(this, &task_editor::refresh_unsaved);
		// A chip added or removed is a server round trip the browser's own
		// dirty marking never sees (the search field is data-dirty-ignore).
		m_assignees->changed().connect(this, [] { ui::mark_changed(std::string{task_form_id}); });
	}

	void task_editor::rebuild_watchers()
	{
		if(m_watchers == nullptr)
		{
			return;
		}
		m_watchers->clear();
		const auto ids = m_db.watchers_of(m_task_id);
		if(ids.empty())
		{
			ui::add_text(m_watchers, "Nobody is watching this task.", "task-side-value");
			return;
		}
		ui::add_text(m_watchers,
		             text::join_with(ids, ", ", [this](long long id) { return auth::display_name_for(m_users, id); }),
		             "task-side-value");
	}

	void task_editor::build_blockers(Wt::WContainerWidget* parent)
	{
		auto* const fieldset = add_tag(parent, "fieldset", "task-editor-blockers");
		m_blockers_section   = fieldset;
		// Adding or removing a blocker writes at once: nothing in here is
		// for Save changes (form_dirty.js).
		fieldset->setAttributeValue("data-dirty-ignore", "");
		auto* const legend   = fieldset->addNew<Wt::WText>();
		legend->setHtmlTagName("legend");
		ui::set_plain_text(legend, "Blocked by");
		rebuild_blockers();
	}

	void task_editor::rebuild_blockers()
	{
		refresh_block_marks();
		// Everything but the legend, which is the first child and must
		// survive: a fieldset that loses its legend loses the accessible name
		// of every control inside it.
		while(m_blockers_section->count() > 1)
		{
			m_blockers_section->removeWidget(m_blockers_section->widget(1));
		}
		m_blocker_picker = nullptr;
		m_blocker_field  = form_field{};
		m_blocker_candidates.clear();

		const auto listed = m_db.blockers_of(m_task_id);
		if(listed.empty())
		{
			ui::add_block(m_blockers_section, "Nothing is blocking this task.", "task-side-value");
		}

		for(const auto& blocker: listed)
		{
			auto* const row = add_tag(m_blockers_section, "div",
			                          blocker.satisfied() ? "task-editor-blocker task-editor-blocker-satisfied"
			                                              : "task-editor-blocker");

			// A link a person may open in a new tab, so a page link. A
			// finished blocker is struck through AND says so in words beside
			// it: nothing announces a line through a title.
			auto* const title = row->addNew<Wt::WAnchor>(ui::page_link(task_path(blocker.id)));
			title->setStyleClass("task-editor-blocker-title");
			// In the popup it opens in a new tab, so the board and the popup
			// stay put; mark_new_tab's text follows the struck title (a
			// WAnchor appends its own text after any child).
			const bool new_tab = m_host == editor_host::popup;
			if(blocker.satisfied())
			{
				auto* const struck = title->addNew<Wt::WText>();
				struck->setHtmlTagName("s");
				ui::set_plain_text(struck, blocker.title);
				if(new_tab)
				{
					ui::mark_new_tab(title, "");
				}
			}
			else if(new_tab)
			{
				ui::mark_new_tab(title, blocker.title);
			}
			else
			{
				ui::set_plain_text(title, blocker.title);
			}

			ui::add_text(row,
			             blocker.is_archived ? std::string{"Archived"} : std::string{status_label(blocker.task_status)},
			             "task-editor-blocker-state");

			// Permission decides whether the control EXISTS; the freeze only
			// disables one that permission offered, so an archived task shows
			// what could be done once restored.
			if(!m_permissions.edit_details)
			{
				continue;
			}
			auto* const remove = ui::add_button(row, "Remove", ui::button_kind::destructive, {}, ui::button_size::small);
			remove->setObjectName("task-editor-blocker-remove-" + std::to_string(blocker.id));
			remove->addStyleClass("task-editor-blocker-remove");
			// WHICH blocker: "Remove" repeated down the list is a set of
			// identical controls to anyone navigating by control.
			remove->setAttributeValue("aria-label", Wt::WString::fromUTF8("Remove blocker " + blocker.title));
			remove->setEnabled(!m_loaded_archived);
			const auto blocker_id = blocker.id;
			remove->clicked().connect([this, blocker_id] { perform_remove_blocker(blocker_id); });
		}

		if(!m_permissions.edit_details)
		{
			return;
		}

		auto* const add_row = add_tag(m_blockers_section, "div", "task-editor-blocker-add");
		m_blocker_field  = add_form_field(add_row, "blocker-add", "Add a blocker", std::make_unique<Wt::WComboBox>(),
		                                  false);
		m_blocker_picker = dynamic_cast<Wt::WComboBox*>(m_blocker_field.control);

		std::set<long long> already;
		for(const auto& blocker: listed)
		{
			already.insert(blocker.id);
		}
		for(const auto& candidate: m_db.list_tasks(/*include_archived=*/false))
		{
			// Never this task, never an existing link, never one already out
			// of the way: what add_blocker can still refuse is the cycle,
			// which needs the graph.
			if(candidate.id == m_task_id || already.count(candidate.id) != 0 ||
			   blocker_is_satisfied(candidate.is_archived, candidate.task_status))
			{
				continue;
			}
			m_blocker_candidates.push_back(candidate.id);
			m_blocker_picker->addItem(Wt::WString::fromUTF8(candidate.title));
		}

		auto* const submit = ui::add_button(add_row, "Add blocker", ui::button_kind::secondary, "blocker-add-submit");
		submit->clicked().connect(this, &task_editor::perform_add_blocker);

		// Disabled, never omitted, for the freeze; also with nothing to add.
		if(m_loaded_archived || m_blocker_candidates.empty())
		{
			m_blocker_picker->setEnabled(false);
			submit->setEnabled(false);
		}
	}

	void task_editor::perform_add_blocker()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		perform_add_blocker_checked(*held);
		m_settled.emit();
	}

	void task_editor::perform_add_blocker_checked(auth::capability_set held_caps)
	{
		// Every refusal goes to the summary (role="alert", shown, focused);
		// the polite region is for a confirmation.
		m_status.clear();

		const int index = m_blocker_picker->currentIndex();
		if(index < 0 || static_cast<std::size_t>(index) >= m_blocker_candidates.size())
		{
			return;
		}
		const long long blocker_id = m_blocker_candidates[static_cast<std::size_t>(index)];

		// Re-derived at WRITE time, never m_permissions: a coach can turn
		// edit_details off at any time, and this page does not re-render.
		const auto fresh = permissions_for(held_caps, m_db.settings());
		if(!fresh.edit_details)
		{
			// Adopted BEFORE the rebuild, so the forbidden controls go.
			m_permissions = fresh;
			rebuild_blockers();
			m_status.report("You are no longer permitted to change this task's blockers.");
			return;
		}

		const auto added = m_db.add_blocker(m_task_id, blocker_id, m_viewer_id);
		if(!added.has_value())
		{
			std::string message;
			switch(added.error())
			{
			case task_error::blocker_cycle:
				message = "Adding this would make the two tasks block each other.";
				break;
			case task_error::blocker_exists:
				message = "That task is already listed as a blocker.";
				break;
			case task_error::blocker_satisfied:
				message = "That task is already finished, so it cannot block anything.";
				break;
			case task_error::archived:
				message = "This task is archived, so its blockers cannot be changed.";
				break;
			default:
				message = "That blocker could not be added.";
				break;
			}
			// The rebuild FIRST: it recreates the picker's row, so an error
			// set before it would be discarded with the old one.
			rebuild_blockers();
			set_field_error(m_blocker_field, message);
			m_status.report("This blocker could not be added. Check the note below the picker.");
			return;
		}

		rebuild_blockers();
		refresh_activity();
		m_status.announce("Blocker added.");
	}

	void task_editor::perform_remove_blocker(long long blocker_id)
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		perform_remove_blocker_checked(blocker_id, *held);
		m_settled.emit();
	}

	void task_editor::perform_remove_blocker_checked(long long blocker_id, auth::capability_set held_caps)
	{
		m_status.clear();

		const auto fresh = permissions_for(held_caps, m_db.settings());
		if(!fresh.edit_details)
		{
			m_permissions = fresh;
			rebuild_blockers();
			m_status.report("You are no longer permitted to change this task's blockers.");
			return;
		}

		const auto removed = m_db.remove_blocker(m_task_id, blocker_id, m_viewer_id);
		rebuild_blockers();
		if(removed.has_value())
		{
			refresh_activity();
			m_status.announce("Blocker removed.");
			return;
		}
		m_status.report("That blocker could not be removed.");
	}

	// ── Test seams for the side panel ─────────────────────────────────────

	bool task_editor::has_status_select() const { return m_status_select != nullptr; }

	std::string task_editor::status_text_for_test() const
	{
		if(m_status_select != nullptr)
		{
			return m_status_select->currentText().toUTF8();
		}
		return m_status_text == nullptr ? std::string{} : m_status_text->text().toUTF8();
	}

	void task_editor::set_status_for_test(status s)
	{
		if(m_status_select != nullptr)
		{
			m_status_select->setCurrentIndex(status_index(s));
			change_status();
		}
	}

	void task_editor::choose_status_for_test(status s)
	{
		if(m_status_select != nullptr)
		{
			m_status_select->setCurrentIndex(status_index(s));
		}
	}

	std::optional<status> task_editor::chosen_status() const
	{
		if(m_status_select == nullptr)
		{
			return std::nullopt;
		}
		const auto index = m_status_select->currentIndex();
		if(index < 0 || static_cast<std::size_t>(index) >= all_statuses.size())
		{
			return std::nullopt;
		}
		return all_statuses[static_cast<std::size_t>(index)];
	}

	void task_editor::toggle_details_for_test() { toggle_details(); }

	bool task_editor::assignee_checked_for_test(long long user_id) const
	{
		return m_assignees != nullptr && m_assignees->is_selected(user_id);
	}

	void task_editor::set_assignee_checked_for_test(long long user_id, bool value)
	{
		if(m_assignees != nullptr)
		{
			// Forced, as a forged post could: save() must refuse what the
			// render did not offer, which only a forced choice can test.
			m_assignees->force_for_test(user_id, value);
		}
	}

	void task_editor::search_assignees_for_test(const std::string& text)
	{
		if(m_assignees != nullptr)
		{
			m_assignees->search_for_test(text);
		}
	}

	std::vector<long long> task_editor::assignee_matches_for_test() const
	{
		return m_assignees == nullptr ? std::vector<long long>{} : m_assignees->matches_for_test();
	}

	std::vector<long long> task_editor::selected_assignees() const
	{
		// Sorted (assignee_picker::selected): two saves of the same SET must
		// store the same text, or update_task's audit and the conflict
		// panel's diff see a change that never happened.
		return m_assignees == nullptr ? std::vector<long long>{} : m_assignees->selected();
	}
} // namespace tasks
