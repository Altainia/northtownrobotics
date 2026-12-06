#pragma once

#include <Wt/WCheckBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <chrono>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "auth/capability.hpp"
#include "auth/display_name.hpp"
#include "display/date_format.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"

namespace Wt
{
	class WLineEdit;
}

namespace ui
{
	class confirm_popup;
	class modal_dialog;
}

// /tasks/settings (layout overhaul, goal 4), gated on manage_settings:
//
// - the card "What members may do": the five toggles, each with a line saying
//   what it allows, and "Save permissions" in the card's footer;
// - the card "Task types": a table of the types (chip, how many tasks use it,
//   Edit, Delete…), "+ Add a type" in its header. Add and Edit open the
//   screen's popup holding `type_form`; Delete… asks in the screen's
//   confirm_popup, which says how many tasks use the type. Without JavaScript
//   each is a page of its own (tasks_routes.hpp's type_route):
//   /tasks/settings/types/new, /tasks/settings/types/<id> and
//   /tasks/settings/types/<id>/delete;
// - "Change log (N)", a closed disclosure holding a captioned table: when (the
//   reader's date format, the team's zone), who (a name, never a stored one),
//   and the change in words.
//
// Every write re-derives manage_settings at the press, never the render.
namespace tasks
{
	// ── Words ──────────────────────────────────────────────────────────────

	// "Members may remove themselves from a task", for a settings_event's
	// field_name; a key this does not know is given back as stored.
	std::string setting_label(std::string_view key);

	// "Allowed" / "Not allowed" for a stored "1" / "0"; anything else as stored.
	std::string setting_value_label(std::string_view stored);
	// The same, for the setting `key`: the attachment limit's stored number
	// is itself ("1" MB, never "Allowed").
	std::string setting_value_label(std::string_view key, std::string_view stored);

	// "Members may remove themselves from a task: Allowed → Not allowed".
	std::string setting_change_text(const task_db::settings_event_entry& event);

	// How many tasks carry a type, archived ones among them.
	struct type_usage
	{
		int total{0};
		int archived{0};
	};

	// By type id, from every task, archived ones included; a type no task
	// uses is absent.
	std::map<long long, type_usage> type_usage_counts(task_db& db);

	// "0 tasks", "1 task", "4 tasks", "4 tasks, 2 archived".
	std::string type_usage_text(const type_usage& usage);

	// The sentence the Delete confirmation is: what deleting does, naming the
	// type and how many tasks use it.
	std::string delete_type_sentence(const std::string& name, const type_usage& usage);

	// What a person reads for a refused create_type/update_type.
	std::string type_error_text(task_type_error error);

	// ── The Add / Edit body ────────────────────────────────────────────────

	enum class type_form_mode
	{
		popup,
		page,
	};

	// Name and Color (<input type="color"> plus the hex code as text), a chip
	// previewing the result, and the save button ("Add type" or "Save type").
	// In the popup the way back is Cancel (a close request); on the page it is
	// a link back to the settings.
	//
	// With JavaScript the picker and the hex text follow each other and the
	// chip follows both as they change. Without it both are posted, and the
	// one the visitor changed wins (the hex text, when both were).
	class type_form: public Wt::WContainerWidget
	{
	public:
		type_form(const std::string& name, const std::string& color, bool is_new, type_form_mode mode,
		          std::function<void()> on_save);

		std::string  name() const;
		std::string  color() const;
		Wt::WWidget* first_control() const;

		void clear_errors();
		// Marks the field a refusal is about.
		void show_error(task_type_error error);

		// ── Test seams ──────────────────────────────────────────────────
		void        set_name_for_test(const std::string& name);
		void        type_hex_for_test(const std::string& hex);
		void        pick_color_for_test(const std::string& hex);
		void        save_for_test() { if(m_on_save) m_on_save(); }
		std::string preview_color_for_test() const { return m_preview_color; }
		std::string preview_name_for_test() const;
		std::string hex_for_test() const;
		std::string picker_for_test() const;
		std::string name_error_for_test() const;
		std::string color_error_for_test() const;

	private:
		void update_preview(const std::string& color);
		void hex_typed();
		void picker_moved();
		void name_typed();

		std::function<void()> m_on_save;
		form_field            m_name;
		form_field            m_picker;
		form_field            m_hex;
		Wt::WText*            m_preview{nullptr};
		std::string           m_initial_hex;
		std::string           m_initial_picker;
		std::string           m_preview_color;
	};

	// The write both the popup and the page make: create_type when `id` is
	// empty, update_type otherwise.
	std::expected<long long, task_type_error> save_type(task_db& db, std::optional<long long> id,
	                                                    const std::string& name, const std::string& color);

	// ── The screen ─────────────────────────────────────────────────────────

	class settings_view: public Wt::WContainerWidget
	{
	public:
		using actor_lookup = std::function<std::optional<std::string>(long long)>;

