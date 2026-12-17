#pragma once

// A tasks database file as a migration test needs it: a directory of its own
// (the migrator's backup lands beside the file), raw reads and writes that
// bypass task_db, and an open on a thread of its own. Shared by
// test_task_review and test_task_checklists.

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

#include "db/migrator.hpp"
#include "tasks/task_db.hpp"
#include "temp_path.hpp"

namespace
{
	[[maybe_unused]] std::filesystem::path make_dir(std::string_view stem)
	{
		const auto dir = test_support::unique_temp_path(stem);
		std::filesystem::create_directories(dir);
		return dir;
	}

	[[maybe_unused]] int raw_int(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           n = s.query<int>(sql).resultValue();
		t.commit();
		return n;
	}

	[[maybe_unused]] void raw_exec(const std::string& path, const std::vector<std::string>& statements)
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

	[[maybe_unused]] int tasks_version(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           v = db::migrator::current_version(s, "tasks");
		t.commit();
		return v;
	}

	[[maybe_unused]] std::vector<std::string> columns(const std::string& path, const std::string& table)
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

	// On a thread of its own, so its connection (one per thread) closes when
	// the thread ends and the next open runs the migrator afresh.
	[[maybe_unused]] void open_on_own_thread(const std::string& path)
	{
		std::thread{[&path] { tasks::task_db opened{path}; }}.join();
	}
} // namespace
