#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

#include "attendance/attendance_db.hpp"
#include "attendance/schedule_db.hpp"
#include "attendance/schedule_rules.hpp"
#include "attendance/team_clock.hpp"
#include "auth/user_db.hpp"
#include "temp_path.hpp"

namespace
{
	using namespace std::chrono_literals;
	using attendance::schedule_error;
	using std::chrono::day;
	using std::chrono::month;
	using std::chrono::year;
	using std::chrono::year_month_day;

	struct scratch
	{
		std::filesystem::path dir;
		std::string           db;
	};

	// A directory of its own, so an upgrade's backup (backups/ beside the
	// file) lands where the test can look and nowhere shared.
	scratch make_scratch(std::string_view stem)
	{
		scratch s;
		s.dir = test_support::unique_temp_path(stem);
		std::filesystem::create_directories(s.dir);
		s.db = (s.dir / "northtown.db").string();
		return s;
	}

	long long raw_count(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           n = s.query<long long>(sql).resultValue();
		t.commit();
		return n;
	}

	void raw_exec(const std::string& path, const std::vector<std::string>& statements)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		for(const auto& sql: statements)
		{
			s.execute(sql);
		}
		t.commit();
	}

	// The columns of `table`, in order, as "name type notnull".
	std::vector<std::string> columns(const std::string& path, const std::string& table)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		using row = std::tuple<std::string, std::string, int>;
		std::vector<std::string> out;
		for(const auto& [name, type, notnull]:
		    s.query<row>("select name, type, \"notnull\" from pragma_table_info('" + table + "') order by cid")
		      .resultList())
		{
			out.push_back(name + " " + type + " " + std::to_string(notnull));
		}
		t.commit();
		return out;
	}

	constexpr const char* attendance_version =
	  "select coalesce(max(version), 0) from schema_version where domain = 'attendance'";
	constexpr const char* new_tables = "select count(*) from sqlite_master where type = 'table' and name in "
	                                   "('attendance_schedule', 'attendance_meeting', "
	                                   "'attendance_schedule_student')";

	year_month_day ymd(int y, unsigned m, unsigned d)
	{
		return year_month_day{year{y}, month{m}, day{d}};
	}

	attendance::meeting at(year_month_day d, int start_h, int start_m, int end_h, int end_m, long long id = 0)
	{
		return attendance::meeting{.id    = id,
		                           .day   = d,
		                           .start = std::chrono::hours{start_h} + std::chrono::minutes{start_m},
		                           .end   = std::chrono::hours{end_h} + std::chrono::minutes{end_m}};
	}

	struct fixture
	{
		explicit fixture(std::string_view stem): file{make_scratch(stem)}
		{
			attendance::set_team_zone_name("America/Chicago");
			admin = users.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
			sam   = users.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;
			ana   = users.create_user("ana", "Ana", auth::role::student, auth::actor::system())->user_id;
			max   = users.create_user("max", "Max", auth::role::mentor, auth::actor::system())->user_id;
		}

		long long rows(const std::string& sql) const { return raw_count(file.db, sql); }

		scratch                   file;
		auth::user_db             users{file.db};
		attendance::attendance_db store{file.db, attendance::people_from(users)};
		attendance::schedule_db   schedules{store, attendance::people_from(users)};
		long long                 admin{0};
		long long                 sam{0};
		long long                 ana{0};
		long long                 max{0};
	};
} // namespace

