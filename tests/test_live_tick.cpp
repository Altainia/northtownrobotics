#include <catch2/catch_test_macros.hpp>

#include "auth/capability.hpp"
#include "auth/session_data.hpp"
#include "widgets/live_access.hpp"
#include "widgets/live_period.hpp"
#include "widgets/live_tick.hpp"

// The tick (spec 2026-12-15-dynamic-updates-design.md, "The tick"): how often
// a signed-in tab asks the server whether anything it shows has changed, and
// what northtown_app::live_tick does with that question. northtown_app is
// compiled by no test target, so its two decisions are pure functions here.

TEST_CASE("the board and its filters tick every five seconds", "[live]")
{
	CHECK(ui::live_period_ms("/tasks", true) == 5000);
	CHECK(ui::live_period_ms("/tasks/mine", true) == 5000);
	CHECK(ui::live_period_ms("/tasks/unassigned", true) == 5000);
	CHECK(ui::live_period_ms("/tasks/type/3", true) == 5000);
	CHECK(ui::live_period_ms("/tasks/mine/type/3", true) == 5000);
}

TEST_CASE("the board's search ticks as the board; the archive's search does not", "[live]")
{
	CHECK(ui::live_period_ms("/tasks/find/wheels", true) == 5000);
	CHECK(ui::live_period_ms("/tasks/mine/type/3/find/a b", true) == 5000);
	CHECK(ui::live_period_ms("/tasks/archive/find/wheels", true) == 60000);
	CHECK(ui::live_period_ms("/tasks/find/ x", true) == 60000);
}

TEST_CASE("the account list and its filters tick every five seconds", "[live]")
{
	CHECK(ui::live_period_ms("/admin/accounts", true) == 5000);
	CHECK(ui::live_period_ms("/admin/accounts/find/sam", true) == 5000);
	CHECK(ui::live_period_ms("/admin/accounts/role/student", true) == 5000);
	CHECK(ui::live_period_ms("/admin/accounts/role/student/find/sam", true) == 5000);
}

TEST_CASE("a task page ticks every five seconds", "[live]")
{
	CHECK(ui::live_period_ms("/tasks/12", true) == 5000);
	CHECK(ui::live_period_ms("/tasks/12/comment/1/section-3", true) == 5000);
	CHECK(ui::live_period_ms("/tasks/12/archive", true) == 60000);
}

TEST_CASE("every other signed-in page ticks once a minute", "[live]")
{
	CHECK(ui::live_period_ms("/documents", true) == 60000);
	CHECK(ui::live_period_ms("/", true) == 60000);
	CHECK(ui::live_period_ms("/members", true) == 60000);
	// A task page, the timeline, the archive and Board settings are not the
	// board: they keep updating at the next click (spec non-goals).
	CHECK(ui::live_period_ms("/tasks/timeline", true) == 60000);
	CHECK(ui::live_period_ms("/tasks/archive", true) == 60000);
	CHECK(ui::live_period_ms("/tasks/settings", true) == 60000);
	// Accounts' pages that are not the list: Create account and an
	// account's Manage page.
	CHECK(ui::live_period_ms("/admin/accounts/new", true) == 60000);
	CHECK(ui::live_period_ms("/admin/accounts/12", true) == 60000);
	CHECK(ui::live_period_ms("/admin/accounts/12/delete", true) == 60000);
	CHECK(ui::live_period_ms("/admin", true) == 60000);
	// Not a list path, only one that starts with its letters.
	CHECK(ui::live_period_ms("/admin/accountsx", true) == 60000);
	CHECK(ui::live_period_ms("/tasksx", true) == 60000);
}

TEST_CASE("a signed-out tab never ticks", "[live]")
{
	CHECK(ui::live_period_ms("/", false) == 0);
	CHECK(ui::live_period_ms("/tasks", false) == 0);
	CHECK(ui::live_period_ms("/admin/accounts", false) == 0);
	CHECK(ui::live_period_ms("/members", false) == 0);
}

TEST_CASE("the test-only override is a ceiling on a period, never a tick for a tab that has none", "[live]")
{
	CHECK(ui::live_period_with_ceiling(60000, 0) == 60000);
	CHECK(ui::live_period_with_ceiling(5000, 0) == 5000);
	CHECK(ui::live_period_with_ceiling(60000, 2000) == 2000);
	CHECK(ui::live_period_with_ceiling(5000, 2000) == 2000);
	CHECK(ui::live_period_with_ceiling(5000, 10000) == 5000);
	CHECK(ui::live_period_with_ceiling(0, 2000) == 0);
}

