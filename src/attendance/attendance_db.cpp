#include "attendance/attendance_db.hpp"

#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "attendance/records.hpp"
#include "auth/accounts_revision.hpp"
#include "auth/display_name.hpp"
#include "auth/user_db.hpp"
#include "db/collect.hpp"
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

		void write_roster(Wt::Dbo::Session& session, roster_kind kind, const std::string& number,
		                  const std::string& name, long long user_id, const Wt::WDateTime& at)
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

		std::optional<long long> holder_at_on(Wt::Dbo::Session& session, const std::string& number,
		                                      std::chrono::sys_seconds at)
		{
			using row       = std::tuple<long long, Wt::WDateTime, Wt::WDateTime>;
			const auto rows = session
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

		std::vector<entry_view> entries_for_on(Wt::Dbo::Session& session, long long user_id,
		                                       std::chrono::sys_seconds from, std::chrono::sys_seconds to)
		{
			// occurred_at is stored as ISO 8601 text, which sorts and compares
			// as time does.
			using row       = std::tuple<long long, Wt::WDateTime, std::string, long long>;
			const auto rows = session
			                    .query<row>("select e.id, e.occurred_at, e.source, "
			                                "(select count(*) from attendance_void v where v.entry_id = e.id) "
			                                "from attendance_entry e "
			                                "where e.user_id = ? and e.occurred_at >= ? and e.occurred_at < ? "
			                                "order by e.occurred_at, e.id")
			                    .bind(user_id)
			                    .bind(to_wt(from))
			                    .bind(to_wt(to))
			                    .resultList();

			return db::collect(rows, [](const row& r) {
				const auto& [id, occurred_at, source, voids] = r;
				return entry_view{.id = id,
				                  .at = std::chrono::time_point_cast<std::chrono::seconds>(occurred_at.toTimePoint()),
				                  .terminal = source != to_string(entry_source::correction),
				                  .voided   = voids > 0};
			});
		}

		std::chrono::sys_seconds to_sys(const Wt::WDateTime& at)
		{
			return std::chrono::time_point_cast<std::chrono::seconds>(at.toTimePoint());
		}

		std::optional<std::chrono::sys_seconds> to_optional_sys(const Wt::WDateTime& at)
		{
			if(at.isNull())
			{
				return std::nullopt;
			}
			return to_sys(at);
		}

		bool has_entries_on(Wt::Dbo::Session& session, long long user_id)
		{
			return session.query<long long>("select count(*) from attendance_entry where user_id = ?")
			         .bind(user_id)
			         .resultValue() > 0;
		}

		// The name the terminal greets a student by: the one the roster last
		// sent for them. From the log rather than a fresh account lookup, so
		// the endpoint needs no user_db, and a reply never names a student
		// differently from the list the terminal already holds. Empty for an
		// account the log no longer names (removed since).
		std::string roster_name_on(Wt::Dbo::Session& session, long long user_id)
		{
			const auto rows = session
			                    .query<std::string>("select name from attendance_roster_change "
			                                        "where kind = 'upsert' and user_id = ? order by id desc limit 1")
			                    .bind(user_id)
			                    .resultList();
			for(const auto& name: rows)
			{
				return name;
			}
			return {};
		}

		long long changed_rows(Wt::Dbo::Session& session)
		{
			return session.query<long long>("select changes()").resultValue();
		}

		std::string to_hex(const unsigned char* data, std::size_t size)
		{
			constexpr std::string_view digits = "0123456789abcdef";
			std::string                out;
			out.reserve(size * 2);
			for(std::size_t i = 0; i < size; ++i)
			{
				out += digits[data[i] >> 4];
				out += digits[data[i] & 0x0f];
			}
			return out;
		}

		// Throws rather than returning "" on failure: an empty digest would
		// match every key hashed the same failed way, which is an
		// authentication bypass (see auth::user_db's own sha256_hex).
		std::string key_hash(const std::string& key)
		{
			std::array<unsigned char, EVP_MAX_MD_SIZE> hash{};
			unsigned int                               length = 0;
			if(EVP_Digest(key.data(), key.size(), hash.data(), &length, EVP_sha256(), nullptr) != 1)
			{
				throw std::runtime_error{"attendance: EVP_Digest failed; refusing to trust an unhashed key"};
			}
			return to_hex(hash.data(), length);
		}

		// 32 bytes from the CSPRNG, base64url without padding (RFC 4648 §5):
		// 43 characters a person can paste into a file, with nothing in them
		// a shell or an HTTP header would treat specially.
		std::string random_key()
		{
			std::array<unsigned char, 32> bytes{};
			if(RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1)
			{
				throw std::runtime_error{"attendance: RAND_bytes failed; refusing to mint a predictable key"};
			}
			std::array<unsigned char, 4 * ((32 + 2) / 3) + 1> encoded{};
			const int   length = EVP_EncodeBlock(encoded.data(), bytes.data(), static_cast<int>(bytes.size()));
			std::string key{reinterpret_cast<const char*>(encoded.data()), static_cast<std::size_t>(length)};
			while(!key.empty() && key.back() == '=')
			{
				key.pop_back();
			}
			std::ranges::replace(key, '+', '-');
			std::ranges::replace(key, '/', '_');
			return key;
		}

		// Refusals keep what was typed for an admin to read, not an unbounded
		// string a broken terminal sent.
		constexpr std::size_t max_stored_refused_number = 32;

		// An ordinary index, for a lookup made often: nothing to violate, so
		// nothing to report but an error that would be surprising.
		void ensure_index(Wt::Dbo::Session& session, const std::string& name, const std::string& definition)
		{
			try
			{
				Wt::Dbo::Transaction t{session};
				session.execute("CREATE INDEX IF NOT EXISTS " + name + " ON " + definition);
				t.commit();
			}
			catch(const Wt::Dbo::Exception& e)
			{
				std::cerr << "attendance: could not create the index " << name << ": " << e.what() << "\n";
			}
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
		return !number.empty() && number.size() == number_digits &&
		       std::ranges::all_of(number, [](char c) { return c >= '0' && c <= '9'; });
	}

	bool valid_entry_id(std::string_view id)
	{
		if(id.size() != 36)
		{
			return false;
		}
		for(std::size_t i = 0; i < id.size(); ++i)
		{
			const char c = id[i];
			if(i == 8 || i == 13 || i == 18 || i == 23)
			{
				if(c != '-')
				{
					return false;
				}
			}
			else if(!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
			{
				return false;
			}
		}
		return true;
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
			return person{.name    = auth::name_or_username(user->display_name, user->username),
			              .student = user->user_role == auth::role::student};
		};
	}

	namespace
	{
		bool table_exists(Wt::Dbo::Session& session, const std::string& table)
		{
			return session.query<int>("select count(*) from sqlite_master where type = 'table' and name = ?")
			         .bind(table)
			         .resultValue() > 0;
		}

		// What createTables() writes for the three schedule tables, which the
		// migration test compares with a fresh database column by column.
		constexpr const char* create_schedule_table   = "create table \"attendance_schedule\" ("
		                                                "\"id\" integer primary key autoincrement, "
		                                                "\"version\" integer not null, "
		                                                "\"name\" text not null, "
		                                                "\"name_key\" text not null, "
		                                                "\"threshold\" integer not null)";
		constexpr const char* create_meeting_table    = "create table \"attendance_meeting\" ("
		                                                "\"id\" integer primary key autoincrement, "
		                                                "\"version\" integer not null, "
		                                                "\"schedule_id\" bigint not null, "
		                                                "\"day\" text not null, "
		                                                "\"start_minute\" integer not null, "
		                                                "\"end_minute\" integer not null)";
		constexpr const char* create_assignment_table = "create table \"attendance_schedule_student\" ("
		                                                "\"id\" integer primary key autoincrement, "
		                                                "\"version\" integer not null, "
		                                                "\"schedule_id\" bigint not null, "
		                                                "\"user_id\" bigint not null, "
		                                                "\"from_day\" text not null)";

		// Additive, and guarded: each table is made only when it is not
		// there, so a database that already has them (a fresh one, whose
		// createTables() made them, or one a concurrent first open migrated)
		// is only stamped. Nothing existing is touched.
		void add_schedules(Wt::Dbo::Session& session)
		{
			for(const auto& [table, create]: {std::pair{"attendance_schedule", create_schedule_table},
			                                  std::pair{"attendance_meeting", create_meeting_table},
			                                  std::pair{"attendance_schedule_student", create_assignment_table}})
			{
				if(!table_exists(session, table))
				{
					session.execute(create);
				}
			}
		}

		constexpr const char* create_extra_credit_table = "create table \"attendance_extra_credit\" ("
		                                                  "\"id\" integer primary key autoincrement, "
		                                                  "\"version\" integer not null, "
		                                                  "\"schedule_id\" bigint not null, "
		                                                  "\"day\" text not null, "
		                                                  "\"start_minute\" integer not null, "
		                                                  "\"end_minute\" integer not null)";

		// Guarded like add_schedules.
		void add_extra_credit(Wt::Dbo::Session& session)
		{
			if(!table_exists(session, "attendance_extra_credit"))
			{
				session.execute(create_extra_credit_table);
			}
		}

		// Every lettering schedule the account is assigned to, for the two
		// hooks. Guarded like document_db::purge_seen_of: a hook may run on a
		// database the attendance domain has not yet migrated.
		void delete_assignments_on(Wt::Dbo::Session& session, long long user_id)
		{
			if(table_exists(session, "attendance_schedule_student"))
			{
				session.execute("delete from attendance_schedule_student where user_id = ?").bind(user_id);
			}
		}

		std::vector<db::migrator::migration> attendance_migrations()
		{
			return {db::migrator::migration{.version     = 2,
			                                .description = "lettering schedules: attendance_schedule, "
			                                               "attendance_meeting and attendance_schedule_student",
			                                .apply       = add_schedules},
			        db::migrator::migration{
			          .version = 3, .description = "extra credit: attendance_extra_credit", .apply = add_extra_credit}};
		}

		void map_attendance(Wt::Dbo::Session& s)
		{
			s.mapClass<number_record>("attendance_number");
			s.mapClass<number_history_record>("attendance_number_history");
			s.mapClass<entry_record>("attendance_entry");
			s.mapClass<void_record>("attendance_void");
			s.mapClass<correction_log_record>("attendance_correction_log");
			s.mapClass<notice_seen_record>("attendance_notice_seen");
			s.mapClass<terminal_record>("attendance_terminal");
			s.mapClass<roster_change_record>("attendance_roster_change");
			s.mapClass<refused_record>("attendance_refused");
			s.mapClass<schedule_record>("attendance_schedule");
			s.mapClass<meeting_record>("attendance_meeting");
			s.mapClass<assignment_record>("attendance_schedule_student");
			s.mapClass<extra_credit_record>("attendance_extra_credit");
		}

		// Once per thread for each database (db/shared_connection.hpp).
		void open_attendance(Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn)
		{
			// Every table comes from createTables() on a fresh database.
			db::open_domain(session, std::move(conn), "attendance", map_attendance, attendance_migrations());

			// One number per account and one account per number. assign_number
			// checks both under the write lock; these are what hold regardless.
			ensure_unique_index(session, "idx_attendance_number_user", "attendance_number (user_id)");
			ensure_unique_index(session, "idx_attendance_number_number", "attendance_number (number)");
			// A resent entry is recorded once (spec §2), whichever terminal's key
			// it comes under: the id is a UUID, unique on its own, and a
			// correction's is "correction-<row id>", which no terminal can send
			// (the endpoint refuses an id that is not a UUID, and add_entry and
			// record refuse one too).
			ensure_unique_index(session, "idx_attendance_entry_client_id", "attendance_entry (client_entry_id)");
			// A resent refusal is stored once. Partial: a refusal whose id could
			// not be read has none to be unique on.
			ensure_unique_index(session, "idx_attendance_refused_client_id",
			                    "attendance_refused (client_entry_id) where client_entry_id <> ''");
			// One terminal per key, and the lookup terminal_for_key makes.
			ensure_unique_index(session, "idx_attendance_terminal_key", "attendance_terminal (key_hash)");
			// One seen mark per student and day (mark_notice_seen checks under
			// the write lock; this is what holds regardless), and the lookup the
			// bell makes on every page a student opens.
			ensure_unique_index(session, "idx_attendance_notice_seen_day", "attendance_notice_seen (user_id, day)");
			// The bell's other read, and every record's: one student's entries
			// in a range of time. Not unique; created the same way.
			ensure_index(session, "idx_attendance_entry_user_time", "attendance_entry (user_id, occurred_at)");
			// Lettering schedules: one schedule per name ignoring ASCII case
			// and one assignment per student and schedule (each write checks
			// under the write lock; these hold regardless), a schedule's
			// meetings by day, and a student's assignments.
			ensure_unique_index(session, "idx_attendance_schedule_name_key", "attendance_schedule (name_key)");
			ensure_index(session, "idx_attendance_meeting_schedule_day", "attendance_meeting (schedule_id, day)");
			ensure_unique_index(session, "idx_attendance_schedule_student_pair",
			                    "attendance_schedule_student (schedule_id, user_id)");
			ensure_index(session, "idx_attendance_schedule_student_user", "attendance_schedule_student (user_id)");
			ensure_index(session, "idx_attendance_extra_credit_schedule_day",
			             "attendance_extra_credit (schedule_id, day)");
		}
	} // namespace

	attendance_db::attendance_db(const std::string& db_path, person_lookup people):
	  m_shared{db_path, "attendance", open_attendance}, m_people{std::move(people)}
	{
	}

	void attendance_db::set_people(person_lookup people)
	{
		m_people = std::move(people);
	}

	void attendance_db::set_clock(clock_fn clock)
	{
		m_clock = std::move(clock);
	}

	std::chrono::sys_seconds attendance_db::now() const
	{
		return m_clock ? m_clock() : system_now();
	}

	int attendance_db::schema_version()
	{
		return db::migrator::current_version(dbo(), "attendance");
	}

	std::optional<std::string> attendance_db::assign_number(long long user_id, const std::string& number)
	{
		return assign_number_checked(std::nullopt, user_id, number);
	}

	std::optional<std::string> attendance_db::assign_number_as(long long actor, long long user_id,
	                                                           const std::string& number)
	{
		return assign_number_checked(actor, user_id, number);
	}

	std::optional<std::string> attendance_db::assign_number_checked(std::optional<long long> actor,
	                                                                long long user_id, const std::string& number)
	{
		// After the commit: /admin/accounts draws the number (auth/accounts_revision.hpp).
		const auth::raise_accounts_revision_on_exit raise_after;

		if(!valid_number(number))
		{
			return "An attendance number is the student's 6-digit school ID, with nothing else in it.";
		}

		// The write lock first, so the role read below and the write after it
		// see the same world: a concurrent change_role either committed before
		// this (and the lookup sees the new role) or waits for this to finish
		// (and its role-change hook then removes what this wrote).
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return "That could not be saved. Please try again.";
		}
		// The grant asked under the lock, as add_correction asks it: a grant
		// removed after the screen was drawn either committed before this
		// read (and it says no) or waits for this write to finish.
		if(actor.has_value() && !may_correct_locked(*actor))
		{
			return std::string{numbers_refused};
		}

		const auto who = m_people ? m_people(user_id) : std::nullopt;
		if(!who.has_value() || !who->student)
		{
			return "Only a student can have an attendance number.";
		}

		if(const auto holder = current_holder_on(dbo(), number); holder.has_value() && *holder != user_id)
		{
			const auto holder_person = m_people(*holder);
			return "That number already belongs to " +
			       (holder_person.has_value() ? holder_person->name : std::string{auth::removed_member_name}) + ".";
		}

		const auto current = number_of_on(dbo(), user_id);
		if(current == number)
		{
			return std::nullopt;
		}

		const auto at = to_wt(now());
		unassign_on(dbo(), user_id, at);
		dbo()
		  .execute("insert into attendance_number (version, user_id, number, assigned_at) values (0, ?, ?, ?)")
		  .bind(user_id)
		  .bind(number)
		  .bind(at);
		dbo()
		  .execute("insert into attendance_number_history (version, number, user_id, held_from, held_until) "
		           "values (0, ?, ?, ?, null)")
		  .bind(number)
		  .bind(user_id)
		  .bind(at);
		write_roster(dbo(), roster_kind::upsert, number, who->name, user_id, at);

		guard->commit();
		return std::nullopt;
	}

	void attendance_db::remove_number(long long user_id)
	{
		// After the commit: /admin/accounts draws the number (auth/accounts_revision.hpp).
		const auth::raise_accounts_revision_on_exit raise_after;

		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"attendance_db::remove_number called inside a transaction"};
		}
		unassign_on(dbo(), user_id, to_wt(now()));
		guard->commit();
	}

	std::optional<std::string> attendance_db::remove_number_as(long long actor, long long user_id)
	{
		// After the commit: /admin/accounts draws the number (auth/accounts_revision.hpp).
		const auth::raise_accounts_revision_on_exit raise_after;

		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"attendance_db::remove_number_as called inside a transaction"};
		}
		if(!may_correct_locked(actor))
		{
			return std::string{numbers_refused};
		}
		unassign_on(dbo(), user_id, to_wt(now()));
		guard->commit();
		return std::nullopt;
	}

	std::optional<long long> attendance_db::holder_at(const std::string& number, std::chrono::sys_seconds at)
	{
		Wt::Dbo::Transaction t{dbo()};
		return holder_at_on(dbo(), number, at);
	}

	std::optional<std::string> attendance_db::number_of(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		return number_of_on(dbo(), user_id);
	}

	roster_page attendance_db::roster_after(long long seq)
	{
		Wt::Dbo::Transaction t{dbo()};

		roster_page page;
		page.through =
		  dbo().query<long long>("select coalesce(max(id), 0) from attendance_roster_change").resultValue();

		if(seq > 0 && seq <= page.through)
		{
			using row        = std::tuple<long long, std::string, std::string, std::string>;
			const auto later = dbo()
			                     .query<row>("select id, kind, number, name from attendance_roster_change "
			                                 "where id > ? order by id")
			                     .bind(seq)
			                     .resultList();
			for(const auto& [id, kind, number, name]: later)
			{
				page.changes.push_back(roster_change{.seq  = id,
				                                     .kind = kind == "remove" ? roster_kind::remove : roster_kind::upsert,
				                                     .number = number,
				                                     .name   = name});
			}
			return page;
		}

		// The whole current list. Each number's name is the one its latest
		// upsert for its current holder carried — the log, not a fresh lookup,
		// so a full list and the changes before it never disagree. Ordered by
		// that change's id: the protocol promises every reply oldest first,
		// with seq strictly increasing, and a full one is no exception.
		page.full          = true;
		using row          = std::tuple<long long, std::string, std::string>;
		const auto current = dbo()
		                       .query<row>("select r.id, n.number, r.name from attendance_number n "
		                                   "join attendance_roster_change r on r.id = ("
		                                   "  select max(id) from attendance_roster_change "
		                                   "  where kind = 'upsert' and number = n.number and user_id = n.user_id) "
		                                   "order by r.id")
		                       .resultList();
		for(const auto& [id, number, name]: current)
		{
			page.changes.push_back(
			  roster_change{.seq = id, .kind = roster_kind::upsert, .number = number, .name = name});
		}
		return page;
	}

	std::string_view to_string(entry_source source)
	{
		return source == entry_source::correction ? "correction" : "terminal";
	}

	added_entry attendance_db::add_entry(const new_entry& entry)
	{
		// Under the write lock, so "is it already here" and the insert see
		// the same table: a resend racing its original finds one or the
		// other, never neither. That is also why a duplicate is a lookup and
		// not a caught constraint violation.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"attendance_db::add_entry called inside a transaction"};
		}
		const auto added = add_entry_locked(entry);
		guard->commit();
		return added;
	}

	added_entry attendance_db::add_entry_locked(const new_entry& entry)
	{
		const bool from_terminal = entry.source == entry_source::terminal;
		if(from_terminal && (!entry.terminal_id.has_value() || !entry.client_entry_id.has_value()))
		{
			throw std::invalid_argument{"attendance_db::add_entry: a terminal entry needs its terminal and entry ids"};
		}
		// Terminal 0 is where corrections are filed, so a terminal entry
		// there would be one a correction's id could collide with; and a
		// correction naming a terminal would be indistinguishable from one.
		if(from_terminal && *entry.terminal_id <= 0)
		{
			throw std::invalid_argument{"attendance_db::add_entry: a terminal entry needs a terminal id above 0"};
		}
		if(!from_terminal && entry.terminal_id.has_value())
		{
			throw std::invalid_argument{"attendance_db::add_entry: a correction names no terminal"};
		}
		// The ids corrections are given. A terminal entry carrying one would
		// be answered as a resend of that correction.
		if(from_terminal && entry.client_entry_id->starts_with(correction_id_prefix))
		{
			throw std::invalid_argument{"attendance_db::add_entry: a terminal entry cannot take a correction's id"};
		}

		const auto terminal_id = entry.terminal_id.value_or(0);
		if(entry.client_entry_id.has_value())
		{
			// By the id alone, across every terminal: see the unique index.
			const auto existing = dbo()
			                        .query<long long>("select id from attendance_entry where client_entry_id = ?")
			                        .bind(*entry.client_entry_id)
			                        .resultList();
			for(const auto id: existing)
			{
				return added_entry{.id = id, .duplicate = true};
			}
		}

		// A correction with no id of its own takes a placeholder for the
		// length of this transaction, then "correction-<its row id>", which
		// nothing else can hold: the unique index forbids two rows alike,
		// and every correction shares terminal_id 0.
		constexpr std::string_view placeholder = "correction-pending";
		dbo()
		  .execute("insert into attendance_entry (version, user_id, occurred_at, received_at, terminal_id, "
		           "client_entry_id, source) values (0, ?, ?, ?, ?, ?, ?)")
		  .bind(entry.user_id)
		  .bind(to_wt(entry.occurred_at))
		  .bind(to_wt(entry.received_at))
		  .bind(terminal_id)
		  .bind(entry.client_entry_id.value_or(std::string{placeholder}))
		  .bind(std::string{to_string(entry.source)});
		const auto id = dbo().query<long long>("select last_insert_rowid()").resultValue();
		if(!entry.client_entry_id.has_value())
		{
			dbo()
			  .execute("update attendance_entry set client_entry_id = ? where id = ?")
			  .bind(std::string{correction_id_prefix} + std::to_string(id))
			  .bind(id);
		}
		return added_entry{.id = id, .duplicate = false};
	}

	std::vector<entry_view> attendance_db::entries_for(long long user_id, std::chrono::sys_seconds from,
	                                                   std::chrono::sys_seconds to)
	{
		Wt::Dbo::Transaction t{dbo()};
		return entries_for_on(dbo(), user_id, from, to);
	}

	bool attendance_db::mark_notice_seen(long long user_id, year_month_day day)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"attendance_db::mark_notice_seen called inside a transaction"};
		}
		// Checked and written under the write lock, so two tabs opening the
		// record at once write one row.
		dbo()
		  .execute("insert into attendance_notice_seen (version, user_id, day, seen_at) "
		           "select 0, ?, ?, ? where not exists "
		           "(select 1 from attendance_notice_seen where user_id = ? and day = ?)")
		  .bind(user_id)
		  .bind(iso_day(day))
		  .bind(to_wt(now()))
		  .bind(user_id)
		  .bind(iso_day(day));
		const bool wrote = changed_rows(dbo()) > 0;
		guard->commit();
		return wrote;
	}

	std::vector<year_month_day> attendance_db::unseen_forgotten_days(long long user_id, sys_seconds now,
	                                                                 const time_zone* zone)
	{
		const auto season = current_season(now, zone);
		const auto from   = day_bounds(season.first, zone).first;
		const auto to     = day_bounds(local_day(now, zone), zone).second;

		Wt::Dbo::Transaction t{dbo()};
		const auto           seen_rows = dbo()
		                         .query<std::string>("select day from attendance_notice_seen "
		                                             "where user_id = ? and day >= ?")
		                         .bind(user_id)
		                         .bind(iso_day(season.first))
		                         .resultList();
		std::vector<std::string> seen{seen_rows.begin(), seen_rows.end()};
		const auto               days = derive_days(entries_for_on(dbo(), user_id, from, to), now, zone);

		std::vector<year_month_day> out;
		for(auto day = days.rbegin(); day != days.rend(); ++day)
		{
			if(day->forgot_sign_out && std::ranges::find(seen, iso_day(day->day)) == seen.end())
			{
				out.push_back(day->day);
			}
		}
		return out;
	}

	std::map<long long, std::vector<entry_view>> attendance_db::entries_between(std::chrono::sys_seconds from,
	                                                                            std::chrono::sys_seconds to)
	{
		Wt::Dbo::Transaction t{dbo()};
		using row       = std::tuple<long long, long long, Wt::WDateTime, std::string, long long>;
		const auto rows = dbo()
		                    .query<row>("select e.user_id, e.id, e.occurred_at, e.source, "
		                                "(select count(*) from attendance_void v where v.entry_id = e.id) "
		                                "from attendance_entry e "
		                                "where e.occurred_at >= ? and e.occurred_at < ? "
		                                "order by e.user_id, e.occurred_at, e.id")
		                    .bind(to_wt(from))
		                    .bind(to_wt(to))
		                    .resultList();

		std::map<long long, std::vector<entry_view>> by_user;
		for(const auto& [user_id, id, occurred_at, source, voids]: rows)
		{
			by_user[user_id].push_back(entry_view{.id       = id,
			                                      .at       = to_sys(occurred_at),
			                                      .terminal = source != to_string(entry_source::correction),
			                                      .voided   = voids > 0});
		}
		return by_user;
	}

	bool attendance_db::has_entries(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		return has_entries_on(dbo(), user_id);
	}

	std::vector<void_view> attendance_db::voids_for(long long user_id, std::chrono::sys_seconds from,
	                                                std::chrono::sys_seconds to)
	{
		Wt::Dbo::Transaction t{dbo()};
		using row       = std::tuple<long long, long long, Wt::WDateTime, std::string>;
		const auto rows = dbo()
		                    .query<row>("select v.entry_id, v.voided_by, v.voided_at, v.reason "
		                                "from attendance_void v join attendance_entry e on e.id = v.entry_id "
		                                "where e.user_id = ? and e.occurred_at >= ? and e.occurred_at < ? "
		                                "order by e.occurred_at, v.id")
		                    .bind(user_id)
		                    .bind(to_wt(from))
		                    .bind(to_wt(to))
		                    .resultList();
		return db::collect(rows, [](const row& r) {
			const auto& [entry_id, voided_by, voided_at, reason] = r;
			return void_view{
			  .entry_id = entry_id, .voided_by = voided_by, .voided_at = to_sys(voided_at), .reason = reason};
		});
	}

	// ── Corrections ──────────────────────────────────────────────────────

	editor_lookup editors_from(auth::user_db& users)
	{
		return [&users](long long actor_id) { return users.is_attendance_editor(actor_id); };
	}

	std::string_view to_string(correction_action action)
	{
		return action == correction_action::voided ? "voided" : "added";
	}

	void attendance_db::set_editors(editor_lookup editors)
	{
		m_editors = std::move(editors);
	}

	bool attendance_db::may_correct_locked(long long actor) const
	{
		// Asked under the caller's write lock: a concurrent removal of the
		// grant either committed before this read (and it says no) or waits
		// for this write to finish.
		return m_editors && actor > 0 && m_editors(actor);
	}

	long long attendance_db::add_correction(long long actor, long long user_id, std::chrono::sys_seconds at,
	                                        std::string reason)
	{
		reason = text::trim_copy(reason);
		if(reason.size() > max_reason_length)
		{
			return 0;
		}
		const auto zone = team_zone();
		if(!zone.has_value())
		{
			return 0;
		}

		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"attendance_db::add_correction called inside a transaction"};
		}
		const auto stamp = now();
		if(!may_correct_locked(actor) || at > stamp || !m_people)
		{
			return 0;
		}
		// A student, or a former student whose entries are kept: never an
		// adult who has no attendance at all, who would otherwise appear in
		// the coach table and be counted in Team by day.
		const auto who = m_people(user_id);
		if(!who.has_value() || (!who->student && !has_entries_on(dbo(), user_id)))
		{
			return 0;
		}

		const auto added = add_entry_locked(
		  new_entry{.user_id = user_id, .occurred_at = at, .received_at = stamp, .source = entry_source::correction});
		write_correction_log(user_id, actor, stamp, correction_action::added, added.id, local_day(at, *zone), reason);
		guard->commit();
		return added.id;
	}

	bool attendance_db::void_entry(long long actor, long long entry_id, std::string reason)
	{
		reason = text::trim_copy(reason);
		if(reason.empty() || reason.size() > max_reason_length)
		{
			return false;
		}
		const auto zone = team_zone();
		if(!zone.has_value())
		{
			return false;
		}

		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"attendance_db::void_entry called inside a transaction"};
		}
		if(!may_correct_locked(actor))
		{
			return false;
		}

		using row       = std::tuple<long long, Wt::WDateTime, long long>;
		const auto rows = dbo()
		                    .query<row>("select e.user_id, e.occurred_at, "
		                                "(select count(*) from attendance_void v where v.entry_id = e.id) "
		                                "from attendance_entry e where e.id = ?")
		                    .bind(entry_id)
		                    .resultList();
		std::optional<std::pair<long long, sys_seconds>> found;
		for(const auto& [user_id, occurred_at, voids]: rows)
		{
			if(voids == 0)
			{
				found = std::pair{user_id, to_sys(occurred_at)};
			}
		}
		if(!found.has_value())
		{
			return false;
		}

		const auto stamp = now();
		dbo()
		  .execute("insert into attendance_void (version, entry_id, voided_by, voided_at, reason) "
		           "values (0, ?, ?, ?, ?)")
		  .bind(entry_id)
		  .bind(actor)
		  .bind(to_wt(stamp))
		  .bind(reason);
		write_correction_log(found->first, actor, stamp, correction_action::voided, entry_id,
		                     local_day(found->second, *zone), reason);
		guard->commit();
		return true;
	}

	void attendance_db::write_correction_log(long long user_id, long long actor, sys_seconds at,
	                                         correction_action action, long long entry_id, year_month_day day,
	                                         const std::string& reason)
	{
		dbo()
		  .execute("insert into attendance_correction_log (version, user_id, actor_id, at, action, entry_id, day, "
		           "reason) values (0, ?, ?, ?, ?, ?, ?, ?)")
		  .bind(user_id)
		  .bind(actor)
		  .bind(to_wt(at))
		  .bind(std::string{to_string(action)})
		  .bind(entry_id)
		  .bind(iso_day(day))
		  .bind(reason);
	}

	std::vector<correction_log_entry> attendance_db::log_for(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		using row = std::tuple<long long, long long, Wt::WDateTime, std::string, long long, Wt::WDateTime, std::string,
		                       std::string>;
		const auto rows = dbo()
		                    .query<row>("select l.id, l.actor_id, l.at, l.action, l.entry_id, e.occurred_at, l.day, "
		                                "l.reason from attendance_correction_log l "
		                                "join attendance_entry e on e.id = l.entry_id "
		                                "where l.user_id = ? order by l.at desc, l.id desc")
		                    .bind(user_id)
		                    .resultList();
		return db::collect(rows, [](const row& r) {
			const auto& [id, actor_id, at, action, entry_id, entry_at, day, reason] = r;
			return correction_log_entry{.id       = id,
			                            .actor_id = actor_id,
			                            .at       = to_sys(at),
			                            .action =
			                              action == "voided" ? correction_action::voided : correction_action::added,
			                            .entry_id = entry_id,
			                            .entry_at = to_sys(entry_at),
			                            .day      = parse_iso_day(day).value_or(year_month_day{}),
			                            .reason   = reason};
		});
	}

	// ── Terminals ────────────────────────────────────────────────────────

	std::string_view to_string(entry_status status)
	{
		switch(status)
		{
		case entry_status::arrived:
			return "arrived";
		case entry_status::left:
			return "left";
		case entry_status::duplicate:
			return "duplicate";
		case entry_status::refused:
			return "refused";
		}
		return "refused";
	}

	std::string_view to_string(refusal_reason reason)
	{
		switch(reason)
		{
		case refusal_reason::unknown_number:
			return "unknown_number";
		case refusal_reason::before_terminal_registered:
			return "before_terminal_registered";
		case refusal_reason::in_future:
			return "in_future";
		case refusal_reason::malformed:
			return "malformed";
		}
		return "malformed";
	}

	std::optional<refusal_reason> refusal_reason_named(std::string_view name)
	{
		for(const auto reason: {refusal_reason::unknown_number, refusal_reason::before_terminal_registered,
		                        refusal_reason::in_future, refusal_reason::malformed})
		{
			if(to_string(reason) == name)
			{
				return reason;
			}
		}
		return std::nullopt;
	}

	registered_terminal attendance_db::register_terminal(const std::string& name)
	{
		const auto trimmed = text::trim_copy(name);
		if(trimmed.empty())
		{
			throw std::invalid_argument{"attendance_db::register_terminal: a terminal needs a name"};
		}

		auto key   = random_key();
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"attendance_db::register_terminal called inside a transaction"};
		}
		dbo()
		  .execute("insert into attendance_terminal (version, name, key_hash, registered_at, revoked_at, "
		           "last_seen_at) values (0, ?, ?, ?, null, null)")
		  .bind(trimmed)
		  .bind(key_hash(key))
		  .bind(to_wt(now()));
		const auto id = dbo().query<long long>("select last_insert_rowid()").resultValue();
		// The table's id is "integer primary key autoincrement" (Wt::Dbo's
		// surrogate key), which starts at 1 and never reuses an id. Checked
		// anyway: an entry filed under terminal 0 would be a correction.
		if(id <= 0)
		{
			throw std::logic_error{"attendance_db::register_terminal: the new terminal got id 0"};
		}
		guard->commit();
		return registered_terminal{.id = id, .plaintext_key = std::move(key)};
	}

	bool attendance_db::revoke_terminal(long long id)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"attendance_db::revoke_terminal called inside a transaction"};
		}
		dbo()
		  .execute("update attendance_terminal set revoked_at = ? where id = ? and revoked_at is null")
		  .bind(to_wt(now()))
		  .bind(id);
		const bool revoked = changed_rows(dbo()) > 0;
		guard->commit();
		return revoked;
	}

	namespace
	{
		using terminal_row = std::tuple<long long, std::string, Wt::WDateTime, Wt::WDateTime, Wt::WDateTime>;
		constexpr std::string_view terminal_columns = "select id, name, registered_at, revoked_at, last_seen_at "
		                                              "from attendance_terminal ";

		terminal_entry to_terminal(const terminal_row& r)
		{
			const auto& [id, name, registered_at, revoked_at, last_seen_at] = r;
			return terminal_entry{.id            = id,
			                      .name          = name,
			                      .registered_at = to_sys(registered_at),
			                      .revoked_at    = to_optional_sys(revoked_at),
			                      .last_seen_at  = to_optional_sys(last_seen_at)};
		}
	} // namespace

	std::optional<terminal_entry> attendance_db::terminal_for_key(const std::string& key)
	{
		if(key.empty())
		{
			return std::nullopt;
		}
		Wt::Dbo::Transaction t{dbo()};
		const auto           rows =
		  dbo()
		    .query<terminal_row>(std::string{terminal_columns} + "where key_hash = ? and revoked_at is null")
		    .bind(key_hash(key))
		    .resultList();
		for(const auto& row: rows)
		{
			return to_terminal(row);
		}
		return std::nullopt;
	}

	std::vector<terminal_entry> attendance_db::terminals()
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto rows = dbo().query<terminal_row>(std::string{terminal_columns} + "order by id").resultList();
		return db::collect(rows, to_terminal);
	}

	void attendance_db::mark_seen(long long terminal_id, sys_seconds at)
	{
		Wt::Dbo::Transaction t{dbo()};
		dbo()
		  .execute("update attendance_terminal set last_seen_at = ? where id = ?")
		  .bind(to_wt(at))
		  .bind(terminal_id);
		t.commit();
	}

	std::optional<record_result> attendance_db::answer_resend(const std::string& client_entry_id)
	{
		// By the id alone, whichever terminal sent it first: an entry resent
		// under a rotated key is the same entry.
		const auto recorded = dbo()
		                        .query<long long>("select user_id from attendance_entry where client_entry_id = ?")
		                        .bind(client_entry_id)
		                        .resultList();
		for(const auto user_id: recorded)
		{
			return record_result{.status = entry_status::duplicate, .name = roster_name_on(dbo(), user_id)};
		}

		const auto refused = dbo()
		                       .query<std::string>("select reason from attendance_refused where client_entry_id = ?")
		                       .bind(client_entry_id)
		                       .resultList();
		for(const auto& reason: refused)
		{
			return record_result{.status = entry_status::refused,
			                     .reason = refusal_reason_named(reason).value_or(refusal_reason::malformed)};
		}
		return std::nullopt;
	}

	record_result attendance_db::store_refusal(long long terminal_id, const std::string& client_entry_id,
	                                           const std::string& number, std::optional<sys_seconds> occurred_at,
	                                           refusal_reason reason, sys_seconds received_at)
	{
		dbo()
		  .execute("insert into attendance_refused (version, number, occurred_at, terminal_id, reason, received_at, "
		           "client_entry_id) values (0, ?, ?, ?, ?, ?, ?)")
		  .bind(number.substr(0, max_stored_refused_number))
		  .bind(occurred_at.has_value() ? to_wt(*occurred_at) : Wt::WDateTime{})
		  .bind(terminal_id)
		  .bind(std::string{to_string(reason)})
		  .bind(to_wt(received_at))
		  .bind(client_entry_id);
		return record_result{.status = entry_status::refused, .reason = reason};
	}

	record_result attendance_db::record(long long terminal_id, const std::string& client_entry_id,
	                                    const std::string& number, sys_seconds occurred_at, sys_seconds received_at,
	                                    const time_zone* zone)
	{
		if(!valid_entry_id(client_entry_id))
		{
			throw std::invalid_argument{"attendance_db::record: an entry needs the terminal's UUID for it"};
		}

		// One lock across everything below: the resend check, the holder
		// lookup, the insert and the day it joins. A reassignment committed
		// by /members either happened before this (and holder_at sees its
		// history) or waits for it — never between "who held it" and the
		// insert that credits them.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"attendance_db::record called inside a transaction"};
		}

		const auto registered = dbo()
		                          .query<Wt::WDateTime>("select registered_at from attendance_terminal where id = ?")
		                          .bind(terminal_id)
		                          .resultList();
		if(registered.empty())
		{
			throw std::invalid_argument{"attendance_db::record: no such terminal"};
		}
		const auto registered_at = to_sys(registered.front());

		if(auto again = answer_resend(client_entry_id); again.has_value())
		{
			return *again;
		}

		std::optional<refusal_reason> refusal;
		std::optional<long long>      holder;
		if(!valid_number(number))
		{
			refusal = refusal_reason::malformed;
		}
		else if(occurred_at < registered_at)
		{
			// A clock reset to 1970, typically: a time this terminal cannot
			// have typed anything at.
			refusal = refusal_reason::before_terminal_registered;
		}
		else if(occurred_at > received_at + future_tolerance)
		{
			refusal = refusal_reason::in_future;
		}
		else
		{
			// Whoever held it when it was typed, not whoever holds it now.
			holder = holder_at_on(dbo(), number, occurred_at);
			if(!holder.has_value())
			{
				refusal = refusal_reason::unknown_number;
			}
		}

		if(refusal.has_value())
		{
			auto refused = store_refusal(terminal_id, client_entry_id, number, occurred_at, *refusal, received_at);
			guard->commit();
			return refused;
		}

		const auto added = add_entry_locked(new_entry{.user_id         = *holder,
		                                              .occurred_at     = occurred_at,
		                                              .received_at     = received_at,
		                                              .terminal_id     = terminal_id,
		                                              .client_entry_id = client_entry_id,
		                                              .source          = entry_source::terminal});

		// The student's day as it now stands, this entry in it. Derived, not
		// stored (spec §3): what the terminal is told is what the record
		// screens will show, until a later entry or a correction changes it.
		const auto day          = local_day(occurred_at, zone);
		const auto [start, end] = day_bounds(day, zone);
		const auto counted      = counting_entries(day, entries_for_on(dbo(), *holder, start, end), zone);
		const auto found        = std::ranges::find(counted, added.id, &counted_entry::id);

		record_result result{.name = roster_name_on(dbo(), *holder)};
		if(found == counted.end())
		{
			// A double press: recorded, never counted.
			result.status = entry_status::duplicate;
		}
		else
		{
			result.status = found->arrival ? entry_status::arrived : entry_status::left;
		}
		guard->commit();
		return result;
	}

	record_result attendance_db::refuse_malformed(long long terminal_id, const std::string& client_entry_id,
	                                              const std::string& number, std::optional<sys_seconds> occurred_at,
	                                              sys_seconds received_at)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"attendance_db::refuse_malformed called inside a transaction"};
		}
		if(!client_entry_id.empty())
		{
			if(auto again = answer_resend(client_entry_id); again.has_value())
			{
				return *again;
			}
		}
		auto refused =
		  store_refusal(terminal_id, client_entry_id, number, occurred_at, refusal_reason::malformed, received_at);
		guard->commit();
		return refused;
	}

	std::vector<refused_entry> attendance_db::refused_entries(std::size_t limit)
	{
		Wt::Dbo::Transaction t{dbo()};
		using row       = std::tuple<long long, std::string, Wt::WDateTime, long long, std::string, Wt::WDateTime>;
		const auto rows = dbo()
		                    .query<row>("select id, number, occurred_at, terminal_id, reason, received_at "
		                                "from attendance_refused order by received_at desc, id desc limit ?")
		                    .bind(static_cast<long long>(limit))
		                    .resultList();
		return db::collect(rows, [](const row& r) {
			const auto& [id, number, occurred_at, terminal_id, reason, received_at] = r;
			return refused_entry{.id          = id,
			                     .number      = number,
			                     .occurred_at = to_optional_sys(occurred_at),
			                     .terminal_id = terminal_id,
			                     .reason      = refusal_reason_named(reason).value_or(refusal_reason::malformed),
			                     .received_at = to_sys(received_at)};
		});
	}

	long long attendance_db::refused_count()
	{
		Wt::Dbo::Transaction t{dbo()};
		return dbo().query<long long>("select count(*) from attendance_refused").resultValue();
	}

	long long attendance_db::refused_since(sys_seconds since)
	{
		Wt::Dbo::Transaction t{dbo()};
		return dbo()
		  .query<long long>("select count(*) from attendance_refused where received_at >= ?")
		  .bind(to_wt(since))
		  .resultValue();
	}

	void attendance_db::purge_user(long long user_id, Wt::Dbo::Session& session, std::chrono::sys_seconds at)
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
		delete_assignments_on(session, user_id);
		// The upserts that carry the student's name. Seqs are never reused,
		// so deleting rows leaves every terminal's position meaningful; the
		// remove below is what a terminal still holding the number acts on.
		session.execute("delete from attendance_roster_change where user_id = ?").bind(user_id);

		if(held.has_value())
		{
			write_remove(session, *held, to_wt(at));
		}
	}

	void attendance_db::on_role_change(long long user_id, auth::role from, auth::role to, Wt::Dbo::Session& session,
	                                   std::chrono::sys_seconds at)
	{
		if(from == auth::role::student && to != auth::role::student)
		{
			unassign_on(session, user_id, to_wt(at));
			// Only a student is assigned to a lettering schedule; changing
			// back restores nothing.
			delete_assignments_on(session, user_id);
		}
	}

	void attendance_db::on_rename(long long user_id, const std::string& name, Wt::Dbo::Session& session,
	                              std::chrono::sys_seconds at)
	{
		if(const auto held = number_of_on(session, user_id); held.has_value())
		{
			write_roster(session, roster_kind::upsert, *held, name, user_id, to_wt(at));
		}
	}

	void attendance_db::install_hooks(auth::user_db& users, clock_fn clock)
	{
		// Copied into each hook: user_db may outlive whatever installed them.
		if(!clock)
		{
			clock = system_now;
		}
		users.add_removal_hook(
		  [clock](long long user_id, Wt::Dbo::Session& session) { purge_user(user_id, session, clock()); });
		users.add_role_change_hook(
		  [clock](long long user_id, auth::role from, auth::role to, Wt::Dbo::Session& session) {
			  on_role_change(user_id, from, to, session, clock());
		  });
	}
} // namespace attendance
