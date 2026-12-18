#include "widgets/live_access.hpp"

#include "admin/admin_routes.hpp"
#include "admin/review_access.hpp"
#include "attendance/attendance_routes.hpp"
#include "auth/capability.hpp"
#include "paths.hpp"
#include "tasks/permissions.hpp"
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

		// The task routes' own gates (tasks_shell.cpp's render_tasks_screen),
		// from tasks::permissions_for itself: the board for view_board, Board
		// settings and its type pages for manage_settings, the new-task page
		// for create_tasks, an archive page for archive_tasks, a copy page for
		// create_tasks, a review's
		// comment route for admin::may_view_changes. The variant is the bits
		// the board and the task page draw controls by, so a viewer who lost
		// one is drawn again without it; may_view_changes only on the comment
		// route, the one screen that opens by it, so a drafting grant given or
		// taken never redraws the board or a task page. Those
		// three never depend on Board settings' toggles, so the defaults
		// stand in for the stored settings.
		route_verdict tasks_verdict(std::string_view path, const auth::session_data& s)
		{
			const auto p = tasks::permissions_for(s.logged_in ? s.capabilities : 0, tasks::settings_entry{});
			if(!p.view_board)
			{
				return {};
			}
			const bool comment = tasks::task_comment_route_from(path).has_value();
			const bool changes = comment && admin::may_view_changes(s);
			const int  variant =
			  (p.manage_settings ? 1 : 0) | (p.create_tasks ? 2 : 0) | (p.archive_tasks ? 4 : 0) | (changes ? 8 : 0);
			bool opens = true;
			if(at_or_under(path, "/tasks/settings"))
			{
				opens = p.manage_settings;
			}
			else if(tasks::new_task_route_from(path).has_value())
			{
				opens = p.create_tasks;
			}
			else if(tasks::archive_task_id_from_path(path) != 0)
			{
				opens = p.archive_tasks;
			}
			else if(tasks::copy_task_id_from_path(path) != 0)
			{
				opens = p.create_tasks;
			}
			else if(comment)
			{
				opens = changes;
			}
			return {.opens = opens, .variant = variant};
		}
	} // namespace

	route_verdict route_verdict_for(std::string_view path, const auth::session_data& s)
	{
		// Every admin screen is drawn by the viewer's admin access (its tab
		// bar, a coach's controls, a drafter's withheld images; /admin itself
		// the dashboard or a redirect to the photo tray): the variant.
		if(at_or_under(path, paths::accounts_path))
		{
			return {.opens = holds(s, auth::capability::manage_users), .variant = static_cast<int>(admin::access_of(s))};
		}
		if(at_or_under(path, paths::admin_path))
		{
			const auto access = admin::access_of(s);
			return {.opens = admin::may_open(access, path), .variant = static_cast<int>(access)};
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
