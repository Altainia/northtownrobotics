#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WDateTime.h>

#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "attendance/attendance_db.hpp"
#include "attendance/schedule_db.hpp"
#include "auth/accounts_revision.hpp"
#include "auth/display_name.hpp"
#include "auth/user_db.hpp"
#include "db/migrator.hpp"

namespace
{
	using namespace std::chrono_literals;

	std::filesystem::path unique_temp_db_path(const std::string& stem)
	{
		return std::filesystem::temp_directory_path() / (stem + "-" + std::to_string(::getpid()) + ".sqlite3");
	}

	class temp_db_file
	{
	public:
		explicit temp_db_file(const std::string& stem): m_path{unique_temp_db_path(stem)}
		{
			std::filesystem::remove(m_path);
		}
		~temp_db_file() { std::filesystem::remove(m_path); }

		temp_db_file(const temp_db_file&)            = delete;
		temp_db_file& operator=(const temp_db_file&) = delete;

		std::string path() const { return m_path.string(); }

	private:
		std::filesystem::path m_path;
	};

	// A second connection that shares no cache with either store: what is on
	// disk, and nothing else.
	long long count_rows(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{raw};
		return raw.query<long long>(sql).resultValue();
	}

	void execute(const std::string& path, const std::string& sql, long long user_id)
	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{raw};
		raw.execute(sql).bind(user_id);
		t.commit();
	}

	// An entry, a void of it, a correction-log row and a notice mark for
	// `user_id`, written the way later tasks will: so a purge has something of
	// every kind to remove.
	void add_attendance_rows(const std::string& path, long long user_id)
	{
		execute(path,
		        "insert into attendance_entry (version, user_id, occurred_at, received_at, terminal_id, "
		        "client_entry_id, source) values (0, ?, '2026-11-21T22:14:03.000', '2026-11-21T22:14:04.000', 1, "
		        "'uuid-' || abs(random()), 'terminal')",
		        user_id);
		execute(path,
		        "insert into attendance_void (version, entry_id, voided_by, voided_at, reason) "
		        "select 0, max(id), ?, '2026-11-22T10:00:00.000', 'double tap' from attendance_entry",
		        user_id);
		execute(path,
		        "insert into attendance_correction_log (version, user_id, actor_id, at, action, entry_id, day, "
		        "reason) values (0, ?, 1, '2026-11-22T10:00:00.000', 'voided', 1, '2026-11-21', 'double tap')",
		        user_id);
		execute(path,
		        "insert into attendance_notice_seen (version, user_id, day, seen_at) "
		        "values (0, ?, '2026-11-21', '2026-11-22T10:00:00.000')",
		        user_id);
	}

	// A user_db and an attendance_db on one file, hooks installed the way
	// northtown_app installs them, and a clock the test moves.
	struct fixture
	{
		explicit fixture(const std::string& stem): file{stem}
		{
			attendance::attendance_db::install_hooks(users, [this] { return clock; });
			store.set_clock([this] { return clock; });
			admin  = users.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
			sam    = users.create_user("sam", "Sam Student", auth::role::student, auth::actor::system())->user_id;
			ria    = users.create_user("ria", "Ria", auth::role::student, auth::actor::system())->user_id;
			mentor = users.create_user("mona", "Mona Mentor", auth::role::mentor, auth::actor::system())->user_id;
		}

		temp_db_file              file;
		auth::user_db             users{file.path()};
		attendance::attendance_db store{file.path(), attendance::people_from(users)};
		std::chrono::sys_seconds  clock{std::chrono::sys_days{std::chrono::year{2025} / 11 / 21} + 18h};
		long long                 admin{0};
		long long                 sam{0};
		long long                 ria{0};
		long long                 mentor{0};
	};

	// set_team_zone_name is process-wide: unsets it for one scope and puts
	// America/Chicago back however the scope ends, a failed REQUIRE or a
	// throw included, so a failure here cannot leak into later cases.
	struct zone_unset_in_scope
	{
		zone_unset_in_scope() { attendance::set_team_zone_name(""); }
		~zone_unset_in_scope() { attendance::set_team_zone_name("America/Chicago"); }
		zone_unset_in_scope(const zone_unset_in_scope&)            = delete;
		zone_unset_in_scope& operator=(const zone_unset_in_scope&) = delete;
	};
} // namespace

TEST_CASE("an attendance number is exactly 6 digits")
{
	CHECK(attendance::valid_number("123456"));
	CHECK(attendance::valid_number("000000"));
	CHECK(attendance::valid_number("004211"));
	CHECK_FALSE(attendance::valid_number("12345"));
	CHECK_FALSE(attendance::valid_number("1234567"));
	CHECK_FALSE(attendance::valid_number(""));
	CHECK_FALSE(attendance::valid_number("12a456"));
	CHECK_FALSE(attendance::valid_number(" 12345"));
	CHECK_FALSE(attendance::valid_number("12345 "));
	CHECK_FALSE(attendance::valid_number("-12345"));
	CHECK_FALSE(attendance::valid_number("+12345"));
	// Arabic-Indic digits (U+0661...), six of them: digits, but not ASCII.
	CHECK_FALSE(attendance::valid_number("\xD9\xA1\xD9\xA2\xD9\xA3\xD9\xA4\xD9\xA5\xD9\xA6"));
	// Fullwidth digits (U+FF11...), six of them.
	CHECK_FALSE(
	  attendance::valid_number("\xEF\xBC\x91\xEF\xBC\x92\xEF\xBC\x93\xEF\xBC\x94\xEF\xBC\x95\xEF\xBC\x96"));
}

TEST_CASE(
  "assign_number refuses a non-student, a 7-digit number, a non-digit and a taken number (naming the holder)")
{
	fixture f{"ntr-test-attendance-refusals"};

	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());

	const auto mentor = f.store.assign_number(f.mentor, "004321");
	REQUIRE(mentor.has_value());
	CHECK(*mentor == "Only a student can have an attendance number.");
	CHECK_FALSE(f.store.number_of(f.mentor).has_value());

	// An account that does not exist is not a student either.
	CHECK(f.store.assign_number(999'999, "004321").has_value());

	const auto nine = f.store.assign_number(f.ria, "1234567");
	REQUIRE(nine.has_value());
	CHECK(*nine == "An attendance number is the student's 6-digit school ID, with nothing else in it.");
	CHECK(f.store.assign_number(f.ria, "12a456") == nine);

	const auto taken = f.store.assign_number(f.ria, "001234");
	REQUIRE(taken.has_value());
	CHECK(*taken == "That number already belongs to Sam Student.");

	// None of the refusals wrote anything.
	CHECK_FALSE(f.store.number_of(f.ria).has_value());
	CHECK(f.store.number_of(f.sam) == "001234");
	CHECK(f.store.roster_after(0).changes.size() == 1);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_number_history") == 1);
}

TEST_CASE("assign_number refuses everyone when no person lookup was given")
{
	temp_db_file              file{"ntr-test-attendance-no-lookup"};
	attendance::attendance_db store{file.path()};
	CHECK(store.assign_number(1, "001234") == "Only a student can have an attendance number.");
}

TEST_CASE("a blank display name gives the terminal the username")
{
	fixture f{"ntr-test-attendance-username"};
	// The name rules refuse a blank name at every write, so only a row
	// edited by hand holds one.
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(f.file.path()));
		Wt::Dbo::Transaction t{session};
		session.execute("update auth_user set display_name = '', display_name_key = '' where id = ?").bind(f.ria);
		t.commit();
	}
	REQUIRE_FALSE(f.store.assign_number(f.ria, "000077").has_value());
	const auto page = f.store.roster_after(0);
	REQUIRE(page.changes.size() == 1);
	CHECK(page.changes[0].name == "ria");
}