		// `resolve_actor` turns a change-log actor id into a display name
		// (never a stored name: a removed account reads
		// auth::removed_member_name). `formats` and `zone` are the reader's
		// date format and the team's time zone (UTC when null).
		// `check` is the sign-in re-check every press that writes or opens a
		// popup runs first; what it reads decides manage_settings there
		// (ui::actor_check's call-site rule).
		settings_view(task_db& db, ui::actor_check check, long long actor_id,
		              actor_lookup resolve_actor = {}, display::date_format formats = {},
		              const std::chrono::time_zone* zone = nullptr);

		// ── Test seams ────────────────────────────────────────────────────
		// Not const: WWidget::find() is itself non-const.
		bool        toggle_checked(const std::string& field_name);
		void        set_toggle_for_test(const std::string& field_name, bool value);
		void        save_for_test();
		void        open_add_type_for_test() { open_type_form(std::nullopt); }
		void        open_edit_type_for_test(long long id) { open_type_form(id); }
		void        open_delete_type_for_test(long long id) { open_delete(id); }
		// The question's "Delete type", when it is asking.
		void        confirm_delete_for_test();
		type_form*  type_form_for_test() const { return m_type_form; }
		bool        dialog_open_for_test() const;
		std::string dialog_text_for_test() const;
		std::string live_message_for_test() const;
		std::string summary_for_test() const;
		// Opens Add, fills it and saves: the old add form's seam.
		void        add_type_for_test(const std::string& name, const std::string& color);
		// The Attachments card's field, as typed, its error line, and its Save.
		std::string attachment_limit_for_test() const;
		std::string attachment_limit_error_for_test() const;
		void        set_attachment_limit_for_test(const std::string& typed);
		void        save_attachment_limit_for_test() { save_attachment_limit(); }

	private:
		task_db&                      m_db;
		ui::actor_check               m_check;
		long long                     m_actor_id{0};
		actor_lookup                  m_resolve_actor;
		display::date_format          m_formats;
		const std::chrono::time_zone* m_zone{nullptr};

		status_region    m_status;
		Wt::WPushButton* m_save{nullptr};
		// Each card's baseline, as loaded or as that card last saved: what a
		// save compares its controls with, so only this screen's own changes
		// are written (task_db::update_settings' `seen`). Kept apart, and each
		// refreshed only by its own card's save, which redraws only its own
		// controls: a baseline taking in another coach's change that its
		// controls do not show would make the next save write the stale
		// control back as this coach's change.
		//
		// The permission boxes. Its max_attachment_mb is never compared (a
		// permissions save sends it as `seen` sends it).
		settings_entry   m_shown;
		// The limit field.
		int              m_shown_limit{0};
		// The Attachments card: the board's limit for files that are not
		// images, saved by its own button (a field, not a box, so not
		// Save permissions').
		form_field       m_limit;
		Wt::WPushButton* m_limit_save{nullptr};

		Wt::WContainerWidget*           m_type_rows{nullptr};
		Wt::WWidget*                    m_add_button{nullptr};
		std::map<long long, Wt::WWidget*> m_edit_buttons;
		std::map<long long, Wt::WWidget*> m_delete_buttons;

		ui::modal_dialog*        m_dialog{nullptr};
		status_region            m_dialog_status;
		// Delete type's question ("Delete this type?"), its own popup, built
		// with the screen like m_dialog.
		ui::confirm_popup*       m_confirm{nullptr};
		type_form*               m_type_form{nullptr};
		std::optional<long long> m_editing;
		long long                m_deleting{0};

		Wt::WContainerWidget* m_log{nullptr};

		void build_permissions(const settings_entry& current);
		void build_attachments();
		void save_attachment_limit();
		void build_types();
		void rebuild_type_rows();
		void rebuild_log();

		void save();
		void open_type_form(std::optional<long long> id);
		void perform_save_type();
		void open_delete(long long id);
		void perform_delete();
		// After a write that rebuilt the rows: focus goes to `target` when
		// the popup closes, since the control that opened it is gone.
		void close_dialog_to(Wt::WWidget* target);

		std::string actor_display_name(long long actor_id) const;
	};

	// ── The pages, without JavaScript ──────────────────────────────────────

	// /tasks/settings/types/new and /tasks/settings/types/<id>: type_form as a
	// page. The route gives the site's 404 to anyone without manage_settings
	// and for a type that does not exist. A save goes back to the settings.
	class type_page: public Wt::WContainerWidget
	{
	public:
		type_page(task_db& db, ui::actor_check check, std::optional<long long> id);

		type_form*  form_for_test() const { return m_form; }
		std::string summary_for_test() const;

	private:
		void save();

		task_db&                 m_db;
		ui::actor_check          m_check;
		std::optional<long long> m_id;
		status_region            m_status;
		type_form*               m_form{nullptr};
	};

	// /tasks/settings/types/<id>/delete: the confirmation as a page.
	class delete_type_page: public Wt::WContainerWidget
	{
	public:
		delete_type_page(task_db& db, ui::actor_check check, long long id);

		void        confirm_for_test() { confirm(); }
		std::string summary_for_test() const;

	private:
		void confirm();

		task_db&             m_db;
		ui::actor_check      m_check;
		long long            m_id{0};
		status_region        m_status;
	};
} // namespace tasks
