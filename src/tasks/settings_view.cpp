#include "settings_view.hpp"

#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>

#include <array>
#include <string_view>
#include <utility>

#include "tasks/permissions.hpp"

namespace tasks
{
	namespace
	{
		// One entry per toggle: the field's name (also its WCheckBox's
		// objectName, per the brief's test seam), the label text a person
		// reads, and a pointer-to-member so build_toggles() and save() can
		// both walk this one array instead of five near-identical repeats
		// of "if the checkbox says X, set settings_entry::X."
		struct toggle_spec
		{
			std::string_view field_name;
			std::string_view label;
			bool settings_entry::* member;
		};

		constexpr std::array<toggle_spec, 5> toggle_specs{{
		  {"allow_member_move_columns", "Move a task between columns",
		   &settings_entry::allow_member_move_columns},
		  {"allow_self_assign_unassigned", "Assign themselves to a task nobody is assigned to",
		   &settings_entry::allow_self_assign_unassigned},
		  {"allow_self_assign_assigned", "Assign themselves to a task someone else is already assigned to",
		   &settings_entry::allow_self_assign_assigned},
		  {"allow_abandon", "Remove themselves from a task they are assigned to",
		   &settings_entry::allow_abandon},
		  {"allow_member_edit_details", "Edit a task's title, description, type and dates",
		   &settings_entry::allow_member_edit_details},
		}};

		// A neutral fallback so a swatch still draws something for a row
		// whose stored colour somehow fails is_valid_type_color() — see
		// task.hpp's comment on that function, and board_view.cpp /
		// timeline_view.cpp's identical fallbacks at the two render sites
		// this screen's own writes feed.
		constexpr std::string_view default_type_swatch_color = "#94a3b8";

		std::string field_error_for(task_type_error error)
		{
			switch(error)
			{
			case task_type_error::invalid_name:
				return "Enter a name.";
			case task_type_error::duplicate_name:
				return "A type with this name already exists.";
			case task_type_error::invalid_color:
				return "Enter a colour as #rgb or #rrggbb.";
			case task_type_error::not_found:
				return "This type no longer exists.";
			case task_type_error::none:
				break;
			}
			return "This type could not be saved.";
		}
	} // namespace

	settings_view::settings_view(task_db& db, auth::capability_set viewer_capabilities, long long actor_id,
	                             actor_lookup resolve_actor):
	  m_db{db},
	  m_viewer_capabilities{viewer_capabilities},
	  m_actor_id{actor_id},
	  m_resolve_actor{std::move(resolve_actor)}
	{
		setStyleClass("tasks-settings");

		m_summary = add_error_summary(this, "tasks-settings-summary");
		m_live    = add_live_region(this);

		const auto current = m_db.settings();

		build_toggles(this, current);
		build_type_section(this);

		m_save = addNew<Wt::WPushButton>("Save");
		m_save->setId("tasks-settings-save");
		m_save->setStyleClass("button button-primary");
		m_save->clicked().connect(this, &settings_view::save);

		m_audit = addNew<Wt::WContainerWidget>();
		rebuild_audit_log();
	}

	void settings_view::build_toggles(Wt::WContainerWidget* parent, const settings_entry& current)
	{
		auto* const fieldset = parent->addNew<Wt::WContainerWidget>();
		fieldset->setHtmlTagName("fieldset");
		fieldset->setStyleClass("tasks-settings-toggles");

		auto* const legend = fieldset->addNew<Wt::WText>();
		legend->setHtmlTagName("legend");
		// Plain before setText: this branch has shipped the reverse order
		// five times.
		legend->setTextFormat(Wt::TextFormat::Plain);
		legend->setText("What members may do");

		for(const auto& spec: toggle_specs)
		{
			auto* const row = fieldset->addNew<Wt::WContainerWidget>();
			row->setStyleClass("tasks-settings-toggle");

			auto checkbox = std::make_unique<Wt::WCheckBox>();
			checkbox->setId(std::string{"tasks-settings-"} + std::string{spec.field_name});
			// setObjectName, not setId: the brief's test seam
			// (toggle_checked/set_toggle_for_test) finds this by object
			// name so it works without a fragile tree walk, and the two
			// names need not be the same string — only the id has the
			// hyphen-vs-underscore DOM-attribute constraints.
			checkbox->setObjectName(std::string{spec.field_name});
			checkbox->setChecked(current.*(spec.member));

			auto* const box = row->addWidget(std::move(checkbox));

			auto* const label = row->addNew<Wt::WLabel>();
			label->setTextFormat(Wt::TextFormat::Plain);
			label->setText(std::string{spec.label});
			label->setBuddy(box);
		}
	}