TEST_CASE("a full roster is oldest first, by seq, as the protocol says")
{
	// docs/attendance-terminal-protocol.md: roster.changes is "Oldest
	// first" and each seq "Strictly increasing", full or not (review #13).
	fixture f{"ntr-test-attendance-full-order"};
	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	REQUIRE_FALSE(f.store.assign_number(f.ria, "008800").has_value());
	const auto page = f.store.roster_after(0);
	REQUIRE(page.full);
	REQUIRE(page.changes.size() == 2);
	CHECK(page.changes[0].number == "001234");
	CHECK(page.changes[0].seq < page.changes[1].seq);
	CHECK(page.changes[1].seq == page.through);
}

TEST_CASE("name_or_username: the display name, else the username when it is blank or only spaces")
{
	CHECK(auth::name_or_username("Ria Student", "ria") == "Ria Student");
	CHECK(auth::name_or_username("", "ria") == "ria");
	CHECK(auth::name_or_username("  \t", "ria") == "ria");
}

TEST_CASE("assign_number_as and remove_number_as re-check the actor's grant and write nothing without it")
{
	fixture f{"ntr-test-attendance-number-actor"};
	bool    grant = true;
	f.store.set_editors([&](long long actor) { return actor == 42 && grant; });

	CHECK_FALSE(f.store.assign_number_as(42, f.sam, "001234").has_value());
	CHECK(f.store.number_of(f.sam) == "001234");

	grant = false;
	CHECK(f.store.assign_number_as(42, f.sam, "005678") == std::string{attendance::numbers_refused});
	CHECK(f.store.assign_number_as(42, f.ria, "000077") == std::string{attendance::numbers_refused});
	CHECK(f.store.remove_number_as(42, f.sam) == std::string{attendance::numbers_refused});
	CHECK(f.store.number_of(f.sam) == "001234");
	CHECK_FALSE(f.store.number_of(f.ria).has_value());
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_number_history") == 1);

	grant = true;
	CHECK_FALSE(f.store.remove_number_as(42, f.sam).has_value());
	CHECK_FALSE(f.store.number_of(f.sam).has_value());
}

TEST_CASE("assign_number_as refuses every actor until an editor lookup is given")
{
	fixture f{"ntr-test-attendance-number-no-editors"};
	CHECK(f.store.assign_number_as(1, f.sam, "001234") == std::string{attendance::numbers_refused});
	CHECK_FALSE(f.store.number_of(f.sam).has_value());
}

TEST_CASE("reassignment closes the old history row")
{
	fixture f{"ntr-test-attendance-reassign-history"};
	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	f.clock += 24h;
	REQUIRE_FALSE(f.store.assign_number(f.sam, "005678").has_value());

	CHECK(f.store.number_of(f.sam) == "005678");
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_number") == 1);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_number_history") == 2);
	// Exactly one row is open, and it is the new number's.
	CHECK(count_rows(
	        f.file.path(),
	        "select count(*) from attendance_number_history where held_until is null and number = '005678'") == 1);
	CHECK(count_rows(
	        f.file.path(),
	        "select count(*) from attendance_number_history where held_until is not null and number = '001234'") ==
	      1);

	// The old number is free again.
	CHECK_FALSE(f.store.assign_number(f.ria, "001234").has_value());
}

TEST_CASE("holder_at returns who held a number at a time, across a reassignment")
{
	// Review Focus 1: a weekend of entries queued on the terminal arrives
	// after the number has moved to someone else. Each must credit the
	// student who held the number when it was typed.
	fixture    f{"ntr-test-attendance-holder-at"};
	const auto friday = f.clock;
	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());

	// Monday: Sam's number is taken away and given to Ria.
	f.clock = friday + 72h;
	f.store.remove_number(f.sam);
	f.clock = friday + 73h;
	REQUIRE_FALSE(f.store.assign_number(f.ria, "001234").has_value());

	CHECK_FALSE(f.store.holder_at("001234", friday - 1s).has_value());
	CHECK(f.store.holder_at("001234", friday) == f.sam);
	CHECK(f.store.holder_at("001234", friday + 26h) == f.sam); // Saturday
	CHECK(f.store.holder_at("001234", friday + 72h - 1s) == f.sam);
	// The hour between: nobody held it, so an entry then is unknown_number.
	CHECK_FALSE(f.store.holder_at("001234", friday + 72h).has_value());
	CHECK(f.store.holder_at("001234", friday + 73h) == f.ria);
	CHECK(f.store.holder_at("001234", friday + 1000h) == f.ria);
	CHECK_FALSE(f.store.holder_at("009999", friday + 26h).has_value());
}

TEST_CASE("every assignment, change and removal writes its roster changes, with strictly increasing seq")
{
	// A change is two: the terminal must stop welcoming the old number (a
	// remove) as well as learn the new one (an upsert). The other two are one
	// each, and a no-op assignment is none.
	fixture f{"ntr-test-attendance-roster-writes"};
	using attendance::roster_kind;

	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	auto page = f.store.roster_after(0);
	REQUIRE(page.changes.size() == 1);
	const auto first = page.through;

	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	CHECK(f.store.roster_after(first).changes.empty());

	REQUIRE_FALSE(f.store.assign_number(f.sam, "005678").has_value());
	page = f.store.roster_after(first);
	REQUIRE(page.changes.size() == 2);
	CHECK(page.changes[0].kind == roster_kind::remove);
	CHECK(page.changes[0].number == "001234");
	CHECK(page.changes[0].name.empty());
	CHECK(page.changes[1].kind == roster_kind::upsert);
	CHECK(page.changes[1].number == "005678");
	CHECK(page.changes[1].name == "Sam Student");
	const auto second = page.through;

	f.store.remove_number(f.sam);
	page = f.store.roster_after(second);
	REQUIRE(page.changes.size() == 1);
	CHECK(page.changes[0].kind == roster_kind::remove);
	CHECK(page.changes[0].number == "005678");

	// Removing a number nobody holds writes nothing.
	f.store.remove_number(f.sam);
	CHECK(f.store.roster_after(page.through).changes.empty());

	// Seq, across all four writes.
	const auto all = count_rows(f.file.path(), "select count(*) from attendance_roster_change");
	CHECK(all == 4);
	long long previous = 0;
	for(const auto& change: f.store.roster_after(first).changes)
	{
		CHECK(change.seq > previous);
		CHECK(change.seq > first);
		previous = change.seq;
	}
	CHECK(previous == f.store.roster_after(first).through);
}

