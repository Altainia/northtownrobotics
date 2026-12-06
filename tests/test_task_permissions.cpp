#include <catch2/catch_test_macros.hpp>

#include "auth/role.hpp"
#include "tasks/permissions.hpp"

namespace
{
	tasks::settings_entry all_allowed()
	{
		return tasks::settings_entry{};
	}

	tasks::settings_entry none_allowed()
	{
		tasks::settings_entry s;
		s.allow_member_move_columns    = false;
		s.allow_self_assign_unassigned = false;
		s.allow_self_assign_assigned   = false;
		s.allow_abandon                = false;
		s.allow_member_edit_details    = false;
		return s;
	}
} // namespace

TEST_CASE("parents can do nothing on the board")
{
	const auto p = tasks::permissions_for(auth::capabilities_for(auth::role::parent), all_allowed());

	CHECK_FALSE(p.view_board);
	CHECK_FALSE(p.move_cards);
	CHECK_FALSE(p.self_assign_unassigned);
	CHECK_FALSE(p.edit_details);
	CHECK_FALSE(p.create_tasks);
	CHECK_FALSE(p.manage_settings);
}

TEST_CASE("students and mentors get exactly the same board permissions")
{
	const auto s = tasks::permissions_for(auth::capabilities_for(auth::role::student), all_allowed());
	const auto m = tasks::permissions_for(auth::capabilities_for(auth::role::mentor), all_allowed());

	CHECK(s.view_board);
	CHECK(s.move_cards);
	CHECK_FALSE(s.create_tasks);
	CHECK_FALSE(s.manage_settings);
	// Never a member's at any toggle setting — including this one, where
	// every toggle is ON. A crossed wire that let a permissive toggle leak
	// into one of these (e.g. reassign reading allow_abandon instead of
	// staying hard-false) would otherwise pass every other case here, since
	// none of them exercises reassign or archive_tasks at all.
	CHECK_FALSE(s.reassign);
	CHECK_FALSE(s.archive_tasks);
	CHECK(s == m);
}

TEST_CASE("coaches and admins hold every board permission")
{
	for(const auto role: {auth::role::coach, auth::role::admin})
	{
		const auto p = tasks::permissions_for(auth::capabilities_for(role), all_allowed());
		CHECK(p.view_board);
		CHECK(p.move_cards);
		CHECK(p.create_tasks);
		CHECK(p.archive_tasks);
		CHECK(p.edit_details);
		CHECK(p.reassign);
		CHECK(p.manage_settings);
	}
}

TEST_CASE("toggles subtract from members")
{
	const auto p = tasks::permissions_for(auth::capabilities_for(auth::role::student), none_allowed());

	CHECK(p.view_board); // viewing is not a toggle
	CHECK_FALSE(p.move_cards);
	CHECK_FALSE(p.self_assign_unassigned);
	CHECK_FALSE(p.self_assign_assigned);
	CHECK_FALSE(p.abandon);
	CHECK_FALSE(p.edit_details);
}

TEST_CASE("toggles never subtract from a manager")
{
	for(const auto role: {auth::role::coach, auth::role::admin})
	{
		const auto p = tasks::permissions_for(auth::capabilities_for(role), none_allowed());
		CHECK(p.move_cards);
		CHECK(p.edit_details);
		CHECK(p.abandon);
		CHECK(p.self_assign_assigned);
	}
}

