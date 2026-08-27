#include "task_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WCheckBox.h>
#include <Wt/WComboBox.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WTextArea.h>

#include <algorithm>
#include <charconv>
#include <map>
#include <optional>
#include <set>
#include <string>

#include "content/markdown.hpp"
#include "tasks/comment_thread.hpp"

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
		// type_name_for applies to a task's type. "a removed member" for an
		// id that no longer resolves, exactly like m_users.find_user_by_id
		// coming back empty: auth_event and revision_record both keep ids
		// only, deliberately, so a removed account leaves legible history
		// without leaving a person's name in the database, and this display
		// must not become the exception.
		std::string assignee_list_text(const std::vector<long long>& ids, auth::user_db& users)
		{
			if(ids.empty())
			{
				return "Nobody";
			}
			std::string out;
			for(const auto id: ids)
			{
				if(!out.empty())
				{
					out += ", ";
				}
				const auto user = users.find_user_by_id(id);
				out += user.has_value() ? user->display_name : std::string{"a removed member"};
			}
			return out;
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
	                         auth::user_db& users, std::filesystem::path media_dir):
	  m_db{db},
	  m_task_id{task_id},
	  m_permissions{std::move(viewer_permissions)},
	  m_viewer_capabilities{viewer_capabilities},
	  m_viewer_id{viewer_id},
	  m_users{users},
	  m_media_dir{std::move(media_dir)}
	{
		rebuild();
	}

	void task_editor::rebuild()
	{
		// Every child goes, and every pointer into them with it. Resetting
		// them explicitly first is not decoration: the "this task no longer
		// exists" branch below returns EARLY, and a stale m_save or m_archive
		// left pointing into freed memory would outlive this call — the
		// has_save_control()/has_archive_control() seams read them, and so
		// does every guard in save() and toggle_archive().
		clear();
		m_heading         = nullptr;
		m_watch           = nullptr;
		m_archive         = nullptr;
		m_archive_reason  = nullptr;
		m_summary         = nullptr;
		m_live            = nullptr;
		m_preview         = nullptr;
		m_conflict_detail = nullptr;
		m_history         = nullptr;
		m_save            = nullptr;
		m_title           = {};
		m_description_field = {};
		m_description     = nullptr;
		m_type            = {};
		m_start_date      = {};
		m_end_date        = {};
		m_type_ids.clear();
		m_assignee_boxes.clear();
		m_blockers_section = nullptr;
		m_blocker_picker   = nullptr;
		m_blocker_candidates.clear();

		setStyleClass("task-editor");

		// render_tasks_screen already calls find_task() before constructing
		// this widget and returns nullptr (the site's 404) when it fails, and
		// task_db has no delete_task — only set_archived — so a task once
		// created cannot vanish out from under a live editor. This guard is
		// defensive only, for a constructor called directly (as every test
		// above does).
		const auto loaded = m_db.find_task(m_task_id);
		if(!loaded)
		{
			auto* const missing = addNew<Wt::WText>();
			missing->setInline(false);
			missing->setTextFormat(Wt::TextFormat::Plain);
			missing->setText("This task no longer exists.");
			return;
		}

		m_loaded_version      = loaded->version;
		m_loaded_title        = loaded->title;
		m_loaded_description  = loaded->description;
		m_loaded_type_id      = loaded->type_id;
		m_loaded_start_date   = loaded->start_date;
		m_loaded_end_date     = loaded->end_date;
		m_loaded_assignee_ids = loaded->assignee_ids;
		m_loaded_archived     = loaded->is_archived;

		m_heading = addNew<Wt::WText>();
		m_heading->setInline(false);
		m_heading->setHtmlTagName("h2");
		// Plain BEFORE setText, always: a task title is person-typed.
		m_heading->setTextFormat(Wt::TextFormat::Plain);
		m_heading->setText(Wt::WString::fromUTF8(loaded->title));

		m_watch = addNew<Wt::WPushButton>();
		m_watch->setId("watch-toggle");
		m_watch->setStyleClass("button");
		m_watch->clicked().connect(this, &task_editor::toggle_watch);
		update_watch_button();

		// Rendered only for a viewer whose BUILT permissions carry
		// archive_tasks — a control that write-time re-derivation would only
		// refuse is worse than no control, the same rule m_save follows.
		// toggle_archive() re-derives anyway; see its own comment.
		if(m_permissions.archive_tasks)
		{
			m_archive = addNew<Wt::WPushButton>();
			m_archive->setId("archive-toggle");
			m_archive->setStyleClass("button");
			m_archive->clicked().connect(this, &task_editor::toggle_archive);
			update_archive_button();

			// Only when there is something to explain. On an already-archived
			// task the button says Unarchive, and "why are you restoring
			// this" is not a question this field is asking.
			if(!m_loaded_archived)
			{
				m_archive_reason = addNew<Wt::WTextArea>();
				m_archive_reason->setId("archive-reason");
				m_archive_reason->setStyleClass("archive-reason");
				auto* const reason_label = addNew<Wt::WText>();
				reason_label->setInline(false);
				reason_label->setStyleClass("field-help");
				reason_label->setTextFormat(Wt::TextFormat::Plain);
				reason_label->setText("Reason for archiving (optional) — posted as a comment.");
				reason_label->setId("archive-reason-help");
				m_archive_reason->setAttributeValue("aria-describedby", "archive-reason-help");
				m_archive_reason->setAttributeValue("aria-label", "Reason for archiving");
			}
		}

		// Said once, at the top, before any of the controls it explains the
		// absence of. A person who cannot find the Save button needs to be
		// told why before they go looking for it.
		if(m_loaded_archived)
		{
			auto* const frozen = addNew<Wt::WText>();
			frozen->setInline(false);
			frozen->setId("task-archived-notice");
			frozen->setStyleClass("task-archived-notice");
			frozen->setTextFormat(Wt::TextFormat::Plain);
			frozen->setText("This task is archived. Its details, comments and attachments are "
			                "read-only until it is restored.");
		}

		m_summary = add_error_summary(this, "task-editor-summary");
		m_live    = add_live_region(this);

		auto* const form = addNew<Wt::WContainerWidget>();
		form->setStyleClass("task-fields");

		// The freeze outranks every permission: an archived task's details are
		// read-only even for a coach who holds edit_details. The data layer
		// refuses the write regardless (task_error::archived) — this is the
		// form not offering an action that would only be refused.
		const bool editable = m_permissions.edit_details && !m_loaded_archived;

		m_title = add_form_field(form, "task-editor-title", "Title", std::make_unique<Wt::WLineEdit>(), true);
		m_title.control->setValueText(Wt::WString::fromUTF8(loaded->title));

		m_description_field =
		  add_form_field(form, "task-editor-description", "Description", std::make_unique<Wt::WTextArea>(), false);
		m_description = dynamic_cast<Wt::WTextArea*>(m_description_field.control);
		m_description->setText(Wt::WString::fromUTF8(loaded->description));
		m_description->changed().connect(this, &task_editor::update_preview);

		auto* const preview_label = form->addNew<Wt::WText>();
		preview_label->setInline(false);
		preview_label->setStyleClass("field-help");
		preview_label->setTextFormat(Wt::TextFormat::Plain);
		preview_label->setText("Preview (CommonMark: **bold**, _italic_, [links](https://...)):");

		m_preview = form->addNew<Wt::WText>();
		m_preview->setInline(false);
		m_preview->setStyleClass("task-description-preview");
		// Format is set inside update_preview(), immediately before every
		// setText() there — never here, where it would be stale by the time
		// real content lands.

		// Type: a combo box built from the CURRENT type list. Index 0 is
		// always "No type" (id 0); m_type_ids maps every later index back to
		// a type id so selected_type_id() can translate a choice into what
		// update_task() stores.
		auto              type_control = std::make_unique<Wt::WComboBox>();
		m_type_ids.push_back(0);
		type_control->addItem("No type");
		int  selected_index = 0;
		bool type_found     = loaded->type_id == 0;
		for(const auto& t: m_db.list_types())
		{
			m_type_ids.push_back(t.id);
			type_control->addItem(Wt::WString::fromUTF8(t.name));
			if(t.id == loaded->type_id)
			{
				selected_index = static_cast<int>(m_type_ids.size()) - 1;
				type_found      = true;
			}
		}
		if(!type_found)
		{
			// The only way loaded->type_id can miss the CURRENT list_types()
			// at construction is a race with a concurrent delete_type() —
			// which rewrites the task's own type_id back to 0 (task_db.cpp),
			// and every write to a task row bumps its optimistic-lock
			// version. So if this form is saved untouched in that race, the
			// version this editor is still holding is already stale, and
			// update_task() refuses it into the conflict path below rather
			// than silently overwriting delete_type()'s 0 with whatever this
			// dropdown would otherwise submit. That guarantee is what makes
			// it safe to keep the deleted id showing here instead of
			// quietly snapping the field to "No type": a synthetic entry
			// keeps the actual id in the dropdown so pressing Save without
			// touching this field cannot silently rewrite it — the
			// version guard, not this entry, is what prevents corruption;
			// this entry only prevents a SPURIOUS rewrite on the (far more
			// common) case where nothing raced at all.
			m_type_ids.push_back(loaded->type_id);
			type_control->addItem("(a deleted type)");
			selected_index = static_cast<int>(m_type_ids.size()) - 1;
		}
		m_type = add_form_field(form, "task-editor-type", "Type", std::move(type_control), false);
		dynamic_cast<Wt::WComboBox*>(m_type.control)->setCurrentIndex(selected_index);

		const std::string date_example = "2026-03-12";

		m_start_date =
		  add_form_field(form, "task-editor-start-date", "Start date", std::make_unique<Wt::WLineEdit>(), false);
		m_start_date.control->setValueText(Wt::WString::fromUTF8(date_text(loaded->start_date)));
		auto* const start_help = form->addNew<Wt::WText>();
		start_help->setInline(false);
		start_help->setStyleClass("field-help");
		start_help->setId("task-editor-start-date-help");
		start_help->setTextFormat(Wt::TextFormat::Plain);
		start_help->setText("Use the form " + date_example + ", or leave it empty.");
		m_start_date.control->setAttributeValue("aria-describedby",
		                                        "task-editor-start-date-help task-editor-start-date-error");

		m_end_date =
		  add_form_field(form, "task-editor-end-date", "End date", std::make_unique<Wt::WLineEdit>(), false);
		m_end_date.control->setValueText(Wt::WString::fromUTF8(date_text(loaded->end_date)));
		auto* const end_help = form->addNew<Wt::WText>();
		end_help->setInline(false);
		end_help->setStyleClass("field-help");
		end_help->setId("task-editor-end-date-help");
		end_help->setTextFormat(Wt::TextFormat::Plain);
		end_help->setText("The same form, " + date_example + ", or leave it empty.");
		m_end_date.control->setAttributeValue("aria-describedby",
		                                      "task-editor-end-date-help task-editor-end-date-error");

		if(!editable)
		{
			// The fields above stay disabled and say why, independent of
			// whether a Save button ends up existing below — a member can
			// hold self_assign_unassigned with edit_details false, and
			// still needs a working Save for that, just not for these
			// fields.
			auto* const notice = form->addNew<Wt::WText>();
			notice->setInline(false);
			notice->setStyleClass("field-help");
			notice->setTextFormat(Wt::TextFormat::Plain);
			notice->setText("You do not have permission to edit this task's details.");

			m_title.control->setEnabled(false);
			m_description->setEnabled(false);
			m_type.control->setEnabled(false);
			m_start_date.control->setEnabled(false);
			m_end_date.control->setEnabled(false);
		}

		build_assignees(form, *loaded);
		build_blockers(form, *loaded);

		// A Save button whenever there is ANYTHING it could do: edit_details
		// governs the fields above, and the four assignment toggles govern
		// the checkboxes build_assignees() just built — two independent
		// gates a coach can set independently (settings_view's toggles),
		// so neither alone decides whether this control exists.
		const bool can_change_assignees = m_permissions.self_assign_unassigned ||
		                                  m_permissions.self_assign_assigned || m_permissions.abandon ||
		                                  m_permissions.reassign;
		if(!m_loaded_archived && (editable || can_change_assignees))
		{
			m_save = form->addNew<Wt::WPushButton>("Save");
			m_save->setId("save-task");
			m_save->setStyleClass("button button-primary");
			m_save->clicked().connect(this, &task_editor::save);
		}

		m_conflict_detail = addNew<Wt::WContainerWidget>();
		m_conflict_detail->setStyleClass("conflict-detail");

		m_history = addNew<Wt::WContainerWidget>();
		m_history->setStyleClass("task-history");

		update_preview();
		rebuild_history();

		// The comment thread, mounted as this widget's own last child —
		// see the class comment above for why tasks_shell.cpp does not
		// mount it separately. Every argument passed straight through from
		// this constructor's own parameters/members, never re-derived.
		// media_dir is the one argument taken straight from this
		// constructor's own PARAMETER, not a member — see task_editor.hpp's
		// comment on why it is not held.
		addNew<comment_thread>(m_db, m_task_id, m_viewer_capabilities, m_viewer_id, m_users,
		                       m_media_dir);
	}

	void task_editor::build_assignees(Wt::WContainerWidget* parent, const task_entry& loaded)
	{
		auto* const fieldset = parent->addNew<Wt::WContainerWidget>();
		fieldset->setHtmlTagName("fieldset");
		fieldset->setStyleClass("task-editor-assignees");

		auto* const legend = fieldset->addNew<Wt::WText>();
		legend->setHtmlTagName("legend");
		// Plain before setText, always: this branch has shipped the reverse
		// order five times.
		legend->setTextFormat(Wt::TextFormat::Plain);
		legend->setText("Assignees");

		const bool nobody_assigned = loaded.assignee_ids.empty();

		// One row per offered person. `name` covers both a real display name
		// (person-typed) and the synthetic "a removed member" string below;
		// both go through the identical setTextFormat/setText call so there
		// is exactly one place to get that ordering right, not two.
		const auto add_row = [this, fieldset](long long id, const std::string& name, bool checked, bool enabled) {
			auto* const row = fieldset->addNew<Wt::WContainerWidget>();
			row->setStyleClass("task-editor-assignee");

			auto checkbox = std::make_unique<Wt::WCheckBox>();
			checkbox->setObjectName("task-editor-assignee-" + std::to_string(id));
			checkbox->setChecked(checked);
			checkbox->setEnabled(enabled);
			auto* const box = row->addWidget(std::move(checkbox));
			m_assignee_boxes.emplace_back(id, box);

			auto* const label = row->addNew<Wt::WLabel>();
			label->setTextFormat(Wt::TextFormat::Plain);
			label->setText(Wt::WString::fromUTF8(name));
			label->setBuddy(box);
			// The accessible name must identify the PERSON, not just
			// "Assign": setBuddy() already ties the checkbox to this label,
			// so its accessible name IS this text, not a generic one.
		};

		for(const auto& member: m_users.list_users_with_capability(m_viewer_id, auth::capability::use_task_board))
		{
			const bool is_self = member.id == m_viewer_id;
			const bool currently_assigned =
			  std::find(loaded.assignee_ids.begin(), loaded.assignee_ids.end(), member.id) !=
			  loaded.assignee_ids.end();

			// Per the brief's table: self_assign_unassigned/
			// self_assign_assigned/abandon cover only the viewer's OWN id;
			// reassign covers adding or removing anyone else. Which of the
			// two self_assign toggles applies depends on whether anyone was
			// assigned when the form loaded, not on who.
			// The freeze outranks all four assignment toggles, exactly as it
			// outranks edit_details above.
			const bool enabled =
			  !m_loaded_archived &&
			  (is_self ? (currently_assigned ? m_permissions.abandon
			                                 : (nobody_assigned ? m_permissions.self_assign_unassigned
			                                                    : m_permissions.self_assign_assigned))
			           : m_permissions.reassign);

			add_row(member.id, member.display_name, currently_assigned, enabled);
		}

		// A currently-assigned id that use_task_board no longer covers — a
		// removed account, or one demoted below the capability since this
		// task was last saved — still needs a control here, or Save could
		// never carry a change through: selected_assignees() reads ONLY
		// these checkboxes, so an id with none at all would silently drop
		// out of the next save the moment ANY assignee changed, not because
		// anyone asked to remove it. Never a stored name for one of these —
		// it resolved to nothing above for the same reason it resolves to
		// nothing in the picker: gone, or no longer eligible.
		for(const auto id: loaded.assignee_ids)
		{
			const bool already_offered =
			  std::find_if(m_assignee_boxes.begin(), m_assignee_boxes.end(),
			              [id](const auto& entry) { return entry.first == id; }) != m_assignee_boxes.end();
			if(already_offered)
			{
				continue;
			}
			const bool is_self = id == m_viewer_id;
			const bool enabled = !m_loaded_archived && (is_self ? m_permissions.abandon : m_permissions.reassign);
			add_row(id, "a removed member", true, enabled);
		}
	}

	void task_editor::build_blockers(Wt::WContainerWidget* parent, const task_entry& /*loaded*/)
	{
		auto* const fieldset = parent->addNew<Wt::WContainerWidget>();
		fieldset->setHtmlTagName("fieldset");
		fieldset->setStyleClass("task-editor-blockers");
		m_blockers_section = fieldset;

		auto* const legend = fieldset->addNew<Wt::WText>();
		legend->setHtmlTagName("legend");
		// Plain before setText, always: this branch has shipped the reverse
		// order five times.
		legend->setTextFormat(Wt::TextFormat::Plain);
		legend->setText("Blocked by");

		rebuild_blockers();
	}

	void task_editor::rebuild_blockers()
	{
		// Everything but the legend, which is the first child and must
		// survive: a fieldset that loses its legend loses the accessible
		// name for every control inside it.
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
			auto* const none = m_blockers_section->addNew<Wt::WText>();
			none->setInline(false);
			none->setTextFormat(Wt::TextFormat::Plain);
			none->setText("Nothing is blocking this task.");
		}

		for(const auto& blocker: listed)
		{
			auto* const row = m_blockers_section->addNew<Wt::WContainerWidget>();
			row->setStyleClass(blocker.satisfied()
			                     ? "task-editor-blocker task-editor-blocker-satisfied"
			                     : "task-editor-blocker");

			// A link, so a blocker can be opened. Plain before setText: a
			// task title is person-typed, and WAnchor defaults to XHTML.
			auto* const title = row->addNew<Wt::WAnchor>(
			  Wt::WLink(Wt::LinkType::InternalPath, "/tasks/" + std::to_string(blocker.id)));
			title->setTextFormat(Wt::TextFormat::Plain);
			title->setText(Wt::WString::fromUTF8(blocker.title));

			// The state IN WORDS beside it. A satisfied blocker is shown
			// marked rather than hidden, and "marked" cannot mean a class
			// alone -- nothing announces a class.
			auto* const state = row->addNew<Wt::WText>();
			state->setTextFormat(Wt::TextFormat::Plain);
			state->setText(blocker.is_archived ? "Archived"
			                                   : std::string{status_label(blocker.task_status)});

			// Permission, not the freeze, decides whether this control
			// EXISTS: a viewer without edit_details gets no Remove button at
			// all, the same "the list is information, only the controls are
			// gated" rule the picker below follows. The freeze itself never
			// removes a control that permission already offered -- it only
			// disables it, exactly as build_assignees() disables a checkbox
			// rather than omitting it, so an archived task still shows what
			// a person COULD do once it is restored.
			if(!m_permissions.edit_details)
			{
				continue;
			}

			auto* const remove = row->addNew<Wt::WPushButton>("Remove");
			remove->setObjectName("task-editor-blocker-remove-" + std::to_string(blocker.id));
			// WHICH blocker. "Remove" repeated down the list is a set of
			// identical controls to anyone navigating by control -- the rule
			// board_view's card-move button already follows.
			remove->setAttributeValue("aria-label",
			                          Wt::WString::fromUTF8("Remove blocker " + blocker.title));
			remove->setEnabled(!m_loaded_archived);
			const auto blocker_id = blocker.id;
			remove->clicked().connect([this, blocker_id] { perform_remove_blocker(blocker_id); });
		}

		// No edit_details at all: nothing left to build. Unlike the freeze
		// below, this is an absence, not a disablement -- a viewer who can
		// never act here gets no control implying otherwise.
		if(!m_permissions.edit_details)
		{
			return;
		}

		auto* const add_row = m_blockers_section->addNew<Wt::WContainerWidget>();
		add_row->setStyleClass("task-editor-blocker-add");

		// add_form_field rather than a bare WComboBox + trailing WLabel:
		// this control used to build its own label AFTER the control
		// (setBuddy does not care about order, but a sighted "which comes
		// first" reading and a screen reader's forward-only one both do),
		// and had no error element at all, so add_blocker's refusals had
		// nowhere to land except the polite live region -- see
		// perform_add_blocker's own comment for the rest of that fix.
		m_blocker_field  = add_form_field(add_row, "blocker-add", "Add a blocker",
		                                  std::make_unique<Wt::WComboBox>(), false);
		m_blocker_picker = dynamic_cast<Wt::WComboBox*>(m_blocker_field.control);

		std::set<long long> already;
		for(const auto& blocker: listed)
		{
			already.insert(blocker.id);
		}

		for(const auto& candidate: m_db.list_tasks(/*include_archived=*/false))
		{
			// Never this task (blocker_self), never an existing link
			// (blocker_exists), never one already out of the way
			// (blocker_satisfied). Every refusal add_blocker can give for a
			// reason visible from here is a candidate this picker does not
			// offer -- what is left is the cycle, which needs the graph.
			//
			// blocker_is_satisfied, not an open-coded `== status::done`: this
			// used to state only half the rule and lean on
			// list_tasks(include_archived=false) above for the archived half,
			// so the picker read as though "satisfied" meant Done alone. It
			// selects the same candidates either way -- the argument really
			// does exclude archived tasks -- but only one of those two spells
			// out the rule it is applying, and only one of them keeps
			// agreeing with task_db if that argument ever changes.
			if(candidate.id == m_task_id || already.count(candidate.id) != 0 ||
			   blocker_is_satisfied(candidate.is_archived, candidate.task_status))
			{
				continue;
			}
			m_blocker_candidates.push_back(candidate.id);
			m_blocker_picker->addItem(Wt::WString::fromUTF8(candidate.title));
		}

		auto* const submit = add_row->addNew<Wt::WPushButton>("Add blocker");
		submit->setId("blocker-add-submit");
		submit->setStyleClass("button");
		submit->clicked().connect(this, &task_editor::perform_add_blocker);

		// Disabled, never omitted, for the freeze -- same rationale as the
		// Remove buttons above. Also disabled with nothing to add: an empty
		// picker offering a submit that could only fail is worse than one
		// that plainly cannot be pressed.
		if(m_loaded_archived || m_blocker_candidates.empty())
		{
			m_blocker_picker->setEnabled(false);
			submit->setEnabled(false);
		}
	}

	void task_editor::perform_add_blocker()
	{
		// Same convention as save()/toggle_archive(): the polite live
		// region is for a CONFIRMATION, and every refusal in this widget
		// goes to m_summary instead -- role="alert", shown, and focused, so
		// a screen-reader user actually hears it and lands on it, rather
		// than a refusal being announced politely in what
		// add_live_region's own class name calls the SUCCESS panel. This
		// used to be the one refusal path in the widget that did not
		// follow that rule.
		m_summary->hide();

		const int index = m_blocker_picker->currentIndex();
		if(index < 0 || static_cast<std::size_t>(index) >= m_blocker_candidates.size())
		{
			return;
		}
		const long long blocker_id = m_blocker_candidates[static_cast<std::size_t>(index)];

		// Re-derive authority at WRITE time, from the capabilities this
		// widget was built with and the database's CURRENT settings, never
		// m_permissions -- the identical rule save() and toggle_archive()
		// both state: a rendered control is not a held permission. A coach
		// can flip allow_member_edit_details off in Settings at any time,
		// and this widget does not re-render on a settings change, so the
		// controls on screen can still be enabled after that toggle flips --
		// only this fresh check, not the snapshot the form was built with,
		// stands between that click and a write it should not be allowed to
		// make.
		const auto fresh = permissions_for(m_viewer_capabilities, m_db.settings());
		if(!fresh.edit_details)
		{
			// No field error here: losing edit_details mid-session is not
			// something the PICKER's own choice is at fault for, the same
			// reason save()'s identical permission refusal never calls
			// set_field_error on any of its fields either.
			//
			// Adopted BEFORE the rebuild, and that ordering is the whole
			// point: rebuild_blockers() gates the picker and every Remove
			// button on m_permissions, so rebuilding against the stale
			// snapshot leaves the forbidden controls on screen and enabled,
			// and the next click simply earns the same refusal. This section
			// holds no typed text -- the picker's selection is transient and
			// the rows come from the database -- so refreshing it costs
			// nothing and the controls stop lying.
			m_permissions = fresh;
			rebuild_blockers();
			m_summary->setText("You are no longer permitted to change this task's blockers.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		const auto added = m_db.add_blocker(m_task_id, blocker_id, m_viewer_id);
		if(!added.has_value())
		{
			// One sentence per refusal, naming the mistake. A cycle in
			// particular has to be explained: "refused" alone leaves someone
			// clicking the same option again.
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
			// The rebuild FIRST, same reason toggle_archive() sets m_live
			// only after its own rebuild(): rebuild_blockers() tears down
			// and recreates the picker's field row on every call, so
			// m_blocker_field before this line is the PREVIOUS row -- a
			// set_field_error() ahead of the rebuild would be discarded by
			// it a moment later instead of ending up on screen.
			rebuild_blockers();
			set_field_error(m_blocker_field, message);
			m_summary->setText("This blocker could not be added. Check the note below the picker.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		rebuild_blockers();
		m_live->setText("Blocker added.");
	}

	void task_editor::perform_remove_blocker(long long blocker_id)
	{
		// Same re-derivation, same reason -- see perform_add_blocker()'s own
		// comment. Removing is arguably less dangerous than adding, but the
		// rule save()/toggle_archive() set is "never m_permissions at write
		// time", not "only when the write could do damage".
		m_summary->hide();

		const auto fresh = permissions_for(m_viewer_capabilities, m_db.settings());
		if(!fresh.edit_details)
		{
			// Adopted before the rebuild, for the reason perform_add_blocker()
			// spells out: rebuilding against the stale snapshot puts the
			// forbidden controls straight back on screen.
			m_permissions = fresh;
			rebuild_blockers();
			m_summary->setText("You are no longer permitted to change this task's blockers.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		const auto removed = m_db.remove_blocker(m_task_id, blocker_id, m_viewer_id);
		rebuild_blockers();
		if(removed.has_value())
		{
			m_live->setText("Blocker removed.");
			return;
		}

		// Not a field error: the failing control was a specific row's
		// Remove button, which rebuild_blockers() has just torn down --
		// there is no field left to point one at, the same shape
		// toggle_archive()'s own generic failure message is in.
		m_summary->setText("That blocker could not be removed.");
		m_summary->show();
		m_summary->setFocus();
	}

	std::string task_editor::title_value() const { return m_title.control->valueText().toUTF8(); }

	std::string task_editor::description_value() const { return m_description->text().toUTF8(); }

	void task_editor::set_title_for_test(const std::string& title)
	{
		m_title.control->setValueText(Wt::WString::fromUTF8(title));
	}

	void task_editor::set_start_date_for_test(const std::string& text)
	{
		m_start_date.control->setValueText(Wt::WString::fromUTF8(text));
	}

	void task_editor::set_end_date_for_test(const std::string& text)
	{
		m_end_date.control->setValueText(Wt::WString::fromUTF8(text));
	}

	void task_editor::save_for_test() { save(); }

	std::string task_editor::summary_text() const { return m_summary->text().toUTF8(); }

	bool task_editor::has_save_control() const { return m_save != nullptr; }

	bool task_editor::has_conflict_detail() const { return m_conflict_detail->count() > 0; }

	bool task_editor::assignee_checked_for_test(long long user_id) const
	{
		const auto it = std::find_if(m_assignee_boxes.begin(), m_assignee_boxes.end(),
		                             [user_id](const auto& entry) { return entry.first == user_id; });
		return it != m_assignee_boxes.end() && it->second->isChecked();
	}

	void task_editor::set_assignee_checked_for_test(long long user_id, bool value)
	{
		const auto it = std::find_if(m_assignee_boxes.begin(), m_assignee_boxes.end(),
		                             [user_id](const auto& entry) { return entry.first == user_id; });
		if(it != m_assignee_boxes.end())
		{
			it->second->setChecked(value);
		}
	}

	bool task_editor::watching_for_test() const { return m_db.watch_for(m_viewer_id, m_task_id).watching(); }

	void task_editor::press_watch_for_test() { toggle_watch(); }

	bool task_editor::has_archive_control() const { return m_archive != nullptr; }

	bool task_editor::archive_enabled_for_test() const
	{
		return m_archive != nullptr && m_archive->isEnabled();
	}

	bool task_editor::has_archive_reason_control() const { return m_archive_reason != nullptr; }

	void task_editor::set_archive_reason_for_test(const std::string& reason)
	{
		if(m_archive_reason != nullptr)
		{
			m_archive_reason->setText(Wt::WString::fromUTF8(reason));
		}
	}

	bool task_editor::title_enabled_for_test() const { return m_title.control->isEnabled(); }

	std::string task_editor::archive_button_text() const
	{
		return m_archive == nullptr ? std::string{} : m_archive->text().toUTF8();
	}

	void task_editor::press_archive_for_test() { toggle_archive(); }

	void task_editor::update_archive_button()
	{
		if(m_archive == nullptr)
		{
			return;
		}
		// Follows m_loaded_archived — the row as this form last saw it — not
		// a fresh read. The label has to describe what pressing the button
		// will actually attempt, and what it attempts is a write against
		// m_loaded_version; a label read from a row that has since moved on
		// would promise an action this form is about to have refused.
		m_archive->setText(m_loaded_archived ? "Unarchive this task" : "Archive this task");
	}

	void task_editor::toggle_archive()
	{
		if(m_archive == nullptr)
		{
			return;
		}

		m_summary->hide();
		// Cleared for the reason save() clears it: the panel describes a
		// CURRENT conflict, and this path either leaves it empty or
		// repopulates it fresh below.
		m_conflict_detail->clear();

		// Re-derived from the capability set and the database's CURRENT
		// settings, never m_permissions — the identical rule save() states.
		// A rendered control is not a held permission.
		const auto fresh = permissions_for(m_viewer_capabilities, m_db.settings());
		if(!fresh.archive_tasks)
		{
			// Adopted, so any later section rebuild renders against what is
			// true now rather than against the snapshot this form was built
			// with.
			m_permissions = fresh;
			// And disabled, not merely refused. This button carries no typed
			// text -- the reason box beside it does, and it is deliberately
			// left alone -- so taking the control away costs the viewer
			// nothing and stops it advertising an act it can no longer
			// perform. Left enabled it invites the same click and the same
			// refusal indefinitely.
			//
			// Not rebuild(): that would tear down and recreate the archive
			// reason box along with everything else, discarding whatever the
			// viewer had typed into it. See save()'s own refusal for the
			// general form of that argument.
			if(m_archive != nullptr)
			{
				m_archive->setEnabled(false);
			}
			m_summary->setText("You do not have permission to archive this task.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		const bool next = !m_loaded_archived;

		// The note travels WITH the archive, in one call: task_db writes it
		// inside the same transaction, so a refused archive leaves no
		// explanation standing for something that never happened. This used
		// to be two calls — post_comment, then the archive — and the gap
		// between them was a real hole this widget had to apologise for in
		// its own refusal message.
		//
		// A blank or whitespace-only reason is simply no reason: task_db
		// writes nothing for one and archives anyway, so there is nothing to
		// pre-check here.
		std::optional<archive_note> note;
		if(next && m_archive_reason != nullptr)
		{
			std::vector<roster_entry> roster;
			for(const auto& holder:
			    m_users.list_users_with_capability(m_viewer_id, auth::capability::use_task_board))
			{
				roster.push_back(roster_entry{holder.id, holder.display_name});
			}
			note = archive_note{m_archive_reason->text().toUTF8(), std::move(roster)};
		}

		// The two-function split is what makes "unarchive with a note"
		// unwritable — see task_db.hpp. The branch here is the price, and it
		// is the honest one: the two actions genuinely differ now.
		const auto result = next
		                      ? m_db.archive_task(m_task_id, m_loaded_version, m_viewer_id, note)
		                      : m_db.unarchive_task(m_task_id, m_loaded_version, m_viewer_id);
		if(result.has_value())
		{
			adopt_current_state(*result);
			// The WHOLE form, not just the button's label: the freeze decides
			// the notice, the disabled fields, whether a Save button exists,
			// and the comment thread's own forms. Relabelling alone left
			// every one of those describing the task's previous state until
			// the person reloaded.
			rebuild();
			// AFTER the rebuild, never before — rebuild() replaces m_live
			// along with every other child, so an announcement set first
			// would be thrown away with the widget that held it.
			m_live->setText(next ? "Task archived." : "Task unarchived.");
			return;
		}

		if(result.error() == task_error::stale)
		{
			// The same surface a refused Save raises, built from the same
			// helper — a second, parallel conflict panel would be free to
			// drift from this one.
			const auto now = m_db.current_state(m_task_id);
			if(now)
			{
				adopt_current_state(*now);
			}
			update_archive_button();

			// No note-was-posted caveat any more: the note and the archive
			// are one transaction, so a refusal wrote neither.
			m_summary->setText("This task was not archived: someone else changed it while you had it open. "
			                   "Press the button again to act on their version, or reload the page.");
			m_summary->show();
			m_summary->setFocus();

			rebuild_conflict_detail(now);
			return;
		}

		m_summary->setText("This task could not be archived.");
		m_summary->show();
		m_summary->setFocus();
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
		m_loaded_archived     = now.is_archived;
	}

	void task_editor::toggle_watch()
	{
		if(m_watch == nullptr)
		{
			// The "This task no longer exists." branch built no controls
			// at all — see the constructor's early return.
			return;
		}
		const bool currently_watching = m_db.watch_for(m_viewer_id, m_task_id).watching();
		// The EXPLICIT path: set_watching stores `false` rather than
		// deleting the row when a watcher opts out, which is what makes the
		// opt-out survive the next auto-watch trigger (a create or an
		// assignment). engage_watch's re-engagement path is deliberately
		// NOT used here — this is a person pressing a button, not a mention
		// or their own comment.
		m_db.set_watching(m_viewer_id, m_task_id, !currently_watching);
		update_watch_button();
	}

	void task_editor::update_watch_button()
	{
		if(m_watch == nullptr)
		{
			return;
		}
		const bool watching = m_db.watch_for(m_viewer_id, m_task_id).watching();
		m_watch->setText(watching ? "Unwatch this task" : "Watch this task");
		m_watch->setAttributeValue("aria-pressed", watching ? "true" : "false");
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

	// Empty text is the only input that means "no date" — an invalid WDate
	// for anything else means the text did not parse, and save() is the one
	// that must tell those two apart: it refuses the second with a field
	// error rather than silently discarding what was typed, which is why
	// this function itself does not distinguish them further.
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

	std::vector<long long> task_editor::selected_assignees() const
	{
		std::vector<long long> out;
		for(const auto& entry: m_assignee_boxes)
		{
			if(entry.second->isChecked())
			{
				out.push_back(entry.first);
			}
		}
		// Sorted, not insertion order: m_assignee_boxes is ordered by
		// username (list_users_with_capability's own order), not by id, but
		// task_db stores assignee_ids in exactly the order it is given and
		// reads them back the same way (task_db.cpp's entry_from_locked has
		// no ORDER BY on that query). Two saves that end up with the
		// identical SET of assignees must produce identical stored text, or
		// update_task's own audit comparison and this editor's
		// conflict-panel diff would both see a "change" that never
		// happened — a person merely re-opening the form and pressing Save
		// unchanged.
		std::sort(out.begin(), out.end());
		return out;
	}

	bool task_editor::assignee_change_permitted(const permissions&             fresh,
	                                            const std::vector<long long>& next) const
	{
		const bool loaded_had_nobody = m_loaded_assignee_ids.empty();

		for(const auto id: next)
		{
			const bool was_present = std::find(m_loaded_assignee_ids.begin(), m_loaded_assignee_ids.end(), id) !=
			                        m_loaded_assignee_ids.end();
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
			const bool still_present = std::find(next.begin(), next.end(), id) != next.end();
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

	void task_editor::update_preview()
	{
		// Format before text, always — the ordering this branch has shipped
		// wrong five times now, most recently inside WAnchor's two-argument
		// constructor. XHTML here is the deliberate exception: the content
		// comes from content::markdown_to_html, which runs cmark WITHOUT
		// CMARK_OPT_UNSAFE — the property test_markdown.cpp's new cases pin —
		// so raw HTML and dangerous link schemes are already stripped before
		// this line ever runs. This is the one place person-typed text is
		// intentionally handed to Wt as markup.
		m_preview->setTextFormat(Wt::TextFormat::XHTML);
		m_preview->setText(content::markdown_to_html(m_description->text().toUTF8()));
	}

	void task_editor::save()
	{
		clear_field_error(m_title);
		clear_field_error(m_start_date);
		clear_field_error(m_end_date);
		m_summary->hide();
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
			m_summary->setText("This task could not be saved. Check the fields marked below.");
			m_summary->show();
			m_summary->setFocus();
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
			m_summary->setText("This task could not be saved. Check the fields marked below.");
			m_summary->show();
			m_summary->setFocus();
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
			m_summary->setText("You are no longer permitted to edit this task's details.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		const auto typed_assignees = selected_assignees();
		if(!assignee_change_permitted(fresh, typed_assignees))
		{
			m_summary->setText("You are no longer permitted to make that assignment change.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		update_fields fields;
		fields.title        = typed_title;
		fields.description  = typed_description;
		fields.type_id      = typed_type;
		fields.start_date   = typed_start;
		fields.end_date     = typed_end;
		fields.assignee_ids = typed_assignees;

		const auto result = m_db.update_task(m_task_id, fields, m_loaded_version, m_viewer_id);
		if(result)
		{
			m_loaded_version      = result->version;
			m_loaded_title        = result->title;
			m_loaded_description  = result->description;
			m_loaded_type_id      = result->type_id;
			m_loaded_start_date   = result->start_date;
			m_loaded_end_date     = result->end_date;
			m_loaded_assignee_ids = result->assignee_ids;
			m_live->setText("Saved.");
			rebuild_history();
			return;
		}

		if(result.error() == task_error::archived)
		{
			// Archived out from under this form by someone else. The controls
			// this branch describes are already gone on a freshly-rendered
			// archived task; this is the case where they were not, because
			// the form predates the archive.
			m_summary->setText("This task was not saved: it has been archived, and an archived task is "
			                   "read-only. Reload the page to see it as it now stands.");
			m_summary->show();
			m_summary->setFocus();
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
				// The Archive control's label follows m_loaded_archived,
				// which adopt_current_state just moved: a concurrent
				// archive must not leave this form offering "Archive"
				// for a row that is already archived.
				update_archive_button();
			}

			std::string message =
			  "This task was not saved: someone else changed it while you had it open. "
			  "Your text is still here. Press Save again to overwrite their version, or "
			  "reload the page to start from theirs.";
			m_summary->setText(message);
			m_summary->show();
			m_summary->setFocus();

			rebuild_conflict_detail(now);
			return;
		}

		m_summary->setText("This task could not be saved.");
		m_summary->show();
		m_summary->setFocus();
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

		auto* const heading = m_conflict_detail->addNew<Wt::WText>();
		heading->setInline(false);
		heading->setHtmlTagName("h3");
		heading->setTextFormat(Wt::TextFormat::Plain);
		heading->setText("What changed");

		auto* const list = m_conflict_detail->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("dl");

		// field — theirs — yours, using TextFormat::Plain on every value:
		// every one of these strings can contain person-typed text (a title,
		// a description) and none of it has been through markdown_to_html.
		const auto add_row = [list](const std::string& field, const std::string& theirs,
		                            const std::string& yours) {
			auto* const dt = list->addNew<Wt::WText>();
			dt->setHtmlTagName("dt");
			dt->setTextFormat(Wt::TextFormat::Plain);
			dt->setText(field);

			auto* const theirs_dd = list->addNew<Wt::WText>();
			theirs_dd->setHtmlTagName("dd");
			theirs_dd->setTextFormat(Wt::TextFormat::Plain);
			theirs_dd->setText("Theirs: " + theirs);

			auto* const yours_dd = list->addNew<Wt::WText>();
			yours_dd->setHtmlTagName("dd");
			yours_dd->setTextFormat(Wt::TextFormat::Plain);
			yours_dd->setText("Yours: " + yours);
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
			add_row("Start date", date_text(now->start_date), date_text(yours_start));
		}
		if(date_text(now->end_date) != date_text(yours_end))
		{
			add_row("End date", date_text(now->end_date), date_text(yours_end));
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

		auto* const heading = m_history->addNew<Wt::WText>();
		heading->setInline(false);
		heading->setHtmlTagName("h3");
		heading->setTextFormat(Wt::TextFormat::Plain);
		heading->setText("History");

		const auto events = m_db.events_for(m_task_id);
		if(events.empty())
		{
			auto* const empty = m_history->addNew<Wt::WText>();
			empty->setInline(false);
			empty->setTextFormat(Wt::TextFormat::Plain);
			empty->setText("No history yet.");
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

				auto* const change_text = change_item->addNew<Wt::WText>();
				change_text->setTextFormat(Wt::TextFormat::Plain);
				change_text->setText(field_label(c.field_name) + ": " + old_display + " -> " + new_display);
			}
		}
	}
} // namespace tasks
