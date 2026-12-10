#pragma once

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <Wt/WDate.h>

#include "tasks/task.hpp"
#include "tasks/tasks_routes.hpp"

namespace tasks
{
	// A neutral fallback so every bar still draws something when its task has
	// no type, or a type deleted out from under it, or a stored color that
	// is_valid_type_color refuses.
	inline constexpr std::string_view default_bar_color = "#94a3b8";

	// Monday of the week containing `today`, in this codebase's ISO
	// convention (WDate::dayOfWeek() is 1=Monday..7=Sunday).
	Wt::WDate week_start(const Wt::WDate& today);

	// Today's date in `zone` (UTC when null). The two-argument form is the
	// pure core: `now` is passed in so a test can pin the instant.
	Wt::WDate today_in(const std::chrono::time_zone* zone, std::chrono::sys_seconds now);
	Wt::WDate today_in(const std::chrono::time_zone* zone);

	struct timeline_row
	{
		long long   task_id{0};
		std::string title;
		int         start{0}; // columns, 0-based
		int         span{1};  // at least 1
		bool        clipped_start{false};
		bool        clipped_end{false};
		Wt::WDate   real_start;
		Wt::WDate   real_end;
	};

	struct timeline_group
	{
		std::optional<long long>  type_id; // nullopt: "No type"
		std::string               name;
		std::string               color; // validated, or default_bar_color
		std::vector<timeline_row> rows;  // by start date, then title
	};

	struct timeline_layout
	{
		std::vector<timeline_group> groups;
		std::size_t                 undated{0};
		std::optional<int>          today_column;
	};

	bool timeline_matches(const task_entry& task, const timeline_filter& filter, long long viewer_id);

	timeline_layout layout_timeline(const std::vector<task_entry>& tasks, const std::vector<task_type_entry>& types,
	                                const Wt::WDate& window_start, int days, const timeline_filter& filter,
	                                long long viewer_id, const Wt::WDate& today);
} // namespace tasks
