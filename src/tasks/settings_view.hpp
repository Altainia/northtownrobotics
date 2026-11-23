#pragma once

#include <Wt/WCheckBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <array>
#include <functional>
#include <optional>
#include <string>

#include "auth/capability.hpp"
#include "auth/display_name.hpp"
#include "tasks/task_db.hpp"
#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"

namespace tasks
{
	// The /tasks/settings screen, gated on manage_tasks: the five member
	// toggles, task-type CRUD, and the settings change log.
	//
	// Four parameters, not three: the fourth (`resolve_actor`) is how the
	// audit table turns an actor_id into a display name, and it is a
	// callback rather than an auth::user_db&, unlike task_editor's own
	// auth::user_db& (Task 8b added it there, for the assignee picker) —
	// this widget must stay constructible without one, since it has no
	// per-person control of its own to justify carrying a whole user
	// directory. Defaulting it to an empty std::function keeps the
	// three-parameter construction every
	// test in this task uses working unchanged; every id it is ever asked
	// about then resolves to "a removed member," which is also exactly what
	// a real lookup returns for an actor whose account is gone. Never a
	// stored name — auth_event and revision_record both keep ids only, so a
	// removed account leaves a legible history without leaving a person's
	// name in the database, and this screen must not become the exception.
	class settings_view: public Wt::WContainerWidget
	{
	public:
		using actor_lookup = std::function<std::optional<std::string>(long long)>;

		settings_view(task_db& db, auth::capability_set viewer_capabilities, long long actor_id,
		             actor_lookup resolve_actor = {});

		// ── Test seams ────────────────────────────────────────────────────
		// Mirrors board_view's and task_editor's rationale: what a save or
		// an add/delete actually did has no other observable form than
		// reading the controls back or pressing them without a running
		// event loop.
		// Not const: WWidget::find() (the lookup this uses to reach a
		// checkbox by its objectName) is itself non-const.
		bool        toggle_checked(const std::string& field_name);
		void        set_toggle_for_test(const std::string& field_name, bool value);
		void        save_for_test();
		void        add_type_for_test(const std::string& name, const std::string& color);

	private:
		task_db&              m_db;
		auth::capability_set  m_viewer_capabilities{0};
		long long             m_actor_id{0};
		actor_lookup          m_resolve_actor;

		status_region         m_status;
		Wt::WPushButton*      m_save{nullptr};

		Wt::WContainerWidget* m_type_list{nullptr};
		form_field            m_type_name_field;
		form_field            m_type_color_field;

		Wt::WContainerWidget* m_audit{nullptr};

		void build_toggles(Wt::WContainerWidget* parent, const settings_entry& current);
		void build_type_section(Wt::WContainerWidget* parent);

		void rebuild_type_list();
		void rebuild_audit_log();

		void save();
		void perform_add_type();
		void perform_delete_type(long long type_id);

		// The display name behind an actor id, resolved fresh through
		// m_resolve_actor and cached only for the duration of one audit-log
		// render — never written anywhere. "a removed member" when there is
		// no lookup, or the lookup has nothing for this id.
		std::string actor_display_name(long long actor_id) const;
	};
} // namespace tasks
