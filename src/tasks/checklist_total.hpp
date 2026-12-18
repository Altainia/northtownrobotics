#pragma once

namespace tasks
{
	// A task's checklist items, ticked and in all, over every checklist it
	// has: the board card's "☑ 3/8" (task_db::checklist_totals). Its own
	// header, included by task.hpp, so checklist_rules.hpp stays free of Wt.
	struct checklist_total
	{
		int done{0};
		int total{0};

		friend bool operator==(const checklist_total&, const checklist_total&) = default;
	};
} // namespace tasks
