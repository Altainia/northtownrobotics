#include "db/upgrade_backup.hpp"

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <cerrno>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <iostream>
#include <mutex>
#include <set>
#include <stdexcept>
#include <unistd.h>

namespace db
{
	namespace
	{
		std::string main_file(Wt::Dbo::Session& session)
		{
			Wt::Dbo::Transaction t{session};
			return session.query<std::string>("select file from pragma_database_list where name = 'main'").resultValue();
		}

		std::string sql_string(const std::string& text)
		{
			std::string quoted{"'"};
			for(const char c: text)
			{
				quoted += c;
				if(c == '\'')
				{
					quoted += '\'';
				}
			}
			return quoted + "'";
		}

		// Creates the file, empty, mode 0600, so the copy is never readable by
		// anyone else even for a moment (VACUUM INTO accepts an empty file).
		// A name already taken (two starts in one second) gets "-2", "-3"...
		std::filesystem::path create_private_file(const std::filesystem::path& dir, const std::string& name)
		{
			const auto stem = std::filesystem::path{name}.stem().string();
			for(int suffix = 1; suffix < 1000; ++suffix)
			{
				const auto path = dir / (suffix == 1 ? name : stem + "-" + std::to_string(suffix) + ".db");
				const int  fd   = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
				if(fd >= 0)
				{
					::close(fd);
					return path;
				}
				if(errno != EEXIST)
				{
					throw std::runtime_error{"could not create " + path.string() + ": " + std::strerror(errno)};
				}
			}
			throw std::runtime_error{"no unused backup name in " + dir.string()};
		}

		std::mutex            backed_up_lock;
		std::set<std::string> backed_up; // database files copied by this process
	} // namespace

	std::string upgrade_backup_name(std::string_view stem, std::string_view domain, int from, int to,
	                                std::chrono::system_clock::time_point at)
	{
		const auto when = std::chrono::system_clock::to_time_t(at);
		std::tm    local{};
		::localtime_r(&when, &local);
		char stamp[32] = {};
		std::strftime(stamp, sizeof(stamp), "%Y-%m-%d-%H%M%S", &local);
		return std::string{stem} + "-" + stamp + "-before-" + std::string{domain} + "-v" + std::to_string(from) +
		       "-to-v" + std::to_string(to) + ".db";
	}

	void back_up_before_upgrade(Wt::Dbo::Session& session, std::string_view domain, int from, int to)
	{
		const auto file = main_file(session);
		if(file.empty())
		{
			return; // in memory, or a temporary database: nothing on disk to keep
		}

		const std::scoped_lock held{backed_up_lock};
		if(backed_up.contains(file))
		{
			return;
		}

		const std::filesystem::path db_file{file};
		const auto                  dir     = db_file.parent_path() / "backups";
		const auto                  refused = [&](const std::string& cause) {
      return std::runtime_error{"database: could not back up " + file + " to " + dir.string() +
                                " before upgrading the '" + std::string{domain} + "' schema from version " +
                                std::to_string(from) + " to " + std::to_string(to) + ": " + cause +
                                ". Nothing was upgraded."};
		};

		std::error_code ec;
		if(std::filesystem::create_directories(dir, ec))
		{
			std::filesystem::permissions(dir, std::filesystem::perms::owner_all, ec);
		}
		if(ec)
		{
			throw refused(ec.message());
		}

		std::filesystem::path backup;
		try
		{
			backup = create_private_file(
			  dir, upgrade_backup_name(db_file.stem().string(), domain, from, to, std::chrono::system_clock::now()));
		}
		catch(const std::runtime_error& e)
		{
			throw refused(e.what());
		}

		try
		{
			Wt::Dbo::backend::Sqlite3 source{file};
			source.executeSql("VACUUM INTO " + sql_string(backup.string()));
		}
		catch(const std::exception& e)
		{
			std::filesystem::remove(backup, ec);
			throw refused(e.what());
		}

		backed_up.insert(file);
		std::cerr << "database: backed up " << file << " to " << backup.string() << " before upgrading the '" << domain
		          << "' schema from version " << from << " to " << to << ".\n";
	}
} // namespace db