TEST_CASE("NORTHTOWN_E2E_LIVE_PERIOD_MS is read as a whole number of milliseconds, and said when set", "[live]")
{
	const auto unset = ui::resolve_live_period_ceiling(nullptr, "2000");
	CHECK(unset.ceiling_ms == 0);
	CHECK_FALSE(unset.message.has_value());

	const auto blank = ui::resolve_live_period_ceiling("  ", "2000");
	CHECK(blank.ceiling_ms == 0);
	CHECK_FALSE(blank.message.has_value());

	const auto set = ui::resolve_live_period_ceiling("2000", "2000");
	CHECK(set.ceiling_ms == 2000);
	REQUIRE(set.message.has_value());
	CHECK(set.message->find("NORTHTOWN_E2E_LIVE_PERIOD_MS") != std::string::npos);
	CHECK(set.message->find("test-only") != std::string::npos);

	// Anything else is refused, and said: the ordinary periods stand.
	for(const char* bad: {"abc", "2000ms", "-5", "0", "100", "600001", "99999999999999999999"})
	{
		const auto refused = ui::resolve_live_period_ceiling(bad, "2000");
		CHECK(refused.ceiling_ms == 0);
		REQUIRE(refused.message.has_value());
		CHECK(refused.message->starts_with("warning: "));
	}
}

TEST_CASE("NORTHTOWN_E2E_LIVE_PERIOD_MS counts only beside the e2e suite's sign-in cap", "[live]")
{
	// The suite always sets NORTHTOWN_SIGNIN_MAX_PER_HOUR; production never
	// does, so a stray ceiling there is ignored, and said.
	const auto alone = ui::resolve_live_period_ceiling("2000", nullptr);
	CHECK(alone.ceiling_ms == 0);
	REQUIRE(alone.message.has_value());
	CHECK(alone.message->starts_with("warning: "));
	CHECK(alone.message->find("NORTHTOWN_SIGNIN_MAX_PER_HOUR") != std::string::npos);

	const auto blank_cap = ui::resolve_live_period_ceiling("2000", " ");
	CHECK(blank_cap.ceiling_ms == 0);
	CHECK(blank_cap.message.has_value());

	const auto beside = ui::resolve_live_period_ceiling("2000", "2000");
	CHECK(beside.ceiling_ms == 2000);

	// Unset says nothing, whatever the cap.
	CHECK_FALSE(ui::resolve_live_period_ceiling(nullptr, nullptr).message.has_value());
}

namespace
{
	using auth::capability;
	constexpr auth::capability_set bit(capability c)
	{
		return auth::to_set(c);
	}

	auth::session_data session_with(auth::role r, auth::capability_set caps)
	{
		auth::session_data s;
		s.logged_in    = true;
		s.user_id      = 7;
		s.user_role    = r;
		s.capabilities = caps;
		return s;
	}

	const auth::capability_set coach_caps = bit(capability::manage_users) | bit(capability::administer_site) |
	                                        bit(capability::use_task_board) | bit(capability::manage_tasks) |
	                                        bit(capability::view_attendance) | bit(capability::change_own_name);
	const auth::capability_set student_caps = bit(capability::use_task_board) | bit(capability::change_own_name);

	bool route_changed(std::string_view path, const auth::session_data& before, const auth::session_data& after)
	{
		return ui::route_verdict_for(path, before) != ui::route_verdict_for(path, after);
	}
} // namespace

TEST_CASE("a grant that changes nothing a route checks leaves its verdict alone", "[live]")
{
	// The ruling's case: a coach turns off a student's "Changing their own
	// name" while the student has a task page open with a comment typed.
	const auto before = session_with(auth::role::student, student_caps);
	const auto after  = session_with(auth::role::student, student_caps & ~bit(capability::change_own_name));
	for(const auto* path: {"/tasks/12", "/tasks", "/tasks/mine", "/members", "/documents", "/", "/frc",
	                       "/notifications", "/account/name"})
	{
		INFO(path);
		CHECK_FALSE(route_changed(path, before, after));
	}
}

TEST_CASE("the board's own permission bits are part of every task route's verdict", "[live]")
{
	// The board and the task page draw New task, Archive and Settings by
	// tasks::permissions_for's create_tasks, archive_tasks and
	// manage_settings: a change in any is a redraw, so no control the viewer
	// may no longer use stays drawn.
	const auto student = session_with(auth::role::student, student_caps);
	const auto captain = session_with(auth::role::student, student_caps | bit(capability::create_tasks));
	const auto manager = session_with(auth::role::mentor, student_caps | bit(capability::manage_tasks));
	for(const auto* path: {"/tasks", "/tasks/mine", "/tasks/12", "/tasks/timeline", "/tasks/archive"})
	{
		INFO(path);
		CHECK(route_changed(path, student, captain));
		CHECK(route_changed(path, captain, manager));
		CHECK(ui::route_verdict_for(path, student).opens);
	}
}

