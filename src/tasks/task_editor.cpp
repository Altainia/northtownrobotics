#include "task_editor.hpp"

#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WTextArea.h>

#include <algorithm>
#include <charconv>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <string>

#include "tasks/archive_form.hpp"
#include "tasks/assignee_picker.hpp"
#include "tasks/comment_thread.hpp"
#include "text.hpp"
#include "widgets/external_links.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/scripted_slot.hpp"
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

		// Deliberately no exceptions: task_field_change.old_value/new_value
		// are free text as far as the schema knows, even though update_task
		// only ever writes digits into a type_id change. A row that somehow
		// carries something else must not crash the history panel over it.
		std::optional<long long> parse_id(const std::string& text)
		{
			long long  value  = 0;
			const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
			if(result.ec != std::errc{} || result.ptr != text.data() + text.size())
			{
				return std::nullopt;
			}
			return value;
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

		std::string type_name_for(const std::string& id_text, const std::map<long long, std::string>& names)
		{
			const auto id = parse_id(id_text);
			// An id that fails to parse is shown verbatim rather than
			// invented — this branch of the schema is otherwise always
			// digits, so a failure here means something unexpected wrote
			// the row, and hiding that behind "a deleted type" would look
			// identical to the ordinary case.
			return id ? type_name_for(*id, names) : id_text;
		}

		// The comma-joined id text task_db's audit rows store for
		// "assignees" ("3,5"), parsed back into ids. Deliberately no
		// exceptions, for the same reason parse_id has none: a row this
		// schema did not itself write must not crash the history panel over
		// it. An empty string parses to an empty vector, matching
		// ids_text("") == "" on the write side.
		std::vector<long long> parse_ids_csv(const std::string& text)
		{
			std::vector<long long> ids;
			std::size_t            start = 0;
			while(start <= text.size())
			{
				const auto comma = text.find(',', start);
				const auto piece = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
				if(const auto id = parse_id(piece); id.has_value())
				{
					ids.push_back(*id);
				}
				if(comma == std::string::npos)
				{
					break;
				}
				start = comma + 1;
			}
			return ids;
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
			return text::join_with(ids, ", ",
			                       [&users](long long id) { return auth::display_name_for(users, id); });
		}

		std::string status_display(const std::string& text)
		{
			if(const auto s = status_from_string(text); s)
			{
				return std::string{status_label(*s)};
			}
			return text;
		}

		std::string field_label(const std::string& field_name)
		{
			if(field_name == "title") return "Title";
			if(field_name == "description") return "Description";
			if(field_name == "type_id") return "Type";
			if(field_name == "start_date") return "Start date";
			if(field_name == "end_date") return "End date";
			if(field_name == "assignees") return "Assignees";
			if(field_name == "status") return "Status";
			// remove_attachment's two: the display_name of the file that
			// was taken down, and why. Both fall through to field_name
			// without these, which reads as "attachment" rather than
			// "Attachment" beside every other row's proper label.
			if(field_name == "attachment") return "Attachment";
			if(field_name == "reason") return "Reason";
			// The blocking events' one field: the blocker's title, in
			// new_value for blocker_added/blocked and old_value for
			// blocker_removed/unblocked.
			if(field_name == "blocker") return "Blocker";
			return field_name;
		}

		// The same treatment field_label gives a field name, for the event
		// type beside it. task_db writes these tokens itself and they are
		// never person-typed, but "attachment_removed (actor 3)" is a database
		// value on a screen a coach reads, not a sentence — and a takedown is
		// the one event here somebody may have asked for and will be shown.
		//
		// Unlike notifications_view::verb_phrase, an unrecognised token falls
		// through to ITSELF rather than to a generic "updated this task".
		// This panel is the task's whole history, and a raw token is at least
		// the truth about what happened; a generic label would quietly erase
		// a distinction the history exists to preserve. Same fallback, and
		// same reasoning, as field_label directly above.
		std::string event_type_label(const std::string& event_type)
		{
			if(event_type == "created") return "Created";
			if(event_type == "edited") return "Edited";
			if(event_type == "moved") return "Moved";
			if(event_type == "archived") return "Archived";
			if(event_type == "unarchived") return "Restored from the archive";
			if(event_type == "assignee_purged") return "Departed member removed from the assignees";
			if(event_type == "attachment_removed") return "Attachment removed";
			if(event_type == "blocker_added") return "Blocker added";
			if(event_type == "blocker_removed") return "Blocker removed";
			if(event_type == "blocked") return "Blocked";
			if(event_type == "unblocked") return "Unblocked";
			return event_type;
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
	                         auth::capability_set viewer_capabilities, long long viewer_id,
	                         auth::user_db& users, std::filesystem::path media_dir, std::string site_url,
	                         display::date_format formats):
	  m_db{db},
	  m_task_id{task_id},
	  m_permissions{std::move(viewer_permissions)},
	  m_viewer_capabilities{viewer_capabilities},
	  m_viewer_id{viewer_id},
	  m_users{users},
	  m_media_dir{std::move(media_dir)},
	  m_site_url{std::move(site_url)},
	  m_formats{formats}
	{
		setStyleClass("task-editor");
		rebuild();
		// The archive popup, built once with the page and never again (see
		// the header): only its content is refilled, and that is plain divs.
		if(m_permissions.archive_tasks)
		{
			m_dialog = addNew<ui::modal_dialog>("archive-dialog", "Archive this task?");
		}
	}

	void task_editor::rebuild()
	{
		// Every pointer into the old body goes with it. Reset explicitly
		// first: the "no longer exists" branch returns early, and a stale
		// pointer left behind would outlive this call into the seams and the
		// guards in save() and toggle_archive().
		m_crumb_title      = nullptr;
		m_heading          = nullptr;
		m_meta             = nullptr;
		m_block_marks      = nullptr;
		m_watch            = nullptr;
		m_more             = nullptr;
		m_more_menu        = nullptr;
		m_archive          = nullptr;
		m_details_toggle   = nullptr;
		m_details_body     = nullptr;
		m_status_select    = nullptr;
		m_status_text      = nullptr;
		m_type             = {};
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
		m_write_tab         = nullptr;
		m_preview_tab       = nullptr;
		m_write_panel       = nullptr;
		m_preview_panel     = nullptr;
		m_preview           = nullptr;
		m_activity_host     = nullptr;
		m_history           = nullptr;
		m_conflict_detail   = nullptr;
		m_save_bar          = nullptr;
		m_save              = nullptr;
		m_unsaved           = nullptr;
		m_discard           = nullptr;
		m_discard_confirm   = nullptr;
		m_discard_question  = nullptr;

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
		const bool editable = m_permissions.edit_details && !m_loaded_archived;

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
		rebuild_history();
		refresh_unsaved();
	}

	void task_editor::build_main(Wt::WContainerWidget* parent, const task_entry& loaded, bool editable)
	{
		auto* const main = parent->addNew<Wt::WContainerWidget>();
		main->setStyleClass("task-main");

		if(!editable && !m_loaded_archived)
		{
			ui::add_block(main, "You do not have permission to edit this task's details.", "field-help");
		}

		m_title = add_form_field(main, "task-editor-title", "Title", std::make_unique<Wt::WLineEdit>(), true);
		m_title.control->setValueText(Wt::WString::fromUTF8(loaded.title));
		m_title.control->changed().connect(this, &task_editor::refresh_unsaved);
		m_title.control->setEnabled(editable);

		build_description(main, loaded, editable);

		// Activity: the slot the feed is built into, under its heading. The
		// history list and the comment thread follow it until the feed
		// replaces them.
		auto* const activity = main->addNew<Wt::WContainerWidget>();
		activity->setHtmlTagName("section");
		activity->setStyleClass("task-activity");
		activity->setAttributeValue("aria-labelledby", "task-activity-heading");
		ui::add_heading(activity, "h2", "Activity")->setId("task-activity-heading");
		m_activity_host = activity->addNew<Wt::WContainerWidget>();
		m_activity_host->setStyleClass("task-activity-feed");

		m_history = activity->addNew<Wt::WContainerWidget>();
		m_history->setStyleClass("task-history");

		// Every argument passed straight through from this widget's own
		// members, never re-derived.
		activity->addNew<comment_thread>(m_db, m_task_id, m_viewer_capabilities, m_viewer_id, m_users, m_media_dir,
		                                 m_site_url);
	}

	void task_editor::build_description(Wt::WContainerWidget* parent, const task_entry& loaded, bool editable)
	{
		auto* const section = parent->addNew<Wt::WContainerWidget>();
		section->setStyleClass("task-description field");

		auto* const label = section->addNew<Wt::WLabel>();
		ui::set_plain_text(label, "Description");

		// Write / Preview: the WAI-ARIA tab pattern, its arrow keys from
		// dialog.js (delegated from the document, for any tablist). Each
		// press is a server round trip, so it works the same without
		// JavaScript (a form post).
		auto* const tabs = section->addNew<Wt::WContainerWidget>();
		tabs->setStyleClass("task-description-tabs");
		tabs->setAttributeValue("role", "tablist");
		tabs->setAttributeValue("aria-label", "Description");
		const auto add_tab = [tabs](const std::string& id, const std::string& panel, const std::string& text) {
			auto* const tab = tabs->addNew<Wt::WPushButton>();
			ui::set_plain_text(tab, text);
			tab->setId(id);
			tab->setStyleClass("task-description-tab");
			tab->setAttributeValue("role", "tab");
			tab->setAttributeValue("aria-controls", panel);
			return tab;
		};
		m_write_tab   = add_tab("task-description-write-tab", "task-description-write", "Write");
		m_preview_tab = add_tab("task-description-preview-tab", "task-description-preview-panel", "Preview");
		m_write_tab->clicked().connect(this, [this] { show_preview(false); });
		m_preview_tab->clicked().connect(this, [this] { show_preview(true); });

		m_write_panel = section->addNew<Wt::WContainerWidget>();
		m_write_panel->setId("task-description-write");
		m_write_panel->setStyleClass("task-description-panel");
		m_write_panel->setAttributeValue("role", "tabpanel");
		m_write_panel->setAttributeValue("aria-labelledby", "task-description-write-tab");

		m_description = m_write_panel->addNew<Wt::WTextArea>();
		m_description->setId("task-editor-description");
		m_description->setRows(5);
		m_description->setText(Wt::WString::fromUTF8(loaded.description));
		m_description->setEnabled(editable);
		m_description->setAttributeValue("aria-describedby", "task-editor-description-help");
		m_description->changed().connect(this, [this] {
			update_preview();
			refresh_unsaved();
		});
		label->setBuddy(m_description);
		m_description_field.control = m_description;
		ui::add_block(m_write_panel, "CommonMark: **bold**, _italic_, [links](https://...).", "field-help")
		  ->setId("task-editor-description-help");

		m_preview_panel = section->addNew<Wt::WContainerWidget>();
		m_preview_panel->setId("task-description-preview-panel");
		m_preview_panel->setStyleClass("task-description-panel");
		m_preview_panel->setAttributeValue("role", "tabpanel");
		m_preview_panel->setAttributeValue("aria-labelledby", "task-description-preview-tab");
		m_preview = m_preview_panel->addNew<Wt::WText>();
		m_preview->setInline(false);
		m_preview->setStyleClass("task-description-preview");

		// Someone who cannot edit the description is shown it as it reads.
		show_preview(!editable);
	}

	void task_editor::show_preview(bool preview)
	{
		if(m_write_tab == nullptr)
		{
			return;
		}
		// Only the selected tab is a Tab stop; the arrow keys reach the other.
		m_write_tab->setAttributeValue("aria-selected", preview ? "false" : "true");
		m_write_tab->setAttributeValue("tabindex", preview ? "-1" : "0");
		m_preview_tab->setAttributeValue("aria-selected", preview ? "true" : "false");
		m_preview_tab->setAttributeValue("tabindex", preview ? "0" : "-1");
		m_write_tab->toggleStyleClass("is-selected", !preview);
		m_preview_tab->toggleStyleClass("is-selected", preview);
		m_write_panel->setHidden(preview);
		m_preview_panel->setHidden(!preview);
		if(preview)
		{
			update_preview();
		}
	}

	void task_editor::build_save_bar(Wt::WContainerWidget* parent)
	{
		// A bar whenever there is ANYTHING a save could do: edit_details
		// governs the fields, and the four assignment toggles the picker —
		// two gates a coach sets independently, so neither alone decides.
		const bool editable             = m_permissions.edit_details;
		const bool can_change_assignees = m_permissions.self_assign_unassigned ||
		                                  m_permissions.self_assign_assigned || m_permissions.abandon ||
		                                  m_permissions.reassign;
		if(m_loaded_archived || !(editable || can_change_assignees))
		{
			return;
		}

		m_save_bar = parent->addNew<Wt::WContainerWidget>();
		m_save_bar->setId("task-save-bar");
		m_save_bar->setStyleClass("task-save-bar");

		// What is unsaved, and Discard, need the server to hear each change
		// as it happens: with JavaScript only. Without it the bar is Save.
		m_save_bar->addNew<ui::scripted_slot>(
		              [this](Wt::WContainerWidget* slot) {
			              m_unsaved = ui::add_text(slot, "", "task-unsaved");
			              m_unsaved->setId("task-unsaved");

			              m_discard = slot->addNew<Wt::WPushButton>();
			              ui::set_plain_text(m_discard, "Discard");
			              m_discard->setId("task-discard");
			              m_discard->setStyleClass("button button-secondary");
			              m_discard->setAttributeValue("type", "button");
			              m_discard->clicked().connect(this, &task_editor::ask_discard);

			              // Discarding loses what was typed: it asks first, naming
			              // the fields, and "Keep editing" is the safe default.
			              m_discard_confirm = slot->addNew<Wt::WContainerWidget>();
			              m_discard_confirm->setId("task-discard-confirm");
			              m_discard_confirm->setStyleClass("task-discard-confirm");
			              m_discard_confirm->setAttributeValue("role", "group");
			              m_discard_confirm->setAttributeValue("aria-labelledby", "task-discard-question");
			              m_discard_question = ui::add_text(m_discard_confirm, "", "task-discard-question");
			              m_discard_question->setId("task-discard-question");
			              auto* const keep = m_discard_confirm->addNew<Wt::WPushButton>();
			              ui::set_plain_text(keep, "Keep editing");
			              keep->setId("task-discard-keep");
			              keep->setStyleClass("button button-secondary");
			              keep->setAttributeValue("type", "button");
			              keep->clicked().connect(this, [this] {
				              m_discard_confirm->hide();
				              refresh_unsaved();
				              m_discard->setFocus(true);
			              });
			              auto* const yes = m_discard_confirm->addNew<Wt::WPushButton>();
			              ui::set_plain_text(yes, "Discard changes");
			              yes->setId("task-discard-yes");
			              yes->setStyleClass("button");
			              yes->setAttributeValue("type", "button");
			              yes->clicked().connect(this, &task_editor::discard);
			              m_discard_confirm->hide();
			              refresh_unsaved();
		              },
		              [](Wt::WContainerWidget*) {})
		  ->setStyleClass("task-save-bar-status");

		m_save = m_save_bar->addNew<Wt::WPushButton>();
		ui::set_plain_text(m_save, "Save changes");
		m_save->setId("save-task");
		m_save->setStyleClass("button button-primary");
		m_save->clicked().connect(this, &task_editor::save);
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
			out.emplace_back("Assignees");
		}
		return out;
	}

	void task_editor::refresh_unsaved()
	{
		if(m_unsaved == nullptr)
		{
			return;
		}
		const auto fields = unsaved_fields();
		if(fields.empty())
		{
			ui::set_plain_text(m_unsaved, "No unsaved changes.");
			m_discard->hide();
			m_discard_confirm->hide();
			return;
		}
		ui::set_plain_text(m_unsaved, "Unsaved changes: " + text::join(fields, ", "));
		m_discard->setHidden(!m_discard_confirm->isHidden());
	}

	void task_editor::ask_discard()
	{
		const auto fields = unsaved_fields();
		if(fields.empty() || m_discard_confirm == nullptr)
		{
			refresh_unsaved();
			return;
		}
		// "Title", "Title and End", "Title, Type and End".
		std::string list = fields.front();
		for(std::size_t i = 1; i < fields.size(); ++i)
		{
			list += (i + 1 == fields.size() ? " and " : ", ") + fields[i];
		}
		ui::set_plain_text(m_discard_question, "Discard your changes to " + list + "?");
		m_discard->hide();
		m_discard_confirm->show();
		if(auto* const keep = dynamic_cast<Wt::WPushButton*>(m_discard_confirm->widget(1)))
		{
			keep->setFocus(true);
		}
	}

	void task_editor::discard()
	{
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

		if(m_discard_confirm != nullptr)
		{
			m_discard_confirm->hide();
		}
		refresh_unsaved();
		m_status.announce("Your changes were discarded.");
		m_title.control->setFocus(true);
	}

	std::string task_editor::title_value() const { return m_title.control->valueText().toUTF8(); }

	std::string task_editor::description_value() const { return m_description->text().toUTF8(); }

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

	void task_editor::save_for_test() { save(); }

	std::string task_editor::summary_text() const { return m_status.summary()->text().toUTF8(); }

	bool task_editor::has_save_control() const { return m_save != nullptr; }

	std::string task_editor::announcement_for_test() const
	{
		return m_status.live() == nullptr ? std::string{} : m_status.live()->text().toUTF8();
	}

	bool task_editor::has_conflict_detail() const { return m_conflict_detail->count() > 0; }

	bool task_editor::title_enabled_for_test() const { return m_title.control->isEnabled(); }

	std::string task_editor::unsaved_text_for_test() const
	{
		return m_unsaved == nullptr ? std::string{} : m_unsaved->text().toUTF8();
	}

	void task_editor::press_discard_for_test() { ask_discard(); }

	std::string task_editor::discard_question_for_test() const
	{
		return m_discard_question == nullptr || m_discard_confirm->isHidden() ? std::string{}
		                                                                       : m_discard_question->text().toUTF8();
	}

	void task_editor::confirm_discard_for_test() { discard(); }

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
		m_preview->setText(ui::render_markdown(m_description->text().toUTF8(), m_site_url));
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

		ui::add_heading(m_conflict_detail, "h2", "What changed");

		auto* const list = m_conflict_detail->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("dl");

		// field — theirs — yours, using TextFormat::Plain on every value:
		// every one of these strings can contain person-typed text (a title,
		// a description) and none of it has been through markdown_to_html.
		const auto add_row = [list](const std::string& field, const std::string& theirs,
		                            const std::string& yours) {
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

	void task_editor::rebuild_history()
	{
		m_history->clear();

		ui::add_heading(m_history, "h3", "History");

		const auto events = m_db.events_for(m_task_id);
		if(events.empty())
		{
			auto* const empty = m_history->addNew<Wt::WText>();
			empty->setInline(false);
			ui::set_plain_text(empty, "No history yet.");
			return;
		}

		// Resolved ONCE per render, not per change row: list_types() is one
		// query, and every "type_id" change in this task's history shares
		// the same current names.
		const auto names = current_type_names(m_db);

		auto* const list = m_history->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		for(const auto& event: events)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");

			auto* const summary = item->addNew<Wt::WText>();
			summary->setInline(false);
			summary->setTextFormat(Wt::TextFormat::Plain);
			// event_type is one of a fixed set task_db writes itself — see
			// event_type_label above for the current list, not restated
			// here so this comment cannot fall out of step with that map
			// the way it already had once — not person-typed, but a stored
			// token all the same, so it goes through that map rather than
			// being printed raw. actor_id names no one: matching auth_event
			// and revision_record, history keeps ids, never a name, so a
			// removed account still leaves a legible trail.
			summary->setText(event_type_label(event.event_type) + " (actor " + std::to_string(event.actor_id) +
			                 ") on " + event.occurred_at.toString("yyyy-MM-dd HH:mm").toUTF8());

			if(event.changes.empty())
			{
				continue;
			}

			auto* const changes = item->addNew<Wt::WContainerWidget>();
			changes->setHtmlTagName("ul");

			for(const auto& c: event.changes)
			{
				std::string old_display = c.old_value;
				std::string new_display = c.new_value;
				if(c.field_name == "type_id")
				{
					old_display = type_name_for(c.old_value, names);
					new_display = type_name_for(c.new_value, names);
				}
				else if(c.field_name == "status")
				{
					old_display = status_display(c.old_value);
					new_display = status_display(c.new_value);
				}
				else if(c.field_name == "assignees")
				{
					// Same ids-not-names discipline as type_id above,
					// resolved to a name at render time only, never by
					// changing what task_db stored. "a removed member" for
					// an id that no longer resolves — see
					// assignee_list_text's own comment.
					old_display = assignee_list_text(parse_ids_csv(c.old_value), m_users);
					new_display = assignee_list_text(parse_ids_csv(c.new_value), m_users);
				}

				// A <ul> must only directly contain <li> — axe's "list" rule,
				// found scanning this screen populated for the first time in
				// Task 11. WContainerWidget + setHtmlTagName("li") is the
				// established pattern this function already uses for the
				// outer event list a few lines up; a bare WText with
				// setInline(false) renders as a <div>, which is what was
				// failing here.
				auto* const change_item = changes->addNew<Wt::WContainerWidget>();
				change_item->setHtmlTagName("li");

				ui::add_text(change_item, field_label(c.field_name) + ": " + old_display + " -> " + new_display);
			}
		}
	}

	bool task_editor::assignee_change_permitted(const permissions&             fresh,
	                                            const std::vector<long long>& next) const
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
		const auto         index = combo->currentIndex();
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

	void task_editor::save()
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
		if(has_date_error)
		{
			m_status.report("This task could not be saved. Check the fields marked.");
			return;
		}

		// Re-derive authority at WRITE time, from the capabilities this
		// widget was built with and the database's CURRENT settings, never
		// m_permissions: a form rendered before a coach tightened the
		// toggles must not save under the old rules.
		const auto fresh = permissions_for(m_viewer_capabilities, m_db.settings());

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
		if(details_changed && !fresh.edit_details)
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
		if(const auto chosen = chosen_status(); chosen.has_value() && *chosen != m_loaded_status)
		{
			if(!fresh.move_cards)
			{
				status_note = " The status was not changed: you may no longer move tasks between columns.";
			}
			else if(const auto moved = m_db.move_task(m_task_id, *chosen, std::numeric_limits<int>::max(),
			                                          m_loaded_version, m_viewer_id);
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

		const auto result = m_db.update_task(m_task_id, fields, m_loaded_version, m_viewer_id);
		if(result)
		{
			adopt_current_state(*result);
			// The heading and the breadcrumb show the SAVED title; the line
			// under the heading the saved type and dates.
			ui::set_plain_text(m_heading, m_loaded_title);
			ui::set_plain_text(m_crumb_title, m_loaded_title);
			refresh_meta();
			refresh_unsaved();
			m_status.announce(
			  (moved_to.has_value() ? "Saved, and moved to " + std::string{status_label(*moved_to)} + "."
			                        : std::string{"Saved."}) +
			  status_note);
			rebuild_history();
			return;
		}

		// Not saved, however it was refused: the select shows the status the
		// task has (moved just now, or as loaded), never the one chosen.
		reset_status_select();
		if(moved_to.has_value())
		{
			refresh_meta();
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
			}

			std::string message =
			  "This task was not saved: someone else changed it while you had it open. "
			  "Your text is still here. Press Save changes again to overwrite their version, or "
			  "reload the page to start from theirs.";
			m_status.report(message);

			rebuild_conflict_detail(now);
			return;
		}

		m_status.report("This task could not be saved.");
	}
} // namespace tasks
