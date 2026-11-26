#include "attendance/attendance_db.hpp"

#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <algorithm>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "attendance/records.hpp"
#include "auth/user_db.hpp"
#include "db/immediate_transaction.hpp"
#include "db/open.hpp"
#include "text.hpp"

namespace attendance
{
	namespace
	{
		// Every statement below is raw SQL, on whichever session it is
		// handed — attendance_db's own, or auth::user_db's inside a hook. See
		// records.hpp for why. Nothing here goes through Wt::Dbo's object
		// cache, so nothing here can be left queued in it by a rollback.

		Wt::WDateTime to_wt(std::chrono::sys_seconds at)
		{
			return Wt::WDateTime{std::chrono::system_clock::time_point{at}};
		}

		std::chrono::sys_seconds system_now()
		{
			return std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::system_clock::now());
		}

		std::optional<std::string> number_of_on(Wt::Dbo::Session& session, long long user_id)
		{
			const auto rows = session.query<std::string>("select number from attendance_number where user_id = ?")
			                    .bind(user_id)
			                    .resultList();
			for(const auto& number: rows)
			{
				return number;
			}
			return std::nullopt;
		}

		std::optional<long long> current_holder_on(Wt::Dbo::Session& session, const std::string& number)
		{
			const auto rows = session.query<long long>("select user_id from attendance_number where number = ?")
			                    .bind(number)
			                    .resultList();
			for(const auto id: rows)
			{
				return id;
			}
			return std::nullopt;
		}

		void write_roster(Wt::Dbo::Session&  session,
		                  roster_kind        kind,
		                  const std::string& number,
		                  const std::string& name,
		                  long long          user_id,
		                  const Wt::WDateTime& at)
		{
			session
			  .execute("insert into attendance_roster_change (version, kind, number, name, user_id, at) "
			           "values (0, ?, ?, ?, ?, ?)")
			  .bind(std::string{to_string(kind)})
			  .bind(number)
			  .bind(name)
			  .bind(user_id)
			  .bind(at);
		}

		// A remove names nobody: the number alone is what the terminal drops.
		void write_remove(Wt::Dbo::Session& session, const std::string& number, const Wt::WDateTime& at)
		{
			write_roster(session, roster_kind::remove, number, std::string{}, 0, at);
		}

		// Takes the account's number away, closing its history row and telling
		// the terminal. False when it held none, and then nothing is written.
		bool unassign_on(Wt::Dbo::Session& session, long long user_id, const Wt::WDateTime& at)
		{
			const auto held = number_of_on(session, user_id);
			if(!held.has_value())
			{
				return false;
			}
			session.execute("delete from attendance_number where user_id = ?").bind(user_id);
			session
			  .execute("update attendance_number_history set held_until = ? "
			           "where user_id = ? and number = ? and held_until is null")
			  .bind(at)
			  .bind(user_id)
			  .bind(*held);
			write_remove(session, *held, at);
			return true;
		}

