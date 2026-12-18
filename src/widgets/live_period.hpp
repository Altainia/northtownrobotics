#pragma once

#include <charconv>
#include <optional>
#include <string>
#include <string_view>

#include "paths.hpp"
#include "tasks/tasks_routes.hpp"
#include "text.hpp"

namespace ui
{
	// How often a signed-in tab ticks (resources/js/live_updates.js; spec
	// 2026-12-15-dynamic-updates-design.md, "The tick"), in milliseconds,
	// written on <html data-live-period> by northtown_app.
	inline constexpr int live_period_fast_ms = 5000;
	inline constexpr int live_period_slow_ms = 60000;

	// The test-only ceiling's bounds: NORTHTOWN_E2E_LIVE_PERIOD_MS outside
	// them is refused.
	inline constexpr int live_ceiling_min_ms = 500;
	inline constexpr int live_ceiling_max_ms = live_period_slow_ms * 10;

	inline constexpr std::string_view live_period_variable = "NORTHTOWN_E2E_LIVE_PERIOD_MS";

	// Whether `path` is the account list (/admin/accounts, its role chips and
	// its search), the paths admin::parse_account_filter accepts after the
	// prefix: nothing, or /role/… or /find/…. Not Create account or an
	// account's Manage page. A malformed filter is the 404, which has nothing
	// to tick for; it only ticks a little sooner.
	inline bool is_account_list_path(std::string_view path)
	{
		if(!path.starts_with(paths::accounts_path))
		{
			return false;
		}
		const auto rest = path.substr(paths::accounts_path.size());
		return rest.empty() || rest.starts_with("/role/") || rest.starts_with("/find/");
	}

	// 5000 on the task board (every path tasks::board_filter_from accepts:
	// the board, its filters and its search, /find/<q>; never the timeline,
	// the archive (searched or not) or Board settings), on a task page (/tasks/<id> and its "Comment on this change"
	// path, whose checklists update in place; never /tasks/<id>/archive) and
	// on the account list, 60000 on every other page
	// while signed in, 0 (no tick) signed out. Pure; the test-only ceiling
	// is the caller's (live_period_with_ceiling).
	inline int live_period_ms(std::string_view internal_path, bool signed_in)
	{
		if(!signed_in)
		{
			return 0;
		}
		if(tasks::board_filter_from(internal_path).has_value() || tasks::task_id_from_path(internal_path) != 0 ||
		   tasks::task_comment_route_from(internal_path).has_value() || is_account_list_path(internal_path))
		{
			return live_period_fast_ms;
		}
		return live_period_slow_ms;
	}

	// The period with NORTHTOWN_E2E_LIVE_PERIOD_MS's ceiling applied (0 for
	// none): never longer than the ceiling, and never a tick for a tab with
	// no period.
	inline int live_period_with_ceiling(int period_ms, int ceiling_ms)
	{
		if(period_ms <= 0 || ceiling_ms <= 0)
		{
			return period_ms;
		}
		return period_ms < ceiling_ms ? period_ms : ceiling_ms;
	}

	struct live_period_ceiling
	{
		int                        ceiling_ms{0};
		std::optional<std::string> message;
	};

	// NORTHTOWN_E2E_LIVE_PERIOD_MS, read once by main.cpp: unset or blank is
	// no ceiling and says nothing; a whole number of milliseconds from
	// live_ceiling_min_ms to live_ceiling_max_ms is the ceiling, said on
	// stderr as test-only (the e2e suite's, like NORTHTOWN_E2E_GOOGLE_BASE,
	// never set in production); anything else is refused, said as a warning,
	// and the ordinary periods stand. Honoured only beside
	// NORTHTOWN_SIGNIN_MAX_PER_HOUR (`sign_in_cap`, its raw value), which the
	// e2e suite always sets and production never does: alone, it is ignored
	// and said.
	inline live_period_ceiling resolve_live_period_ceiling(const char* configured, const char* sign_in_cap)
	{
		if(configured == nullptr || text::is_blank(configured))
		{
			return {};
		}
		if(sign_in_cap == nullptr || text::is_blank(sign_in_cap))
		{
			return {0, "warning: " + std::string{live_period_variable} +
			             " is set without NORTHTOWN_SIGNIN_MAX_PER_HOUR, so it is ignored: it is the e2e "
			             "suite's (test-only); ticking at the ordinary periods"};
		}
		const std::string_view text_value = text::trim(std::string_view{configured});
		int                    value      = 0;
		const auto [end, error] = std::from_chars(text_value.data(), text_value.data() + text_value.size(), value);
		if(error != std::errc{} || end != text_value.data() + text_value.size() || value < live_ceiling_min_ms ||
		   value > live_ceiling_max_ms)
		{
			return {0, "warning: " + std::string{live_period_variable} + "='" + std::string{text_value} +
			             "' is not a whole number of milliseconds from " + std::to_string(live_ceiling_min_ms) + " to " +
			             std::to_string(live_ceiling_max_ms) + "; ticking at the ordinary periods"};
		}
		return {value, "live update period held to at most " + std::to_string(value) + " ms by " +
		                 std::string{live_period_variable} + " (test-only; must not be set in production)"};
	}
} // namespace ui
