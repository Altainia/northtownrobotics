// A task's checklists, on task_db's own session: a third translation unit of
// the one class, for task_db_collab.cpp's reason (one connection for every
// tasks write). Each checklist and each item is a row of its own
// (task_checklist, task_checklist_item; tasks version 3), so a tick is a
// write of one row and never the task's version.

#include "task_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/WDateTime.h>

#include <algorithm>
#include <iostream>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "list_placement.hpp"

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
	// ---- Writes ----

	namespace
	{
		using checklist_ptr = Wt::Dbo::ptr<task_checklist_record>;
		using item_ptr      = Wt::Dbo::ptr<task_checklist_item_record>;

		std::vector<checklist_ptr> checklists_of_locked(Wt::Dbo::Session& s, long long task_id)
		{
			std::vector<checklist_ptr> out;
			for(const auto& row: s.find<task_checklist_record>()
			                       .where("task_id = ?")
			                       .bind(task_id)
			                       .orderBy("sort_order, id")
			                       .resultList())
			{
				out.push_back(row);
			}
			return out;
		}

		// A checklist's own items: of that checklist and on its task.
		std::vector<item_ptr> items_of_locked(Wt::Dbo::Session& s, const checklist_ptr& checklist)
		{
			std::vector<item_ptr> out;
			for(const auto& row: s.find<task_checklist_item_record>()
			                       .where("checklist_id = ? and task_id = ?")
			                       .bind(checklist.id())
			                       .bind(checklist->task_id)
			                       .orderBy("sort_order, id")
			                       .resultList())
			{
				out.push_back(row);
			}
			return out;
		}

		checklist_ptr find_checklist_locked(Wt::Dbo::Session& s, long long id)
		{
			return s.find<task_checklist_record>().where("id = ?").bind(id).resultValue();
		}

		// The item and its checklist, both null when the item is gone or is
		// not an item of a checklist on its own task.
		std::pair<item_ptr, checklist_ptr> find_item_locked(Wt::Dbo::Session& s, long long id)
		{
			auto item = s.find<task_checklist_item_record>().where("id = ?").bind(id).resultValue();
			if(!item)
			{
				return {};
			}
			auto checklist = find_checklist_locked(s, item->checklist_id);
			if(!checklist || checklist->task_id != item->task_id)
			{
				return {};
			}
			return {item, checklist};
		}

		// Rewrites sort_order 0…N-1 in `order`, only where it differs.
		// Answers whether any row changed.
		template<class Ptr>
		bool renumber_locked(const std::vector<Ptr>& rows, const std::vector<long long>& order)
		{
			bool changed = false;
			for(std::size_t i = 0; i < order.size(); ++i)
			{
				const auto found = std::ranges::find_if(rows, [&](const Ptr& p) { return p.id() == order[i]; });
				if(found != rows.end() && (*found)->sort_order != static_cast<int>(i))
				{
					found->modify()->sort_order = static_cast<int>(i);
					changed                     = true;
				}
			}
			return changed;
		}

		template<class Ptr>
		std::vector<long long> ids_of(const std::vector<Ptr>& rows)
		{
			std::vector<long long> out;
			for(const auto& row: rows)
			{
				out.push_back(row.id());
			}
			return out;
		}

		int next_sort_order(const auto& rows)
		{
			int next = 0;
			for(const auto& row: rows)
			{
				next = std::max(next, row->sort_order + 1);
			}
			return next;
		}

		// Sets the tick as set_ticked would; answers whether it wrote.
		bool tick_locked(item_ptr& item, bool ticked, long long actor_id)
		{
			if(item->is_checked == ticked)
			{
				return false;
			}
			auto row        = item.modify();
			row->is_checked = ticked;
			row->checked_by = ticked ? actor_id : 0;
			row->checked_at = ticked ? Wt::WDateTime::currentDateTime() : Wt::WDateTime{};
			return true;
		}

		item_ptr add_item_locked(Wt::Dbo::Session& s, const checklist_ptr& checklist, const std::string& text,
		                         int sort_order)
		{
			auto item          = std::make_unique<task_checklist_item_record>();
			item->checklist_id = checklist.id();
			item->task_id      = checklist->task_id;
			item->text         = text;
			item->sort_order   = sort_order;
			return s.add(std::move(item));
		}
	} // namespace

	template<class T>
	std::expected<T, checklist_error> task_db::checklist_write(
	  std::string_view what, const std::function<std::expected<T, checklist_error>(bool& wrote)>& body)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{checklist_error::nested_transaction};
		}
		try
		{
			bool wrote  = false;
			auto result = body(wrote);
			if(!result)
			{
				guard->rollback();
				return result;
			}
			dbo().flush();
			guard->commit();
			if(wrote)
			{
				raise_board_revision();
			}
			return result;
		}
		catch(const Wt::Dbo::Exception& e)
		{
			std::cerr << "task_db: " << what << " failed: " << e.what() << "\n";
			guard->rollback();
			return std::unexpected{checklist_error::failed};
		}
	}

	std::optional<checklist_error> task_db::checklist_task_refusal_locked(long long task_id)
	{
		const auto task = dbo().find<task_record>().where("id = ?").bind(task_id).resultValue();
		if(!task)
		{
			return checklist_error::not_found;
		}
		if(task->is_archived)
		{
			return checklist_error::archived;
		}
		if(review_of_locked(task_id).has_value())
		{
			return checklist_error::review_locked;
		}
		return std::nullopt;
	}

	std::expected<long long, checklist_error> task_db::add_checklist(long long task_id, const std::string& name,
	                                                                 long long actor_id)
	{
		return checklist_write<long long>(
		  "add_checklist", [&](bool& wrote) -> std::expected<long long, checklist_error> {
			  if(const auto refused = checklist_task_refusal_locked(task_id))
			  {
				  return std::unexpected{*refused};
			  }
			  const auto clean = checklist_name_from(name);
			  if(!clean)
			  {
				  return std::unexpected{clean.error()};
			  }
			  const auto existing = checklists_of_locked(dbo(), task_id);
			  if(existing.size() >= checklists_per_task_max)
			  {
				  return std::unexpected{checklist_error::too_many_checklists};
			  }
			  auto row        = std::make_unique<task_checklist_record>();
			  row->task_id    = task_id;
			  row->name       = *clean;
			  row->sort_order = next_sort_order(existing);
			  const auto p    = dbo().add(std::move(row));
			  dbo().flush();
			  record_changes_locked(record_event_locked(task_id, actor_id, "checklist_added"),
			                        {field_change_entry{"checklist", "", *clean}});
			  wrote = true;
			  return p.id();
		  });
	}

	std::expected<void, checklist_error> task_db::rename_checklist(long long          checklist_id,
	                                                               const std::string& drawn_name,
	                                                               const std::string& name, long long actor_id)
	{
		return checklist_write<void>("rename_checklist", [&](bool& wrote) -> std::expected<void, checklist_error> {
			auto checklist = find_checklist_locked(dbo(), checklist_id);
			if(!checklist)
			{
				return std::unexpected{checklist_error::stale};
			}
			if(const auto refused = checklist_task_refusal_locked(checklist->task_id))
			{
				return std::unexpected{*refused};
			}
			if(checklist->name != drawn_name)
			{
				return std::unexpected{checklist_error::stale};
			}
			const auto clean = checklist_name_from(name);
			if(!clean)
			{
				return std::unexpected{clean.error()};
			}
			if(*clean == checklist->name)
			{
				return {};
			}
			const std::string old    = checklist->name;
			checklist.modify()->name = *clean;
			dbo().flush();
			record_changes_locked(record_event_locked(checklist->task_id, actor_id, "checklist_renamed"),
			                      {field_change_entry{"checklist", old, *clean}});
			wrote = true;
			return {};
		});
	}

	std::expected<int, checklist_error> task_db::delete_checklist(long long          checklist_id,
	                                                              const std::string& drawn_name,
	                                                              std::size_t drawn_items, long long actor_id)
	{
		return checklist_write<int>("delete_checklist", [&](bool& wrote) -> std::expected<int, checklist_error> {
			auto checklist = find_checklist_locked(dbo(), checklist_id);
			if(!checklist)
			{
				return std::unexpected{checklist_error::stale};
			}
			const long long task_id = checklist->task_id;
			if(const auto refused = checklist_task_refusal_locked(task_id))
			{
				return std::unexpected{*refused};
			}
			const std::string name  = checklist->name;
			const auto        items = items_of_locked(dbo(), checklist).size();
			// What the question named: a rename or an item added or removed
			// since is not what was confirmed.
			if(name != drawn_name || items != drawn_items)
			{
				return std::unexpected{checklist_error::stale};
			}
			const int count = static_cast<int>(items);
			// Every row naming the checklist, a stray one on another task
			// included, so nothing is left pointing at a deleted id.
			dbo().execute("delete from task_checklist_item where checklist_id = ?").bind(checklist_id);
			checklist.remove();
			dbo().flush();
			record_changes_locked(
			  record_event_locked(task_id, actor_id, "checklist_deleted"),
			  {field_change_entry{"checklist", name, ""}, field_change_entry{"items", std::to_string(count), ""}});
			wrote = true;
			return count;
		});
	}

	std::expected<void, checklist_error> task_db::move_checklist(long long checklist_id, std::size_t index,
	                                                             const std::vector<long long>& drawn)
	{
		return checklist_write<void>("move_checklist", [&](bool& wrote) -> std::expected<void, checklist_error> {
			auto checklist = find_checklist_locked(dbo(), checklist_id);
			if(!checklist)
			{
				return std::unexpected{checklist_error::stale};
			}
			if(const auto refused = checklist_task_refusal_locked(checklist->task_id))
			{
				return std::unexpected{*refused};
			}
			const auto rows  = checklists_of_locked(dbo(), checklist->task_id);
			const auto order = list_order::place_in_list(ids_of(rows), drawn, checklist_id, index);
			if(!order)
			{
				return std::unexpected{checklist_error::stale};
			}
			wrote = renumber_locked(rows, *order);
			return {};
		});
	}

	std::expected<std::vector<long long>, checklist_error> task_db::add_items(long long checklist_id,
	                                                                          const std::vector<std::string>& lines)
	{
		using result = std::expected<std::vector<long long>, checklist_error>;
		return checklist_write<std::vector<long long>>("add_items", [&](bool& wrote) -> result {
			auto checklist = find_checklist_locked(dbo(), checklist_id);
			if(!checklist)
			{
				return std::unexpected{checklist_error::stale};
			}
			if(const auto refused = checklist_task_refusal_locked(checklist->task_id))
			{
				return std::unexpected{*refused};
			}
			if(lines.empty())
			{
				return std::unexpected{checklist_error::blank_item};
			}
			std::vector<std::string> clean;
			for(const auto& line: lines)
			{
				auto text = checklist_item_from(line);
				if(!text)
				{
					return std::unexpected{text.error()};
				}
				clean.push_back(std::move(*text));
			}
			const auto existing = items_of_locked(dbo(), checklist);
			if(existing.size() + clean.size() > items_per_checklist_max)
			{
				return std::unexpected{checklist_error::too_many_items};
			}
			int                   next = next_sort_order(existing);
			std::vector<item_ptr> added;
			for(const auto& text: clean)
			{
				added.push_back(add_item_locked(dbo(), checklist, text, next++));
			}
			dbo().flush();
			wrote = true;
			return ids_of(added);
		});
	}

	std::expected<void, checklist_error> task_db::edit_item(long long item_id, const std::string& drawn_text,
	                                                        const std::string& text)
	{
		return checklist_write<void>("edit_item", [&](bool& wrote) -> std::expected<void, checklist_error> {
			auto [item, checklist] = find_item_locked(dbo(), item_id);
			if(!item)
			{
				return std::unexpected{checklist_error::stale};
			}
			if(const auto refused = checklist_task_refusal_locked(checklist->task_id))
			{
				return std::unexpected{*refused};
			}
			if(item->text != drawn_text)
			{
				return std::unexpected{checklist_error::stale};
			}
			const auto clean = checklist_item_from(text);
			if(!clean)
			{
				return std::unexpected{clean.error()};
			}
			if(*clean != item->text)
			{
				item.modify()->text = *clean;
				wrote               = true;
			}
			return {};
		});
	}

	std::expected<void, checklist_error> task_db::delete_item(long long item_id, const std::string& drawn_text)
	{
		return checklist_write<void>("delete_item", [&](bool& wrote) -> std::expected<void, checklist_error> {
			auto [item, checklist] = find_item_locked(dbo(), item_id);
			if(!item)
			{
				return std::unexpected{checklist_error::stale};
			}
			if(const auto refused = checklist_task_refusal_locked(checklist->task_id))
			{
				return std::unexpected{*refused};
			}
			if(item->text != drawn_text)
			{
				return std::unexpected{checklist_error::stale};
			}
			item.remove();
			wrote = true;
			return {};
		});
	}

	std::expected<void, checklist_error> task_db::move_item(long long item_id, std::size_t index,
	                                                        const std::vector<long long>& drawn)
	{
		return checklist_write<void>("move_item", [&](bool& wrote) -> std::expected<void, checklist_error> {
			auto [item, checklist] = find_item_locked(dbo(), item_id);
			if(!item)
			{
				return std::unexpected{checklist_error::stale};
			}
			if(const auto refused = checklist_task_refusal_locked(checklist->task_id))
			{
				return std::unexpected{*refused};
			}
			const auto rows  = items_of_locked(dbo(), checklist);
			const auto order = list_order::place_in_list(ids_of(rows), drawn, item_id, index);
			if(!order)
			{
				return std::unexpected{checklist_error::stale};
			}
			wrote = renumber_locked(rows, *order);
			return {};
		});
	}

	std::expected<void, checklist_error> task_db::set_ticked(long long item_id, bool ticked, long long actor_id)
	{
		return checklist_write<void>("set_ticked", [&](bool& wrote) -> std::expected<void, checklist_error> {
			auto [item, checklist] = find_item_locked(dbo(), item_id);
			if(!item)
			{
				return std::unexpected{checklist_error::stale};
			}
			if(const auto refused = checklist_task_refusal_locked(checklist->task_id))
			{
				return std::unexpected{*refused};
			}
			wrote = tick_locked(item, ticked, actor_id);
			return {};
		});
	}

	std::expected<tick_batch, checklist_error> task_db::apply_ticks(long long                       checklist_id,
	                                                                const std::vector<tick_change>& changes,
	                                                                long long                       actor_id)
	{
		return checklist_write<tick_batch>(
		  "apply_ticks", [&](bool& wrote) -> std::expected<tick_batch, checklist_error> {
			  auto checklist = find_checklist_locked(dbo(), checklist_id);
			  if(!checklist)
			  {
				  return std::unexpected{checklist_error::stale};
			  }
			  if(const auto refused = checklist_task_refusal_locked(checklist->task_id))
			  {
				  return std::unexpected{*refused};
			  }
			  auto       rows = items_of_locked(dbo(), checklist);
			  tick_batch out;
			  for(const auto& change: changes)
			  {
				  const auto found =
				    std::ranges::find_if(rows, [&](const item_ptr& p) { return p.id() == change.item_id; });
				  if(found == rows.end())
				  {
					  ++out.gone;
					  continue;
				  }
				  if(tick_locked(*found, change.ticked, actor_id))
				  {
					  wrote = true;
				  }
				  ++out.applied;
			  }
			  return out;
		  });
	}

	std::expected<int, checklist_error> task_db::uncheck_all(long long checklist_id)
	{
		return checklist_write<int>("uncheck_all", [&](bool& wrote) -> std::expected<int, checklist_error> {
			auto checklist = find_checklist_locked(dbo(), checklist_id);
			if(!checklist)
			{
				return std::unexpected{checklist_error::stale};
			}
			if(const auto refused = checklist_task_refusal_locked(checklist->task_id))
			{
				return std::unexpected{*refused};
			}
			int count = 0;
			for(auto& item: items_of_locked(dbo(), checklist))
			{
				if(tick_locked(item, false, 0))
				{
					++count;
				}
			}
			wrote = count > 0;
			return count;
		});
	}

	void task_db::copy_checklists_locked(long long source_task_id, long long target_task_id)
	{
		int next = next_sort_order(checklists_of_locked(dbo(), target_task_id));
		for(const auto& source: checklists_of_locked(dbo(), source_task_id))
		{
			auto row        = std::make_unique<task_checklist_record>();
			row->task_id    = target_task_id;
			row->name       = source->name;
			row->sort_order = next++;
			const auto copy = dbo().add(std::move(row));
			dbo().flush();
			int order = 0;
			for(const auto& item: items_of_locked(dbo(), source))
			{
				// Unticked, whoever ticked the source's.
				add_item_locked(dbo(), copy, item->text, order++);
			}
		}
		dbo().flush();
	}

	std::expected<void, checklist_error> task_db::copy_checklists(long long source_task_id, long long target_task_id)
	{
		return checklist_write<void>("copy_checklists", [&](bool& wrote) -> std::expected<void, checklist_error> {
			// An archived (or review) source is copyable: only the target is written.
			if(!dbo().find<task_record>().where("id = ?").bind(source_task_id).resultValue())
			{
				return std::unexpected{checklist_error::not_found};
			}
			if(const auto refused = checklist_task_refusal_locked(target_task_id))
			{
				return std::unexpected{*refused};
			}
			const auto copied = checklists_of_locked(dbo(), source_task_id).size();
			if(checklists_of_locked(dbo(), target_task_id).size() + copied > checklists_per_task_max)
			{
				return std::unexpected{checklist_error::too_many_checklists};
			}
			copy_checklists_locked(source_task_id, target_task_id);
			wrote = copied > 0;
			return {};
		});
	}
} // namespace tasks