TEST_CASE("a review's comment route opens only for whoever may view a draft's changes", "[live]")
{
	// The gate admin::review_comment_prefill asks (admin::may_view_changes):
	// draft_content or administer_site.
	const auto path    = "/tasks/12/comment/1/abc";
	const auto student = session_with(auth::role::student, student_caps);
	const auto drafter = session_with(auth::role::student, student_caps | bit(capability::draft_content));
	CHECK_FALSE(ui::route_verdict_for(path, student).opens);
	CHECK(ui::route_verdict_for(path, drafter).opens);
	CHECK(ui::route_verdict_for(path, session_with(auth::role::coach, coach_caps)).opens);
	CHECK(route_changed(path, drafter, student));
}

TEST_CASE("a drafting grant changes no /tasks verdict but the comment route's", "[live]")
{
	// The board, a task page, the timeline and the archive draw nothing by
	// admin::may_view_changes, so a drafting grant given or taken there is
	// no navigation; only the comment route opens by it.
	const auto student = session_with(auth::role::student, student_caps);
	const auto drafter = session_with(auth::role::student, student_caps | bit(capability::draft_content));
	for(const auto* path: {"/tasks", "/tasks/mine", "/tasks/12", "/tasks/timeline", "/tasks/archive",
	                       "/tasks/type/3", "/tasks/12/attachments"})
	{
		INFO(path);
		CHECK_FALSE(route_changed(path, student, drafter));
		CHECK_FALSE(route_changed(path, drafter, student));
	}
	CHECK(route_changed("/tasks/12/comment/1/abc", student, drafter));
}

TEST_CASE("every admin path's verdict carries the viewer's admin access", "[live]")
{
	// A coach made a drafting mentor while on a page's editor: may_open is
	// unchanged, but the editor draws a coach's controls and a drafter's
	// withheld images differently, so it is drawn again.
	const auto coach = session_with(auth::role::coach, coach_caps);
	const auto mentor =
	  session_with(auth::role::mentor, bit(capability::use_task_board) | bit(capability::draft_content));
	CHECK(ui::route_verdict_for("/admin/pages/frc", coach).opens);
	CHECK(ui::route_verdict_for("/admin/pages/frc", mentor).opens);
	CHECK(route_changed("/admin/pages/frc", coach, mentor));
	CHECK(route_changed("/admin/robots/3/preview", coach, mentor));
	CHECK_FALSE(route_changed("/admin/pages/frc", coach, coach));
}

TEST_CASE("a route the viewer may no longer open, or may now open, changes its verdict", "[live]")
{
	const auto coach    = session_with(auth::role::coach, coach_caps);
	const auto demoted  = session_with(auth::role::mentor, bit(capability::use_task_board));
	const auto student  = session_with(auth::role::student, student_caps);
	const auto captain  = session_with(auth::role::student, student_caps | bit(capability::create_tasks));
	const auto drafter  = session_with(auth::role::student, student_caps | bit(capability::draft_content));
	const auto uploader = session_with(auth::role::student, student_caps | bit(capability::upload_photos));

	// Review Focus 4: Accounts under a coach demoted.
	CHECK(route_changed("/admin/accounts", coach, demoted));
	CHECK(route_changed("/admin/accounts/find/sam", coach, demoted));
	CHECK(route_changed("/admin/media", coach, demoted));
	CHECK(route_changed("/tasks/settings", coach, demoted));
	CHECK(route_changed("/tasks/settings/types/new", coach, demoted));
	CHECK(route_changed("/attendance/", coach, demoted));
	// A public page a coach could preview unpublished.
	CHECK(route_changed("/contact", coach, demoted));
	// The board itself, for someone who lost it.
	CHECK(route_changed("/tasks", student, session_with(auth::role::parent, 0)));
	CHECK(route_changed("/notifications", student, session_with(auth::role::parent, 0)));
	// The task grant opens and closes the new-task and archive pages.
	CHECK(route_changed("/tasks/new", student, captain));
	CHECK(route_changed("/tasks/12/archive", captain, student));
	CHECK(route_changed("/tasks/12/copy", captain, student));
	CHECK(route_changed("/tasks/12/copy", coach, student));
	// The drafting and uploading grants change what /admin opens.
	CHECK(route_changed("/admin/pages", drafter, student));
	CHECK(route_changed("/admin", drafter, uploader));
	CHECK(route_changed("/admin/photos", uploader, student));
	// Unchanged access is unchanged.
	CHECK_FALSE(route_changed("/admin/accounts", coach, coach));
	// Both open the photo tray, but under a different tab bar.
	CHECK(route_changed("/admin/photos", drafter, uploader));
}

