#include "mail/mail_queue.hpp"

#include <Wt/Dbo/Query.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>

#include "db/collect.hpp"
#include "db/immediate_transaction.hpp"
#include "db/migrator.hpp"
#include "db/open.hpp"

namespace mail
{
	namespace
	{
		std::string to_token(message_kind kind)
		{
			return kind == message_kind::immediate ? "immediate" : "digest";
		}

		message_kind kind_from_token(const std::string& token)
		{
			// Anything unrecognised reads as `digest`, the slower and more
			// cautious lane: a row whose kind was corrupted must not be
			// promoted into the one that sends at once.
			return token == "immediate" ? message_kind::immediate : message_kind::digest;
		}

		queued_message to_entry(const Wt::Dbo::ptr<email_message_record>& row)
		{
			queued_message e;
			e.id           = row.id();
			e.msg.to       = row->recipient;
			e.msg.subject  = row->subject;
			e.msg.body     = row->body;
			e.msg.kind     = kind_from_token(row->kind);
			e.attempts     = row->attempts;
			e.queued_at    = row->queued_at;
			e.last_error   = row->last_error;
			e.failed       = row->failed;
			return e;
		}
	} // namespace

	queue::queue(const std::string& db_path)
	{
		auto conn = std::make_unique<db::immediate_sqlite3>(db_path);
		m_conn    = conn.get();
		db::open_domain(m_dbo, std::move(conn), "email", [](Wt::Dbo::Session& session) {
			session.mapClass<email_message_record>("email_message");
			session.mapClass<digest_watermark_record>("email_digest_watermark");
		});
	}

	int queue::schema_version() { return db::migrator::current_version(m_dbo, "email"); }

	long long queue::add_message(const message& m)
	{
		auto r       = std::make_unique<email_message_record>();
		r->recipient = m.to;
		r->subject   = m.subject;
		r->body      = m.body;
		r->kind      = to_token(m.kind);
		r->queued_at = Wt::WDateTime::currentDateTime();
		auto added   = m_dbo.add(std::move(r));
		m_dbo.flush();
		return added.id();
	}

	void queue::write_watermark(const std::string& recipient, const Wt::WDateTime& when)
	{
		auto row = m_dbo.find<digest_watermark_record>().where("recipient = ?").bind(recipient).resultValue();
		if(!row)
		{
			auto fresh       = std::make_unique<digest_watermark_record>();
			fresh->recipient = recipient;
			row              = m_dbo.add(std::move(fresh));
		}
		row.modify()->sent_through = when;
		m_dbo.flush();
	}

	void queue::forget_rolled_back_writes()
	{
		// Wt::Dbo's rollback puts a modified or removed row that was already
		// persisted back on the session's to-flush list, still holding the
		// change that was refused (MetaDbo::doTransactionDone). The next
		// transaction on this long-lived session would write it without being
		// asked: a watermark advanced for a digest that was never queued
		// (which silently drops it), an attempt counted twice, a row deleted
		// or redacted by some later, unrelated write. Every write here that
		// can throw calls this before rethrowing. Rereading discards those
		// changes; a new row was pruned already.
		m_dbo.rereadAll();
	}

	void enqueue_on(Wt::Dbo::Session& session, const message& m)
	{
		// The columns email_message_record maps, plus Wt::Dbo's own version;
		// the defaults are add_message's (no attempt, no error, not failed).
		session
		  .execute("insert into \"email_message\" (\"version\", \"recipient\", \"subject\", \"body\", "
		           "\"kind\", \"attempts\", \"queued_at\", \"last_error\", \"failed\") "
		           "values (0, ?, ?, ?, ?, 0, ?, '', ?)")
		  .bind(m.to)
		  .bind(m.subject)
		  .bind(m.body)
		  .bind(to_token(m.kind))
		  .bind(Wt::WDateTime::currentDateTime())
		  .bind(false);
	}

	long long queue::enqueue(const message& m)
	{
		Wt::Dbo::Transaction t{m_dbo};
		const long long      id = add_message(m);
		t.commit();
		return id;
	}

	long long queue::enqueue_digest(const message& m, const std::string& watermark_key, const Wt::WDateTime& when)
	{
		try
		{
			db::read_then_write t{*m_conn, m_dbo}; // the watermark is a find, then a write
			const long long     id = add_message(m);
			write_watermark(watermark_key, when);
			t.commit();
			return id;
		}
		catch(...)
		{
			forget_rolled_back_writes();
			throw;
		}
	}

	std::vector<queued_message> queue::pending(int limit)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows = m_dbo.find<email_message_record>()
		              .where("failed = ?")
		              .bind(false)
		              .orderBy("id")
		              .limit(limit)
		              .resultList();

		auto out = db::collect(rows, [](const auto& row) { return to_entry(row); });
		t.commit();
		return out;
	}

	void queue::mark_sent(long long id)
	{
		try
		{
			db::read_then_write t{*m_conn, m_dbo}; // find, then write: the write lock first
			auto row = m_dbo.find<email_message_record>().where("id = ?").bind(id).resultValue();
			if(row)
			{
				row.remove();
			}
			t.commit();
		}
		catch(...)
		{
			forget_rolled_back_writes();
			throw;
		}
	}

	void queue::mark_attempt_failed(long long id, const std::string& error)
	{
		try
		{
			db::read_then_write t{*m_conn, m_dbo}; // find, then write: the write lock first
			auto row = m_dbo.find<email_message_record>().where("id = ?").bind(id).resultValue();
			if(row)
			{
				row.modify()->attempts   = row->attempts + 1;
				row.modify()->last_error = error;
			}
			t.commit();
		}
		catch(...)
		{
			forget_rolled_back_writes();
			throw;
		}
	}

	void queue::mark_permanently_failed(long long id, const std::string& error)
	{
		try
		{
			db::read_then_write t{*m_conn, m_dbo}; // find, then write: the write lock first
			auto row = m_dbo.find<email_message_record>().where("id = ?").bind(id).resultValue();
			if(row)
			{
				row.modify()->attempts   = row->attempts + 1;
				row.modify()->last_error = error;
				row.modify()->failed     = true;
				// The redaction. What stays is enough to say "mail to this address
				// is not working"; what goes is whatever the message carried.
				row.modify()->body       = "";
			}
			t.commit();
		}
		catch(...)
		{
			forget_rolled_back_writes();
			throw;
		}
	}

	std::vector<queued_message> queue::failures()
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows =
		  m_dbo.find<email_message_record>().where("failed = ?").bind(true).orderBy("id").resultList();

		auto out = db::collect(rows, [](const auto& row) { return to_entry(row); });
		t.commit();
		return out;
	}

	std::optional<Wt::WDateTime> queue::digest_watermark(const std::string& recipient)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 row =
		  m_dbo.find<digest_watermark_record>().where("recipient = ?").bind(recipient).resultValue();
		std::optional<Wt::WDateTime> out;
		if(row)
		{
			out = row->sent_through;
		}
		t.commit();
		return out;
	}

	void queue::set_digest_watermark(const std::string& recipient, const Wt::WDateTime& when)
	{
		try
		{
			db::read_then_write t{*m_conn, m_dbo}; // find, then write: the write lock first
			write_watermark(recipient, when);
			t.commit();
		}
		catch(...)
		{
			forget_rolled_back_writes();
			throw;
		}
	}
} // namespace mail
