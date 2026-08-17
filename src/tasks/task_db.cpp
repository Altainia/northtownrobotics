#include "task_db.hpp"

#include <Wt/Dbo/Transaction.h>

#include <iostream>
#include <memory>
#include <utility>

#include "db/migrator.hpp"

namespace tasks
{
	task_db::task_db(const std::string& db_path)
	{
		auto conn = std::make_unique<db::immediate_sqlite3>(db_path);
		m_conn    = conn.get();
		m_dbo.setConnection(std::move(conn));

		m_dbo.mapClass<task_record>("task");
		m_dbo.mapClass<task_type_record>("task_type");
		m_dbo.mapClass<task_assignee_record>("task_assignee");
		m_dbo.mapClass<task_event_record>("task_event");
		m_dbo.mapClass<task_field_change_record>("task_field_change");
		m_dbo.mapClass<task_settings_record>("task_settings");
		m_dbo.mapClass<task_settings_event_record>("task_settings_event");

		// db::migrator::run calls createTables() itself on a brand-new
		// database and stamps the baseline. Calling createTables() here first
		// would hide that, leaving the domain permanently at version 0 — see
		// content_db, user_db and revision_db, which all say the same.
		db::migrator::run(m_dbo, "tasks", {});
	}

	int task_db::schema_version()
	{
		Wt::Dbo::Transaction t{m_dbo};
		const auto           v = db::migrator::current_version(m_dbo, "tasks");
		t.commit();
		return v;
	}

	bool task_db::in_transaction() const { return m_conn->in_transaction(); }

	bool task_db::last_transaction_was_immediate() const
	{
		return m_conn->last_transaction_was_immediate();
	}

	task_entry task_db::entry_from_locked(const Wt::Dbo::ptr<task_record>& row)
	{
		task_entry e;
		e.id = row.id();
		// A board column is not authority the way a role is: user_db refuses
		// to render an account at all over an unparseable role, because
		// coercing it to a default would silently change what that person can
		// do. Here a wrong guess only misplaces a card, and a misplaced card
		// is visible and fixable from the board itself — a dropped one is
		// not. So the fallback stays, but it must not stay silent: logged
		// below, the same way user_db logs an unparseable role.
		const auto parsed_status = status_from_string(row->status_name);
		if(!parsed_status.has_value())
		{
			std::cerr << "tasks: task id " << row.id() << " has unparseable status '" << row->status_name
			          << "'; showing it as todo\n";
		}
		e.task_status  = parsed_status.value_or(status::todo);
		e.title        = row->title;
		e.description  = row->description;
		e.type_id      = row->type_id;
		e.start_date   = row->start_date;
		e.end_date     = row->end_date;
		e.sort_order   = row->sort_order;
		e.is_archived  = row->is_archived;
		e.version      = row.version();

		auto assignees = m_dbo.find<task_assignee_record>().where("task_id = ?").bind(row.id()).resultList();
		for(const auto& a: assignees)
		{
			e.assignee_ids.push_back(a->user_id);
		}
		return e;
	}

	std::optional<task_entry> task_db::find_task(long long id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 row = m_dbo.find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::nullopt;
		}
		auto entry = entry_from_locked(row);
		t.commit();
		return entry;
	}

	std::vector<task_entry> task_db::list_tasks(bool include_archived)
	{
		Wt::Dbo::Transaction t{m_dbo};

		// Ordered by sort_order then id. sort_order is advisory and ties are
		// broken by id, so two cards that raced into the same position still
		// render in a stable, reproducible order.
		auto query = m_dbo.find<task_record>();
		if(!include_archived)
		{
			query.where("is_archived = 0");
		}
		auto rows = query.orderBy("sort_order, id").resultList();

		std::vector<task_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(entry_from_locked(row));
		}
		t.commit();
		return out;
	}

	long long task_db::record_event_locked(long long          task_id,
	                                       long long          actor_id,
	                                       const std::string& event_type)
	{
		auto event         = std::make_unique<task_event_record>();
		event->task_id     = task_id;
		event->actor_id    = actor_id;
		event->event_type  = event_type;
		event->occurred_at = Wt::WDateTime::currentDateTime();
		return m_dbo.add(std::move(event)).id();
	}

	long long task_db::create_task(const create_fields& fields, long long actor_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto row         = std::make_unique<task_record>();
		row->status_name = std::string{to_string(fields.status)};
		row->title       = fields.title;
		row->description = fields.description;
		row->type_id     = fields.type_id;
		row->start_date  = fields.start_date;
		row->end_date    = fields.end_date;
		row->created_at  = Wt::WDateTime::currentDateTime();

		const auto p = m_dbo.add(std::move(row));
		// Session::flush() runs the pending INSERT so the auto-generated id is
		// populated on p; without it, id() reads the still-unset sentinel
		// because a flush otherwise only happens before a query or a commit —
		// see content_db::add_page, add_robot, add_sponsor and add_event,
		// which all carry this same comment.
		m_dbo.flush();
		const auto id = p.id();

		for(const auto user_id: fields.assignee_ids)
		{
			auto link     = std::make_unique<task_assignee_record>();
			link->task_id = id;
			link->user_id = user_id;
			m_dbo.add(std::move(link));
		}

		record_event_locked(id, actor_id, "created");

		t.commit();
		return id;
	}

	bool task_db::set_archived(long long id, bool archived, long long actor_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto row = m_dbo.find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return false;
		}
		row.modify()->is_archived = archived;
		record_event_locked(id, actor_id, archived ? "archived" : "unarchived");

		t.commit();
		return true;
	}

	std::vector<task_type_entry> task_db::list_types()
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows = m_dbo.find<task_type_record>().orderBy("name").resultList();

		std::vector<task_type_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(task_type_entry{row.id(), row->name, row->color});
		}
		t.commit();
		return out;
	}

	// Implemented in Task 4.
	std::vector<task_event_entry> task_db::events_for(long long) { return {}; }
	// Implemented in Task 5.
	settings_entry                task_db::settings() { return {}; }
} // namespace tasks
