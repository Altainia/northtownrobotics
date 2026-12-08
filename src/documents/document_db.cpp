#include "document_db.hpp"

#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Transaction.h>

#include <algorithm>
#include <iostream>
#include <map>
#include <memory>
#include <string_view>
#include <tuple>

#include "db/collect.hpp"
#include "db/immediate_transaction.hpp"
#include "db/open.hpp"
#include "text.hpp"

namespace documents
{
	namespace
	{
		heading_entry to_heading(const Wt::Dbo::ptr<heading_record>& row)
		{
			return {.id = row.id(), .title = row->title, .position = row->position};
		}

		document_entry to_document(const Wt::Dbo::ptr<document_record>& row)
		{
			document_entry d;
			d.id           = row.id();
			d.heading_id   = row->heading_id;
			d.title        = row->title;
			d.description  = row->description;
			d.display_name = row->display_name;
			d.kind         = row->kind;
			d.size_bytes   = row->size_bytes;
			d.roles        = static_cast<role_set>(row->roles & all_roles_mask);
			d.position     = row->position;
			d.uploaded_at  = row->uploaded_at;
			d.uploaded_by  = row->uploaded_by;
			return d;
		}

		// The fields' own refusals, before any heading is looked up.
		std::optional<document_error> field_refusal(const std::string& title, role_set roles)
		{
			if(title.empty())
			{
				return document_error::empty_title;
			}
			if((roles & all_roles_mask) == 0)
			{
				return document_error::no_roles;
			}
			return std::nullopt;
		}

		// SQLITE_BUSY's and SQLITE_LOCKED's own words (sqlite3_errstr), which
		// Wt's Sqlite3 backend puts in the message of everything it throws for
		// them ("Sqlite3: commit transaction: database is locked"): its
		// exceptions carry no code, so the words are the only way to tell the
		// lock not had from any other fault.
		bool is_lock_fault(const Wt::Dbo::Exception& e)
		{
			const std::string_view what = e.what();
			return what.find("database is locked") != std::string_view::npos ||
			       what.find("database table is locked") != std::string_view::npos;
		}

		// Every write: `body` under the write lock (db::read_then_write),
		// committed when it answered a value and rolled back when it answered
		// a refusal. A Wt::Dbo::Exception anywhere in it, the COMMIT's among
		// them (the exclusive lock not had within db::busy_timeout_ms, after
		// every statement has run), is caught HERE and rolled back through
		// read_then_write::rollback, which also forgets what the session
		// still queues: Wt::Dbo re-queues a rolled-back write, and this
		// long-lived session's next transaction, even a read, would otherwise
		// flush it, landing a write already reported as failed or ending the
		// Wt session with an uncaught SQLITE_BUSY. busy for the lock, failed
		// for anything else; nothing changed either way.
		template<class Body>
		auto write_under_lock(db::immediate_sqlite3& conn, Wt::Dbo::Session& session, std::string_view what, Body&& body)
		  -> decltype(body())
		{
			db::read_then_write t{conn, session};
			try
			{
				auto result = body();
				if(result)
				{
					t.commit();
				}
				else
				{
					// A refusal: nothing should have been written, but a
					// Wt::Dbo transaction left to its destructor commits.
					t.rollback();
				}
				return result;
			}
			catch(const Wt::Dbo::Exception& e)
			{
				t.rollback();
				const bool lock = is_lock_fault(e);
				std::cerr << "documents: " << what << " failed" << (lock ? " (the database was busy)" : "") << ": "
				          << e.what() << '\n';
				return std::unexpected{lock ? document_error::busy : document_error::failed};
			}
		}
	} // namespace

	document_db::document_db(const std::string& db_path)
	{
		auto conn = std::make_unique<db::immediate_sqlite3>(db_path);
		m_conn    = conn.get();
		db::open_domain(m_dbo, std::move(conn), "documents", [](Wt::Dbo::Session& session) {
			session.mapClass<heading_record>("document_heading");
			session.mapClass<document_record>("document");
		});
	}

	document_db::document_db(const std::string& db_path, read_only_lookup_t)
	{
		auto conn = std::make_unique<db::immediate_sqlite3>(db_path);
		m_conn    = conn.get();
		// NOT db::open_domain: this overload never migrates (see the header).
		m_dbo.setConnection(std::move(conn));
		m_dbo.mapClass<heading_record>("document_heading");
		m_dbo.mapClass<document_record>("document");
	}