TEST_CASE("schedules: a version 1 attendance database is migrated to 3, backed up first", "[schedule_db]")
{
	// A fresh database from this build, at version 3 ...
	const auto fresh = make_scratch("schedules-migration-fresh");
	std::thread{[&] {
		auth::user_db             users{fresh.db};
		attendance::attendance_db opened{fresh.db, attendance::people_from(users)};
	}}.join();
	REQUIRE(raw_count(fresh.db, attendance_version) == 3);
	REQUIRE(raw_count(fresh.db, new_tables) == 3);

	// ... and one as the live site holds it, at version 1 with a number and
	// an entry.
	const auto old = make_scratch("schedules-migration-old");
	long long  sam = 0;
	std::thread{[&] {
		auth::user_db             users{old.db};
		attendance::attendance_db opened{old.db, attendance::people_from(users)};
		sam = users.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;
		CHECK_FALSE(opened.assign_number(sam, "001234").has_value());
		const auto when = std::chrono::sys_days{ymd(2026, 11, 2)} + 21h;
		opened.add_entry(attendance::new_entry{.user_id         = sam,
		                                       .occurred_at     = when,
		                                       .received_at     = when,
		                                       .terminal_id     = 1,
		                                       .client_entry_id = "11111111-2222-3333-4444-555555555555"});
	}}.join();
	raw_exec(old.db, {"drop table attendance_extra_credit", "drop table attendance_schedule",
	                  "drop table attendance_meeting", "drop table attendance_schedule_student",
	                  "update schema_version set version = 1 where domain = 'attendance'"});
	REQUIRE(raw_count(old.db, attendance_version) == 1);
	REQUIRE(raw_count(old.db, new_tables) == 0);
	REQUIRE_FALSE(std::filesystem::exists(old.dir / "backups"));

	std::thread{[&] {
		auth::user_db             users{old.db};
		attendance::attendance_db migrated{old.db, attendance::people_from(users)};
		CHECK(migrated.schema_version() == 3);
		CHECK(raw_count(old.db, attendance_version) == 3);
		CHECK(raw_count(old.db, new_tables) == 3);
		for(const std::string table:
		    {"attendance_schedule", "attendance_meeting", "attendance_schedule_student", "attendance_extra_credit"})
		{
			INFO(table);
			CHECK(columns(old.db, table) == columns(fresh.db, table));
		}
		// The number and the entry kept, and the new tables usable.
		CHECK(migrated.number_of(sam) == "001234");
		CHECK(raw_count(old.db, "select count(*) from attendance_entry") == 1);
		attendance::schedule_db schedules{migrated, attendance::people_from(users)};
		const auto              s = schedules.create("Build season", "80");
		CHECK(s.has_value());
		CHECK((s.has_value() && schedules.assign(*s, {sam}, ymd(2027, 1, 4)) == 1));
	}}.join();

	// The upgrade's backup, of the version 1 file.
	std::vector<std::filesystem::path> backups;
	for(const auto& entry: std::filesystem::directory_iterator{old.dir / "backups"})
	{
		backups.push_back(entry.path());
	}
	REQUIRE(backups.size() == 1);
	CHECK(backups.front().filename().string().find("-before-attendance-v1-to-v3.db") != std::string::npos);
	CHECK(raw_count(backups.front().string(), attendance_version) == 1);
	CHECK(raw_count(backups.front().string(), "select count(*) from attendance_entry") == 1);

	// A fresh database takes no backup.
	CHECK_FALSE(std::filesystem::exists(fresh.dir / "backups"));
}

TEST_CASE("schedules: a later version finds the tables already there and only stamps", "[schedule_db]")
{
	const auto file = make_scratch("schedules-migration-present");
	std::thread{[&] { attendance::attendance_db opened{file.db}; }}.join();
	raw_exec(file.db, {"update schema_version set version = 1 where domain = 'attendance'"});
	std::thread{[&] {
		attendance::attendance_db opened{file.db};
		CHECK(raw_count(file.db, attendance_version) == 3);
		CHECK(raw_count(file.db, new_tables) == 3);
	}}.join();
}

