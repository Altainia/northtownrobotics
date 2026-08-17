#pragma once

#include <unistd.h>

#include <filesystem>
#include <string>

#include "tasks/task_db.hpp"

namespace
{
	// A real, file-backed database unique to this process. Concurrency tests
	// need two SEPARATE connections racing the same file; :memory: is private
	// to one connection and cannot reproduce that, exactly as
	// tests/test_revision_db.cpp records.
	std::filesystem::path unique_temp_db_path(const std::string& stem)
	{
		return std::filesystem::temp_directory_path() /
		       (stem + "-" + std::to_string(::getpid()) + ".sqlite3");
	}

	// Removes the file on construction and destruction, so a crashed run
	// cannot leak state into the next one.
	class temp_db
	{
	public:
		explicit temp_db(const std::string& stem): m_path{unique_temp_db_path(stem)}
		{
			std::filesystem::remove(m_path);
		}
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