	std::vector<heading_entry> document_db::headings()
	{
		Wt::Dbo::Transaction t{m_dbo};
		return db::collect(m_dbo.find<heading_record>().orderBy("position, id").resultList(), to_heading);
	}

	std::vector<document_entry> document_db::documents()
	{
		Wt::Dbo::Transaction t{m_dbo};
		std::map<long long, int> heading_position;
		for(const auto& h: m_dbo.find<heading_record>().resultList())
		{
			heading_position[h.id()] = h->position;
		}
		auto out = db::collect(m_dbo.find<document_record>().resultList(), to_document);
		// A document under no heading cannot exist (delete_heading refuses a
		// heading with any); were one there, it would sort last.
		const auto key = [&](const document_entry& d) {
			const auto it = heading_position.find(d.heading_id);
			const bool orphan = it == heading_position.end();
			return std::tuple{orphan, orphan ? 0 : it->second, d.heading_id, d.position, d.id};
		};
		std::ranges::sort(out, [&](const document_entry& a, const document_entry& b) { return key(a) < key(b); });
		return out;
	}

	std::optional<document_entry> document_db::find(long long id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		const auto           row = m_dbo.find<document_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::nullopt;
		}
		return to_document(row);
	}

	std::expected<long long, document_error> document_db::add_heading(std::string_view title)
	{
		auto trimmed = text::trim_copy(title);
		if(trimmed.empty())
		{
			return std::unexpected{document_error::empty_title};
		}
		return write_under_lock(*m_conn, m_dbo, "adding a heading", [&]() -> std::expected<long long, document_error> {
			const int last =
			  m_dbo.query<int>("select coalesce(max(position), 0) from document_heading").resultValue();
			auto row      = std::make_unique<heading_record>();
			row->title    = std::move(trimmed);
			row->position = last + 1;
			auto ptr      = m_dbo.add(std::move(row));
			m_dbo.flush();
			return ptr.id();
		});
	}

	std::expected<void, document_error> document_db::rename_heading(long long id, std::string_view title)
	{
		auto trimmed = text::trim_copy(title);
		if(trimmed.empty())
		{
			return std::unexpected{document_error::empty_title};
		}
		return write_under_lock(*m_conn, m_dbo, "renaming a heading", [&]() -> std::expected<void, document_error> {
			auto row = m_dbo.find<heading_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::heading_not_found};
			}
			row.modify()->title = std::move(trimmed);
			return {};
		});
	}

	std::expected<void, document_error> document_db::move_heading(long long id, move m)
	{
		return write_under_lock(*m_conn, m_dbo, "moving a heading", [&]() -> std::expected<void, document_error> {
			auto row = m_dbo.find<heading_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::heading_not_found};
			}
			const bool up        = m == move::up;
			auto       neighbour = m_dbo.find<heading_record>()
			                   .where(up ? "position < ?" : "position > ?")
			                   .bind(row->position)
			                   .orderBy(up ? "position desc" : "position asc")
			                   .limit(1)
			                   .resultValue();
			if(neighbour)
			{
				const int mine               = row->position;
				row.modify()->position       = neighbour->position;
				neighbour.modify()->position = mine;
			}
			return {};
		});
	}

	std::expected<void, document_error> document_db::delete_heading(long long id)
	{
		return write_under_lock(*m_conn, m_dbo, "deleting a heading", [&]() -> std::expected<void, document_error> {
			auto row = m_dbo.find<heading_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::heading_not_found};
			}
			const int held =
			  m_dbo.query<int>("select count(*) from \"document\"").where("heading_id = ?").bind(id).resultValue();
			if(held > 0)
			{
				return std::unexpected{document_error::heading_not_empty};
			}
			row.remove();
			return {};
		});
	}

	std::expected<void, document_error> document_db::update_document(long long id, const document_fields& f)
	{
		auto title = text::trim_copy(f.title);
		return write_under_lock(*m_conn, m_dbo, "saving a document", [&]() -> std::expected<void, document_error> {
			auto row = m_dbo.find<document_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::not_found};
			}
			if(const auto refused = field_refusal(title, f.roles))
			{
				return std::unexpected{*refused};
			}
			const int heading_exists = m_dbo.query<int>("select count(*) from document_heading")
			                             .where("id = ?")
			                             .bind(f.heading_id)
			                             .resultValue();
			if(heading_exists == 0)
			{
				return std::unexpected{document_error::heading_not_found};
			}
			int position = row->position;
			if(row->heading_id != f.heading_id)
			{
				position = m_dbo.query<int>("select coalesce(max(position), 0) from \"document\"")
				             .where("heading_id = ?")
				             .bind(f.heading_id)
				             .resultValue() +
				           1;
			}
			{
				// Scoped: a Wt::Dbo mutator marks the row dirty again when it
				// is destroyed, so one alive past the commit leaves the row
				// dirty after it, and this session's next transaction writes
				// the stale copy over whatever another coach saved since.
				auto r         = row.modify();
				r->heading_id  = f.heading_id;
				r->title       = std::move(title);
				r->description = f.description;
				r->roles       = f.roles & all_roles_mask;
				r->position    = position;
			}
			return {};
		});
	}

	std::expected<void, document_error> document_db::move_document(long long id, move m)
	{
		return write_under_lock(*m_conn, m_dbo, "moving a document", [&]() -> std::expected<void, document_error> {
			auto row = m_dbo.find<document_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::not_found};
			}
			const bool up        = m == move::up;
			auto       neighbour = m_dbo.find<document_record>()
			                   .where("heading_id = ?")
			                   .bind(row->heading_id)
			                   .where(up ? "position < ?" : "position > ?")
			                   .bind(row->position)
			                   .orderBy(up ? "position desc" : "position asc")
			                   .limit(1)
			                   .resultValue();
			if(neighbour)
			{
				const int mine               = row->position;
				row.modify()->position       = neighbour->position;
				neighbour.modify()->position = mine;
			}
			return {};
		});
	}

	std::expected<long long, document_error> document_db::insert_document(const document_fields&               f,
	                                                                      std::string_view                     display_name,
	                                                                      std::string_view                     kind,
	                                                                      std::int64_t                         size_bytes,
	                                                                      long long                            uploaded_by,
	                                                                      const std::function<bool(long long)>& place_file)
	{
		auto title = text::trim_copy(f.title);
		if(const auto refused = field_refusal(title, f.roles))
		{
			return std::unexpected{*refused};
		}
		return write_under_lock(*m_conn, m_dbo, "adding a document", [&]() -> std::expected<long long, document_error> {
			const int heading_exists = m_dbo.query<int>("select count(*) from document_heading")
			                             .where("id = ?")
			                             .bind(f.heading_id)
			                             .resultValue();
			if(heading_exists == 0)
			{
				return std::unexpected{document_error::heading_not_found};
			}
			const int last = m_dbo.query<int>("select coalesce(max(position), 0) from \"document\"")
			                   .where("heading_id = ?")
			                   .bind(f.heading_id)
			                   .resultValue();

			auto row          = std::make_unique<document_record>();
			row->heading_id   = f.heading_id;
			row->title        = std::move(title);
			row->description  = f.description;
			row->display_name = std::string{display_name};
			row->kind         = std::string{kind};
			row->size_bytes   = size_bytes;
			row->roles        = f.roles & all_roles_mask;
			row->position     = last + 1;
			row->uploaded_at  = Wt::WDateTime::currentDateTime();
			row->uploaded_by  = uploaded_by;
			auto ptr          = m_dbo.add(std::move(row));
			m_dbo.flush();
			const long long id = ptr.id();
			if(place_file && !place_file(id))
			{
				// write_under_lock rolls a refusal back, row included.
				return std::unexpected{document_error::file_failed};
			}
			return id;
		});
	}

	std::expected<document_entry, document_error> document_db::remove_row(long long id)
	{
		using answer = std::expected<document_entry, document_error>;
		return write_under_lock(*m_conn, m_dbo, "removing a document", [&]() -> answer {
			auto row = m_dbo.find<document_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::not_found};
			}
			auto removed = to_document(row);
			row.remove();
			return removed;
		});
	}
} // namespace documents
