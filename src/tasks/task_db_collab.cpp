// Part B's tables, on task_db's OWN session.
//
// A second translation unit, deliberately NOT a second class. task_db.cpp is
// already the largest file in src/tasks/ and Part B's seven tables would
// roughly double it — but a separate collab_db would mean a second
// Wt::Dbo::Session, and therefore a second connection to the one SQLite file
// every class in this application shares in production (src/main.cpp). The
// second connection could read, but its first write would need to promote a
// SHARED lock to RESERVED while the first connection held one, and SQLite
// refuses that promotion immediately rather than waiting out the busy
// timeout, because it is a guaranteed deadlock rather than a delay. See
// task_db::purge_assignments_for_user's header comment for the full
// mechanism. Splitting the file keeps every tasks write on one connection.

#include "task_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/WDateTime.h>

#include <algorithm>
#include <cctype>
#include <memory>

namespace tasks
{
	namespace
	{
		bool is_blank(const std::string& text)
		{
			return std::all_of(text.begin(), text.end(),
			                   [](unsigned char c) { return std::isspace(c) != 0; });
		}
	} // namespace

	void task_db::record_comment_event_locked(long long          comment_id,
	                                          long long          actor_id,
	                                          const std::string& event_type,
	                                          const std::string& old_body,
	                                          const std::string& new_body)
	{
		auto event         = std::make_unique<task_comment_event_record>();
		event->comment_id  = comment_id;
		event->actor_id    = actor_id;
		event->event_type  = event_type;
		event->old_body    = old_body;
		event->new_body    = new_body;
		event->occurred_at = Wt::WDateTime::currentDateTime();
		m_dbo.add(std::move(event));
	}

	comment_entry task_db::comment_from_locked(const Wt::Dbo::ptr<task_comment_record>& row)
	{
		comment_entry e;
		e.id         = row.id();
		e.task_id    = row->task_id;
		e.author_id  = row->author_id;
		e.body       = row->body;
		e.is_deleted = row->is_deleted;
		e.created_at = row->created_at;
		e.version    = row.version();

		auto mentions =
		  m_dbo.find<task_mention_record>().where("comment_id = ?").bind(row.id()).resultList();
		for(const auto& m: mentions)
		{
			e.mentioned_ids.push_back(m->user_id);
		}
		return e;
	}

	long long task_db::post_comment(long long task_id, long long author_id, const std::string& body)
	{
		if(is_blank(body))
		{
			return 0;
		}
		Wt::Dbo::Transaction t{m_dbo};

		// The task must exist. A comment on nothing is a row nothing can
		// ever render, and comments_for() would never return it.
		auto task = m_dbo.find<task_record>().where("id = ?").bind(task_id).resultValue();
		if(!task)
		{
			return 0;
		}

		auto comment        = std::make_unique<task_comment_record>();
		comment->task_id    = task_id;
		comment->author_id  = author_id;
		comment->body       = body;
		comment->created_at = Wt::WDateTime::currentDateTime();
		auto added          = m_dbo.add(std::move(comment));
		m_dbo.flush();
		const long long id = added.id();

		record_comment_event_locked(id, author_id, "posted", "", body);

		// Deliberately NOT touching `task` — see this function's header
		// comment. Mentions and the author's auto-watch are wired in by
		// Task 7, inside this same transaction.
		t.commit();
		return id;
	}

	std::vector<comment_entry> task_db::comments_for(long long task_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows = m_dbo.find<task_comment_record>()
		              .where("task_id = ?")
		              .bind(task_id)
		              .orderBy("id")
		              .resultList();
		std::vector<comment_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(comment_from_locked(row));
		}
		t.commit();
		return out;
	}

	std::expected<comment_entry, task_error> task_db::edit_comment(long long          comment_id,
	                                                               const std::string& body,
	                                                               int                expected_version,
	                                                               long long          actor_id)
	{
		if(is_blank(body))
		{
			return std::unexpected{task_error::not_found};
		}
		// The write lock before the version read, as update_task does.
		if(!m_conn->request_immediate_next_transaction())
		{
			return std::unexpected{task_error::nested_transaction};
		}
		Wt::Dbo::Transaction t{m_dbo};

		auto row = m_dbo.find<task_comment_record>().where("id = ?").bind(comment_id).resultValue();
		if(!row || row->is_deleted)
		{
			return std::unexpected{task_error::not_found};
		}
		if(row.version() != expected_version)
		{
			// Nothing written; the transaction rolls back when t goes out of
			// scope without commit().
			return std::unexpected{task_error::stale};
		}

		const std::string old_body = row->body;
		if(old_body == body)
		{
			// Same discipline as update_task after Task 1: nothing differs,
			// so write nothing — not the body, not an event, and therefore
			// not the version.
			auto unchanged = comment_from_locked(row);
			t.commit();
			unchanged.version = row.version();
			return unchanged;
		}

		// Temporary form only. Never bind row.modify() to a named local:
		// its mutator marks the row dirty in its destructor, and one
		// outliving commit() re-runs the UPDATE on the next query.
		row.modify()->body = body;
		record_comment_event_locked(comment_id, actor_id, "edited", old_body, body);

		m_dbo.flush();
		auto after = comment_from_locked(row);
		t.commit();
		after.version = row.version();
		return after;
	}

	bool task_db::delete_comment(long long comment_id, long long actor_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto row = m_dbo.find<task_comment_record>().where("id = ?").bind(comment_id).resultValue();
		if(!row || row->is_deleted)
		{
			return false;
		}
		const std::string old_body = row->body;
		row.modify()->is_deleted   = true;
		row.modify()->body         = "";
		record_comment_event_locked(comment_id, actor_id, "deleted", old_body, "");
		t.commit();
		return true;
	}

	std::vector<task_db::comment_event_entry> task_db::comment_events(long long comment_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows = m_dbo.find<task_comment_event_record>()
		              .where("comment_id = ?")
		              .bind(comment_id)
		              .orderBy("id")
		              .resultList();
		std::vector<comment_event_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(comment_event_entry{row->actor_id, row->event_type, row->old_body,
			                                  row->new_body, row->occurred_at});
		}
		t.commit();
		return out;
	}
} // namespace tasks