TEST_CASE("schedules: a version 2 database gains the extra-credit table at 3, meetings intact", "[schedule_db]")
{
	const auto old = make_scratch("schedules-migration-v2");
	long long  s   = 0;
	std::thread{[&] {
		attendance::set_team_zone_name("America/Chicago");
		auth::user_db             users{old.db};
		attendance::attendance_db opened{old.db, attendance::people_from(users)};
		attendance::schedule_db   schedules{opened, attendance::people_from(users)};
		s = *schedules.create("Build season", "80");
		REQUIRE(schedules.add_meeting(s, at(ymd(2027, 1, 4), 15, 0, 18, 0)).has_value());
	}}.join();
	raw_exec(old.db, {"drop table attendance_extra_credit",
	                  "update schema_version set version = 2 where domain = 'attendance'"});
	REQUIRE(raw_count(old.db, "select count(*) from sqlite_master where name = 'attendance_extra_credit'") == 0);
	std::thread{[&] {
		auth::user_db             users{old.db};
		attendance::attendance_db migrated{old.db, attendance::people_from(users)};
		CHECK(migrated.schema_version() == 3);
		CHECK(raw_count(old.db, attendance_version) == 3);
		CHECK(raw_count(old.db, "select count(*) from sqlite_master where name = 'attendance_extra_credit'") == 1);
		CHECK(raw_count(old.db, "select count(*) from sqlite_master where name = "
		                        "'idx_attendance_extra_credit_schedule_day'") == 1);
		attendance::schedule_db schedules{migrated, attendance::people_from(users)};
		CHECK(schedules.meetings_of(s).size() == 1);
		CHECK(schedules.extra_credit_of(s).empty());
	}}.join();

	// The upgrade's backup, of the version 2 file.
	std::vector<std::filesystem::path> backups;
	for(const auto& entry: std::filesystem::directory_iterator{old.dir / "backups"})
	{
		backups.push_back(entry.path());
	}
	REQUIRE(backups.size() == 1);
	CHECK(backups.front().filename().string().find("-before-attendance-v2-to-v3.db") != std::string::npos);
	CHECK(raw_count(backups.front().string(), attendance_version) == 2);
	CHECK(raw_count(backups.front().string(), "select count(*) from attendance_meeting") == 1);
}

TEST_CASE("schedules: extra-credit windows", "[schedule_db]")
{
	fixture    f{"schedules-extra-credit"};
	const auto s = *f.schedules.create("Build season", "80");
	const auto d = ymd(2027, 1, 4);
	const auto w = [](year_month_day day, int sh, int sm, int eh, int em, long long id = 0) {
		const auto m = at(day, sh, sm, eh, em, id);
		return attendance::extra_credit{.id = id, .day = m.day, .start = m.start, .end = m.end};
	};

	// Before the first meeting and after the last, with none: accepted.
	const auto b = f.schedules.add_extra_credit(s, w(d, 9, 0, 10, 0));
	REQUIRE(b.has_value());
	REQUIRE(f.schedules.add_meeting(s, at(d, 15, 0, 18, 0)).has_value());
	REQUIRE(f.schedules.add_meeting(s, at(d, 18, 0, 19, 0)).has_value());
	const auto before = f.schedules.add_extra_credit(s, w(ymd(2026, 12, 20), 9, 0, 10, 0));
	const auto after  = f.schedules.add_extra_credit(s, w(ymd(2027, 2, 1), 9, 0, 10, 0));
	REQUIRE(before.has_value());
	REQUIRE(after.has_value());
	const auto list = f.schedules.extra_credit_of(s);
	REQUIRE(list.size() == 3);
	CHECK(list[0] == w(ymd(2026, 12, 20), 9, 0, 10, 0, *before));
	CHECK(list[1] == w(d, 9, 0, 10, 0, *b));
	CHECK(list[2] == w(ymd(2027, 2, 1), 9, 0, 10, 0, *after));
	// A window is never a meeting.
	const auto summary = f.schedules.schedules();
	REQUIRE(summary.size() == 1);
	CHECK(summary[0].first == at(d, 15, 0, 18, 0, summary[0].first->id));
	CHECK(summary[0].last->start == 18h);
	CHECK(f.schedules.meetings_of(s).size() == 2);

	CHECK(f.schedules.add_extra_credit(s, w(d, 11, 0, 10, 0)).error() == schedule_error::window_bad_times);
	CHECK(f.schedules.add_extra_credit(s, w(d, 11, 0, 11, 0)).error() == schedule_error::window_bad_times);
	CHECK(f.schedules.add_extra_credit(s, w(ymd(2027, 3, 14), 2, 10, 2, 40)).error() ==
	      schedule_error::window_bad_times);
	CHECK(f.schedules.add_extra_credit(s + 100, w(d, 9, 0, 10, 0)).error() == schedule_error::not_found);
	// Wholly inside two adjoining meetings, and partly inside.
	CHECK(f.schedules.add_extra_credit(s, w(d, 16, 0, 18, 30)).error() == schedule_error::all_in_meetings);
	CHECK(f.schedules.add_extra_credit(s, w(d, 18, 30, 19, 30)).has_value());
	CHECK(f.schedules.extra_credit_of(s).size() == 4);

	// Update and remove: this schedule's only.
	CHECK(f.schedules.update_extra_credit(s, w(d, 8, 0, 9, 30, *b)).has_value());
	CHECK(f.schedules.update_extra_credit(s, w(d, 16, 0, 17, 0, *b)).error() == schedule_error::all_in_meetings);
	CHECK(f.schedules.update_extra_credit(s, w(d, 12, 0, 11, 0, *b)).error() == schedule_error::window_bad_times);
	const auto other = *f.schedules.create("Other", "80");
	CHECK(f.schedules.update_extra_credit(other, w(d, 8, 0, 9, 0, *b)).error() == schedule_error::window_gone);
	CHECK(f.schedules.remove_extra_credit(other, *b).error() == schedule_error::window_gone);
	REQUIRE(f.schedules.remove_extra_credit(s, *b).has_value());
	CHECK(f.schedules.remove_extra_credit(s, *b).error() == schedule_error::window_gone);
	CHECK(f.schedules.update_extra_credit(s, w(d, 8, 0, 9, 0, *b)).error() == schedule_error::window_gone);
	CHECK(f.schedules.extra_credit_of(s).size() == 3);

	// Removing the schedule takes its windows.
	REQUIRE(f.schedules.remove(s).has_value());
	CHECK(f.schedules.extra_credit_of(s).empty());
	CHECK(f.rows("select count(*) from attendance_extra_credit where schedule_id = " + std::to_string(s)) == 0);
}