TEST_CASE(
  "roster_after(0) and roster_after(latest+5) are full; roster_after(n) returns only the later changes, including removes")
{
	fixture f{"ntr-test-attendance-roster-after"};
	using attendance::roster_kind;

	const auto empty = f.store.roster_after(0);
	CHECK(empty.full);
	CHECK(empty.through == 0);
	CHECK(empty.changes.empty());

	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	REQUIRE_FALSE(f.store.assign_number(f.ria, "000088").has_value());
	const auto n = f.store.roster_after(0).through;
	f.store.remove_number(f.ria);

	const auto full = f.store.roster_after(0);
	CHECK(full.full);
	CHECK(full.through > n);
	// The current list only: Ria's number is gone, and a full list has no
	// removes in it.
	REQUIRE(full.changes.size() == 1);
	CHECK(full.changes[0].kind == roster_kind::upsert);
	CHECK(full.changes[0].number == "001234");
	CHECK(full.changes[0].name == "Sam Student");
	CHECK(full.changes[0].seq > 0);

	// A terminal whose database was reset, or which names a seq from some
	// other site, recovers with the full list.
	const auto beyond = f.store.roster_after(full.through + 5);
	CHECK(beyond.full);
	CHECK(beyond.through == full.through);
	CHECK(beyond.changes.size() == 1);

	const auto later = f.store.roster_after(n);
	CHECK_FALSE(later.full);
	CHECK(later.through == full.through);
	REQUIRE(later.changes.size() == 1);
	CHECK(later.changes[0].kind == roster_kind::remove);
	CHECK(later.changes[0].number == "000088");

	// Up to date: nothing, and not full.
	const auto current = f.store.roster_after(full.through);
	CHECK_FALSE(current.full);
	CHECK(current.changes.empty());
	CHECK(current.through == full.through);
}

TEST_CASE("removing the account purges every attendance row and writes a roster remove")
{
	fixture f{"ntr-test-attendance-purge"};
	using attendance::roster_kind;
	const auto path = f.file.path();

	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	REQUIRE_FALSE(f.store.assign_number(f.ria, "000088").has_value());
	add_attendance_rows(path, f.sam);
	add_attendance_rows(path, f.ria);
	const auto before = f.store.roster_after(0).through;

	REQUIRE(f.users.remove_user(f.sam, auth::actor::user(f.admin)) == auth::admin_error::none);

	for(const auto* table: {"attendance_number", "attendance_number_history", "attendance_entry",
	                        "attendance_correction_log", "attendance_notice_seen"})
	{
		INFO(table);
		CHECK(count_rows(path, std::string{"select count(*) from "} + table +
		                         " where user_id = " + std::to_string(f.sam)) == 0);
		// Ria's are untouched.
		CHECK(count_rows(path, std::string{"select count(*) from "} + table +
		                         " where user_id = " + std::to_string(f.ria)) == 1);
	}
	// Sam's entry's void went with it; Ria's stays.
	CHECK(count_rows(path, "select count(*) from attendance_void") == 1);
	// No roster row carries Sam's name any more.
	CHECK(count_rows(path, "select count(*) from attendance_roster_change where name = 'Sam Student'") == 0);

	// The terminal drops the number.
	const auto page = f.store.roster_after(before);
	REQUIRE(page.changes.size() == 1);
	CHECK(page.changes[0].kind == roster_kind::remove);
	CHECK(page.changes[0].number == "001234");
	const auto full = f.store.roster_after(0);
	REQUIRE(full.changes.size() == 1);
	CHECK(full.changes[0].number == "000088");
	CHECK_FALSE(f.store.holder_at("001234", f.clock).has_value());
}

TEST_CASE("removing the account deletes its schedule assignments")
{
	fixture                 f{"ntr-test-attendance-purge-schedules"};
	attendance::schedule_db schedules{f.store, attendance::people_from(f.users)};
	const auto              day   = std::chrono::year{2027} / 1 / 4;
	const auto              build = *schedules.create("Build season", "80");
	const auto              camp  = *schedules.create("Camp", "80");
	REQUIRE(schedules.add_meeting(build, attendance::meeting{.day = day, .start = 15h, .end = 18h}).has_value());
	REQUIRE(schedules.add_meeting(camp, attendance::meeting{.day = day, .start = 9h, .end = 12h}).has_value());
	REQUIRE(schedules.assign(build, {f.sam, f.ria}, day) == 2);
	REQUIRE(schedules.assign(camp, {f.sam}, day) == 1);

	REQUIRE(f.users.remove_user(f.sam, auth::actor::user(f.admin)) == auth::admin_error::none);

	CHECK(schedules.assignments_for(f.sam).empty());
	REQUIRE(schedules.assignments_of(build).size() == 1);
	CHECK(schedules.assignments_of(build)[0].user_id == f.ria);
	CHECK(schedules.assignments_of(camp).empty());
	// The schedules and their meetings stay.
	CHECK(schedules.schedules().size() == 2);
	CHECK(schedules.meetings_of(build).size() == 1);
	CHECK(schedules.meetings_of(camp).size() == 1);
}

TEST_CASE("a role change away from Student deletes every assignment, and changing back restores none")
{
	fixture                 f{"ntr-test-attendance-role-schedules"};
	attendance::schedule_db schedules{f.store, attendance::people_from(f.users)};
	const auto              day   = std::chrono::year{2027} / 1 / 4;
	const auto              build = *schedules.create("Build season", "80");
	const auto              camp  = *schedules.create("Camp", "80");
	REQUIRE(schedules.assign(build, {f.sam, f.ria}, day) == 2);
	REQUIRE(schedules.assign(camp, {f.sam}, day) == 1);

	REQUIRE(f.users.change_role(f.sam, auth::role::mentor, auth::actor::user(f.admin)) == auth::admin_error::none);
	CHECK(schedules.assignments_for(f.sam).empty());
	CHECK(schedules.assignments_for(f.ria).size() == 1);

	REQUIRE(f.users.change_role(f.sam, auth::role::student, auth::actor::user(f.admin)) == auth::admin_error::none);
	CHECK(schedules.assignments_for(f.sam).empty());

	// A change between two other roles touches nothing.
	REQUIRE(f.users.change_role(f.mentor, auth::role::parent, auth::actor::user(f.admin)) ==
	        auth::admin_error::none);
	CHECK(schedules.assignments_for(f.ria).size() == 1);
}

