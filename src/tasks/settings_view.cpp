#include "settings_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <memory>
#include <string_view>
#include <utility>

#include "media/file_types.hpp"
#include "paths.hpp"
#include "tasks/activity_feed.hpp"
#include "tasks/attachment_limits.hpp"
#include "tasks/permissions.hpp"
#include "tasks/tasks_routes.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/form_checkbox.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		// The permission card's id, and the form form_dirty.js tracks.
		constexpr std::string_view permissions_form_id = "tasks-settings-permissions";
		// The attachment card's id, and its own tracked form.
		constexpr std::string_view attachments_form_id = "tasks-settings-attachments";
		constexpr std::string_view max_attachment_field = "max_attachment_mb";
		constexpr std::string_view max_attachment_label = "Largest task attachment (MB)";

		std::string limit_refusal(std::size_t ceiling)
		{
			return "Enter a whole number of MB from 1 to " + std::to_string(ceiling) + ".";
		}

		// A whole number from 1 to `ceiling`, as typed (surrounding blanks
		// ignored): digits only, so "2.5", "1e3" and "-1" are refused rather
		// than read as something else.
		std::optional<int> parse_limit(const std::string& typed, std::size_t ceiling)
		{
			const auto text = text::trim_copy(typed);
			if(text.empty() || text.size() > 6 ||
			   !std::ranges::all_of(text, [](unsigned char c) { return std::isdigit(c) != 0; }))
			{
				return std::nullopt;
			}
			const auto value = std::stoi(text);
			if(value < 1 || static_cast<std::size_t>(value) > ceiling)
			{
				return std::nullopt;
			}
			return value;
		}

		// One entry per toggle: the settings field (also its checkbox's
		// objectName, the test seam), the label and the line under it a
		// person reads, the change log's words for it, and a pointer-to-
		// member so the build, the save and the log walk this one array.
		// The label and help are the layout spec's, verbatim.
		struct toggle_spec
		{
			std::string_view field_name;
			std::string_view label;
			std::string_view help;
			std::string_view log_label;
			bool settings_entry::* member;
		};

		constexpr std::array<toggle_spec, 5> toggle_specs{{
		  {"allow_member_move_columns", "Move tasks between columns",
		   "Drag a card to another column, or use ⋯ on it or Status on the task.", "Members may move tasks between columns",
		   &settings_entry::allow_member_move_columns},
		  {"allow_self_assign_unassigned", "Take an unassigned task", "Add themselves to a task nobody holds yet.",
		   "Members may take an unassigned task", &settings_entry::allow_self_assign_unassigned},
		  {"allow_self_assign_assigned", "Join an assigned task",
		   "Add themselves alongside the people already on it.", "Members may join an assigned task",
		   &settings_entry::allow_self_assign_assigned},
		  {"allow_abandon", "Remove themselves from a task", "Step off a task they were assigned to.",
		   "Members may remove themselves from a task", &settings_entry::allow_abandon},
		  {"allow_member_edit_details", "Edit task details", "Change the title, description, type and dates.",
		   "Members may edit task details", &settings_entry::allow_member_edit_details},
		}};

		// A neutral stand-in so a chip still draws for a row whose stored
		// color fails is_valid_type_color() (one saved before that check
		// existed) — board_view.cpp's and timeline_view.cpp's fallback too.
		constexpr std::string_view fallback_color = "#94a3b8";
		// What a new type starts as.
		constexpr std::string_view new_type_color = "#5b7fd6";

		constexpr std::string_view settings_path    = "/tasks/settings";
		constexpr std::string_view not_permitted    = "You are no longer permitted to manage task types.";
		constexpr std::string_view check_the_fields = "This type was not saved. Check the fields marked below.";
		constexpr std::string_view type_gone        = "This type no longer exists.";

		std::string chip_color(const std::string& color)
		{
			return is_valid_type_color(color) ? color : std::string{fallback_color};
		}

		// What <input type="color"> holds: "#rrggbb", lower case. A stored
		// "#abc" is "#aabbcc" there, and anything invalid the fallback.
		std::string picker_value(const std::string& color)
		{
			const auto valid = chip_color(color);
			std::string out{"#"};
			if(valid.size() == 4)
			{
				for(std::size_t i = 1; i < 4; ++i)
				{
					out += valid[i];
					out += valid[i];
				}
			}
			else
			{
				out += valid.substr(1);
			}
			return text::to_lower(out);
		}

		void set_chip(Wt::WText* chip, const std::string& name, const std::string& color)
		{
			ui::set_plain_text(chip, name);
			// Through is_valid_type_color only: a value reaching a `style`
			// attribute unchecked could close the declaration and inject CSS.
			chip->setAttributeValue("style", "--card-type-color: " + chip_color(color));
		}

		Wt::WText* add_chip(Wt::WContainerWidget* parent, const std::string& name, const std::string& color)
		{
			// .card-type: the board's own chip, so a type looks the same here
			// as on a card. The name is the signal; the color a border only.
			auto* const chip = ui::add_text(parent, "", "card-type settings-type-chip");
			set_chip(chip, name, color);
			return chip;
		}

		Wt::WContainerWidget* add_div(Wt::WContainerWidget* parent, const std::string& style)
		{
			auto* const box = parent->addNew<Wt::WContainerWidget>();
			box->setStyleClass(style);
			return box;
		}

		// A card: <section aria-labelledby> with its own <h2>, the head row the
		// heading sits in (for a control opposite it), and the body.
		struct card
		{
			Wt::WContainerWidget* head{nullptr};
			Wt::WContainerWidget* body{nullptr};
			Wt::WContainerWidget* section{nullptr};
		};

		card add_card(Wt::WContainerWidget* parent, const std::string& id, const std::string& title)
		{
			card out;
			out.section = parent->addNew<Wt::WContainerWidget>();
			out.section->setHtmlTagName("section");
			out.section->setStyleClass("settings-card");
			out.section->setId(id);
			out.section->setAttributeValue("aria-labelledby", id + "-heading");
			out.head = add_div(out.section, "settings-card-head");
			auto* const heading = ui::add_heading(out.head, "h2", title);
			heading->setId(id + "-heading");
			// A place for focus to land (the permission card's Save, disabled
			// by its own save).
			heading->setAttributeValue("tabindex", "-1");
			out.body = add_div(out.section, "settings-card-body");
			return out;
		}

		void collect_text(Wt::WWidget* w, std::string& out)
		{
			if(auto* const t = dynamic_cast<Wt::WText*>(w))
			{
				out += t->text().toUTF8();
				out += '\n';
			}
			if(auto* const c = dynamic_cast<Wt::WContainerWidget*>(w))
			{
				for(int i = 0; i < c->count(); ++i)
				{
					collect_text(c->widget(i), out);
				}
			}
		}

		bool may_manage_board(task_db& db, auth::capability_set capabilities)
		{
			return permissions_for(capabilities, db.settings()).manage_settings;
		}

		std::optional<task_type_entry> find_type(task_db& db, long long id)
		{
			for(auto& t: db.list_types())
			{
				if(t.id == id)
				{
					return t;
				}
			}
			return std::nullopt;
		}

		// To the settings, after a page's write. A redirect without
		// JavaScript, so the address bar names the page shown.
		void go_to_settings()
		{
			auto* const app = Wt::WApplication::instance();
			if(app->environment().ajax())
			{
				app->setInternalPath(std::string{settings_path}, true);
				return;
			}
			// Absolute: bookmarkUrl is relative to this page.
			app->redirect(app->makeAbsoluteUrl(app->bookmarkUrl(std::string{settings_path})));
		}

		Wt::WAnchor* add_back_link(Wt::WContainerWidget* parent, const std::string& id)
		{
			auto* const back = parent->addNew<Wt::WAnchor>(ui::page_link(std::string{settings_path}));
			ui::set_plain_text(back, "Back to settings");
			back->setId(id);
			back->setStyleClass("settings-back");
			return back;
		}

		// Delete type's question, popup and page alike: the sentence, then
		// Cancel first and "Delete type" second, so the destructive button is
		// never the first or the heaviest thing here. The answers are the
		// caller's.
		ui::confirmation delete_question(const task_type_entry& type, const type_usage& usage)
		{
			return ui::confirmation{
			  .question     = "Delete this type?",
			  .explanation  = delete_type_sentence(type.name, usage),
			  .safe_label   = "Cancel",
			  .action_label = "Delete type",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = "type-delete",
			  .must_type    = std::nullopt,
			  .on_confirm   = {},
			  .on_cancel    = {},
			  .details      = {},
			};
		}
	} // namespace

	// ── Words ──────────────────────────────────────────────────────────────

	std::string setting_label(std::string_view key)
	{
		if(key == max_attachment_field)
		{
			return std::string{max_attachment_label};
		}
		const auto found = std::ranges::find(toggle_specs, key, &toggle_spec::field_name);
		return found == toggle_specs.end() ? std::string{key} : std::string{found->log_label};
	}

	std::string setting_value_label(std::string_view stored)
	{
		if(stored == "1")
		{
			return "Allowed";
		}
		if(stored == "0")
		{
			return "Not allowed";
		}
		return std::string{stored};
	}

	std::string setting_value_label(std::string_view key, std::string_view stored)
	{
		// A number of MB, not a permission: "1" is one MB, never "Allowed".
		return key == max_attachment_field ? std::string{stored} : setting_value_label(stored);
	}

	std::string setting_change_text(const task_db::settings_event_entry& event)
	{
		return setting_label(event.field_name) + ": " + setting_value_label(event.field_name, event.old_value) +
		       " → " + setting_value_label(event.field_name, event.new_value);
	}

	std::map<long long, type_usage> type_usage_counts(task_db& db)
	{
		std::map<long long, type_usage> out;
		for(const auto& task: db.list_tasks(/*include_archived=*/true))
		{
			if(task.type_id == 0)
			{
				continue;
			}
			auto& usage = out[task.type_id];
			++usage.total;
			if(task.is_archived)
			{
				++usage.archived;
			}
		}
		return out;
	}

	std::string type_usage_text(const type_usage& usage)
	{
		auto out = std::to_string(usage.total) + (usage.total == 1 ? " task" : " tasks");
		if(usage.archived > 0)
		{
			out += ", " + std::to_string(usage.archived) + " archived";
		}
		return out;
	}

	std::string delete_type_sentence(const std::string& name, const type_usage& usage)
	{
		const auto quoted = "“" + name + "”";
		if(usage.total == 0)
		{
			return "No task uses " + quoted + ". Deleting it removes it from the list of types.";
		}
		return quoted + " is used by " + type_usage_text(usage) + ". Deleting it leaves " +
		       (usage.total == 1 ? "that task" : "those tasks") + " with no type; nothing else about " +
		       (usage.total == 1 ? "it" : "them") + " changes.";
	}

	std::string type_error_text(task_type_error error)
	{
		switch(error)
		{
		case task_type_error::invalid_name:
			return "Enter a name.";
		case task_type_error::duplicate_name:
			return "A type with this name already exists.";
		case task_type_error::invalid_color:
			return "Enter a color as #rgb or #rrggbb.";
		case task_type_error::not_found:
			return std::string{type_gone};
		case task_type_error::none:
			break;
		}
		return "This type could not be saved.";
	}

	std::expected<long long, task_type_error> save_type(task_db& db, std::optional<long long> id,
	                                                    const std::string& name, const std::string& color)
	{
		const auto clean_name  = text::trim_copy(name);
		const auto clean_color = text::trim_copy(color);
		if(!id.has_value())
		{
			return db.create_type(clean_name, clean_color);
		}
		const auto updated = db.update_type(*id, clean_name, clean_color);
		if(!updated)
		{
			return std::unexpected{updated.error()};
		}
		return *id;
	}

	// ── type_form ──────────────────────────────────────────────────────────

	type_form::type_form(const std::string& name, const std::string& color, bool is_new, type_form_mode mode,
	                     std::function<void()> on_save):
	  m_on_save{std::move(on_save)},
	  m_initial_hex{color},
	  m_initial_picker{picker_value(color)},
	  m_preview_color{chip_color(color)}
	{
		setStyleClass("type-form");
		// form_dirty.js: the Save button below follows what is typed here.
		ui::track_dirty(this, "type-form");

		m_name = add_form_field(this, "type-form-name", "Name", std::make_unique<Wt::WLineEdit>(), true);
		m_name.control->setValueText(Wt::WString::fromUTF8(name));
		m_name.control->setAttributeValue("autocomplete", "off");

		auto* const colors = add_div(this, "type-form-colors");
		auto        picker = std::make_unique<Wt::WLineEdit>();
		picker->setAttributeValue("type", "color");
		m_picker = add_form_field(colors, "type-form-color", "Color", std::move(picker), false);
		m_picker.control->setValueText(Wt::WString::fromUTF8(m_initial_picker));

		m_hex = add_form_field(colors, "type-form-hex", "Hex code", std::make_unique<Wt::WLineEdit>(), false);
		m_hex.control->setValueText(Wt::WString::fromUTF8(color));
		m_hex.control->setAttributeValue("autocomplete", "off");
		m_hex.control->setAttributeValue("spellcheck", "false");
		// In the hex field's own group, under its error line.
		ui::add_block(dynamic_cast<Wt::WContainerWidget*>(m_hex.control->parent()), "Like #5b7fd6.", "field-help")
		  ->setId("type-form-hex-help");
		m_hex.control->setAttributeValue("aria-describedby", "type-form-hex-help type-form-hex-error");

		auto* const preview = add_div(this, "type-form-preview");
		ui::add_text(preview, "Preview", "type-form-preview-label");
		m_preview = add_chip(preview, name.empty() ? "New type" : name, color);

		// With JavaScript the two color controls follow each other and the
		// chip follows both, as they change; a server round trip, never a
		// JSlot (CLAUDE.md). Without, both are posted and color() decides.
		if(auto* const edit = dynamic_cast<Wt::WLineEdit*>(m_name.control))
		{
			edit->textInput().connect(this, &type_form::name_typed);
		}
		if(auto* const edit = dynamic_cast<Wt::WLineEdit*>(m_picker.control))
		{
			edit->textInput().connect(this, &type_form::picker_moved);
			edit->changed().connect(this, &type_form::picker_moved);
		}
		if(auto* const edit = dynamic_cast<Wt::WLineEdit*>(m_hex.control))
		{
			edit->textInput().connect(this, &type_form::hex_typed);
		}

		auto* const actions = add_div(this, "type-form-actions");
		auto* const save    = ui::add_button(actions, is_new ? "Add type" : "Save type", ui::button_kind::primary, "type-form-save");
		// Without JavaScript the page is one form: the browser's own
		// required-field check would stop the press before the server could
		// say what is missing in the site's words.
		save->setAttributeValue("formnovalidate", "formnovalidate");
		// Nothing typed, nothing to save. A successful save closes the popup
		// (or leaves the page), so this form is never shown saved.
		ui::follow_dirty(save, "type-form", is_new ? "Add type" : "Save type",
		                 mode == type_form_mode::popup ? "type-dialog-summary" : "type-page-summary");
		save->clicked().connect([this] {
			if(m_on_save)
			{
				m_on_save();
			}
		});

		if(mode == type_form_mode::popup)
		{
			// A close request, as the dialog's own Close is: it asks first
			// when something has been typed (dialog.js).
			auto* const cancel = ui::add_button(actions, "Cancel", ui::button_kind::secondary, "type-form-cancel");
			cancel->setAttributeValue("type", "button");
			cancel->setAttributeValue("data-dialog-action", "request-close");
		}
		else
		{
			add_back_link(actions, "type-form-back");
		}
	}

	std::string type_form::name() const { return m_name.control->valueText().toUTF8(); }

	std::string type_form::color() const
	{
		const auto hex    = text::trim_copy(m_hex.control->valueText().toUTF8());
		const auto picker = text::trim_copy(m_picker.control->valueText().toUTF8());
		// The one the visitor changed. With JavaScript they never disagree;
		// without, the picker changed alone is the only way it differs from
		// the hex text, and typed text wins over both.
		if(hex != m_initial_hex)
		{
			return hex;
		}
		if(picker != m_initial_picker)
		{
			return picker;
		}
		return hex;
	}

	Wt::WWidget* type_form::first_control() const { return m_name.control; }

	void type_form::clear_errors()
	{
		clear_field_error(m_name);
		clear_field_error(m_picker);
		clear_field_error(m_hex);
	}

	void type_form::show_error(task_type_error error)
	{
		if(error == task_type_error::invalid_color)
		{
			set_field_error(m_hex, type_error_text(error));
		}
		else if(error == task_type_error::invalid_name || error == task_type_error::duplicate_name)
		{
			set_field_error(m_name, type_error_text(error));
		}
	}

	void type_form::update_preview(const std::string& color)
	{
		m_preview_color = color;
		m_preview->setAttributeValue("style", "--card-type-color: " + chip_color(color));
	}

	void type_form::name_typed()
	{
		const auto typed = text::trim_copy(name());
		ui::set_plain_text(m_preview, typed.empty() ? "New type" : typed);
	}

	void type_form::picker_moved()
	{
		const auto picked = text::trim_copy(m_picker.control->valueText().toUTF8());
		if(!is_valid_type_color(picked))
		{
			return;
		}
		m_hex.control->setValueText(Wt::WString::fromUTF8(picked));
		update_preview(picked);
	}

	void type_form::hex_typed()
	{
		const auto typed = text::trim_copy(m_hex.control->valueText().toUTF8());
		if(!is_valid_type_color(typed))
		{
			return; // the preview stays at the last color that was one
		}
		m_picker.control->setValueText(Wt::WString::fromUTF8(picker_value(typed)));
		update_preview(typed);
	}

	void type_form::set_name_for_test(const std::string& name)
	{
		m_name.control->setValueText(Wt::WString::fromUTF8(name));
		name_typed();
	}

	void type_form::type_hex_for_test(const std::string& hex)
	{
		m_hex.control->setValueText(Wt::WString::fromUTF8(hex));
		if(Wt::WApplication::instance()->environment().ajax())
		{
			hex_typed();
		}
	}

	void type_form::pick_color_for_test(const std::string& hex)
	{
		m_picker.control->setValueText(Wt::WString::fromUTF8(hex));
		if(Wt::WApplication::instance()->environment().ajax())
		{
			picker_moved();
		}
	}

	std::string type_form::preview_name_for_test() const { return m_preview->text().toUTF8(); }
	std::string type_form::hex_for_test() const { return m_hex.control->valueText().toUTF8(); }
	std::string type_form::picker_for_test() const { return m_picker.control->valueText().toUTF8(); }
	std::string type_form::name_error_for_test() const { return m_name.error->text().toUTF8(); }
	std::string type_form::color_error_for_test() const { return m_hex.error->text().toUTF8(); }

	// ── settings_view ──────────────────────────────────────────────────────

	settings_view::settings_view(task_db& db, ui::actor_check check, long long actor_id,
	                             actor_lookup resolve_actor, display::date_format formats,
	                             const std::chrono::time_zone* zone):
	  m_db{db},
	  m_check{std::move(check)},
	  m_actor_id{actor_id},
	  m_resolve_actor{std::move(resolve_actor)},
	  m_formats{formats},
	  m_zone{zone}
	{
		setStyleClass("tasks-settings");

		m_status.attach(this, "tasks-settings-summary");

		build_permissions(m_db.settings());
		build_attachments();
		build_types();

		m_log = addNew<Wt::WContainerWidget>();
		m_log->setStyleClass("tasks-settings-log-host");
		rebuild_log();

		// The screen's one popup, built once with it: a <dialog> is not a tag
		// Wt can create in an Ajax update. Refilled for Add, Edit and Delete.
		m_dialog = addNew<ui::modal_dialog>("type-dialog", "Add a type");
		m_confirm = addNew<ui::confirm_popup>("type-confirm");
	}

	void settings_view::build_permissions(const settings_entry& current)
	{
		m_shown = current;
		const auto perms = add_card(this, std::string{permissions_form_id}, "What members may do");
		// The card is the form form_dirty.js tracks: ticking a box enables
		// Save permissions.
		ui::track_dirty(perms.section, std::string{permissions_form_id});
		ui::add_paragraph(perms.head, "Coaches and admins can always do all of these.")
		  ->setStyleClass("settings-card-note");

		auto* const list = add_div(perms.body, "tasks-settings-toggles");
		for(const auto& spec: toggle_specs)
		{
			const auto  id  = std::string{"tasks-settings-"} + std::string{spec.field_name};
			auto* const row = add_div(list, "tasks-settings-toggle");

			auto checkbox = std::make_unique<ui::form_checkbox>();
			checkbox->setId(id);
			// The test seam finds it by object name; the DOM id has its own
			// hyphen rules, so the two need not match.
			checkbox->setObjectName(std::string{spec.field_name});
			checkbox->setChecked(current.*(spec.member));
			checkbox->setAttributeValue("aria-describedby", id + "-help");
			auto* const box = row->addWidget(std::move(checkbox));

			auto* const words = add_div(row, "tasks-settings-toggle-words");
			auto* const label = words->addNew<Wt::WLabel>();
			ui::set_plain_text(label, std::string{spec.label});
			label->setBuddy(box);
			label->setStyleClass("tasks-settings-toggle-label");
			ui::add_block(words, spec.help, "tasks-settings-toggle-help")->setId(id + "-help");
		}

		auto* const foot = add_div(perms.section, "settings-card-foot");
		m_save           = ui::add_button(foot, "Save permissions", ui::button_kind::primary, "tasks-settings-save");
		// Focus on it when a save disables it goes to the card's heading:
		// the summary is hidden after a success.
		ui::follow_dirty(m_save, std::string{permissions_form_id}, "Save permissions",
		                 std::string{permissions_form_id} + "-heading");
		m_save->clicked().connect(this, &settings_view::save);
	}

	void settings_view::build_attachments()
	{
		const auto ceiling = attachment_ceiling_mb();
		const auto id      = std::string{attachments_form_id};
		const auto card    = add_card(this, id, "Attachments");
		ui::track_dirty(card.section, id);
		ui::add_paragraph(card.head, "Images (" + media::kind_list(media::image_file_kinds, " or ") + ") may be up to " +
		                               media::request_limit_text(media::stated_upload_limit_bytes()) +
		                               " and are resized and stored at no more than " +
		                               std::to_string(image_stored_mb) + " MB. This limit is for every other file.")
		  ->setStyleClass("settings-card-note");

		auto edit = std::make_unique<Wt::WLineEdit>();
		edit->setAttributeValue("type", "number");
		edit->setAttributeValue("inputmode", "numeric");
		edit->setAttributeValue("min", "1");
		edit->setAttributeValue("max", std::to_string(ceiling));
		edit->setAttributeValue("step", "1");
		m_limit = add_form_field(card.body, "tasks-settings-max-attachment", std::string{max_attachment_label},
		                         std::move(edit), true);
		m_shown_limit = m_shown.max_attachment_mb;
		m_limit.control->setValueText(Wt::WString::fromUTF8(std::to_string(m_shown_limit)));
		// The server's ceiling, beside the field: why the number stops there.
		ui::add_block(dynamic_cast<Wt::WContainerWidget*>(m_limit.control->parent()),
		              "From 1 to " + std::to_string(ceiling) + " MB, this server's limit.", "field-help")
		  ->setId("tasks-settings-max-attachment-help");
		m_limit.control->setAttributeValue("aria-describedby",
		                                   "tasks-settings-max-attachment-help tasks-settings-max-attachment-error");

		auto* const foot = add_div(card.section, "settings-card-foot");
		m_limit_save     = ui::add_button(foot, "Save limit", ui::button_kind::primary, "tasks-settings-attachments-save");
		// The server says what is wrong in the site's words, not the
		// browser's own range check.
		m_limit_save->setAttributeValue("formnovalidate", "formnovalidate");
		ui::follow_dirty(m_limit_save, id, "Save limit", id + "-heading");
		m_limit_save->clicked().connect(this, &settings_view::save_attachment_limit);
	}

	void settings_view::save_attachment_limit()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_status.clear();
		clear_field_error(m_limit);

		if(!may_manage_board(m_db, *held))
		{
			m_status.report("You are no longer permitted to change task settings.");
			return;
		}

		// The ceiling as it is now, not as the screen was drawn.
		const auto ceiling = attachment_ceiling_mb();
		const auto value   = parse_limit(m_limit.control->valueText().toUTF8(), ceiling);
		if(!value)
		{
			set_field_error(m_limit, limit_refusal(ceiling));
			m_status.report("The attachment limit was not saved. Check the field marked below.");
			return;
		}

		// Only this field: the permission boxes are sent equal to `seen`, so
		// they are written as stored, whatever this screen's boxes show.
		settings_entry seen    = m_shown;
		seen.max_attachment_mb = m_shown_limit;
		settings_entry next    = seen;
		next.max_attachment_mb = *value;
		const auto result      = m_db.update_settings(next, m_actor_id, seen);
		if(!result)
		{
			m_status.report("The attachment limit could not be saved.");
			return;
		}

		// This card's baseline alone: the boxes still show what m_shown holds.
		m_shown_limit = m_db.settings().max_attachment_mb;
		m_limit.control->setValueText(Wt::WString::fromUTF8(std::to_string(m_shown_limit)));
		rebuild_log();
		ui::mark_saved(m_limit_save, std::string{attachments_form_id});
		m_status.announce(*result == 0 ? "Nothing changed." : "Attachment limit saved.");
	}

	std::string settings_view::attachment_limit_for_test() const { return m_limit.control->valueText().toUTF8(); }

	std::string settings_view::attachment_limit_error_for_test() const { return m_limit.error->text().toUTF8(); }

	void settings_view::set_attachment_limit_for_test(const std::string& typed)
	{
		m_limit.control->setValueText(Wt::WString::fromUTF8(typed));
	}

	void settings_view::build_types()
	{
		const auto types = add_card(this, "tasks-settings-types", "Task types");

		// With JavaScript a button that opens the popup; without, a link to
		// the same form as a page. Never both, never a dead button.
		types.head
		  ->addNew<ui::scripted_slot>(
		    [this](Wt::WContainerWidget* slot) {
			    auto* const add = ui::add_button(slot, "+ Add a type", ui::button_kind::secondary, "tasks-settings-add-type");
			    add->clicked().connect([this] { open_type_form(std::nullopt); });
			    m_add_button = add;
		    },
		    [](Wt::WContainerWidget* slot) {
			    auto* const add = slot->addNew<Wt::WAnchor>(ui::page_link(new_type_path()));
			    ui::set_plain_text(add, "+ Add a type");
			    add->setId("tasks-settings-add-type");
			    ui::style_as_button(add, ui::button_kind::secondary);
		    })
		  ->setStyleClass("tasks-settings-add-slot");

		m_type_rows = add_div(types.body, "tasks-settings-table-wrap");
		rebuild_type_rows();
	}

	void settings_view::rebuild_type_rows()
	{
		m_type_rows->clear();
		m_edit_buttons.clear();
		m_delete_buttons.clear();

		const auto types = m_db.list_types();
		if(types.empty())
		{
			ui::add_paragraph(m_type_rows, "No types yet. Tasks can still be made without one.");
			return;
		}
		const auto counts = type_usage_counts(m_db);

		Wt::WContainerWidget* header = nullptr;
		auto* const body = ui::add_table(m_type_rows, "Task types", &header, "tasks-settings-table");
		ui::add_header_cell(header, "Type");
		ui::add_header_cell(header, "Tasks using it");
		ui::add_header_cell(header, "Actions")->setStyleClass("visually-hidden");

		for(const auto& type: types)
		{
			auto* const row = ui::add_row(body);
			row->setId("tasks-settings-type-" + std::to_string(type.id));

			auto* const chip_cell = row->addNew<Wt::WContainerWidget>();
			chip_cell->setHtmlTagName("td");
			add_chip(chip_cell, type.name, type.color);

			const auto found = counts.find(type.id);
			ui::add_cell(row, type_usage_text(found == counts.end() ? type_usage{} : found->second),
			             "tasks-settings-usage");

			auto* const actions = row->addNew<Wt::WContainerWidget>();
			actions->setHtmlTagName("td");
			actions->setStyleClass("tasks-settings-type-actions");

			const auto id     = type.id;
			const auto edit_id = "tasks-settings-edit-" + std::to_string(id);
			const auto del_id  = "tasks-settings-delete-" + std::to_string(id);
			// The accessible names say WHICH type: a column of identical
			// "Edit" buttons is useless to anyone moving by control. Each
			// starts with the visible words exactly (WCAG 2.5.3), so a
			// person saying "Delete…" to speech input reaches it.
			const auto edit_name = Wt::WString::fromUTF8("Edit " + type.name);
			const auto del_name  = Wt::WString::fromUTF8("Delete… " + type.name);

			actions->addNew<ui::scripted_slot>(
			         [this, id, edit_id, edit_name](Wt::WContainerWidget* slot) {
				         auto* const edit = ui::add_button(slot, "Edit", ui::button_kind::secondary, edit_id, ui::button_size::small);
				         edit->addStyleClass("tasks-settings-edit");
				         edit->setAttributeValue("aria-label", edit_name);
				         edit->clicked().connect([this, id] { open_type_form(id); });
				         m_edit_buttons[id] = edit;
			         },
			         [id, edit_id, edit_name](Wt::WContainerWidget* slot) {
				         auto* const edit = slot->addNew<Wt::WAnchor>(ui::page_link(edit_type_path(id)));
				         ui::set_plain_text(edit, "Edit");
				         edit->setId(edit_id);
				         ui::style_as_button(edit, ui::button_kind::secondary, ui::button_size::small);
				         edit->addStyleClass("tasks-settings-edit");
				         edit->setAttributeValue("aria-label", edit_name);
			         })
			  ->setStyleClass("tasks-settings-action-slot");

			actions->addNew<ui::scripted_slot>(
			         [this, id, del_id, del_name](Wt::WContainerWidget* slot) {
				         auto* const remove = ui::add_family_button(slot, "Delete…", ui::button_family::text_danger, del_id);
				         remove->setAttributeValue("aria-label", del_name);
				         remove->clicked().connect([this, id] { open_delete(id); });
				         m_delete_buttons[id] = remove;
			         },
			         [id, del_id, del_name](Wt::WContainerWidget* slot) {
				         auto* const remove = slot->addNew<Wt::WAnchor>(ui::page_link(delete_type_path(id)));
				         ui::set_plain_text(remove, "Delete…");
				         remove->setId(del_id);
				         ui::style_as_family(remove, ui::button_family::text_danger);
				         remove->setAttributeValue("aria-label", del_name);
			         })
			  ->setStyleClass("tasks-settings-action-slot");
		}
	}

	void settings_view::rebuild_log()
	{
		m_log->clear();

		const auto events = m_db.settings_events(); // oldest first
		// A template-built <details> (ui::add_disclosure): this is rebuilt
		// after every save, in an Ajax update, where Wt cannot create one.
		auto* const body = ui::add_disclosure(m_log, "tasks-settings-log", "tasks-settings-log",
		                                      "Change log (" + std::to_string(events.size()) + ")", false);
		if(events.empty())
		{
			ui::add_paragraph(body, "No changes yet.");
			return;
		}

		auto* const rows = ui::add_table(body, "Changes to these settings, newest first", {"When", "Who", "Change"},
		                                 "tasks-settings-log-table");
		const auto this_year = current_year(m_zone);
		// Newest first: a change log is opened to ask what happened lately.
		for(auto it = events.rbegin(); it != events.rend(); ++it)
		{
			auto* const row = ui::add_row(rows);
			ui::add_cell(row, activity_time(it->occurred_at, m_formats, m_zone, this_year));
			ui::add_cell(row, actor_display_name(it->actor_id));
			auto* const change = row->addNew<Wt::WContainerWidget>();
			change->setHtmlTagName("td");
			ui::add_text(change, setting_label(it->field_name) + ": ");
			auto* const values = change->addNew<Wt::WText>();
			values->setHtmlTagName("strong");
			ui::set_plain_text(values, setting_value_label(it->field_name, it->old_value) + " → " +
			                             setting_value_label(it->field_name, it->new_value));
		}
	}

	std::string settings_view::actor_display_name(long long actor_id) const
	{
		// Never a stored name: settings events keep the actor's id only, and
		// an id that no longer resolves reads as every other screen says it.
		return auth::display_name_or_removed(m_resolve_actor ? m_resolve_actor(actor_id) : std::nullopt);
	}

	bool settings_view::toggle_checked(const std::string& field_name)
	{
		auto* const box = dynamic_cast<Wt::WCheckBox*>(find(field_name));
		return box != nullptr && box->isChecked();
	}

	void settings_view::set_toggle_for_test(const std::string& field_name, bool value)
	{
		if(auto* const box = dynamic_cast<Wt::WCheckBox*>(find(field_name)))
		{
			box->setChecked(value);
		}
	}

	void settings_view::save_for_test() { save(); }

	bool settings_view::dialog_open_for_test() const { return m_dialog != nullptr && m_dialog->is_open(); }

	std::string settings_view::dialog_text_for_test() const
	{
		std::string out;
		collect_text(m_dialog->content(), out);
		return out;
	}

	std::string settings_view::live_message_for_test() const { return m_status.live()->text().toUTF8(); }

	std::string settings_view::summary_for_test() const { return m_status.summary()->text().toUTF8(); }

	void settings_view::add_type_for_test(const std::string& name, const std::string& color)
	{
		open_type_form(std::nullopt);
		if(m_type_form != nullptr)
		{
			m_type_form->set_name_for_test(name);
			m_type_form->type_hex_for_test(color);
			perform_save_type();
		}
	}

	void settings_view::save()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_status.clear();

		// Re-derived at the press, from what the re-check read and the
		// database's CURRENT settings: a screen drawn before a coach lost
		// manage_tasks must not save.
		if(!may_manage_board(m_db, *held))
		{
			m_status.report("You are no longer permitted to change task settings.");
			return;
		}

		// From what this screen showed, so the attachment limit (not a box)
		// compares equal to `seen` and is written as stored.
		settings_entry next = m_shown;
		for(const auto& spec: toggle_specs)
		{
			const auto* const box = dynamic_cast<Wt::WCheckBox*>(find(std::string{spec.field_name}));
			next.*(spec.member)   = box != nullptr && box->isChecked();
		}

		const auto result = m_db.update_settings(next, m_actor_id, m_shown);
		if(!result)
		{
			m_status.report("The permissions could not be saved.");
			return;
		}

		// What is stored now, another manager's changes included, becomes
		// what the boxes show and the next save's baseline: the boxes only.
		// The limit field still shows m_shown_limit, so that stays its baseline.
		const auto stored = m_db.settings();
		for(const auto& spec: toggle_specs)
		{
			m_shown.*(spec.member) = stored.*(spec.member);
			if(auto* const box = dynamic_cast<Wt::WCheckBox*>(find(std::string{spec.field_name})))
			{
				box->setChecked(m_shown.*(spec.member));
			}
		}

		rebuild_log();
		ui::mark_saved(m_save, std::string{permissions_form_id});
		// No setFocus: form_dirty.js disables Save permissions on the clean form
		// and sends focus to the card's heading, and on a success there is
		// nothing for a screen-reader user to be sent to read.
		m_status.announce(*result == 0 ? "Nothing changed." : "Permissions saved.");
	}

	void settings_view::open_type_form(std::optional<long long> id)
	{
		// Reads the type from the server, so the sign-in first: nothing
		// after a sign-out (ui::actor_check's call-site rule).
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_status.clear();
		std::string name;
		std::string color{new_type_color};
		if(id.has_value())
		{
			const auto type = find_type(m_db, *id);
			if(!type.has_value())
			{
				rebuild_type_rows();
				m_status.report(type_gone);
				return;
			}
			name  = type->name;
			color = type->color;
		}

		m_editing           = id;
		m_deleting          = 0;
		auto* const content = m_dialog->content();
		content->clear();
		m_type_form = nullptr;
		// One new div, so everything below it is written as HTML.
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		m_dialog_status.attach(holder, "type-dialog-summary", false);
		m_type_form = holder->addNew<type_form>(name, color, !id.has_value(), type_form_mode::popup,
		                                        [this] { perform_save_type(); });
		m_dialog->set_title(id.has_value() ? "Edit type" : "Add a type");
		m_dialog->open();
		if(auto* const first = dynamic_cast<Wt::WFormWidget*>(m_type_form->first_control()))
		{
			first->setFocus();
		}
	}

	void settings_view::perform_save_type()
	{
		if(m_type_form == nullptr)
		{
			return;
		}
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_dialog_status.clear();
		m_type_form->clear_errors();

		if(!may_manage_board(m_db, *held))
		{
			m_dialog_status.report(not_permitted);
			return;
		}

		const auto result = save_type(m_db, m_editing, m_type_form->name(), m_type_form->color());
		if(!result)
		{
			if(result.error() == task_type_error::not_found)
			{
				m_dialog_status.report(type_gone);
				rebuild_type_rows();
				return;
			}
			m_type_form->show_error(result.error());
			m_dialog_status.report(check_the_fields);
			return;
		}

		const bool added = !m_editing.has_value();
		rebuild_type_rows();
		// The row the Edit sat in was redrawn: focus goes to its
		// replacement, never to a removed element.
		const auto found = m_edit_buttons.find(*result);
		close_dialog_to(added || found == m_edit_buttons.end() ? m_add_button : found->second);
		m_type_form = nullptr;
		m_status.announce(added ? "Type added." : "Type saved.");
	}

	void settings_view::open_delete(long long id)
	{
		// Counts the type's uses on the server, so the sign-in first:
		// nothing after a sign-out (ui::actor_check's call-site rule).
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_status.clear();
		const auto type = find_type(m_db, id);
		if(!type.has_value())
		{
			rebuild_type_rows();
			m_status.report(type_gone);
			return;
		}
		const auto counts = type_usage_counts(m_db);
		const auto found  = counts.find(id);

		m_deleting       = id;
		auto question    = delete_question(*type, found == counts.end() ? type_usage{} : found->second);
		question.on_confirm = [this](const std::string&) { perform_delete(); };
		question.on_cancel  = [this] { m_deleting = 0; };
		const auto opener   = m_delete_buttons.find(id);
		const Wt::WWidget& from = opener != m_delete_buttons.end() && opener->second != nullptr
		                            ? *opener->second
		                            : (m_add_button != nullptr ? *m_add_button : static_cast<const Wt::WWidget&>(*this));
		m_confirm->ask(std::move(question), from);
	}

	void settings_view::perform_delete()
	{
		if(m_deleting == 0)
		{
			return;
		}
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		const auto id = std::exchange(m_deleting, 0);

		// A refusal is said on the page, where the question's close sends
		// focus.
		if(!may_manage_board(m_db, *held))
		{
			m_status.report(not_permitted);
			m_confirm->return_focus_to(*m_status.summary());
			return;
		}

		if(!m_db.delete_type(id))
		{
			rebuild_type_rows();
			m_status.report("This type could not be deleted. It may have been deleted already.");
			m_confirm->return_focus_to(*m_status.summary());
			return;
		}

		// The row and its Delete… are gone.
		rebuild_type_rows();
		if(m_add_button != nullptr)
		{
			m_confirm->return_focus_to(*m_add_button);
		}
		m_status.announce("Type deleted.");
	}

	void settings_view::confirm_delete_for_test()
	{
		if(auto* const action = dynamic_cast<Wt::WPushButton*>(m_confirm->findById("type-delete-action"));
		   action != nullptr && m_confirm->is_open())
		{
			action->clicked().emit(Wt::WMouseEvent{});
		}
	}

	void settings_view::close_dialog_to(Wt::WWidget* target)
	{
		if(target != nullptr)
		{
			m_dialog->return_focus_to(*target);
		}
		m_dialog->close();
	}

	// ── The pages ──────────────────────────────────────────────────────────

	type_page::type_page(task_db& db, ui::actor_check check, std::optional<long long> id):
	  m_db{db},
	  m_check{std::move(check)},
	  m_id{id}
	{
		setStyleClass("type-page");
		m_status.attach(this, "type-page-summary");

		std::string name;
		std::string color{new_type_color};
		if(m_id.has_value())
		{
			const auto type = find_type(m_db, *m_id);
			if(!type.has_value())
			{
				ui::add_paragraph(this, std::string{type_gone});
				add_back_link(this, "type-form-back");
				return;
			}
			name  = type->name;
			color = type->color;
		}
		m_form = addNew<type_form>(name, color, !m_id.has_value(), type_form_mode::page, [this] { save(); });
	}

	std::string type_page::summary_for_test() const { return m_status.summary()->text().toUTF8(); }

	void type_page::save()
	{
		if(m_form == nullptr)
		{
			return;
		}
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_status.clear();
		m_form->clear_errors();

		if(!may_manage_board(m_db, *held))
		{
			m_status.report(not_permitted);
			return;
		}

		const auto result = save_type(m_db, m_id, m_form->name(), m_form->color());
		if(!result)
		{
			if(result.error() == task_type_error::not_found)
			{
				m_status.report(type_gone);
				return;
			}
			m_form->show_error(result.error());
			m_status.report(check_the_fields);
			return;
		}
		go_to_settings();
	}

	delete_type_page::delete_type_page(task_db& db, ui::actor_check check, long long id):
	  m_db{db},
	  m_check{std::move(check)},
	  m_id{id}
	{
		setStyleClass("type-page");
		m_status.attach(this, "type-page-summary");

		const auto type = find_type(m_db, m_id);
		if(!type.has_value())
		{
			ui::add_paragraph(this, std::string{type_gone});
			add_back_link(this, "type-delete-back");
			return;
		}
		const auto counts = type_usage_counts(m_db);
		const auto found  = counts.find(m_id);
		// The popup's question in place, with its ids: Cancel goes back to
		// the settings.
		auto question       = delete_question(*type, found == counts.end() ? type_usage{} : found->second);
		question.on_confirm = [this](const std::string&) { confirm(); };
		question.on_cancel  = [] { go_to_settings(); };
		ui::add_inline_confirmation(this, std::move(question));
	}

	std::string delete_type_page::summary_for_test() const { return m_status.summary()->text().toUTF8(); }

	void delete_type_page::confirm()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_status.clear();
		if(!may_manage_board(m_db, *held))
		{
			m_status.report(not_permitted);
			return;
		}
		if(!m_db.delete_type(m_id))
		{
			m_status.report("This type could not be deleted. It may have been deleted already.");
			return;
		}
		go_to_settings();
	}
} // namespace tasks