TEST_CASE("schedules: a window's update and remove on a missing schedule, and into the spring gap",
          "[schedule_db]")
{
	fixture    f{"schedules-extra-credit-missing"};
	const auto s = *f.schedules.create("Build season", "80");
	const auto w =
	  *f.schedules.add_extra_credit(s, attendance::extra_credit{.day = ymd(2027, 3, 13), .start = 9h, .end = 10h});
	// No such schedule: not_found, before the window is looked for.
	CHECK(f.schedules
	        .update_extra_credit(s + 100,
	                             attendance::extra_credit{.id = w, .day = ymd(2027, 3, 13), .start = 9h, .end = 11h})
	        .error() == schedule_error::not_found);
	CHECK(f.schedules.remove_extra_credit(s + 100, w).error() == schedule_error::not_found);
	// 2027-03-14 in Chicago: 2:10 to 2:40 does not happen.
	CHECK(f.schedules
	        .update_extra_credit(
	          s, attendance::extra_credit{.id = w, .day = ymd(2027, 3, 14), .start = 2h + 10min, .end = 2h + 40min})
	        .error() == schedule_error::window_bad_times);
	// Nothing was written.
	REQUIRE(f.schedules.extra_credit_of(s).size() == 1);
	CHECK(f.schedules.extra_credit_of(s).front() ==
	      attendance::extra_credit{.id = w, .day = ymd(2027, 3, 13), .start = 9h, .end = 10h});
}

TEST_CASE("schedules: at most 1,000 extra-credit windows", "[schedule_db]")
{
	fixture                  f{"schedules-extra-credit-max"};
	const auto               s = *f.schedules.create("Build season", "80");
	std::vector<std::string> inserts;
	for(int i = 0; i < attendance::extra_credit_max; ++i)
	{
		inserts.push_back("insert into attendance_extra_credit (version, schedule_id, day, start_minute, end_minute) "
		                  "values (0, " +
		                  std::to_string(s) + ", '2027-01-04', " + std::to_string(i % 600) + ", " +
		                  std::to_string(i % 600 + 1) + ")");
	}
	raw_exec(f.file.db, inserts);
	const auto extra = attendance::extra_credit{.day = ymd(2027, 1, 5), .start = 9h, .end = 10h};
	CHECK(f.schedules.add_extra_credit(s, extra).error() == schedule_error::too_many_windows);
	CHECK(f.rows("select count(*) from attendance_extra_credit") == attendance::extra_credit_max);
}

