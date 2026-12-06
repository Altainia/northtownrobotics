#pragma once

#include <cstdint>

namespace auth
{
	// A capability is a thing the code checks for. Roles are what a person is;
	// capabilities are what the code asks about. Nothing outside role.hpp maps
	// a role to them, so adding a role-held capability means editing
	// capabilities_for() and nothing else. The exceptions are the per-person
	// grants user_db adds to the session (edit_attendance, upload_photos,
	// draft_content, change_own_name, create_tasks) — see their own comments
	// below.
	enum class capability : std::uint32_t
	{
		manage_users    = 1U << 0,
		// Editing the site's content: pages, sections, robots, sponsors,
		// events, the media manifest, and the contact inbox.
		//
		// One capability rather than the four an earlier draft split it
		// into (edit/publish/media/inbox). Exactly two roles hold it and
		// they hold all of it identically, so a split would document a
		// distinction no test could exercise. Splitting later is one edit
		// to capabilities_for().
		administer_site = 1U << 1,
		// Seeing the task board and acting on cards, subject to the board's
		// own settings toggles. Held by students and mentors as well as
		// coaches and admins — the first capability anyone below coach holds.
		use_task_board  = 1U << 2,
		// Creating, editing, deleting and archiving tasks; editing task types
		// and the board's settings. A holder is never governed by the toggles.
		manage_tasks    = 1U << 3,
		// Seeing everyone's attendance: the coach table, any student's
		// day-by-day record, the team-by-day view. Coach and admin. A
		// student's access to their OWN record is a rule about the record's
		// owner, not a capability, so no student role holds this.
		view_attendance = 1U << 4,
		// Correcting attendance (adding a missing entry, setting one aside)
		// and assigning or changing attendance numbers.
		//
		// NO ROLE HOLDS THIS. capabilities_for() never returns it: it is a
		// per-person grant stored on the account (user_db::
		// set_attendance_editor), given by an admin to a coach or an admin,
		// and OR-ed into the session's set on top of the role. It is kept out
		// of capabilities_for() on purpose — create_user and change_role
		// refuse to hand out a capability the actor's ROLE lacks, so adding
		// it to admin's set alone would stop every coach creating or
		// promoting an admin. See docs/superpowers/specs/
		// 2026-11-25-attendance-design.md §1.
		edit_attendance = 1U << 5,
		// Uploading photos to the tray (drafts spec §1). NO ROLE HOLDS THIS,
		// for the reason edit_attendance is kept out of capabilities_for(): a
		// per-person grant (user_db::set_photo_uploader) OR-ed into the
		// session by session_capabilities, given by someone holding
		// manage_users to a student, mentor or parent.
		upload_photos   = 1U << 6,
		// Drafting changes to site content for review (drafts spec §1). A
		// per-person grant like upload_photos (user_db::set_content_drafter),
		// and it implies upload_photos in the session set.
		draft_content   = 1U << 7,
		// Changing one's own display name (accounts names and task grant
		// spec, "The two permissions"). A per-person grant held by default:
		// auth_user.name_self_service, given and removed by someone holding
		// manage_users (user_db::set_name_self_service), never on their own
		// account. OR-ed into the session, never from capabilities_for().
		change_own_name = 1U << 8,
		// Creating, assigning and archiving tasks without manage_tasks. A
		// per-person grant (auth_user.task_creator, user_db::set_task_creator)
		// held only by a student or mentor (auth::may_hold_task_grant), and
		// cleared by change_role for any other role. OR-ed into the session,
		// never from capabilities_for().
		create_tasks    = 1U << 9,
	};

	using capability_set = std::uint32_t;

	constexpr capability_set to_set(capability c)
	{
		return static_cast<capability_set>(c);
	}

	constexpr bool can(capability_set held, capability wanted)
	{
		return (held & to_set(wanted)) != 0;
	}
} // namespace auth
