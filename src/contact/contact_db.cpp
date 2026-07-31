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
