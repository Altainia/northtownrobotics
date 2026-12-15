#include <catch2/catch_test_macros.hpp>

#include <string>

#include "auth/role.hpp"

TEST_CASE("only coach and admin can manage users")
{
	CHECK(auth::can(auth::capabilities_for(auth::role::coach), auth::capability::manage_users));
	CHECK(auth::can(auth::capabilities_for(auth::role::admin), auth::capability::manage_users));

	// Mentors deliberately hold nothing. Being a mentor is not grounds for
	// creating accounts, changing another member's role, or deleting one —
	// the subset of mentors who should do that are given `coach` instead.
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::mentor), auth::capability::manage_users));
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::student), auth::capability::manage_users));
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::parent), auth::capability::manage_users));
}

TEST_CASE("parent holds no capabilities at all")
{
	CHECK(auth::capabilities_for(auth::role::parent) == 0);
}

TEST_CASE("student and mentor hold use_task_board and nothing else")
{
	// sub-project 4 gives these two roles their first capability ever.
	// Rewritten from the old "student, parent and mentor hold nothing" case,
	// which this would otherwise falsify for exactly these two roles.
	for(const auto r: {auth::role::student, auth::role::mentor})
	{
		const auto caps = auth::capabilities_for(r);
		CHECK(caps == auth::to_set(auth::capability::use_task_board));
	}
}

TEST_CASE("every role round-trips through its string form")
{
	for(const auto r: auth::all_roles)
	{
		const auto text = auth::to_string(r);
		CHECK_FALSE(text.empty());

		const auto parsed = auth::role_from_string(text);
		REQUIRE(parsed.has_value());
		CHECK(*parsed == r);
	}
}

TEST_CASE("an unknown role string is rejected, not coerced to a default")
{
	// The database stores roles as text. A value that is not one of the five
	// is a corrupt row, and silently reading it as `student` would grant a
	// quiet demotion or — worse, if the default ever changed — a promotion.
	CHECK_FALSE(auth::role_from_string("").has_value());
	CHECK_FALSE(auth::role_from_string("superuser").has_value());
	CHECK_FALSE(auth::role_from_string("Admin").has_value());
	CHECK_FALSE(auth::role_from_string("admin ").has_value());
}

TEST_CASE("all_roles lists every enumerator exactly once")
{
	// Guards the table-driven tests above: if a sixth role is added to the
	// enum but not to all_roles, those loops would silently stop covering it.
	CHECK(auth::all_roles.size() == 5);

	for(std::size_t i = 0; i < auth::all_roles.size(); ++i)
	{
		for(std::size_t j = i + 1; j < auth::all_roles.size(); ++j)
		{
			CHECK(auth::all_roles[i] != auth::all_roles[j]);
		}
	}
}

TEST_CASE("only coach and admin can administer the site")
{
	CHECK(auth::can(auth::capabilities_for(auth::role::coach), auth::capability::administer_site));
	CHECK(auth::can(auth::capabilities_for(auth::role::admin), auth::capability::administer_site));

	// Mentors still hold nothing HERE — sub-project 4 gave them
	// use_task_board, not administer_site. Sub-project 2 kept manage_users
	// away from them on the grounds that being a mentor is not itself
	// grounds for administering forty students' accounts; the same argument
	// applies to changing what the public sees.
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::mentor), auth::capability::administer_site));
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::student), auth::capability::administer_site));
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::parent), auth::capability::administer_site));
}

TEST_CASE("the two capability bits are distinct")
{
	// A single-bit typo — two enumerators sharing a value — would make every
	// can() check pass for both, and no behavioural test would notice.
	CHECK(auth::to_set(auth::capability::manage_users) != auth::to_set(auth::capability::administer_site));
}

TEST_CASE("students and mentors hold the board capability and nothing else")
{
	for(const auto role: {auth::role::student, auth::role::mentor})
	{
		const auto caps = auth::capabilities_for(role);
		CHECK(auth::can(caps, auth::capability::use_task_board));
		CHECK_FALSE(auth::can(caps, auth::capability::manage_tasks));
		CHECK_FALSE(auth::can(caps, auth::capability::manage_users));
		CHECK_FALSE(auth::can(caps, auth::capability::administer_site));
	}
}

TEST_CASE("parents still hold nothing at all")
{
	CHECK(auth::capabilities_for(auth::role::parent) == 0);
}

TEST_CASE("coach and admin remain capability-identical after sub-project 4")
{
	// Recorded, not glossed: role.hpp predicted these would diverge here, but
	// that prediction is attendance administration's and attendance is
	// deferred. If a later sub-project makes them differ, this is the test
	// that should be deleted deliberately rather than discovered failing.
	CHECK(auth::capabilities_for(auth::role::coach) == auth::capabilities_for(auth::role::admin));
}

