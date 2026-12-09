#pragma once

#include <string>

namespace auth
{
	// The page a tab was sent to /members from when its sign-in ended, and
	// whose sign-in it was (northtown_app's return path): carried with a
	// Google press through the finish step, which opens a new Wt session, so
	// the tab's return page is not lost on the way. Empty when there is none.
	struct tab_return
	{
		std::string path;
		long long   user_id{0};
	};

	// Where a Google sign-in as `user_id` lands: the tab's return page when
	// it is that account's and one this app could have been showing
	// (paths::is_return_path), else /members. (google_returns.cpp.)
	std::string landing_for(const tab_return& kept, long long user_id);
} // namespace auth