TEST_CASE("removing an account with no number writes no roster change")
{
	fixture f{"ntr-test-attendance-purge-unnumbered"};
	REQUIRE_FALSE(f.store.assign_number(f.ria, "000088").has_value());
	const auto before = f.store.roster_after(0).through;
	REQUIRE(f.users.remove_user(f.sam, auth::actor::user(f.admin)) == auth::admin_error::none);
	CHECK(f.store.roster_after(before).changes.empty());
	CHECK(f.store.roster_after(before).through == before);
}

TEST_CASE("a role change away from student removes the number but keeps entries")
{
	fixture f{"ntr-test-attendance-role-change"};
	using attendance::roster_kind;
	const auto path = f.file.path();

	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	add_attendance_rows(path, f.sam);
	const auto before   = f.store.roster_after(0).through;
	const auto assigned = f.clock;
	f.clock += 1h;

	REQUIRE(f.users.change_role(f.sam, auth::role::mentor, auth::actor::user(f.admin)) == auth::admin_error::none);

	CHECK_FALSE(f.store.number_of(f.sam).has_value());
	const auto page = f.store.roster_after(before);
	REQUIRE(page.changes.size() == 1);
	CHECK(page.changes[0].kind == roster_kind::remove);
	CHECK(page.changes[0].number == "001234");
	// The history is closed, not deleted: entries from before still credit Sam.
	CHECK(f.store.holder_at("001234", assigned) == f.sam);
	CHECK(count_rows(path, "select count(*) from attendance_number_history where held_until is null") == 0);
	// The entries, voids, log and marks stay.
	const auto sam = std::to_string(f.sam);
	CHECK(count_rows(path, "select count(*) from attendance_entry where user_id = " + sam) == 1);
	CHECK(count_rows(path, "select count(*) from attendance_void") == 1);
	CHECK(count_rows(path, "select count(*) from attendance_correction_log where user_id = " + sam) == 1);

	// A mentor may not take a number back.
	CHECK(f.store.assign_number(f.sam, "001234").has_value());

	// A change between two other roles touches nothing.
	REQUIRE_FALSE(f.store.assign_number(f.ria, "000088").has_value());
	const auto now = f.store.roster_after(0).through;
	REQUIRE(f.users.change_role(f.mentor, auth::role::parent, auth::actor::user(f.admin)) ==
	        auth::admin_error::none);
	CHECK(f.store.roster_after(now).changes.empty());
}

TEST_CASE("a rename of a numbered student writes a roster upsert under the new name")
{
	// Nothing can rename an account today (spec §2). This is the half a
	// future rename function calls, inside its own transaction.
	fixture f{"ntr-test-attendance-rename"};
	using attendance::roster_kind;
	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	const auto before = f.store.roster_after(0).through;

	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(f.file.path()));
		Wt::Dbo::Transaction t{raw};
		attendance::attendance_db::on_rename(f.sam, "Samantha", raw, f.clock);
		attendance::attendance_db::on_rename(f.ria, "Ria", raw, f.clock); // no number: nothing
		t.commit();
	}

	const auto page = f.store.roster_after(before);
	REQUIRE(page.changes.size() == 1);
	CHECK(page.changes[0].kind == roster_kind::upsert);
	CHECK(page.changes[0].number == "001234");
	CHECK(page.changes[0].name == "Samantha");
	// Stamped with the time it was handed.
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_roster_change where name = 'Samantha' and "
	                                "at = '2025-11-21T18:00:00.000'") == 1);
	const auto full = f.store.roster_after(0);
	REQUIRE(full.changes.size() == 1);
	CHECK(full.changes[0].name == "Samantha");
}

TEST_CASE("the attendance domain opens fresh, and a reopen is a no-op")
{
	temp_db_file file{"ntr-test-attendance-open"};
	{
		// Alongside an existing domain, as in production: the auth tables are
		// already in the file when attendance first opens.
		auth::user_db users{file.path()};
		users.create_user("sam", "Sam", auth::role::student, auth::actor::system());
	}
	long long sam = 0;
	{
		auth::user_db             users{file.path()};
		attendance::attendance_db store{file.path(), attendance::people_from(users)};
		CHECK(store.schema_version() == attendance::attendance_schema_version);
		sam = users.find_user("sam")->id;
		REQUIRE_FALSE(store.assign_number(sam, "001234").has_value());
	}
	for(const auto* table: {"attendance_number", "attendance_number_history", "attendance_entry", "attendance_void",
	                        "attendance_correction_log", "attendance_notice_seen", "attendance_terminal",
	                        "attendance_roster_change", "attendance_refused", "attendance_schedule",
	                        "attendance_meeting", "attendance_schedule_student", "attendance_extra_credit"})
	{
		INFO(table);
		CHECK(
		  count_rows(file.path(), std::string{"select count(*) from sqlite_master where type = 'table' and name = '"} +
		                            table + "'") == 1);
	}

	auth::user_db             users{file.path()};
	attendance::attendance_db again{file.path(), attendance::people_from(users)};
	CHECK(again.schema_version() == attendance::attendance_schema_version);
	CHECK(again.number_of(sam) == "001234");
	CHECK(again.roster_after(0).changes.size() == 1);
	// The indexes are there (six unique, and one for the bell's and the
	// record's lookups; then the schedules' two unique and two lookups, then
	// extra credit's one), and creating them again was harmless.
	CHECK(count_rows(file.path(), "select count(*) from sqlite_master where type = 'index' and name like "
	                              "'idx_attendance_%'") == 12);
	CHECK(count_rows(file.path(), "select count(*) from sqlite_master where type = 'index' and "
	                              "name = 'idx_attendance_notice_seen_day' and sql like 'CREATE UNIQUE%'") == 1);
}

