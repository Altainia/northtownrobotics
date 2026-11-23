#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>

#include "paths.hpp"

namespace tasks
{
	enum class screen
	{
		board,
		timeline,
		notifications,
		archive,
		settings,
	};

	struct screen_info
	{
		screen           id;
		std::string_view path;
		std::string_view label;
		// The settings screen is the only one a member may not reach. The
		// shell filters its sub-nav on this, because a nav link to something
		// that 404s is worse than no link — the same rule admin_routes.hpp's
		// `implemented` flag encodes.
		bool             requires_manage;
	};

	inline constexpr std::array<screen_info, 5> tasks_screens{{
	  {screen::board, "/tasks", "Board", false},
	  {screen::timeline, "/tasks/timeline", "Timeline", false},
	  // requires_manage is false: every board user has notifications. The
	  // sub-nav link carries the unread count as real text, added by
	  // tasks_shell.cpp, because a bare numeric badge says nothing to a
	  // screen reader.
	  {screen::notifications, "/tasks/notifications", "Notifications", false},
	  // requires_manage is false: archiving is a coach's write, but LOOKING
	  // at what was archived is not. A member who watched a card vanish from
	  // the board needs somewhere to find it, exactly as the timeline and the
	  // per-field history are already visible to everyone. The screen carries
	  // no write controls at all — the Archive/Unarchive button lives on the
	  // editor, gated on archive_tasks.
	  {screen::archive, "/tasks/archive", "Archive", false},
	  {screen::settings, "/tasks/settings", "Settings", true},
	}};

	// Exact match only, resolved BEFORE any task id. Screen names are never
	// numeric and ids always are, so the two can never collide.
	constexpr const screen_info* find_screen(std::string_view path)
	{
		const auto found = std::ranges::find(tasks_screens, path, &screen_info::path);
		return found == tasks_screens.end() ? nullptr : &*found;
	}

	// The task id in "/tasks/<id>", or 0 for anything that is not exactly
	// that. 0 is the rejection value and never a valid id.
	//
	// Deliberately strict. Coercing an unparseable segment would route
	// "/tasks/settings-oops" to task 0 and render an editor for nothing;
	// std::stoll would do exactly that for "42x", and throw for the rest.
	constexpr long long task_id_from_path(std::string_view path)
	{
		if(!path.starts_with(paths::tasks_prefix))
		{
			return 0;
		}
		const auto rest = path.substr(paths::tasks_prefix.size());
		if(rest.empty() || rest.find('/') != std::string_view::npos)
		{
			return 0;
		}
		for(const char c: rest)
		{
			if(c < '0' || c > '9')
			{
				return 0;
			}
		}

		long long  value  = 0;
		const auto result = std::from_chars(rest.data(), rest.data() + rest.size(), value);
		if(result.ec != std::errc{} || result.ptr != rest.data() + rest.size())
		{
			return 0;
		}
		return value > 0 ? value : 0;
	}
} // namespace tasks
