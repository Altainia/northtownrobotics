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
	inline constexpr std::array<role, 5> all_roles{
	  role::student, role::parent, role::mentor, role::coach, role::admin};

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
	// coach and admin still hold identical sets after sub-project 4. The
	// divergence this comment used to predict is attendance administration's,
	// and attendance is deferred unspecced — see
	// docs/superpowers/specs/2026-08-17-team-ops-tasks-design.md. They stay
	// distinct because they describe different jobs; the distinction remains
	// descriptive, not enforced, and no test asserts otherwise.
	//
	// student and mentor now hold use_task_board — the first capability
	// anything below coach has ever held. parent still holds nothing.
	constexpr capability_set capabilities_for(role r)
	{
		switch(r)
		{
		case role::coach:
		case role::admin:
			return to_set(capability::manage_users) | to_set(capability::administer_site) |
			       to_set(capability::use_task_board) | to_set(capability::manage_tasks);
		case role::student:
		case role::mentor:
			return to_set(capability::use_task_board);
		case role::parent:
			return 0;
		}
		return 0;
	}
} // namespace auth