TEST_CASE("a removal hook that writes a roster row and then throws leaves no roster row and no other rows behind")
{
	// purge_user writes a roster remove inside remove_user's transaction. A
	// hook after it that fails must take that remove with it — and the purge
	// too — or the terminal drops a student who still exists.
	fixture    f{"ntr-test-attendance-failing-hook"};
	const auto path = f.file.path();
	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	add_attendance_rows(path, f.sam);
	const auto roster_rows = count_rows(path, "select count(*) from attendance_roster_change");
	const auto events      = count_rows(path, "select count(*) from auth_event");

	f.users.add_removal_hook([](long long, Wt::Dbo::Session&) { throw std::runtime_error{"a later hook failed"}; });
	CHECK_THROWS(f.users.remove_user(f.sam, auth::actor::user(f.admin)));

	// A later, unrelated write on the same user_db and on the store, so that
	// anything left queued on either session would have been written by now.
	REQUIRE(f.users.create_user("later", "Later", auth::role::student, auth::actor::user(f.admin)).has_value());
	REQUIRE_FALSE(f.store.assign_number(f.ria, "000088").has_value());

	CHECK(count_rows(path, "select count(*) from attendance_roster_change") == roster_rows + 1); // Ria's upsert only
	CHECK(count_rows(path, "select count(*) from attendance_roster_change where kind = 'remove'") == 0);
	CHECK(count_rows(path, "select count(*) from auth_event where event_type = 'deleted'") == 0);
	// "later"'s creation, and nothing from the failed removal.
	CHECK(count_rows(path, "select count(*) from auth_event") == events + 1);
	const auto sam = std::to_string(f.sam);
	CHECK(count_rows(path, "select count(*) from attendance_number where user_id = " + sam) == 1);
	CHECK(count_rows(path, "select count(*) from attendance_entry where user_id = " + sam) == 1);
	CHECK(count_rows(path, "select count(*) from attendance_void") == 1);
	CHECK(count_rows(path, "select count(*) from auth_user where id = " + sam) == 1);
}

TEST_CASE("a role-change hook closes the number's history at the time it is handed, not the system clock's")
{
	// The fixture's clock is in 2025. A history row closed from the system
	// clock would still be open at the supplied time.
	fixture f{"ntr-test-attendance-hook-clock"};
	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	const auto assigned = f.clock;
	f.clock += 48h;
	REQUIRE(f.users.change_role(f.sam, auth::role::mentor, auth::actor::user(f.admin)) == auth::admin_error::none);

	CHECK(f.store.holder_at("001234", assigned) == f.sam);
	CHECK(f.store.holder_at("001234", f.clock - 1s) == f.sam);
	CHECK_FALSE(f.store.holder_at("001234", f.clock).has_value());
}

TEST_CASE("a removal hook stamps its roster remove with the time it is handed")
{
	fixture f{"ntr-test-attendance-purge-clock"};
	REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	f.clock += 72h;
	REQUIRE(f.users.remove_user(f.sam, auth::actor::user(f.admin)) == auth::admin_error::none);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_roster_change where kind = 'remove' and "
	                                "at = '2025-11-24T18:00:00.000'") == 1);
}

namespace
{
	attendance::new_entry pressed(long long user_id, std::chrono::sys_seconds at, const std::string& uuid,
	                              long long terminal_id = 1)
	{
		return attendance::new_entry{.user_id         = user_id,
		                             .occurred_at     = at,
		                             .received_at     = at + 2s,
		                             .terminal_id     = terminal_id,
		                             .client_entry_id = uuid,
		                             .source          = attendance::entry_source::terminal};
	}

	attendance::new_entry added(long long user_id, std::chrono::sys_seconds at)
	{
		return attendance::new_entry{.user_id     = user_id,
		                             .occurred_at = at,
		                             .received_at = at + 1h,
		                             .source      = attendance::entry_source::correction};
	}
} // namespace

TEST_CASE("add_entry records an entry and returns its id; a resend is a duplicate and writes nothing")
{
	fixture    f{"ntr-test-attendance-add-entry"};
	const auto path = f.file.path();

	const auto first = f.store.add_entry(pressed(f.sam, f.clock, "uuid-a"));
	CHECK_FALSE(first.duplicate);
	CHECK(first.id > 0);
	const auto second = f.store.add_entry(pressed(f.sam, f.clock + 1h, "uuid-b"));
	CHECK_FALSE(second.duplicate);
	CHECK(second.id != first.id);

	// The same terminal and uuid again: the first entry, unchanged.
	const auto again = f.store.add_entry(pressed(f.sam, f.clock + 5h, "uuid-a"));
	CHECK(again.duplicate);
	CHECK(again.id == first.id);
	CHECK(count_rows(path, "select count(*) from attendance_entry") == 2);

	// The same uuid under another terminal (a rotated key) is the same entry:
	// resends are matched on the id alone.
	const auto other_terminal = f.store.add_entry(pressed(f.sam, f.clock + 2h, "uuid-a", 2));
	CHECK(other_terminal.duplicate);
	CHECK(other_terminal.id == first.id);
	CHECK(count_rows(path, "select count(*) from attendance_entry") == 2);

	// Corrections carry no terminal and no uuid, and two never collide.
	const auto c1 = f.store.add_entry(added(f.sam, f.clock + 3h));
	const auto c2 = f.store.add_entry(added(f.sam, f.clock + 4h));
	CHECK_FALSE(c1.duplicate);
	CHECK_FALSE(c2.duplicate);
	CHECK(c1.id != c2.id);
	CHECK(count_rows(path,
	                 "select count(*) from attendance_entry where source = 'correction' and terminal_id = 0") == 2);
	CHECK(count_rows(path, "select count(*) from attendance_entry") == 4);

	// What was stored is what was given.
	CHECK(count_rows(path, "select count(*) from attendance_entry where client_entry_id = 'uuid-b' and "
	                       "occurred_at = '2025-11-21T19:00:00.000' and received_at = '2025-11-21T19:00:02.000' and "
	                       "source = 'terminal' and terminal_id = 1 and user_id = " +
	                         std::to_string(f.sam)) == 1);

	// A terminal entry without its ids is a caller's mistake, not a row.
	auto no_uuid            = pressed(f.sam, f.clock, "x");
	no_uuid.client_entry_id = std::nullopt;
	CHECK_THROWS_AS(f.store.add_entry(no_uuid), std::invalid_argument);
	auto no_terminal        = pressed(f.sam, f.clock, "x");
	no_terminal.terminal_id = std::nullopt;
	CHECK_THROWS_AS(f.store.add_entry(no_terminal), std::invalid_argument);
	// Terminal 0 is where corrections are filed, and no terminal is below it.
	CHECK_THROWS_AS(f.store.add_entry(pressed(f.sam, f.clock, "zero", 0)), std::invalid_argument);
	CHECK_THROWS_AS(f.store.add_entry(pressed(f.sam, f.clock, "negative", -1)), std::invalid_argument);
	// And a correction never names a terminal.
	auto from_a_terminal        = added(f.sam, f.clock);
	from_a_terminal.terminal_id = 1;
	CHECK_THROWS_AS(f.store.add_entry(from_a_terminal), std::invalid_argument);
	// A terminal entry can never take a correction's id, which would make it
	// a "resend" of that correction.
	CHECK_THROWS_AS(f.store.add_entry(pressed(f.sam, f.clock, "correction-" + std::to_string(c1.id))),
	                std::invalid_argument);
	CHECK(count_rows(path, "select count(*) from attendance_entry") == 4);
}