TEST_CASE("each toggle governs exactly its own permission")
{
	// Table-driven: flip one toggle at a time and assert that exactly one
	// permission changes. A shared or crossed wire between two toggles is
	// invisible to any test that flips them together.
	struct probe
	{
		bool tasks::settings_entry::*toggle;
		bool tasks::permissions::*   governed;
	};

	const probe probes[] = {
	  {&tasks::settings_entry::allow_member_move_columns, &tasks::permissions::move_cards},
	  {&tasks::settings_entry::allow_self_assign_unassigned, &tasks::permissions::self_assign_unassigned},
	  {&tasks::settings_entry::allow_self_assign_assigned, &tasks::permissions::self_assign_assigned},
	  {&tasks::settings_entry::allow_abandon, &tasks::permissions::abandon},
	  {&tasks::settings_entry::allow_member_edit_details, &tasks::permissions::edit_details},
	};

	const auto member = auth::capabilities_for(auth::role::student);

	for(const auto& probe: probes)
	{
		auto settings             = all_allowed();
		settings.*(probe.toggle)  = false;

		const auto p        = tasks::permissions_for(member, settings);
		const auto baseline = tasks::permissions_for(member, all_allowed());

		CHECK_FALSE(p.*(probe.governed));

		// Every OTHER governed permission is unchanged.
		for(const auto& other: probes)
		{
			if(other.governed != probe.governed)
			{
				CHECK((p.*(other.governed)) == (baseline.*(other.governed)));
			}
		}
	}
}

TEST_CASE("only manage_tasks holders may take down attachments")
{
	// The takedown screen at /admin/media/tasks deletes a student's
	// photograph from disk permanently -- no soft delete, no undo, unlike
	// a comment. It rides on manage_tasks, the same capability that lets
	// someone archive a task.
	for(const auto role: {auth::role::coach, auth::role::admin})
	{
		CHECK(tasks::permissions_for(auth::capabilities_for(role), all_allowed())
		        .take_down_attachments);
	}
	for(const auto role: {auth::role::student, auth::role::mentor, auth::role::parent})
	{
		CHECK_FALSE(tasks::permissions_for(auth::capabilities_for(role), all_allowed())
		              .take_down_attachments);
	}
}

TEST_CASE("no board setting can grant a takedown")
{
	// Every other member permission here is subject to the board's
	// toggles. This one is not: a takedown is a coach's judgement, and no
	// setting makes it a student's. Asserted against the MOST permissive
	// board there is -- every toggle explicitly on -- since that is the
	// only configuration in which a crossed wire could grant it.
	auto permissive                         = none_allowed();
	permissive.allow_member_move_columns    = true;
	permissive.allow_self_assign_unassigned = true;
	permissive.allow_self_assign_assigned   = true;
	permissive.allow_abandon                = true;
	permissive.allow_member_edit_details    = true;

	for(const auto role: {auth::role::student, auth::role::mentor})
	{
		const auto p = tasks::permissions_for(auth::capabilities_for(role), permissive);
		CHECK(p.move_cards); // the toggles really are on
		CHECK_FALSE(p.take_down_attachments);
	}
}

namespace
{
	// A student or mentor holding the per-person create_tasks grant: the
	// session ORs it in (user_db::session_capabilities), never the role.
	auth::capability_set with_task_grant(auth::role r)
	{
		return auth::capabilities_for(r) | auth::to_set(auth::capability::create_tasks);
	}
} // namespace

TEST_CASE("a student holding create_tasks may create, archive, reassign and edit with every toggle off")
{
	for(const auto role: {auth::role::student, auth::role::mentor})
	{
		const auto p = tasks::permissions_for(with_task_grant(role), none_allowed());
		CHECK(p.view_board);
		CHECK(p.create_tasks);
		CHECK(p.archive_tasks);
		CHECK(p.reassign);
		CHECK(p.edit_details);
		// The other toggles still govern a holder: the grant is these four.
		CHECK_FALSE(p.move_cards);
		CHECK_FALSE(p.self_assign_unassigned);
		CHECK_FALSE(p.self_assign_assigned);
		CHECK_FALSE(p.abandon);
	}
}

TEST_CASE("and may not manage settings or take down attachments")
{
	for(const auto role: {auth::role::student, auth::role::mentor})
	{
		const auto p = tasks::permissions_for(with_task_grant(role), all_allowed());
		CHECK_FALSE(p.manage_settings);
		CHECK_FALSE(p.take_down_attachments);
	}
}

TEST_CASE("the task grant without use_task_board grants nothing")
{
	// A parent never holds it (change_role clears it), but a session that
	// somehow carried it must still not see the board.
	const auto p = tasks::permissions_for(with_task_grant(auth::role::parent), all_allowed());
	CHECK(p == tasks::permissions{});
}
