#pragma once

#include <array>
#include <optional>
#include <string_view>

#include "capability.hpp"

namespace auth
{
	// Five roles. `coach` is not in the sub-project 1 spec's list of four: it
	// exists because provisioning accounts is a distinct responsibility from
	// mentoring and from administering the site, and FIRST already treats head
	// coach as separate from mentor.
	enum class role
	{
		student,
		parent,
		mentor,
		coach,
		admin,
	};

	// Every enumerator, for table-driven tests and for the admin UI's role
	// picker. A role missing here is a role nothing iterates over.
	inline constexpr std::array<role, 5> all_roles{role::student, role::parent, role::mentor, role::coach,
	                                               role::admin};

	constexpr std::string_view to_string(role r)
	{
		switch(r)
		{
		case role::student:
			return "student";
		case role::parent:
			return "parent";
		case role::mentor:
			return "mentor";
		case role::coach:
			return "coach";
		case role::admin:
			return "admin";
		}
		return "";
	}

	// Human-readable, for the admin user list.
	constexpr std::string_view role_label(role r)
	{
		switch(r)
		{
		case role::student:
			return "Student";
		case role::parent:
			return "Parent";
		case role::mentor:
			return "Mentor";
		case role::coach:
			return "Coach";
		case role::admin:
			return "Admin";
		}
		return "";
	}

	// nullopt for anything that is not exactly one of the five. Roles are stored
	// as text, so a corrupt or hand-edited row must not be coerced into a
	// default — a silent coercion is a silent change of authority.
	constexpr std::optional<role> role_from_string(std::string_view text)
	{
		for(const auto r: all_roles)
		{
			if(to_string(r) == text)
			{
				return r;
			}
		}
		return std::nullopt;
	}

	// The single mapping from what someone is to what the code lets them do.
	//
	// coach and admin hold IDENTICAL sets, and must keep doing so. The
	// divergence this comment used to predict was attendance's, and the
	// attendance spec (docs/superpowers/specs/2026-11-25-attendance-design.md
	// §1) chose not to make it here: create_user and change_role cap what an
	// actor may hand out at the actor's own role set, so a capability in
	// admin's set and not coach's would stop coaches creating or promoting
	// admins. edit_attendance is therefore a per-person grant
	// (user_db::set_attendance_editor) added to the session on top of this
	// set, never returned from it. Terminal registration, the one
	// admin-only attendance act, is checked against role::admin directly for
	// the same reason. tests/test_auth_role.cpp pins coach == admin.
	//
	// student and mentor hold use_task_board. parent holds nothing.
	// view_attendance is coach and admin; a student seeing their own record
	// is a rule about the record's owner, not a capability.
	constexpr capability_set capabilities_for(role r)
	{
		switch(r)
		{
		case role::coach:
		case role::admin:
			return to_set(capability::manage_users) | to_set(capability::administer_site) |
			       to_set(capability::use_task_board) | to_set(capability::manage_tasks) |
			       to_set(capability::view_attendance);
		case role::student:
		case role::mentor:
			return to_set(capability::use_task_board);
		case role::parent:
			return 0;
		}
		return 0;
	}

	// The roles edit_attendance may be granted to. Changing an account to any
	// other role removes the grant (user_db::change_role), and a stored grant
	// on any other role is ignored rather than honoured.
	constexpr bool may_hold_attendance_grant(role r)
	{
		return r == role::coach || r == role::admin;
	}

	// The roles upload_photos may be granted to: those that do not already
	// hold administer_site. change_role clears the grant when the role becomes
	// anything else, and a stored grant on another role reads false.
	constexpr bool may_hold_upload_grant(role r)
	{
		return r == role::student || r == role::mentor || r == role::parent;
	}

	// The roles draft_content may be granted to: a student or a mentor, never
	// a parent (who may still upload photos). change_role clears the grant
	// when the role becomes anything else, and a stored grant on another role
	// reads false.
	constexpr bool may_hold_draft_grant(role r)
	{
		return r == role::student || r == role::mentor;
	}

	// The roles create_tasks may be granted to: those that hold
	// use_task_board without manage_tasks. change_role clears the grant when
	// the role becomes anything else, and a stored grant on another role
	// reads false. (change_own_name may be held by every role.)
	constexpr bool may_hold_task_grant(role r)
	{
		return r == role::student || r == role::mentor;
	}
} // namespace auth