	void settings_view::build_type_section(Wt::WContainerWidget* parent)
	{
		auto* const section = parent->addNew<Wt::WContainerWidget>();
		section->setStyleClass("tasks-settings-types");

		auto* const heading = section->addNew<Wt::WText>();
		heading->setInline(false);
		heading->setHtmlTagName("h2");
		heading->setTextFormat(Wt::TextFormat::Plain);
		heading->setText("Task types");

		m_type_list = section->addNew<Wt::WContainerWidget>();
		m_type_list->setHtmlTagName("ul");
		m_type_list->setStyleClass("tasks-settings-type-list");
		rebuild_type_list();

		auto* const add_form = section->addNew<Wt::WContainerWidget>();
		add_form->setStyleClass("tasks-settings-add-type");

		m_type_name_field = add_form_field(add_form, "tasks-settings-type-name", "Name",
		                                   std::make_unique<Wt::WLineEdit>(), true);
		m_type_color_field = add_form_field(add_form, "tasks-settings-type-color", "Colour (e.g. #c8102e)",
		                                    std::make_unique<Wt::WLineEdit>(), true);

		auto* const add = add_form->addNew<Wt::WPushButton>("Add");
		add->setId("tasks-settings-add-type");
		add->setStyleClass("button");
		add->clicked().connect(this, &settings_view::perform_add_type);
	}

	void settings_view::rebuild_type_list()
	{
		m_type_list->clear();

		for(const auto& type: m_db.list_types())
		{
			auto* const item = m_type_list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");

			auto* const swatch = item->addNew<Wt::WContainerWidget>();
			swatch->setStyleClass("tasks-settings-type-swatch");
			// Same guard as board_view.cpp's card and timeline_view.cpp's
			// bar: a colour that fails is_valid_type_color() must not reach
			// a `style` attribute unchecked, even though create_type and
			// update_type both now refuse to write anything else — a row
			// saved before that check existed could still be here.
			swatch->setAttributeValue(
			  "style", "background-color: " + (is_valid_type_color(type.color)
			                                     ? type.color
			                                     : std::string{default_type_swatch_color}));

			auto* const name = item->addNew<Wt::WText>();
			// Plain before setText: a type name is person-typed.
			name->setTextFormat(Wt::TextFormat::Plain);
			name->setText(Wt::WString::fromUTF8(type.name));

			auto* const remove = item->addNew<Wt::WPushButton>("Delete");
			remove->setStyleClass("button button-danger");
			// The accessible name says WHICH type. A column of identical
			// "Delete" buttons is useless to anyone navigating by control —
			// see board_view.cpp's identical "Move " + title precedent.
			remove->setAttributeValue("aria-label", Wt::WString::fromUTF8("Delete " + type.name));
			const auto type_id = type.id;
			remove->clicked().connect([this, type_id] { perform_delete_type(type_id); });
		}
	}

	void settings_view::rebuild_audit_log()
	{
		m_audit->clear();

		auto* const heading = m_audit->addNew<Wt::WText>();
		heading->setInline(false);
		heading->setHtmlTagName("h2");
		heading->setTextFormat(Wt::TextFormat::Plain);
		heading->setText("Change log");

		auto events = m_db.settings_events(); // oldest first
		if(events.empty())
		{
			auto* const empty = m_audit->addNew<Wt::WText>();
			empty->setInline(false);
			empty->setTextFormat(Wt::TextFormat::Plain);
			empty->setText("No changes yet.");
			return;
		}

		auto* const table = m_audit->addNew<Wt::WContainerWidget>();
		table->setHtmlTagName("table");

		auto* const head     = table->addNew<Wt::WContainerWidget>();
		head->setHtmlTagName("thead");
		auto* const head_row = head->addNew<Wt::WContainerWidget>();
		head_row->setHtmlTagName("tr");
		for(const std::string_view column: {"When", "Who", "Setting", "From", "To"})
		{
			auto* const th = head_row->addNew<Wt::WText>();
			th->setHtmlTagName("th");
			th->setAttributeValue("scope", "col");
			th->setTextFormat(Wt::TextFormat::Plain);
			th->setText(std::string{column});
		}

		auto* const body = table->addNew<Wt::WContainerWidget>();
		body->setHtmlTagName("tbody");

		const auto add_cell = [](Wt::WContainerWidget* row, const std::string& text) {
			auto* const cell = row->addNew<Wt::WText>();
			cell->setHtmlTagName("td");
			// Plain before setText, always: every one of these values can
			// carry person-typed text (the actor's display name) or, for
			// old_value/new_value, at least text this widget did not itself
			// construct as markup.
			cell->setTextFormat(Wt::TextFormat::Plain);
			cell->setText(Wt::WString::fromUTF8(text));
		};

		// Newest first: settings_events() returns oldest first, and a
		// change log a coach opens is a question about what happened most
		// recently.
		for(auto it = events.rbegin(); it != events.rend(); ++it)
		{
			auto* const row = body->addNew<Wt::WContainerWidget>();
			row->setHtmlTagName("tr");

			add_cell(row, it->occurred_at.toString("yyyy-MM-dd HH:mm").toUTF8());
			add_cell(row, actor_display_name(it->actor_id));
			// The raw field name, not a friendly label: this is the same
			// ids-not-names discipline the rest of this sub-project applies
			// to actors, extended to the setting itself so this table stays
			// unambiguous against task_db::settings_event_entry::field_name.
			add_cell(row, it->field_name);
			add_cell(row, it->old_value);
			add_cell(row, it->new_value);
		}
	}

