#pragma once

#include <string>

#include "role.hpp"

namespace auth
{
	// What one browser session knows about who is using it. Capabilities are
	// derived from the role at load time rather than stored, so a role change
	// cannot leave a stale capability set behind in the database.
	struct session_data
	{
		bool           logged_in{false};
		long long      user_id{0};
		std::string    username;
		std::string    display_name;
		role           user_role{role::student};
		capability_set capabilities{0};
	};
} // namespace auth
