#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <filesystem>
#include <memory>
#include <regex>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

#include "db/migrator.hpp"
#include "temp_path.hpp"

// The backup an upgrade takes of a populated database before its first
// migration (db::back_up_before_upgrade, called by db::migrator::run).
namespace
{
	struct widget_record
	{
		std::string label;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, label, "label");
		}
	};

	struct gadget_record
	{
		std::string name;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, name, "name");
		}
	};

	std::unique_ptr<Wt::Dbo::Session> file_session(const std::filesystem::path& file)
	{
		auto session = std::make_unique<Wt::Dbo::Session>();
		session->setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.string()));
		session->mapClass<widget_record>("widget");
		return session;
	}

	std::unique_ptr<Wt::Dbo::Session> gadget_session(const std::filesystem::path& file)
	{
		auto session = std::make_unique<Wt::Dbo::Session>();
		session->setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.string()));
		session->mapClass<gadget_record>("gadget");
		return session;
	}

	std::vector<db::migrator::migration> widget_v2()
	{
		return {db::migrator::sql_migration(2, "add extra", "ALTER TABLE widget ADD COLUMN extra TEXT")};
	}

	std::vector<db::migrator::migration> gadget_v2()
	{
		return {db::migrator::sql_migration(2, "add colour", "ALTER TABLE gadget ADD COLUMN colour TEXT")};
	}

	// An app root holding northtown.db, its "widgets" domain at the
	// baseline with one row in it.
	std::filesystem::path populated_root()
	{
		const auto root = test_support::unique_temp_path("ntr-upgrade-backup");
		std::filesystem::create_directories(root);
		auto session = file_session(root / "northtown.db");
		db::migrator::run(*session, "widgets", {});
		Wt::Dbo::Transaction t{*session};
		session->execute("INSERT INTO widget (version, label) VALUES (0, 'before the upgrade')");
		t.commit();
		return root;
	}

	std::vector<std::filesystem::path> backups_in(const std::filesystem::path& root)
	{
		std::vector<std::filesystem::path> found;
		if(!std::filesystem::exists(root / "backups"))
		{
			return found;
		}
		for(const auto& entry: std::filesystem::directory_iterator{root / "backups"})
		{
			found.push_back(entry.path());
		}
		return found;
	}
} // namespace

TEST_CASE("a populated database at an old version is backed up once before it migrates")
{
	const auto root = populated_root();
	{
		auto session = file_session(root / "northtown.db");
		db::migrator::run(*session, "widgets", widget_v2());
		CHECK(db::migrator::current_version(*session, "widgets") == 2);
	}

	const auto backups = backups_in(root);
	REQUIRE(backups.size() == 1);
	const auto name = backups.front().filename().string();
	CHECK(std::regex_match(name, std::regex{R"(northtown-\d{4}-\d{2}-\d{2}-\d{6}-before-widgets-v1-to-v2\.db)"}));

	const auto mode = std::filesystem::status(backups.front()).permissions();
	CHECK((mode & std::filesystem::perms::all) ==
	      (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));

	// The backup is a database holding what was there before the migration.
	auto                 copy = file_session(backups.front());
	Wt::Dbo::Transaction t{*copy};
	CHECK(copy->query<std::string>("select label from widget").resultValue() == "before the upgrade");
	CHECK(copy->query<int>("select version from schema_version where domain = 'widgets'").resultValue() == 1);
	CHECK(copy->query<int>("select count(*) from pragma_table_info('widget') where name = 'extra'").resultValue() ==
	      0);
}

TEST_CASE("two domains migrating in one start make one backup")
{
	const auto root = populated_root();
	{
		auto gadgets = gadget_session(root / "northtown.db");
		db::migrator::run(*gadgets, "gadgets", {});
	}
	{
		auto widgets = file_session(root / "northtown.db");
		db::migrator::run(*widgets, "widgets", widget_v2());
		auto gadgets = gadget_session(root / "northtown.db");
		db::migrator::run(*gadgets, "gadgets", gadget_v2());
		CHECK(db::migrator::current_version(*gadgets, "gadgets") == 2);
	}
	CHECK(backups_in(root).size() == 1);
}

TEST_CASE("adopting an untracked schema backs the database up first")
{
	const auto root = test_support::unique_temp_path("ntr-upgrade-backup");
	std::filesystem::create_directories(root);
	{
		auto                 session = file_session(root / "northtown.db");
		Wt::Dbo::Transaction t{*session};
		session->createTables();
		t.commit();
	}
	{
		auto session = file_session(root / "northtown.db");
		db::migrator::run(*session, "widgets", {});
	}
	REQUIRE(backups_in(root).size() == 1);
	CHECK(backups_in(root).front().filename().string().ends_with("-before-widgets-v0-to-v1.db"));
}

TEST_CASE("a brand-new database is not backed up")
{
	const auto root = test_support::unique_temp_path("ntr-upgrade-backup");
	std::filesystem::create_directories(root);
	{
		auto session = file_session(root / "northtown.db");
		db::migrator::run(*session, "widgets", widget_v2());
		auto gadgets = gadget_session(root / "northtown.db");
		db::migrator::run(*gadgets, "gadgets", gadget_v2());
	}
	CHECK(backups_in(root).empty());
	CHECK(!std::filesystem::exists(root / "backups"));
}

TEST_CASE("a database already at its newest version is not backed up")
{
	const auto root = test_support::unique_temp_path("ntr-upgrade-backup");
	std::filesystem::create_directories(root);
	{
		auto session = file_session(root / "northtown.db");
		db::migrator::run(*session, "widgets", widget_v2());
	}
	{
		auto session = file_session(root / "northtown.db");
		db::migrator::run(*session, "widgets", widget_v2());
	}
	CHECK(backups_in(root).empty());
}

TEST_CASE("a backup that cannot be written refuses the migration")
{
	if(::geteuid() == 0)
	{
		SKIP("root writes through a read-only directory");
	}
	const auto root = populated_root();
	std::filesystem::create_directories(root / "backups");
	std::filesystem::permissions(root / "backups",
	                             std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);

	auto session = file_session(root / "northtown.db");
	try
	{
		db::migrator::run(*session, "widgets", widget_v2());
		FAIL("the migration ran without a backup");
	}
	catch(const std::runtime_error& e)
	{
		const std::string what = e.what();
		CHECK(what.find((root / "backups").string()) != std::string::npos);
		CHECK(what.find("Permission denied") != std::string::npos);
	}
	CHECK(db::migrator::current_version(*session, "widgets") == 1);

	std::filesystem::permissions(root / "backups", std::filesystem::perms::owner_all);
	CHECK(backups_in(root).empty());
}