TEST_CASE("every role with administer_site also has use_task_board")
{
	// The bell carries the contact group, and the bell is built only for a
	// session holding use_task_board. So an inbox reader (administer_site)
	// without the board would read the inbox and never be told of a new
	// message. No such role exists; a future one fails here first.
	for(const auto r: auth::all_roles)
	{
		const auto caps = auth::capabilities_for(r);
		if(auth::can(caps, auth::capability::administer_site))
		{
			INFO("role " << auth::to_string(r));
			CHECK(auth::can(caps, auth::capability::use_task_board));
		}
	}
}

TEST_CASE("coach and admin capability sets stay identical, and both have view_attendance")
{
	// The attendance spec's §1 rests on this: create_user and change_role cap
	// what an actor may hand out at the actor's ROLE set, so the day admin's
	// set gains a bit coach's lacks, coaches can no longer create or promote
	// admins. edit_attendance is a per-person grant for exactly that reason.
	CHECK(auth::capabilities_for(auth::role::coach) == auth::capabilities_for(auth::role::admin));

	CHECK(auth::can(auth::capabilities_for(auth::role::coach), auth::capability::view_attendance));
	CHECK(auth::can(auth::capabilities_for(auth::role::admin), auth::capability::view_attendance));

	for(const auto r: {auth::role::student, auth::role::mentor, auth::role::parent})
	{
		INFO("role: " << auth::role_label(r));
		CHECK_FALSE(auth::can(auth::capabilities_for(r), auth::capability::view_attendance));
	}

	// And no role carries edit_attendance: it only ever reaches a session
	// from the account's own grant.
	for(const auto r: auth::all_roles)
	{
		INFO("role: " << auth::role_label(r));
		CHECK_FALSE(auth::can(auth::capabilities_for(r), auth::capability::edit_attendance));
	}
}

TEST_CASE("only coach and admin may hold the attendance-editor grant")
{
	CHECK(auth::may_hold_attendance_grant(auth::role::coach));
	CHECK(auth::may_hold_attendance_grant(auth::role::admin));
	CHECK_FALSE(auth::may_hold_attendance_grant(auth::role::mentor));
	CHECK_FALSE(auth::may_hold_attendance_grant(auth::role::student));
	CHECK_FALSE(auth::may_hold_attendance_grant(auth::role::parent));
}

TEST_CASE("capabilities_for never returns upload_photos or draft_content for any role")
{
	for(const auto r: auth::all_roles)
	{
		INFO("role: " << auth::role_label(r));
		CHECK_FALSE(auth::can(auth::capabilities_for(r), auth::capability::upload_photos));
		CHECK_FALSE(auth::can(auth::capabilities_for(r), auth::capability::draft_content));
	}
}

TEST_CASE("student, mentor and parent may hold the upload grant; only student and mentor the draft grant")
{
	CHECK(auth::may_hold_upload_grant(auth::role::student));
	CHECK(auth::may_hold_upload_grant(auth::role::mentor));
	CHECK(auth::may_hold_upload_grant(auth::role::parent));
	CHECK_FALSE(auth::may_hold_upload_grant(auth::role::coach));
	CHECK_FALSE(auth::may_hold_upload_grant(auth::role::admin));
	CHECK(auth::may_hold_draft_grant(auth::role::student));
	CHECK(auth::may_hold_draft_grant(auth::role::mentor));
	CHECK_FALSE(auth::may_hold_draft_grant(auth::role::parent));
	CHECK_FALSE(auth::may_hold_draft_grant(auth::role::coach));
	CHECK_FALSE(auth::may_hold_draft_grant(auth::role::admin));
}

TEST_CASE("capabilities_for never returns change_own_name or create_tasks for any role")
{
	for(const auto r: auth::all_roles)
	{
		INFO("role: " << auth::role_label(r));
		CHECK_FALSE(auth::can(auth::capabilities_for(r), auth::capability::change_own_name));
		CHECK_FALSE(auth::can(auth::capabilities_for(r), auth::capability::create_tasks));
	}
}

TEST_CASE("only student and mentor may hold the task grant")
{
	CHECK(auth::may_hold_task_grant(auth::role::student));
	CHECK(auth::may_hold_task_grant(auth::role::mentor));
	CHECK_FALSE(auth::may_hold_task_grant(auth::role::parent));
	CHECK_FALSE(auth::may_hold_task_grant(auth::role::coach));
	CHECK_FALSE(auth::may_hold_task_grant(auth::role::admin));
}
