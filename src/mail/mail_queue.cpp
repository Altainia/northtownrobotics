#include "mail/mail_queue.hpp"

#include <Wt/Dbo/Query.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>

#include "db/migrator.hpp"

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
		m_dbo.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
		m_dbo.mapClass<email_message_record>("email_message");
		m_dbo.mapClass<digest_watermark_record>("email_digest_watermark");

		// An empty migration list: this domain is new, so every database that
		// has it gets it from createTables(). db::migrator::run calls that
		// itself on a brand-new database and stamps the baseline — calling
		// createTables() here first would hide that and leave the domain
		// permanently at version 0, exactly as contact_db's comment records.
		db::migrator::run(m_dbo, "email", {});
	}

	int queue::schema_version() { return db::migrator::current_version(m_dbo, "email"); }

	long long queue::enqueue(const message& m)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto r        = std::make_unique<email_message_record>();
		r->recipient  = m.to;
		r->subject    = m.subject;
		r->body       = m.body;
		r->kind       = to_token(m.kind);
		r->queued_at  = Wt::WDateTime::currentDateTime();
		auto added    = m_dbo.add(std::move(r));
		m_dbo.flush();
		const long long id = added.id();

		t.commit();
		return id;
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

		std::vector<queued_message> out;
		for(const auto& row: rows)
		{
			out.push_back(to_entry(row));
		}
		t.commit();
		return out;
	}

	void queue::mark_sent(long long id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto row = m_dbo.find<email_message_record>().where("id = ?").bind(id).resultValue();
		if(row)
		{
			row.remove();
		}
		t.commit();
	}

	void queue::mark_attempt_failed(long long id, const std::string& error)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto row = m_dbo.find<email_message_record>().where("id = ?").bind(id).resultValue();
		if(row)
		{
			row.modify()->attempts   = row->attempts + 1;
			row.modify()->last_error = error;
		}
		t.commit();
	}

	void queue::mark_permanently_failed(long long id, const std::string& error)
	{
		Wt::Dbo::Transaction t{m_dbo};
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

	std::vector<queued_message> queue::failures()
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows =
		  m_dbo.find<email_message_record>().where("failed = ?").bind(true).orderBy("id").resultList();

		std::vector<queued_message> out;
		for(const auto& row: rows)
		{
			out.push_back(to_entry(row));
		}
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
		Wt::Dbo::Transaction t{m_dbo};
		auto                 row =
		  m_dbo.find<digest_watermark_record>().where("recipient = ?").bind(recipient).resultValue();
		if(!row)
		{
			auto fresh      = std::make_unique<digest_watermark_record>();
			fresh->recipient = recipient;
			row              = m_dbo.add(std::move(fresh));
		}
		row.modify()->sent_through = when;
		t.commit();
	}
} // namespace mail