TEST_CASE("schedules: create, names and thresholds", "[schedule_db]")
{
	fixture    f{"schedules-create"};
	const auto id = f.schedules.create("Build season", "80");
	REQUIRE(id.has_value());
	CHECK(f.schedules.find(*id) == attendance::schedule_entry{.id = *id, .name = "Build season", .threshold = 80});
	CHECK(f.schedules.create("build SEASON", "80").error() == schedule_error::name_taken);
	CHECK(f.schedules.create("Off season", "101").error() == schedule_error::bad_threshold);
	CHECK(f.schedules.create("   ", "80").error() == schedule_error::blank_name);
	CHECK_FALSE(f.schedules.find(*id + 100).has_value());

	REQUIRE(f.schedules.update(*id, "Build", "75").has_value());
	CHECK(f.schedules.find(*id) == attendance::schedule_entry{.id = *id, .name = "Build", .threshold = 75});
	// Its own name, in another case, is not taken.
	CHECK(f.schedules.update(*id, "BUILD", "75%").has_value());
	CHECK(f.schedules.update(*id + 100, "Gone", "75").error() == schedule_error::not_found);

	const auto other = f.schedules.create("Alpha camp", "60");
	REQUIRE(other.has_value());
	CHECK(f.schedules.update(*other, "build", "60").error() == schedule_error::name_taken);
	const auto list = f.schedules.schedules();
	REQUIRE(list.size() == 2);
	CHECK(list[0].schedule.name == "Alpha camp");
	CHECK(list[1].schedule.name == "BUILD");
	CHECK(list[1].students == 0);
	CHECK_FALSE(list[1].first.has_value());
}

TEST_CASE("schedules: meetings are refused when they overlap, edited and removed", "[schedule_db]")
{
	fixture    f{"schedules-meetings"};
	const auto s = *f.schedules.create("Build season", "80");
	const auto d = ymd(2027, 1, 4);

	const auto first = f.schedules.add_meeting(s, at(d, 15, 0, 18, 0));
	REQUIRE(first.has_value());
	CHECK(f.schedules.add_meeting(s, at(d, 17, 0, 19, 0)).error() == schedule_error::overlaps);
	const auto second = f.schedules.add_meeting(s, at(d, 18, 0, 19, 0));
	REQUIRE(second.has_value());
	CHECK(f.schedules.add_meeting(s, at(d, 19, 0, 18, 0)).error() == schedule_error::bad_times);
	CHECK(f.schedules.add_meeting(s + 100, at(d, 8, 0, 9, 0)).error() == schedule_error::not_found);
	const auto earlier = f.schedules.add_meeting(s, at(ymd(2027, 1, 2), 9, 0, 12, 0));
	REQUIRE(earlier.has_value());

	CHECK(f.schedules.update_meeting(s, at(d, 16, 0, 17, 0, *second)).error() == schedule_error::overlaps);
	CHECK(f.schedules.update_meeting(s, at(d, 18, 0, 19, 0, *second)).has_value());
	CHECK(f.schedules.update_meeting(s, at(d, 19, 0, 20, 30, *second)).has_value());
	CHECK(f.schedules.update_meeting(s, at(d, 8, 0, 9, 0, *second + 100)).error() == schedule_error::meeting_gone);

	const auto list = f.schedules.meetings_of(s);
	REQUIRE(list.size() == 3);
	CHECK(list[0] == at(ymd(2027, 1, 2), 9, 0, 12, 0, *earlier));
	CHECK(list[1] == at(d, 15, 0, 18, 0, *first));
	CHECK(list[2] == at(d, 19, 0, 20, 30, *second));

	const auto summary = f.schedules.schedules();
	REQUIRE(summary.size() == 1);
	CHECK(summary[0].first == list[0]);
	CHECK(summary[0].last == list[2]);

	REQUIRE(f.schedules.remove_meeting(s, *first).has_value());
	CHECK(f.schedules.remove_meeting(s, *first).error() == schedule_error::meeting_gone);
	CHECK(f.schedules.meetings_of(s).size() == 2);
	// Another schedule's meeting is gone as far as this one is concerned.
	const auto other = *f.schedules.create("Other", "80");
	CHECK(f.schedules.remove_meeting(other, *second).error() == schedule_error::meeting_gone);
	CHECK(f.schedules.update_meeting(other, at(d, 8, 0, 9, 0, *second)).error() == schedule_error::meeting_gone);
}

