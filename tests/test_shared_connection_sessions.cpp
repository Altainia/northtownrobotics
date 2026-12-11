#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "admin/draft_db.hpp"
#include "admin/revision_db.hpp"
#include "attendance/attendance_db.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_db.hpp"
#include "content/content_db.hpp"
#include "db/shared_connection.hpp"
#include "documents/document_db.hpp"
#include "media/media_db.hpp"
#include "media/tray_db.hpp"
#include "tasks/task_db.hpp"
#include "temp_path.hpp"

// The design's goal (2026-12-11-shared-connections-design.md): the number of
// SQLite connections is bounded by the server's threads, never by its
// sessions. northtown_app's constructor makes these ten stores, in this
// order, for every visitor; no test target compiles northtown_app.cpp, so the
// test makes what it makes.
namespace
{
	struct session_stores
	{
		explicit session_stores(const std::string& path):
		  content{std::make_unique<content_db>(path)},
		  media{std::make_unique<media_db>(path)},
		  contact{std::make_unique<contact_db>(path)},
		  users{std::make_unique<auth::user_db>(path)},
		  revisions{std::make_unique<admin::revision_db>(path)},
		  tray{std::make_unique<media::tray_db>(path)},
		  drafts{std::make_unique<admin::draft_db>(path)},
		  tasks{std::make_unique<tasks::task_db>(path)},
		  attendance{std::make_unique<attendance::attendance_db>(path)},
		  documents{std::make_unique<documents::document_db>(path)}
		{
		}

		std::unique_ptr<content_db>                content;
		std::unique_ptr<media_db>                  media;
		std::unique_ptr<contact_db>                contact;
		std::unique_ptr<auth::user_db>             users;
		std::unique_ptr<admin::revision_db>        revisions;
		std::unique_ptr<media::tray_db>            tray;
		std::unique_ptr<admin::draft_db>           drafts;
		std::unique_ptr<tasks::task_db>            tasks;
		std::unique_ptr<attendance::attendance_db> attendance;
		std::unique_ptr<documents::document_db>    documents;
	};

	std::size_t open_files()
	{
		std::size_t n = 0;
		for([[maybe_unused]] const auto& fd: std::filesystem::directory_iterator{"/proc/self/fd"})
		{
			++n;
		}
		return n;
	}
} // namespace

TEST_CASE("a thousand sessions' stores open no more connections than one", "[shared_connection]")
{
	const auto path = test_support::unique_temp_path("shared-sessions").string() + ".sqlite3";
	{
		const session_stores first{path};
	}
	const auto connections = db::shared_connections_on_this_thread();
	const auto files       = open_files();
	CHECK(connections == 10);

	{
		// All alive at once, as a thousand sessions' stores are.
		std::vector<std::unique_ptr<session_stores>> sessions;
		for(int i = 0; i < 1000; ++i)
		{
			sessions.push_back(std::make_unique<session_stores>(path));
		}
		CHECK(db::shared_connections_on_this_thread() == connections);
		CHECK(open_files() == files);
	}
	CHECK(open_files() == files);
}