	std::string settings_view::actor_display_name(long long actor_id) const
	{
		if(m_resolve_actor)
		{
			if(const auto name = m_resolve_actor(actor_id); name.has_value())
			{
				return *name;
			}
		}
		// No lookup was given, or the lookup found nothing for this id —
		// either way, never a stored name. Matches task_settings_event's
		// own contract: it keeps actor_id only, exactly as auth_event and
		// revision_record do, so a removed account leaves a legible history
		// without leaving a person's name in the database.
		return "a removed member";
	}

	bool settings_view::toggle_checked(const std::string& field_name)
	{
		auto* const box = dynamic_cast<Wt::WCheckBox*>(find(field_name));
		return box != nullptr && box->isChecked();
	}

	void settings_view::set_toggle_for_test(const std::string& field_name, bool value)
	{
		auto* const box = dynamic_cast<Wt::WCheckBox*>(find(field_name));
		if(box != nullptr)
		{
			box->setChecked(value);
		}
	}

	void settings_view::save_for_test() { save(); }

	void settings_view::add_type_for_test(const std::string& name, const std::string& color)
	{
		m_type_name_field.control->setValueText(Wt::WString::fromUTF8(name));
		m_type_color_field.control->setValueText(Wt::WString::fromUTF8(color));
		perform_add_type();
	}

	void settings_view::save()
	{
		m_summary->hide();

		// Re-derive authority at WRITE time, from the capabilities this
		// widget was built with and the database's CURRENT settings — never
		// the settings this form loaded with. A screen rendered before a
		// coach revoked manage_tasks must not save under the old rules.
		if(!permissions_for(m_viewer_capabilities, m_db.settings()).manage_settings)
		{
			m_summary->setText("You are no longer permitted to change task settings.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		settings_entry next;
		for(const auto& spec: toggle_specs)
		{
			const auto* const box = dynamic_cast<Wt::WCheckBox*>(find(std::string{spec.field_name}));
			next.*(spec.member) = box != nullptr && box->isChecked();
		}

		const auto result = m_db.update_settings(next, m_actor_id);
		if(!result)
		{
			m_summary->setText("Settings could not be saved.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		rebuild_audit_log();

		// Announce through the live region and leave focus on Save — not on
		// the summary, which stays hidden on a success: there is nothing
		// here for a screen-reader user to be sent to read.
		m_live->setText(*result == 0 ? "Nothing changed." : "Settings saved.");
		m_save->setFocus();
	}

	void settings_view::perform_add_type()
	{
		clear_field_error(m_type_name_field);
		clear_field_error(m_type_color_field);
		m_summary->hide();

		if(!permissions_for(m_viewer_capabilities, m_db.settings()).manage_settings)
		{
			m_summary->setText("You are no longer permitted to manage task types.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		const auto name  = m_type_name_field.control->valueText().toUTF8();
		const auto color = m_type_color_field.control->valueText().toUTF8();

		const auto result = m_db.create_type(name, color);
		if(!result)
		{
			const auto message = field_error_for(result.error());
			if(result.error() == task_type_error::invalid_color)
			{
				set_field_error(m_type_color_field, message);
			}
			else
			{
				set_field_error(m_type_name_field, message);
			}
			m_summary->setText("This type could not be added. Check the fields marked below.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		m_type_name_field.control->setValueText("");
		m_type_color_field.control->setValueText("");
		m_live->setText("Type added.");
		rebuild_type_list();
	}

	void settings_view::perform_delete_type(long long type_id)
	{
		m_summary->hide();

		if(!permissions_for(m_viewer_capabilities, m_db.settings()).manage_settings)
		{
			m_summary->setText("You are no longer permitted to manage task types.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		if(!m_db.delete_type(type_id))
		{
			m_summary->setText("This type could not be deleted.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		m_live->setText("Type deleted.");
		rebuild_type_list();
	}
} // namespace tasks