TEST_CASE("schedules: a meeting wholly inside the hour the spring change skips is refused", "[schedule_db]")
{
	fixture    f{"schedules-spring-gap"};
	const auto s = *f.schedules.create("Build season", "80");
	// 2027-03-14 in Chicago: 2:00 to 3:00 does not happen.
	CHECK(f.schedules.add_meeting(s, at(ymd(2027, 3, 14), 2, 10, 2, 40)).error() == schedule_error::bad_times);
	// Across the gap is a real (shorter) meeting.
	const auto across = f.schedules.add_meeting(s, at(ymd(2027, 3, 14), 1, 30, 3, 30));
	REQUIRE(across.has_value());
	CHECK(f.schedules.update_meeting(s, at(ymd(2027, 3, 14), 2, 5, 2, 55, *across)).error() ==
	      schedule_error::bad_times);

	// A pattern skips the date, counted apart from any overlap (the preview
	// too), and adds the rest.
	const auto          weekly = *f.schedules.create("Sundays", "80");
	attendance::pattern p{.days  = {std::chrono::Sunday},
	                      .start = 2h + 10min,
	                      .end   = 2h + 40min,
	                      .first = ymd(2027, 3, 7),
	                      .last  = ymd(2027, 3, 21)};
	const auto          preview = attendance::plan_pattern(p, {}, *attendance::team_zone());
	REQUIRE(preview.has_value());
	CHECK(preview->to_add.size() == 2);
	CHECK(preview->skipped == 0);
	CHECK(preview->no_time == 1);
	const auto added = f.schedules.add_pattern(weekly, p);
	REQUIRE(added.has_value());
	CHECK(added->added == 2);
	CHECK(added->skipped == 0);
	CHECK(added->no_time == 1);

	// Only that date in the pattern: nothing to add.
	const auto lone = *f.schedules.create("One Sunday", "80");
	p.first         = ymd(2027, 3, 14);
	p.last          = ymd(2027, 3, 14);
	CHECK(f.schedules.add_pattern(lone, p).error() == schedule_error::nothing_to_add);
}

TEST_CASE("schedules: a pattern re-plans under the lock and says what it skipped", "[schedule_db]")
{
	fixture             f{"schedules-pattern"};
	const auto          s = *f.schedules.create("Build season", "80");
	attendance::pattern p{.days  = {std::chrono::Monday, std::chrono::Wednesday},
	                      .start = 15h,
	                      .end   = 18h,
	                      .first = ymd(2027, 1, 4),
	                      .last  = ymd(2027, 1, 13)};
	// The preview, read before another tab adds a meeting.
	const auto preview = attendance::plan_pattern(p, f.schedules.meetings_of(s));
	REQUIRE(preview.has_value());
	CHECK(preview->to_add.size() == 4);
	REQUIRE(f.schedules.add_meeting(s, at(ymd(2027, 1, 6), 15, 30, 16, 30)).has_value());

	const auto added = f.schedules.add_pattern(s, p);
	REQUIRE(added.has_value());
	CHECK(added->added == 3);
	CHECK(added->skipped == 1);
	CHECK(f.schedules.meetings_of(s).size() == 4);
	// Again: every date overlaps now.
	CHECK(f.schedules.add_pattern(s, p).error() == schedule_error::nothing_to_add);
	CHECK(f.schedules.add_pattern(s + 100, p).error() == schedule_error::not_found);

	// The 1,000 limit.
	const auto big  = *f.schedules.create("Every day", "80");
	auto       year = attendance::pattern{.days  = {std::chrono::Sunday, std::chrono::Monday, std::chrono::Tuesday,
	                                                std::chrono::Wednesday, std::chrono::Thursday, std::chrono::Friday,
	                                                std::chrono::Saturday},
	                                      .start = 8h,
	                                      .end   = 9h,
	                                      .first = ymd(2027, 1, 1),
	                                      .last  = ymd(2027, 12, 31)};
	REQUIRE(f.schedules.add_pattern(big, year)->added == 365);
	year.start = 9h;
	year.end   = 10h;
	REQUIRE(f.schedules.add_pattern(big, year)->added == 365);
	year.start = 10h;
	year.end   = 11h;
	CHECK(f.schedules.add_pattern(big, year).error() == schedule_error::too_many_meetings);
	CHECK(f.schedules.meetings_of(big).size() == 730);
}

