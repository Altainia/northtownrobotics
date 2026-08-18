#include "task_editor.hpp"

#include <Wt/WComboBox.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WTextArea.h>

#include <charconv>
#include <map>
#include <optional>
#include <string>

#include "content/markdown.hpp"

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

		std::string ids_text(const std::vector<long long>& ids)
		{
			std::string out;
			for(const auto id: ids)
			{
				if(!out.empty())
				{
					out += ",";
				}
				out += std::to_string(id);
			}
			return out;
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
			return field_name;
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
	                         auth::capability_set viewer_capabilities, long long viewer_id):
	  m_db{db},
	  m_task_id{task_id},
	  m_permissions{std::move(viewer_permissions)},
	  m_viewer_capabilities{viewer_capabilities},
	  m_viewer_id{viewer_id}
	{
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
		m_loaded_assignee_ids = loaded->assignee_ids;

		m_heading = addNew<Wt::WText>();
		m_heading->setInline(false);
		m_heading->setHtmlTagName("h2");
		// Plain BEFORE setText, always: a task title is person-typed.
		m_heading->setTextFormat(Wt::TextFormat::Plain);
		m_heading->setText(Wt::WString::fromUTF8(loaded->title));

		m_summary = add_error_summary(this, "task-editor-summary");
		m_live    = add_live_region(this);

		auto* const form = addNew<Wt::WContainerWidget>();
		form->setStyleClass("task-fields");

		const bool editable = m_permissions.edit_details;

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

		if(editable)
		{
			m_save = form->addNew<Wt::WPushButton>("Save");
			m_save->setId("save-task");
			m_save->setStyleClass("button button-primary");
			m_save->clicked().connect(this, &task_editor::save);
		}
		else
		{
			// No Save control at all — the read-only view says why, rather
			// than offering a button that write-time re-derivation would
			// only refuse.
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

		m_conflict_detail = addNew<Wt::WContainerWidget>();
		m_conflict_detail->setStyleClass("conflict-detail");

		m_history = addNew<Wt::WContainerWidget>();
		m_history->setStyleClass("task-history");

		update_preview();
		rebuild_history();
	}

	std::string task_editor::title_value() const { return m_title.control->valueText().toUTF8(); }

	std::string task_editor::description_value() const { return m_description->text().toUTF8(); }

	void task_editor::set_title_for_test(const std::string& title)
	{
		m_title.control->setValueText(Wt::WString::fromUTF8(title));
	}

	void task_editor::save_for_test() { save(); }

	std::string task_editor::summary_text() const { return m_summary->text().toUTF8(); }

	bool task_editor::has_save_control() const { return m_save != nullptr; }

	bool task_editor::has_conflict_detail() const { return m_conflict_detail->count() > 0; }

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

	std::vector<long long> task_editor::selected_assignees() const
	{
		// No control here edits this list. task_editor's constructor is
		// given no auth::user_db (Task 8's interface, five parameters, none
		// of them a user directory), so there is no way to resolve a user id
		// to a name for a picker — showing raw ids would be worse than no
		// control at all. Reassignment (permissions::reassign,
		// self_assign_unassigned, self_assign_assigned) is not wired to any
		// control here; a save from this editor always carries forward
		// exactly what was loaded, never silently dropping or inventing
		// assignees.
		return m_loaded_assignee_ids;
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

		// Re-derive authority at WRITE time. A form rendered before a coach
		// tightened the toggles must not save under the old rules.
		if(!permissions_for(m_viewer_capabilities, m_db.settings()).edit_details)
		{
			m_summary->setText("You are no longer permitted to edit this task.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		update_fields fields;
		fields.title        = typed_title;
		fields.description  = m_description->text().toUTF8();
		fields.type_id      = selected_type_id();
		fields.start_date   = parsed_start_date();
		fields.end_date     = parsed_end_date();
		fields.assignee_ids = selected_assignees();

		const auto result = m_db.update_task(m_task_id, fields, m_loaded_version, m_viewer_id);
		if(result)
		{
			m_loaded_version = result->version;
			m_live->setText("Saved.");
			rebuild_history();
			return;
		}

		if(result.error() == task_error::stale)
		{
			const auto now = m_db.current_state(m_task_id);

			// NOTHING typed is touched. The controls keep their values; only
			// the version the next save will be checked against moves on, so
			// pressing Save again is a deliberate overwrite rather than a
			// second refusal.
			m_loaded_version = now ? now->version : m_loaded_version;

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
			add_row("Assignees", ids_text(now->assignee_ids), ids_text(yours_assignees));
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
			// event_type is one of a fixed set task_db writes itself
			// ("created", "edited", "moved", "archived", "unarchived") —
			// not person-typed — but actor_id names no one: matching
			// auth_event and revision_record, history keeps ids, never a
			// name, so a removed account still leaves a legible trail.
			summary->setText(event.event_type + " (actor " + std::to_string(event.actor_id) + ") on " +
			                 event.occurred_at.toString("yyyy-MM-dd HH:mm").toUTF8());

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

				auto* const change_item = changes->addNew<Wt::WText>();
				change_item->setInline(false);
				change_item->setTextFormat(Wt::TextFormat::Plain);
				change_item->setText(field_label(c.field_name) + ": " + old_display + " -> " + new_display);
			}
		}
	}
} // namespace tasks
