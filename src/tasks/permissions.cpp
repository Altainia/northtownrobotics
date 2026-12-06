#include "permissions.hpp"

namespace tasks
{
	permissions permissions_for(auth::capability_set held, const settings_entry& settings)
	{
		permissions p;

		if(!auth::can(held, auth::capability::use_task_board))
		{
			// Not even view_board. Routing turns this into the site's 404.
			return p;
		}

		p.view_board = true;

		const bool manages = auth::can(held, auth::capability::manage_tasks);
		if(manages)
		{
			p.move_cards             = true;
			p.self_assign_unassigned = true;
			p.self_assign_assigned   = true;
			p.abandon                = true;
			p.edit_details           = true;
			p.reassign               = true;
			p.create_tasks           = true;
			p.archive_tasks          = true;
			p.manage_settings        = true;
			p.take_down_attachments  = true;
			return p;
		}

		// A member. Each toggle governs exactly one permission.
		p.move_cards             = settings.allow_member_move_columns;
		p.self_assign_unassigned = settings.allow_self_assign_unassigned;
		p.self_assign_assigned   = settings.allow_self_assign_assigned;
		p.abandon                = settings.allow_abandon;
		p.edit_details           = settings.allow_member_edit_details;

		// Never a member's at any toggle setting. These are what manage_tasks
		// is for; a toggle that could grant one would make the capability
		// meaningless.
		p.reassign        = false;
		p.create_tasks    = false;
		p.archive_tasks   = false;
		p.manage_settings = false;

		// The per-person create_tasks grant (a captain): creating, assigning,
		// archiving and editing any task, which a toggle never subtracts, as
		// it never subtracts from a coach. Settings and takedowns stay
		// manage_tasks's alone.
		if(auth::can(held, auth::capability::create_tasks))
		{
			p.create_tasks  = true;
			p.archive_tasks = true;
			p.reassign      = true;
			p.edit_details  = true;
		}

		// Not merely ungoverned by a toggle -- there is no toggle for it at
		// all, deliberately. See permissions.hpp.
		p.take_down_attachments = false;

		return p;
	}
} // namespace tasks