TEST_CASE("schedules: a single meeting past the 1,000 limit is refused", "[schedule_db]")
{
	fixture    f{"schedules-meeting-limit"};
	const auto s    = *f.schedules.create("Every day", "80");
	auto       year = attendance::pattern{.days  = {std::chrono::Sunday, std::chrono::Monday, std::chrono::Tuesday,
	                                                std::chrono::Wednesday, std::chrono::Thursday, std::chrono::Friday,
	                                                std::chrono::Saturday},
	                                      .start = 8h,
	                                      .end   = 9h,
	                                      .first = ymd(2027, 1, 1),
	                                      .last  = ymd(2027, 12, 31)};
	REQUIRE(f.schedules.add_pattern(s, year)->added == 365);
	year.start = 9h;
	year.end   = 10h;
	REQUIRE(f.schedules.add_pattern(s, year)->added == 365);
	year.start = 10h;
	year.end   = 11h;
	year.last  = ymd(2027, 9, 27); // 270 more: 1,000
	REQUIRE(f.schedules.add_pattern(s, year)->added == 270);
	CHECK(f.schedules.add_meeting(s, at(ymd(2027, 1, 1), 12, 0, 13, 0)).error() ==
	      schedule_error::too_many_meetings);
	CHECK(f.schedules.meetings_of(s).size() == 1000);
}

TEST_CASE("schedules: assign is all or nothing and skips the already assigned", "[schedule_db]")
{
	fixture    f{"schedules-assign"};
	const auto s  = *f.schedules.create("Build season", "80");
	const auto d  = ymd(2027, 1, 4);
	const auto d2 = ymd(2027, 2, 1);

	const auto refused = f.schedules.assign(s, {f.sam, f.max}, d);
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error().error == schedule_error::not_a_student);
	CHECK(refused.error().user_id == f.max);
	CHECK(f.schedules.assignments_of(s).empty());
	// An account that does not exist is no student either.
	CHECK(f.schedules.assign(s, {f.sam, 9999}, d).error().user_id == 9999);
	CHECK(f.schedules.assign(s + 100, {f.sam}, d).error().error == schedule_error::not_found);

	CHECK(f.schedules.assign(s, {f.sam}, d) == 1);
	CHECK(f.schedules.assign(s, {f.sam, f.ana}, d2) == 1);
	const auto list = f.schedules.assignments_of(s);
	REQUIRE(list.size() == 2);
	CHECK(list[0] == attendance::assignment{.user_id = f.sam, .from = d});
	CHECK(list[1] == attendance::assignment{.user_id = f.ana, .from = d2});
	CHECK(f.schedules.schedules()[0].students == 2);

	const auto other = *f.schedules.create("Alpha", "70");
	CHECK(f.schedules.assign(other, {f.sam}, d2) == 1);
	const auto mine = f.schedules.assignments_for(f.sam);
	REQUIRE(mine.size() == 2);
	CHECK(mine[0].first.name == "Alpha");
	CHECK(mine[0].second.from == d2);
	CHECK(mine[1].first.name == "Build season");
	CHECK(mine[1].second.from == d);
}

TEST_CASE("schedules: assign re-reads the role under its lock", "[schedule_db]")
{
	fixture    f{"schedules-assign-role"};
	const auto s = *f.schedules.create("Build season", "80");
	REQUIRE(f.users.change_role(f.sam, auth::role::mentor, auth::actor::user(f.admin)) == auth::admin_error::none);
	const auto refused = f.schedules.assign(s, {f.sam}, ymd(2027, 1, 4));
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error().error == schedule_error::not_a_student);
	CHECK(refused.error().user_id == f.sam);
	CHECK(f.schedules.assignments_of(s).empty());
}