		// A unique index that cannot be built leaves its guarantee unmet but
		// the site running: attendance_db is constructed once per session, and
		// throwing here would fail every visitor. Duplicates already present
		// are the only way it fails, and the log says so.
		void ensure_unique_index(Wt::Dbo::Session& session, const std::string& name, const std::string& definition)
		{
			try
			{
				Wt::Dbo::Transaction t{session};
				session.execute("CREATE UNIQUE INDEX IF NOT EXISTS " + name + " ON " + definition);
				t.commit();
			}
			catch(const Wt::Dbo::Exception& e)
			{
				std::cerr << "attendance: could not create the unique index " << name
				          << " -- the table likely already holds duplicate rows; delete them, then restart "
				             "so the index can be created. Original error: "
				          << e.what() << "\n";
			}
		}
	} // namespace

	bool valid_number(std::string_view number)
	{
		return !number.empty() && number.size() <= max_number_digits &&
		       std::ranges::all_of(number, [](char c) { return c >= '0' && c <= '9'; });
	}

	std::string_view to_string(roster_kind kind)
	{
		switch(kind)
		{
		case roster_kind::upsert:
			return "upsert";
		case roster_kind::remove:
			return "remove";
		}
		return "upsert";
	}

	person_lookup people_from(auth::user_db& users)
	{
		return [&users](long long user_id) -> std::optional<person> {
			const auto user = users.find_user_by_id(user_id);
			if(!user.has_value())
			{
				return std::nullopt;
			}
			auto name = auth::display_name_for(users, user_id);
			if(text::is_blank(name))
			{
				name = user->username;
			}
			return person{.name = std::move(name), .student = user->user_role == auth::role::student};
		};
	}

	attendance_db::attendance_db(const std::string& db_path, person_lookup people): m_people{std::move(people)}
	{
		auto conn = std::make_unique<db::immediate_sqlite3>(db_path);
		m_conn    = conn.get();

		// Baseline version 1, no migrations yet: every table comes from
		// createTables() on a fresh database. The next change to any of these
		// tables is a migration — a new table guarded on sqlite_master, a new
		// column on pragma_table_info (see CLAUDE.md).
		db::open_domain(m_dbo, std::move(conn), "attendance", [](Wt::Dbo::Session& session) {
			session.mapClass<number_record>("attendance_number");
			session.mapClass<number_history_record>("attendance_number_history");
			session.mapClass<entry_record>("attendance_entry");
			session.mapClass<void_record>("attendance_void");
			session.mapClass<correction_log_record>("attendance_correction_log");
			session.mapClass<notice_seen_record>("attendance_notice_seen");
			session.mapClass<terminal_record>("attendance_terminal");
			session.mapClass<roster_change_record>("attendance_roster_change");
			session.mapClass<refused_record>("attendance_refused");
		});

		// One number per account and one account per number. assign_number
		// checks both under the write lock; these are what hold regardless.
		ensure_unique_index(m_dbo, "idx_attendance_number_user", "attendance_number (user_id)");
		ensure_unique_index(m_dbo, "idx_attendance_number_number", "attendance_number (number)");
		// A resent entry is recorded once (spec §2).
		ensure_unique_index(m_dbo, "idx_attendance_entry_client", "attendance_entry (terminal_id, client_entry_id)");
	}

	void attendance_db::set_people(person_lookup people) { m_people = std::move(people); }

	void attendance_db::set_clock(clock_fn clock) { m_clock = std::move(clock); }

	std::chrono::sys_seconds attendance_db::now() const { return m_clock ? m_clock() : system_now(); }

	int attendance_db::schema_version() { return db::migrator::current_version(m_dbo, "attendance"); }

	std::optional<std::string> attendance_db::assign_number(long long user_id, const std::string& number)
	{
		if(!valid_number(number))
		{
			return "An attendance number is 1 to 8 digits, with nothing else in it.";
		}

		// The write lock first, so the role read below and the write after it
		// see the same world: a concurrent change_role either committed before
		// this (and the lookup sees the new role) or waits for this to finish
		// (and its role-change hook then removes what this wrote).
		auto guard = db::begin_immediate(*m_conn, m_dbo);
		if(!guard)
		{
			return "That could not be saved. Please try again.";
		}

		const auto who = m_people ? m_people(user_id) : std::nullopt;
		if(!who.has_value() || !who->student)
		{
			return "Only a student can have an attendance number.";
		}

		if(const auto holder = current_holder_on(m_dbo, number); holder.has_value() && *holder != user_id)
		{
			const auto holder_person = m_people(*holder);
			return "That number already belongs to " +
			       (holder_person.has_value() ? holder_person->name : std::string{auth::removed_member_name}) + ".";
		}

		const auto current = number_of_on(m_dbo, user_id);
		if(current == number)
		{
			return std::nullopt;
		}

		const auto at = to_wt(now());
		unassign_on(m_dbo, user_id, at);
		m_dbo.execute("insert into attendance_number (version, user_id, number, assigned_at) values (0, ?, ?, ?)")
		  .bind(user_id)
		  .bind(number)
		  .bind(at);
		m_dbo
		  .execute("insert into attendance_number_history (version, number, user_id, held_from, held_until) "
		           "values (0, ?, ?, ?, null)")
		  .bind(number)
		  .bind(user_id)
		  .bind(at);
		write_roster(m_dbo, roster_kind::upsert, number, who->name, user_id, at);

		guard->commit();
		return std::nullopt;
	}

	void attendance_db::remove_number(long long user_id)
	{
		auto guard = db::begin_immediate(*m_conn, m_dbo);
		if(!guard)
		{
			throw std::logic_error{"attendance_db::remove_number called inside a transaction"};
		}
		unassign_on(m_dbo, user_id, to_wt(now()));
		guard->commit();
	}

	std::optional<long long> attendance_db::holder_at(const std::string& number, std::chrono::sys_seconds at)
	{
		Wt::Dbo::Transaction t{m_dbo};
		using row       = std::tuple<long long, Wt::WDateTime, Wt::WDateTime>;
		const auto rows = m_dbo
		                    .query<row>("select user_id, held_from, held_until from attendance_number_history "
		                                "where number = ?")
		                    .bind(number)
		                    .resultList();

		// Rows for one number never overlap: every write closes the open row
		// before it opens another, under the write lock.
		const auto when = std::chrono::system_clock::time_point{at};
		for(const auto& [user_id, from, until]: rows)
		{
			if(from.toTimePoint() <= when && (until.isNull() || when < until.toTimePoint()))
			{
				return user_id;
			}
		}
		return std::nullopt;
	}

	std::optional<std::string> attendance_db::number_of(long long user_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		return number_of_on(m_dbo, user_id);
	}

	roster_page attendance_db::roster_after(long long seq)
	{
		Wt::Dbo::Transaction t{m_dbo};

		roster_page page;
		page.through =
		  m_dbo.query<long long>("select coalesce(max(id), 0) from attendance_roster_change").resultValue();

		if(seq > 0 && seq <= page.through)
		{
			using row        = std::tuple<long long, std::string, std::string, std::string>;
			const auto later = m_dbo
			                     .query<row>("select id, kind, number, name from attendance_roster_change "
			                                 "where id > ? order by id")
			                     .bind(seq)
			                     .resultList();
			for(const auto& [id, kind, number, name]: later)
			{
				page.changes.push_back(roster_change{.seq    = id,
				                                     .kind   = kind == "remove" ? roster_kind::remove : roster_kind::upsert,
				                                     .number = number,
				                                     .name   = name});
			}
			return page;
		}

		// The whole current list. Each number's name is the one its latest
		// upsert for its current holder carried — the log, not a fresh lookup,
		// so a full list and the changes before it never disagree.
		page.full = true;
		using row = std::tuple<long long, std::string, std::string>;
		const auto current =
		  m_dbo
		    .query<row>("select r.id, n.number, r.name from attendance_number n "
		                "join attendance_roster_change r on r.id = ("
		                "  select max(id) from attendance_roster_change "
		                "  where kind = 'upsert' and number = n.number and user_id = n.user_id) "
		                "order by n.number")
		    .resultList();
		for(const auto& [id, number, name]: current)
		{
			page.changes.push_back(
			  roster_change{.seq = id, .kind = roster_kind::upsert, .number = number, .name = name});
		}
		return page;
	}

	void attendance_db::purge_user(long long user_id, Wt::Dbo::Session& session)
	{
		const auto held = number_of_on(session, user_id);

		// Voids first: they point at the entries by id.
		session
		  .execute("delete from attendance_void where entry_id in (select id from attendance_entry where user_id = ?)")
		  .bind(user_id);
		session.execute("delete from attendance_entry where user_id = ?").bind(user_id);
		session.execute("delete from attendance_number where user_id = ?").bind(user_id);
		session.execute("delete from attendance_number_history where user_id = ?").bind(user_id);
		session.execute("delete from attendance_correction_log where user_id = ?").bind(user_id);
		session.execute("delete from attendance_notice_seen where user_id = ?").bind(user_id);
		// The upserts that carry the student's name. Seqs are never reused,
		// so deleting rows leaves every terminal's position meaningful; the
		// remove below is what a terminal still holding the number acts on.
		session.execute("delete from attendance_roster_change where user_id = ?").bind(user_id);

		if(held.has_value())
		{
			write_remove(session, *held, to_wt(system_now()));
		}
	}

	void attendance_db::on_role_change(long long user_id, auth::role from, auth::role to, Wt::Dbo::Session& session)
	{
		if(from == auth::role::student && to != auth::role::student)
		{
			unassign_on(session, user_id, to_wt(system_now()));
		}
	}

	void attendance_db::on_rename(long long user_id, const std::string& name, Wt::Dbo::Session& session)
	{
		if(const auto held = number_of_on(session, user_id); held.has_value())
		{
			write_roster(session, roster_kind::upsert, *held, name, user_id, to_wt(system_now()));
		}
	}

	void attendance_db::install_hooks(auth::user_db& users)
	{
		users.add_removal_hook(&attendance_db::purge_user);
		users.add_role_change_hook(&attendance_db::on_role_change);
	}
} // namespace attendance
