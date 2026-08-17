#include "contact_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>

#include "db/migrator.hpp"

contact_db::contact_db(const std::string& db_path)
{
	m_dbo.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
	m_dbo.mapClass<contact_submission_record>("contact_submission");

	// db::migrator::run calls session.createTables() itself on a brand-new
	// database and stamps the baseline version. Calling createTables() here
	// first would hide that, leaving the domain permanently at version 0.
	db::migrator::run(m_dbo, "contact", {});
}

long long contact_db::record(const contact_submission_entry& entry)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 r = std::make_unique<contact_submission_record>();
	r->name                = entry.name;
	r->email               = entry.email;
	r->subject             = entry.subject;
	r->body                = entry.body;
	r->received_at         = entry.received_at;
	r->source_ip           = entry.source_ip;
	r->handled             = false;
	const auto p           = m_dbo.add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p. Without it, id() returns the unset sentinel: Dbo only
	// flushes automatically before a query or a commit, and neither has
	// happened yet inside this transaction.
	m_dbo.flush();
	return p.id();
}

std::optional<contact_submission_entry> contact_db::find(long long id)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           r = m_dbo.find<contact_submission_record>().where("id = ?").bind(id).resultValue();
	if(!r)
	{
		return std::nullopt;
	}

	contact_submission_entry entry;
	entry.id          = r.id();
	entry.name        = r->name;
	entry.email       = r->email;
	entry.subject     = r->subject;
	entry.body        = r->body;
	entry.received_at = r->received_at;
	entry.source_ip   = r->source_ip;
	entry.handled     = r->handled;
	return entry;
}

std::size_t contact_db::submission_count()
{
	Wt::Dbo::Transaction t{m_dbo};
	return static_cast<std::size_t>(m_dbo.find<contact_submission_record>().resultList().size());
}

std::vector<contact_submission_entry> contact_db::list_submissions(bool unhandled_only)
{
	Wt::Dbo::Transaction transaction{m_dbo};

	auto query = m_dbo.find<contact_submission_record>();
	if(unhandled_only)
	{
		query.where("handled = ?").bind(false);
	}
	// Descending id as the tie-break, not as the sort: two submissions can
	// share a received_at (the column has second resolution and a bot can
	// submit twice inside one), and an unstable order makes a list that
	// reshuffles between two loads of the same page.
	query.orderBy("received_at desc, id desc");

	std::vector<contact_submission_entry> out;
	for(const auto& row: query.resultList())
	{
		contact_submission_entry entry;
		entry.id          = row.id();
		entry.name        = row->name;
		entry.email       = row->email;
		entry.subject     = row->subject;
		entry.body        = row->body;
		entry.received_at = row->received_at;
		entry.source_ip   = row->source_ip;
		entry.handled     = row->handled;
		out.push_back(std::move(entry));
	}
	return out;
}

std::size_t contact_db::unhandled_count()
{
	Wt::Dbo::Transaction transaction{m_dbo};
	return static_cast<std::size_t>(
	  m_dbo.find<contact_submission_record>().where("handled = ?").bind(false).resultList().size());
}

bool contact_db::set_handled(long long id, bool handled)
{
	Wt::Dbo::Transaction transaction{m_dbo};

	Wt::Dbo::ptr<contact_submission_record> row = m_dbo.find<contact_submission_record>().where("id = ?").bind(id);
	if(!row)
	{
		return false;
	}
	row.modify()->handled = handled;
	return true;
}

bool contact_db::remove_submission(long long id)
{
	Wt::Dbo::Transaction transaction{m_dbo};

	Wt::Dbo::ptr<contact_submission_record> row = m_dbo.find<contact_submission_record>().where("id = ?").bind(id);
	if(!row)
	{
		return false;
	}
	// A hard delete. This is the same takedown logic applied to the same kind
	// of request as every other person-identifying record on the site.
	row.remove();
	return true;
}
