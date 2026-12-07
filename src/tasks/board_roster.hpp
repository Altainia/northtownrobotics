#pragma once

#include <vector>

#include "auth/capability.hpp"
#include "auth/user_db.hpp"
#include "tasks/mentions.hpp"

namespace tasks
{
	// Who a mention can reach, read now: every account holding use_task_board,
	// as `viewer_id` may read them (display names, never usernames:
	// list_users_with_capability withholds those). The one source for what a
	// posted comment, a comment edit and an archive reason are parsed against
	// (parse_mentions) and for the names their fields suggest
	// (mention_names_json). Read at each use, never kept: whoever lost the
	// board since is not in it.
	//
	// Header-only so that every target linking a caller (the comment thread,
	// the archive form) has it without one more source file in its list.
	inline std::vector<roster_entry> board_roster(auth::user_db& users, long long viewer_id)
	{
		std::vector<roster_entry> roster;
		for(const auto& holder:
		    users.list_users_with_capability(auth::actor::user(viewer_id), auth::capability::use_task_board))
		{
			roster.push_back(roster_entry{holder.id, holder.display_name});
		}
		return roster;
	}
} // namespace tasks
