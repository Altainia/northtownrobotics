#include "widgets/live_access.hpp"

#include "admin/admin_routes.hpp"
#include "attendance/attendance_routes.hpp"
#include "auth/capability.hpp"
#include "paths.hpp"
#include "tasks/tasks_routes.hpp"

namespace ui
{
	namespace
	{
		bool at_or_under(std::string_view path, std::string_view root)
		{
			return path == root || (path.starts_with(root) && path.size() > root.size() && path[root.size()] == '/');
		}

		bool holds(const auth::session_data& s, auth::capability c)
		{
			return s.logged_in && auth::can(s.capabilities, c);
		}

		// The task routes' own gates (tasks_shell.cpp's render_tasks_screen
		// over tasks::permissions_for): the board for use_task_board, Board
		// settings and its type pages for manage_tasks, the new-task and
		// archive pages for whoever may create or archive. Everything else
		// under /tasks is the board's gate alone; what a page draws for a
		// lesser permission (a Save, an Archive item) is checked at its press.
		route_verdict tasks_verdict(std::string_view path, const auth::session_data& s)
		{
			if(!holds(s, auth::capability::use_task_board))
			{
				return {};
			}
			const bool manages = holds(s, auth::capability::manage_tasks);
			if(at_or_under(path, "/tasks/settings"))
			{
				return {.opens = manages};
			}
			if(tasks::new_task_route_from(path).has_value() || tasks::archive_task_id_from_path(path) != 0)
			{
				return {.opens = manages || holds(s, auth::capability::create_tasks)};
			}
			return {.opens = true};
		}
	} // namespace

	route_verdict route_verdict_for(std::string_view path, const auth::session_data& s)
	{
		if(at_or_under(path, paths::accounts_path))
		{
			return {.opens = holds(s, auth::capability::manage_users)};
		}
		if(at_or_under(path, paths::admin_path))
		{
			// /admin itself is the dashboard for a drafter and a redirect to
			// the photo tray for an uploader: which one is the variant. Any
			// other admin path is open or not.
			const auto access = admin::access_of(s);
			return {.opens   = admin::may_open(access, path),
			        .variant = path == paths::admin_path ? static_cast<int>(access) : 0};
		}
		if(at_or_under(path, paths::tasks_path))
		{
			return tasks_verdict(path, s);
		}
		if(at_or_under(path, paths::notifications_path))
		{
			return {.opens = holds(s, auth::capability::use_task_board)};
		}
		if(at_or_under(path, paths::documents_path) || at_or_under(path, "/account"))
		{
			return {.opens = s.logged_in};
		}
		if(at_or_under(path, paths::attendance_path))
		{
			const auto route = attendance::parse_route(path);
			if(route.kind == attendance::screen_kind::terminals)
			{
				return {.opens = s.logged_in && s.user_role == auth::role::admin};
			}
			const auto decision = attendance::decide(route, s);
			return {.opens    = decision.what == attendance::decision::kind::render,
			        .variant  = static_cast<int>(decision.what),
			        .redirect = decision.redirect_to};
		}
		if(at_or_under(path, paths::members_path))
		{
			return {.opens = true, .variant = s.logged_in ? 1 : 0};
		}
		// A claim, a verification and a robot are public. A content page is
		// public too, but one unpublished (or titled with a NEEDS-INPUT
		// marker) opens only for administer_site.
		if(at_or_under(path, "/claim") || at_or_under(path, "/verify") || at_or_under(path, "/robots"))
		{
			return {.opens = true};
		}
		return {.opens = true, .variant = holds(s, auth::capability::administer_site) ? 1 : 0};
	}

	member_area_shape member_area_shape_of(const auth::session_data& s)
	{
		if(!s.logged_in)
		{
			return {};
		}
		member_area_shape shape;
		shape.documents = true;
		shape.tasks     = holds(s, auth::capability::use_task_board);
		if(attendance::may_view_team(s))
		{
			shape.attendance = member_area_shape::attendance_link::team;
		}
		else if(s.user_role == auth::role::student)
		{
			shape.attendance = member_area_shape::attendance_link::own_record;
		}
		shape.admin      = admin::access_of(s) != admin::admin_access::none;
		shape.mail       = holds(s, auth::capability::administer_site);
		shape.bell       = true;
		shape.bell_tasks = shape.tasks;
		return shape;
	}
} // namespace ui