TEST_CASE(
  "entries_for gives one student's entries from `from` up to but not including `to`, oldest first, with voids marked")
{
	fixture    f{"ntr-test-attendance-entries-for"};
	const auto t0 = f.clock;

	const auto late  = f.store.add_entry(pressed(f.sam, t0 + 2h, "u2")).id;
	const auto early = f.store.add_entry(pressed(f.sam, t0, "u1")).id;
	const auto fix   = f.store.add_entry(added(f.sam, t0 + 1h)).id;
	f.store.add_entry(pressed(f.sam, t0 + 3h, "u3"));    // at `to`: out
	f.store.add_entry(pressed(f.sam, t0 - 1s, "u0"));    // before `from`: out
	f.store.add_entry(pressed(f.ria, t0 + 1h, "ria-1")); // someone else
	execute(f.file.path(),
	        "insert into attendance_void (version, entry_id, voided_by, voided_at, reason) "
	        "values (0, ?, 1, '2025-11-22T10:00:00.000', 'double tap')",
	        late);

	const auto got = f.store.entries_for(f.sam, t0, t0 + 3h);
	REQUIRE(got.size() == 3);
	CHECK(got[0].id == early);
	CHECK(got[0].at == t0);
	CHECK(got[0].terminal);
	CHECK_FALSE(got[0].voided);
	CHECK(got[1].id == fix);
	CHECK(got[1].at == t0 + 1h);
	CHECK_FALSE(got[1].terminal);
	CHECK_FALSE(got[1].voided);
	CHECK(got[2].id == late);
	CHECK(got[2].voided);

	CHECK(f.store.entries_for(f.mentor, t0 - 24h, t0 + 24h).empty());
}

// ── Corrections (attendance spec §1, §5; Review Focus 4) ─────────────────

namespace
{
	// The fixture above, plus a coach who may be granted edit_attendance, the
	// production editor lookup, and the team's zone (corrections log the
	// local day).
	struct correction_fixture: fixture
	{
		explicit correction_fixture(const std::string& stem): fixture{stem}
		{
			attendance::set_team_zone_name("America/Chicago");
			store.set_editors(attendance::editors_from(users));
			coach = users.create_user("cora", "Cora Coach", auth::role::coach, auth::actor::user(admin))->user_id;
		}

		void grant(long long who) { REQUIRE(users.set_attendance_editor(auth::actor::user(admin), who, true)); }

		long long coach{0};
	};
} // namespace

TEST_CASE("a correction from an actor without edit_attendance is refused, and nothing is written")
{
	correction_fixture f{"ntr-test-attendance-correction-refused"};
	const auto         path  = f.file.path();
	const auto         entry = f.store.add_entry(pressed(f.sam, f.clock - 2h, "uuid-a")).id;

	// A coach sees attendance, but correcting it is a per-person grant.
	CHECK(f.store.add_correction(f.coach, f.sam, f.clock - 1h, "forgot") == 0);
	CHECK_FALSE(f.store.void_entry(f.coach, entry, "double tap"));
	// An admin does not hold it implicitly either.
	CHECK(f.store.add_correction(f.admin, f.sam, f.clock - 1h, "forgot") == 0);
	// Nor does the student whose record it is, nor someone with no account.
	CHECK(f.store.add_correction(f.sam, f.sam, f.clock - 1h, "") == 0);
	CHECK(f.store.add_correction(999, f.sam, f.clock - 1h, "") == 0);

	CHECK(count_rows(path, "select count(*) from attendance_entry") == 1);
	CHECK(count_rows(path, "select count(*) from attendance_void") == 0);
	CHECK(count_rows(path, "select count(*) from attendance_correction_log") == 0);
	CHECK(f.store.log_for(f.sam).empty());
}

TEST_CASE("the grant is re-read at the write: removed after it was checked once, the next correction is refused")
{
	correction_fixture f{"ntr-test-attendance-correction-reread"};
	const auto         path = f.file.path();
	f.grant(f.coach);
	REQUIRE(f.store.add_correction(f.coach, f.sam, f.clock - 3h, "") > 0);

	REQUIRE(f.users.set_attendance_editor(auth::actor::user(f.admin), f.coach, false));
	CHECK(f.store.add_correction(f.coach, f.sam, f.clock - 2h, "") == 0);
	CHECK(count_rows(path, "select count(*) from attendance_entry") == 1);
	CHECK(count_rows(path, "select count(*) from attendance_correction_log") == 1);
}

TEST_CASE("without an editor lookup every correction is refused")
{
	correction_fixture f{"ntr-test-attendance-correction-no-lookup"};
	f.grant(f.coach);
	f.store.set_editors({});
	CHECK(f.store.add_correction(f.coach, f.sam, f.clock - 1h, "") == 0);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == 0);
}

TEST_CASE("add_correction records a correction entry and logs who, when, the local day and the reason")
{
	correction_fixture f{"ntr-test-attendance-correction-add"};
	const auto         path = f.file.path();
	f.grant(f.coach);

	// 02:30 UTC on 22 November is 20:30 on 21 November in Chicago: the
	// local day is what the log names.
	const auto at = std::chrono::sys_days{std::chrono::year{2025} / 11 / 22} + 2h + 30min;
	f.clock       = at + 10h;
	const auto id = f.store.add_correction(f.coach, f.sam, at, "  Left without signing out  ");
	REQUIRE(id > 0);

	CHECK(count_rows(path, "select count(*) from attendance_entry where source = 'correction' and terminal_id = 0 "
	                       "and client_entry_id = 'correction-" +
	                         std::to_string(id) + "' and user_id = " + std::to_string(f.sam)) == 1);
	const auto entries = f.store.entries_for(f.sam, at - 1h, at + 1h);
	REQUIRE(entries.size() == 1);
	CHECK(entries[0].id == id);
	CHECK_FALSE(entries[0].terminal);

	const auto log = f.store.log_for(f.sam);
	REQUIRE(log.size() == 1);
	CHECK(log[0].actor_id == f.coach);
	CHECK(log[0].action == attendance::correction_action::added);
	CHECK(log[0].entry_id == id);
	CHECK(log[0].entry_at == at);
	CHECK(log[0].at == f.clock);
	CHECK(log[0].day == std::chrono::year{2025} / 11 / 21);
	CHECK(log[0].reason == "Left without signing out");

	// For an account that does not exist, nothing.
	CHECK(f.store.add_correction(f.coach, 999, at, "") == 0);
	// Nor for a time that has not happened yet.
	CHECK(f.store.add_correction(f.coach, f.sam, f.clock + 1h, "") == 0);
	CHECK(count_rows(path, "select count(*) from attendance_entry") == 1);
}

