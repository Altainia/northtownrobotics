#include <catch2/catch_test_macros.hpp>

#include "auth/capability.hpp"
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

TEST_CASE("the account list and its filters tick every five seconds", "[live]")
{
	CHECK(ui::live_period_ms("/admin/accounts", true) == 5000);
	CHECK(ui::live_period_ms("/admin/accounts/find/sam", true) == 5000);
	CHECK(ui::live_period_ms("/admin/accounts/role/student", true) == 5000);
	CHECK(ui::live_period_ms("/admin/accounts/role/student/find/sam", true) == 5000);
}

TEST_CASE("every other signed-in page ticks once a minute", "[live]")
{
	CHECK(ui::live_period_ms("/documents", true) == 60000);
	CHECK(ui::live_period_ms("/", true) == 60000);
	CHECK(ui::live_period_ms("/members", true) == 60000);
	// A task page, the timeline, the archive and Board settings are not the
	// board: they keep updating at the next click (spec non-goals).
	CHECK(ui::live_period_ms("/tasks/12", true) == 60000);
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
	const auto unset = ui::resolve_live_period_ceiling(nullptr);
	CHECK(unset.ceiling_ms == 0);
	CHECK_FALSE(unset.message.has_value());

	const auto blank = ui::resolve_live_period_ceiling("  ");
	CHECK(blank.ceiling_ms == 0);
	CHECK_FALSE(blank.message.has_value());

	const auto set = ui::resolve_live_period_ceiling("2000");
	CHECK(set.ceiling_ms == 2000);
	REQUIRE(set.message.has_value());
	CHECK(set.message->find("NORTHTOWN_E2E_LIVE_PERIOD_MS") != std::string::npos);
	CHECK(set.message->find("test-only") != std::string::npos);

	// Anything else is refused, and said: the ordinary periods stand.
	for(const char* bad: {"abc", "2000ms", "-5", "0", "100", "600001", "99999999999999999999"})
	{
		const auto refused = ui::resolve_live_period_ceiling(bad);
		CHECK(refused.ceiling_ms == 0);
		REQUIRE(refused.message.has_value());
		CHECK(refused.message->starts_with("warning: "));
	}
}

namespace
{
	constexpr auth::capability_set coach =
	  auth::to_set(auth::capability::manage_users) | auth::to_set(auth::capability::use_task_board);
	constexpr auth::capability_set mentor = auth::to_set(auth::capability::use_task_board);
} // namespace

TEST_CASE("a tick from a signed-out tab does nothing", "[live]")
{
	CHECK(ui::live_tick_step_for({.was_signed_in      = false,
	                              .still_signed_in    = false,
	                              .drawn_user         = 0,
	                              .drawn_capabilities = 0,
	                              .user_now           = 0,
	                              .capabilities_now   = 0}) == ui::live_tick_step::ignore);
}

TEST_CASE("a tick finding the sign-in ended stops there: the tab has been retired", "[live]")
{
	CHECK(ui::live_tick_step_for({.was_signed_in      = true,
	                              .still_signed_in    = false,
	                              .drawn_user         = 7,
	                              .drawn_capabilities = coach,
	                              .user_now           = 0,
	                              .capabilities_now   = 0}) == ui::live_tick_step::signed_out);
}

TEST_CASE("a tick finding the viewer demoted acts as a navigation to the same path", "[live]")
{
	// Review Focus 4: a coach demoted while on /admin/accounts is sent
	// through handle_path, which draws the ordinary 404 and the member area
	// without Admin, never another row.
	CHECK(ui::live_tick_step_for({.was_signed_in      = true,
	                              .still_signed_in    = true,
	                              .drawn_user         = 7,
	                              .drawn_capabilities = coach,
	                              .user_now           = 7,
	                              .capabilities_now   = mentor}) == ui::live_tick_step::navigate);
	// A grant given counts as a change too: the board draws the controls.
	CHECK(ui::live_tick_step_for({.was_signed_in      = true,
	                              .still_signed_in    = true,
	                              .drawn_user         = 7,
	                              .drawn_capabilities = mentor,
	                              .user_now           = 7,
	                              .capabilities_now   = coach}) == ui::live_tick_step::navigate);
	// Someone else now (never expected without a sign-in, but never drawn
	// over another member's screen either).
	CHECK(ui::live_tick_step_for({.was_signed_in      = true,
	                              .still_signed_in    = true,
	                              .drawn_user         = 7,
	                              .drawn_capabilities = coach,
	                              .user_now           = 8,
	                              .capabilities_now   = coach}) == ui::live_tick_step::navigate);
}

TEST_CASE("a tick with nothing changed about the viewer updates in place", "[live]")
{
	CHECK(ui::live_tick_step_for({.was_signed_in      = true,
	                              .still_signed_in    = true,
	                              .drawn_user         = 7,
	                              .drawn_capabilities = coach,
	                              .user_now           = 7,
	                              .capabilities_now   = coach}) == ui::live_tick_step::update);
}
