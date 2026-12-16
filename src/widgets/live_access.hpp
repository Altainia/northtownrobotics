#pragma once

#include <string>
#include <string_view>

#include "auth/session_data.hpp"

namespace ui
{
	// What a tick compares to decide what to redraw when the viewer's
	// capabilities changed since the page was drawn (spec
	// 2026-12-15-dynamic-updates-design.md, "The tick", and Task 1's fix
	// round): the route's own answer for the current path, and the member
	// area's links. A grant that changes neither (a coach toggling "Changing
	// their own name") redraws nothing, so a comment typed on a task page,
	// an open quick look and the focus all stay.

	// The route's answer for `path` under `session`, as handle_path's
	// try_*_path gates give it: whether the viewer may open it, and for a
	// route whose screen is chosen by the viewer's access (/admin, an
	// attendance redirect, a content page an administrator may preview) which
	// variant they get. Two verdicts that differ mean a navigation to the same
	// path would draw something else.
	struct route_verdict
	{
		bool        opens{false};
		int         variant{0};
		std::string redirect;

		bool operator==(const route_verdict&) const = default;
	};

	route_verdict route_verdict_for(std::string_view path, const auth::session_data& session);

	// What northtown_app::populate_member_area draws for `session`: it reads
	// these fields and nothing else, so a session with the same shape gets
	// the same member area.
	struct member_area_shape
	{
		enum class attendance_link
		{
			none,
			// The coach table (attendance::may_view_team).
			team,
			// A student's own record.
			own_record,
		};

		bool            documents{false};
		bool            tasks{false};
		attendance_link attendance{attendance_link::none};
		bool            admin{false};
		bool            mail{false};
		// tasks::session_wants_notification_badge's rule: every signed-in role.
		bool bell{false};
		// The bell's task half (its task_board flag): use_task_board.
		bool bell_tasks{false};

		bool operator==(const member_area_shape&) const = default;
	};

	member_area_shape member_area_shape_of(const auth::session_data& session);
} // namespace ui