TEST_CASE("add_correction refuses when the team's time zone is not configured")
{
	correction_fixture f{"ntr-test-attendance-correction-no-zone"};
	f.grant(f.coach);
	const zone_unset_in_scope unset;
	CHECK(f.store.add_correction(f.coach, f.sam, f.clock - 1h, "") == 0);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == 0);
}

TEST_CASE("void_entry needs a reason, sets an entry aside once, keeps the entry, and logs it")
{
	correction_fixture f{"ntr-test-attendance-correction-void"};
	const auto         path  = f.file.path();
	const auto         at    = f.clock - 2h;
	const auto         entry = f.store.add_entry(pressed(f.sam, at, "uuid-a")).id;
	f.grant(f.coach);

	CHECK_FALSE(f.store.void_entry(f.coach, entry, ""));
	CHECK_FALSE(f.store.void_entry(f.coach, entry, "   "));
	CHECK(count_rows(path, "select count(*) from attendance_void") == 0);
	CHECK(count_rows(path, "select count(*) from attendance_correction_log") == 0);

	CHECK(f.store.void_entry(f.coach, entry, " Pressed by a friend "));
	// Once only: a second void of the same entry writes nothing.
	CHECK_FALSE(f.store.void_entry(f.coach, entry, "again"));
	// An entry that does not exist.
	CHECK_FALSE(f.store.void_entry(f.coach, entry + 100, "nothing"));

	// Nothing the terminal sent is edited or deleted.
	CHECK(count_rows(path, "select count(*) from attendance_entry") == 1);
	CHECK(count_rows(path, "select count(*) from attendance_void") == 1);
	const auto entries = f.store.entries_for(f.sam, at - 1h, at + 1h);
	REQUIRE(entries.size() == 1);
	CHECK(entries[0].voided);

	const auto voids = f.store.voids_for(f.sam, at - 1h, at + 1h);
	REQUIRE(voids.size() == 1);
	CHECK(voids[0].entry_id == entry);
	CHECK(voids[0].voided_by == f.coach);
	CHECK(voids[0].reason == "Pressed by a friend");
	CHECK(f.store.voids_for(f.sam, at + 1h, at + 2h).empty());

	const auto log = f.store.log_for(f.sam);
	REQUIRE(log.size() == 1);
	CHECK(log[0].action == attendance::correction_action::voided);
	CHECK(log[0].entry_id == entry);
	CHECK(log[0].entry_at == at);
	CHECK(log[0].reason == "Pressed by a friend");
	CHECK(log[0].day == std::chrono::year{2025} / 11 / 21);
}

TEST_CASE("log_for is one student's corrections, newest first")
{
	correction_fixture f{"ntr-test-attendance-correction-log"};
	f.grant(f.coach);
	const auto first = f.store.add_correction(f.coach, f.sam, f.clock - 5h, "first");
	f.clock += 1min;
	const auto second = f.store.add_correction(f.coach, f.sam, f.clock - 4h, "second");
	f.clock += 1min;
	REQUIRE(f.store.add_correction(f.coach, f.ria, f.clock - 4h, "someone else") > 0);
	f.clock += 1min;
	REQUIRE(f.store.void_entry(f.coach, first, "wrong day"));

	const auto log = f.store.log_for(f.sam);
	REQUIRE(log.size() == 3);
	CHECK(log[0].action == attendance::correction_action::voided);
	CHECK(log[0].entry_id == first);
	CHECK(log[1].entry_id == second);
	CHECK(log[2].entry_id == first);
	CHECK(log[2].action == attendance::correction_action::added);
}

TEST_CASE(
  "entries_between gives every student's entries from `from` up to but not including `to`, grouped by student")
{
	correction_fixture f{"ntr-test-attendance-entries-between"};
	const auto         t0 = f.clock;
	f.store.add_entry(pressed(f.sam, t0, "s1"));
	f.store.add_entry(pressed(f.sam, t0 + 1h, "s2"));
	f.store.add_entry(pressed(f.ria, t0 + 30min, "r1"));
	f.store.add_entry(pressed(f.ria, t0 + 2h, "r2"));    // at `to`: out
	f.store.add_entry(pressed(f.mentor, t0 - 1s, "m1")); // before `from`: out

	const auto got = f.store.entries_between(t0, t0 + 2h);
	REQUIRE(got.size() == 2);
	REQUIRE(got.contains(f.sam));
	REQUIRE(got.contains(f.ria));
	CHECK(got.at(f.sam).size() == 2);
	CHECK(got.at(f.ria).size() == 1);
	CHECK_FALSE(got.contains(f.mentor));
}

TEST_CASE("add_correction refuses an adult with no attendance, and allows a former student whose entries are kept")
{
	correction_fixture f{"ntr-test-attendance-correction-adults"};
	const auto         path = f.file.path();
	f.grant(f.coach);

	// A mentor, an admin and the coach themselves: none is a student and none
	// has an entry, so none has an attendance record to add to.
	for(const auto who: {f.mentor, f.admin, f.coach})
	{
		INFO("account " << who);
		CHECK(f.store.add_correction(f.coach, who, f.clock - 1h, "") == 0);
	}
	CHECK(count_rows(path, "select count(*) from attendance_entry") == 0);
	CHECK(count_rows(path, "select count(*) from attendance_correction_log") == 0);
	CHECK_FALSE(f.store.has_entries(f.mentor));

	// Sam has entries, then graduates to mentor: the entries are kept, and so
	// is the coach's ability to correct them.
	f.store.add_entry(pressed(f.sam, f.clock - 3h, "uuid-grad"));
	REQUIRE(f.users.change_role(f.sam, auth::role::mentor, auth::actor::user(f.admin)) == auth::admin_error::none);
	CHECK(f.store.has_entries(f.sam));
	CHECK(f.store.add_correction(f.coach, f.sam, f.clock - 1h, "left at five") > 0);
}

// ── The forgotten sign-out notice (attendance spec §6) ─────────────────────

namespace
{
	const std::chrono::time_zone* chicago()
	{
		return std::chrono::locate_zone("America/Chicago");
	}

	// A local wall-clock time in Chicago, as an instant.
	std::chrono::sys_seconds chicago_at(std::chrono::year_month_day day, std::chrono::hours h,
	                                    std::chrono::minutes m = std::chrono::minutes{0})
	{
		return chicago()->to_sys(std::chrono::local_days{day} + h + m);
	}

