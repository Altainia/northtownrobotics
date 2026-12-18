#include "document_db.hpp"

#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Transaction.h>

#include <algorithm>
#include <cstddef>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <string_view>
#include <tuple>
#include <vector>

#include "list_placement.hpp"
#include "db/collect.hpp"
#include "db/immediate_transaction.hpp"
#include "db/lock_fault.hpp"
#include "db/open.hpp"
#include "documents/highlight.hpp"
#include "documents/link_address.hpp"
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
			d.id              = row.id();
			d.heading_id      = row->heading_id;
			d.title           = row->title;
			d.description     = row->description;
			d.display_name    = row->display_name;
			d.kind            = row->kind;
			d.size_bytes      = row->size_bytes;
			d.roles           = static_cast<role_set>(row->roles & all_roles_mask);
			d.position        = row->position;
			d.uploaded_at     = row->uploaded_at;
			d.uploaded_by     = row->uploaded_by;
			d.highlighted_at  = row->highlighted_at;
			d.highlight_until = row->highlight_until;
			d.url             = row->url;
			return d;
		}

		highlight_role_entry to_role_entry(const Wt::Dbo::ptr<highlight_role_record>& row)
		{
			return {.document_id = row->document_id,
			        .role        = static_cast<auth::role>(row->role),
			        .since       = row->since,
			        .by_user_id  = row->by_user_id};
		}

		// Inside a write: a role row for `role` on `document_id`.
		void add_role_row(Wt::Dbo::Session& session, long long document_id, auth::role role,
		                  const Wt::WDateTime& since, long long by)
		{
			auto row         = std::make_unique<highlight_role_record>();
			row->document_id = document_id;
			row->role        = static_cast<int>(role);
			row->since       = since;
			row->by_user_id  = by;
			session.add(std::move(row));
		}

		void delete_role_rows(Wt::Dbo::Session& session, long long document_id)
		{
			session.execute("delete from document_highlight_role where document_id = ?").bind(document_id);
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

		// A link's address must already be in its stored form: the form
		// completes and checks it, and the store only refuses anything else.
		bool stored_address(const std::string& url)
		{
			const auto stored = link_address_from(url);
			return stored.has_value() && *stored == url;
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
		auto write_under_lock(db::immediate_sqlite3& conn, Wt::Dbo::Session& session, std::string_view what,
		                      Body&& body) -> decltype(body())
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
				const bool lock = db::is_lock_fault(e);
				std::cerr << "documents: " << what << " failed" << (lock ? " (the database was busy)" : "") << ": "
				          << e.what() << '\n';
				return std::unexpected{lock ? document_error::busy : document_error::failed};
			}
		}
	} // namespace

	namespace
	{
		void map_documents(Wt::Dbo::Session& session)
		{
			session.mapClass<heading_record>("document_heading");
			session.mapClass<document_record>("document");
			session.mapClass<highlight_role_record>("document_highlight_role");
			session.mapClass<seen_record>("document_seen");
		}

		bool table_exists(Wt::Dbo::Session& session, const std::string& table)
		{
			return session.query<int>("select count(*) from sqlite_master where type = 'table' and name = ?")
			         .bind(table)
			         .resultValue() > 0;
		}

		bool column_exists(Wt::Dbo::Session& session, const std::string& table, const std::string& column)
		{
			return session.query<int>("select count(*) from pragma_table_info(?) where name = ?")
			         .bind(table)
			         .bind(column)
			         .resultValue() > 0;
		}

		// What createTables() writes for the two new rows and columns, which
		// the migration test compares with a fresh database column by column.
		constexpr const char* create_role_table = "create table \"document_highlight_role\" ("
		                                          "\"id\" integer primary key autoincrement, "
		                                          "\"document_id\" bigint not null, "
		                                          "\"role\" integer not null, "
		                                          "\"since\" text, "
		                                          "\"by_user_id\" bigint not null)";
		constexpr const char* create_seen_table = "create table \"document_seen\" ("
		                                          "\"id\" integer primary key autoincrement, "
		                                          "\"user_id\" bigint not null, "
		                                          "\"seen_at\" text)";

		// Additive, and guarded: each column and table is made only when it
		// is not there, so a database that already has them (a fresh one,
		// whose createTables() made them, or one a concurrent first open
		// migrated) is only stamped. Every document keeps its row and values;
		// none starts highlighted.
		void add_highlights(Wt::Dbo::Session& session)
		{
			for(const char* column: {"highlighted_at", "highlight_until"})
			{
				if(!column_exists(session, "document", column))
				{
					session.execute(std::string{"alter table \"document\" add column \""} + column + "\" text");
				}
			}
			if(!table_exists(session, "document_highlight_role"))
			{
				session.execute(create_role_table);
			}
			if(!table_exists(session, "document_seen"))
			{
				session.execute(create_seen_table);
			}
		}

		// Additive and guarded, as add_highlights: every existing document
		// is a file, whose url is "".
		void add_link_url(Wt::Dbo::Session& session)
		{
			if(!column_exists(session, "document", "url"))
			{
				session.execute("alter table \"document\" add column \"url\" text not null default ''");
			}
		}

		std::vector<db::migrator::migration> documents_migrations()
		{
			return {db::migrator::migration{.version     = 2,
			                                .description = "document highlights: highlighted_at and highlight_until, "
			                                               "document_highlight_role and document_seen",
			                                .apply       = add_highlights},
			        db::migrator::migration{
			          .version = 3, .description = "document links: document.url", .apply = add_link_url}};
		}

		// Once per thread for each database (db/shared_connection.hpp).
		void open_documents(Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn)
		{
			db::open_domain(session, std::move(conn), "documents", map_documents, documents_migrations());
			// createTables() makes no index: one role row per document and
			// role, and one last-seen row per person, which the writes rely on.
			Wt::Dbo::Transaction t{session};
			session.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_document_highlight_role_doc_role ON "
			                "document_highlight_role (document_id, role)");
			session.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_document_seen_user ON document_seen (user_id)");
			t.commit();
		}
	} // namespace

	document_db::document_db(const std::string& db_path): m_shared{db_path, "documents", open_documents} {}

	namespace
	{
		// Once per thread for each database (db/shared_connection.hpp).
		void open_documents_read_only(Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn)
		{
			// NOT db::open_domain: this overload never migrates (see the header).
			session.setConnection(std::move(conn));
			map_documents(session);
		}
	} // namespace

	document_db::document_db(const std::string& db_path, read_only_lookup_t):
	  m_shared{db_path, "documents:read-only", open_documents_read_only}
	{
	}

	std::vector<heading_entry> document_db::headings()
	{
		Wt::Dbo::Transaction t{dbo()};
		return db::collect(dbo().find<heading_record>().orderBy("position, id").resultList(), to_heading);
	}

	std::vector<document_entry> document_db::documents()
	{
		Wt::Dbo::Transaction     t{dbo()};
		std::map<long long, int> heading_position;
		for(const auto& h: dbo().find<heading_record>().resultList())
		{
			heading_position[h.id()] = h->position;
		}
		auto out = db::collect(dbo().find<document_record>().resultList(), to_document);
		// A document under no heading cannot exist (delete_heading refuses a
		// heading with any); were one there, it would sort last.
		const auto key = [&](const document_entry& d) {
			const auto it     = heading_position.find(d.heading_id);
			const bool orphan = it == heading_position.end();
			return std::tuple{orphan, orphan ? 0 : it->second, d.heading_id, d.position, d.id};
		};
		std::ranges::sort(out, [&](const document_entry& a, const document_entry& b) { return key(a) < key(b); });
		return out;
	}

	std::optional<document_entry> document_db::find(long long id)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           row = dbo().find<document_record>().where("id = ?").bind(id).resultValue();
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
		return write_under_lock(conn(), dbo(), "adding a heading", [&]() -> std::expected<long long, document_error> {
			const int last = dbo().query<int>("select coalesce(max(position), 0) from document_heading").resultValue();
			auto      row  = std::make_unique<heading_record>();
			row->title     = std::move(trimmed);
			row->position  = last + 1;
			auto ptr       = dbo().add(std::move(row));
			dbo().flush();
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
		return write_under_lock(conn(), dbo(), "renaming a heading", [&]() -> std::expected<void, document_error> {
			auto row = dbo().find<heading_record>().where("id = ?").bind(id).resultValue();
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
		return write_under_lock(conn(), dbo(), "moving a heading", [&]() -> std::expected<void, document_error> {
			auto row = dbo().find<heading_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::heading_not_found};
			}
			const bool up        = m == move::up;
			auto       neighbour = dbo()
			                   .find<heading_record>()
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

	std::expected<bool, document_error> document_db::move_heading_to(long long id, int index, std::string_view drawn)
	{
		return write_under_lock(conn(), dbo(), "moving a heading", [&]() -> std::expected<bool, document_error> {
			auto rows = dbo().find<heading_record>().orderBy("position, id").resultList();
			std::vector<Wt::Dbo::ptr<heading_record>> headings{rows.begin(), rows.end()};
			std::vector<long long>                    current;
			for(const auto& h: headings)
			{
				current.push_back(h.id());
			}
			if(!std::ranges::contains(current, id))
			{
				return std::unexpected{document_error::heading_not_found};
			}
			const auto as_drawn = list_order::parse_list_stamp(drawn);
			const auto order    = index < 0 || !as_drawn.has_value()
			                        ? std::nullopt
			                        : list_order::place_in_list(current, *as_drawn, id, static_cast<std::size_t>(index));
			if(!order.has_value())
			{
				return std::unexpected{document_error::list_changed};
			}
			if(*order == current)
			{
				return false;
			}
			for(std::size_t i = 0; i < order->size(); ++i)
			{
				const auto row      = std::ranges::find_if(headings, [&](const auto& h) { return h.id() == (*order)[i]; });
				const int  position = static_cast<int>(i) + 1;
				if((*row)->position != position)
				{
					row->modify()->position = position;
				}
			}
			return true;
		});
	}

	std::expected<void, document_error> document_db::delete_heading(long long id)
	{
		return write_under_lock(conn(), dbo(), "deleting a heading", [&]() -> std::expected<void, document_error> {
			auto row = dbo().find<heading_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::heading_not_found};
			}
			const int held =
			  dbo().query<int>("select count(*) from \"document\"").where("heading_id = ?").bind(id).resultValue();
			if(held > 0)
			{
				return std::unexpected{document_error::heading_not_empty};
			}
			row.remove();
			return {};
		});
	}

	std::expected<void, document_error> document_db::update_document(long long id, const document_fields& f,
	                                                                 long long actor, const Wt::WDateTime& now)
	{
		auto title = text::trim_copy(f.title);
		return write_under_lock(conn(), dbo(), "saving a document", [&]() -> std::expected<void, document_error> {
			auto row = dbo().find<document_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::not_found};
			}
			if(const auto refused = field_refusal(title, f.roles))
			{
				return std::unexpected{*refused};
			}
			const int heading_exists =
			  dbo().query<int>("select count(*) from document_heading").where("id = ?").bind(f.heading_id).resultValue();
			if(heading_exists == 0)
			{
				return std::unexpected{document_error::heading_not_found};
			}
			const bool link = row->kind == link_kind;
			if(link && !stored_address(f.url))
			{
				return std::unexpected{document_error::bad_address};
			}
			int position = row->position;
			if(row->heading_id != f.heading_id)
			{
				position = dbo()
				             .query<int>("select coalesce(max(position), 0) from \"document\"")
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
				if(link)
				{
					r->url = f.url;
				}
			}
			if(highlighted_now(to_document(row), now))
			{
				const auto ticked = static_cast<role_set>(f.roles & all_roles_mask);
				for(const auto role: auth::all_roles)
				{
					const bool on   = (ticked & role_bit(role)) != 0;
					const int  held = dbo()
					                   .query<int>("select count(*) from document_highlight_role")
					                   .where("document_id = ? and role = ?")
					                   .bind(id)
					                   .bind(static_cast<int>(role))
					                   .resultValue();
					if(on && held == 0)
					{
						add_role_row(dbo(), id, role, now, actor);
					}
					else if(!on && held > 0)
					{
						dbo()
						  .execute("delete from document_highlight_role where document_id = ? and role = ?")
						  .bind(id)
						  .bind(static_cast<int>(role));
					}
				}
			}
			return {};
		});
	}

	namespace
	{
		// The documents under `heading_id` but `except`, in their order.
		std::vector<Wt::Dbo::ptr<document_record>> documents_under(Wt::Dbo::Session& session, long long heading_id,
		                                                           long long except)
		{
			std::vector<Wt::Dbo::ptr<document_record>> out;
			for(auto& d: session.find<document_record>()
			               .where("heading_id = ?")
			               .bind(heading_id)
			               .where("id <> ?")
			               .bind(except)
			               .orderBy("position, id")
			               .resultList())
			{
				out.push_back(d);
			}
			return out;
		}

		// Positions 1…N in `rows`' order, each row under `heading_id`; a row
		// already so is not touched.
		void renumber(std::vector<Wt::Dbo::ptr<document_record>>& rows, long long heading_id)
		{
			int position = 0;
			for(auto& r: rows)
			{
				++position;
				if(r->position != position || r->heading_id != heading_id)
				{
					// Scoped to the statement: see update_document.
					auto m        = r.modify();
					m->position   = position;
					m->heading_id = heading_id;
				}
			}
		}

		// Inside a write: `row` to place `index` under `heading_id` (held to
		// the list), both headings renumbered.
		void place_locked(Wt::Dbo::Session& session, Wt::Dbo::ptr<document_record>& row, long long heading_id,
		                  int index)
		{
			const long long from    = row->heading_id;
			auto            target  = documents_under(session, heading_id, row.id());
			const auto      clamped = static_cast<std::size_t>(std::clamp(index, 0, static_cast<int>(target.size())));
			target.insert(target.begin() + static_cast<std::ptrdiff_t>(clamped), row);
			renumber(target, heading_id);
			if(from != heading_id)
			{
				auto source = documents_under(session, from, row.id());
				renumber(source, from);
			}
		}
	} // namespace

	std::expected<void, document_error> document_db::move_document(long long id, move m)
	{
		return write_under_lock(conn(), dbo(), "moving a document", [&]() -> std::expected<void, document_error> {
			auto row = dbo().find<document_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::not_found};
			}
			const bool up        = m == move::up;
			auto       neighbour = dbo()
			                   .find<document_record>()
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
				return {};
			}
			// The first (or last) under its heading: to the end of the heading
			// above (or the start of the one below), when there is one.
			const auto here = dbo().find<heading_record>().where("id = ?").bind(row->heading_id).resultValue();
			if(!here)
			{
				return {};
			}
			const auto next = dbo()
			                    .find<heading_record>()
			                    .where(up ? "position < ?" : "position > ?")
			                    .bind(here->position)
			                    .orderBy(up ? "position desc, id desc" : "position asc, id asc")
			                    .limit(1)
			                    .resultValue();
			if(!next)
			{
				return {};
			}
			place_locked(dbo(), row, next.id(), up ? std::numeric_limits<int>::max() : 0);
			return {};
		});
	}

	std::expected<void, document_error> document_db::move_document(long long id, long long heading_id, int index,
	                                                               const std::optional<list_stamps>& expected)
	{
		return write_under_lock(conn(), dbo(), "moving a document", [&]() -> std::expected<void, document_error> {
			auto row = dbo().find<document_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::not_found};
			}
			const int heading_exists =
			  dbo().query<int>("select count(*) from document_heading").where("id = ?").bind(heading_id).resultValue();
			if(heading_exists == 0)
			{
				return std::unexpected{document_error::heading_not_found};
			}
			if(expected.has_value())
			{
				const auto stamp_of = [&](long long heading) {
					std::vector<long long> ids;
					for(const auto& d: documents_under(dbo(), heading, 0))
					{
						ids.push_back(d.id());
					}
					return list_stamp(ids);
				};
				if(stamp_of(row->heading_id) != expected->source || stamp_of(heading_id) != expected->target)
				{
					return std::unexpected{document_error::list_changed};
				}
			}
			place_locked(dbo(), row, heading_id, index);
			return {};
		});
	}

	std::expected<long long, document_error> document_db::insert_document(
	  const document_fields& f, std::string_view display_name, std::string_view kind, std::int64_t size_bytes,
	  long long uploaded_by, const std::function<bool(long long)>& place_file)
	{
		auto title = text::trim_copy(f.title);
		if(const auto refused = field_refusal(title, f.roles))
		{
			return std::unexpected{*refused};
		}
		return write_under_lock(conn(), dbo(), "adding a document", [&]() -> std::expected<long long, document_error> {
			const int heading_exists =
			  dbo().query<int>("select count(*) from document_heading").where("id = ?").bind(f.heading_id).resultValue();
			if(heading_exists == 0)
			{
				return std::unexpected{document_error::heading_not_found};
			}
			const int last = dbo()
			                   .query<int>("select coalesce(max(position), 0) from \"document\"")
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
			auto ptr          = dbo().add(std::move(row));
			dbo().flush();
			const long long id = ptr.id();
			if(place_file && !place_file(id))
			{
				// write_under_lock rolls a refusal back, row included.
				return std::unexpected{document_error::file_failed};
			}
			return id;
		});
	}

	std::expected<long long, document_error> document_db::insert_link(const document_fields& f, long long added_by)
	{
		auto title = text::trim_copy(f.title);
		if(const auto refused = field_refusal(title, f.roles))
		{
			return std::unexpected{*refused};
		}
		return write_under_lock(conn(), dbo(), "adding a link", [&]() -> std::expected<long long, document_error> {
			const int heading_exists =
			  dbo().query<int>("select count(*) from document_heading").where("id = ?").bind(f.heading_id).resultValue();
			if(heading_exists == 0)
			{
				return std::unexpected{document_error::heading_not_found};
			}
			if(!stored_address(f.url))
			{
				return std::unexpected{document_error::bad_address};
			}
			const int last = dbo()
			                   .query<int>("select coalesce(max(position), 0) from \"document\"")
			                   .where("heading_id = ?")
			                   .bind(f.heading_id)
			                   .resultValue();

			auto row          = std::make_unique<document_record>();
			row->heading_id   = f.heading_id;
			row->title        = std::move(title);
			row->description  = f.description;
			row->display_name = "";
			row->kind         = std::string{link_kind};
			row->size_bytes   = 0;
			row->roles        = f.roles & all_roles_mask;
			row->position     = last + 1;
			row->uploaded_at  = Wt::WDateTime::currentDateTime();
			row->uploaded_by  = added_by;
			row->url          = f.url;
			auto ptr          = dbo().add(std::move(row));
			dbo().flush();
			return ptr.id();
		});
	}

	std::expected<document_entry, document_error> document_db::remove_row(long long id)
	{
		using answer = std::expected<document_entry, document_error>;
		return write_under_lock(conn(), dbo(), "removing a document", [&]() -> answer {
			auto row = dbo().find<document_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::not_found};
			}
			auto removed = to_document(row);
			row.remove();
			delete_role_rows(dbo(), id);
			return removed;
		});
	}

	std::expected<void, document_error> document_db::set_highlight(long long id, std::optional<Wt::WDateTime> until,
	                                                               long long actor, const Wt::WDateTime& now)
	{
		return write_under_lock(conn(), dbo(), "highlighting a document",
		                        [&]() -> std::expected<void, document_error> {
			                        auto row = dbo().find<document_record>().where("id = ?").bind(id).resultValue();
			                        if(!row)
			                        {
				                        return std::unexpected{document_error::not_found};
			                        }
			                        const bool already = highlighted_now(to_document(row), now);
			                        const auto roles   = static_cast<role_set>(row->roles & all_roles_mask);
			                        {
				                        // Scoped: see update_document.
				                        auto r             = row.modify();
				                        r->highlight_until = until.value_or(Wt::WDateTime{});
				                        if(!already)
				                        {
					                        r->highlighted_at = now;
				                        }
			                        }
			                        if(!already)
			                        {
				                        delete_role_rows(dbo(), id);
				                        for(const auto role: auth::all_roles)
				                        {
					                        if((roles & role_bit(role)) != 0)
					                        {
						                        add_role_row(dbo(), id, role, now, actor);
					                        }
				                        }
			                        }
			                        return {};
		                        });
	}

	std::expected<void, document_error> document_db::stop_highlight(long long id)
	{
		return write_under_lock(conn(), dbo(), "stopping a highlight", [&]() -> std::expected<void, document_error> {
			auto row = dbo().find<document_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::unexpected{document_error::not_found};
			}
			{
				// Scoped: see update_document.
				auto r             = row.modify();
				r->highlighted_at  = Wt::WDateTime{};
				r->highlight_until = Wt::WDateTime{};
			}
			delete_role_rows(dbo(), id);
			return {};
		});
	}

	std::vector<highlight_role_entry> document_db::highlight_roles()
	{
		Wt::Dbo::Transaction t{dbo()};
		return db::collect(dbo().find<highlight_role_record>().orderBy("document_id, role").resultList(),
		                   to_role_entry);
	}

	std::optional<Wt::WDateTime> document_db::seen_at(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           row = dbo().find<seen_record>().where("user_id = ?").bind(user_id).resultValue();
		if(!row)
		{
			return std::nullopt;
		}
		return row->seen_at;
	}

	bool document_db::mark_seen(long long user_id, const Wt::WDateTime& now)
	{
		const auto written =
		  write_under_lock(conn(), dbo(), "marking documents seen", [&]() -> std::expected<void, document_error> {
			  auto row = dbo().find<seen_record>().where("user_id = ?").bind(user_id).resultValue();
			  if(row)
			  {
				  // Scoped: see update_document.
				  row.modify()->seen_at = now;
				  return {};
			  }
			  auto added     = std::make_unique<seen_record>();
			  added->user_id = user_id;
			  added->seen_at = now;
			  dbo().add(std::move(added));
			  return {};
		  });
		return written.has_value();
	}

	void document_db::purge_seen_of(long long user_id, Wt::Dbo::Session& session)
	{
		if(table_exists(session, "document_seen"))
		{
			session.execute("delete from document_seen where user_id = ?").bind(user_id);
		}
	}
} // namespace documents
