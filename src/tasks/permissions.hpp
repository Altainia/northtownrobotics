#pragma once

#include "auth/capability.hpp"
#include "task.hpp"

namespace tasks
{
	// What the board lets one person do, right now.
	//
	// A struct of bools rather than a bitfield: every consumer asks about one
	// named thing, and a named member is what makes a widget's guard readable
	// at the call site.
	struct permissions
	{
		bool view_board{false};
		bool move_cards{false};
		bool self_assign_unassigned{false};
		bool self_assign_assigned{false};
		bool abandon{false};
		bool edit_details{false};
		bool reassign{false};
		bool create_tasks{false};
		bool archive_tasks{false};
		bool manage_settings{false};

		// Removing a task attachment through /admin/media/tasks. Unlike
		// every other permission here it is NOT subject to the board's
		// toggles: a takedown deletes a student's photograph from disk
		// permanently -- no soft delete and no undo, unlike a comment --
		// so it is a coach's judgement, and no setting makes it a
		// student's.
		bool take_down_attachments{false};

		friend bool operator==(const permissions&, const permissions&) = default;
	};

	// The one place capabilities and settings combine.
	//
	// Toggles only ever SUBTRACT, and only from someone lacking manage_tasks.
	// A coach is never governed by them, and neither are the four a
	// create_tasks grant gives (create_tasks, archive_tasks, reassign,
	// edit_details).
	//
	// It is a pure function so the rules can be pinned by a table-driven test
	// rather than audited by reading four widgets. Callers must re-derive at
	// WRITE time, not trust a value derived at render time: a board rendered
	// before a coach tightened the toggles must not act under the old rules.
	permissions permissions_for(auth::capability_set held, const settings_entry& settings);
} // namespace tasks
