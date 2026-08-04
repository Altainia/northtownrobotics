#pragma once

#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <unistd.h>

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <sstream>
#include <string>
#include <system_error>

#include "admin/entity_snapshot.hpp"
#include "admin/page_editor.hpp"
#include "admin/revision_db.hpp"
#include "widgets/render_context.hpp"

namespace
{
	// Widgets need an application context to construct; without one the process
	// segfaults rather than failing a check. Same pattern as
	// tests/test_staff_section.cpp.
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// Every database a render_context holds a reference to, in one place, so a
	// test can name only what it cares about.
	//
	// This is a lot of scaffolding, and the temptation is to skip it and let the
	// browser checks cover the admin screens instead. That was the state
	// test_admin_shell.cpp shipped in first, and it meant the one function
	// deciding which /admin/* paths answer and which become the site's 404 had
	// no test at all: turning its default arm into "render a dashboard" left
	// ctest entirely green.
	//
	// One file for all five, exactly as the running application does it, rather
	// than five ":memory:" databases: separate databases would give each wrapper
	// a private schema, so nothing here would exercise the migrator's shared
	// baseline — which is the arrangement production actually runs.
	struct editor_fixture
	{
		std::filesystem::path db_path;
		content_db            content;
		media_db              media;
		contact_db            contact_store;
		auth::user_db         users;
		admin::revision_db    revisions;
		contact::rate_limiter contact_limiter{10};
		contact::rate_limiter login_ip_limiter{100};
		contact::rate_limiter login_username_limiter{10};
		auth::session_data    session;

		explicit editor_fixture(const std::string& stem = "admin-test"):
		  db_path{std::filesystem::temp_directory_path()
		          / (stem + "-" + std::to_string(::getpid()) + "-" + std::to_string(next_serial())
		             + ".sqlite3")},
		  content{db_path.string()},
		  media{db_path.string()},
		  contact_store{db_path.string()},
		  users{db_path.string()},
		  revisions{db_path.string()}
		{
		}

		~editor_fixture()
		{
			std::error_code ec;
			std::filesystem::remove(db_path, ec);
		}

		editor_fixture(const editor_fixture&)            = delete;
		editor_fixture& operator=(const editor_fixture&) = delete;

		render_context context()
		{
			return render_context{content,
			                      media,
			                      contact_store,
			                      contact_limiter,
			                      users,
			                      session,
			                      revisions,
			                      login_ip_limiter,
			                      login_username_limiter,
			                      "127.0.0.1",
			                      // Empty callables rather than nullptr: a null
			                      // std::function throws when invoked, and a
			                      // widget that signs someone in must not be the
			                      // thing that discovers the fixture left them
			                      // unset.
			                      [](const std::string&) {},
			                      [] {}};
		}

		long long add_page(const std::string& slug, bool published)
		{
			page_entry p;
			p.slug      = slug;
			p.title     = "Title " + slug;
			p.nav_label = "Nav " + slug;
			p.nav_order = 1;
			p.published = published;
			return content.add_page(p);
		}

		long long add_section(long long page_id, int ordinal, const std::string& type)
		{
			section_entry s;
			s.page_id = page_id;
			s.ordinal = ordinal;
			s.type    = type;
			return content.add_section(s);
		}

	private:
		// Distinguishes two fixtures built in one process. Without it, a test
		// file with two live fixtures would have both wrappers opening the same
		// file, and the second's inserts would land in the first's tables.
		static int next_serial()
		{
			static std::atomic<int> counter{0};
			return counter.fetch_add(1);
		}
	};
} // namespace
