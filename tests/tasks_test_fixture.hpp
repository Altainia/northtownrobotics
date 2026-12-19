#pragma once

#include <filesystem>
#include <string>

#include "tasks/task_db.hpp"
#include "temp_path.hpp"

namespace
{
	// A real, file-backed database of its own: "<stem>-<pid>-<serial>.sqlite3"
	// from test_support::unique_temp_path, so no other test case, and no other
	// call in this process, shares it. Concurrency tests need two SEPARATE
	// connections racing the same file; :memory: is private to one connection
	// and cannot reproduce that, exactly as tests/test_revision_db.cpp
	// records.
	std::filesystem::path unique_temp_db_path(const std::string& stem)
	{
		auto path = test_support::unique_temp_path(stem);
		path += ".sqlite3";
		return path;
	}

	// Removes the file on destruction; whatever is left (a crash, a journal)
	// goes when the process exits, with the rest of unique_temp_path's names.
	class temp_db
	{
	public:
		explicit temp_db(const std::string& stem): m_path{unique_temp_db_path(stem)} {}
		~temp_db() { std::filesystem::remove(m_path); }

		temp_db(const temp_db&)            = delete;
		temp_db& operator=(const temp_db&) = delete;

		std::string path() const { return m_path.string(); }

	private:
		std::filesystem::path m_path;
	};

	tasks::create_fields minimal_task(const std::string& title)
	{
		tasks::create_fields f;
		f.title  = title;
		f.status = tasks::status::todo;
		return f;
	}
} // namespace
