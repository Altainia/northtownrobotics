#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "auth/auth_schema.hpp"
#include "auth/user_db.hpp"
#include "db/migrator.hpp"
#include "temp_path.hpp"

// The auth domain's version 2: a parent no longer holds the drafting grant,
// and keeps the right to upload photos that drafting included.

namespace
{
	struct scratch
	{
		std::filesystem::path dir;
		std::string           db;
	};

	// A directory of its own, so the upgrade's backup lands where this test
	// can look and nowhere shared.
	scratch make_scratch(std::string_view stem)
	{
		scratch s;
		s.dir = test_support::unique_temp_path(stem);
		std::filesystem::create_directories(s.dir);
		s.db = (s.dir / "northtown.db").string();
		return s;
	}

	int raw_int(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           n = s.query<int>(sql).resultValue();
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

	int auth_version(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           v = db::migrator::current_version(s, "auth");
		t.commit();
		return v;
	}

	// Opened on a thread of its own, so its connection closes when the thread
	// ends and the next open runs the migrator afresh.
	void open_on_own_thread(const std::string& path)
	{
		std::thread{[&path] { auth::user_db opened{path}; }}.join();
	}

	// A database as the live site holds it: version 1, a parent and a student
	// each holding drafting (with uploading only on the student's second
	// account), and a mentor.
	struct seeded
	{
		scratch   s;
		long long parent{0};
		long long parent_both{0};
		long long student{0};
		long long mentor{0};
	};

	seeded make_version_one(std::string_view stem)
	{
		seeded out;
		out.s = make_scratch(stem);
		{
			auth::user_db db{out.s.db};
			const auto    sys = auth::actor::system();
			out.parent        = db.create_user("pat", "Pat", auth::role::parent, sys)->user_id;
			out.parent_both   = db.create_user("pam", "Pam", auth::role::parent, sys)->user_id;
			out.student       = db.create_user("sam", "Sam", auth::role::student, sys)->user_id;
			out.mentor        = db.create_user("mona", "Mona", auth::role::mentor, sys)->user_id;
		}
		raw_exec(out.s.db, {"update auth_user set content_drafter = 1 where id in (" + std::to_string(out.parent) +
		                      ", " + std::to_string(out.parent_both) + ", " + std::to_string(out.student) + ")",
		                    "update auth_user set photo_uploader = 1 where id = " + std::to_string(out.parent_both),
		                    "update auth_user set photo_uploader = 1 where id = " + std::to_string(out.mentor),
		                    "update schema_version set version = 1 where domain = 'auth'"});
		return out;
	}

	std::string cell(const std::string& path, const std::string& column, long long id)
	{
		return std::to_string(raw_int(path, "select " + column + " from auth_user where id = " + std::to_string(id)));
	}
} // namespace

TEST_CASE("auth_migration: version 2 takes drafting from parents, giving them uploading, backed up first",
          "[auth_migration]")
{
	const auto old = make_version_one("auth-migration-old");
	REQUIRE(auth_version(old.s.db) == 1);
	REQUIRE_FALSE(std::filesystem::exists(old.s.dir / "backups"));

	open_on_own_thread(old.s.db);

	CHECK(auth_version(old.s.db) == 2);
	// Both parents: no drafting, and uploading.
	for(const auto id: {old.parent, old.parent_both})
	{
		INFO("parent " << id);
		CHECK(cell(old.s.db, "content_drafter", id) == "0");
		CHECK(cell(old.s.db, "photo_uploader", id) == "1");
	}
	// A student's drafting is untouched, as is a mentor's uploading.
	CHECK(cell(old.s.db, "content_drafter", old.student) == "1");
	CHECK(cell(old.s.db, "photo_uploader", old.student) == "0");
	CHECK(cell(old.s.db, "photo_uploader", old.mentor) == "1");

	// The upgrade's backup, of the version 1 file, still holding the flags.
	std::vector<std::filesystem::path> backups;
	for(const auto& entry: std::filesystem::directory_iterator{old.s.dir / "backups"})
	{
		backups.push_back(entry.path());
	}
	REQUIRE(backups.size() == 1);
	CHECK(backups.front().filename().string().find("-before-auth-v1-to-v2.db") != std::string::npos);
	CHECK(auth_version(backups.front().string()) == 1);
	CHECK(cell(backups.front().string(), "content_drafter", old.parent) == "1");
}

TEST_CASE("auth_migration: version 2 records each grant it changes, by the system", "[auth_migration]")
{
	const auto old = make_version_one("auth-migration-events");
	open_on_own_thread(old.s.db);

	const auto events = [&](long long id, const std::string& type) {
		return raw_int(old.s.db, "select count(*) from auth_event where actor_id = 0 and subject_id = " +
		                           std::to_string(id) + " and event_type = '" + type + "'");
	};
	// Drafting removed from both parents; uploading given only to the one
	// who did not hold it.
	CHECK(events(old.parent, "content_drafter_revoked") == 1);
	CHECK(events(old.parent, "photo_uploader_granted") == 1);
	CHECK(events(old.parent_both, "content_drafter_revoked") == 1);
	CHECK(events(old.parent_both, "photo_uploader_granted") == 0);
	// Nobody else's grants changed, so nobody else has a migration event.
	CHECK(raw_int(old.s.db, "select count(*) from auth_event where event_type in ('content_drafter_revoked', "
	                        "'photo_uploader_granted')") == 3);

	// A second run flips nothing and records nothing.
	raw_exec(old.s.db, {"update schema_version set version = 1 where domain = 'auth'"});
	open_on_own_thread(old.s.db);
	CHECK(raw_int(old.s.db, "select count(*) from auth_event where event_type in ('content_drafter_revoked', "
	                        "'photo_uploader_granted')") == 3);
}

TEST_CASE("auth_migration: running it again changes nothing", "[auth_migration]")
{
	const auto old = make_version_one("auth-migration-again");
	open_on_own_thread(old.s.db);
	// Put the stamp back and give the migration another go: the flip is a
	// statement over rows, so a second run finds nothing more to flip.
	raw_exec(old.s.db, {"update schema_version set version = 1 where domain = 'auth'"});
	open_on_own_thread(old.s.db);
	CHECK(auth_version(old.s.db) == 2);
	CHECK(cell(old.s.db, "content_drafter", old.parent) == "0");
	CHECK(cell(old.s.db, "photo_uploader", old.parent) == "1");
	CHECK(cell(old.s.db, "content_drafter", old.student) == "1");
}

TEST_CASE("auth_migration: a fresh database is at version 2 and takes no backup", "[auth_migration]")
{
	const auto fresh = make_scratch("auth-migration-fresh");
	open_on_own_thread(fresh.db);
	CHECK(auth_version(fresh.db) == auth::auth_schema_version);
	CHECK_FALSE(std::filesystem::exists(fresh.dir / "backups"));
}

TEST_CASE("auth_schema_version is the last auth migration's version")
{
	// The version a fresh database is stamped at is the last migration's; the constant is
	// raised by hand beside the list, so the two are held together here.
	const auto migrations = auth::auth_migrations();
	REQUIRE_FALSE(migrations.empty());
	CHECK(migrations.back().version == auth::auth_schema_version);
}
