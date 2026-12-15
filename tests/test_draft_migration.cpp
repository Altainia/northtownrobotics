#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "admin/draft_db.hpp"
#include "db/migrator.hpp"
#include "temp_path.hpp"

// The draft domain's first migration (version 2: draft_submission and
// draft_sent_back), met by a database the live site already holds.

namespace
{
	struct scratch
	{
		std::filesystem::path dir;
		std::string           db;
	};

	// A directory of its own, so the upgrade's backup (backups/ beside the
	// file) lands where this test can look and nowhere shared.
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

	int draft_version(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           v = db::migrator::current_version(s, "draft");
		t.commit();
		return v;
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

	// The draft domain opened, on a thread of its own, so its connection
	// (one per thread, db/shared_connection.hpp) closes when the thread ends
	// and the next open on this thread runs the migrator afresh.
	void open_on_own_thread(const std::string& path)
	{
		std::thread{[&path] { admin::draft_db opened{path}; }}.join();
	}

	constexpr const char* table_count = "select count(*) from sqlite_master where type = 'table' and name in "
	                                    "('draft_submission', 'draft_sent_back')";
} // namespace

TEST_CASE("draft_migration: a version 1 draft database is migrated to 2, backed up first", "[draft_migration]")
{
	// A fresh database at version 2, from this build ...
	const auto fresh = make_scratch("draft-migration-fresh");
	open_on_own_thread(fresh.db);
	REQUIRE(draft_version(fresh.db) == admin::draft_schema_version);
	REQUIRE(raw_int(fresh.db, table_count) == 2);

	// ... and the same one as the live site holds it, at version 1 with a
	// draft in it: the two tables gone, the stamp put back.
	const auto old = make_scratch("draft-migration-old");
	open_on_own_thread(old.db);
	raw_exec(old.db, {"drop table draft_submission", "drop table draft_sent_back",
	                  "update schema_version set version = 1 where domain = 'draft'",
	                  "insert into content_draft (entity_kind, entity_id, snapshot_json, placements_json, "
	                  "album_changes_json, based_on_revision, created_by, created_at, saved_by, saved_at, "
	                  "draft_version, version) values ('page', 3, 'kept', '[]', '', 0, 7, null, 7, null, 1, 0)"});
	REQUIRE(draft_version(old.db) == 1);
	REQUIRE(raw_int(old.db, table_count) == 0);
	REQUIRE_FALSE(std::filesystem::exists(old.dir / "backups"));

	{
		admin::draft_db migrated{old.db};
		CHECK(draft_version(old.db) == 2);
		CHECK(raw_int(old.db, table_count) == 2);
		// The tables are the ones createTables() makes on a fresh database.
		CHECK(columns(old.db, "draft_submission") == columns(fresh.db, "draft_submission"));
		CHECK(columns(old.db, "draft_sent_back") == columns(fresh.db, "draft_sent_back"));
		// The draft kept, and the new tables usable.
		const auto kept = migrated.find(admin::entity_kind::page, 3);
		REQUIRE(kept.has_value());
		CHECK(kept->payload.snapshot_json == "kept");
		CHECK(migrated.set_sent_back(admin::entity_kind::page, 3, 5, kept->version) == admin::sent_back_write::marked);
		REQUIRE(migrated.save(admin::entity_kind::page, 3, kept->payload, 1, 7, 0, {},
		                      admin::submission_record{.live = {}, .submitter = 7}) == admin::draft_save::saved);
		CHECK(migrated.find_submission(admin::entity_kind::page, 3, 1).has_value());
		CHECK_FALSE(migrated.sent_back_of(admin::entity_kind::page, 3).has_value());
	}

	// The upgrade's backup, of the version 1 file.
	std::vector<std::filesystem::path> backups;
	for(const auto& entry: std::filesystem::directory_iterator{old.dir / "backups"})
	{
		backups.push_back(entry.path());
	}
	REQUIRE(backups.size() == 1);
	CHECK(backups.front().filename().string().find("-before-draft-v1-to-v2.db") != std::string::npos);
	CHECK(draft_version(backups.front().string()) == 1);
	CHECK(raw_int(backups.front().string(), table_count) == 0);
	CHECK(raw_int(backups.front().string(), "select count(*) from content_draft") == 1);

	// A fresh database takes no backup.
	CHECK_FALSE(std::filesystem::exists(fresh.dir / "backups"));
}

TEST_CASE("draft_migration: version 2 finds the tables already there and only stamps", "[draft_migration]")
{
	// A concurrent first open that made them: the guards leave them be.
	const auto file = make_scratch("draft-migration-present");
	open_on_own_thread(file.db);
	raw_exec(file.db, {"update schema_version set version = 1 where domain = 'draft'"});
	{
		admin::draft_db opened{file.db};
		CHECK(draft_version(file.db) == 2);
		CHECK(raw_int(file.db, table_count) == 2);
	}
}

TEST_CASE("draft_schema_version is the last draft migration's version")
{
	// The version a fresh database is stamped at is the last migration's; the constant is
	// raised by hand beside the list, so the two are held together here.
	const auto migrations = admin::draft_migrations();
	REQUIRE_FALSE(migrations.empty());
	CHECK(migrations.back().version == admin::draft_schema_version);
}