	long long press(attendance::attendance_db& store, long long who, std::chrono::sys_seconds at)
	{
		static int serial = 0;
		const auto n      = std::to_string(++serial);
		return store
		  .add_entry(
		    attendance::new_entry{.user_id         = who,
		                          .occurred_at     = at,
		                          .received_at     = at + 1s,
		                          .terminal_id     = 1,
		                          .client_entry_id = "00000000-0000-4000-9000-" + std::string(12 - n.size(), '0') + n,
		                          .source          = attendance::entry_source::terminal})
		  .id;
	}

	long long correct(attendance::attendance_db& store, long long who, std::chrono::sys_seconds at)
	{
		return store
		  .add_entry(attendance::new_entry{
		    .user_id = who, .occurred_at = at, .received_at = at + 1h, .source = attendance::entry_source::correction})
		  .id;
	}

	using day_list = std::vector<std::chrono::year_month_day>;
} // namespace

TEST_CASE("a forgotten sign-out yesterday is one unseen forgotten day; an open visit today is none")
{
	using namespace std::chrono;
	fixture f{"ntr-test-attendance-notice-yesterday"};
	// Friday 21 November 2025, noon in Chicago (the fixture's clock).
	const auto now = f.clock;

	press(f.store, f.sam, chicago_at(2025y / November / 20, 15h));
	// Today: in, and still in the building. Open, not forgotten.
	press(f.store, f.sam, chicago_at(2025y / November / 21, 9h));
	// The day before yesterday: in and out. Nothing to say.
	press(f.store, f.sam, chicago_at(2025y / November / 19, 15h));
	press(f.store, f.sam, chicago_at(2025y / November / 19, 17h));
	// Another student's forgotten day is not Sam's.
	press(f.store, f.ria, chicago_at(2025y / November / 18, 15h));

	CHECK(f.store.unseen_forgotten_days(f.sam, now, chicago()) == day_list{2025y / November / 20});
	CHECK(f.store.unseen_forgotten_days(f.ria, now, chicago()) == day_list{2025y / November / 18});
	CHECK(f.store.unseen_forgotten_days(f.mentor, now, chicago()).empty());
}

TEST_CASE("unseen forgotten days are newest first, and only this season's")
{
	using namespace std::chrono;
	fixture    f{"ntr-test-attendance-notice-season"};
	const auto now = f.clock;

	press(f.store, f.sam, chicago_at(2025y / November / 3, 15h));
	press(f.store, f.sam, chicago_at(2025y / November / 17, 15h));
	// 1 August is the season's first day; 31 July is last season's last.
	press(f.store, f.sam, chicago_at(2025y / August / 1, 15h));
	press(f.store, f.sam, chicago_at(2025y / July / 31, 15h));

	CHECK(f.store.unseen_forgotten_days(f.sam, now, chicago()) ==
	      day_list{2025y / November / 17, 2025y / November / 3, 2025y / August / 1});
}

TEST_CASE("marking a day seen clears it, once, for that student and that day only")
{
	using namespace std::chrono;
	fixture    f{"ntr-test-attendance-notice-seen"};
	const auto now = f.clock;

	press(f.store, f.sam, chicago_at(2025y / November / 20, 15h));
	press(f.store, f.sam, chicago_at(2025y / November / 17, 15h));
	press(f.store, f.ria, chicago_at(2025y / November / 20, 15h));

	CHECK(f.store.mark_notice_seen(f.sam, 2025y / November / 20));
	// A second mark writes nothing.
	CHECK_FALSE(f.store.mark_notice_seen(f.sam, 2025y / November / 20));
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_notice_seen") == 1);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_notice_seen where user_id = " +
	                                  std::to_string(f.sam) + " and day = '2025-11-20'") == 1);

	CHECK(f.store.unseen_forgotten_days(f.sam, now, chicago()) == day_list{2025y / November / 17});
	CHECK(f.store.unseen_forgotten_days(f.ria, now, chicago()) == day_list{2025y / November / 20});
}

TEST_CASE("a correction supplying the departure clears it, and so does setting the arrival aside")
{
	using namespace std::chrono;
	fixture    f{"ntr-test-attendance-notice-corrected"};
	const auto now = f.clock;

	press(f.store, f.sam, chicago_at(2025y / November / 20, 15h));
	const auto other = press(f.store, f.sam, chicago_at(2025y / November / 17, 15h));
	REQUIRE(f.store.unseen_forgotten_days(f.sam, now, chicago()) ==
	        day_list{2025y / November / 20, 2025y / November / 17});

	REQUIRE(correct(f.store, f.sam, chicago_at(2025y / November / 20, 18h, 30min)) > 0);
	CHECK(f.store.unseen_forgotten_days(f.sam, now, chicago()) == day_list{2025y / November / 17});

	// Setting the arrival aside leaves no visit at all on the day.
	execute(f.file.path(),
	        "insert into attendance_void (version, entry_id, voided_by, voided_at, reason) "
	        "values (0, ?, 1, '2025-11-21T10:00:00.000', 'Pressed for a friend')",
	        other);
	CHECK(f.store.unseen_forgotten_days(f.sam, now, chicago()).empty());
}

TEST_CASE("each attendance_db keeps its own person lookup on a shared connection", "[shared_connection]")
{
	// Two stores on one file and one thread borrow one connection
	// (db/shared_connection.hpp), but what a store was given is its own.
	fixture                   f{"ntr-test-attendance-own-lookup"};
	attendance::attendance_db bare{f.file.path()};
	CHECK(bare.assign_number(f.sam, "001234") == "Only a student can have an attendance number.");
	CHECK_FALSE(f.store.assign_number(f.sam, "001234").has_value());
	CHECK(bare.number_of(f.sam) == "001234");
}

TEST_CASE("an attendance number given, changed or taken away moves the accounts revision")
{
	// /admin/accounts draws a student's number (spec
	// 2026-12-15-dynamic-updates-design.md): the list's revision is raised
	// after each write here commits.
	fixture    f{"ntr-test-attendance-accounts-revision"};
	const auto moved = [](auto write) {
		const auto before = auth::accounts_revision_now();
		write();
		return auth::accounts_revision_now() != before;
	};
	f.store.set_editors([](long long actor) { return actor == 42; });
	CHECK(moved([&] { REQUIRE_FALSE(f.store.assign_number(f.sam, "001234").has_value()); }));
	CHECK(moved([&] { REQUIRE_FALSE(f.store.assign_number_as(42, f.sam, "001235").has_value()); }));
	CHECK(moved([&] { REQUIRE_FALSE(f.store.remove_number_as(42, f.sam).has_value()); }));
	CHECK(moved([&] { REQUIRE_FALSE(f.store.assign_number(f.ria, "000077").has_value()); }));
	CHECK(moved([&] { f.store.remove_number(f.ria); }));
}
