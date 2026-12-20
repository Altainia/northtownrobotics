#include "task_editor.hpp"

#include <Wt/Core/observing_ptr.hpp>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WTextArea.h>

#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include "tasks/archive_form.hpp"
#include "tasks/assignee_picker.hpp"
#include "tasks/checklist_panel.hpp"
#include "tasks/comment_thread.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/external_links.hpp"
#include "widgets/icons.hpp"
#include "widgets/md_editor.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/toast.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		// Matches task_db.cpp's own local date_text(): same format, so a
		// field this editor writes and a field task_db records in history
		// read the same on both sides of a save.
		std::string date_text(const Wt::WDate& d)
		{
			return d.isValid() ? d.toString("yyyy-MM-dd").toUTF8() : std::string{};
		}

		// The save bar's words (with JavaScript): clean, and dirty before the
		// server has named the fields.
		constexpr std::string_view no_unsaved      = "No unsaved changes.";
		constexpr std::string_view unsaved_generic = "Unsaved changes.";

		// The assignees' name in unsaved_fields(), which the pending items'
		// unmark looks for: one spelling, so a rename cannot drop that guard.
		constexpr std::string_view assignees_field = "Assignees";

		// "Title", "Title and End", "Title, Type and End".
		std::string field_list(const std::vector<std::string>& fields)
		{
			return text::join_and(fields);
		}

		// Revert's explanation: `named` is every entry of the question's list,
		// the checklist items' one among them while `pending` is above 0.
		std::string revert_explanation(std::size_t named, std::size_t pending)
		{
			if(pending == 0)
			{
				return "They go back to what was last saved, and what you typed in them is lost.";
			}
			const std::string items =
			  pending == 1 ? "the checklist item you added is removed" : "the checklist items you added are removed";
			if(named <= 1)
			{
				return "T" + items.substr(1) + ".";
			}
			return "The fields go back to what was last saved, what you typed in them is lost, and " + items + ".";
		}

		// The display layer's job, per Task 4's review carry-over: update_task
		// records type changes as bare ids ("3" -> "5") because ids are this
		// project's rule for audit rows — a renamed or deleted type must not
		// rewrite history. Resolving the id to a name happens here, at
		// render time, never by changing what is stored.
		std::string type_name_for(long long id, const std::map<long long, std::string>& names)
		{
			if(id == 0)
			{
				return "No type";
			}
			const auto it = names.find(id);
			return it == names.end() ? "a deleted type" : it->second;
		}

		// Resolves every assignee id to a display name, at render time,
		// never by changing what task_db stores — the same discipline
		// type_name_for applies to a task's type. auth::display_name_for
		// supplies the fallback for an id that no longer resolves, the same
		// one every other screen shows: auth_event and revision_record both
		// keep ids only, deliberately, so a removed account leaves legible
		// history without leaving a person's name in the database, and this
		// display must not become the exception.
		std::string assignee_list_text(const std::vector<long long>& ids, auth::user_db& users)
		{
			if(ids.empty())
			{
				return "Nobody";
			}
			return text::join_with(ids, ", ", [&users](long long id) { return auth::display_name_for(users, id); });
		}

		std::map<long long, std::string> current_type_names(task_db& db)
		{
			std::map<long long, std::string> names;
			for(const auto& t: db.list_types())
			{
				names.emplace(t.id, t.name);
			}
			return names;
		}
	} // namespace

	task_editor::task_editor(task_db& db, long long task_id, permissions viewer_permissions,
	                         auth::capability_set viewer_capabilities, ui::actor_check check, long long viewer_id,
	                         auth::user_db& users, std::filesystem::path media_dir, std::string site_url,
	                         display::date_format formats, const std::chrono::time_zone* zone, editor_host host,
	                         popup_host hooks, ui::confirm_popup* confirm):
	  m_db{db},
	  m_task_id{task_id},
	  m_permissions{std::move(viewer_permissions)},
	  m_viewer_capabilities{viewer_capabilities},
	  m_check{std::move(check)},
	  m_viewer_id{viewer_id},
	  m_users{users},
	  m_media_dir{std::move(media_dir)},
	  m_site_url{std::move(site_url)},
	  m_formats{formats},
	  m_zone{zone},
	  m_host{host},
	  m_hooks{std::move(hooks)},
	  m_confirm{confirm}
	{
		setStyleClass("task-editor");
		// Once, not per rebuild: the menu it closes is rebuilt, the signal is not.
		m_more_outside.pressed().connect([this] { close_more(false); });
		// The copy popup before the first draw, so the menu that draws Copy…
		// knows it is there (Copying a task, spec 2026-12-17 Part 2): for
		// create_tasks, never on a review task, which offers no Copy…. Built
		// once, never in rebuild(), as the archive popup is.
		if(const auto task = m_db.find_task(m_task_id);
		   m_permissions.create_tasks && task.has_value() && !task->review.has_value())
		{
			m_copy_dialog = addNew<ui::modal_dialog>("task-copy-dialog", "Copy this task");
		}
		rebuild();
		// The archive popup, built once with the page and never again (see
		// the header): only its content is refilled, and that is plain divs.
		if(m_permissions.archive_tasks)
		{
			m_dialog = addNew<ui::modal_dialog>("archive-dialog", "Archive this task?");
		}
	}

	void task_editor::live_update()
	{
		live_checklists(current_live_facts());
	}

	void task_editor::live_checklists(const ui::live_facts& facts)
	{
		if(m_checklists != nullptr)
		{
			m_checklists->live_update(facts);
		}
	}

	void task_editor::rebuild()
	{
		// Every pointer into the old body goes with it. Reset explicitly
		// first: the "no longer exists" branch returns early, and a stale
		// pointer left behind would outlive this call into the seams and the
		// guards in save() and toggle_archive().
		m_crumb_title = nullptr;
		m_heading     = nullptr;
		m_meta        = nullptr;
		m_block_marks = nullptr;
		m_watch       = nullptr;
		m_more        = nullptr;
		m_more_menu   = nullptr;
		m_more_wrap   = nullptr;
		m_more_outside.disarm();
		m_archive        = nullptr;
		m_copy           = nullptr;
		m_details_toggle = nullptr;
		m_details_body   = nullptr;
		m_status_select  = nullptr;
		m_status_text    = nullptr;
		m_type           = {};
		m_type_ids.clear();
		m_start_date       = {};
		m_end_date         = {};
		m_assignees        = nullptr;
		m_watchers         = nullptr;
		m_blockers_section = nullptr;
		m_blocker_field    = {};
		m_blocker_picker   = nullptr;
		m_blocker_candidates.clear();
		m_title             = {};
		m_description_field = {};
		m_description       = nullptr;
		m_preview           = nullptr;
		m_checklists        = nullptr;
		m_activity_host     = nullptr;
		m_feed              = nullptr;
		m_conflict_detail   = nullptr;
		m_save_bar          = nullptr;
		m_save              = nullptr;
		m_unsaved           = nullptr;
		m_revert            = nullptr;

		// A NEW div each time, not the old one cleared: a subtree added under
		// a new element is written as HTML in an Ajax update, rather than
		// created element by element (see widgets/disclosure.hpp).
		if(m_body != nullptr)
		{
			removeWidget(m_body);
		}
		m_body = insertWidget(0, std::make_unique<Wt::WContainerWidget>());
		m_body->setStyleClass("task-page");

		// render_tasks_screen already 404s a task that does not exist, and
		// task_db has no delete_task, so this is for a constructor called
		// directly, as the tests do.
		const auto loaded = m_db.find_task(m_task_id);
		if(!loaded)
		{
			ui::add_block(m_body, "This task no longer exists.");
			return;
		}

		m_loaded_version      = loaded->version;
		m_loaded_title        = loaded->title;
		m_loaded_description  = loaded->description;
		m_loaded_type_id      = loaded->type_id;
		m_loaded_start_date   = loaded->start_date;
		m_loaded_end_date     = loaded->end_date;
		m_loaded_assignee_ids = loaded->assignee_ids;
		m_loaded_status       = loaded->task_status;
		m_loaded_archived     = loaded->is_archived;
		m_review_locked       = loaded->review.has_value();

		build_header(m_body);

		// Said once, under the heading, before any of the controls it
		// explains the absence of.
		if(m_loaded_archived)
		{
			ui::add_block(m_body,
			              "This task is archived. Its details, comments and attachments are read-only until it is "
			              "restored.",
			              "task-archived-notice")
			  ->setId("task-archived-notice");
		}

		m_status.attach(m_body, "task-editor-summary");

		// The freeze outranks every permission: an archived task's details
		// are read-only even for a coach. The data layer refuses the write
		// regardless (task_error::archived); this is the form not offering it.
		const bool editable = m_permissions.edit_details && !m_loaded_archived && !m_review_locked;

		auto* const columns = m_body->addNew<Wt::WContainerWidget>();
		columns->setStyleClass("task-page-columns");
		// The side panel first: on a phone the details come before the
		// description and the activity, collapsed under "Details".
		build_details(columns, *loaded, editable);
		build_main(columns, *loaded, editable);

		// Just above the save bar: what a stale save is about.
		m_conflict_detail = m_body->addNew<Wt::WContainerWidget>();
		m_conflict_detail->setId("task-conflict");
		m_conflict_detail->setStyleClass("conflict-detail");

		build_save_bar(m_body);

		update_preview();
		refresh_unsaved();
	}

	void task_editor::build_main(Wt::WContainerWidget* parent, const task_entry& loaded, bool editable)
	{
		auto* const main = parent->addNew<Wt::WContainerWidget>();
		main->setStyleClass("task-main");

		if(!editable && !m_loaded_archived && !m_review_locked)
		{
			ui::add_block(main, "You do not have permission to edit this task's details.", "field-help");
		}

		m_title = add_form_field(main, "task-editor-title", "Title", std::make_unique<Wt::WLineEdit>(), true);
		m_title.control->setValueText(Wt::WString::fromUTF8(loaded.title));
		m_title.control->changed().connect(this, &task_editor::refresh_unsaved);
		m_title.control->setEnabled(editable);

		build_description(main, loaded, editable);

		// The checklists, written at once and never part of the task form's
		// fields, but for the items added there, which wait for Save changes
		// (checklist_pending_changed); what they may do is decided inside
		// (edit_details, archived, review).
		const bool in_popup = m_host == editor_host::popup;
		m_checklists =
		  main->addNew<checklist_panel>(m_db, m_task_id, m_permissions,
		                                checklist_panel_deps{.users           = m_users,
		                                                     .check           = m_check,
		                                                     .viewer_id       = m_viewer_id,
		                                                     .formats         = m_formats,
		                                                     .zone            = m_zone,
		                                                     .heading_level   = in_popup ? 3 : 2,
		                                                     .confirm         = m_confirm,
		                                                     .history_changed = [this] { refresh_activity(); }});
		m_checklists->settled().connect(this, [this] { m_settled.emit(); });
		m_checklists->pending_changed().connect(this, &task_editor::checklist_pending_changed);

		// Activity: the task's events in words, its comments and its
		// attachments in one list, then the comment box.
		auto* const activity = main->addNew<Wt::WContainerWidget>();
		activity->setHtmlTagName("section");
		activity->setStyleClass("task-activity");
		activity->setAttributeValue("aria-labelledby", "task-activity-heading");
		// Under the popup's own <h2>, one level down.
		ui::add_heading(activity, section_heading_tag(), "Activity")->setId("task-activity-heading");
		m_activity_host = activity->addNew<Wt::WContainerWidget>();
		m_activity_host->setStyleClass("task-activity-feed");

		// Every argument passed straight through from this widget's own
		// members, never re-derived.
		m_feed = m_activity_host->addNew<comment_thread>(m_db, m_task_id, m_viewer_capabilities, m_check, m_viewer_id,
		                                                 m_users, m_media_dir, m_site_url, m_formats, m_zone,
		                                                 own_link_mode(), m_confirm);
		// Owned by the feed's signal, so it goes when a rebuild replaces the feed.
		m_feed->settled().connect(this, [this] { m_settled.emit(); });
	}

	void task_editor::refresh_activity()
	{
		if(m_feed != nullptr)
		{
			m_feed->refresh();
		}
	}

	void task_editor::build_description(Wt::WContainerWidget* parent, const task_entry& loaded, bool editable)
	{
		auto* const section = parent->addNew<Wt::WContainerWidget>();
		section->setStyleClass("task-description field");

		m_description = section->addNew<Wt::WTextArea>();
		m_description->setId("task-editor-description");
		m_description->setRows(5);
		m_description->setText(Wt::WString::fromUTF8(loaded.description));
		m_description_field.control = m_description;

		if(!editable)
		{
			// Someone who cannot edit the description is shown it as it
			// reads, with no field and no toolbar. The (disabled) field stays,
			// hidden, so every comparison with it holds.
			m_description->setEnabled(false);
			m_description->setHidden(true);
			ui::add_block(section, "Description", "task-description-label");
			m_preview = section->addNew<Wt::WText>();
			m_preview->setInline(false);
			m_preview->setStyleClass("task-description-preview prose");
			update_preview();
			return;
		}

		auto* const label = section->insertNew<Wt::WLabel>(0);
		ui::set_plain_text(label, "Description");
		label->setBuddy(m_description);
		m_description->changed().connect(this, &task_editor::refresh_unsaved);
		// The Markdown line behind the label's "?", in the field's description
		// (task-editor-description-help-text).
		ui::add_field_help(m_description_field, "Description", "Markdown: **bold**, _italic_, [links](https://...).");

		// The shared Markdown editor: a toolbar, Write / Preview and the
		// server's preview, the same as every other Markdown field.
		auto* const editor = ui::add_md_editor(section, m_description, "task-description", m_site_url);
		editor->set_own_links(own_link_mode());
	}

	void task_editor::update_preview()
	{
		if(m_preview == nullptr)
		{
			return;
		}
		// XHTML is the deliberate exception to "Plain before text": the
		// content comes from content::markdown_to_html, which runs cmark
		// WITHOUT CMARK_OPT_UNSAFE (test_markdown.cpp pins it), so raw HTML
		// and dangerous link schemes are stripped before this line runs.
		m_preview->setTextFormat(Wt::TextFormat::XHTML);
		m_preview->setText(ui::render_markdown(m_description->text().toUTF8(), m_site_url, own_link_mode()));
	}

	void task_editor::build_save_bar(Wt::WContainerWidget* parent)
	{
		// A bar whenever there is ANYTHING a save could do: edit_details
		// governs the fields, and the four assignment toggles the picker —
		// two gates a coach sets independently, so neither alone decides.
		const bool editable             = m_permissions.edit_details;
		const bool can_change_assignees = m_permissions.self_assign_unassigned || m_permissions.self_assign_assigned ||
		                                  m_permissions.abandon || m_permissions.reassign;
		if(m_loaded_archived || m_review_locked || !(editable || can_change_assignees))
		{
			return;
		}

		// The form form_dirty.js watches: the whole page, so typing in any
		// field Save changes saves (the title, the description, the side
		// panel's Type, dates and assignees) marks it. What saves the moment
		// it changes is data-dirty-ignore (the Status select, Blocked by,
		// the comment box), and a comment's own edit form is its own,
		// closer form (comment_thread).
		ui::track_dirty(parent, std::string{task_form_id});

		m_save_bar = parent->addNew<Wt::WContainerWidget>();
		m_save_bar->setId("task-save-bar");
		m_save_bar->setStyleClass("task-save-bar");

		// What is unsaved, and Discard, need the server to hear each change
		// as it happens: with JavaScript only. Without it the bar is Save.
		m_save_bar
		  ->addNew<ui::scripted_slot>(
		    [this](Wt::WContainerWidget* slot) {
			    m_unsaved = ui::add_text(slot, "", "task-unsaved");
			    m_unsaved->setId("task-unsaved");
			    // The words follow the form's mark as the person types
			    // (form_dirty.js), so they never disagree with Save
			    // changes; refresh_unsaved names the fields once the
			    // server has heard of them.
			    ui::follow_dirty_label(m_unsaved, std::string{task_form_id}, unsaved_generic, no_unsaved);
			    // Where focus goes when Save changes, holding it, is
			    // disabled by a save: the summary is hidden then.
			    m_unsaved->setAttributeValue("tabindex", "-1");

			    // Reverting loses what was typed: it asks first, in the
			    // screen's popup, naming the fields, with "Keep changes"
			    // focused. No popup to ask in, no Revert.
			    if(m_confirm != nullptr)
			    {
				    m_revert =
				      ui::add_button(slot, "Revert changes\xE2\x80\xA6", ui::button_kind::secondary, "task-revert");
				    m_revert->setAttributeValue("type", "button");
				    m_revert->clicked().connect(this, &task_editor::ask_revert);
			    }
			    refresh_unsaved();
		    },
		    [](Wt::WContainerWidget*) {})
		  ->setStyleClass("task-save-bar-status");

		m_save = ui::add_button(m_save_bar, "Save changes", ui::button_kind::primary, "save-task");
		// Disabled while clean, focus on it then goes to "No unsaved
		// changes." (with JavaScript, the only time it is disabled), never to
		// the summary, which a successful save hides.
		ui::follow_dirty(m_save, std::string{task_form_id}, "Save changes", "task-unsaved");
		m_save->clicked().connect(this, &task_editor::save);
	}

	bool task_editor::has_unsaved_work() const
	{
		return !unsaved_fields().empty() || (m_feed != nullptr && m_feed->has_draft()) ||
		       (m_checklists != nullptr && m_checklists->has_draft());
	}

	std::vector<std::string> task_editor::unsaved_fields() const
	{
		std::vector<std::string> out;
		if(m_title.control == nullptr)
		{
			return out;
		}
		if(m_title.control->valueText().toUTF8() != m_loaded_title)
		{
			out.emplace_back("Title");
		}
		if(m_description->text().toUTF8() != m_loaded_description)
		{
			out.emplace_back("Description");
		}
		if(selected_type_id() != m_loaded_type_id)
		{
			out.emplace_back("Type");
		}
		if(m_start_date.control->valueText().toUTF8() != date_text(m_loaded_start_date))
		{
			out.emplace_back("Start");
		}
		if(m_end_date.control->valueText().toUTF8() != date_text(m_loaded_end_date))
		{
			out.emplace_back("End");
		}
		auto loaded = m_loaded_assignee_ids;
		std::ranges::sort(loaded);
		if(selected_assignees() != loaded)
		{
			out.emplace_back(assignees_field);
		}
		if(const auto pending = pending_items(); pending > 0)
		{
			out.push_back(pending == 1 ? std::string{"1 checklist item"} : std::to_string(pending) + " checklist items");
		}
		return out;
	}

	std::size_t task_editor::pending_items() const
	{
		return m_checklists == nullptr ? 0 : m_checklists->pending_count();
	}

	void task_editor::checklist_pending_changed()
	{
		refresh_unsaved();
		if(m_save == nullptr)
		{
			return;
		}
		if(pending_items() == 0)
		{
			// The items marked the form and are gone. refresh_unsaved settled a
			// form with nothing else unsaved; with a field still typed the mark
			// is withdrawn instead, so the fields alone decide, and typing them
			// back leaves the form clean. Not while another server mark stands:
			// the assignees (their chips are buttons) or a stale save's adopted
			// row, which the browser's own comparison cannot see.
			const auto fields = unsaved_fields();
			if(fields.empty() || m_marked_for_fields || std::ranges::contains(fields, std::string{assignees_field}))
			{
				return;
			}
			ui::unmark_changed(std::string{task_form_id});
			if(m_host == editor_host::popup)
			{
				if(auto* const app = Wt::WApplication::instance(); app != nullptr)
				{
					app->doJavaScript("if(window.ntrDialog){ntrDialog.undirtyFrom('task-checklists');}");
				}
			}
			return;
		}
		// Nothing was typed into a field of the form: the server marks it, so
		// Save is enabled, leaving asks, and the words name the items.
		ui::mark_changed(std::string{task_form_id});
		// The quick look's close asks too: an item's Add is a button, which
		// dialog.js never sees as work (as the assignee picker's chips).
		if(m_host == editor_host::popup)
		{
			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->doJavaScript("if(window.ntrDialog){ntrDialog.dirtyFrom('task-checklists');}");
			}
		}
	}

	void task_editor::refresh_unsaved()
	{
		if(m_unsaved == nullptr)
		{
			return;
		}
		const auto fields = unsaved_fields();
		// form_dirty.js compares each field with what it was loaded with, so
		// a field typed and put back is clean there already, and the status
		// words follow that mark. The server's comparison adds the names of
		// the fields and, when it finds nothing, settles the form: a value
		// the browser holds differently but the server reads the same (a
		// date) is no change either. A settle, not a clean: typing in another
		// field while this round trip was in flight is not yet in that
		// comparison, and the browser keeps the form dirty for it.
		const bool track = m_save != nullptr;
		if(fields.empty())
		{
			ui::set_plain_text(m_unsaved, std::string{no_unsaved});
			m_unsaved->setAttributeValue("data-dirty-label", Wt::WString::fromUTF8(std::string{unsaved_generic}));
			if(m_revert != nullptr)
			{
				m_revert->hide();
			}
			if(track)
			{
				// settle_clean is ignored over unsent typing, so this can lag the browser in a stale adopt.
				m_marked_for_fields = false;
				ui::settle_clean(std::string{task_form_id});
			}
			return;
		}
		const std::string named = "Unsaved changes: " + field_list(fields) + ".";
		ui::set_plain_text(m_unsaved, named);
		m_unsaved->setAttributeValue("data-dirty-label", Wt::WString::fromUTF8(named));
		if(m_revert != nullptr)
		{
			m_revert->show();
		}
	}

	void task_editor::ask_revert()
	{
		const auto fields = unsaved_fields();
		if(fields.empty() || m_confirm == nullptr || m_revert == nullptr)
		{
			refresh_unsaved();
			return;
		}
		// Watched, not captured raw: the popup outlives a quick look's editor.
		Wt::Core::observing_ptr<task_editor> self{this};
		m_confirm->ask(
		  ui::confirmation{
		    .question     = "Revert your changes to " + field_list(fields) + "?",
		    .explanation  = revert_explanation(fields.size(), pending_items()),
		    .safe_label   = "Keep changes",
		    .action_label = "Revert changes",
		    .action_kind  = ui::button_kind::destructive,
		    .id           = "task-revert",
		    .must_type    = std::nullopt,
		    .on_confirm =
		      [self](const std::string&) {
			      if(self)
			      {
				      self->revert();
			      }
		      },
		    .on_cancel = {},
		    .details   = {},
		  },
		  *m_revert);
	}

	void task_editor::revert()
	{
		if(m_checklists != nullptr)
		{
			m_checklists->discard_pending();
		}
		clear_field_error(m_title);
		clear_field_error(m_start_date);
		clear_field_error(m_end_date);
		m_conflict_detail->clear();

		m_title.control->setValueText(Wt::WString::fromUTF8(m_loaded_title));
		m_description->setText(Wt::WString::fromUTF8(m_loaded_description));
		if(const auto found = std::ranges::find(m_type_ids, m_loaded_type_id); found != m_type_ids.end())
		{
			dynamic_cast<Wt::WComboBox*>(m_type.control)->setCurrentIndex(static_cast<int>(found - m_type_ids.begin()));
		}
		m_start_date.control->setValueText(Wt::WString::fromUTF8(date_text(m_loaded_start_date)));
		m_end_date.control->setValueText(Wt::WString::fromUTF8(date_text(m_loaded_end_date)));
		m_assignees->set_selected(m_loaded_assignee_ids);
		update_preview();

		refresh_unsaved();
		if(m_save != nullptr)
		{
			m_marked_for_fields = false;
			ui::mark_clean(std::string{task_form_id});
		}
		m_status.announce("Your changes were reverted.");
		m_title.control->setFocus(true);
		// Revert changes… is hidden now: the question's close returns focus
		// to Title instead.
		if(m_confirm != nullptr && m_confirm->is_open())
		{
			m_confirm->return_focus_to(*m_title.control);
		}
		m_settled.emit();
	}

	Wt::WFormWidget* task_editor::first_control() const
	{
		if(m_title.control != nullptr && m_title.control->isEnabled())
		{
			return m_title.control;
		}
		// Otherwise the first control a person could press or type in, in
		// the order the page draws them (the Watch toggle, for a viewer
		// who may not edit).
		// Hidden is asked of each widget on the way down rather than with
		// isVisible(), which also asks whether the editor is on a page yet:
		// a host asks before it opens the popup.
		const auto first = [](Wt::WWidget* widget, const auto& self) -> Wt::WFormWidget* {
			if(widget->isHidden())
			{
				return nullptr;
			}
			if(auto* const control = dynamic_cast<Wt::WFormWidget*>(widget))
			{
				return control->isEnabled() ? control : nullptr;
			}
			if(auto* const box = dynamic_cast<Wt::WContainerWidget*>(widget))
			{
				for(int i = 0; i < box->count(); ++i)
				{
					if(auto* const found = self(box->widget(i), self))
					{
						return found;
					}
				}
			}
			return nullptr;
		};
		return m_body == nullptr ? nullptr : first(m_body, first);
	}

	std::string task_editor::title_value() const
	{
		return m_title.control->valueText().toUTF8();
	}

	std::string task_editor::description_value() const
	{
		return m_description->text().toUTF8();
	}

	void task_editor::add_blocker_for_test(std::size_t candidate_index)
	{
		if(m_blocker_picker != nullptr)
		{
			m_blocker_picker->setCurrentIndex(static_cast<int>(candidate_index));
			perform_add_blocker();
		}
	}

	void task_editor::remove_blocker_for_test(long long blocker_id)
	{
		perform_remove_blocker(blocker_id);
	}

	void task_editor::post_comment_for_test()
	{
		if(m_feed != nullptr)
		{
			m_feed->post_for_test();
		}
	}

	void task_editor::set_comment_body_for_test(const std::string& body)
	{
		if(m_feed != nullptr)
		{
			m_feed->set_body_for_test(body);
		}
	}

	void task_editor::set_title_for_test(const std::string& title)
	{
		m_title.control->setValueText(Wt::WString::fromUTF8(title));
		refresh_unsaved();
	}

	void task_editor::set_start_date_for_test(const std::string& text)
	{
		m_start_date.control->setValueText(Wt::WString::fromUTF8(text));
		refresh_unsaved();
	}

	void task_editor::set_end_date_for_test(const std::string& text)
	{
		m_end_date.control->setValueText(Wt::WString::fromUTF8(text));
		refresh_unsaved();
	}

	void task_editor::prefill_comment(const std::string& text)
	{
		if(m_feed != nullptr)
		{
			m_feed->prefill(text);
		}
	}

	std::string task_editor::comment_body_for_test() const
	{
		return m_feed != nullptr ? m_feed->body_for_test() : std::string{};
	}

	void task_editor::save_for_test()
	{
		save();
	}

	std::string task_editor::summary_text() const
	{
		return m_status.summary()->text().toUTF8();
	}

	bool task_editor::has_save_control() const
	{
		return m_save != nullptr;
	}

	bool task_editor::has_conflict_detail() const
	{
		return m_conflict_detail->count() > 0;
	}

	bool task_editor::title_enabled_for_test() const
	{
		return m_title.control->isEnabled();
	}

	std::string task_editor::unsaved_text_for_test() const
	{
		return m_unsaved == nullptr ? std::string{} : m_unsaved->text().toUTF8();
	}


	void task_editor::adopt_current_state(const task_entry& now)
	{
		m_loaded_version      = now.version;
		m_loaded_title        = now.title;
		m_loaded_description  = now.description;
		m_loaded_type_id      = now.type_id;
		m_loaded_start_date   = now.start_date;
		m_loaded_end_date     = now.end_date;
		m_loaded_assignee_ids = now.assignee_ids;
		m_loaded_status       = now.task_status;
		m_loaded_archived     = now.is_archived;
		// Whatever this adopts was a write (ours, or the one that made ours
		// stale), and the feed says what it was.
		refresh_activity();
	}

	void task_editor::rebuild_conflict_detail(const std::optional<task_entry>& now)
	{
		m_conflict_detail->clear();
		if(!now)
		{
			// The task itself is gone. Nothing more specific to show than
			// the summary message already gives.
			return;
		}

		const auto names = current_type_names(m_db);

		ui::add_heading(m_conflict_detail, section_heading_tag(), "What changed");

		auto* const list = m_conflict_detail->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("dl");

		// field — theirs — yours, using TextFormat::Plain on every value:
		// every one of these strings can contain person-typed text (a title,
		// a description) and none of it has been through markdown_to_html.
		const auto add_row = [list](const std::string& field, const std::string& theirs, const std::string& yours) {
			ui::add_tagged(list, "dt", field);

			ui::add_tagged(list, "dd", "Theirs: " + theirs);

			ui::add_tagged(list, "dd", "Yours: " + yours);
		};

		const auto yours_title       = m_title.control->valueText().toUTF8();
		const auto yours_description = m_description->text().toUTF8();
		const auto yours_type        = selected_type_id();
		const auto yours_start       = parsed_start_date();
		const auto yours_end         = parsed_end_date();
		const auto yours_assignees   = selected_assignees();

		if(now->title != yours_title)
		{
			add_row("Title", now->title, yours_title);
		}
		if(now->description != yours_description)
		{
			add_row("Description", now->description, yours_description);
		}
		if(now->type_id != yours_type)
		{
			add_row("Type", type_name_for(now->type_id, names), type_name_for(yours_type, names));
		}
		if(date_text(now->start_date) != date_text(yours_start))
		{
			add_row("Start", date_text(now->start_date), date_text(yours_start));
		}
		if(date_text(now->end_date) != date_text(yours_end))
		{
			add_row("End", date_text(now->end_date), date_text(yours_end));
		}
		if(now->assignee_ids != yours_assignees)
		{
			add_row("Assignees", assignee_list_text(now->assignee_ids, m_users),
			        assignee_list_text(yours_assignees, m_users));
		}
	}

	bool task_editor::assignee_change_permitted(const permissions& fresh, const std::vector<long long>& next) const
	{
		const bool loaded_had_nobody = m_loaded_assignee_ids.empty();

		for(const auto id: next)
		{
			const bool was_present = std::ranges::contains(m_loaded_assignee_ids, id);
			if(was_present)
			{
				continue;
			}
			// Added.
			if(id == m_viewer_id)
			{
				if(!(loaded_had_nobody ? fresh.self_assign_unassigned : fresh.self_assign_assigned))
				{
					return false;
				}
			}
			else if(!fresh.reassign)
			{
				return false;
			}
		}

		for(const auto id: m_loaded_assignee_ids)
		{
			const bool still_present = std::ranges::contains(next, id);
			if(still_present)
			{
				continue;
			}
			// Removed.
			if(id == m_viewer_id)
			{
				if(!fresh.abandon)
				{
					return false;
				}
			}
			else if(!fresh.reassign)
			{
				return false;
			}
		}

		return true;
	}

	long long task_editor::selected_type_id() const
	{
		const auto* const combo = dynamic_cast<Wt::WComboBox*>(m_type.control);
		const auto        index = combo->currentIndex();
		if(index < 0 || static_cast<std::size_t>(index) >= m_type_ids.size())
		{
			return 0;
		}
		return m_type_ids[static_cast<std::size_t>(index)];
	}

	Wt::WDate task_editor::parsed_start_date() const
	{
		const auto text = m_start_date.control->valueText().toUTF8();
		return text.empty() ? Wt::WDate{} : Wt::WDate::fromString(Wt::WString::fromUTF8(text), "yyyy-MM-dd");
	}

	Wt::WDate task_editor::parsed_end_date() const
	{
		const auto text = m_end_date.control->valueText().toUTF8();
		return text.empty() ? Wt::WDate{} : Wt::WDate::fromString(Wt::WString::fromUTF8(text), "yyyy-MM-dd");
	}

	void task_editor::finish_save(bool fields_saved, std::optional<status> moved_to, const std::string& status_note)
	{
		// After the fields: each checklist's pending items in a write of its
		// own, which never raises the task's version.
		const auto committed = m_checklists == nullptr ? pending_commit{} : m_checklists->commit_pending();
		refresh_unsaved();
		const auto moved =
		  moved_to.has_value() ? ", and moved to " + std::string{status_label(*moved_to)} : std::string{};
		const auto saved = "Saved" + moved + ".";
		// Some written and some not: the toast names what was.
		const auto saved_part = fields_saved ? "Saved the task's fields" + moved + "."
		                        : committed.added == 1
		                          ? std::string{"Added 1 checklist item."}
		                          : "Added " + std::to_string(committed.added) + " checklist items.";
		if(committed.closed)
		{
			// The task was archived, deleted or locked for review since this
			// form loaded: the panel is read-only now, and the words of the
			// items it could not add are kept in the note, to copy.
			const std::string lead = fields_saved ? "The checklist items were not added" : "This task was not saved";
			std::string       message;
			switch(*committed.closed)
			{
			case checklist_error::archived:
				message = lead + ": it has been archived, and an archived task is read-only. Reload the page to see "
				                 "it as it now stands.";
				break;
			case checklist_error::review_locked:
				message = std::string{review_locked_sentence};
				break;
			default:
				message = lead + ": it no longer exists.";
				break;
			}
			if(!status_note.empty())
			{
				message = status_note + " " + message;
			}
			if(fields_saved)
			{
				m_marked_for_fields = false;
				ui::mark_clean(std::string{task_form_id});
				ui::toast(saved_part);
			}
			if(!unsaved_fields().empty())
			{
				ui::mark_changed(std::string{task_form_id});
				m_marked_for_fields = true;
			}
			m_status.report(message, committed.lost);
			return;
		}
		if(committed.refusals.empty())
		{
			m_marked_for_fields = false;
			ui::mark_saved(m_save, std::string{task_form_id});
			if(status_note.empty())
			{
				m_status.announce(saved);
			}
			else
			{
				// The fields were saved and the status was not: both are
				// true, so the toast is raised beside the alert rather than
				// through announce(), whose toast an alert would take down.
				// The part refused stays in place, where it can be read again.
				ui::toast(saved);
				m_status.alert(status_note);
			}
			return;
		}
		// Items the store refused stay pending, and the form dirty for them
		// alone: what was written is clean.
		if(fields_saved)
		{
			m_marked_for_fields = false;
			ui::mark_clean(std::string{task_form_id});
		}
		ui::mark_changed(std::string{task_form_id});
		if(fields_saved || committed.added > 0)
		{
			ui::toast(saved_part);
		}
		std::string message = status_note;
		for(const auto& refusal: committed.refusals)
		{
			message += (message.empty() ? "" : " ") + refusal;
		}
		m_status.report(message);
	}

	void task_editor::save()
	{
		// The sign-in first (ui::actor_check): signed out, the tab is already
		// on /members and nothing below may run.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		save_checked(*held);
		m_settled.emit();
	}

	void task_editor::save_checked(auth::capability_set held_caps)
	{
		clear_field_error(m_title);
		clear_field_error(m_start_date);
		clear_field_error(m_end_date);
		m_status.clear();
		// Cleared unconditionally, not just on success: the conflict panel's
		// whole job is to explain a CURRENT conflict. Every path below either
		// leaves it empty (success, a validation refusal, a permission
		// refusal, the generic failure) or repopulates it fresh (the stale
		// branch, via rebuild_conflict_detail). Without this, pressing Save
		// again after a conflict and succeeding left the "What changed /
		// Theirs / Yours" panel on screen describing a conflict that had
		// already been resolved by that very save.
		m_conflict_detail->clear();

		const auto typed_title = m_title.control->valueText().toUTF8();
		if(typed_title.empty())
		{
			set_field_error(m_title, "A task needs a title.");
			m_status.report("This task could not be saved. Check the fields marked.");
			return;
		}

		// A non-empty date this build cannot parse is refused with a field
		// error, never silently treated as "no date": parsed_start_date()/
		// parsed_end_date() return an invalid WDate for BOTH an empty field
		// and unparseable text, and only the first is a real "no date" — see
		// their header comments. Silently discarding what someone typed
		// here is the exact defect class the conflict-recovery panel below
		// exists to prevent, at a different address.
		bool       has_date_error = false;
		const auto start_text     = m_start_date.control->valueText().toUTF8();
		if(!start_text.empty() && !parsed_start_date().isValid())
		{
			set_field_error(m_start_date, "Enter a date like 2026-03-12, or leave it empty.");
			has_date_error = true;
		}
		const auto end_text = m_end_date.control->valueText().toUTF8();
		if(!end_text.empty() && !parsed_end_date().isValid())
		{
			set_field_error(m_end_date, "Enter a date like 2026-03-12, or leave it empty.");
			has_date_error = true;
		}
		else if(parsed_start_date().isValid() && parsed_end_date().isValid() &&
		        parsed_end_date() < parsed_start_date())
		{
			set_field_error(m_end_date, std::string{end_before_start});
			has_date_error = true;
		}
		if(has_date_error)
		{
			m_status.report("This task could not be saved. Check the fields marked.");
			return;
		}

		// Re-derive authority at WRITE time, from the capabilities the
		// re-check just read and the database's CURRENT settings, never
		// m_permissions: a form rendered before a coach tightened the
		// toggles, or before the coach was made a student, must not save
		// under the old rules.
		const auto fresh = permissions_for(held_caps, m_db.settings());

		// Adopted, so any section rebuilt after this point renders against
		// what is true now. This is the whole of what this path does about
		// stale controls, and the restraint is deliberate.
		//
		// The fields below are NOT disabled and this form is NOT rebuilt,
		// unlike toggle_archive()'s button above. Every one of them holds
		// text the viewer typed and has not saved. Someone who loses
		// edit_details mid-edit still needs to read that text and copy it
		// somewhere before they lose it, and disabling the inputs -- or
		// rebuilding the form, which reloads them from the database --
		// destroys exactly the work the refusal is already telling them they
		// cannot store. A Save button that keeps refusing with a clear
		// message is the lesser harm by a wide margin.
		//
		// So: do not "finish the job" here by disabling these fields. That
		// is not an oversight, and the refusal message below is the whole
		// remedy this path is meant to offer.
		m_permissions = fresh;

		const auto typed_description = m_description->text().toUTF8();
		const auto typed_type        = selected_type_id();
		const auto typed_start       = parsed_start_date();
		const auto typed_end         = parsed_end_date();

		// edit_details governs ONLY these five fields, and the check applies
		// only when one of them actually differs from what this form
		// loaded — comparing against m_loaded_*, never re-read from the
		// database, for the identical reason m_loaded_version is never
		// re-read: the point is to catch what THIS person changed, not
		// whatever the row happens to say right now. A member who holds
		// only, say, self_assign_unassigned must still be able to save an
		// assignment change with every one of these fields left exactly as
		// loaded.
		const bool details_changed = typed_title != m_loaded_title || typed_description != m_loaded_description ||
		                             typed_type != m_loaded_type_id ||
		                             date_text(typed_start) != date_text(m_loaded_start_date) ||
		                             date_text(typed_end) != date_text(m_loaded_end_date);
		// A pending checklist item is a change to the task's details too.
		const auto pending = pending_items();
		if((details_changed || pending > 0) && !fresh.edit_details)
		{
			m_status.report("You are no longer permitted to edit this task's details.");
			return;
		}

		const auto typed_assignees = selected_assignees();
		if(!assignee_change_permitted(fresh, typed_assignees))
		{
			m_status.report("You are no longer permitted to make that assignment change.");
			return;
		}

		update_fields fields;
		fields.title        = typed_title;
		fields.description  = typed_description;
		fields.type_id      = typed_type;
		fields.start_date   = typed_start;
		fields.end_date     = typed_end;
		fields.assignee_ids = typed_assignees;

		// A Status chosen but not yet moved: without JavaScript the select's
		// change reaches the server only with this press. With move_cards
		// the task moves first (the end of that column, as Move puts it),
		// then the fields are saved on the version the move left; without
		// it, the fields are saved and the reply says the status was not.
		// With JavaScript the select has already moved the task, so the two
		// agree and nothing happens here.
		std::optional<status> moved_to;
		std::string           status_note;
		const auto            chosen        = chosen_status();
		const bool            status_chosen = chosen.has_value() && *chosen != m_loaded_status;
		if(status_chosen)
		{
			if(!fresh.move_cards)
			{
				status_note = "The status was not changed: you may no longer move tasks between columns.";
			}
			else if(const auto moved =
			          m_db.move_task(m_task_id, *chosen, std::numeric_limits<int>::max(), m_loaded_version, m_viewer_id);
			        moved.has_value())
			{
				m_loaded_version = moved->version;
				m_loaded_status  = moved->task_status;
				moved_to         = *chosen;
			}
			// A refused move (stale, archived) leaves the version as it was,
			// so update_task below is refused for the same reason and says
			// so; the select is put back with the row it adopts.
		}

		// Only checklist items added: they are written alone, and the task's
		// row is not touched, so another person's change to it since this
		// form loaded refuses nothing.
		auto loaded_assignees = m_loaded_assignee_ids;
		std::ranges::sort(loaded_assignees);
		if(pending > 0 && !details_changed && !status_chosen && typed_assignees == loaded_assignees)
		{
			finish_save(false, std::nullopt, {});
			return;
		}

		const auto result = m_db.update_task(m_task_id, fields, m_loaded_version, m_viewer_id);
		if(result)
		{
			adopt_current_state(*result);
			// The heading and the breadcrumb show the SAVED title; the line
			// under the heading the saved type and dates. In the popup the
			// heading is the host's, told on every save rather than only on a
			// rename: a stale refusal adopts someone else's title without
			// telling it, so a save that keeps that title still changes what
			// the host shows.
			if(m_host == editor_host::popup)
			{
				if(m_hooks.title_changed)
				{
					m_hooks.title_changed(m_loaded_title);
				}
			}
			else
			{
				if(m_heading != nullptr)
				{
					ui::set_plain_text(m_heading, m_loaded_title);
				}
				if(m_crumb_title != nullptr)
				{
					ui::set_plain_text(m_crumb_title, m_loaded_title);
				}
			}
			refresh_meta();
			finish_save(true, moved_to, status_note);
			return;
		}

		// Not saved, however it was refused: the select shows the status the
		// task has (moved just now, or as loaded), never the one chosen.
		reset_status_select();
		if(moved_to.has_value())
		{
			refresh_meta();
		}

		if(result.error() == task_error::review_locked)
		{
			// A review task's fields change only with its draft.
			m_status.report(review_locked_sentence);
			return;
		}

		if(result.error() == task_error::archived)
		{
			// Archived out from under this form by someone else. The controls
			// this branch describes are already gone on a freshly-rendered
			// archived task; this is the case where they were not, because
			// the form predates the archive.
			m_status.report("This task was not saved: it has been archived, and an archived task is "
			                "read-only. Reload the page to see it as it now stands.");
			return;
		}

		if(result.error() == task_error::stale)
		{
			const auto now = m_db.current_state(m_task_id);

			// NOTHING TYPED is touched — the controls keep their values, so
			// pressing Save again is a deliberate overwrite rather than a
			// second refusal. But the LOADED snapshot every permission check
			// above diffs against must move to `now` in full, not just the
			// version: details_changed and assignee_change_permitted exist
			// to ask "would THIS save actually change something", and what
			// it would change is whatever a second Save is about to
			// overwrite — the row as it stands right now, not the row as it
			// stood when this form was first opened. Advancing only
			// m_loaded_version while leaving title/description/type/dates/
			// assignees at their ORIGINAL load-time values let a save that
			// happened to match the ORIGINAL row sail through edit_details
			// and reassign entirely, even though the deliberate overwrite
			// below replaces a DIFFERENTLY-changed current row: a member
			// holding only self_assign_unassigned could revert a coach's
			// concurrent rename and silently drop a concurrently-assigned
			// classmate, without edit_details or reassign ever being asked
			// about. See task-8b fix round 1 and
			// "a stale save's second attempt still needs edit_details/
			// reassign against what is in the database now" below.
			if(now)
			{
				adopt_current_state(*now);
				refresh_meta();
				refresh_unsaved();
				// The loaded values moved under the fields: what differs now
				// is no longer what the browser compares with.
				if(m_save != nullptr && !unsaved_fields().empty())
				{
					ui::mark_changed(std::string{task_form_id});
					m_marked_for_fields = true;
				}
			}

			std::string message = "This task was not saved: someone else changed it while you had it open. "
			                      "Your text is still here. Press Save changes again to overwrite their version, or "
			                      "reload the page to start from theirs.";
			m_status.report(message);

			rebuild_conflict_detail(now);
			return;
		}

		m_status.report("This task could not be saved.");
	}
} // namespace tasks
