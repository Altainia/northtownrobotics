#include "contact_db.hpp"

#include "db/immediate_transaction.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <iostream>
#include <memory>
#include <tuple>

#include "db/collect.hpp"
#include "db/migrator.hpp"
#include "db/open.hpp"

namespace
{
	// Version 2's table, generated rather than written, exactly as tasks'
	// blocker_creation_sql() is: a fresh database gets contact_read from
	// createTables() and an upgraded one from this, and both come from the
	// same generator, so they cannot disagree. The in-memory connection only
	// tells Dbo the dialect; it never touches the real file.
	std::string read_mark_creation_sql()
	{
		Wt::Dbo::Session scratch;
		scratch.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(":memory:"));
		scratch.mapClass<contact_read_record>("contact_read");
		return scratch.tableCreationSql();
	}

	// The contact domain's first real migration. Every deployed northtown.db
	// is stamped "contact" = 1 and holds only contact_submission, so
	// migrator::run skips createTables() for it and applies this.
	std::vector<db::migrator::migration> contact_migrations()
	{
		return {db::migrator::migration{
		  2, "Inbox: per-person read marks (contact_read)", [](Wt::Dbo::Session& session) {
			  // Guarded on sqlite_master, as tasks version 4 is: a new table,
			  // so the only collision is this migration meeting a table it
			  // already made, which SQLite answers with an error rather than
			  // a no-op.
			  const auto already =
			    session
			      .query<int>("select count(*) from sqlite_master where type = 'table' "
			                  "and name = 'contact_read'")
			      .resultValue();
			  if(already == 0)
			  {
				  session.execute(read_mark_creation_sql());
			  }
		  }}};
	}

	contact_submission_entry to_entry(const Wt::Dbo::ptr<contact_submission_record>& row)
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
		return entry;
	}

	// "New to this person": unhandled, and no read mark of theirs. Handled
	// wins over read — a message someone dealt with is new to nobody,
	// including whoever handled it without opening it.
	constexpr const char* new_for_condition =
	  "handled = ? and not exists (select 1 from contact_read r "
	  "where r.submission_id = contact_submission.id and r.user_id = ?)";
} // namespace

contact_db::contact_db(const std::string& db_path)
{
	auto conn = std::make_unique<db::immediate_sqlite3>(db_path);
	m_conn    = conn.get();
	db::open_domain(
	  m_dbo, std::move(conn), "contact",
	  [](Wt::Dbo::Session& session) {
		  session.mapClass<contact_submission_record>("contact_submission");
		  session.mapClass<contact_read_record>("contact_read");
	  },
	  contact_migrations());

	// Outside the migration, as tasks' indexes are: a fresh database and an
	// upgraded one both gain it the same way. It is what makes mark_read's
	// INSERT OR IGNORE idempotent, so it is not optional; but it is guarded
	// rather than left to throw because contact_db is constructed once per
	// session, and an exception here would fail every visitor. The only way
	// it can fail is duplicate rows already present, which the log says how
	// to clear.
	try
	{
		Wt::Dbo::Transaction t{m_dbo};
		m_dbo.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_contact_read_user_submission ON contact_read "
		              "(user_id, submission_id)");
		t.commit();
	}
	catch(const Wt::Dbo::Exception& e)
	{
		std::cerr << "contact: could not create the contact_read uniqueness index -- this database "
		             "likely already holds duplicate (user_id, submission_id) rows; delete the "
		             "duplicates, then restart so the index can be created. Original error: "
		          << e.what() << "\n";
	}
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

	return to_entry(r);
}

std::size_t contact_db::submission_count()
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto n = m_dbo.query<long long>("select count(*) from contact_submission").resultValue();
	t.commit();
	return static_cast<std::size_t>(n);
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

	return db::collect(query.resultList(), to_entry);
}

std::size_t contact_db::unhandled_count()
{
	Wt::Dbo::Transaction transaction{m_dbo};
	return static_cast<std::size_t>(
	  m_dbo.find<contact_submission_record>().where("handled = ?").bind(false).resultList().size());
}

bool contact_db::set_handled(long long id, bool handled)
{
	db::read_then_write transaction{*m_conn, m_dbo}; // find, then write: the write lock first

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
	db::read_then_write transaction{*m_conn, m_dbo}; // find, then write: the write lock first

	Wt::Dbo::ptr<contact_submission_record> row = m_dbo.find<contact_submission_record>().where("id = ?").bind(id);
	if(!row)
	{
		return false;
	}
	// A hard delete. This is the same takedown logic applied to the same kind
	// of request as every other person-identifying record on the site. Its
	// read marks go in the same transaction, so a takedown leaves no row that
	// names the message, and a crash cannot strand marks pointing at nothing.
	m_dbo.execute("delete from contact_read where submission_id = ?").bind(id);
	row.remove();
	return true;
}

void contact_db::mark_read(long long submission_id, long long user_id)
{
	Wt::Dbo::Transaction transaction{m_dbo};
	m_dbo
	  .execute("insert or ignore into contact_read (version, user_id, submission_id, read_at) "
	           "values (0, ?, ?, ?)")
	  .bind(user_id)
	  .bind(submission_id)
	  .bind(Wt::WDateTime::currentDateTime());
	transaction.commit();
}

std::size_t contact_db::new_count_for(long long user_id)
{
	Wt::Dbo::Transaction transaction{m_dbo};
	const auto           n = m_dbo
	                 .query<long long>(std::string{"select count(*) from contact_submission where "} +
	                                   new_for_condition)
	                 .bind(false)
	                 .bind(user_id)
	                 .resultValue();
	transaction.commit();
	return static_cast<std::size_t>(n);
}

std::vector<contact_notice> contact_db::newest_new_for(long long user_id, std::size_t limit)
{
	using row = std::tuple<long long, std::string, std::string, Wt::WDateTime>;
	Wt::Dbo::Transaction transaction{m_dbo};
	auto                 query = m_dbo.query<row>("select id, name, subject, received_at from contact_submission")
	                .where(new_for_condition)
	                .bind(false)
	                .bind(user_id)
	                .orderBy("received_at desc, id desc")
	                .limit(static_cast<int>(limit));
	return db::collect(query.resultList(), [](const row& r) {
		return contact_notice{
		  .id = std::get<0>(r), .sender = std::get<1>(r), .subject = std::get<2>(r), .received_at = std::get<3>(r)};
	});
}

bool contact_db::is_read_by(long long submission_id, long long user_id)
{
	++m_read_mark_reads;
	Wt::Dbo::Transaction transaction{m_dbo};
	const auto           n = m_dbo
	                 .query<int>("select count(*) from contact_read where submission_id = ? and user_id = ?")
	                 .bind(submission_id)
	                 .bind(user_id)
	                 .resultValue();
	transaction.commit();
	return n > 0;
}

std::unordered_set<long long> contact_db::read_among(long long user_id, std::span<const long long> submission_ids)
{
	std::unordered_set<long long> read;
	if(submission_ids.empty())
	{
		return read;
	}
	++m_read_mark_reads;
	const std::unordered_set<long long> listed{submission_ids.begin(), submission_ids.end()};
	Wt::Dbo::Transaction transaction{m_dbo};
	const Wt::Dbo::collection<long long> rows =
	  m_dbo.query<long long>("select submission_id from contact_read where user_id = ?").bind(user_id);
	for(const long long id: rows)
	{
		if(listed.contains(id))
		{
			read.insert(id);
		}
	}
	transaction.commit();
	return read;
}

void contact_db::purge_reads_of(long long user_id, Wt::Dbo::Session& session)
{
	session.execute("delete from contact_read where user_id = ?").bind(user_id);
}
