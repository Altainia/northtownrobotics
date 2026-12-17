// A task's checklists, on task_db's own session: a third translation unit of
// the one class, for task_db_collab.cpp's reason (one connection for every
// tasks write). Each checklist and each item is a row of its own
// (task_checklist, task_checklist_item; tasks version 3), so a tick is a
// write of one row and never the task's version.

#include "task_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/WDateTime.h>

#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace tasks
{
	namespace
	{
		checklist_item_entry to_item_entry(const Wt::Dbo::ptr<task_checklist_item_record>& row)
		{
			checklist_item_entry out;
			out.id           = row.id();
			out.checklist_id = row->checklist_id;
			out.text         = row->text;
			out.checked      = row->is_checked;
			out.checked_by   = row->checked_by;
			out.checked_at   = row->checked_at;
			return out;
		}
	} // namespace

	std::vector<checklist_entry> task_db::checklists_for(long long task_id)
	{
		Wt::Dbo::Transaction t{dbo()};

		std::vector<checklist_entry>     out;
		std::map<long long, std::size_t> index_of;
		for(const auto& row: dbo()
		                       .find<task_checklist_record>()
		                       .where("task_id = ?")
		                       .bind(task_id)
		                       .orderBy("sort_order, id")
		                       .resultList())
		{
			index_of[row.id()] = out.size();
			out.push_back(checklist_entry{.id = row.id(), .task_id = row->task_id, .name = row->name, .items = {}});
		}
		if(!out.empty())
		{
			for(const auto& row: dbo()
			                       .find<task_checklist_item_record>()
			                       .where("task_id = ?")
			                       .bind(task_id)
			                       .orderBy("sort_order, id")
			                       .resultList())
			{
				const auto found = index_of.find(row->checklist_id);
				if(found != index_of.end())
				{
					out[found->second].items.push_back(to_item_entry(row));
				}
			}
		}
		t.commit();
		return out;
	}

	std::map<long long, checklist_total> task_db::checklist_totals()
	{
		using row = std::tuple<long long, int, int>;
		Wt::Dbo::Transaction t{dbo()};

		std::map<long long, checklist_total> out;
		for(const auto& [task_id, done, total]:
		    dbo()
		      // Through the item's checklist, on the same task, so an item whose
		      // checklist is gone or another task's is counted nowhere, as
		      // checklists_for draws it nowhere.
		      .query<row>("select i.task_id, sum(case when i.is_checked then 1 else 0 end), count(*) "
		                  "from task_checklist_item i "
		                  "join task_checklist c on c.id = i.checklist_id and c.task_id = i.task_id "
		                  "join task t on t.id = i.task_id")
		      .where("t.is_archived = 0")
		      .groupBy("i.task_id")
		      .resultList())
		{
			out[task_id] = checklist_total{.done = done, .total = total};
		}
		t.commit();
		return out;
	}

	std::map<long long, std::string> task_db::checklist_text()
	{
		Wt::Dbo::Transaction t{dbo()};

		// Each checklist's lines, its name first, then its task's.
		std::map<long long, std::vector<std::string>> lines_of;
		std::vector<std::tuple<long long, long long>> order; // (task, checklist) in drawing order
		// Only checklists whose task is there, and only items of a checklist
		// on their own task, as checklists_for draws them.
		using checklist_row = std::tuple<long long, long long, std::string>;
		for(const auto& [id, task_id, name]:
		    dbo()
		      .query<checklist_row>(
		        "select c.id, c.task_id, c.name from task_checklist c join task t on t.id = c.task_id")
		      .orderBy("c.task_id, c.sort_order, c.id")
		      .resultList())
		{
			lines_of[id].push_back(name);
			order.emplace_back(task_id, id);
		}
		std::map<long long, long long> task_of;
		for(const auto& [task_id, checklist_id]: order)
		{
			task_of[checklist_id] = task_id;
		}
		for(const auto& row:
		    dbo().find<task_checklist_item_record>().orderBy("checklist_id, sort_order, id").resultList())
		{
			const auto found = lines_of.find(row->checklist_id);
			if(found != lines_of.end() && task_of[row->checklist_id] == row->task_id)
			{
				found->second.push_back(row->text);
			}
		}
		t.commit();

		std::map<long long, std::string> out;
		for(const auto& [task_id, checklist_id]: order)
		{
			auto& text = out[task_id];
			for(const auto& line: lines_of[checklist_id])
			{
				if(!text.empty())
				{
					text += '\n';
				}
				text += line;
			}
		}
		return out;
	}
} // namespace tasks