TEST_CASE("schedules: change_from and unassign refuse what is gone", "[schedule_db]")
{
	fixture    f{"schedules-unassign"};
	const auto s = *f.schedules.create("Build season", "80");
	REQUIRE(f.schedules.assign(s, {f.sam}, ymd(2027, 1, 4)) == 1);

	REQUIRE(f.schedules.change_from(s, f.sam, ymd(2027, 1, 11)).has_value());
	CHECK(f.schedules.assignments_of(s)[0].from == ymd(2027, 1, 11));
	CHECK(f.schedules.change_from(s + 100, f.sam, ymd(2027, 1, 11)).error() == schedule_error::not_found);

	REQUIRE(f.schedules.unassign(s, f.sam).has_value());
	CHECK(f.schedules.unassign(s, f.sam).error() == schedule_error::not_assigned);
	CHECK(f.schedules.change_from(s, f.sam, ymd(2027, 1, 18)).error() == schedule_error::not_assigned);
	CHECK(f.schedules.assignments_of(s).empty());
}

TEST_CASE("schedules: remove takes its meetings and assignments in one write", "[schedule_db]")
{
	fixture    f{"schedules-remove"};
	const auto s     = *f.schedules.create("Build season", "80");
	const auto other = *f.schedules.create("Other", "80");
	const auto d     = ymd(2027, 1, 4);
	for(const auto id: {s, other})
	{
		REQUIRE(f.schedules.add_meeting(id, at(d, 15, 0, 18, 0)).has_value());
		REQUIRE(f.schedules.add_meeting(id, at(ymd(2027, 1, 6), 15, 0, 18, 0)).has_value());
		REQUIRE(f.schedules.assign(id, {f.sam, f.ana}, d) == 2);
	}
	const auto when = std::chrono::sys_days{d} + 21h;
	f.store.add_entry(attendance::new_entry{.user_id         = f.sam,
	                                        .occurred_at     = when,
	                                        .received_at     = when,
	                                        .terminal_id     = 1,
	                                        .client_entry_id = "11111111-2222-3333-4444-555555555555"});
	const auto entries = f.store.entries_for(f.sam, when - 24h, when + 24h).size();

	REQUIRE(f.schedules.remove(s).has_value());
	const auto sid = std::to_string(s);
	const auto oid = std::to_string(other);
	CHECK(f.rows("select count(*) from attendance_meeting where schedule_id = " + sid) == 0);
	CHECK(f.rows("select count(*) from attendance_schedule_student where schedule_id = " + sid) == 0);
	CHECK(f.rows("select count(*) from attendance_schedule where id = " + sid) == 0);
	CHECK(f.rows("select count(*) from attendance_meeting where schedule_id = " + oid) == 2);
	CHECK(f.rows("select count(*) from attendance_schedule_student where schedule_id = " + oid) == 2);
	CHECK(f.schedules.remove(s).error() == schedule_error::not_found);
	CHECK_FALSE(f.schedules.find(s).has_value());
	CHECK(f.store.entries_for(f.sam, when - 24h, when + 24h).size() == entries);
	CHECK(entries == 1);
}

TEST_CASE("schedules: a write inside an open transaction answers failed and writes nothing", "[schedule_db]")
{
	fixture    f{"schedules-nested"};
	const auto s = *f.schedules.create("Build season", "80");
	REQUIRE(f.schedules.add_meeting(s, at(ymd(2027, 1, 4), 15, 0, 18, 0)).has_value());
	{
		Wt::Dbo::Transaction open{f.schedules.session_for_test()};
		// Wt::Dbo opens a transaction at its first statement.
		REQUIRE(f.schedules.session_for_test().query<int>("select 1").resultValue() == 1);
		CHECK(f.schedules.create("Other", "80").error() == schedule_error::failed);
		CHECK(f.schedules.update(s, "Renamed", "80").error() == schedule_error::failed);
		CHECK(f.schedules.add_meeting(s, at(ymd(2027, 1, 5), 15, 0, 18, 0)).error() == schedule_error::failed);
		CHECK(f.schedules.assign(s, {f.sam}, ymd(2027, 1, 4)).error().error == schedule_error::failed);
		CHECK(f.schedules.remove(s).error() == schedule_error::failed);
		open.commit();
	}
	CHECK(f.rows("select count(*) from attendance_schedule") == 1);
	CHECK(f.rows("select count(*) from attendance_meeting") == 1);
	CHECK(f.rows("select count(*) from attendance_schedule_student") == 0);
	CHECK(f.schedules.find(s)->name == "Build season");
}
