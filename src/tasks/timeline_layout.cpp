#include "tasks/timeline_layout.hpp"

#include <algorithm>

namespace tasks
{
	Wt::WDate week_start(const Wt::WDate& today)
	{
		return today.addDays(-(today.dayOfWeek() - 1));
	}

	Wt::WDate today_in(const std::chrono::time_zone* zone, std::chrono::sys_seconds now)
	{
		namespace chr                   = std::chrono;
		const auto                local = zone != nullptr
		                                    ? chr::local_days{chr::floor<chr::days>(zone->to_local(now).time_since_epoch())}
		                                    : chr::local_days{chr::floor<chr::days>(now.time_since_epoch())};
		const chr::year_month_day ymd{local};
		return Wt::WDate{static_cast<int>(ymd.year()), static_cast<int>(static_cast<unsigned>(ymd.month())),
		                 static_cast<int>(static_cast<unsigned>(ymd.day()))};
	}

	Wt::WDate today_in(const std::chrono::time_zone* zone)
	{
		return today_in(zone, std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
	}

	bool timeline_matches(const task_entry& task, const timeline_filter& filter, long long viewer_id)
	{
		const auto holds = [&](long long id) {
			return std::ranges::find(task.assignee_ids, id) != task.assignee_ids.end();
		};
		switch(filter.who)
		{
		case timeline_filter::mine:
			return holds(viewer_id);
		case timeline_filter::unassigned:
			return task.assignee_ids.empty();
		case timeline_filter::person:
			return holds(filter.person_id);
		case timeline_filter::all:
			break;
		}
		return true;
	}

	timeline_layout layout_timeline(const std::vector<task_entry>& tasks, const std::vector<task_type_entry>& types,
	                                const Wt::WDate& window_start, int days, const timeline_filter& filter,
	                                long long viewer_id, const Wt::WDate& today)
	{
		timeline_layout out;
		const Wt::WDate window_end = window_start.addDays(days - 1);

		if(today.isValid() && today >= window_start && today <= window_end)
		{
			out.today_column = window_start.daysTo(today);
		}

		// One group per type in the given order, then "No type".
		for(const auto& type: types)
		{
			timeline_group group;
			group.type_id = type.id;
			group.name    = type.name;
			group.color   = is_valid_type_color(type.color) ? type.color : std::string{default_bar_color};
			out.groups.push_back(std::move(group));
		}
		timeline_group none;
		none.name  = "No type";
		none.color = std::string{default_bar_color};
		out.groups.push_back(std::move(none));

		for(const auto& task: tasks)
		{
			if(!timeline_matches(task, filter, viewer_id))
			{
				continue;
			}
			// A half-dated task has nothing to draw a bar between.
			if(!task.start_date.isValid() || !task.end_date.isValid())
			{
				++out.undated;
				continue;
			}
			// A task stored with its end before its start (the forms refuse
			// one now; an older one may remain) is drawn between the two, never
			// with a negative span.
			const auto first = std::min(task.start_date, task.end_date);
			const auto last  = std::max(task.start_date, task.end_date);
			if(last < window_start || first > window_end)
			{
				continue;
			}

			const auto clamped_start = std::max(first, window_start);
			const auto clamped_end   = std::min(last, window_end);

			timeline_row row;
			row.task_id       = task.id;
			row.title         = task.title;
			row.start         = window_start.daysTo(clamped_start);
			row.span          = clamped_start.daysTo(clamped_end) + 1;
			row.clipped_start = first < window_start;
			row.clipped_end   = last > window_end;
			row.real_start    = first;
			row.real_end      = last;

			auto target = std::ranges::find_if(
			  out.groups, [&](const timeline_group& g) { return g.type_id.has_value() && *g.type_id == task.type_id; });
			if(target == out.groups.end())
			{
				target = out.groups.end() - 1; // No type
			}
			target->rows.push_back(std::move(row));
		}

		for(auto& group: out.groups)
		{
			std::ranges::stable_sort(group.rows, [](const timeline_row& a, const timeline_row& b) {
				if(a.real_start != b.real_start)
				{
					return a.real_start < b.real_start;
				}
				return a.title < b.title;
			});
		}
		std::erase_if(out.groups, [](const timeline_group& g) { return g.rows.empty(); });
		return out;
	}
} // namespace tasks