TEST_CASE("a schedules path opens for view_attendance alone", "[live]")
{
	CHECK(ui::route_verdict_for("/attendance/schedules/3", session_with(auth::role::coach, coach_caps)).opens);
	CHECK_FALSE(
	  ui::route_verdict_for("/attendance/schedules/3", session_with(auth::role::student, student_caps)).opens);
	CHECK_FALSE(route_changed("/attendance/schedules/3", session_with(auth::role::student, student_caps),
	                          session_with(auth::role::parent, 0)));
	CHECK(route_changed("/attendance/schedules", session_with(auth::role::coach, coach_caps),
	                    session_with(auth::role::student, student_caps)));
}

TEST_CASE("the member area's shape follows exactly what it draws", "[live]")
{
	const auto student = session_with(auth::role::student, student_caps);
	const auto shape   = ui::member_area_shape_of(student);
	CHECK(shape.documents);
	CHECK(shape.tasks);
	CHECK(shape.attendance == ui::member_area_shape::attendance_link::own_record);
	CHECK_FALSE(shape.admin);
	CHECK_FALSE(shape.mail);
	CHECK(shape.bell);
	CHECK(shape.bell_tasks);

	// A name grant changes nothing drawn; drafting adds Admin; losing the
	// board takes Tasks and the bell's task half (the stale-bell case).
	CHECK(ui::member_area_shape_of(
	        session_with(auth::role::student, student_caps & ~bit(capability::change_own_name))) == shape);
	CHECK(ui::member_area_shape_of(session_with(auth::role::student, student_caps | bit(capability::draft_content)))
	        .admin);
	const auto parent = ui::member_area_shape_of(session_with(auth::role::parent, 0));
	CHECK_FALSE(parent.tasks);
	CHECK_FALSE(parent.bell_tasks);
	CHECK(parent.bell);
	CHECK(parent.attendance == ui::member_area_shape::attendance_link::none);

	const auto coach = ui::member_area_shape_of(session_with(auth::role::coach, coach_caps));
	CHECK(coach.admin);
	CHECK(coach.mail);
	CHECK(coach.attendance == ui::member_area_shape::attendance_link::team);

	CHECK(ui::member_area_shape_of(auth::session_data{}) == ui::member_area_shape{});
}

namespace
{
	ui::live_tick_facts facts(bool route, bool area)
	{
		return {.was_signed_in       = true,
		        .still_signed_in     = true,
		        .drawn_user          = 7,
		        .user_now            = 7,
		        .route_changed       = route,
		        .member_area_changed = area};
	}
} // namespace

TEST_CASE("a tick from a signed-out tab does nothing", "[live]")
{
	CHECK(ui::live_tick_step_for({.was_signed_in = false}) == ui::live_tick_step::ignore);
}

TEST_CASE("a tick finding the sign-in ended stops there: the tab has been retired", "[live]")
{
	CHECK(ui::live_tick_step_for({.was_signed_in = true, .still_signed_in = false, .drawn_user = 7}) ==
	      ui::live_tick_step::signed_out);
}

TEST_CASE("a tick finding the route's access changed acts as a navigation to the same path", "[live]")
{
	// Review Focus 4: the demoted coach on /admin/accounts.
	CHECK(ui::live_tick_step_for(facts(true, true)) == ui::live_tick_step::navigate);
	CHECK(ui::live_tick_step_for(facts(true, false)) == ui::live_tick_step::navigate);
	// Someone else now: never drawn over another member's screen.
	auto other     = facts(false, false);
	other.user_now = 8;
	CHECK(ui::live_tick_step_for(other) == ui::live_tick_step::navigate);
}

TEST_CASE("a tick finding only the member area changed rebuilds the member area alone", "[live]")
{
	CHECK(ui::live_tick_step_for(facts(false, true)) == ui::live_tick_step::rebuild_member_area);
}

TEST_CASE("a grant changed with the route and the member area unaffected redraws nothing", "[live]")
{
	// The comment typed on /tasks/12 survives a coach's name-grant toggle.
	CHECK(ui::live_tick_step_for(facts(false, false)) == ui::live_tick_step::update);
}

TEST_CASE("a task's copy page opens by create_tasks", "[live]")
{
	const auto student = session_with(auth::role::student, student_caps);
	const auto captain = session_with(auth::role::student, student_caps | bit(capability::create_tasks));
	CHECK_FALSE(ui::route_verdict_for("/tasks/12/copy", student).opens);
	CHECK(ui::route_verdict_for("/tasks/12/copy", captain).opens);
	CHECK(ui::route_verdict_for("/tasks/12/copy", session_with(auth::role::coach, coach_caps)).opens);
}
