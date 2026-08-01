# Public Site Recreation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Recreate northtownrobotics.com's 19 public pages, plus new `/contact`, `/schedule`, and `/alumni` pages, as a C++/Wt application with WCAG 2.0 AA conformance enforced at schema, build, and test time.

**Architecture:** A single `northtown` binary served by Wt's built-in `wthttp`, backed by SQLite through `Wt::Dbo`. Content lives in two tiers: editorial copy seeded from git-committed JSON fixtures, and media plus person data provisioned from a gitignored media store. Pages are rows in a `page` table rendered by a shell widget wrapping ordered section renderers, so adding a page is a fixture entry rather than a code change.

**Tech Stack:** C++23, Wt 4.13.1, Wt::Dbo + SQLite3, CMake ≥ 3.16, Catch2 v3, Dart Sass 1.99.0, libcmark 0.30.2, Node 22 + Playwright + axe-core.

**Spec:** [docs/superpowers/specs/2026-07-30-public-site-recreation-design.md](../specs/2026-07-30-public-site-recreation-design.md)

## Global Constraints

Every task's requirements implicitly include this section.

- **Wt 4.13.1**, installed at `/usr/local`. Link `Wt::Wt Wt::HTTP wtdbo wtdbosqlite3`.
- **C++23** (`set(CMAKE_CXX_STANDARD 23)`), CMake ≥ 3.16, g++ 15.2.
- **Code style:** `.clang-format` copied verbatim from `/home/altainia/code/altinf/.clang-format`. Tabs for indentation, `snake_case` identifiers, `m_` member prefix, Allman braces.
- **Naming pattern**, inherited from altinf: `x_entry` is the plain domain struct, `x_record` is the `Wt::Dbo` persist struct, `x_db` is the wrapper class owning a `Wt::Dbo::Session` and running its migrations in the constructor.
- **Unit tests:** Catch2 v3, discovered via `catch_discover_tests`. Every test target lists its own sources explicitly (no library target).
- **Palette — exact values, never approximated:**
  - `$brand-purple: #957acc` — surfaces, fills, borders, large display type only
  - `$brand-ink: #8565c4` — body-size purple text on light backgrounds (4.51:1 on white)
  - `$purple-tint: #ac98d8` — non-text decorative use only (fails at every text size)
  - `$purple-pale: #ded7f0`
  - `$ink: #161616` — body text, and text on purple surfaces (5.11:1)
  - `$surface: #f7f7f7`, `$white: #ffffff`
- **Never white text on `$brand-purple`** — 3.54:1, fails AA. Text on purple is `$ink`.
- **Typography:** Titillium Web (headings), Open Sans (body), self-hosted WOFF2.
- **WCAG 2.0 AA minimum** on all text. Contrast is enforced by `ensure-contrast()` at SCSS compile time and re-verified by a Node gate over the compiled CSS.
- **`media/` is never committed.** It holds student photographs, their captions, alumni entries, sponsor logos, and the FIRST marks. `.gitignore` already excludes it.
- **No person-identifying text in git.** Alumni entries are tier 2, provisioned from the media store, never `content/` fixtures.
- **Markdown renders server-side** through libcmark, then `Wt::WText` in `TextFormat::XHTML` mode. This diverges from altinf, which renders Markdown client-side in JavaScript — that approach is incompatible with progressive bootstrap and with crawlable markup.
- **Contact form input is the only untrusted content in the system.** It is stored raw and escaped at render. It never passes through the Markdown path.

## File Structure

```
CMakeLists.txt                          build, SCSS compile, resource copy
.clang-format                           copied from altinf
wt_config.template.xml                  progressive bootstrap, viewport, error handling
src/main.cpp                            server setup, migrations, resource mounting
src/northtown_app.{hpp,cpp}             WApplication subclass, path dispatch
src/paths.hpp                           route constants, segment + slug helpers
src/db/migrator.{hpp,cpp}               schema migration engine (ported from altinf)
src/content/page.hpp                    page_entry/record, section_entry/record
src/content/robot.hpp                   robot_entry/record
src/content/sponsor.hpp                 sponsor_entry/record
src/content/event.hpp                   event_entry/record
src/content/content_db.{hpp,cpp}        tier 1 queries
src/content/seed_loader.{hpp,cpp}       JSON fixtures -> content_db, idempotent
src/content/markdown.{hpp,cpp}          cmark wrapper
src/media/asset.hpp                     asset/media_item/alumni entry+record
src/media/media_db.{hpp,cpp}            tier 2 queries
src/media/media_scanner.{hpp,cpp}       manifest -> media_db
src/media/media_resource.{hpp,cpp}      WResource serving /media/*
src/contact/contact.hpp                 contact_submission entry+record, limits
src/contact/contact_guard.{hpp,cpp}     pure abuse controls + rate limiter
src/contact/contact_db.{hpp,cpp}        submission persistence
src/widgets/site_shell.{hpp,cpp}        header, nav, main, footer, skip link
src/widgets/section_renderers.{hpp,cpp} hero, text, cards, gallery
src/widgets/schedule_section.{hpp,cpp}  event-driven section
src/widgets/alumni_section.{hpp,cpp}    alumni-driven section
src/widgets/contact_form_section.{hpp,cpp}  the only input surface
src/pages/content_page.{hpp,cpp}        generic page controller
src/pages/robot_page.{hpp,cpp}          robot template controller
src/pages/not_found_page.{hpp,cpp}      in-shell 404
resources/scss/_contrast.scss           ported verbatim from altinf
resources/scss/_variables.scss          palette + derived contrast-safe pairs
resources/scss/_fonts.scss              @font-face for the self-hosted WOFF2
resources/scss/_base.scss               reset, typography, landmarks, focus
resources/scss/_layout.scss             shell, nav, footer, grid
resources/scss/_sections.scss           section renderer styles
resources/scss/_forms.scss              contact form styles
resources/scss/northtown.scss           entry point
resources/fonts/                        self-hosted WOFF2 (committed)
content/*.json                          tier 1 fixtures (no images, no names)
scripts/provision-media.sh              dev bootstrap, output never committed
tests/CMakeLists.txt                    Catch2 targets
tests/*.cpp                             unit tests
tests/js/test_contrast.mjs              compiled-CSS contrast gate
e2e/                                    Playwright harness, specs, axe gate
Dockerfile, Caddyfile                   deployment stubs, unwired
```

---

## Task 1: Build skeleton

Produces a `northtown` binary that compiles SCSS, serves one page, and can be verified with curl. Everything after this has somewhere to land.

**Files:**
- Create: `CMakeLists.txt`, `.clang-format`, `wt_config.template.xml`
- Create: `src/main.cpp`, `src/northtown_app.hpp`, `src/northtown_app.cpp`
- Create: `resources/scss/northtown.scss`

**Interfaces:**
- Consumes: nothing.
- Produces: `class northtown_app : public Wt::WApplication` constructed as `northtown_app(const Wt::WEnvironment& env)`. Binary accepts `--approot`, `--docroot`, `--http-address`, `--http-port`, `--config`, and `--media-dir`.

- [ ] **Step 1: Copy the code style file**

```bash
cp /home/altainia/code/altinf/.clang-format /home/altainia/code/northtownrobotics/.clang-format
```

- [ ] **Step 2: Write `CMakeLists.txt`**

```cmake
cmake_minimum_required(VERSION 3.16)
project(northtown CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Wt REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(CMARK REQUIRED IMPORTED_TARGET libcmark)
find_program(SASS_EXECUTABLE sass REQUIRED)

# Cache-busting query parameter for static assets; changes every rebuild.
string(TIMESTAMP BUILD_TIMESTAMP "%Y%m%d%H%M%S" UTC)

# CONFIGURE_DEPENDS re-runs the glob at build time. Without it the file list is
# frozen at configure time, so a source added by a later task is silently left
# out until someone reruns cmake — and nothing warns you.
file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS src/*.cpp)

add_executable(northtown ${SOURCES})
target_include_directories(northtown PRIVATE src)
target_compile_definitions(northtown PRIVATE BUILD_VERSION="${BUILD_TIMESTAMP}")
target_link_libraries(northtown PRIVATE
  Wt::Wt Wt::HTTP wtdbo wtdbosqlite3 PkgConfig::CMARK
)

# Same reasoning, and here the consequence is worse: a new partial would not
# appear in the dependency graph, edits to it would not trigger a recompile, and
# the contrast gate would keep validating stale CSS while reporting success.
file(GLOB_RECURSE SCSS_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/resources/scss/*.scss)

add_custom_command(
  OUTPUT  ${CMAKE_SOURCE_DIR}/resources/css/northtown.css
  COMMAND ${SASS_EXECUTABLE} --no-source-map
          ${CMAKE_SOURCE_DIR}/resources/scss/northtown.scss
          ${CMAKE_SOURCE_DIR}/resources/css/northtown.css
  DEPENDS ${SCSS_SOURCES}
  COMMENT "Compiling SCSS -> CSS"
)

add_custom_target(scss_compile
  DEPENDS ${CMAKE_SOURCE_DIR}/resources/css/northtown.css
)
add_dependencies(northtown scss_compile)

add_custom_target(copy_resources ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          ${CMAKE_SOURCE_DIR}/resources $<TARGET_FILE_DIR:northtown>/resources
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          ${CMAKE_SOURCE_DIR}/content   $<TARGET_FILE_DIR:northtown>/content
  COMMENT "Copying resources and content to build directory"
)
add_dependencies(copy_resources northtown)

enable_testing()
add_subdirectory(tests)
```

- [ ] **Step 3: Write `wt_config.template.xml`**

`progressive-bootstrap` is the load-bearing setting: it makes Wt render plain server-side HTML on first request, which is what gives real URLs, crawlable markup, and a site that works without JavaScript.

```xml
<?xml version="1.0" encoding="utf-8"?>
<server>
  <application-settings location="*">
    <session-management>
      <shared-process>
        <num-processes>1</num-processes>
      </shared-process>
      <reload-is-new-session>true</reload-is-new-session>
      <tracking>Auto</tracking>
    </session-management>
    <!-- Render plain HTML on first request, then upgrade to the widget tree.
         Required for crawlable markup and for the site to work without JS. -->
    <progressive-bootstrap>true</progressive-bootstrap>
    <!-- Wt has no <trusted-proxy-networks> element; a tag it does not recognise
         is silently ignored, with no warning. Without a real trusted-proxy block
         WebRequest::clientAddress() never consults X-Forwarded-For and returns
         the TCP peer — i.e. the reverse proxy — for every request, collapsing
         every visitor into one bucket in the contact form's per-IP rate limiter.
         Five submissions from anyone would then lock out the whole site for an
         hour, with nothing in the logs to explain it.

         The <proxy> range below must match the network the reverse proxy
         actually sits on. Trusting too broad a range is worse than trusting
         none: any client inside it could spoof X-Forwarded-For and evade the
         rate limit entirely. 172.16.0.0/12 is Docker's default bridge range and
         matches the deployment stub in Task 21 — revisit it if that changes. -->
    <trusted-proxy-config>
      <original-ip-header>X-Forwarded-For</original-ip-header>
      <trusted-proxies>
        <proxy>172.16.0.0/12</proxy>
      </trusted-proxies>
    </trusted-proxy-config>
    <max-request-size>1024</max-request-size>
    <debug>false</debug>
    <!-- This site faces the public: never show a stack trace in the browser. -->
    <error-reporting>server-side-only</error-reporting>
    <head-matter>
      <meta name="viewport" content="width=device-width, initial-scale=1" />
    </head-matter>
  </application-settings>
</server>
```

- [ ] **Step 4: Write `resources/scss/northtown.scss`**

A placeholder that proves the SCSS pipeline runs. Task 8 replaces its contents.

```scss
// Entry point. Partials are added as they are written.
body {
  margin: 0;
}
```

- [ ] **Step 5: Write `src/northtown_app.hpp`**

```cpp
#pragma once

#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <string>

class northtown_app: public Wt::WApplication
{
public:
	explicit northtown_app(const Wt::WEnvironment& env);

private:
	Wt::WContainerWidget* m_content{nullptr};

	void handle_path(const std::string& path);
};
```

- [ ] **Step 6: Write `src/northtown_app.cpp`**

```cpp
#include "northtown_app.hpp"

#include <Wt/WText.h>

northtown_app::northtown_app(const Wt::WEnvironment& env)
    : Wt::WApplication{env}
{
	setTitle("Northtown Robotics");
	useStyleSheet("/css/northtown.css?v=" BUILD_VERSION);

	m_content = root()->addNew<Wt::WContainerWidget>();

	internalPathChanged().connect(this, [this] { handle_path(internalPath()); });
	handle_path(internalPath());
}

void northtown_app::handle_path(const std::string& path)
{
	m_content->clear();
	m_content->addNew<Wt::WText>("Northtown Robotics");
}
```

- [ ] **Step 7: Write `src/main.cpp`**

```cpp
#include <Wt/WApplication.h>
#include <Wt/WServer.h>

#include <exception>
#include <iostream>

#include "northtown_app.hpp"

int main(int argc, char** argv)
{
	try
	{
		Wt::WServer server{argc, argv};

		server.addEntryPoint(Wt::EntryPointType::Application,
		                     [](const Wt::WEnvironment& env) { return std::make_unique<northtown_app>(env); });

		server.run();
	}
	catch(const std::exception& e)
	{
		std::cerr << "fatal: " << e.what() << "\n";
		return 1;
	}
	return 0;
}
```

- [ ] **Step 8: Write a placeholder `tests/CMakeLists.txt`**

Task 2 adds the first real target. This exists so `add_subdirectory(tests)` resolves.

```cmake
find_package(Catch2 3 QUIET)

if(NOT Catch2_FOUND)
  include(FetchContent)
  FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.7.1
  )
  FetchContent_MakeAvailable(Catch2)
endif()

include(CTest)
include(Catch)
```

- [ ] **Step 9: Create the empty content directory so `copy_resources` succeeds**

```bash
mkdir -p content && echo '{}' > content/.gitkeep.json
```

- [ ] **Step 10: Build**

Run: `cmake -S . -B build && cmake --build build -j`
Expected: builds cleanly, produces `build/northtown` and `resources/css/northtown.css`.

- [ ] **Step 11: Verify the server serves a page**

```bash
mkdir -p /tmp/ntr-dev
./build/northtown --approot /tmp/ntr-dev --docroot "build/resources;/css,/js,/fonts" \
  --http-address 127.0.0.1 --http-port 9110 --config wt_config.template.xml &
sleep 2
curl -s http://127.0.0.1:9110/ | grep -q "Northtown Robotics" && echo "SERVES OK"
curl -s -o /dev/null -w "%{http_code}\n" http://127.0.0.1:9110/css/northtown.css
kill %1
```

Expected: `SERVES OK`, then `200` for the stylesheet.

- [ ] **Step 12: Commit**

```bash
git add CMakeLists.txt .clang-format wt_config.template.xml src resources content tests
git commit -m "feat: build skeleton serving a stub page over wthttp"
```

---

## Task 2: Route constants and slug helpers

**Files:**
- Create: `src/paths.hpp`
- Create: `tests/test_paths.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing.
- Produces: `namespace paths` with `robot_prefix`, `home_path`, `contact_path`, `schedule_path`, `alumni_path`, `members_path`, `media_prefix`; `std::string_view take_segment(std::string_view&)`; `std::string slugify(std::string_view)`. Task 12 dispatches on these; Task 14 slugifies during extraction.

- [ ] **Step 1: Write the failing test**

`tests/test_paths.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include "paths.hpp"

TEST_CASE("take_segment consumes leading segment and strips slashes")
{
	std::string_view sv{"/robots/tim-v2-2019"};
	REQUIRE(paths::take_segment(sv) == "robots");
	REQUIRE(sv == "tim-v2-2019");
	REQUIRE(paths::take_segment(sv) == "tim-v2-2019");
	REQUIRE(sv.empty());
	REQUIRE(paths::take_segment(sv).empty());
}

TEST_CASE("slugify lowercases and hyphenates")
{
	REQUIRE(paths::slugify("Dennis Copperbottom '17") == "dennis-copperbottom-17");
	REQUIRE(paths::slugify("Louis The XVI.V '24") == "louis-the-xvi-v-24");
	REQUIRE(paths::slugify("Win-Nguyen '23") == "win-nguyen-23");
}

TEST_CASE("slugify collapses runs and trims edges")
{
	REQUIRE(paths::slugify("  Tim   V2  ") == "tim-v2");
	REQUIRE(paths::slugify("---Robbie---") == "robbie");
	REQUIRE(paths::slugify("") == "");
	REQUIRE(paths::slugify("!!!") == "");
}
```

- [ ] **Step 2: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_paths — header-only, no extra libs
add_executable(test_paths test_paths.cpp)
target_include_directories(test_paths PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_paths PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_paths)
```

- [ ] **Step 3: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_paths`
Expected: FAIL — `paths.hpp` does not exist.

- [ ] **Step 4: Write `src/paths.hpp`**

```cpp
#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace paths
{
	// ── Fixed paths ───────────────────────────────────────────────────────────
	inline constexpr std::string_view home_path     = "/";
	inline constexpr std::string_view contact_path  = "/contact";
	inline constexpr std::string_view schedule_path = "/schedule";
	inline constexpr std::string_view alumni_path   = "/alumni";
	inline constexpr std::string_view members_path  = "/members";

	// ── Prefixes (include trailing slash) ─────────────────────────────────────
	inline constexpr std::string_view robot_prefix = "/robots/";
	// Deliberately NOT "/media/". Wt's httpd routes by longest matching prefix, so
	// a resource mounted at "/media/" swallows the site's own /media page before
	// the application ever sees the request. This prefix is internal — it appears
	// only here, at the mount in main(), and in the src attribute resolve_image
	// generates — whereas /media is one of the live site's real indexed URLs. Move
	// the internal one; never the public one.
	inline constexpr std::string_view media_prefix = "/asset/";

	// Consume the next slash-delimited segment from sv. Strips a leading '/'
	// first if present. Updates sv to the remainder (no leading slash).
	// Returns the consumed segment, empty if sv was empty.
	inline std::string_view take_segment(std::string_view& sv)
	{
		if(!sv.empty() && sv.front() == '/')
		{
			sv.remove_prefix(1);
		}
		const auto pos = sv.find('/');
		if(pos == std::string_view::npos)
		{
			const auto seg = sv;
			sv             = {};
			return seg;
		}
		const auto seg = sv.substr(0, pos);
		sv.remove_prefix(pos + 1);
		return seg;
	}

	// Lowercase, replace every run of non-alphanumeric characters with a single
	// hyphen, and trim hyphens from both ends. Used to derive page and robot
	// slugs from display names during content extraction.
	inline std::string slugify(std::string_view text)
	{
		std::string out;
		out.reserve(text.size());
		bool pending_hyphen = false;
		for(const unsigned char c: text)
		{
			if(std::isalnum(c) != 0)
			{
				if(pending_hyphen && !out.empty())
				{
					out.push_back('-');
				}
				pending_hyphen = false;
				out.push_back(static_cast<char>(std::tolower(c)));
			}
			else
			{
				pending_hyphen = true;
			}
		}
		return out;
	}
} // namespace paths
```

- [ ] **Step 5: Run the test to verify it passes**

Run: `cmake --build build -j --target test_paths && ./build/tests/test_paths`
Expected: PASS, all assertions.

- [ ] **Step 6: Commit**

```bash
git add src/paths.hpp tests/test_paths.cpp tests/CMakeLists.txt
git commit -m "feat: add route constants and slug helpers"
```

---

## Task 3: Schema migration engine

Ported from altinf. Fresh databases get their schema from `Wt::Dbo::createTables()`; numbered migrations carry only deltas.

**Files:**
- Create: `src/db/migrator.hpp`, `src/db/migrator.cpp`
- Create: `tests/test_migrator.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing.
- Produces: `namespace db::migrator` with `struct migration { int version; std::string description; std::function<void(Wt::Dbo::Session&)> apply; }`, `migration sql_migration(int, std::string, std::string)`, `void run(Wt::Dbo::Session&, const std::string& domain, const std::vector<migration>&)`, `int current_version(Wt::Dbo::Session&, const std::string& domain)`, and `inline constexpr int baseline_version = 1`. Every `*_db` constructor in Tasks 4, 6, 7, and 18 calls `run`.

- [ ] **Step 1: Copy the header and implementation from altinf**

```bash
mkdir -p src/db
cp /home/altainia/code/altinf/src/db/migrator.hpp src/db/migrator.hpp
cp /home/altainia/code/altinf/src/db/migrator.cpp src/db/migrator.cpp
```

- [ ] **Step 2: Write the failing test**

`tests/test_migrator.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>
#include <string>
#include <vector>

#include "db/migrator.hpp"

namespace
{
	// A mapped class is required to exercise the engine honestly: run() branches
	// on whether session.createTables() succeeds, and on a session with no mapped
	// classes createTables() trivially succeeds while creating nothing.
	struct widget_record
	{
		std::string label;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, label, "label");
		}
	};

	std::unique_ptr<Wt::Dbo::Session> in_memory_session(bool map_widget = true)
	{
		auto session = std::make_unique<Wt::Dbo::Session>();
		session->setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(":memory:"));
		if(map_widget)
		{
			session->mapClass<widget_record>("widget");
		}
		return session;
	}

	std::vector<db::migrator::migration> add_extra_column()
	{
		std::vector<db::migrator::migration> migrations;
		migrations.push_back(
		  db::migrator::sql_migration(2, "add extra", "ALTER TABLE widget ADD COLUMN extra TEXT"));
		return migrations;
	}
} // namespace

TEST_CASE("current_version is 0 for an unstamped domain")
{
	const auto session = in_memory_session();
	REQUIRE(db::migrator::current_version(*session, "content") == 0);
}

TEST_CASE("a brand-new database gets its schema from createTables and SKIPS the deltas")
{
	// This is the engine's central design decision, and the one most likely to
	// be misread: a fresh database already contains everything the deltas would
	// add, because createTables() builds from the current persist() structs. So
	// run() stamps straight to the latest version and applies nothing.
	const auto session = in_memory_session();

	db::migrator::run(*session, "content", add_extra_column());

	REQUIRE(db::migrator::current_version(*session, "content") == 2);

	Wt::Dbo::Transaction t{*session};
	// Probe for column existence with a SELECT rather than an INSERT: Wt::Dbo
	// adds its own NOT NULL `version` column to every mapped class for
	// optimistic locking, so a raw INSERT that omits it fails for reasons that
	// have nothing to do with what this test is asking.
	//
	// The mapped column exists...
	REQUIRE_NOTHROW(session->query<int>("select count(label) from widget").resultValue());
	// ...but the delta's column does NOT, because the delta was skipped.
	// widget_record has no `extra` field, so createTables() never made one.
	REQUIRE_THROWS(session->query<int>("select count(extra) from widget").resultValue());
}

TEST_CASE("an existing untracked database is assumed to be at baseline, then deltas apply")
{
	// The other branch: tables already exist but were never stamped (a
	// pre-baseline development database). createTables() throws, the engine
	// assumes baseline, and every delta above baseline runs.
	const auto session = in_memory_session();

	{
		Wt::Dbo::Transaction t{*session};
		session->createTables();
	}

	db::migrator::run(*session, "content", add_extra_column());

	REQUIRE(db::migrator::current_version(*session, "content") == 2);

	Wt::Dbo::Transaction t{*session};
	// This time the delta DID run, so the column is there.
	REQUIRE_NOTHROW(session->query<int>("select count(extra) from widget").resultValue());
}

TEST_CASE("deltas apply in version order, and only those above the current version")
{
	const auto session = in_memory_session();

	{
		Wt::Dbo::Transaction t{*session};
		session->createTables();
	}

	// Stamps baseline, then applies v2.
	db::migrator::run(*session, "content", add_extra_column());
	REQUIRE(db::migrator::current_version(*session, "content") == 2);

	// Now a v3 appears. Only v3 should run — re-running v2 would throw
	// "duplicate column name: extra".
	auto migrations = add_extra_column();
	migrations.push_back(
	  db::migrator::sql_migration(3, "add another", "ALTER TABLE widget ADD COLUMN another TEXT"));

	REQUIRE_NOTHROW(db::migrator::run(*session, "content", migrations));
	REQUIRE(db::migrator::current_version(*session, "content") == 3);

	Wt::Dbo::Transaction t{*session};
	REQUIRE_NOTHROW(session->query<int>("select count(extra) from widget").resultValue());
	REQUIRE_NOTHROW(session->query<int>("select count(another) from widget").resultValue());
}

TEST_CASE("run is idempotent — re-running applies nothing")
{
	const auto session = in_memory_session();

	{
		Wt::Dbo::Transaction t{*session};
		session->createTables();
	}

	db::migrator::run(*session, "content", add_extra_column());
	// A second run must not re-execute the ALTER, which would throw.
	REQUIRE_NOTHROW(db::migrator::run(*session, "content", add_extra_column()));
	REQUIRE(db::migrator::current_version(*session, "content") == 2);
}

TEST_CASE("domains track versions independently")
{
	const auto session = in_memory_session();

	db::migrator::run(*session, "content", add_extra_column());

	REQUIRE(db::migrator::current_version(*session, "content") == 2);
	REQUIRE(db::migrator::current_version(*session, "media") == 0);
}

TEST_CASE("an empty migration list stamps the baseline")
{
	// Every *_db wrapper in this project starts with no deltas, so this is the
	// path they all take on a fresh database.
	const auto session = in_memory_session();

	db::migrator::run(*session, "content", {});

	REQUIRE(db::migrator::current_version(*session, "content") == db::migrator::baseline_version);
}
```

**Understand this contract before writing any `*_db` wrapper.** `run()` calls
`session.createTables()` itself on a brand-new database and stamps to the latest version,
skipping the deltas. A wrapper that calls `createTables()` before `run()` would make `run()`
take the "tables exist but untracked" branch on a genuinely fresh database, stamping
baseline instead of latest and then replaying every delta against a schema that already has
them. No wrapper in this plan calls `createTables()`.

- [ ] **Step 3: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_migrator — schema migration engine
add_executable(test_migrator test_migrator.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_migrator PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_migrator PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_migrator)
```

- [ ] **Step 4: Run the test**

Run: `cmake -S . -B build && cmake --build build -j --target test_migrator && ./build/tests/test_migrator`
Expected: PASS, all seven test cases. The engine is ported working code; these tests document the contract the rest of the plan relies on, so there is no red phase to observe here.

If a test fails, the test is wrong, not the engine — `migrator.cpp` is in production use in the sibling project. Report the mismatch rather than editing `migrator.cpp`.

- [ ] **Step 5: Commit**

```bash
git add src/db tests/test_migrator.cpp tests/CMakeLists.txt
git commit -m "feat: port schema migration engine from altinf"
```

---

## Task 4: Tier 1 entities and content_db

**Files:**
- Create: `src/content/page.hpp`, `src/content/content_db.hpp`, `src/content/content_db.cpp`
- Create: `tests/test_content_db.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `db::migrator::run` (Task 3).
- Produces:
  - `struct page_entry { long long id; std::string slug, title, nav_label, meta_description; int nav_order; bool published; }`
  - `struct section_entry { long long id, page_id; int ordinal; std::string type, heading, body, asset_key; }`
  - `class content_db` with `explicit content_db(const std::string& db_path)`, `long long add_page(const page_entry&)`, `long long add_section(const section_entry&)`, `std::vector<page_entry> load_pages(bool published_only)`, `std::optional<page_entry> find_page(const std::string& slug)`, `std::vector<section_entry> load_sections(long long page_id)`, `std::size_t page_count()`.
  - Tasks 5, 12, 14 consume these.

- [ ] **Step 1: Write `src/content/page.hpp`**

Sections use a plain `page_id` foreign key rather than a `Dbo::ptr` relation, matching altinf's flat `_entry`/`_record` split.

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>

#include <string>

struct page_entry
{
	long long   id{0};
	std::string slug;
	std::string title;
	std::string nav_label;
	std::string meta_description;
	int         nav_order{0};
	bool        published{false};
};

struct page_record
{
	std::string slug;
	std::string title;
	std::string nav_label;
	std::string meta_description;
	int         nav_order{0};
	bool        published{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, slug, "slug");
		Wt::Dbo::field(a, title, "title");
		Wt::Dbo::field(a, nav_label, "nav_label");
		Wt::Dbo::field(a, meta_description, "meta_description");
		Wt::Dbo::field(a, nav_order, "nav_order");
		Wt::Dbo::field(a, published, "published");
	}
};

struct section_entry
{
	long long   id{0};
	long long   page_id{0};
	int         ordinal{0};
	std::string type;
	std::string heading;
	std::string body;
	std::string asset_key;
};

struct section_record
{
	long long   page_id{0};
	int         ordinal{0};
	std::string type;
	std::string heading;
	std::string body;
	std::string asset_key;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, page_id, "page_id");
		Wt::Dbo::field(a, ordinal, "ordinal");
		Wt::Dbo::field(a, type, "type");
		Wt::Dbo::field(a, heading, "heading");
		Wt::Dbo::field(a, body, "body");
		Wt::Dbo::field(a, asset_key, "asset_key");
	}
};
```

- [ ] **Step 2: Write the failing test**

`tests/test_content_db.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "content/content_db.hpp"

namespace
{
	page_entry make_page(const std::string& slug, int order, bool published)
	{
		page_entry p;
		p.slug      = slug;
		p.title     = "Title " + slug;
		p.nav_label = "Nav " + slug;
		p.nav_order = order;
		p.published = published;
		return p;
	}
} // namespace

TEST_CASE("pages round-trip through the database")
{
	content_db db{":memory:"};
	const auto id = db.add_page(make_page("frc", 2, true));
	REQUIRE(id > 0);

	const auto found = db.find_page("frc");
	REQUIRE(found.has_value());
	REQUIRE(found->slug == "frc");
	REQUIRE(found->title == "Title frc");
	REQUIRE(found->nav_order == 2);
	REQUIRE(found->published);
}

TEST_CASE("find_page returns nothing for an unknown slug")
{
	content_db db{":memory:"};
	REQUIRE_FALSE(db.find_page("does-not-exist").has_value());
}

TEST_CASE("load_pages orders by nav_order and honors the published filter")
{
	content_db db{":memory:"};
	db.add_page(make_page("sponsors", 3, true));
	db.add_page(make_page("home", 1, true));
	db.add_page(make_page("alumni", 2, false));

	const auto all = db.load_pages(false);
	REQUIRE(all.size() == 3);
	REQUIRE(all[0].slug == "home");
	REQUIRE(all[1].slug == "alumni");
	REQUIRE(all[2].slug == "sponsors");

	const auto published = db.load_pages(true);
	REQUIRE(published.size() == 2);
	REQUIRE(published[0].slug == "home");
	REQUIRE(published[1].slug == "sponsors");
}

TEST_CASE("sections load for their page in ordinal order")
{
	content_db db{":memory:"};
	const auto page_id = db.add_page(make_page("home", 1, true));
	const auto other   = db.add_page(make_page("frc", 2, true));

	section_entry second;
	second.page_id = page_id;
	second.ordinal = 2;
	second.type    = "text";
	second.heading = "Welcome";
	db.add_section(second);

	section_entry first;
	first.page_id = page_id;
	first.ordinal = 1;
	first.type    = "hero";
	db.add_section(first);

	section_entry elsewhere;
	elsewhere.page_id = other;
	elsewhere.ordinal = 1;
	elsewhere.type    = "text";
	db.add_section(elsewhere);

	const auto sections = db.load_sections(page_id);
	REQUIRE(sections.size() == 2);
	REQUIRE(sections[0].type == "hero");
	REQUIRE(sections[1].type == "text");
	REQUIRE(sections[1].heading == "Welcome");
}

TEST_CASE("page_count reports how many pages exist")
{
	content_db db{":memory:"};
	REQUIRE(db.page_count() == 0);
	db.add_page(make_page("home", 1, true));
	REQUIRE(db.page_count() == 1);
}
```

- [ ] **Step 3: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_content_db — tier 1 entities and queries
add_executable(test_content_db test_content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_content_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_content_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_content_db)
```

- [ ] **Step 4: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_content_db`
Expected: FAIL — `content/content_db.hpp` does not exist.

- [ ] **Step 5: Write `src/content/content_db.hpp`**

```cpp
#pragma once

#include <Wt/Dbo/Session.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "page.hpp"

class content_db
{
public:
	explicit content_db(const std::string& db_path);

	long long add_page(const page_entry& e);
	long long add_section(const section_entry& e);

	std::vector<page_entry>    load_pages(bool published_only);
	std::optional<page_entry>  find_page(const std::string& slug);
	std::vector<section_entry> load_sections(long long page_id);
	std::size_t                page_count();

private:
	Wt::Dbo::Session m_dbo;
};
```

- [ ] **Step 6: Write `src/content/content_db.cpp`**

```cpp
#include "content_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>

#include "db/migrator.hpp"

namespace
{
	page_entry to_entry(const Wt::Dbo::ptr<page_record>& r)
	{
		page_entry e;
		e.id               = r.id();
		e.slug             = r->slug;
		e.title            = r->title;
		e.nav_label        = r->nav_label;
		e.meta_description = r->meta_description;
		e.nav_order        = r->nav_order;
		e.published        = r->published;
		return e;
	}

	section_entry to_entry(const Wt::Dbo::ptr<section_record>& r)
	{
		section_entry e;
		e.id        = r.id();
		e.page_id   = r->page_id;
		e.ordinal   = r->ordinal;
		e.type      = r->type;
		e.heading   = r->heading;
		e.body      = r->body;
		e.asset_key = r->asset_key;
		return e;
	}
} // namespace

content_db::content_db(const std::string& db_path)
{
	m_dbo.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
	m_dbo.mapClass<page_record>("page");
	m_dbo.mapClass<section_record>("section");

	// db::migrator::run calls session.createTables() itself on a brand-new
	// database and stamps the baseline version. Calling createTables() here
	// first would hide that, leaving the domain permanently at version 0.
	// No post-baseline deltas yet. New columns are added here as numbered
	// migrations rather than by editing the persist() structs alone.
	db::migrator::run(m_dbo, "content", {});
}

long long content_db::add_page(const page_entry& e)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 r = std::make_unique<page_record>();
	r->slug                = e.slug;
	r->title               = e.title;
	r->nav_label           = e.nav_label;
	r->meta_description    = e.meta_description;
	r->nav_order           = e.nav_order;
	r->published           = e.published;
	const auto p = m_dbo.add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p. Without it, id() returns the unset sentinel: Dbo only
	// flushes automatically before a query or a commit, and neither has
	// happened yet inside this transaction.
	m_dbo.flush();
	return p.id();
}

long long content_db::add_section(const section_entry& e)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 r = std::make_unique<section_record>();
	r->page_id             = e.page_id;
	r->ordinal             = e.ordinal;
	r->type                = e.type;
	r->heading             = e.heading;
	r->body                = e.body;
	r->asset_key           = e.asset_key;
	const auto p = m_dbo.add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p. Without it, id() returns the unset sentinel: Dbo only
	// flushes automatically before a query or a commit, and neither has
	// happened yet inside this transaction.
	m_dbo.flush();
	return p.id();
}

std::vector<page_entry> content_db::load_pages(bool published_only)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 query = m_dbo.find<page_record>();
	if(published_only)
	{
		query.where("published = ?").bind(true);
	}
	query.orderBy("nav_order");

	std::vector<page_entry> out;
	for(const auto& r: query.resultList())
	{
		out.push_back(to_entry(r));
	}
	return out;
}

std::optional<page_entry> content_db::find_page(const std::string& slug)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           r = m_dbo.find<page_record>().where("slug = ?").bind(slug).resultValue();
	if(!r)
	{
		return std::nullopt;
	}
	return to_entry(r);
}

std::vector<section_entry> content_db::load_sections(long long page_id)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           results =
	  m_dbo.find<section_record>().where("page_id = ?").bind(page_id).orderBy("ordinal").resultList();

	std::vector<section_entry> out;
	for(const auto& r: results)
	{
		out.push_back(to_entry(r));
	}
	return out;
}

std::size_t content_db::page_count()
{
	Wt::Dbo::Transaction t{m_dbo};
	return static_cast<std::size_t>(m_dbo.find<page_record>().resultList().size());
}
```

- [ ] **Step 7: Run the test to verify it passes**

Run: `cmake --build build -j --target test_content_db && ./build/tests/test_content_db`
Expected: PASS, all five test cases.

- [ ] **Step 8: Commit**

```bash
git add src/content tests/test_content_db.cpp tests/CMakeLists.txt
git commit -m "feat: add page and section entities with content_db queries"
```

---

## Task 5: Robot, sponsor, and event entities

Extends `content_db` rather than adding a second wrapper: these are all tier 1 editorial copy sharing one schema domain.

**Files:**
- Create: `src/content/robot.hpp`, `src/content/sponsor.hpp`, `src/content/event.hpp`
- Modify: `src/content/content_db.hpp`, `src/content/content_db.cpp`
- Create: `tests/test_content_entities.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `content_db` (Task 4).
- Produces:
  - `struct robot_entry { long long id; int year; std::string name, slug, season, description, specs, awards, hero_asset_key; }`
  - `struct sponsor_entry { long long id; std::string name, tier, url, logo_asset_key; int sort_order; }`
  - `struct event_entry { long long id; std::string title, location, description, kind; Wt::WDateTime starts_at, ends_at; int season; }`
  - `content_db` gains `add_robot`, `load_robots`, `find_robot(slug)`, `add_sponsor`, `load_sponsors_by_tier`, `add_event`, `load_upcoming_events(Wt::WDateTime now)`, `load_events_by_season()`.
  - Tasks 15, 16 consume these.

- [ ] **Step 1: Write `src/content/robot.hpp`**

Robot gallery images are not stored here. They come from `media_item` rows whose `album` equals the robot slug (Task 6), which keeps every image reference in tier 2.

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>

#include <string>

struct robot_entry
{
	long long   id{0};
	int         year{0};
	std::string name;
	std::string slug;
	std::string season;
	std::string description;
	std::string specs;
	std::string awards;
	std::string hero_asset_key;
};

struct robot_record
{
	int         year{0};
	std::string name;
	std::string slug;
	std::string season;
	std::string description;
	std::string specs;
	std::string awards;
	std::string hero_asset_key;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, year, "year");
		Wt::Dbo::field(a, name, "name");
		Wt::Dbo::field(a, slug, "slug");
		Wt::Dbo::field(a, season, "season");
		Wt::Dbo::field(a, description, "description");
		Wt::Dbo::field(a, specs, "specs");
		Wt::Dbo::field(a, awards, "awards");
		Wt::Dbo::field(a, hero_asset_key, "hero_asset_key");
	}
};
```

- [ ] **Step 2: Write `src/content/sponsor.hpp`**

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>

#include <string>

struct sponsor_entry
{
	long long   id{0};
	std::string name;
	std::string tier;
	std::string url;
	std::string logo_asset_key;
	int         sort_order{0};
};

struct sponsor_record
{
	std::string name;
	std::string tier;
	std::string url;
	std::string logo_asset_key;
	int         sort_order{0};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, name, "name");
		Wt::Dbo::field(a, tier, "tier");
		Wt::Dbo::field(a, url, "url");
		Wt::Dbo::field(a, logo_asset_key, "logo_asset_key");
		Wt::Dbo::field(a, sort_order, "sort_order");
	}
};
```

- [ ] **Step 3: Write `src/content/event.hpp`**

`season` groups the schedule view; `kind` lets it filter competitions from meetings and outreach.

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

struct event_entry
{
	long long     id{0};
	std::string   title;
	Wt::WDateTime starts_at;
	Wt::WDateTime ends_at;
	std::string   location;
	std::string   description;
	int           season{0};
	std::string   kind;
};

struct event_record
{
	std::string   title;
	Wt::WDateTime starts_at;
	Wt::WDateTime ends_at;
	std::string   location;
	std::string   description;
	int           season{0};
	std::string   kind;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, title, "title");
		Wt::Dbo::field(a, starts_at, "starts_at");
		Wt::Dbo::field(a, ends_at, "ends_at");
		Wt::Dbo::field(a, location, "location");
		Wt::Dbo::field(a, description, "description");
		Wt::Dbo::field(a, season, "season");
		Wt::Dbo::field(a, kind, "kind");
	}
};
```

- [ ] **Step 4: Write the failing test**

`tests/test_content_entities.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

#include "content/content_db.hpp"

namespace
{
	Wt::WDateTime at(int year, int month, int day)
	{
		return Wt::WDateTime{Wt::WDate{year, month, day}, Wt::WTime{9, 0}};
	}

	event_entry make_event(const std::string& title, Wt::WDateTime start, int season)
	{
		event_entry e;
		e.title     = title;
		e.starts_at = start;
		e.ends_at   = start.addSecs(3600);
		e.season    = season;
		e.kind      = "competition";
		return e;
	}
} // namespace

TEST_CASE("robots round-trip and load newest first")
{
	content_db db{":memory:"};

	robot_entry older;
	older.year        = 2014;
	older.name        = "Robbie";
	older.slug        = "robbie-2014";
	older.description = "First robot.";
	db.add_robot(older);

	robot_entry newer;
	newer.year = 2025;
	newer.name = "Unnamed Robot";
	newer.slug = "unnamed-robot-2025";
	db.add_robot(newer);

	const auto robots = db.load_robots();
	REQUIRE(robots.size() == 2);
	REQUIRE(robots[0].year == 2025);
	REQUIRE(robots[1].year == 2014);

	const auto found = db.find_robot("robbie-2014");
	REQUIRE(found.has_value());
	REQUIRE(found->name == "Robbie");
	REQUIRE(found->description == "First robot.");
}

TEST_CASE("find_robot returns nothing for an unknown slug")
{
	content_db db{":memory:"};
	REQUIRE_FALSE(db.find_robot("nope").has_value());
}

TEST_CASE("robot years need not be contiguous")
{
	// There is no 2021 robot — the COVID season. The model must not assume a
	// contiguous range.
	content_db db{":memory:"};

	for(const int year: {2020, 2022})
	{
		robot_entry r;
		r.year = year;
		r.name = "Robot " + std::to_string(year);
		r.slug = "robot-" + std::to_string(year);
		db.add_robot(r);
	}

	const auto robots = db.load_robots();
	REQUIRE(robots.size() == 2);
	REQUIRE(robots[0].year == 2022);
	REQUIRE(robots[1].year == 2020);
}

TEST_CASE("sponsors group by tier in sort order")
{
	content_db db{":memory:"};

	sponsor_entry b;
	b.name       = "Beta Corp";
	b.tier       = "Business";
	b.sort_order = 2;
	db.add_sponsor(b);

	sponsor_entry a;
	a.name       = "Alpha Inc";
	a.tier       = "Business";
	a.sort_order = 1;
	db.add_sponsor(a);

	sponsor_entry e;
	e.name = "Northtown High";
	e.tier = "Education";
	db.add_sponsor(e);

	const auto business = db.load_sponsors_by_tier("Business");
	REQUIRE(business.size() == 2);
	REQUIRE(business[0].name == "Alpha Inc");
	REQUIRE(business[1].name == "Beta Corp");

	REQUIRE(db.load_sponsors_by_tier("Education").size() == 1);
	REQUIRE(db.load_sponsors_by_tier("Foundations").empty());
}

TEST_CASE("upcoming events exclude the past and sort soonest first")
{
	content_db db{":memory:"};
	db.add_event(make_event("Kickoff", at(2026, 1, 10), 2026));
	db.add_event(make_event("Regional", at(2026, 3, 14), 2026));
	db.add_event(make_event("Old Regional", at(2025, 3, 14), 2025));

	const auto upcoming = db.load_upcoming_events(at(2026, 2, 1));
	REQUIRE(upcoming.size() == 1);
	REQUIRE(upcoming[0].title == "Regional");
}

TEST_CASE("schedule groups by season, newest season first, events chronological")
{
	content_db db{":memory:"};
	db.add_event(make_event("Regional", at(2026, 3, 14), 2026));
	db.add_event(make_event("Kickoff", at(2026, 1, 10), 2026));
	db.add_event(make_event("Old Regional", at(2025, 3, 14), 2025));

	const auto seasons = db.load_events_by_season();
	REQUIRE(seasons.size() == 2);
	REQUIRE(seasons[0].first == 2026);
	REQUIRE(seasons[0].second.size() == 2);
	REQUIRE(seasons[0].second[0].title == "Kickoff");
	REQUIRE(seasons[0].second[1].title == "Regional");
	REQUIRE(seasons[1].first == 2025);
	REQUIRE(seasons[1].second.size() == 1);
}
```

- [ ] **Step 5: Add the sources to the test target**

Replace the `test_content_db` block in `tests/CMakeLists.txt` with both targets:

```cmake
# test_content_db — tier 1 entities and queries
add_executable(test_content_db test_content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_content_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_content_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_content_db)

# test_content_entities — robots, sponsors, events
add_executable(test_content_entities test_content_entities.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_content_entities PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_content_entities PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_content_entities)
```

- [ ] **Step 6: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_content_entities`
Expected: FAIL — `add_robot` is not a member of `content_db`.

- [ ] **Step 7: Extend `src/content/content_db.hpp`**

Add these includes and members:

```cpp
#include <utility>

#include "event.hpp"
#include "robot.hpp"
#include "sponsor.hpp"
```

and inside the `public:` section, after `page_count()`:

```cpp
	long long add_robot(const robot_entry& e);
	long long add_sponsor(const sponsor_entry& e);
	long long add_event(const event_entry& e);

	std::vector<robot_entry>   load_robots(); // newest year first
	std::optional<robot_entry> find_robot(const std::string& slug);
	std::vector<sponsor_entry> load_sponsors_by_tier(const std::string& tier);

	// Events with starts_at >= now, soonest first. Backs /upcoming-events.
	std::vector<event_entry> load_upcoming_events(const Wt::WDateTime& now);

	// (season, events) newest season first, events chronological within a
	// season. Backs /schedule, which retains past events.
	std::vector<std::pair<int, std::vector<event_entry>>> load_events_by_season();
```

- [ ] **Step 8: Extend `src/content/content_db.cpp`**

Add to the anonymous namespace:

```cpp
	robot_entry to_entry(const Wt::Dbo::ptr<robot_record>& r)
	{
		robot_entry e;
		e.id             = r.id();
		e.year           = r->year;
		e.name           = r->name;
		e.slug           = r->slug;
		e.season         = r->season;
		e.description    = r->description;
		e.specs          = r->specs;
		e.awards         = r->awards;
		e.hero_asset_key = r->hero_asset_key;
		return e;
	}

	sponsor_entry to_entry(const Wt::Dbo::ptr<sponsor_record>& r)
	{
		sponsor_entry e;
		e.id             = r.id();
		e.name           = r->name;
		e.tier           = r->tier;
		e.url            = r->url;
		e.logo_asset_key = r->logo_asset_key;
		e.sort_order     = r->sort_order;
		return e;
	}

	event_entry to_entry(const Wt::Dbo::ptr<event_record>& r)
	{
		event_entry e;
		e.id          = r.id();
		e.title       = r->title;
		e.starts_at   = r->starts_at;
		e.ends_at     = r->ends_at;
		e.location    = r->location;
		e.description = r->description;
		e.season      = r->season;
		e.kind        = r->kind;
		return e;
	}
```

Add the three `mapClass` calls in the constructor, immediately after the existing two:

```cpp
	m_dbo.mapClass<robot_record>("robot");
	m_dbo.mapClass<sponsor_record>("sponsor");
	m_dbo.mapClass<event_record>("event");
```

Append the query implementations:

```cpp
long long content_db::add_robot(const robot_entry& e)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 r = std::make_unique<robot_record>();
	r->year                = e.year;
	r->name                = e.name;
	r->slug                = e.slug;
	r->season              = e.season;
	r->description         = e.description;
	r->specs               = e.specs;
	r->awards              = e.awards;
	r->hero_asset_key      = e.hero_asset_key;
	const auto p = m_dbo.add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p. Without it, id() returns the unset sentinel: Dbo only
	// flushes automatically before a query or a commit, and neither has
	// happened yet inside this transaction.
	m_dbo.flush();
	return p.id();
}

long long content_db::add_sponsor(const sponsor_entry& e)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 r = std::make_unique<sponsor_record>();
	r->name                = e.name;
	r->tier                = e.tier;
	r->url                 = e.url;
	r->logo_asset_key      = e.logo_asset_key;
	r->sort_order          = e.sort_order;
	const auto p = m_dbo.add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p. Without it, id() returns the unset sentinel: Dbo only
	// flushes automatically before a query or a commit, and neither has
	// happened yet inside this transaction.
	m_dbo.flush();
	return p.id();
}

long long content_db::add_event(const event_entry& e)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 r = std::make_unique<event_record>();
	r->title               = e.title;
	r->starts_at           = e.starts_at;
	r->ends_at             = e.ends_at;
	r->location            = e.location;
	r->description         = e.description;
	r->season              = e.season;
	r->kind                = e.kind;
	const auto p = m_dbo.add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p. Without it, id() returns the unset sentinel: Dbo only
	// flushes automatically before a query or a commit, and neither has
	// happened yet inside this transaction.
	m_dbo.flush();
	return p.id();
}

std::vector<robot_entry> content_db::load_robots()
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           results = m_dbo.find<robot_record>().orderBy("year desc").resultList();

	std::vector<robot_entry> out;
	for(const auto& r: results)
	{
		out.push_back(to_entry(r));
	}
	return out;
}

std::optional<robot_entry> content_db::find_robot(const std::string& slug)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           r = m_dbo.find<robot_record>().where("slug = ?").bind(slug).resultValue();
	if(!r)
	{
		return std::nullopt;
	}
	return to_entry(r);
}

std::vector<sponsor_entry> content_db::load_sponsors_by_tier(const std::string& tier)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           results =
	  m_dbo.find<sponsor_record>().where("tier = ?").bind(tier).orderBy("sort_order, name").resultList();

	std::vector<sponsor_entry> out;
	for(const auto& r: results)
	{
		out.push_back(to_entry(r));
	}
	return out;
}

std::vector<event_entry> content_db::load_upcoming_events(const Wt::WDateTime& now)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           results =
	  m_dbo.find<event_record>().where("starts_at >= ?").bind(now).orderBy("starts_at").resultList();

	std::vector<event_entry> out;
	for(const auto& r: results)
	{
		out.push_back(to_entry(r));
	}
	return out;
}

std::vector<std::pair<int, std::vector<event_entry>>> content_db::load_events_by_season()
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           results = m_dbo.find<event_record>().orderBy("season desc, starts_at").resultList();

	std::vector<std::pair<int, std::vector<event_entry>>> out;
	for(const auto& r: results)
	{
		const auto e = to_entry(r);
		if(out.empty() || out.back().first != e.season)
		{
			out.emplace_back(e.season, std::vector<event_entry>{});
		}
		out.back().second.push_back(e);
	}
	return out;
}
```

- [ ] **Step 9: Run both test targets to verify they pass**

Run: `cmake --build build -j && ./build/tests/test_content_entities && ./build/tests/test_content_db`
Expected: PASS. `test_content_db` must still pass — the three new `mapClass` calls change the schema it creates.

- [ ] **Step 10: Commit**

```bash
git add src/content tests/test_content_entities.cpp tests/CMakeLists.txt
git commit -m "feat: add robot, sponsor, and event entities with their queries"
```

---

## Task 6: Tier 2 entities, media_db, and the media scanner

Media, alumni entries, and their alt text live outside git. This task builds the store that reads them and the scanner that validates them.

**Files:**
- Create: `src/media/asset.hpp`, `src/media/media_db.hpp`, `src/media/media_db.cpp`
- Create: `src/media/media_scanner.hpp`, `src/media/media_scanner.cpp`
- Modify: `src/content/content_db.hpp`, `src/content/content_db.cpp` (add `referenced_asset_keys`)
- Create: `tests/test_media_scanner.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `db::migrator::run` (Task 3), `content_db` (Tasks 4–5).
- Produces:
  - `struct asset_entry { long long id; std::string key, path, alt_text, credit; int width, height; }`
  - `struct media_item_entry { long long id; int year, ordinal; std::string album, caption, asset_key; }`
  - `struct alumni_entry { long long id; std::string name, team_role, note, asset_key; int grad_year; bool published; }`
  - `class media_db` with `explicit media_db(const std::string& db_path)`, `void upsert_asset(const asset_entry&)`, `std::optional<asset_entry> find_asset(const std::string& key)`, `void upsert_media_item(const media_item_entry&)`, `std::vector<media_item_entry> load_album(const std::string& album)`, `std::vector<std::string> load_album_names()`, `void upsert_alumni(const alumni_entry&)`, `std::vector<alumni_entry> load_alumni(bool published_only)`.
  - `namespace media` with `struct scan_result { int assets_upserted, media_items_upserted, alumni_upserted; std::vector<std::string> errors; }`, `scan_result scan(media_db&, const std::filesystem::path& media_dir)`, `std::vector<std::string> find_unresolved(media_db&, const std::vector<std::string>& referenced_keys)`.
  - `content_db::referenced_asset_keys()` returning every non-empty asset key mentioned by sections, robots, and sponsors.
  - Tasks 11, 13, 15, 17, 20 consume these.

- [ ] **Step 1: Write `src/media/asset.hpp`**

`alt_text` is a non-optional `std::string`, which Wt::Dbo maps as `NOT NULL`. That stops a null from ever reaching the column; the scanner in Step 5 rejects the empty string, which SQL alone would allow. The two together are the accessibility gate.

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>

#include <string>

struct asset_entry
{
	long long   id{0};
	std::string key;
	std::string path;
	std::string alt_text;
	std::string credit;
	int         width{0};
	int         height{0};
};

struct asset_record
{
	std::string key;
	std::string path;
	std::string alt_text; // NOT NULL via Dbo; non-empty enforced by media::scan
	std::string credit;
	int         width{0};
	int         height{0};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, key, "key");
		Wt::Dbo::field(a, path, "path");
		Wt::Dbo::field(a, alt_text, "alt_text");
		Wt::Dbo::field(a, credit, "credit");
		Wt::Dbo::field(a, width, "width");
		Wt::Dbo::field(a, height, "height");
	}
};

struct media_item_entry
{
	long long   id{0};
	int         year{0};
	std::string album;
	std::string caption;
	std::string asset_key;
	int         ordinal{0};
};

struct media_item_record
{
	int         year{0};
	std::string album;
	std::string caption;
	std::string asset_key;
	int         ordinal{0};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, year, "year");
		Wt::Dbo::field(a, album, "album");
		Wt::Dbo::field(a, caption, "caption");
		Wt::Dbo::field(a, asset_key, "asset_key");
		Wt::Dbo::field(a, ordinal, "ordinal");
	}
};

// Alumni name real people. This is tier 2 for the same reason student
// photographs are: it never enters version history.
struct alumni_entry
{
	long long   id{0};
	std::string name;
	int         grad_year{0};
	std::string team_role;
	std::string note;
	std::string asset_key;
	bool        published{false};
};

struct alumni_record
{
	std::string name;
	int         grad_year{0};
	std::string team_role;
	std::string note;
	std::string asset_key;
	bool        published{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, name, "name");
		Wt::Dbo::field(a, grad_year, "grad_year");
		Wt::Dbo::field(a, team_role, "team_role");
		Wt::Dbo::field(a, note, "note");
		Wt::Dbo::field(a, asset_key, "asset_key");
		Wt::Dbo::field(a, published, "published");
	}
};
```

- [ ] **Step 2: Write the failing test**

`tests/test_media_scanner.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

#include "content/content_db.hpp"
#include "media/media_scanner.hpp"

namespace
{
	// Each test gets its own directory so parallel CTest runs cannot collide.
	std::filesystem::path make_media_dir(const std::string& name)
	{
		const auto dir = std::filesystem::temp_directory_path() / ("ntr-media-" + name);
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir / "img");
		return dir;
	}

	void write_file(const std::filesystem::path& path, const std::string& contents)
	{
		std::ofstream out{path};
		out << contents;
	}
} // namespace

TEST_CASE("scan loads assets, media items, and alumni from the manifest")
{
	const auto dir = make_media_dir("happy");
	write_file(dir / "img" / "logo.png", "fake-png");
	write_file(dir / "img" / "team.jpg", "fake-jpg");
	write_file(dir / "manifest.json", R"({
	  "assets": [
	    {"key":"logo.site","file":"img/logo.png","alt":"Northtown Robotics logo","width":400,"height":120},
	    {"key":"media.2025.01","file":"img/team.jpg","alt":"The team at the 2025 regional"}
	  ],
	  "media_items": [
	    {"album":"2025","year":2025,"caption":"Regional","asset_key":"media.2025.01","ordinal":1}
	  ],
	  "alumni": [
	    {"name":"A. Graduate","grad_year":2020,"team_role":"Lead Programmer","published":true}
	  ]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.errors.empty());
	REQUIRE(result.assets_upserted == 2);
	REQUIRE(result.media_items_upserted == 1);
	REQUIRE(result.alumni_upserted == 1);

	const auto logo = db.find_asset("logo.site");
	REQUIRE(logo.has_value());
	REQUIRE(logo->alt_text == "Northtown Robotics logo");
	REQUIRE(logo->width == 400);

	REQUIRE(db.load_album("2025").size() == 1);
	REQUIRE(db.load_alumni(true).size() == 1);
	REQUIRE(db.load_alumni(true)[0].name == "A. Graduate");
}

TEST_CASE("scan rejects an asset with empty alt text")
{
	const auto dir = make_media_dir("noalt");
	write_file(dir / "img" / "logo.png", "fake-png");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/logo.png","alt":""}]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.assets_upserted == 0);
	REQUIRE(result.errors.size() == 1);
	REQUIRE(result.errors[0].find("logo.site") != std::string::npos);
	REQUIRE_FALSE(db.find_asset("logo.site").has_value());
}

TEST_CASE("scan reports an asset whose file is missing from disk")
{
	const auto dir = make_media_dir("missing");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/absent.png","alt":"Logo"}]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.assets_upserted == 0);
	REQUIRE(result.errors.size() == 1);
	REQUIRE(result.errors[0].find("absent.png") != std::string::npos);
}

TEST_CASE("scan never throws on a structurally malformed manifest")
{
	// Wt::Json's Array/Object conversion operators throw TypeException on a
	// type mismatch. scan() runs at server startup, so one typo'd manifest must
	// produce errors, not a boot failure.
	const auto dir = make_media_dir("malformed");

	for(const auto* const manifest: {R"({"assets": {}})",
	                                 R"({"assets": "oops"})",
	                                 R"({"assets": null})",
	                                 R"({"assets": [42]})",
	                                 R"({"assets": ["not-an-object"]})",
	                                 R"({"alumni": 7})",
	                                 R"({"media_items": {"album": "2025"}})"})
	{
		write_file(dir / "manifest.json", manifest);

		media_db db{":memory:"};
		REQUIRE_NOTHROW(media::scan(db, dir));
		// And it reports the problem rather than swallowing it.
		REQUIRE_FALSE(media::scan(db, dir).errors.empty());
	}
}

TEST_CASE("a wrong-typed scalar field degrades instead of throwing")
{
	const auto dir = make_media_dir("badscalar");
	write_file(dir / "img" / "logo.png", "fake-png");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/logo.png","alt":"Logo","width":"not-a-number"}]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	// toNumber() coerces and falls back, so the asset still loads.
	REQUIRE(result.assets_upserted == 1);
	const auto logo = db.find_asset("logo.site");
	REQUIRE(logo.has_value());
	REQUIRE(logo->width == 0);
}

TEST_CASE("load_album_names deduplicates across non-adjacent rows")
{
	// album and year are independent, so one album spanning two years
	// interleaves with other albums under "year desc, album".
	media_db db{":memory:"};

	const auto add = [&db](const std::string& album, int year, const std::string& key)
	{
		media_item_entry e;
		e.album     = album;
		e.year      = year;
		e.asset_key = key;
		db.upsert_media_item(e);
	};

	add("Regionals", 2025, "m1");
	add("Districts", 2024, "m2");
	add("Regionals", 2024, "m3");

	const auto names = db.load_album_names();
	REQUIRE(names.size() == 2);
	REQUIRE(std::count(names.begin(), names.end(), "Regionals") == 1);
}

TEST_CASE("scan reports a missing manifest without throwing")
{
	const auto dir = make_media_dir("nomanifest");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.errors.size() == 1);
	REQUIRE(result.errors[0].find("manifest.json") != std::string::npos);
}

TEST_CASE("scan is idempotent — re-running updates rather than duplicates")
{
	const auto dir = make_media_dir("idempotent");
	write_file(dir / "img" / "logo.png", "fake-png");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/logo.png","alt":"First alt"}]
	})");

	media_db db{":memory:"};
	REQUIRE(media::scan(db, dir).assets_upserted == 1);

	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/logo.png","alt":"Second alt"}]
	})");
	REQUIRE(media::scan(db, dir).assets_upserted == 1);

	const auto logo = db.find_asset("logo.site");
	REQUIRE(logo.has_value());
	REQUIRE(logo->alt_text == "Second alt");
}

TEST_CASE("find_unresolved reports referenced keys the store does not have")
{
	const auto dir = make_media_dir("unresolved");
	write_file(dir / "img" / "logo.png", "fake-png");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/logo.png","alt":"Logo"}]
	})");

	media_db db{":memory:"};
	media::scan(db, dir);

	const auto missing = media::find_unresolved(db, {"logo.site", "logo.frc", "robot.robbie.hero"});
	REQUIRE(missing.size() == 2);
	REQUIRE(missing[0] == "logo.frc");
	REQUIRE(missing[1] == "robot.robbie.hero");

	REQUIRE(media::find_unresolved(db, {"logo.site"}).empty());
}

TEST_CASE("referenced_asset_keys collects keys from sections, robots, and sponsors")
{
	content_db db{":memory:"};

	page_entry page;
	page.slug      = "home";
	page.title     = "Home";
	page.published = true;
	const auto page_id = db.add_page(page);

	section_entry with_asset;
	with_asset.page_id   = page_id;
	with_asset.ordinal   = 1;
	with_asset.type      = "hero";
	with_asset.asset_key = "hero.home";
	db.add_section(with_asset);

	section_entry without_asset;
	without_asset.page_id = page_id;
	without_asset.ordinal = 2;
	without_asset.type    = "text";
	db.add_section(without_asset);

	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Unnamed Robot";
	robot.slug           = "unnamed-robot-2025";
	robot.hero_asset_key = "robot.unnamed.hero";
	db.add_robot(robot);

	sponsor_entry sponsor;
	sponsor.name           = "Alpha Inc";
	sponsor.tier           = "Business";
	sponsor.logo_asset_key = "sponsor.alpha";
	db.add_sponsor(sponsor);

	const auto keys = db.referenced_asset_keys();
	REQUIRE(keys.size() == 3);
	// Sorted and de-duplicated, and the empty key is never included.
	REQUIRE(keys[0] == "hero.home");
	REQUIRE(keys[1] == "robot.unnamed.hero");
	REQUIRE(keys[2] == "sponsor.alpha");
}
```

- [ ] **Step 3: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_media_scanner — tier 2 store, manifest scanning, unresolved-key detection
add_executable(test_media_scanner test_media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_media_scanner PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_scanner PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_media_scanner)
```

- [ ] **Step 4: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_media_scanner`
Expected: FAIL — `media/media_scanner.hpp` does not exist.

- [ ] **Step 5: Write `src/media/media_db.hpp`**

```cpp
#pragma once

#include <Wt/Dbo/Session.h>

#include <optional>
#include <string>
#include <vector>

#include "asset.hpp"

class media_db
{
public:
	explicit media_db(const std::string& db_path);

	// Insert, or update in place when the key already exists. Keys are stable
	// identifiers referenced from tier 1 fixtures, so re-provisioning the media
	// store must never duplicate a row.
	void upsert_asset(const asset_entry& e);
	void upsert_media_item(const media_item_entry& e);
	void upsert_alumni(const alumni_entry& e);

	std::optional<asset_entry>    find_asset(const std::string& key);
	std::vector<media_item_entry> load_album(const std::string& album);
	std::vector<std::string>      load_album_names(); // newest year first
	std::vector<alumni_entry>     load_alumni(bool published_only);

private:
	Wt::Dbo::Session m_dbo;
};
```

- [ ] **Step 6: Write `src/media/media_db.cpp`**

Note on the upsert pattern below: unlike `content_db::add_page`, these methods never read
`.id()` off a freshly added object, so they do **not** need an explicit `m_dbo.flush()`.
Calling `.modify()` on a just-added `Dbo::ptr` is safe — the object is already in the
session and the values are written when the transaction commits. Do not add a flush here
by analogy with `content_db`.

```cpp
#include "media_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>
#include <unordered_set>

#include "db/migrator.hpp"

namespace
{
	asset_entry to_entry(const Wt::Dbo::ptr<asset_record>& r)
	{
		asset_entry e;
		e.id       = r.id();
		e.key      = r->key;
		e.path     = r->path;
		e.alt_text = r->alt_text;
		e.credit   = r->credit;
		e.width    = r->width;
		e.height   = r->height;
		return e;
	}

	media_item_entry to_entry(const Wt::Dbo::ptr<media_item_record>& r)
	{
		media_item_entry e;
		e.id        = r.id();
		e.year      = r->year;
		e.album     = r->album;
		e.caption   = r->caption;
		e.asset_key = r->asset_key;
		e.ordinal   = r->ordinal;
		return e;
	}

	alumni_entry to_entry(const Wt::Dbo::ptr<alumni_record>& r)
	{
		alumni_entry e;
		e.id        = r.id();
		e.name      = r->name;
		e.grad_year = r->grad_year;
		e.team_role = r->team_role;
		e.note      = r->note;
		e.asset_key = r->asset_key;
		e.published = r->published;
		return e;
	}
} // namespace

media_db::media_db(const std::string& db_path)
{
	m_dbo.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
	m_dbo.mapClass<asset_record>("asset");
	m_dbo.mapClass<media_item_record>("media_item");
	m_dbo.mapClass<alumni_record>("alumni");

	// db::migrator::run calls session.createTables() itself on a brand-new
	// database and stamps the baseline version. Calling createTables() here
	// first would hide that, leaving the domain permanently at version 0.
	db::migrator::run(m_dbo, "media", {});
}

void media_db::upsert_asset(const asset_entry& e)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 existing = m_dbo.find<asset_record>().where("key = ?").bind(e.key).resultValue();
	if(!existing)
	{
		auto r   = std::make_unique<asset_record>();
		r->key   = e.key;
		existing = m_dbo.add(std::move(r));
	}
	existing.modify()->path     = e.path;
	existing.modify()->alt_text = e.alt_text;
	existing.modify()->credit   = e.credit;
	existing.modify()->width    = e.width;
	existing.modify()->height   = e.height;
}

void media_db::upsert_media_item(const media_item_entry& e)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 existing = m_dbo.find<media_item_record>().where("asset_key = ?").bind(e.asset_key).resultValue();
	if(!existing)
	{
		auto r       = std::make_unique<media_item_record>();
		r->asset_key = e.asset_key;
		existing     = m_dbo.add(std::move(r));
	}
	existing.modify()->year    = e.year;
	existing.modify()->album   = e.album;
	existing.modify()->caption = e.caption;
	existing.modify()->ordinal = e.ordinal;
}

void media_db::upsert_alumni(const alumni_entry& e)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 existing =
	  m_dbo.find<alumni_record>().where("name = ? and grad_year = ?").bind(e.name).bind(e.grad_year).resultValue();
	if(!existing)
	{
		auto r        = std::make_unique<alumni_record>();
		r->name       = e.name;
		r->grad_year  = e.grad_year;
		existing      = m_dbo.add(std::move(r));
	}
	existing.modify()->team_role = e.team_role;
	existing.modify()->note      = e.note;
	existing.modify()->asset_key = e.asset_key;
	existing.modify()->published = e.published;
}

std::optional<asset_entry> media_db::find_asset(const std::string& key)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           r = m_dbo.find<asset_record>().where("key = ?").bind(key).resultValue();
	if(!r)
	{
		return std::nullopt;
	}
	return to_entry(r);
}

std::vector<media_item_entry> media_db::load_album(const std::string& album)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           results =
	  m_dbo.find<media_item_record>().where("album = ?").bind(album).orderBy("ordinal").resultList();

	std::vector<media_item_entry> out;
	for(const auto& r: results)
	{
		out.push_back(to_entry(r));
	}
	return out;
}

std::vector<std::string> media_db::load_album_names()
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           results = m_dbo.find<media_item_record>().orderBy("year desc, album").resultList();

	// Deduplicate against everything seen, not just the previous row: album and
	// year are independent fields, so one album spanning two years interleaves
	// with other albums under "year desc, album" and would otherwise be emitted
	// twice from non-adjacent positions.
	std::vector<std::string>        out;
	std::unordered_set<std::string> seen;
	for(const auto& r: results)
	{
		if(seen.insert(r->album).second)
		{
			out.push_back(r->album);
		}
	}
	return out;
}

std::vector<alumni_entry> media_db::load_alumni(bool published_only)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 query = m_dbo.find<alumni_record>();
	if(published_only)
	{
		query.where("published = ?").bind(true);
	}
	query.orderBy("grad_year desc, name");

	std::vector<alumni_entry> out;
	for(const auto& r: query.resultList())
	{
		out.push_back(to_entry(r));
	}
	return out;
}
```

- [ ] **Step 7: Write `src/media/media_scanner.hpp`**

```cpp
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "media_db.hpp"

namespace media
{
	inline constexpr const char* manifest_filename = "manifest.json";

	struct scan_result
	{
		int                      assets_upserted{0};
		int                      media_items_upserted{0};
		int                      alumni_upserted{0};
		std::vector<std::string> errors;
	};

	// Read <media_dir>/manifest.json and upsert its contents into db. Never
	// throws: a malformed manifest, a missing file, or missing alt text is
	// reported through scan_result::errors so startup can log and continue.
	scan_result scan(media_db& db, const std::filesystem::path& media_dir);

	// Referenced keys with no asset in the store, sorted. Backs the
	// unresolved-key gate: assets are absent at build time by design, so this
	// check runs at startup and in the end-to-end suite instead.
	std::vector<std::string> find_unresolved(media_db& db, const std::vector<std::string>& referenced_keys);
} // namespace media
```

- [ ] **Step 8: Write `src/media/media_scanner.cpp`**

```cpp
#include "media_scanner.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Value.h>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace
{
	std::string get_string(const Wt::Json::Object& obj, const char* name)
	{
		if(!obj.contains(name))
		{
			return {};
		}
		return obj.get(name).toString().orIfNull("");
	}

	int get_int(const Wt::Json::Object& obj, const char* name)
	{
		if(!obj.contains(name))
		{
			return 0;
		}
		return obj.get(name).toNumber().orIfNull(0);
	}

	bool get_bool(const Wt::Json::Object& obj, const char* name)
	{
		if(!obj.contains(name))
		{
			return false;
		}
		return obj.get(name).toBool().orIfNull(false);
	}

	// Wt::Json's conversion operators throw TypeException on a type mismatch,
	// and scan() must never throw: it runs at server startup, where one typo'd
	// manifest must not stop the site from booting. Every structural conversion
	// is therefore type-checked first, and a mismatch becomes an error entry.
	//
	// The scalar getters above need no such guard — toString()/toNumber()/
	// toBool() coerce and fall back rather than throwing.
	const Wt::Json::Array* array_field(const Wt::Json::Object&   root,
	                                   const char*               name,
	                                   std::vector<std::string>& errors)
	{
		if(!root.contains(name))
		{
			return nullptr; // absent is fine — every array in the manifest is optional
		}
		const Wt::Json::Value& value = root.get(name);
		if(value.type() != Wt::Json::Type::Array)
		{
			errors.push_back(std::string{"media: manifest field '"} + name + "' is not an array");
			return nullptr;
		}
		return &static_cast<const Wt::Json::Array&>(value);
	}

	const Wt::Json::Object* object_element(const Wt::Json::Value&    value,
	                                       const char*               field,
	                                       std::vector<std::string>& errors)
	{
		if(value.type() != Wt::Json::Type::Object)
		{
			errors.push_back(std::string{"media: '"} + field + "' contains an entry that is not an object");
			return nullptr;
		}
		return &static_cast<const Wt::Json::Object&>(value);
	}
} // namespace

namespace media
{
	scan_result scan(media_db& db, const std::filesystem::path& media_dir)
	{
		scan_result result;

		const auto manifest_path = media_dir / manifest_filename;
		// The non-error_code overload of exists() can throw on an OS-level
		// error such as a permission denial on a parent directory.
		std::error_code ec;
		if(!std::filesystem::exists(manifest_path, ec) || ec)
		{
			result.errors.push_back("media: no " + std::string{manifest_filename} + " in " + media_dir.string());
			return result;
		}

		std::string text;
		{
			std::ifstream     in{manifest_path};
			std::stringstream buffer;
			buffer << in.rdbuf();
			text = buffer.str();
		}

		Wt::Json::Object root;
		try
		{
			Wt::Json::parse(text, root);
		}
		catch(const std::exception& e)
		{
			result.errors.push_back("media: " + manifest_path.string() + " is not valid JSON: " + e.what());
			return result;
		}

		if(const Wt::Json::Array* const assets = array_field(root, "assets", result.errors); assets != nullptr)
		{
			for(const Wt::Json::Value& value: *assets)
			{
				const Wt::Json::Object* const entry = object_element(value, "assets", result.errors);
				if(entry == nullptr)
				{
					continue;
				}
				const Wt::Json::Object& obj = *entry;

				asset_entry e;
				e.key      = get_string(obj, "key");
				e.path     = get_string(obj, "file");
				e.alt_text = get_string(obj, "alt");
				e.credit   = get_string(obj, "credit");
				e.width    = get_int(obj, "width");
				e.height   = get_int(obj, "height");

				if(e.key.empty())
				{
					result.errors.push_back("media: asset with no key in " + manifest_path.string());
					continue;
				}
				// Alt text is the accessibility gate. An asset without it never
				// enters the database, so a page can never render it bare.
				if(e.alt_text.empty())
				{
					result.errors.push_back("media: asset '" + e.key + "' has empty alt text");
					continue;
				}
				if(!std::filesystem::exists(media_dir / e.path))
				{
					result.errors.push_back("media: asset '" + e.key + "' file not found: " + e.path);
					continue;
				}

				db.upsert_asset(e);
				++result.assets_upserted;
			}
		}

		if(const Wt::Json::Array* const items = array_field(root, "media_items", result.errors); items != nullptr)
		{
			for(const Wt::Json::Value& value: *items)
			{
				const Wt::Json::Object* const entry = object_element(value, "media_items", result.errors);
				if(entry == nullptr)
				{
					continue;
				}
				const Wt::Json::Object& obj = *entry;

				media_item_entry e;
				e.album     = get_string(obj, "album");
				e.caption   = get_string(obj, "caption");
				e.asset_key = get_string(obj, "asset_key");
				e.year      = get_int(obj, "year");
				e.ordinal   = get_int(obj, "ordinal");

				if(e.asset_key.empty())
				{
					result.errors.push_back("media: media_item with no asset_key");
					continue;
				}

				db.upsert_media_item(e);
				++result.media_items_upserted;
			}
		}

		if(const Wt::Json::Array* const people = array_field(root, "alumni", result.errors); people != nullptr)
		{
			for(const Wt::Json::Value& value: *people)
			{
				const Wt::Json::Object* const entry = object_element(value, "alumni", result.errors);
				if(entry == nullptr)
				{
					continue;
				}
				const Wt::Json::Object& obj = *entry;

				alumni_entry e;
				e.name      = get_string(obj, "name");
				e.team_role = get_string(obj, "team_role");
				e.note      = get_string(obj, "note");
				e.asset_key = get_string(obj, "asset_key");
				e.grad_year = get_int(obj, "grad_year");
				e.published = get_bool(obj, "published");

				if(e.name.empty())
				{
					result.errors.push_back("media: alumni entry with no name");
					continue;
				}

				db.upsert_alumni(e);
				++result.alumni_upserted;
			}
		}

		return result;
	}

	std::vector<std::string> find_unresolved(media_db& db, const std::vector<std::string>& referenced_keys)
	{
		std::vector<std::string> missing;
		for(const auto& key: referenced_keys)
		{
			if(!key.empty() && !db.find_asset(key).has_value())
			{
				missing.push_back(key);
			}
		}
		std::sort(missing.begin(), missing.end());
		missing.erase(std::unique(missing.begin(), missing.end()), missing.end());
		return missing;
	}
} // namespace media
```

- [ ] **Step 9: Add `referenced_asset_keys` to `content_db`**

In `src/content/content_db.hpp`, after `load_events_by_season()`:

```cpp
	// Every non-empty asset key mentioned by tier 1 content, sorted and
	// de-duplicated. Paired with media::find_unresolved to detect fixtures
	// pointing at images the media store does not provide.
	std::vector<std::string> referenced_asset_keys();
```

In `src/content/content_db.cpp`, add `#include <algorithm>` and append:

```cpp
std::vector<std::string> content_db::referenced_asset_keys()
{
	Wt::Dbo::Transaction t{m_dbo};

	std::vector<std::string> keys;
	for(const auto& r: m_dbo.find<section_record>().resultList())
	{
		if(!r->asset_key.empty())
		{
			keys.push_back(r->asset_key);
		}
	}
	for(const auto& r: m_dbo.find<robot_record>().resultList())
	{
		if(!r->hero_asset_key.empty())
		{
			keys.push_back(r->hero_asset_key);
		}
	}
	for(const auto& r: m_dbo.find<sponsor_record>().resultList())
	{
		if(!r->logo_asset_key.empty())
		{
			keys.push_back(r->logo_asset_key);
		}
	}

	std::sort(keys.begin(), keys.end());
	keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
	return keys;
}
```

- [ ] **Step 10: Run the test to verify it passes**

Run: `cmake --build build -j --target test_media_scanner && ./build/tests/test_media_scanner`
Expected: PASS, all seven test cases.

- [ ] **Step 11: Commit**

```bash
git add src/media src/content tests/test_media_scanner.cpp tests/CMakeLists.txt
git commit -m "feat: add media store, manifest scanner, and unresolved-key detection"
```

---

## Task 7: Server-side Markdown rendering

**Files:**
- Create: `src/content/markdown.hpp`, `src/content/markdown.cpp`
- Create: `tests/test_markdown.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: libcmark via `PkgConfig::CMARK` (Task 1).
- Produces: `namespace content` with `std::string markdown_to_html(std::string_view markdown)`. Tasks 11, 15 consume it.

Rendering happens on the server, unlike altinf, which renders Markdown in the browser. Client-side rendering would leave the page empty for crawlers and for anyone without JavaScript, defeating progressive bootstrap.

- [ ] **Step 1: Write the failing test**

`tests/test_markdown.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "content/markdown.hpp"

TEST_CASE("paragraphs and inline emphasis render")
{
	const auto html = content::markdown_to_html("Hello **world**.");
	REQUIRE(html.find("<p>") != std::string::npos);
	REQUIRE(html.find("<strong>world</strong>") != std::string::npos);
}

TEST_CASE("lists and links render")
{
	const auto html = content::markdown_to_html("- one\n- two\n");
	REQUIRE(html.find("<ul>") != std::string::npos);
	REQUIRE(html.find("<li>one</li>") != std::string::npos);

	const auto link = content::markdown_to_html("[FIRST](https://firstinspires.org)");
	REQUIRE(link.find("href=\"https://firstinspires.org\"") != std::string::npos);
}

TEST_CASE("headings render at the requested level")
{
	const auto html = content::markdown_to_html("## About Us");
	REQUIRE(html.find("<h2>About Us</h2>") != std::string::npos);
}

TEST_CASE("raw HTML in Markdown is not passed through")
{
	// Tier 1 copy is trusted, but suppressing raw HTML keeps the rendered
	// output predictable and means the CMS in sub-project 3 can hand editors
	// Markdown without also handing them script injection.
	const auto html = content::markdown_to_html("<script>alert('x')</script>");
	REQUIRE(html.find("<script>") == std::string::npos);
}

TEST_CASE("empty input produces empty output")
{
	REQUIRE(content::markdown_to_html("").empty());
}
```

- [ ] **Step 2: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_markdown — cmark wrapper
add_executable(test_markdown test_markdown.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp)
target_include_directories(test_markdown PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_markdown PRIVATE Catch2::Catch2WithMain PkgConfig::CMARK)
catch_discover_tests(test_markdown)
```

- [ ] **Step 3: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_markdown`
Expected: FAIL — `content/markdown.hpp` does not exist.

- [ ] **Step 4: Write `src/content/markdown.hpp`**

```cpp
#pragma once

#include <string>
#include <string_view>

namespace content
{
	// Render CommonMark to HTML on the server. Raw inline HTML is suppressed
	// (CMARK_OPT_SAFE), so the output is safe to hand to Wt::TextFormat::XHTML.
	std::string markdown_to_html(std::string_view markdown);
} // namespace content
```

- [ ] **Step 5: Write `src/content/markdown.cpp`**

```cpp
#include "markdown.hpp"

#include <cmark.h>

#include <cstdlib>

namespace content
{
	std::string markdown_to_html(std::string_view markdown)
	{
		if(markdown.empty())
		{
			return {};
		}

		// CMARK_OPT_SAFE suppresses raw HTML and dangerous link schemes.
		char* const rendered =
		  cmark_markdown_to_html(markdown.data(), markdown.size(), CMARK_OPT_DEFAULT | CMARK_OPT_SAFE);
		if(rendered == nullptr)
		{
			return {};
		}

		std::string out{rendered};
		std::free(rendered);
		return out;
	}
} // namespace content
```

- [ ] **Step 6: Run the test to verify it passes**

Run: `cmake --build build -j --target test_markdown && ./build/tests/test_markdown`
Expected: PASS, all five test cases.

Note: `markdown_to_html` takes a `string_view` but `cmark` needs contiguous bytes with a known length, which `string_view` provides. Do not add a null-terminator assumption.

- [ ] **Step 7: Commit**

```bash
git add src/content/markdown.hpp src/content/markdown.cpp tests/test_markdown.cpp tests/CMakeLists.txt
git commit -m "feat: render Markdown server-side via cmark"
```

---

## Task 8: Palette, contrast enforcement, and the CSS contrast gate

The brand purple fails WCAG AA for body text. This task encodes the resolution and makes it impossible to regress silently.

**Files:**
- Create: `resources/scss/_contrast.scss` (copied from altinf), `resources/scss/_variables.scss`
- Modify: `resources/scss/northtown.scss`
- Create: `tests/js/test_contrast.mjs`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing.
- Produces: SCSS variables `$brand-purple`, `$brand-ink`, `$purple-tint`, `$purple-pale`, `$ink`, `$surface`, `$white`, `$muted`, `$font-heading`, `$font-body`, `$space-xs` through `$space-xl`, and the derived `$text-*` / `$bg-*` values; plus the `emit-contrast-pairs` mixin. Tasks 10, 11, 16, 17, 20 consume these.

- [ ] **Step 1: Copy the contrast function from altinf**

```bash
cp /home/altainia/code/altinf/resources/scss/_contrast.scss resources/scss/_contrast.scss
```

It exposes `ensure-contrast($text-size, $bold, $text-color, $bg-color)`, returning a `(text, bg)` list guaranteed to meet the WCAG 2.0 ratio for that size and weight by adjusting lightness only.

- [ ] **Step 2: Write the failing test**

`tests/js/test_contrast.mjs`. It reads the compiled CSS, extracts every declared pair, and asserts the ratio — a second, independent gate from the SCSS-time one, because `ensure-contrast` returns a best-effort color when even black or white cannot reach the target, which would otherwise ship silently.

```js
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import assert from 'node:assert/strict';

const here = dirname(fileURLToPath(import.meta.url));
const cssPath = resolve(here, '../../resources/css/northtown.css');

// Every pair the stylesheet is required to declare. Without this list a pair
// that vanished from the CSS would simply not be checked, and the gate would
// report success over a shrinking set — the exact failure this file exists to
// prevent.
const EXPECTED_PAIRS = [
  'body',
  'body-surface',
  'muted',
  'link',
  'link-surface',
  'on-purple',
  'large-purple',
  'footer',
];

// Sass emits an untouched colour as hex, but any colour ensure-contrast had to
// adjust comes out as rgb() with fractional channels. Those adjusted colours are
// precisely the ones that were failing and needed correcting, so a hex-only
// parser is blind exactly where it matters most.
function parseColor(text) {
  const value = text.trim();

  const hex = value.match(/^#([0-9a-fA-F]{6})$/);
  if (hex) {
    return [0, 2, 4].map((i) => parseInt(hex[1].slice(i, i + 2), 16));
  }

  const rgb = value.match(/^rgba?\(\s*([\d.]+)[\s,]+([\d.]+)[\s,]+([\d.]+)/);
  if (rgb) {
    return [Number(rgb[1]), Number(rgb[2]), Number(rgb[3])];
  }

  // Never skip what we cannot read — an unparseable colour is a gate failure.
  throw new Error(`contrast gate cannot parse colour: ${JSON.stringify(value)}`);
}

function luminance(color) {
  const [r, g, b] = parseColor(color)
    .map((c) => c / 255)
    .map((c) => (c <= 0.03928 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4)));
  return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

function ratio(fg, bg) {
  const [hi, lo] = [luminance(fg), luminance(bg)].sort((a, b) => b - a);
  return (hi + 0.05) / (lo + 0.05);
}

const css = readFileSync(cssPath, 'utf8');

// Pairs are emitted as --pair-<name>-fg / --pair-<name>-bg on :root.
const declarations = new Map();
for (const match of css.matchAll(/--pair-([a-z0-9-]+)-(fg|bg):\s*([^;]+);/g)) {
  const [, name, role, color] = match;
  if (!declarations.has(name)) declarations.set(name, {});
  declarations.get(name)[role] = color.trim().toLowerCase();
}

for (const name of EXPECTED_PAIRS) {
  assert.ok(
    declarations.has(name),
    `pair '${name}' is absent from the compiled CSS — either it was removed from ` +
      `emit-contrast-pairs, or it is being emitted in a form this gate cannot see`,
  );
}
assert.equal(
  declarations.size,
  EXPECTED_PAIRS.length,
  `compiled CSS declares ${declarations.size} pairs but EXPECTED_PAIRS lists ` +
    `${EXPECTED_PAIRS.length}; add new pairs to EXPECTED_PAIRS so they are covered`,
);

let checked = 0;
for (const [name, pair] of declarations) {
  assert.ok(pair.fg, `pair '${name}' is missing --pair-${name}-fg`);
  assert.ok(pair.bg, `pair '${name}' is missing --pair-${name}-bg`);

  // Names containing "large" are large text or UI components (3:1);
  // everything else is body text (4.5:1).
  const required = name.includes('large') ? 3 : 4.5;
  const actual = ratio(pair.fg, pair.bg);

  assert.ok(
    actual >= required,
    `pair '${name}': ${pair.fg} on ${pair.bg} is ${actual.toFixed(2)}:1, needs ${required}:1`,
  );
  checked += 1;
}

// Guard the specific finding that motivated this gate: white on the brand
// purple is 3.54:1 and must never be used for body text.
assert.ok(
  ratio('#ffffff', '#957acc') < 4.5,
  'brand purple assumption changed — re-derive the palette in docs/style-guide.md',
);
assert.ok(ratio('#161616', '#957acc') >= 4.5, 'ink on brand purple must pass AA');
assert.ok(ratio('#8565c4', '#ffffff') >= 4.5, 'brand-ink on white must pass AA');

console.log(`contrast gate: ${checked} pairs checked, all pass`);
```

- [ ] **Step 3: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# contrast_css — verifies the compiled stylesheet's declared pairs meet WCAG AA.
# Independent of the SCSS-time check: ensure-contrast() returns a best-effort
# color when even black or white cannot reach the target, and this catches that.
find_program(NODE_EXECUTABLE node)
if(NODE_EXECUTABLE)
  add_test(
    NAME    contrast_css
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_contrast.mjs
  )
else()
  message(STATUS "Node.js not found — skipping the CSS contrast gate")
endif()
```

- [ ] **Step 4: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j && node tests/js/test_contrast.mjs`
Expected: FAIL — `no --pair-* custom properties found in compiled CSS`.

- [ ] **Step 5: Write `resources/scss/_variables.scss`**

```scss
@use 'sass:list';
@use 'contrast';

// ── Palette ───────────────────────────────────────────────────────────────
// Measured against the live site. Ratios are stated because the brand color
// does not pass AA for body text and the substitutions below depend on it.
//
//   #957acc on #ffffff  3.54:1  fails AA body, passes AA large / UI
//   #ffffff on #957acc  3.54:1  fails AA body  -> never white text on purple
//   #161616 on #957acc  5.11:1  passes         -> this is what we use
//   #8565c4 on #ffffff  4.51:1  passes         -> body-size purple text on white
//   #8565c4 on #f7f7f7  4.21:1  FAILS          -> ensure-contrast darkens it further
//                                                 for $pair-link-surface; that is the
//                                                 function earning its keep, not a bug
//   #ac98d8 on #ffffff  2.55:1  fails at every size -> decorative only
//   #161616 on #ffffff 18.10:1  passes

$brand-purple: #957acc; // surfaces, fills, borders, large display type
$brand-ink:    #8565c4; // body-size purple text on light backgrounds
$purple-tint:  #ac98d8; // NON-TEXT decorative use only
$purple-pale:  #ded7f0;
$ink:          #161616; // body text, and all text on purple surfaces
$surface:      #f7f7f7;
$white:        #ffffff;
$muted:        #5e5e5e; // secondary text

// ── Type ──────────────────────────────────────────────────────────────────
$font-heading: 'Titillium Web', system-ui, sans-serif;
$font-body:    'Open Sans', system-ui, sans-serif;

$size-body:  16px;
$size-large: 24px; // WCAG large-text threshold at regular weight

// ── Spacing ───────────────────────────────────────────────────────────────
$space-xs: 0.25rem;
$space-sm: 0.5rem;
$space-md: 1rem;
$space-lg: 2rem;
$space-xl: 4rem;

// ── Derived contrast-safe pairs ───────────────────────────────────────────
// Each pair is pushed through ensure-contrast at compile time, so a palette
// edit that breaks AA changes the emitted color rather than shipping a
// failing one. The pairs are also emitted as custom properties, which
// tests/js/test_contrast.mjs re-verifies against the compiled output.

$pair-body:         contrast.ensure-contrast($size-body, false, $ink, $white);
$pair-body-surface: contrast.ensure-contrast($size-body, false, $ink, $surface);
$pair-muted:        contrast.ensure-contrast($size-body, false, $muted, $white);
$pair-link:         contrast.ensure-contrast($size-body, false, $brand-ink, $white);
$pair-link-surface: contrast.ensure-contrast($size-body, false, $brand-ink, $surface);
$pair-on-purple:    contrast.ensure-contrast($size-body, false, $ink, $brand-purple);
$pair-large-purple: contrast.ensure-contrast($size-large, false, $brand-purple, $white);
$pair-footer:       contrast.ensure-contrast($size-body, false, $purple-pale, $ink);

$text-body:         list.nth($pair-body, 1);
$bg-body:           list.nth($pair-body, 2);
$text-body-surface: list.nth($pair-body-surface, 1);
$text-muted:        list.nth($pair-muted, 1);
$text-link:         list.nth($pair-link, 1);
$text-link-surface: list.nth($pair-link-surface, 1);
$text-on-purple:    list.nth($pair-on-purple, 1);
$bg-on-purple:      list.nth($pair-on-purple, 2);
$text-footer:       list.nth($pair-footer, 1);

// Machine-readable record of every declared pair. The naming convention is
// load-bearing: tests/js/test_contrast.mjs requires 3:1 for names containing
// "large" and 4.5:1 for all others.
@mixin emit-contrast-pairs {
  --pair-body-fg:         #{list.nth($pair-body, 1)};
  --pair-body-bg:         #{list.nth($pair-body, 2)};
  --pair-body-surface-fg: #{list.nth($pair-body-surface, 1)};
  --pair-body-surface-bg: #{list.nth($pair-body-surface, 2)};
  --pair-muted-fg:        #{list.nth($pair-muted, 1)};
  --pair-muted-bg:        #{list.nth($pair-muted, 2)};
  --pair-link-fg:         #{list.nth($pair-link, 1)};
  --pair-link-bg:         #{list.nth($pair-link, 2)};
  --pair-link-surface-fg: #{list.nth($pair-link-surface, 1)};
  --pair-link-surface-bg: #{list.nth($pair-link-surface, 2)};
  --pair-on-purple-fg:    #{list.nth($pair-on-purple, 1)};
  --pair-on-purple-bg:    #{list.nth($pair-on-purple, 2)};
  --pair-large-purple-fg: #{list.nth($pair-large-purple, 1)};
  --pair-large-purple-bg: #{list.nth($pair-large-purple, 2)};
  --pair-footer-fg:       #{list.nth($pair-footer, 1)};
  --pair-footer-bg:       #{list.nth($pair-footer, 2)};
}
```

- [ ] **Step 6: Update `resources/scss/northtown.scss`**

```scss
@use 'variables' as v;

:root {
  @include v.emit-contrast-pairs;
}

body {
  margin: 0;
  font-family: v.$font-body;
  font-size: v.$size-body;
  color: v.$text-body;
  background: v.$bg-body;
}
```

- [ ] **Step 7: Run the test to verify it passes**

Run: `cmake --build build -j && node tests/js/test_contrast.mjs`
Expected: `contrast gate: 8 pairs checked, all pass`.

- [ ] **Step 8: Verify the gate catches a real regression**

Bypass `ensure-contrast` by adding `--pair-link-fg: #{$purple-tint};` as the last line inside the `emit-contrast-pairs` mixin, rebuild, and run the gate.

Expected: FAIL with `pair 'link': #ac98d8 on #ffffff is 2.55:1, needs 4.5:1`.

Remove that line and re-run; the gate passes again. This proves the check is live rather than vacuous. Do not skip it.

- [ ] **Step 9: Commit**

```bash
git add resources/scss tests/js/test_contrast.mjs tests/CMakeLists.txt
git commit -m "feat: add palette with compile-time and post-build contrast enforcement"
```

---

## Task 9: Style guide document

**Files:**
- Create: `docs/style-guide.md`

**Interfaces:**
- Consumes: `resources/scss/_variables.scss` (Task 8).
- Produces: the documentation deliverable named in the spec. No code depends on it.

- [ ] **Step 1: Capture reference screenshots of the live site**

```bash
mkdir -p /tmp/ntr-shots
npx playwright screenshot --viewport-size=1280,900 --full-page \
  https://northtownrobotics.com/ /tmp/ntr-shots/home.png
npx playwright screenshot --viewport-size=390,844 --full-page \
  https://northtownrobotics.com/ /tmp/ntr-shots/home-mobile.png
npx playwright screenshot --viewport-size=1280,900 --full-page \
  https://northtownrobotics.com/sponsors /tmp/ntr-shots/sponsors.png
```

Reference material only. They stay in `/tmp` — screenshots of the live site may contain student photographs and must never enter the repository.

- [ ] **Step 2: Write `docs/style-guide.md`**

The document must contain, at minimum:

1. **Palette table** — every color with its hex value, role, and measured contrast ratio against white, `$surface`, and `$ink`. The ratios are already measured in the spec; copy them.
2. **The purple rule, stated plainly:** `#957acc` is a surface color. Body-size purple text is `#8565c4`. Text on a purple surface is `#161616`, never white. `#ac98d8` is never used for text at any size.

   State the surface caveat explicitly, because it is counterintuitive and was missed once
   already: `#8565c4` clears AA on **white** at 4.51:1, but on `$surface` (`#f7f7f7`) it is
   only **4.21:1 and fails**. `ensure-contrast()` darkens it automatically for
   `$pair-link-surface`, which is why the compiled CSS emits that one pair as `rgb()` with
   fractional channels rather than hex. Anyone hand-picking a purple for text on the
   off-white surface must not reach for `#8565c4`.

3. **What the gates do and do not guarantee.** Be precise, because overstating this is how
   the guarantee erodes. The two contrast gates prove that *every colour routed through
   `emit-contrast-pairs` meets its WCAG ratio*. They do **not** prove the stylesheet is
   compliant: a raw hex written directly into a component rule is invisible to them, as is
   a compliant pair applied to the wrong text size in markup. Closing those two gaps is
   axe-core's job in the end-to-end suite. Say so here, so nobody reads a green gate as a
   broader promise than it makes.
4. **Type scale** — Titillium Web for headings, Open Sans for body, with the rem sizes `_base.scss` uses, and the note that 24px is the WCAG large-text threshold at regular weight.
5. **Spacing scale** — the `$space-*` variables and when each applies.
6. **Component patterns** — nav, buttons, cards, hero, gallery, form fields. For each: which pair variable it uses and what its focus state looks like.
7. **Accessibility rules** — the full list from the spec: landmarks, one `h1`, ordered headings, skip link, 3:1 focus indicators, `prefers-reduced-motion`, keyboard-operable mobile nav, alt text via the schema.
8. **How enforcement works** — `ensure-contrast()` at SCSS compile time, `tests/js/test_contrast.mjs` over the compiled CSS, axe-core in the e2e suite. State explicitly that a new text/background pair must be added to `emit-contrast-pairs` or it is not covered by the gate.

- [ ] **Step 3: Verify every ratio quoted in the guide**

Run the numbers rather than trusting the prose:

```bash
node -e "
const lum=h=>{h=h.replace('#','');const c=[0,2,4].map(i=>parseInt(h.slice(i,i+2),16)/255).map(x=>x<=0.03928?x/12.92:Math.pow((x+0.055)/1.055,2.4));return 0.2126*c[0]+0.7152*c[1]+0.0722*c[2]};
const cr=(a,b)=>{const[h,l]=[lum(a),lum(b)].sort((x,y)=>y-x);return((h+0.05)/(l+0.05)).toFixed(2)};
for(const [a,b] of [['#957acc','#ffffff'],['#ffffff','#957acc'],['#161616','#957acc'],['#8565c4','#ffffff'],['#ac98d8','#ffffff'],['#161616','#ffffff'],['#ded7f0','#161616']])
  console.log(a,'on',b,cr(a,b)+':1');
"
```

Expected: `3.54`, `3.54`, `5.11`, `4.51`, `2.55`, `18.10`, `13.00`. Correct the guide if any number disagrees.

- [ ] **Step 4: Commit**

```bash
git add docs/style-guide.md
git commit -m "docs: add style guide with measured contrast ratios"
```

---

## Task 10: Site shell — landmarks, navigation, skip link

**Files:**
- Create: `src/widgets/nav_model.hpp`, `src/widgets/site_shell.hpp`, `src/widgets/site_shell.cpp`
- Create: `resources/fonts/*.woff2` (committed), `resources/scss/_fonts.scss`
- Create: `resources/scss/_base.scss`, `resources/scss/_layout.scss`
- Create: `resources/js/nav.js`
- Modify: `resources/scss/northtown.scss`
- Create: `tests/test_nav_model.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `page_entry` (Task 4), SCSS variables (Task 8).
- Produces:
  - `struct nav_item { std::string slug; std::string label; }`
  - `namespace nav` with `std::vector<nav_item> build(const std::vector<page_entry>& pages)`
  - `class site_shell : public Wt::WContainerWidget` with `site_shell(std::vector<nav_item> items)`, `Wt::WContainerWidget* content()`, `void set_active(const std::string& slug)`
  - Task 13 constructs `site_shell` and fills `content()`.

- [ ] **Step 1: Write the failing test**

`tests/test_nav_model.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "widgets/nav_model.hpp"

namespace
{
	page_entry make_page(const std::string& slug, const std::string& label, int order, bool published)
	{
		page_entry p;
		p.slug      = slug;
		p.title     = label;
		p.nav_label = label;
		p.nav_order = order;
		p.published = published;
		return p;
	}
} // namespace

TEST_CASE("nav includes only published pages, in nav_order")
{
	const std::vector<page_entry> pages{
	  make_page("sponsors", "Sponsors", 3, true),
	  make_page("home", "Home", 1, true),
	  make_page("alumni", "Alumni", 2, false),
	};

	const auto items = nav::build(pages);
	REQUIRE(items.size() == 2);
	REQUIRE(items[0].slug == "home");
	REQUIRE(items[0].label == "Home");
	REQUIRE(items[1].slug == "sponsors");
}

TEST_CASE("a published page with no nav_label stays out of the nav")
{
	// Lets a page be reachable by URL without appearing in navigation —
	// needed for robot detail pages, which are linked from their index.
	std::vector<page_entry> pages{make_page("home", "Home", 1, true)};
	pages.push_back(make_page("robbie-2014", "", 2, true));

	const auto items = nav::build(pages);
	REQUIRE(items.size() == 1);
	REQUIRE(items[0].slug == "home");
}

TEST_CASE("nav is empty when nothing is published")
{
	const std::vector<page_entry> pages{make_page("home", "Home", 1, false)};
	REQUIRE(nav::build(pages).empty());
}
```

- [ ] **Step 2: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_nav_model — header-only nav derivation
add_executable(test_nav_model test_nav_model.cpp)
target_include_directories(test_nav_model PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_nav_model PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_nav_model)
```

- [ ] **Step 3: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_nav_model`
Expected: FAIL — `widgets/nav_model.hpp` does not exist.

- [ ] **Step 4: Write `src/widgets/nav_model.hpp`**

```cpp
#pragma once

#include <string>
#include <vector>

#include "content/page.hpp"

struct nav_item
{
	std::string slug;
	std::string label;
};

namespace nav
{
	// Navigation is derived from the page table rather than hard-coded, so it
	// cannot drift out of sync with the pages that exist. A published page with
	// an empty nav_label is reachable by URL but absent from the menu.
	inline std::vector<nav_item> build(const std::vector<page_entry>& pages)
	{
		std::vector<page_entry> visible;
		for(const auto& p: pages)
		{
			if(p.published && !p.nav_label.empty())
			{
				visible.push_back(p);
			}
		}
		std::sort(visible.begin(),
		          visible.end(),
		          [](const page_entry& a, const page_entry& b) { return a.nav_order < b.nav_order; });

		std::vector<nav_item> out;
		out.reserve(visible.size());
		for(const auto& p: visible)
		{
			out.push_back(nav_item{p.slug, p.nav_label});
		}
		return out;
	}
} // namespace nav
```

Add `#include <algorithm>` at the top alongside the existing includes.

- [ ] **Step 5: Run the test to verify it passes**

Run: `cmake --build build -j --target test_nav_model && ./build/tests/test_nav_model`
Expected: PASS, all three test cases.

- [ ] **Step 6: Write `src/widgets/site_shell.hpp`**

```cpp
#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>

#include <string>
#include <vector>

#include "nav_model.hpp"

// The page chrome: skip link, header, navigation, <main>, footer.
// Every page renders inside content().
class site_shell: public Wt::WContainerWidget
{
public:
	explicit site_shell(std::vector<nav_item> items);

	// The <main> landmark. Page controllers add their sections here.
	Wt::WContainerWidget* content() { return m_main; }

	// Marks one nav link as the current page (aria-current="page").
	void set_active(const std::string& slug);

private:
	std::vector<nav_item>              m_items;
	Wt::WContainerWidget*              m_main{nullptr};
	std::vector<Wt::WAnchor*>          m_links;
};
```

- [ ] **Step 7: Write `src/widgets/site_shell.cpp`**

```cpp
#include "site_shell.hpp"

#include <Wt/WApplication.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

namespace
{
	Wt::WContainerWidget* add_landmark(Wt::WContainerWidget* parent, const std::string& tag, const std::string& css)
	{
		auto* const el = parent->addNew<Wt::WContainerWidget>();
		el->setHtmlTagName(tag);
		el->setStyleClass(css);
		return el;
	}
} // namespace

site_shell::site_shell(std::vector<nav_item> items)
    : m_items{std::move(items)}
{
	setStyleClass("site");

	// The skip link must be the first focusable element on the page.
	//
	// A plain URL link, NOT LinkType::InternalPath. "#main-content" is a
	// same-page fragment, not one of Wt's internal routes; routing it through
	// appendInternalPath() makes the emitted href depend on whether pretty or
	// ugly internal paths are active, and in the pretty case it strips the
	// leading '#' and emits "/main-content" — a route, not an anchor. The site
	// must work without JavaScript, so the served href has to be correct on its
	// own rather than relying on nav.js to intercept the click.
	auto* const skip = addNew<Wt::WAnchor>(Wt::WLink{"#main-content"}, "Skip to content");
	skip->setStyleClass("skip-link");

	auto* const header = add_landmark(this, "header", "site-header");

	auto* const brand = header->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, "/"}, "Northtown Robotics");
	brand->setStyleClass("site-brand");

	// The toggle is inert without JavaScript; resources/js/nav.js marks the nav
	// collapsible on load, so the menu is visible by default when JS is absent.
	auto* const toggle = header->addNew<Wt::WPushButton>("Menu");
	toggle->setStyleClass("nav-toggle");
	toggle->setAttributeValue("aria-expanded", "false");
	toggle->setAttributeValue("aria-controls", "site-nav");
	toggle->setAttributeValue("hidden", "hidden");

	auto* const navigation = add_landmark(header, "nav", "site-nav");
	navigation->setId("site-nav");
	navigation->setAttributeValue("aria-label", "Main");

	auto* const list = navigation->addNew<Wt::WContainerWidget>();
	list->setHtmlTagName("ul");

	for(const auto& item: m_items)
	{
		auto* const li = list->addNew<Wt::WContainerWidget>();
		li->setHtmlTagName("li");

		const std::string path = item.slug == "home" ? "/" : "/" + item.slug;
		auto* const link = li->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, path}, item.label);
		link->setAttributeValue("data-slug", item.slug);
		m_links.push_back(link);
	}

	m_main = add_landmark(this, "main", "site-main");
	m_main->setId("main-content");
	// Focusable by script so the skip link moves focus, but not in tab order.
	m_main->setAttributeValue("tabindex", "-1");

	auto* const footer = add_landmark(this, "footer", "site-footer");
	footer->addNew<Wt::WText>("Northtown Robotics &mdash; Team 5098 STING-R, North Kansas City High School");

	Wt::WApplication::instance()->require("/js/nav.js?v=" BUILD_VERSION);
}

void site_shell::set_active(const std::string& slug)
{
	for(auto* const link: m_links)
	{
		if(link->attributeValue("data-slug") == slug)
		{
			link->setAttributeValue("aria-current", "page");
			link->addStyleClass("is-active");
		}
		else
		{
			// "false", not "": Wt's setAttributeValue writes the attribute
			// verbatim rather than removing it on an empty value, and
			// aria-current="" is not a member of that attribute's enumerated
			// value space. axe-core's aria-valid-attr-value rule flags it.
			link->setAttributeValue("aria-current", "false");
			link->removeStyleClass("is-active");
		}
	}
}
```

- [ ] **Step 8: Write `resources/js/nav.js`**

```js
// Progressive enhancement for the mobile navigation.
//
// The nav ships visible and the toggle ships hidden, so the menu works with
// JavaScript disabled. This script reveals the toggle and marks the nav
// collapsible, which is what activates the CSS that hides it on small screens.
(function () {
  function init() {
    var toggle = document.querySelector('.nav-toggle');
    var nav = document.getElementById('site-nav');
    if (!toggle || !nav) return;

    nav.setAttribute('data-collapsible', 'true');
    toggle.removeAttribute('hidden');

    toggle.addEventListener('click', function () {
      var open = toggle.getAttribute('aria-expanded') === 'true';
      toggle.setAttribute('aria-expanded', open ? 'false' : 'true');
      nav.setAttribute('data-open', open ? 'false' : 'true');
    });

    // Escape closes the menu and returns focus to the toggle.
    nav.addEventListener('keydown', function (event) {
      if (event.key !== 'Escape') return;
      toggle.setAttribute('aria-expanded', 'false');
      nav.setAttribute('data-open', 'false');
      toggle.focus();
    });
  }

  // Move focus to <main> when the skip link is used, so screen readers and
  // keyboard users land in the content rather than merely scrolling to it.
  function wireSkipLink() {
    var skip = document.querySelector('.skip-link');
    var main = document.getElementById('main-content');
    if (!skip || !main) return;
    skip.addEventListener('click', function (event) {
      event.preventDefault();
      main.focus();
      main.scrollIntoView();
    });
  }

  function start() {
    init();
    wireSkipLink();
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', start);
  } else {
    start();
  }
})();
```

- [ ] **Step 9: Self-host the fonts**

`_variables.scss` names Titillium Web and Open Sans, but nothing has declared them yet — without this step both silently fall back to `system-ui` and the site looks nothing like the style guide.

Fonts are self-hosted rather than loaded from Google's CDN: no third-party request from a school site, works offline, and it survives leaving GoDaddy. Unlike media, they are committed — they are a fixed dependency of the type scale, not swappable content, and carry no privacy dimension.

```bash
mkdir -p resources/fonts

# Both families are SIL Open Font License 1.1, which permits redistribution.
# Fetch the WOFF2 files from the Google Fonts static repository.
BASE=https://raw.githubusercontent.com/google/fonts/main
curl -fsSL "$BASE/ofl/titilliumweb/TitilliumWeb-Regular.ttf" -o /tmp/tw-regular.ttf
curl -fsSL "$BASE/ofl/titilliumweb/TitilliumWeb-Bold.ttf"    -o /tmp/tw-bold.ttf
curl -fsSL "$BASE/ofl/opensans/OpenSans%5Bwdth,wght%5D.ttf"  -o /tmp/os-variable.ttf

# Convert to WOFF2. Install the tool if it is not present:
#   sudo apt-get install -y woff2
woff2_compress /tmp/tw-regular.ttf && mv /tmp/tw-regular.woff2 resources/fonts/titillium-web-400.woff2
woff2_compress /tmp/tw-bold.ttf    && mv /tmp/tw-bold.woff2    resources/fonts/titillium-web-700.woff2
woff2_compress /tmp/os-variable.ttf && mv /tmp/os-variable.woff2 resources/fonts/open-sans-variable.woff2

ls -la resources/fonts/
```

Also copy the licences, which the OFL requires be distributed with the fonts:

```bash
curl -fsSL "$BASE/ofl/titilliumweb/OFL.txt" -o resources/fonts/titillium-web-OFL.txt
curl -fsSL "$BASE/ofl/opensans/OFL.txt"     -o resources/fonts/open-sans-OFL.txt
```

- [ ] **Step 10: Write `resources/scss/_fonts.scss`**

```scss
// Self-hosted so the site makes no third-party requests and works offline.
// font-display: swap renders text immediately in the fallback face rather
// than leaving it invisible while the font loads.

@font-face {
  font-family: 'Titillium Web';
  src: url('/fonts/titillium-web-400.woff2') format('woff2');
  font-weight: 400;
  font-style: normal;
  font-display: swap;
}

@font-face {
  font-family: 'Titillium Web';
  src: url('/fonts/titillium-web-700.woff2') format('woff2');
  font-weight: 700;
  font-style: normal;
  font-display: swap;
}

@font-face {
  font-family: 'Open Sans';
  src: url('/fonts/open-sans-variable.woff2') format('woff2-variations');
  font-weight: 300 800;
  font-style: normal;
  font-display: swap;
}
```

- [ ] **Step 11: Write `resources/scss/_base.scss`**

```scss
@use 'variables' as v;

*,
*::before,
*::after {
  box-sizing: border-box;
}

html {
  -webkit-text-size-adjust: 100%;
}

body {
  margin: 0;
  font-family: v.$font-body;
  font-size: v.$size-body;
  line-height: 1.6;
  color: v.$text-body;
  background: v.$bg-body;
}

h1,
h2,
h3,
h4 {
  font-family: v.$font-heading;
  line-height: 1.2;
  margin: 0 0 v.$space-md;
}

h1 { font-size: 2.5rem; }
h2 { font-size: 1.875rem; }
h3 { font-size: 1.375rem; }
h4 { font-size: 1.125rem; }

p { margin: 0 0 v.$space-md; }

a {
  color: v.$text-link;
  text-decoration: underline;
}

img {
  max-width: 100%;
  height: auto;
}

// Focus indicators must reach 3:1 against adjacent colors. The outline is
// never removed — only restyled.
:focus-visible {
  outline: 3px solid v.$ink;
  outline-offset: 2px;
}

.skip-link {
  position: absolute;
  left: -9999px;
  top: 0;
  padding: v.$space-sm v.$space-md;
  background: v.$white;
  color: v.$text-link;
  z-index: 100;
}

.skip-link:focus {
  left: 0;
}

.visually-hidden {
  position: absolute;
  width: 1px;
  height: 1px;
  margin: -1px;
  padding: 0;
  overflow: hidden;
  clip: rect(0 0 0 0);
  white-space: nowrap;
  border: 0;
}

@media (prefers-reduced-motion: reduce) {
  *,
  *::before,
  *::after {
    animation-duration: 0.01ms !important;
    animation-iteration-count: 1 !important;
    transition-duration: 0.01ms !important;
    scroll-behavior: auto !important;
  }
}
```

- [ ] **Step 12: Write `resources/scss/_layout.scss`**

```scss
@use 'variables' as v;

.site {
  display: flex;
  flex-direction: column;
  min-height: 100vh;
}

.site-header {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: v.$space-md;
  padding: v.$space-md v.$space-lg;
  background: v.$brand-purple;
  color: v.$text-on-purple;
}

// Text on the brand purple is ink, never white: white is 3.54:1 and fails AA.
.site-brand {
  font-family: v.$font-heading;
  font-size: v.$size-large;
  font-weight: 700;
  color: v.$text-on-purple;
  text-decoration: none;
}

.site-nav ul {
  display: flex;
  flex-wrap: wrap;
  gap: v.$space-md;
  margin: 0;
  padding: 0;
  list-style: none;
}

.site-nav a {
  color: v.$text-on-purple;
  text-decoration: none;
  padding: v.$space-xs 0;
  border-bottom: 2px solid transparent;
}

.site-nav a:hover,
.site-nav a.is-active {
  border-bottom-color: v.$text-on-purple;
}

.site-nav :focus-visible {
  outline-color: v.$text-on-purple;
}

.nav-toggle {
  display: none;
  font: inherit;
  padding: v.$space-xs v.$space-sm;
  background: v.$white;
  color: v.$text-link;
  border: 2px solid v.$ink;
  border-radius: 4px;
  cursor: pointer;
}

.site-main {
  flex: 1;
}

// Focusing <main> via the skip link must not draw a distracting ring around
// the whole page.
.site-main:focus {
  outline: none;
}

.site-footer {
  padding: v.$space-lg;
  background: v.$ink;
  color: v.$text-footer;
}

// The nav is only collapsible once JavaScript marks it so; without JS the
// menu stays visible and the toggle stays hidden.
@media (max-width: 48rem) {
  // :not([hidden]) is load-bearing. An author rule setting display beats the UA
  // stylesheet's implicit display:none for [hidden] regardless of specificity,
  // so without this guard the toggle becomes visible and focusable on a narrow
  // viewport even when JavaScript never ran to activate it — a dead control
  // that does nothing when pressed.
  .nav-toggle:not([hidden]) {
    display: block;
    margin-left: auto;
  }

  .site-nav[data-collapsible='true'] {
    display: none;
    width: 100%;
  }

  .site-nav[data-collapsible='true'][data-open='true'] {
    display: block;
  }

  .site-nav ul {
    flex-direction: column;
  }
}
```

- [ ] **Step 13: Update `resources/scss/northtown.scss`**

```scss
@use 'variables' as v;
@use 'fonts';
@use 'base';
@use 'layout';

:root {
  @include v.emit-contrast-pairs;
}
```

- [ ] **Step 14: Verify the stylesheet compiles, the fonts serve, and the contrast gate passes**

The `--docroot` argument already maps `/fonts`, so the files are reachable once they exist.

```bash
cmake --build build -j
node tests/js/test_contrast.mjs
grep -c '@font-face' resources/css/northtown.css

./build/northtown --approot /tmp/ntr-dev --docroot "build/resources;/css,/js,/fonts" \
  --http-address 127.0.0.1 --http-port 9110 --config wt_config.template.xml &
sleep 2
curl -s -o /dev/null -w "%{http_code} %{content_type}\n" \
  http://127.0.0.1:9110/fonts/titillium-web-400.woff2
kill %1
```

Expected: `contrast gate: 8 pairs checked, all pass`, then `3` (three `@font-face` blocks), then `200` for the font file. A 404 here means the font never loads and the whole type scale falls back to `system-ui`.

- [ ] **Step 15: Commit**

```bash
git add src/widgets resources tests/test_nav_model.cpp tests/CMakeLists.txt
git commit -m "feat: add site shell with landmarks, derived nav, self-hosted fonts, and skip link"
```

---

## Task 11: Section renderers

**Files:**
- Create: `src/widgets/asset_image.hpp`, `src/widgets/asset_image.cpp`
- Create: `src/widgets/section_renderers.hpp`, `src/widgets/section_renderers.cpp`
- Create: `resources/scss/_sections.scss`
- Modify: `resources/scss/northtown.scss`
- Create: `tests/test_asset_image.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `section_entry` (Task 4), `media_db` (Task 6), `content::markdown_to_html` (Task 7), SCSS variables (Task 8).
- Produces:
  - `struct resolved_image { bool resolved; std::string src; std::string alt; int width; int height; }`
  - `resolved_image resolve_image(media_db& media, const std::string& asset_key)`
  - `std::unique_ptr<Wt::WWidget> render_section(const section_entry&, media_db&)` — the factory Task 13 calls.
  - Tasks 15, 16, 17, 20 register additional types through the same factory.

- [ ] **Step 1: Write the failing test**

`tests/test_asset_image.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WImage.h>

#include <filesystem>
#include <fstream>

#include "media/media_scanner.hpp"
#include "widgets/asset_image.hpp"

namespace
{
	std::filesystem::path make_media_dir()
	{
		const auto dir = std::filesystem::temp_directory_path() / "ntr-asset-image";
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir / "img");

		std::ofstream{dir / "img" / "logo.png"} << "fake-png";
		std::ofstream{dir / "manifest.json"} << R"({
		  "assets": [{"key":"logo.site","file":"img/logo.png","alt":"Northtown Robotics logo","width":400,"height":120}]
		})";
		return dir;
	}
} // namespace

TEST_CASE("a known asset key resolves to a media URL with its alt text")
{
	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	const auto image = resolve_image(db, "logo.site");
	REQUIRE(image.resolved);
	REQUIRE(image.src == "/media/img/logo.png");
	REQUIRE(image.alt == "Northtown Robotics logo");
	REQUIRE(image.width == 400);
	REQUIRE(image.height == 120);
}

TEST_CASE("an unknown asset key resolves to a placeholder, never a throw")
{
	// One missing image must not take down a page.
	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	const auto image = resolve_image(db, "logo.frc");
	REQUIRE_FALSE(image.resolved);
	REQUIRE(image.src.empty());
	// The placeholder still carries text, so the gap is announced rather than
	// silently invisible to a screen reader.
	REQUIRE_FALSE(image.alt.empty());
}

TEST_CASE("an empty asset key resolves to an unresolved image")
{
	media_db db{":memory:"};
	const auto image = resolve_image(db, "");
	REQUIRE_FALSE(image.resolved);
}

// The tests above cover resolve_image, which is pure data. The two below cover
// make_asset_image, which builds the actual widget — and that is where the
// accessibility contract lives. Without these, the placeholder could stop
// announcing itself and nothing would notice.
//
// Wt widgets cannot be constructed outside an application context; doing so
// segfaults. Wt::Test::WTestEnvironment provides that context, which is what
// makes widget-level unit testing possible here at all.

TEST_CASE("a resolved key produces an <img> carrying the manifest's alt text")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	const auto  widget = make_asset_image(db, "logo.site");
	auto* const img    = dynamic_cast<Wt::WImage*>(widget.get());

	REQUIRE(img != nullptr);
	REQUIRE(img->alternateText().toUTF8() == "Northtown Robotics logo");
	// Explicit dimensions reserve layout space and prevent content shift.
	REQUIRE(img->attributeValue("width") == "400");
	REQUIRE(img->attributeValue("height") == "120");
	REQUIRE(img->attributeValue("loading") == "lazy");
}

TEST_CASE("an unresolved key produces a placeholder that announces itself")
{
	// A missing image must never be a silently invisible gap: a sighted user
	// sees a dashed box, and a screen reader user hears that an image is
	// missing rather than encountering nothing at all.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	const auto  widget = make_asset_image(db, "logo.absent");
	auto* const box    = dynamic_cast<Wt::WContainerWidget*>(widget.get());

	REQUIRE(box != nullptr);
	// Not a bare <img> with a broken src.
	REQUIRE(dynamic_cast<Wt::WImage*>(widget.get()) == nullptr);

	REQUIRE(box->attributeValue("role") == "img");
	REQUIRE_FALSE(box->attributeValue("aria-label").empty());
	// And the same text is present as a child for assistive technology.
	REQUIRE(box->count() == 1);
}
```

- [ ] **Step 2: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_asset_image — asset key resolution and placeholder behavior
add_executable(test_asset_image test_asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_asset_image PRIVATE ${CMAKE_SOURCE_DIR}/src)
# Wt::Test supplies WTestEnvironment, without which a widget cannot be
# constructed outside a running application and the process segfaults.
target_link_libraries(test_asset_image PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_asset_image)
```

- [ ] **Step 3: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_asset_image`
Expected: FAIL — `widgets/asset_image.hpp` does not exist.

- [ ] **Step 4: Write `src/widgets/asset_image.hpp`**

```cpp
#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "media/media_db.hpp"

struct resolved_image
{
	bool        resolved{false};
	std::string src;
	std::string alt;
	int         width{0};
	int         height{0};
};

// Look up an asset key in the media store. Assets live outside the build, so a
// key can legitimately be unresolved at runtime; that is reported rather than
// thrown, and the caller renders a placeholder.
resolved_image resolve_image(media_db& media, const std::string& asset_key);

// An <img> when the key resolves, otherwise an accessible placeholder that
// announces the missing image instead of rendering a broken one.
std::unique_ptr<Wt::WWidget> make_asset_image(media_db& media, const std::string& asset_key);
```

- [ ] **Step 5: Write `src/widgets/asset_image.cpp`**

```cpp
#include "asset_image.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WImage.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <iostream>

resolved_image resolve_image(media_db& media, const std::string& asset_key)
{
	resolved_image out;
	if(asset_key.empty())
	{
		out.alt = "Image not available";
		return out;
	}

	const auto asset = media.find_asset(asset_key);
	if(!asset.has_value())
	{
		out.alt = "Image not available";
		return out;
	}

	out.resolved = true;
	out.src      = std::string{paths::media_prefix} + asset->path;
	out.alt      = asset->alt_text;
	out.width    = asset->width;
	out.height   = asset->height;
	return out;
}

std::unique_ptr<Wt::WWidget> make_asset_image(media_db& media, const std::string& asset_key)
{
	const auto image = resolve_image(media, asset_key);

	if(!image.resolved)
	{
		std::cerr << "media: unresolved asset key '" << asset_key << "'\n";

		auto placeholder = std::make_unique<Wt::WContainerWidget>();
		placeholder->setStyleClass("asset-placeholder");
		placeholder->setAttributeValue("role", "img");
		placeholder->setAttributeValue("aria-label", image.alt);
		placeholder->addNew<Wt::WText>(image.alt)->setStyleClass("visually-hidden");
		return placeholder;
	}

	auto img = std::make_unique<Wt::WImage>(Wt::WLink{image.src}, image.alt);
	if(image.width > 0 && image.height > 0)
	{
		// Explicit dimensions reserve layout space and prevent content shift.
		img->setAttributeValue("width", std::to_string(image.width));
		img->setAttributeValue("height", std::to_string(image.height));
	}
	img->setAttributeValue("loading", "lazy");
	return img;
}
```

- [ ] **Step 6: Run the test to verify it passes**

Run: `cmake --build build -j --target test_asset_image && ./build/tests/test_asset_image`
Expected: PASS, all three test cases.

- [ ] **Step 7: Write `src/widgets/section_renderers.hpp`**

```cpp
#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "content/page.hpp"
#include "media/media_db.hpp"

// Maps section_entry::type to a widget. Adding a section type means adding a
// renderer here — page controllers never change.
//
// Known types: "hero", "text", "cards", "gallery". Types handled elsewhere
// ("schedule", "alumni", "contact_form") are registered by their own tasks.
// An unknown type renders nothing and logs, so a bad fixture value degrades
// to a missing section rather than a broken page.
std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, media_db& media);
```

- [ ] **Step 8: Write `src/widgets/section_renderers.cpp`**

```cpp
#include "section_renderers.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <iostream>

#include "asset_image.hpp"
#include "content/markdown.hpp"

namespace
{
	// Headings inside a section are h2: the page title owns the single h1, and
	// heading levels must not skip.
	void add_heading(Wt::WContainerWidget* parent, const std::string& text)
	{
		if(text.empty())
		{
			return;
		}
		auto* const heading = parent->addNew<Wt::WText>(text);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	void add_body(Wt::WContainerWidget* parent, const std::string& markdown)
	{
		if(markdown.empty())
		{
			return;
		}
		auto* const body = parent->addNew<Wt::WText>(content::markdown_to_html(markdown), Wt::TextFormat::XHTML);
		body->setInline(false);
		body->setStyleClass("prose");
	}

	std::unique_ptr<Wt::WWidget> render_hero(const section_entry& section, media_db& media)
	{
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-hero");

		if(!section.asset_key.empty())
		{
			container->addWidget(make_asset_image(media, section.asset_key));
		}
		add_heading(container.get(), section.heading);
		add_body(container.get(), section.body);
		return container;
	}

	std::unique_ptr<Wt::WWidget> render_text(const section_entry& section, media_db& media)
	{
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-text");

		add_heading(container.get(), section.heading);
		add_body(container.get(), section.body);
		if(!section.asset_key.empty())
		{
			container->addWidget(make_asset_image(media, section.asset_key));
		}
		return container;
	}

	// Cards read their items from the Markdown body: each top-level list item
	// becomes a card. Keeping the structure in the body means the CMS in
	// sub-project 3 edits one field rather than a nested editor.
	std::unique_ptr<Wt::WWidget> render_cards(const section_entry& section, media_db& media)
	{
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-cards");

		add_heading(container.get(), section.heading);

		auto* const grid = container->addNew<Wt::WContainerWidget>();
		grid->setStyleClass("card-grid");
		auto* const body = grid->addNew<Wt::WText>(content::markdown_to_html(section.body), Wt::TextFormat::XHTML);
		body->setInline(false);

		if(!section.asset_key.empty())
		{
			container->addWidget(make_asset_image(media, section.asset_key));
		}
		return container;
	}

	// A gallery section names an album in its asset_key field; the images come
	// from media_item rows, so no image reference lives in tier 1.
	std::unique_ptr<Wt::WWidget> render_gallery(const section_entry& section, media_db& media)
	{
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-gallery");

		add_heading(container.get(), section.heading);
		add_body(container.get(), section.body);

		auto* const grid = container->addNew<Wt::WContainerWidget>();
		grid->setStyleClass("gallery-grid");

		for(const auto& item: media.load_album(section.asset_key))
		{
			auto* const figure = grid->addNew<Wt::WContainerWidget>();
			figure->setHtmlTagName("figure");
			figure->addWidget(make_asset_image(media, item.asset_key));

			if(!item.caption.empty())
			{
				auto* const caption = figure->addNew<Wt::WText>(item.caption);
				caption->setInline(false);
				caption->setHtmlTagName("figcaption");
			}
		}
		return container;
	}
} // namespace

std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, media_db& media)
{
	if(section.type == "hero")
	{
		return render_hero(section, media);
	}
	if(section.type == "text")
	{
		return render_text(section, media);
	}
	if(section.type == "cards")
	{
		return render_cards(section, media);
	}
	if(section.type == "gallery")
	{
		return render_gallery(section, media);
	}

	std::cerr << "content: unknown section type '" << section.type << "' on page_id " << section.page_id << "\n";
	return nullptr;
}
```

- [ ] **Step 9: Write `resources/scss/_sections.scss`**

```scss
@use 'variables' as v;

.section {
  padding: v.$space-xl v.$space-lg;
  max-width: 70rem;
  margin: 0 auto;
}

.section + .section {
  padding-top: 0;
}

.section-hero {
  text-align: center;
  background: v.$surface;
  max-width: none;
  color: v.$text-body-surface;
}

.section-hero a {
  color: v.$text-link-surface;
}

.prose {
  max-width: 42rem;
}

.section-hero .prose {
  margin: 0 auto;
}

.card-grid ul,
.gallery-grid {
  display: grid;
  grid-template-columns: repeat(auto-fill, minmax(16rem, 1fr));
  gap: v.$space-lg;
  list-style: none;
  margin: 0;
  padding: 0;
}

.card-grid li {
  padding: v.$space-lg;
  background: v.$surface;
  color: v.$text-body-surface;
  border-top: 4px solid v.$brand-purple;
}

.gallery-grid figure {
  margin: 0;
}

.gallery-grid figcaption {
  margin-top: v.$space-sm;
  color: v.$text-muted;
  font-size: 0.9375rem;
}

// Rendered when an asset key has no file in the media store. Visible and
// announced, so a gap is obvious rather than silent.
.asset-placeholder {
  display: block;
  min-height: 8rem;
  border: 2px dashed v.$brand-purple;
  background: v.$surface;
}
```

- [ ] **Step 10: Add the partial to `resources/scss/northtown.scss`**

```scss
@use 'variables' as v;
@use 'base';
@use 'layout';
@use 'sections';

:root {
  @include v.emit-contrast-pairs;
}
```

- [ ] **Step 11: Verify the build and the contrast gate**

Run: `cmake --build build -j && node tests/js/test_contrast.mjs && ctest --test-dir build --output-on-failure`
Expected: build succeeds, contrast gate passes, all Catch2 suites pass.

- [ ] **Step 12: Commit**

```bash
git add src/widgets resources tests/test_asset_image.cpp tests/CMakeLists.txt
git commit -m "feat: add section renderers with placeholder-safe asset resolution"
```

---

## Task 12: Media serving

**Files:**
- Create: `src/media/media_resource.hpp`, `src/media/media_resource.cpp`
- Create: `tests/test_media_resource.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing beyond the standard library and Wt.
- Produces: `class media_resource : public Wt::WResource` with `explicit media_resource(std::filesystem::path media_dir)` and `static std::optional<std::filesystem::path> safe_resolve(const std::filesystem::path& root, const std::string& request_path)`. Task 13 mounts it at `/media/`.

The media directory lies outside Wt's docroot, so it cannot be served statically. It also takes a path straight from the URL, which makes traversal the risk to close.

- [ ] **Step 1: Write the failing test**

`tests/test_media_resource.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>

#include "media/media_resource.hpp"

namespace
{
	std::filesystem::path make_root()
	{
		const auto root = std::filesystem::temp_directory_path() / "ntr-media-resource";
		std::filesystem::remove_all(root);
		std::filesystem::create_directories(root / "img");
		std::ofstream{root / "img" / "logo.png"} << "fake-png";

		// A file the resource must never reach, one level above the root.
		std::ofstream{std::filesystem::temp_directory_path() / "ntr-secret.txt"} << "secret";
		return root;
	}
} // namespace

TEST_CASE("a path inside the root resolves")
{
	const auto root = make_root();
	const auto resolved = media_resource::safe_resolve(root, "img/logo.png");
	REQUIRE(resolved.has_value());
	REQUIRE(resolved->filename() == "logo.png");
}

TEST_CASE("traversal outside the root is refused")
{
	const auto root = make_root();
	REQUIRE_FALSE(media_resource::safe_resolve(root, "../ntr-secret.txt").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(root, "img/../../ntr-secret.txt").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(root, "/etc/passwd").has_value());
}

TEST_CASE("a missing file inside the root is refused")
{
	const auto root = make_root();
	REQUIRE_FALSE(media_resource::safe_resolve(root, "img/absent.png").has_value());
}

TEST_CASE("an empty path is refused")
{
	const auto root = make_root();
	REQUIRE_FALSE(media_resource::safe_resolve(root, "").has_value());
}

TEST_CASE("a symlink pointing out of the root is refused")
{
	// weakly_canonical resolves symlinks before the containment check, which is
	// exactly why the check must come after canonicalisation. A manifest that
	// named a symlink would otherwise hand out any file on the host.
	const auto root = make_root();
	const auto outside = std::filesystem::temp_directory_path() / "ntr-secret.txt";

	std::error_code ec;
	std::filesystem::create_symlink(outside, root / "img" / "escape.png", ec);
	if(ec)
	{
		SUCCEED("symlinks unsupported on this filesystem");
		return;
	}

	REQUIRE_FALSE(media_resource::safe_resolve(root, "img/escape.png").has_value());
}

TEST_CASE("a sibling directory whose name merely starts with the root's is refused")
{
	// The containment check requires a path separator at the boundary. Without
	// it a naive prefix test would accept "/srv/media-private" for root
	// "/srv/media" — a real class of bug, not a hypothetical.
	const auto root = make_root();
	const auto sibling = root.parent_path() / (root.filename().string() + "-private");
	std::filesystem::create_directories(sibling);
	std::ofstream{sibling / "creds.txt"} << "creds";

	REQUIRE_FALSE(media_resource::safe_resolve(root, "../ntr-media-resource-private/creds.txt").has_value());
}

TEST_CASE("a path resolving to the root itself, or to a directory, is refused")
{
	const auto root = make_root();
	std::filesystem::create_directories(root / "subdir");

	REQUIRE_FALSE(media_resource::safe_resolve(root, ".").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(root, "img/..").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(root, "subdir").has_value());
}

TEST_CASE("an absolute path inside the root still resolves")
{
	// Leading slashes are stripped before joining, so "/img/logo.png" is the
	// same request as "img/logo.png" — this is what a browser actually sends.
	const auto root = make_root();
	REQUIRE(media_resource::safe_resolve(root, "/img/logo.png").has_value());
	REQUIRE(media_resource::safe_resolve(root, "img//logo.png").has_value());
}
```

- [ ] **Step 2: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_media_resource — path traversal containment
add_executable(test_media_resource test_media_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_resource.cpp)
target_include_directories(test_media_resource PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_resource PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_media_resource)
```

- [ ] **Step 3: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_media_resource`
Expected: FAIL — `media/media_resource.hpp` does not exist.

- [ ] **Step 4: Write `src/media/media_resource.hpp`**

```cpp
#pragma once

#include <Wt/WResource.h>

#include <filesystem>
#include <optional>
#include <string>

// Serves files from the media directory, which sits outside Wt's docroot and
// therefore cannot be served statically.
//
// In production Caddy serves /media/* straight from disk and requests never
// reach this class; it exists so local development needs no reverse proxy.
class media_resource: public Wt::WResource
{
public:
	explicit media_resource(std::filesystem::path media_dir);
	~media_resource() override;

	// Resolve request_path under root, or nothing if it escapes the root or
	// names a file that is not there. The path comes from the URL, so
	// containment is the whole job.
	static std::optional<std::filesystem::path> safe_resolve(const std::filesystem::path& root,
	                                                         const std::string&           request_path);

protected:
	void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;

private:
	std::filesystem::path m_media_dir;
};
```

- [ ] **Step 5: Write `src/media/media_resource.cpp`**

```cpp
#include "media_resource.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>

#include <fstream>
#include <utility>

namespace
{
	std::string mime_for(const std::filesystem::path& path)
	{
		const auto ext = path.extension().string();
		if(ext == ".png") { return "image/png"; }
		if(ext == ".jpg" || ext == ".jpeg") { return "image/jpeg"; }
		if(ext == ".gif") { return "image/gif"; }
		if(ext == ".webp") { return "image/webp"; }
		if(ext == ".svg") { return "image/svg+xml"; }
		if(ext == ".pdf") { return "application/pdf"; }
		return "application/octet-stream";
	}
} // namespace

media_resource::media_resource(std::filesystem::path media_dir)
    : m_media_dir{std::move(media_dir)}
{
}

media_resource::~media_resource()
{
	beingDeleted();
}

std::optional<std::filesystem::path> media_resource::safe_resolve(const std::filesystem::path& root,
                                                                  const std::string&           request_path)
{
	if(request_path.empty())
	{
		return std::nullopt;
	}

	std::error_code ec;
	const auto      canonical_root = std::filesystem::weakly_canonical(root, ec);
	if(ec)
	{
		return std::nullopt;
	}

	// An absolute request path would make operator/ discard the root entirely.
	std::string relative = request_path;
	while(!relative.empty() && relative.front() == '/')
	{
		relative.erase(relative.begin());
	}
	if(relative.empty())
	{
		return std::nullopt;
	}

	const auto candidate = std::filesystem::weakly_canonical(canonical_root / relative, ec);
	if(ec)
	{
		return std::nullopt;
	}

	// Containment check after canonicalisation, so "img/../../x" is caught.
	const auto root_str      = canonical_root.string();
	const auto candidate_str = candidate.string();
	if(candidate_str.size() <= root_str.size() || candidate_str.compare(0, root_str.size(), root_str) != 0
	   || candidate_str[root_str.size()] != std::filesystem::path::preferred_separator)
	{
		return std::nullopt;
	}

	if(!std::filesystem::is_regular_file(candidate, ec) || ec)
	{
		return std::nullopt;
	}

	return candidate;
}

void media_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
{
	const auto resolved = safe_resolve(m_media_dir, request.pathInfo());
	if(!resolved.has_value())
	{
		response.setStatus(404);
		response.setMimeType("text/plain");
		response.out() << "Not found";
		return;
	}

	std::ifstream file{*resolved, std::ios::binary};
	if(!file)
	{
		response.setStatus(404);
		response.setMimeType("text/plain");
		response.out() << "Not found";
		return;
	}

	response.setMimeType(mime_for(*resolved));
	response.addHeader("Cache-Control", "public, max-age=3600");
	response.out() << file.rdbuf();
}
```

- [ ] **Step 6: Run the test to verify it passes**

Run: `cmake --build build -j --target test_media_resource && ./build/tests/test_media_resource`
Expected: PASS, all four test cases.

- [ ] **Step 7: Commit**

```bash
git add src/media/media_resource.hpp src/media/media_resource.cpp tests/test_media_resource.cpp tests/CMakeLists.txt
git commit -m "feat: serve media from outside the docroot with traversal containment"
```

---

## Task 13: Seed loader, routing, and a running site

The task that turns the pieces into a site you can browse.

**Files:**
- Create: `src/content/seed_loader.hpp`, `src/content/seed_loader.cpp`
- Create: `src/pages/content_page.hpp`, `src/pages/content_page.cpp`
- Create: `src/pages/not_found_page.hpp`, `src/pages/not_found_page.cpp`
- Modify: `src/northtown_app.hpp`, `src/northtown_app.cpp`, `src/main.cpp`
- Create: `content/pages.json` (minimal, expanded in Task 14)
- Create: `tests/test_seed_loader.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: everything from Tasks 2–12.
- Produces:
  - `namespace content` with `struct seed_result { int pages, sections, robots, sponsors, events; std::vector<std::string> errors; }` and `seed_result seed_from_directory(content_db&, const std::filesystem::path& dir)`
  - `class content_page` with `content_page(const page_entry&, content_db&, media_db&)`, deriving from `Wt::WContainerWidget`
  - `class not_found_page : public Wt::WContainerWidget` with `not_found_page()`
  - `northtown_app` gains `--media-dir` handling and full path dispatch.

- [ ] **Step 1: Write the failing test**

`tests/test_seed_loader.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>

#include "content/seed_loader.hpp"

namespace
{
	std::filesystem::path make_content_dir(const std::string& name)
	{
		const auto dir = std::filesystem::temp_directory_path() / ("ntr-content-" + name);
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir);
		return dir;
	}

	void write_file(const std::filesystem::path& path, const std::string& contents)
	{
		std::ofstream out{path};
		out << contents;
	}
} // namespace

TEST_CASE("seeding loads pages with their sections")
{
	const auto dir = make_content_dir("pages");
	write_file(dir / "pages.json", R"({
	  "pages": [
	    {
	      "slug": "home", "title": "Northtown Robotics", "nav_label": "Home",
	      "nav_order": 1, "published": true, "meta_description": "Team 5098",
	      "sections": [
	        {"type": "hero", "heading": "Northtown Robotics", "asset_key": "logo.site"},
	        {"type": "text", "heading": "Welcome", "body": "We are **Team 5098**."}
	      ]
	    },
	    {"slug": "members", "title": "Members", "nav_label": "Members", "nav_order": 9, "published": false}
	  ]
	})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE(result.errors.empty());
	REQUIRE(result.pages == 2);
	REQUIRE(result.sections == 2);

	const auto home = db.find_page("home");
	REQUIRE(home.has_value());
	REQUIRE(home->title == "Northtown Robotics");
	REQUIRE(home->published);

	const auto sections = db.load_sections(home->id);
	REQUIRE(sections.size() == 2);
	REQUIRE(sections[0].type == "hero");
	REQUIRE(sections[0].asset_key == "logo.site");
	REQUIRE(sections[1].heading == "Welcome");

	const auto members = db.find_page("members");
	REQUIRE(members.has_value());
	REQUIRE_FALSE(members->published);
}

TEST_CASE("seeding is idempotent — a populated database is left alone")
{
	const auto dir = make_content_dir("idempotent");
	write_file(dir / "pages.json", R"({
	  "pages": [{"slug":"home","title":"Home","nav_label":"Home","nav_order":1,"published":true}]
	})");

	content_db db{":memory:"};
	REQUIRE(content::seed_from_directory(db, dir).pages == 1);

	const auto second = content::seed_from_directory(db, dir);
	REQUIRE(second.pages == 0);
	REQUIRE(db.page_count() == 1);
}

TEST_CASE("seeding loads robots, sponsors, and events")
{
	const auto dir = make_content_dir("entities");
	write_file(dir / "pages.json", R"({"pages":[]})");
	write_file(dir / "robots.json", R"({
	  "robots": [{"year":2025,"name":"Unnamed Robot","slug":"unnamed-robot-2025",
	              "season":"Reefscape","description":"Our 2025 robot.","hero_asset_key":"robot.unnamed.hero"}]
	})");
	write_file(dir / "sponsors.json", R"({
	  "sponsors": [{"name":"Alpha Inc","tier":"Business","url":"https://example.com","sort_order":1}]
	})");
	write_file(dir / "events.json", R"({
	  "events": [{"title":"Kickoff","starts_at":"2026-01-10T09:00","ends_at":"2026-01-10T17:00",
	              "location":"NKCHS","season":2026,"kind":"competition"}]
	})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE(result.errors.empty());
	REQUIRE(result.robots == 1);
	REQUIRE(result.sponsors == 1);
	REQUIRE(result.events == 1);

	const auto robot = db.find_robot("unnamed-robot-2025");
	REQUIRE(robot.has_value());
	REQUIRE(robot->season == "Reefscape");

	REQUIRE(db.load_sponsors_by_tier("Business").size() == 1);
	REQUIRE(db.load_events_by_season().size() == 1);
}

TEST_CASE("a malformed fixture is reported and leaves the database untouched")
{
	const auto dir = make_content_dir("malformed");
	write_file(dir / "pages.json", "{ this is not json");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE_FALSE(result.errors.empty());
	REQUIRE(result.errors[0].find("pages.json") != std::string::npos);
	REQUIRE(db.page_count() == 0);
}

TEST_CASE("one bad row seeds NOTHING, so a corrected fixture works on the next start")
{
	// The idempotence guard means a partially seeded database is permanent: the
	// next start sees page_count() > 0 and skips seeding, so the operator's fix
	// never lands and the only recovery is deleting the database file. Staging
	// before writing is what prevents that.
	const auto dir = make_content_dir("partial");
	write_file(dir / "pages.json", R"({
	  "pages": [
	    {"slug":"home","title":"Home","nav_label":"Home","nav_order":1,"published":true},
	    {"slug":"","title":"Broken","nav_order":2,"published":true},
	    {"slug":"frc","title":"FRC","nav_label":"FRC","nav_order":3,"published":true}
	  ]
	})");

	content_db db{":memory:"};
	const auto first = content::seed_from_directory(db, dir);

	REQUIRE_FALSE(first.errors.empty());
	REQUIRE(first.pages == 0);
	// Not 2. The valid rows either side of the bad one must not be committed.
	REQUIRE(db.page_count() == 0);

	// Operator fixes the fixture and restarts.
	write_file(dir / "pages.json", R"({
	  "pages": [
	    {"slug":"home","title":"Home","nav_label":"Home","nav_order":1,"published":true},
	    {"slug":"frc","title":"FRC","nav_label":"FRC","nav_order":3,"published":true}
	  ]
	})");

	const auto second = content::seed_from_directory(db, dir);
	REQUIRE(second.errors.empty());
	REQUIRE(second.pages == 2);
	REQUIRE(db.page_count() == 2);
}

TEST_CASE("a page with no title is rejected")
{
	// The title is the page's only <h1>. An empty one is an axe-core
	// empty-heading violation, and Task 20 runs axe with zero tolerance.
	const auto dir = make_content_dir("notitle");
	write_file(dir / "pages.json", R"({
	  "pages": [{"slug":"home","title":"","nav_label":"Home","nav_order":1,"published":true}]
	})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE_FALSE(result.errors.empty());
	REQUIRE(result.errors[0].find("home") != std::string::npos);
	REQUIRE(db.page_count() == 0);
}

TEST_CASE("a section with no type is rejected")
{
	// render_section returns nullptr for an unknown type, so an untyped section
	// would silently render nothing at all.
	const auto dir = make_content_dir("notype");
	write_file(dir / "pages.json", R"({
	  "pages": [{"slug":"home","title":"Home","nav_order":1,"published":true,
	             "sections":[{"heading":"Orphan"}]}]
	})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE_FALSE(result.errors.empty());
	REQUIRE(db.page_count() == 0);
}

TEST_CASE("a missing optional fixture is not an error")
{
	const auto dir = make_content_dir("partial");
	write_file(dir / "pages.json", R"({"pages":[]})");
	// No robots.json, sponsors.json, or events.json.

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE(result.errors.empty());
	REQUIRE(result.robots == 0);
}
```

- [ ] **Step 2: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_seed_loader — JSON fixtures into the content database
add_executable(test_seed_loader test_seed_loader.cpp
  ${CMAKE_SOURCE_DIR}/src/content/seed_loader.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_seed_loader PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_seed_loader PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_seed_loader)
```

- [ ] **Step 3: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_seed_loader`
Expected: FAIL — `content/seed_loader.hpp` does not exist.

- [ ] **Step 4: Write `src/content/seed_loader.hpp`**

```cpp
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "content_db.hpp"

namespace content
{
	struct seed_result
	{
		int                      pages{0};
		int                      sections{0};
		int                      robots{0};
		int                      sponsors{0};
		int                      events{0};
		std::vector<std::string> errors;
	};

	// Load content/*.json into an empty database. A database that already has
	// pages is left untouched, so restarting the server never duplicates
	// content and never overwrites edits the sub-project 3 CMS will make.
	//
	// pages.json is required; robots.json, sponsors.json, and events.json are
	// optional. A malformed file is reported and skipped rather than thrown.
	seed_result seed_from_directory(content_db& db, const std::filesystem::path& dir);
} // namespace content
```

- [ ] **Step 5: Write `src/content/seed_loader.cpp`**

```cpp
#include "seed_loader.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Value.h>
#include <Wt/WDateTime.h>

#include <fstream>
#include <optional>
#include <sstream>

namespace
{
	std::string get_string(const Wt::Json::Object& obj, const char* name)
	{
		return obj.contains(name) ? obj.get(name).toString().orIfNull("") : std::string{};
	}

	int get_int(const Wt::Json::Object& obj, const char* name)
	{
		return obj.contains(name) ? static_cast<int>(obj.get(name).toNumber().orIfNull(0)) : 0;
	}

	bool get_bool(const Wt::Json::Object& obj, const char* name)
	{
		return obj.contains(name) ? obj.get(name).toBool().orIfNull(false) : false;
	}

	// Fixtures use "YYYY-MM-DDTHH:MM" so they stay readable in a diff.
	Wt::WDateTime get_datetime(const Wt::Json::Object& obj, const char* name)
	{
		const auto text = get_string(obj, name);
		if(text.empty())
		{
			return {};
		}
		return Wt::WDateTime::fromString(text, "yyyy-MM-ddTHH:mm");
	}

	// Returns nothing when the file is absent; records an error when it is
	// present but unparseable.
	std::optional<Wt::Json::Object> read_json(const std::filesystem::path& path,
	                                          std::vector<std::string>&    errors,
	                                          bool                         required)
	{
		if(!std::filesystem::exists(path))
		{
			if(required)
			{
				errors.push_back("content: required fixture missing: " + path.string());
			}
			return std::nullopt;
		}

		std::string       text;
		std::ifstream     in{path};
		std::stringstream buffer;
		buffer << in.rdbuf();
		text = buffer.str();

		Wt::Json::Object root;
		try
		{
			Wt::Json::parse(text, root);
		}
		catch(const std::exception& e)
		{
			errors.push_back("content: " + path.filename().string() + " is not valid JSON: " + e.what());
			return std::nullopt;
		}
		return root;
	}
} // namespace

namespace content
{
	seed_result seed_from_directory(content_db& db, const std::filesystem::path& dir)
	{
		seed_result result;

		// Idempotence: a populated database is authoritative.
		if(db.page_count() > 0)
		{
			return result;
		}

		// Parse and validate EVERYTHING before writing anything.
		//
		// add_page and add_section each commit their own transaction, so
		// inserting as we parse would leave earlier rows committed when a later
		// entry turns out to be invalid. The guard above then makes that partial
		// state permanent — the next start sees page_count() > 0 and skips
		// seeding entirely, so the operator's fix never takes effect and the
		// only recovery is deleting the database file. Staging first means a bad
		// fixture leaves the database genuinely untouched, and a corrected
		// fixture seeds cleanly on the next start.
		struct staged_page
		{
			page_entry                 page;
			std::vector<section_entry> sections;
		};
		std::vector<staged_page>   staged_pages;
		std::vector<robot_entry>   staged_robots;
		std::vector<sponsor_entry> staged_sponsors;
		std::vector<event_entry>   staged_events;

		if(const auto root = read_json(dir / "pages.json", result.errors, true); root.has_value())
		{
			if(root->contains("pages"))
			{
				const Wt::Json::Array& pages = root->get("pages");
				for(const Wt::Json::Value& value: pages)
				{
					const Wt::Json::Object& obj = value;

					staged_page entry;
					entry.page.slug             = get_string(obj, "slug");
					entry.page.title            = get_string(obj, "title");
					entry.page.nav_label        = get_string(obj, "nav_label");
					entry.page.meta_description = get_string(obj, "meta_description");
					entry.page.nav_order        = get_int(obj, "nav_order");
					entry.page.published        = get_bool(obj, "published");

					if(entry.page.slug.empty())
					{
						result.errors.push_back("content: page with no slug in pages.json");
						continue;
					}
					// The title becomes the page's only <h1>. An empty one is an
					// axe-core empty-heading violation, so it is rejected here
					// rather than shipped to a page nobody looks at.
					if(entry.page.title.empty())
					{
						result.errors.push_back("content: page '" + entry.page.slug + "' has no title");
						continue;
					}

					if(obj.contains("sections"))
					{
						const Wt::Json::Array& sections = obj.get("sections");
						int                    ordinal  = 0;
						for(const Wt::Json::Value& section_value: sections)
						{
							const Wt::Json::Object& section_obj = section_value;

							section_entry section;
							section.ordinal   = ++ordinal;
							section.type      = get_string(section_obj, "type");
							section.heading   = get_string(section_obj, "heading");
							section.body      = get_string(section_obj, "body");
							section.asset_key = get_string(section_obj, "asset_key");

							if(section.type.empty())
							{
								result.errors.push_back("content: page '" + entry.page.slug
								                        + "' has a section with no type");
								continue;
							}

							entry.sections.push_back(std::move(section));
						}
					}

					staged_pages.push_back(std::move(entry));
				}
			}
		}

		if(const auto root = read_json(dir / "robots.json", result.errors, false); root.has_value())
		{
			if(root->contains("robots"))
			{
				const Wt::Json::Array& robots = root->get("robots");
				for(const Wt::Json::Value& value: robots)
				{
					const Wt::Json::Object& obj = value;

					robot_entry robot;
					robot.year           = get_int(obj, "year");
					robot.name           = get_string(obj, "name");
					robot.slug           = get_string(obj, "slug");
					robot.season         = get_string(obj, "season");
					robot.description    = get_string(obj, "description");
					robot.specs          = get_string(obj, "specs");
					robot.awards         = get_string(obj, "awards");
					robot.hero_asset_key = get_string(obj, "hero_asset_key");

					if(robot.slug.empty() || robot.name.empty())
					{
						result.errors.push_back("content: robot with no slug or name in robots.json");
						continue;
					}

					staged_robots.push_back(std::move(robot));
				}
			}
		}

		if(const auto root = read_json(dir / "sponsors.json", result.errors, false); root.has_value())
		{
			if(root->contains("sponsors"))
			{
				const Wt::Json::Array& sponsors = root->get("sponsors");
				for(const Wt::Json::Value& value: sponsors)
				{
					const Wt::Json::Object& obj = value;

					sponsor_entry sponsor;
					sponsor.name           = get_string(obj, "name");
					sponsor.tier           = get_string(obj, "tier");
					sponsor.url            = get_string(obj, "url");
					sponsor.logo_asset_key = get_string(obj, "logo_asset_key");
					sponsor.sort_order     = get_int(obj, "sort_order");

					if(sponsor.name.empty())
					{
						result.errors.push_back("content: sponsor with no name in sponsors.json");
						continue;
					}

					staged_sponsors.push_back(std::move(sponsor));
				}
			}
		}

		if(const auto root = read_json(dir / "events.json", result.errors, false); root.has_value())
		{
			if(root->contains("events"))
			{
				const Wt::Json::Array& events = root->get("events");
				for(const Wt::Json::Value& value: events)
				{
					const Wt::Json::Object& obj = value;

					event_entry event;
					event.title       = get_string(obj, "title");
					event.starts_at   = get_datetime(obj, "starts_at");
					event.ends_at     = get_datetime(obj, "ends_at");
					event.location    = get_string(obj, "location");
					event.description = get_string(obj, "description");
					event.season      = get_int(obj, "season");
					event.kind        = get_string(obj, "kind");

					if(event.title.empty())
					{
						result.errors.push_back("content: event with no title in events.json");
						continue;
					}

					staged_events.push_back(std::move(event));
				}
			}
		}

		// Nothing is written if anything at all was wrong.
		if(!result.errors.empty())
		{
			return result;
		}

		for(const auto& entry: staged_pages)
		{
			const auto page_id = db.add_page(entry.page);
			++result.pages;

			for(auto section: entry.sections)
			{
				section.page_id = page_id;
				db.add_section(section);
				++result.sections;
			}
		}
		for(const auto& robot: staged_robots)
		{
			db.add_robot(robot);
			++result.robots;
		}
		for(const auto& sponsor: staged_sponsors)
		{
			db.add_sponsor(sponsor);
			++result.sponsors;
		}
		for(const auto& event: staged_events)
		{
			db.add_event(event);
			++result.events;
		}

		return result;
	}
} // namespace content
```

- [ ] **Step 6: Run the test to verify it passes**

Run: `cmake --build build -j --target test_seed_loader && ./build/tests/test_seed_loader`
Expected: PASS, all five test cases.

- [ ] **Step 7: Write `src/pages/content_page.hpp`**

```cpp
#pragma once

#include <Wt/WContainerWidget.h>

#include "content/content_db.hpp"
#include "media/media_db.hpp"

// Renders one page: its <h1>, then its sections in order. Every page in the
// site except the robot detail pages and the 404 goes through this class.
class content_page: public Wt::WContainerWidget
{
public:
	content_page(const page_entry& page, content_db& content, media_db& media);
};
```

- [ ] **Step 8: Write `src/pages/content_page.cpp`**

```cpp
#include "content_page.hpp"

#include <Wt/WText.h>

#include "widgets/section_renderers.hpp"

content_page::content_page(const page_entry& page, content_db& content, media_db& media)
{
	// Exactly one h1 per page, and it is the page title.
	auto* const heading = addNew<Wt::WText>(page.title);
	heading->setInline(false);
	heading->setHtmlTagName("h1");
	heading->setStyleClass("page-title");

	for(const auto& section: content.load_sections(page.id))
	{
		if(auto widget = render_section(section, media); widget)
		{
			addWidget(std::move(widget));
		}
	}
}
```

- [ ] **Step 9: Write `src/pages/not_found_page.hpp` and `.cpp`**

`not_found_page.hpp`:

```cpp
#pragma once

#include <Wt/WContainerWidget.h>

// A 404 rendered inside the site shell. This site faces the public, so an
// unknown path must never surface a Wt exception trace.
class not_found_page: public Wt::WContainerWidget
{
public:
	not_found_page();
};
```

`not_found_page.cpp`:

```cpp
#include "not_found_page.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

not_found_page::not_found_page()
{
	setStyleClass("section section-text");

	auto* const heading = addNew<Wt::WText>("Page not found");
	heading->setInline(false);
	heading->setHtmlTagName("h1");

	addNew<Wt::WText>("<p>Sorry, we could not find that page.</p>", Wt::TextFormat::XHTML)->setInline(false);
	addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, "/"}, "Return to the home page");
}
```

- [ ] **Step 10: Rewrite `src/northtown_app.hpp`**

```cpp
#pragma once

#include <Wt/WApplication.h>

#include <memory>
#include <string>

#include "content/content_db.hpp"
#include "media/media_db.hpp"
#include "widgets/site_shell.hpp"

class northtown_app: public Wt::WApplication
{
public:
	northtown_app(const Wt::WEnvironment& env, const std::string& db_path);

private:
	std::unique_ptr<content_db> m_content;
	std::unique_ptr<media_db>   m_media;
	site_shell*                 m_shell{nullptr};

	void handle_path(const std::string& path);
	void show_page(const page_entry& page);
	void show_not_found();
};
```

- [ ] **Step 11: Rewrite `src/northtown_app.cpp`**

```cpp
#include "northtown_app.hpp"

#include <Wt/WText.h>

#include "pages/content_page.hpp"
#include "pages/not_found_page.hpp"
#include "widgets/nav_model.hpp"

northtown_app::northtown_app(const Wt::WEnvironment& env, const std::string& db_path)
    : Wt::WApplication{env}
    , m_content{std::make_unique<content_db>(db_path)}
    , m_media{std::make_unique<media_db>(db_path)}
{
	setTitle("Northtown Robotics");
	useStyleSheet("/css/northtown.css?v=" BUILD_VERSION);

	m_shell = root()->addNew<site_shell>(nav::build(m_content->load_pages(false)));

	internalPathChanged().connect(this, [this] { handle_path(internalPath()); });
	handle_path(internalPath());
}

void northtown_app::handle_path(const std::string& path)
{
	m_shell->content()->clear();

	// "/" maps to the page whose slug is "home"; "/frc" to slug "frc".
	// A trailing slash is tolerated: "/frc/" is the same page, not a 404.
	std::string slug = (path.empty() || path == "/") ? std::string{"home"} : path.substr(1);
	while(slug.size() > 1 && slug.back() == '/')
	{
		slug.pop_back();
	}

	const auto page = m_content->find_page(slug);
	// An unpublished page is not reachable by URL, not merely absent from the
	// nav — that is what lets /contact, /schedule, and /alumni ship dark.
	if(!page.has_value() || !page->published)
	{
		show_not_found();
		return;
	}

	show_page(*page);
}

void northtown_app::show_page(const page_entry& page)
{
	setTitle(page.title + " | Northtown Robotics");
	// A session reuses one WApplication across internal path changes, so this
	// must be reset after any earlier 404 or the status would stick.
	setInternalPathValid(true);
	m_shell->set_active(page.slug);
	m_shell->content()->addNew<content_page>(page, *m_content, *m_media);
}

void northtown_app::show_not_found()
{
	setTitle("Page not found | Northtown Robotics");
	// Without this the response carries HTTP 200 and the "Page not found" body
	// is a soft 404: crawlers index it as a real page, and the deliberately
	// unpublished /contact, /schedule and /alumni look live to any status-aware
	// tooling. Wt only emits a 404 status for the plain-HTML render when the
	// internal path is marked invalid.
	setInternalPathValid(false);
	m_shell->set_active("");
	m_shell->content()->addNew<not_found_page>();
}
```

- [ ] **Step 12: Rewrite `src/main.cpp`**

```cpp
#include <Wt/WApplication.h>
#include <Wt/WServer.h>

#include <exception>
#include <filesystem>
#include <iostream>
#include <string>

#include "content/seed_loader.hpp"
#include "media/media_resource.hpp"
#include "media/media_scanner.hpp"
#include "northtown_app.hpp"

namespace
{
	// Media lives outside the repository and outside the docroot, so its
	// location is a runtime option rather than a build-time path.
	std::filesystem::path media_dir_from_args(int argc, char** argv, const std::filesystem::path& fallback)
	{
		for(int i = 1; i + 1 < argc; ++i)
		{
			if(std::string{argv[i]} == "--media-dir")
			{
				return std::filesystem::path{argv[i + 1]};
			}
		}
		return fallback;
	}
} // namespace

int main(int argc, char** argv)
{
	try
	{
		Wt::WServer server{argc, argv};

		const auto app_root    = std::filesystem::path{server.appRoot()};
		const auto db_path     = (app_root / "northtown.db").string();
		const auto content_dir = app_root / "content";
		const auto media_dir   = media_dir_from_args(argc, argv, app_root / "media");

		// Front-load seeding and scanning so a broken fixture aborts boot
		// loudly rather than surfacing on a user's first request.
		{
			content_db db{db_path};
			const auto seeded = content::seed_from_directory(db, content_dir);
			for(const auto& error: seeded.errors)
			{
				std::cerr << error << "\n";
			}
			if(seeded.pages > 0)
			{
				std::cout << "seeded " << seeded.pages << " pages, " << seeded.sections << " sections, "
				          << seeded.robots << " robots, " << seeded.sponsors << " sponsors, " << seeded.events
				          << " events\n";
			}

			media_db   media{db_path};
			const auto scanned = media::scan(media, media_dir);
			for(const auto& error: scanned.errors)
			{
				std::cerr << error << "\n";
			}

			// Assets are absent at build time by design, so this is where a
			// fixture pointing at a missing image gets reported.
			for(const auto& key: media::find_unresolved(media, db.referenced_asset_keys()))
			{
				std::cerr << "media: unresolved asset key referenced by content: " << key << "\n";
			}
		}

		auto media_serving = std::make_shared<media_resource>(media_dir);
		server.addResource(media_serving, std::string{paths::media_prefix});

		server.addEntryPoint(Wt::EntryPointType::Application,
		                     [db_path](const Wt::WEnvironment& env)
		                     { return std::make_unique<northtown_app>(env, db_path); });

		server.run();
	}
	catch(const std::exception& e)
	{
		std::cerr << "fatal: " << e.what() << "\n";
		return 1;
	}
	return 0;
}
```

Note: `Wt::WServer::addResource` takes a `std::shared_ptr<WResource>`; holding it in a local `shared_ptr` that outlives `run()` keeps it alive for the server's lifetime.

- [ ] **Step 13: Write a minimal `content/pages.json`**

Task 14 replaces this with the extracted content. It exists now so the site has something to serve.

```json
{
  "pages": [
    {
      "slug": "home",
      "title": "Northtown Robotics",
      "nav_label": "Home",
      "nav_order": 1,
      "published": true,
      "meta_description": "North Kansas City High School FIRST Robotics Team 5098 STING-R.",
      "sections": [
        {
          "type": "text",
          "heading": "Welcome",
          "body": "We are **Team 5098 STING-R**, the FIRST Robotics team at North Kansas City High School."
        }
      ]
    }
  ]
}
```

Remove the placeholder created in Task 1:

```bash
rm -f content/.gitkeep.json
```

- [ ] **Step 14: Build and browse the site**

```bash
cmake --build build -j
mkdir -p /tmp/ntr-dev/media
cp -r content /tmp/ntr-dev/content
./build/northtown --approot /tmp/ntr-dev --docroot "build/resources;/css,/js,/fonts" \
  --media-dir /tmp/ntr-dev/media \
  --http-address 127.0.0.1 --http-port 9110 --config wt_config.template.xml &
sleep 2
curl -s http://127.0.0.1:9110/ | grep -c "<main" 
curl -s http://127.0.0.1:9110/ | grep -q "Skip to content" && echo "SKIP LINK OK"
curl -s http://127.0.0.1:9110/ | grep -q "Team 5098" && echo "CONTENT OK"
curl -s http://127.0.0.1:9110/nonexistent | grep -q "Page not found" && echo "404 OK"
kill %1
```

Expected: `1`, then `SKIP LINK OK`, `CONTENT OK`, `404 OK`.

The `grep` on raw curl output is the real test of progressive bootstrap: if the markup only appeared after JavaScript ran, none of these would match.

- [ ] **Step 15: Run the full suite**

Run: `ctest --test-dir build --output-on-failure`
Expected: every suite passes.

- [ ] **Step 16: Commit**

```bash
git add src content tests/test_seed_loader.cpp tests/CMakeLists.txt
git commit -m "feat: seed content from fixtures and serve routed pages in the shell"
```

---

## Task 14: Media provisioning and content extraction

The content-gathering task. Nothing here is clever; it is careful.

**Files:**
- Create: `scripts/provision-media.sh`
- Modify: `content/pages.json`
- Create: `content/robots.json`, `content/sponsors.json`, `content/events.json`

**Interfaces:**
- Consumes: `media::scan` manifest format (Task 6), `content::seed_from_directory` fixture format (Task 13).
- Produces: the real site content. Tasks 15–17 render it.

- [ ] **Step 1: Write `scripts/provision-media.sh`**

```bash
#!/usr/bin/env bash
# Pull the current site's assets into the local media store.
#
# Development convenience, run once per checkout. Its output is NEVER
# committed: media/ holds student photographs and is gitignored.
#
# Alt text is deliberately left blank. media::scan refuses an asset with empty
# alt text, so the site will report every image you have not described yet.
set -euo pipefail

MEDIA_DIR="${1:-media}"
SITE="https://northtownrobotics.com"

mkdir -p "$MEDIA_DIR/img"

echo "Discovering assets from $SITE ..."
PAGES=(/ /frc /ftc-1 /media /resources /sponsors /upcoming-events \
       /robbie-14 /guido-15 /tim-16 /dennis-copperbottom-17 /king-scott-18 \
       /tim-v2-19-1 /heckroot-copperbot-20 /ritter-critter-22 \
       /win-nguyen-23-1 /louis-the-xvi-v-24-1 /unnamed-robot-25-1)

URLS_FILE="$(mktemp)"
trap 'rm -f "$URLS_FILE"' EXIT

for page in "${PAGES[@]}"; do
  curl -sS -L --max-time 30 "$SITE$page" \
    | grep -oE '//img1\.wsimg\.com/isteam/[^"\\ ]+' \
    | sed 's|/:/.*||' \
    >> "$URLS_FILE" || true
done

sort -u "$URLS_FILE" -o "$URLS_FILE"

echo "Downloading $(wc -l < "$URLS_FILE") unique assets at full resolution ..."
: > "$MEDIA_DIR/manifest.partial.json"

while read -r url; do
  [ -z "$url" ] && continue
  filename="$(basename "${url%%\?*}")"
  # Percent-decode so the on-disk name is readable.
  filename="$(printf '%b' "${filename//%/\\x}")"
  target="$MEDIA_DIR/img/$filename"

  if curl -sS -L --max-time 60 "https:$url" -o "$target"; then
    printf '    {"key": "TODO.%s", "file": "img/%s", "alt": ""},\n' \
      "$(echo "$filename" | tr -cd '[:alnum:]' | cut -c1-20)" "$filename" \
      >> "$MEDIA_DIR/manifest.partial.json"
  else
    echo "  WARN: failed to download $url" >&2
  fi
done < "$URLS_FILE"

cat <<EOF

Downloaded into $MEDIA_DIR/img/.

Next steps, by hand:
  1. Open $MEDIA_DIR/manifest.partial.json and turn it into $MEDIA_DIR/manifest.json
     with the shape:  {"assets": [...], "media_items": [...], "alumni": [...]}
  2. Replace every "TODO.*" key with a stable name: logo.site, logo.frc,
     logo.ftc, robot.<slug>.hero, sponsor.<name>, media.<year>.<n>
  3. Write real alt text for every asset. An asset with empty alt text is
     REFUSED at startup — that is the accessibility gate, not a warning.
  4. REVIEW EVERY PHOTOGRAPH. Images of students need consent before they go
     into the media store, even though it is not committed to git.
  5. Delete anything you are not going to use.

Inventory of what was pulled:
EOF
ls -la "$MEDIA_DIR/img/"
```

Make it executable:

```bash
chmod +x scripts/provision-media.sh
```

- [ ] **Step 2: Run it and build the manifest**

```bash
mkdir -p media
./scripts/provision-media.sh media
```

Then write `media/manifest.json` by hand following the printed instructions. It is not committed — `.gitignore` already excludes `media/`.

Confirm that:

```bash
git status --porcelain media/ | wc -l
```

Expected: `0`. If it prints anything else, stop and fix `.gitignore` before continuing.

- [ ] **Step 3: Extract page content into `content/pages.json`**

For each of the 8 non-robot pages — `home`, `frc`, `ftc-1`, `media`, `resources`, `sponsors`, `upcoming-events`, `members` — fetch the live page and transcribe its copy into sections.

```bash
for p in "" frc ftc-1 media resources sponsors upcoming-events members; do
  curl -sS -L "https://northtownrobotics.com/$p" -o "/tmp/ntr-$p.html"
done
```

**Never invent content.** Every word of prose in these fixtures must come from the live page you fetched. If you cannot extract something — the page structure defeated your parsing, a section's text is inside an image, a robot's specs are simply not published — write the literal string `NEEDS-INPUT: <what is missing>` in that field and move on. A fixture with twelve `NEEDS-INPUT` markers is a good outcome; plausible-sounding invented copy is not, and no reviewer reading a diff can tell the two apart. This task ends with a human read-through before anything is committed.

Rules for the transcription:

- `nav_order` follows the live navigation order: Home 1, FRC 2, FTC 3, Media 4, Resources 5, Sponsors 6, Upcoming Events 7, Members 8.
- `published: true` for all eight. `members` renders as a placeholder page whose body says accounts are coming — sub-project 2 replaces it.
- Section `type` is `hero` for the banner, `text` for prose, `cards` for the three-up About Us blocks, `gallery` for the media page's per-year groupings.
- Body copy is Markdown. Do not paste HTML.
- **Do not transcribe any text that identifies a student.** Photo captions belong in the media manifest, not here.
- `asset_key` references the keys you defined in `media/manifest.json`. A key with no asset renders a placeholder and logs — it does not break the page.

The `media` page's sections each use `type: "gallery"` with `asset_key` set to the album name (`"2025"`, `"2024"`, `"2023"`, `"2022"`, `"2020-2021"`, `"2019"`), matching the `album` values in the manifest.

- [ ] **Step 4: Write `content/robots.json`**

All 11 robots. There is no 2021 entry — the COVID season.

```json
{
  "robots": [
    {"year": 2025, "name": "Unnamed Robot", "slug": "unnamed-robot-2025", "season": "Reefscape",
     "description": "", "specs": "", "awards": "", "hero_asset_key": "robot.unnamed-robot-2025.hero"},
    {"year": 2024, "name": "Louis The XVI.V", "slug": "louis-the-xvi-v-2024", "season": "Crescendo",
     "description": "", "specs": "", "awards": "", "hero_asset_key": "robot.louis-the-xvi-v-2024.hero"},
    {"year": 2023, "name": "Win-Nguyen", "slug": "win-nguyen-2023", "season": "Charged Up",
     "description": "", "specs": "", "awards": "", "hero_asset_key": "robot.win-nguyen-2023.hero"},
    {"year": 2022, "name": "Ritter Critter", "slug": "ritter-critter-2022", "season": "Rapid React",
     "description": "", "specs": "", "awards": "", "hero_asset_key": "robot.ritter-critter-2022.hero"},
    {"year": 2020, "name": "Heckroot Copperbot", "slug": "heckroot-copperbot-2020", "season": "Infinite Recharge",
     "description": "", "specs": "", "awards": "", "hero_asset_key": "robot.heckroot-copperbot-2020.hero"},
    {"year": 2019, "name": "Tim V2", "slug": "tim-v2-2019", "season": "Destination: Deep Space",
     "description": "", "specs": "", "awards": "", "hero_asset_key": "robot.tim-v2-2019.hero"},
    {"year": 2018, "name": "King Scott", "slug": "king-scott-2018", "season": "Power Up",
     "description": "", "specs": "", "awards": "", "hero_asset_key": "robot.king-scott-2018.hero"},
    {"year": 2017, "name": "Dennis Copperbottom", "slug": "dennis-copperbottom-2017", "season": "Steamworks",
     "description": "", "specs": "", "awards": "", "hero_asset_key": "robot.dennis-copperbottom-2017.hero"},
    {"year": 2016, "name": "Tim", "slug": "tim-2016", "season": "Stronghold",
     "description": "", "specs": "", "awards": "", "hero_asset_key": "robot.tim-2016.hero"},
    {"year": 2015, "name": "Guido", "slug": "guido-2015", "season": "Recycle Rush",
     "description": "", "specs": "", "awards": "", "hero_asset_key": "robot.guido-2015.hero"},
    {"year": 2014, "name": "Robbie", "slug": "robbie-2014", "season": "Aerial Assist",
     "description": "", "specs": "", "awards": "", "hero_asset_key": "robot.robbie-2014.hero"}
  ]
}
```

Fill each `description`, `specs`, and `awards` from the corresponding live page. The `season` values above are the published FRC game names for those years; correct any that the live pages contradict.

Slugs are the cleaned form recommended in the spec (`tim-v2-2019`, not `tim-v2-19-1`). Task 15 adds redirects from the old paths.

- [ ] **Step 5: Write `content/sponsors.json` and `content/events.json`**

Transcribe sponsors from `/tmp/ntr-sponsors.html` into the three tiers the live page uses — Business, Foundations, Education — with `logo_asset_key` pointing at manifest keys.

`content/events.json` starts with the events listed on `/upcoming-events`, each carrying a `season` (the FRC season year) and a `kind` of `competition`, `meeting`, or `outreach`.

- [ ] **Step 6: Verify seeding against the real fixtures**

```bash
rm -f /tmp/ntr-dev/northtown.db
cp -r content /tmp/ntr-dev/content
cmake --build build -j
./build/northtown --approot /tmp/ntr-dev --docroot "build/resources;/css,/js,/fonts" \
  --media-dir "$PWD/media" --http-address 127.0.0.1 --http-port 9110 \
  --config wt_config.template.xml 2>&1 | head -40
```

Expected: a `seeded N pages, ...` line, and **no** `unresolved asset key` lines. Every unresolved key is a manifest entry you still owe.

- [ ] **Step 7: Confirm nothing private is staged**

```bash
git status --porcelain
git diff --cached --name-only
```

Expected: only files under `content/`, `scripts/`. No `media/`, no images.

- [ ] **Step 8: Report every gap, then stop for human review**

```bash
grep -rn "NEEDS-INPUT" content/ || echo "no gaps"
```

List every marker in your report. **Do not commit.** This task ends here with the fixtures written but uncommitted: a reviewer reading a diff cannot distinguish transcribed copy from invented copy, so a human reads the fixtures before they enter history. The controller handles the commit after that read-through.

- [ ] **Step 9: Commit (controller, after human review)**

```bash
git add content scripts
git commit -m "feat: extract site content into fixtures and add media provisioning"
```

---

## Task 15: Robot pages

**Files:**
- Create: `src/pages/robot_page.hpp`, `src/pages/robot_page.cpp`
- Create: `src/pages/permanent_redirect.hpp`, `src/pages/permanent_redirect.cpp`
- Modify: `src/northtown_app.hpp`, `src/northtown_app.cpp`, `src/main.cpp`
- Create: `tests/test_robot_routing.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `robot_entry`, `content_db::find_robot`, `content_db::load_robots` (Task 5), `make_asset_image` (Task 11), `paths::robot_prefix` (Task 2).
- Produces: `class robot_page : public Wt::WContainerWidget` with `robot_page(const robot_entry&, media_db&)`; `namespace robots` with `std::string legacy_redirect(const std::string& slug)` returning the modern slug for a retired GoDaddy path, or empty.

- [ ] **Step 1: Write the failing test**

`tests/test_robot_routing.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "pages/robot_page.hpp"

TEST_CASE("retired GoDaddy robot paths map to their modern slugs")
{
	// These URLs are indexed and linked from elsewhere; they must redirect
	// rather than 404 when the site changes hands.
	REQUIRE(robots::legacy_redirect("tim-v2-19-1") == "tim-v2-2019");
	REQUIRE(robots::legacy_redirect("robbie-14") == "robbie-2014");
	REQUIRE(robots::legacy_redirect("louis-the-xvi-v-24-1") == "louis-the-xvi-v-2024");
	REQUIRE(robots::legacy_redirect("unnamed-robot-25-1") == "unnamed-robot-2025");
	REQUIRE(robots::legacy_redirect("heckroot-copperbot-20") == "heckroot-copperbot-2020");
}

TEST_CASE("unknown paths have no legacy mapping")
{
	REQUIRE(robots::legacy_redirect("frc").empty());
	REQUIRE(robots::legacy_redirect("").empty());
	REQUIRE(robots::legacy_redirect("robbie-2014").empty());
}

TEST_CASE("every retired path maps to a distinct modern slug")
{
	const std::vector<std::string> legacy{
	  "robbie-14",        "guido-15",         "tim-16",           "dennis-copperbottom-17",
	  "king-scott-18",    "tim-v2-19-1",      "heckroot-copperbot-20", "ritter-critter-22",
	  "win-nguyen-23-1",  "louis-the-xvi-v-24-1", "unnamed-robot-25-1"};

	std::vector<std::string> modern;
	for(const auto& path: legacy)
	{
		const auto slug = robots::legacy_redirect(path);
		REQUIRE_FALSE(slug.empty());
		modern.push_back(slug);
	}

	std::sort(modern.begin(), modern.end());
	REQUIRE(std::unique(modern.begin(), modern.end()) == modern.end());
	REQUIRE(modern.size() == 11);
}

TEST_CASE("the mounted redirect table and the lookup agree, because they are one table")
{
	// main() mounts a 301 for every entry in legacy_redirects(); the tests above
	// exercise legacy_redirect(). If those were two separate literal tables they
	// could drift — a slug fixed in one and missed in the other — and the drift
	// would be invisible, because only the lookup is tested while only the
	// mounted table is served. This pins them together.
	const auto& table = robots::legacy_redirects();
	REQUIRE(table.size() == 11);

	for(const auto& [legacy, modern]: table)
	{
		REQUIRE(robots::legacy_redirect(legacy) == modern);
	}
}
```

Add `#include <algorithm>` and `#include <vector>` at the top.

- [ ] **Step 2: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_robot_routing — legacy slug redirects
add_executable(test_robot_routing test_robot_routing.cpp
  ${CMAKE_SOURCE_DIR}/src/pages/robot_page.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_robot_routing PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_robot_routing PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 PkgConfig::CMARK)
catch_discover_tests(test_robot_routing)
```

- [ ] **Step 3: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_robot_routing`
Expected: FAIL — `pages/robot_page.hpp` does not exist.

- [ ] **Step 4: Write `src/pages/robot_page.hpp`**

```cpp
#pragma once

#include <Wt/WContainerWidget.h>

#include <string>
#include <utility>
#include <vector>

#include "content/robot.hpp"
#include "media/media_db.hpp"

namespace robots
{
	// Map a retired GoDaddy path segment to its modern slug, or "" if there is
	// no mapping.
	std::string legacy_redirect(const std::string& legacy_slug);

	// The whole table, so main() can mount a 301 at each retired path. Pairs are
	// (retired path segment, modern slug).
	const std::vector<std::pair<std::string, std::string>>& legacy_redirects();
} // namespace robots

// One template for all 11 robots. Adding the 2026 robot is a fixture entry.
class robot_page: public Wt::WContainerWidget
{
public:
	robot_page(const robot_entry& robot, media_db& media);
};
```

- [ ] **Step 5: Write `src/pages/robot_page.cpp`**

```cpp
#include "robot_page.hpp"

#include <Wt/WText.h>

#include <array>
#include <utility>

#include "content/markdown.hpp"
#include "widgets/asset_image.hpp"

namespace
{
	void add_prose(Wt::WContainerWidget* parent, const std::string& heading, const std::string& markdown)
	{
		if(markdown.empty())
		{
			return;
		}

		auto* const h = parent->addNew<Wt::WText>(heading);
		h->setInline(false);
		h->setHtmlTagName("h2");

		auto* const body = parent->addNew<Wt::WText>(content::markdown_to_html(markdown), Wt::TextFormat::XHTML);
		body->setInline(false);
		body->setStyleClass("prose");
	}
} // namespace

namespace robots
{
	const std::vector<std::pair<std::string, std::string>>& legacy_redirects()
	{
		// The single source of truth for retired -> modern slugs. main() mounts a
		// 301 for each entry, and legacy_redirect() below searches this same
		// table — one table, so the mounted redirects and the tested lookup can
		// never drift apart.
		static const std::vector<std::pair<std::string, std::string>> table{
		  {"robbie-14", "robbie-2014"},
		  {"guido-15", "guido-2015"},
		  {"tim-16", "tim-2016"},
		  {"dennis-copperbottom-17", "dennis-copperbottom-2017"},
		  {"king-scott-18", "king-scott-2018"},
		  {"tim-v2-19-1", "tim-v2-2019"},
		  {"heckroot-copperbot-20", "heckroot-copperbot-2020"},
		  {"ritter-critter-22", "ritter-critter-2022"},
		  {"win-nguyen-23-1", "win-nguyen-2023"},
		  {"louis-the-xvi-v-24-1", "louis-the-xvi-v-2024"},
		  {"unnamed-robot-25-1", "unnamed-robot-2025"},
		};
		return table;
	}

	std::string legacy_redirect(const std::string& legacy_slug)
	{
		for(const auto& [legacy, modern]: legacy_redirects())
		{
			if(legacy_slug == legacy)
			{
				return modern;
			}
		}
		return {};
	}
} // namespace robots

robot_page::robot_page(const robot_entry& robot, media_db& media)
{
	setStyleClass("section section-robot");

	auto* const heading = addNew<Wt::WText>(robot.name + " (" + std::to_string(robot.year) + ")");
	heading->setInline(false);
	heading->setHtmlTagName("h1");

	if(!robot.season.empty())
	{
		auto* const season = addNew<Wt::WText>(robot.season);
		season->setInline(false);
		season->setStyleClass("robot-season");
	}

	if(!robot.hero_asset_key.empty())
	{
		addWidget(make_asset_image(media, robot.hero_asset_key));
	}

	add_prose(this, "About", robot.description);
	add_prose(this, "Specifications", robot.specs);
	add_prose(this, "Awards", robot.awards);

	// Gallery images come from media_item rows in the album named for the
	// robot's slug, so no image reference lives in tier 1.
	const auto album = media.load_album(robot.slug);
	if(!album.empty())
	{
		auto* const gallery_heading = addNew<Wt::WText>("Gallery");
		gallery_heading->setInline(false);
		gallery_heading->setHtmlTagName("h2");

		auto* const grid = addNew<Wt::WContainerWidget>();
		grid->setStyleClass("gallery-grid");

		for(const auto& item: album)
		{
			auto* const figure = grid->addNew<Wt::WContainerWidget>();
			figure->setHtmlTagName("figure");
			figure->addWidget(make_asset_image(media, item.asset_key));

			if(!item.caption.empty())
			{
				auto* const caption = figure->addNew<Wt::WText>(item.caption);
				caption->setInline(false);
				caption->setHtmlTagName("figcaption");
			}
		}
	}
}
```

- [ ] **Step 6: Run the test to verify it passes**

Run: `cmake --build build -j --target test_robot_routing && ./build/tests/test_robot_routing`
Expected: PASS, all three test cases.

- [ ] **Step 7: Route robots in `northtown_app`**

In `src/northtown_app.hpp`, add to the private section:

```cpp
	void show_robot(const robot_entry& robot);
	bool try_robot_path(const std::string& path);
```

In `src/northtown_app.cpp`, add `#include "pages/robot_page.hpp"` and `#include "paths.hpp"`, then insert the robot check at the top of `handle_path`, immediately after `m_shell->content()->clear();`:

```cpp
	if(try_robot_path(path))
	{
		return;
	}
```

and append:

```cpp
bool northtown_app::try_robot_path(const std::string& path)
{
	// Retired GoDaddy paths are NOT handled here. setInternalPath() only rewrites
	// the path inside the running session — it emits no Location header and no
	// 3xx status, so the old URL would answer 200 with the new page's content.
	// That is duplicate content, not a redirect, and it is worse for the indexed
	// URLs than a 404 would be. main() mounts a real 301 resource at each retired
	// path instead, so the redirect happens before a session is ever created.

	if(!path.starts_with(paths::robot_prefix))
	{
		return false;
	}

	const auto slug  = path.substr(paths::robot_prefix.size());
	const auto robot = m_content->find_robot(slug);
	if(!robot.has_value())
	{
		show_not_found();
		return true;
	}

	show_robot(*robot);
	return true;
}

void northtown_app::show_robot(const robot_entry& robot)
{
	setTitle(robot.name + " | Northtown Robotics");
	m_shell->set_active("");
	m_shell->content()->addNew<robot_page>(robot, *m_media);
}
```

- [ ] **Step 7b: Write `src/pages/permanent_redirect.hpp` and `.cpp`**

`permanent_redirect.hpp`:

```cpp
#pragma once

#include <Wt/WResource.h>

#include <string>

// Emits a real HTTP 301 for a retired URL.
//
// This exists because WApplication::setInternalPath() does NOT redirect: it
// rewrites the path inside an already-running session, emitting no Location
// header and no 3xx status, so the old URL answers 200 with the new page's
// content. Wt's own post-redirect-get path cannot help either — changeInternalPath
// sets renderedInternalPath_ and newInternalPath_ equal in one statement, and the
// redirect branch is gated on them differing.
//
// Mounted as a server resource, this runs before any session is created, so a
// crawler following a retired URL sees the redirect rather than duplicate content.
class permanent_redirect: public Wt::WResource
{
public:
	explicit permanent_redirect(std::string target);
	~permanent_redirect() override;

protected:
	void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;

private:
	std::string m_target;
};
```

`permanent_redirect.cpp`:

```cpp
#include "permanent_redirect.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>

#include <utility>

permanent_redirect::permanent_redirect(std::string target)
    : m_target{std::move(target)}
{
}

permanent_redirect::~permanent_redirect()
{
	beingDeleted();
}

void permanent_redirect::handleRequest(const Wt::Http::Request& /*request*/, Wt::Http::Response& response)
{
	response.setStatus(301);
	response.addHeader("Location", m_target);
	// A permanent move is safe to cache, and caching it keeps the retired URLs
	// from costing a round trip forever.
	response.addHeader("Cache-Control", "public, max-age=86400");
}
```

- [ ] **Step 7c: Mount one at each retired path in `src/main.cpp`**

Add `#include "pages/permanent_redirect.hpp"` and `#include "pages/robot_page.hpp"`, then,
alongside the existing `media_resource` mount:

```cpp
		// Retired GoDaddy URLs are indexed. Serving the new content under the old
		// path would be duplicate content; these emit a real 301 instead, before
		// any session exists.
		std::vector<std::shared_ptr<permanent_redirect>> legacy_mounts;
		for(const auto& [legacy, modern]: robots::legacy_redirects())
		{
			auto resource = std::make_shared<permanent_redirect>(std::string{paths::robot_prefix} + modern);
			server.addResource(resource, "/" + legacy);
			legacy_mounts.push_back(std::move(resource));
		}
```

`legacy_mounts` must stay in scope for the lifetime of `server.run()`, exactly like
`media_serving`.

- [ ] **Step 8: Add a robots index section**

Add a `"cards"` section to the FRC page in `content/pages.json` whose Markdown body is a list linking each robot:

```markdown
- [Unnamed Robot (2025)](/robots/unnamed-robot-2025)
- [Louis The XVI.V (2024)](/robots/louis-the-xvi-v-2024)
- [Win-Nguyen (2023)](/robots/win-nguyen-2023)
- [Ritter Critter (2022)](/robots/ritter-critter-2022)
- [Heckroot Copperbot (2020)](/robots/heckroot-copperbot-2020)
- [Tim V2 (2019)](/robots/tim-v2-2019)
- [King Scott (2018)](/robots/king-scott-2018)
- [Dennis Copperbottom (2017)](/robots/dennis-copperbottom-2017)
- [Tim (2016)](/robots/tim-2016)
- [Guido (2015)](/robots/guido-2015)
- [Robbie (2014)](/robots/robbie-2014)
```

- [ ] **Step 9: Verify robot routing end to end**

```bash
rm -f /tmp/ntr-dev/northtown.db && cp -r content /tmp/ntr-dev/content
cmake --build build -j
./build/northtown --approot /tmp/ntr-dev --docroot "build/resources;/css,/js,/fonts" \
  --media-dir "$PWD/media" --http-address 127.0.0.1 --http-port 9110 \
  --config wt_config.template.xml &
sleep 2
curl -s http://127.0.0.1:9110/robots/robbie-2014 | grep -q "Robbie" && echo "ROBOT PAGE OK"
curl -s -o /dev/null -w "ROBOT 404 STATUS: %{http_code}\n" http://127.0.0.1:9110/robots/no-such-robot

# The retired URL must answer with a REAL 301, not 200-with-the-new-content.
# Check the status line and the Location header, not the body — a body check
# passes either way and is exactly how this defect survived its first review.
curl -s -D - -o /dev/null http://127.0.0.1:9110/tim-v2-19-1 | grep -iE "^HTTP/|^Location:"

# And a real page still 200s after a 404 in the same session.
curl -s -o /dev/null -c /tmp/ntr-jar http://127.0.0.1:9110/nope
curl -s -o /dev/null -b /tmp/ntr-jar -w "ROBOT AFTER 404: %{http_code}\n" http://127.0.0.1:9110/robots/tim-2016
kill %1
```

Expected: `ROBOT PAGE OK`; `ROBOT 404 STATUS: 404`; `HTTP/1.1 301 Moved Permanently` with `Location: /robots/tim-v2-2019`; `ROBOT AFTER 404: 200`.

- [ ] **Step 10: Commit**

```bash
git add src content tests/test_robot_routing.cpp tests/CMakeLists.txt
git commit -m "feat: render all 11 robot pages from one template with legacy redirects"
```

---

## Task 16: Schedule and upcoming-events sections

Two views over one `Event` table. They are not separate data, which is why `/upcoming-events` can become a redirect to `/schedule` later without migrating anything.

**Files:**
- Create: `src/widgets/schedule_section.hpp`, `src/widgets/schedule_section.cpp`
- Modify: `src/widgets/section_renderers.cpp`, `src/northtown_app.hpp`, `src/northtown_app.cpp`
- Modify: `resources/scss/_sections.scss`
- Modify: `content/pages.json`

**Interfaces:**
- Consumes: `content_db::load_upcoming_events`, `content_db::load_events_by_season` (Task 5).
- Produces: `std::unique_ptr<Wt::WWidget> make_schedule_section(const section_entry&, content_db&)` handling section types `"schedule"` and `"upcoming"`. `render_section` gains a `content_db&` parameter.

- [ ] **Step 1: Write `src/widgets/schedule_section.hpp`**

```cpp
#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "content/content_db.hpp"
#include "content/page.hpp"

// Renders section types "schedule" and "upcoming".
//
//   "upcoming" — future events only, soonest first, as a flat list.
//   "schedule" — every event grouped by season, newest season first.
//
// Both read the same event table; they differ only in filter and grouping.
std::unique_ptr<Wt::WWidget> make_schedule_section(const section_entry& section, content_db& content);
```

- [ ] **Step 2: Write `src/widgets/schedule_section.cpp`**

```cpp
#include "schedule_section.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WDateTime.h>
#include <Wt/WText.h>

namespace
{
	// title_tag varies by caller because heading levels must not skip and must
	// not repeat a level for different things: "upcoming" nests event titles
	// directly under the section h2, so they are h3; "schedule" nests them
	// under a season h3, so they are h4.
	void add_event_list(Wt::WContainerWidget*           parent,
	                    const std::vector<event_entry>& events,
	                    const char*                     title_tag)
	{
		auto* const list = parent->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("event-list");

		for(const auto& event: events)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("event");

			// <time> with a machine-readable datetime, so the date is available
			// to assistive technology and to anything parsing the page.
			auto* const when = item->addNew<Wt::WText>(event.starts_at.toString("dddd, MMMM d, yyyy"));
			when->setInline(true);
			when->setHtmlTagName("time");
			when->setAttributeValue("datetime", event.starts_at.toString("yyyy-MM-dd").toUTF8());
			when->setStyleClass("event-date");

			auto* const title = item->addNew<Wt::WText>(event.title);
			title->setInline(false);
			title->setHtmlTagName(title_tag);

			if(!event.location.empty())
			{
				auto* const where = item->addNew<Wt::WText>(event.location);
				where->setInline(false);
				where->setStyleClass("event-location");
			}

			if(!event.description.empty())
			{
				auto* const description = item->addNew<Wt::WText>(event.description);
				description->setInline(false);
			}
		}
	}

	void add_empty_state(Wt::WContainerWidget* parent, const std::string& message)
	{
		auto* const text = parent->addNew<Wt::WText>(message);
		text->setInline(false);
		text->setStyleClass("empty-state");
	}
} // namespace

std::unique_ptr<Wt::WWidget> make_schedule_section(const section_entry& section, content_db& content)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-schedule");

	if(!section.heading.empty())
	{
		auto* const heading = container->addNew<Wt::WText>(section.heading);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	if(section.type == "upcoming")
	{
		const auto events = content.load_upcoming_events(Wt::WDateTime::currentDateTime());
		if(events.empty())
		{
			add_empty_state(container.get(), "No upcoming events are scheduled right now. Check back soon.");
		}
		else
		{
			// Section heading is h2, so event titles are h3.
			add_event_list(container.get(), events, "h3");
		}
		return container;
	}

	const auto seasons = content.load_events_by_season();
	if(seasons.empty())
	{
		add_empty_state(container.get(), "The season schedule has not been published yet.");
		return container;
	}

	for(const auto& [season, events]: seasons)
	{
		auto* const season_heading = container->addNew<Wt::WText>(std::to_string(season) + " Season");
		season_heading->setInline(false);
		season_heading->setHtmlTagName("h3");

		// Season heading is h3, so event titles nested under it are h4.
		add_event_list(container.get(), events, "h4");
	}
	return container;
}
```

The heading chain is h1 (page title) → h2 (section heading) → h3 (season) → h4 (event title) on `/schedule`, and h1 → h2 → h3 (event title) on `/upcoming-events`. Neither skips a level, which the `heading levels never skip` spec in Task 20 verifies and axe would otherwise flag.

- [ ] **Step 3: Thread `content_db` through the section factory**

In `src/widgets/section_renderers.hpp`, change the signature and add the include:

```cpp
#include "content/content_db.hpp"

std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, content_db& content, media_db& media);
```

In `src/widgets/section_renderers.cpp`, add `#include "schedule_section.hpp"`, update the definition to match, and add before the unknown-type fallback:

```cpp
	if(section.type == "schedule" || section.type == "upcoming")
	{
		return make_schedule_section(section, content);
	}
```

In `src/pages/content_page.cpp`, update the call:

```cpp
		if(auto widget = render_section(section, content, media); widget)
```

- [ ] **Step 4: Add the styles**

Append to `resources/scss/_sections.scss`:

```scss
.event-list {
  list-style: none;
  margin: 0 0 v.$space-lg;
  padding: 0;
}

.event {
  padding: v.$space-md 0;
  border-bottom: 1px solid v.$purple-pale;
}

.event-date {
  display: block;
  font-weight: 700;
  color: v.$text-link;
}

.event-location {
  color: v.$text-muted;
}

.empty-state {
  color: v.$text-muted;
  font-style: italic;
}
```

- [ ] **Step 5: Add the pages to `content/pages.json`**

Add `upcoming-events` with a single `{"type": "upcoming", "heading": "Upcoming Events"}` section, `published: true`, `nav_order: 7`.

Add `schedule` with a single `{"type": "schedule", "heading": "Season Schedule"}` section, `nav_label: "Schedule"`, `nav_order: 7`, and **`published: false`** — it ships dark until the team decides it supersedes Upcoming Events.

- [ ] **Step 6: Verify both views**

```bash
rm -f /tmp/ntr-dev/northtown.db && cp -r content /tmp/ntr-dev/content
cmake --build build -j
./build/northtown --approot /tmp/ntr-dev --docroot "build/resources;/css,/js,/fonts" \
  --media-dir "$PWD/media" --http-address 127.0.0.1 --http-port 9110 \
  --config wt_config.template.xml &
sleep 2
curl -s http://127.0.0.1:9110/upcoming-events | grep -q "Upcoming Events" && echo "UPCOMING OK"
curl -s http://127.0.0.1:9110/schedule | grep -q "Page not found" && echo "SCHEDULE CORRECTLY DARK"
kill %1
```

Expected: `UPCOMING OK`, `SCHEDULE CORRECTLY DARK`. The second confirms `published: false` gates routing, not just navigation.

- [ ] **Step 6b: Write `tests/test_schedule_section.cpp`**

Without this the heading logic is verified by nothing. `content/events.json` holds an empty
array, so at runtime both views only ever reach their empty state — `add_event_list` never
executes, the season heading never renders, and the h3-vs-h4 distinction this task exists to
get right is dead code. Swapping the two tags would compile, pass every test, pass the
contrast gate, and serve HTTP 200. Task 20's axe run does not save it either: it crawls the
same empty fixtures.

```cpp
#include <catch2/catch_test_macros.hpp>

#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WText.h>
#include <Wt/WTime.h>

#include <string>
#include <vector>

#include "widgets/schedule_section.hpp"

namespace
{
	// Walk the widget tree and collect every heading in DOM order, as
	// "<tag>=<text>". Heading ORDER is the property under test, so a flat
	// ordered list is exactly the right shape to assert against.
	void collect_headings(Wt::WWidget* widget, std::vector<std::string>& out)
	{
		if(auto* const text = dynamic_cast<Wt::WText*>(widget))
		{
			const auto tag = text->htmlTagName();
			if(tag.size() == 2 && tag[0] == 'h')
			{
				out.push_back(tag + "=" + text->text().toUTF8());
			}
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect_headings(container->widget(i), out);
			}
		}
	}

	std::vector<std::string> headings_for(const std::string& type, content_db& db)
	{
		section_entry section;
		section.type    = type;
		section.heading = "Heading";

		const auto               widget = make_schedule_section(section, db);
		std::vector<std::string> out;
		collect_headings(widget.get(), out);
		return out;
	}

	void seed_events(content_db& db)
	{
		const auto add = [&db](const char* title, int year, int month, int day, int season)
		{
			event_entry e;
			e.title     = title;
			// Far future, so load_upcoming_events includes them no matter when
			// this suite runs.
			e.starts_at = Wt::WDateTime{Wt::WDate{year, month, day}, Wt::WTime{9, 0}};
			e.ends_at   = e.starts_at.addSecs(3600);
			e.season    = season;
			e.kind      = "competition";
			db.add_event(e);
		};

		add("Kickoff", 2099, 1, 10, 2099);
		add("Regional", 2099, 3, 14, 2099);
		add("Old Regional", 2098, 3, 14, 2098);
	}
} // namespace

TEST_CASE("the upcoming view nests event titles directly under the section heading")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_events(db);

	// h1 (page title) -> h2 (section) -> h3 (event). No level skipped, and no
	// level used for two different things.
	REQUIRE(headings_for("upcoming", db)
	        == std::vector<std::string>{"h2=Heading", "h3=Old Regional", "h3=Kickoff", "h3=Regional"});
}

TEST_CASE("the schedule view nests event titles one level deeper, under the season")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	seed_events(db);

	// h1 -> h2 (section) -> h3 (season) -> h4 (event). Seasons newest first,
	// events chronological within a season.
	REQUIRE(headings_for("schedule", db)
	        == std::vector<std::string>{"h2=Heading",
	                                    "h3=2099 Season",
	                                    "h4=Kickoff",
	                                    "h4=Regional",
	                                    "h3=2098 Season",
	                                    "h4=Old Regional"});
}

TEST_CASE("both views render their empty state with the section heading intact")
{
	// The current fixtures have no events at all, so this is what the live site
	// actually renders today. A section that emitted nothing would leave a page
	// with a title and no content.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};

	REQUIRE(headings_for("upcoming", db) == std::vector<std::string>{"h2=Heading"});
	REQUIRE(headings_for("schedule", db) == std::vector<std::string>{"h2=Heading"});
}
```

Add the target to `tests/CMakeLists.txt`:

```cmake
# test_schedule_section — heading levels in the two event views
add_executable(test_schedule_section test_schedule_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/schedule_section.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_schedule_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_schedule_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_schedule_section)
```

- [ ] **Step 7: Run the suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src resources content
git commit -m "feat: add schedule and upcoming-events views over the event table"
```

---

## Task 17: Alumni and staff sections

**Files:**
- Create: `src/widgets/alumni_section.hpp`, `src/widgets/alumni_section.cpp`
- Create: `src/widgets/staff_section.hpp`, `src/widgets/staff_section.cpp`
- Modify: `src/media/asset.hpp` (add `staff_entry` / `staff_record`)
- Modify: `src/media/media_db.hpp`, `src/media/media_db.cpp` (add `upsert_staff`, `load_staff`)
- Modify: `src/media/media_scanner.cpp` (read a `"staff"` array)
- Modify: `src/widgets/section_renderers.cpp`
- Modify: `resources/scss/_sections.scss`
- Modify: `content/pages.json`
- Modify: `tests/test_media_scanner.cpp`

**Interfaces:**
- Consumes: `media_db::load_alumni` (Task 6), `make_asset_image` (Task 11).
- Produces: `std::unique_ptr<Wt::WWidget> make_alumni_section(const section_entry&, media_db&)` handling section type `"alumni"`, and `std::unique_ptr<Wt::WWidget> make_staff_section(const section_entry&, media_db&)` handling section type `"staff"`.
- `struct staff_entry { long long id; std::string name, role, email; int ordinal; bool published; }`, mirroring `alumni_entry`. `media_db` gains `void upsert_staff(const staff_entry&)` (upsert keyed on `name`) and `std::vector<staff_entry> load_staff(bool published_only)` ordered by `ordinal, name`. `media::scan` reads a `"staff"` array using the same `array_field` / `object_element` type guards as the others, rejecting an entry with an empty name.

Both sections name real people, so both read from `media_db` and never from a fixture.

Staff contacts arrived here by a specific route worth recording: Task 14's extraction
transcribed two coaches and their school email addresses out of the live FRC page straight
into `content/pages.json`. That contradicts the rule this project already set — text
identifying a person stays out of git, which is why alumni are tier 2 in the first place.
Committing them would put two real people's names and work addresses permanently into
history, and a coach leaving the program should be a manifest edit rather than a history
rewrite.

The team's role address (`northtownrobotics@gmail.com`) stays in tier 1: it identifies an
organisation, not a person.

The staff renderer emits each person as a name, a role, and a `mailto:` link inside the same
card grid the alumni section uses. `published: false` omits an entry, giving per-person
opt-out.

- [ ] **Step 1: Write `src/widgets/alumni_section.hpp`**

```cpp
#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "content/page.hpp"
#include "media/media_db.hpp"

// Renders section type "alumni" from the tier 2 store.
//
// Alumni entries name real individuals, so they are provisioned with the media
// manifest and never committed. Only published entries are rendered, which
// gives per-person opt-in rather than all-or-nothing.
std::unique_ptr<Wt::WWidget> make_alumni_section(const section_entry& section, media_db& media);
```

- [ ] **Step 2: Write `src/widgets/alumni_section.cpp`**

```cpp
#include "alumni_section.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include "asset_image.hpp"

std::unique_ptr<Wt::WWidget> make_alumni_section(const section_entry& section, media_db& media)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-alumni");

	if(!section.heading.empty())
	{
		auto* const heading = container->addNew<Wt::WText>(section.heading);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	// published_only: an entry is shown only with that person's consent.
	const auto people = media.load_alumni(true);
	if(people.empty())
	{
		auto* const empty = container->addNew<Wt::WText>("Our alumni list is being put together. Check back soon.");
		empty->setInline(false);
		empty->setStyleClass("empty-state");
		return container;
	}

	auto* const grid = container->addNew<Wt::WContainerWidget>();
	grid->setStyleClass("alumni-grid");

	for(const auto& person: people)
	{
		auto* const card = grid->addNew<Wt::WContainerWidget>();
		card->setStyleClass("alumni-card");

		if(!person.asset_key.empty())
		{
			card->addWidget(make_asset_image(media, person.asset_key));
		}

		auto* const name = card->addNew<Wt::WText>(person.name);
		name->setInline(false);
		name->setHtmlTagName("h3");

		if(person.grad_year > 0)
		{
			auto* const year = card->addNew<Wt::WText>("Class of " + std::to_string(person.grad_year));
			year->setInline(false);
			year->setStyleClass("alumni-year");
		}

		if(!person.team_role.empty())
		{
			auto* const role = card->addNew<Wt::WText>(person.team_role);
			role->setInline(false);
			role->setStyleClass("alumni-role");
		}

		if(!person.note.empty())
		{
			auto* const note = card->addNew<Wt::WText>(person.note);
			note->setInline(false);
		}
	}

	return container;
}
```

- [ ] **Step 3: Register the type**

In `src/widgets/section_renderers.cpp`, add `#include "alumni_section.hpp"` and, before the unknown-type fallback:

```cpp
	if(section.type == "alumni")
	{
		return make_alumni_section(section, media);
	}
```

- [ ] **Step 4: Add the styles**

Append to `resources/scss/_sections.scss`:

```scss
.alumni-grid {
  display: grid;
  grid-template-columns: repeat(auto-fill, minmax(14rem, 1fr));
  gap: v.$space-lg;
}

.alumni-card {
  padding: v.$space-md;
  background: v.$surface;
  color: v.$text-body-surface;
  border-top: 4px solid v.$brand-purple;
}

.alumni-card h3 {
  margin-bottom: v.$space-xs;
}

.alumni-year,
.alumni-role {
  color: v.$text-muted;
  font-size: 0.9375rem;
}
```

- [ ] **Step 5: Add the page**

In `content/pages.json`, add `alumni` with `nav_label: "Alumni"`, `nav_order: 8`, **`published: false`**, and one section `{"type": "alumni", "heading": "Team Alumni"}`.

It ships dark. The team has to supply the list, and every entry needs the same consent consideration as a photograph.

- [ ] **Step 6: Verify, then commit**

```bash
cmake --build build -j && ctest --test-dir build --output-on-failure
git add src resources content
git commit -m "feat: add alumni section reading from the tier 2 store"
```

---

- [ ] **Step 8: Key staff upserts on (name, role), and reject duplicates**

`upsert_staff` keyed on `name` alone silently merges two entries that share a name —
overwriting `role`, `email`, and, critically, `published`. Since `published: false` is a
person's binding opt-out, a same-name collision is the one way an unrelated manifest entry
could silently republish someone who asked not to appear. `alumni` already keys on
`(name, grad_year)` for the same reason.

In `src/media/media_db.cpp`, change the lookup to:

```cpp
	auto existing =
	  m_dbo.find<staff_record>().where("name = ? and role = ?").bind(e.name).bind(e.role).resultValue();
	if(!existing)
	{
		auto r   = std::make_unique<staff_record>();
		r->name  = e.name;
		r->role  = e.role;
		existing = m_dbo.add(std::move(r));
	}
```

Then in `media_scanner.cpp`'s staff loop, detect a duplicate within the manifest itself and
report it rather than merging silently. Track the pairs already seen:

```cpp
			std::set<std::pair<std::string, std::string>> seen_staff;
```

and before the upsert:

```cpp
				if(!seen_staff.insert({e.name, e.role}).second)
				{
					result.errors.push_back("media: duplicate staff entry '" + e.name + "' / '" + e.role
					                        + "' — the later entry would silently overwrite the earlier "
					                          "one, including its published flag");
					continue;
				}
```

Add `#include <set>` and `#include <utility>`.

- [ ] **Step 9: Pin role, ordering, and the mailto link, not just the headings**

The existing widget tests walk only `<h*>` tags, so deleting the role block or reversing the
sort order leaves every test green — both confirmed by mutation testing. Collect the full
content in DOM order instead.

In `tests/test_staff_section.cpp`, add:

```cpp
namespace
{
	// Every WText and every WAnchor href, in DOM order. Headings alone are not
	// enough: role and ordering are plain text, so a heading-only walk cannot
	// see them being dropped or reordered.
	void collect_content(Wt::WWidget* widget, std::vector<std::string>& out)
	{
		if(auto* const anchor = dynamic_cast<Wt::WAnchor*>(widget))
		{
			out.push_back("href=" + anchor->link().url());
		}
		else if(auto* const text = dynamic_cast<Wt::WText*>(widget))
		{
			out.push_back(text->htmlTagName() + ":" + text->text().toUTF8());
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect_content(container->widget(i), out);
			}
		}
	}
} // namespace

TEST_CASE("staff render in ordinal order, with role and a mailto link, honouring opt-out")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};

	const auto add = [&db](const char* name, const char* role, const char* email, int ordinal, bool published)
	{
		staff_entry s;
		s.name      = name;
		s.role      = role;
		s.email     = email;
		s.ordinal   = ordinal;
		s.published = published;
		db.upsert_staff(s);
	};

	// Inserted out of order deliberately, so the assertion pins the SORT rather
	// than insertion order.
	add("Second Person", "Assistant Coach", "b@example.org", 2, true);
	add("First Person", "Head Coach", "a@example.org", 1, true);
	add("Hidden Person", "Volunteer", "c@example.org", 3, false);

	section_entry section;
	section.type    = "staff";
	section.heading = "Coaches";

	const auto               widget = make_staff_section(section, db);
	std::vector<std::string> got;
	collect_content(widget.get(), got);

	// This single assertion pins four things at once: the role text renders, the
	// ordinal sort is applied, the email becomes a mailto link, and the
	// unpublished person is absent.
	REQUIRE(got
	        == std::vector<std::string>{"h2:Coaches",
	                                    "h3:First Person",
	                                    "div:Head Coach",
	                                    "href=mailto:a@example.org",
	                                    "span:a@example.org",
	                                    "h3:Second Person",
	                                    "div:Assistant Coach",
	                                    "href=mailto:b@example.org",
	                                    "span:b@example.org"});
}
```

Add `#include <Wt/WAnchor.h>`, `#include <string>` and `#include <vector>`.

- [ ] **Step 10: Add the duplicate-staff and non-object-element scanner tests**

In `tests/test_media_scanner.cpp`:

```cpp
TEST_CASE("a duplicate staff entry is reported rather than silently merged")
{
	// Silent merge would let a later entry overwrite an earlier one's published
	// flag — republishing someone who opted out.
	const auto dir = make_media_dir("dupstaff");
	write_file(dir / "manifest.json", R"({
	  "staff": [
	    {"name":"A. Coach","role":"Head Coach","email":"a@example.org","ordinal":1,"published":false},
	    {"name":"A. Coach","role":"Head Coach","email":"a@example.org","ordinal":1,"published":true}
	  ]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.staff_upserted == 1);
	REQUIRE_FALSE(result.errors.empty());
	// The first entry wins, so the opt-out stands.
	REQUIRE(db.load_staff(true).empty());
}

TEST_CASE("a non-object entry in the staff array is rejected without throwing")
{
	const auto dir = make_media_dir("staffelem");
	write_file(dir / "manifest.json", R"({"staff": [42]})");

	media_db db{":memory:"};
	REQUIRE_NOTHROW(media::scan(db, dir));
	REQUIRE_FALSE(media::scan(db, dir).errors.empty());
}
```

- [ ] **Step 11: Pin the SQL-level staff key directly**

The duplicate-staff scanner test does not actually exercise `upsert_staff`'s key: the
scanner's `seen_staff` set intercepts the duplicate before `upsert_staff` is called a second
time. Mutation testing confirmed it — reverting the lookup to `name` alone leaves the whole
suite green.

That gap matters because `seen_staff` is per-scan. Across a server restart, or two manifest
edits, the SQL key is the only thing keeping two same-named people apart — and merging them
overwrites `published`, which is the opt-out.

Create `tests/test_media_db.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "media/media_db.hpp"

namespace
{
	staff_entry make_staff(const std::string& name, const std::string& role, bool published)
	{
		staff_entry s;
		s.name      = name;
		s.role      = role;
		s.email     = name + "@example.org";
		s.ordinal   = 1;
		s.published = published;
		return s;
	}
} // namespace

TEST_CASE("two staff sharing a name but not a role are distinct records")
{
	// The scanner's per-manifest duplicate check cannot cover this: it is a fresh
	// set on every scan, so across a restart the SQL key is the only thing
	// keeping these two people apart.
	media_db db{":memory:"};

	db.upsert_staff(make_staff("A. Person", "Head Coach", true));
	db.upsert_staff(make_staff("A. Person", "Volunteer", false));

	const auto all = db.load_staff(false);
	REQUIRE(all.size() == 2);

	// And the opt-out on the second is independent of the first.
	const auto published = db.load_staff(true);
	REQUIRE(published.size() == 1);
	REQUIRE(published[0].role == "Head Coach");
}

TEST_CASE("re-upserting the same person updates rather than duplicating")
{
	media_db db{":memory:"};

	db.upsert_staff(make_staff("A. Person", "Head Coach", true));
	auto revised     = make_staff("A. Person", "Head Coach", false);
	revised.email    = "new@example.org";
	db.upsert_staff(revised);

	const auto all = db.load_staff(false);
	REQUIRE(all.size() == 1);
	REQUIRE(all[0].email == "new@example.org");
	// Withdrawing consent on a later scan must take effect.
	REQUIRE(db.load_staff(true).empty());
}

TEST_CASE("alumni keep their own (name, grad_year) identity")
{
	media_db db{":memory:"};

	alumni_entry first;
	first.name      = "A. Graduate";
	first.grad_year = 2020;
	first.published = true;
	db.upsert_alumni(first);

	alumni_entry second;
	second.name      = "A. Graduate";
	second.grad_year = 2024;
	second.published = false;
	db.upsert_alumni(second);

	REQUIRE(db.load_alumni(false).size() == 2);
	REQUIRE(db.load_alumni(true).size() == 1);
}
```

Add the target to `tests/CMakeLists.txt`:

```cmake
# test_media_db — identity keys that protect the per-person opt-out
add_executable(test_media_db test_media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_media_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_media_db)
```

## Task 18: Contact form abuse controls

Pure logic, no widgets and no database, so every control gets a test that proves it rejects. This is the only unauthenticated input surface in the whole sub-project.

**Files:**
- Create: `src/contact/contact.hpp`, `src/contact/contact_guard.hpp`, `src/contact/contact_guard.cpp`
- Create: `tests/test_contact_guard.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing.
- Produces:
  - `struct submission_input { std::string name, email, subject, body, honeypot, source_ip; long long form_rendered_at_ms, submitted_at_ms; }`
  - `struct limits { std::size_t max_name, max_email, max_subject, max_body; long long min_submit_ms; int max_per_ip_per_hour; }` with the defaults below
  - `enum class reject_reason { none, honeypot, too_fast, field_too_long, missing_required, bad_email, rate_limited }`
  - `reject_reason validate(const submission_input&, const limits&)`
  - `class rate_limiter` with `explicit rate_limiter(int max_per_hour)` and `bool allow(const std::string& ip, long long now_ms)`
  - `std::string_view message_for(reject_reason)`
  - Task 19 consumes all of it.

- [ ] **Step 1: Write the failing test**

`tests/test_contact_guard.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "contact/contact_guard.hpp"

namespace
{
	contact::submission_input valid_input()
	{
		contact::submission_input in;
		in.name                = "A. Parent";
		in.email               = "parent@example.com";
		in.subject             = "Joining the team";
		in.body                = "How does my student join?";
		in.form_rendered_at_ms = 1'000'000;
		in.submitted_at_ms     = 1'030'000; // 30 seconds later
		in.source_ip           = "203.0.113.10";
		return in;
	}
} // namespace

TEST_CASE("a well-formed submission is accepted")
{
	REQUIRE(contact::validate(valid_input(), contact::limits{}) == contact::reject_reason::none);
}

TEST_CASE("a filled honeypot is rejected")
{
	auto in     = valid_input();
	in.honeypot = "http://spam.example";
	REQUIRE(contact::validate(in, contact::limits{}) == contact::reject_reason::honeypot);
}

TEST_CASE("a submission faster than a human could type is rejected")
{
	auto in            = valid_input();
	in.submitted_at_ms = in.form_rendered_at_ms + 500;
	REQUIRE(contact::validate(in, contact::limits{}) == contact::reject_reason::too_fast);
}

TEST_CASE("a submission at exactly the minimum time is accepted")
{
	contact::limits lim;
	auto            in  = valid_input();
	in.submitted_at_ms  = in.form_rendered_at_ms + lim.min_submit_ms;
	REQUIRE(contact::validate(in, lim) == contact::reject_reason::none);
}

TEST_CASE("an oversized field is rejected")
{
	contact::limits lim;

	auto long_body = valid_input();
	long_body.body = std::string(lim.max_body + 1, 'x');
	REQUIRE(contact::validate(long_body, lim) == contact::reject_reason::field_too_long);

	auto long_name = valid_input();
	long_name.name = std::string(lim.max_name + 1, 'x');
	REQUIRE(contact::validate(long_name, lim) == contact::reject_reason::field_too_long);

	auto long_subject   = valid_input();
	long_subject.subject = std::string(lim.max_subject + 1, 'x');
	REQUIRE(contact::validate(long_subject, lim) == contact::reject_reason::field_too_long);
}

TEST_CASE("a field at exactly the limit is accepted")
{
	contact::limits lim;
	auto            in = valid_input();
	in.body            = std::string(lim.max_body, 'x');
	REQUIRE(contact::validate(in, lim) == contact::reject_reason::none);
}

TEST_CASE("missing required fields are rejected")
{
	for(const auto& mutate: {+[](contact::submission_input& in) { in.name.clear(); },
	                         +[](contact::submission_input& in) { in.email.clear(); },
	                         +[](contact::submission_input& in) { in.body.clear(); }})
	{
		auto in = valid_input();
		mutate(in);
		REQUIRE(contact::validate(in, contact::limits{}) == contact::reject_reason::missing_required);
	}
}

TEST_CASE("an empty subject is allowed")
{
	auto in = valid_input();
	in.subject.clear();
	REQUIRE(contact::validate(in, contact::limits{}) == contact::reject_reason::none);
}

TEST_CASE("an implausible email address is rejected")
{
	for(const auto* const bad: {"nope", "no-at-sign.example.com", "@example.com", "user@", "user@host"})
	{
		auto in  = valid_input();
		in.email = bad;
		REQUIRE(contact::validate(in, contact::limits{}) == contact::reject_reason::bad_email);
	}
}

TEST_CASE("the rate limiter allows up to the cap then refuses")
{
	contact::rate_limiter limiter{3};
	const long long       now = 1'000'000;

	REQUIRE(limiter.allow("203.0.113.10", now));
	REQUIRE(limiter.allow("203.0.113.10", now + 1'000));
	REQUIRE(limiter.allow("203.0.113.10", now + 2'000));
	REQUIRE_FALSE(limiter.allow("203.0.113.10", now + 3'000));
}

TEST_CASE("the rate limiter tracks addresses independently")
{
	contact::rate_limiter limiter{1};
	const long long       now = 1'000'000;

	REQUIRE(limiter.allow("203.0.113.10", now));
	REQUIRE_FALSE(limiter.allow("203.0.113.10", now));
	REQUIRE(limiter.allow("198.51.100.7", now));
}

TEST_CASE("the rate limiter forgets submissions older than an hour")
{
	contact::rate_limiter limiter{1};
	const long long       now       = 1'000'000;
	const long long       an_hour   = 60LL * 60LL * 1000LL;

	REQUIRE(limiter.allow("203.0.113.10", now));
	REQUIRE_FALSE(limiter.allow("203.0.113.10", now + an_hour - 1));
	REQUIRE(limiter.allow("203.0.113.10", now + an_hour + 1));
}

TEST_CASE("the rate limiter holds its cap under concurrent submissions")
{
	// Wt serves sessions from a thread pool, and one shared limiter sees every
	// visitor. Without synchronisation this races on the map and deque — UB, and
	// a silently wrong cap on the site's only unauthenticated surface.
	//
	// The assertion is exact, not approximate: whatever the interleaving, the
	// number of accepted submissions for one IP must equal the cap precisely.
	constexpr int         cap     = 5;
	constexpr int         threads = 8;
	constexpr int         each    = 25;
	contact::rate_limiter limiter{cap};

	std::atomic<int>         allowed{0};
	std::vector<std::thread> workers;
	workers.reserve(threads);

	for(int t = 0; t < threads; ++t)
	{
		workers.emplace_back(
		  [&limiter, &allowed]
		  {
			  for(int i = 0; i < each; ++i)
			  {
				  if(limiter.allow("203.0.113.10", 1'000'000))
				  {
					  allowed.fetch_add(1, std::memory_order_relaxed);
				  }
			  }
		  });
	}
	for(auto& worker: workers)
	{
		worker.join();
	}

	REQUIRE(allowed.load() == cap);
}

TEST_CASE("rejection messages never reveal which control fired")
{
	// Telling a spammer they tripped the honeypot teaches them to avoid it.
	const auto honeypot  = contact::message_for(contact::reject_reason::honeypot);
	const auto too_fast  = contact::message_for(contact::reject_reason::too_fast);
	const auto limited   = contact::message_for(contact::reject_reason::rate_limited);

	REQUIRE(honeypot == too_fast);
	REQUIRE(too_fast == limited);

	// Genuine user errors do say what to fix.
	REQUIRE(contact::message_for(contact::reject_reason::bad_email) != honeypot);
	REQUIRE(contact::message_for(contact::reject_reason::missing_required) != honeypot);
}
```

- [ ] **Step 2: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_contact_guard — abuse controls, no widgets or database involved.
# Threads::Threads is needed for the rate limiter's concurrency test.
find_package(Threads REQUIRED)
add_executable(test_contact_guard test_contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp)
target_include_directories(test_contact_guard PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_contact_guard PRIVATE Catch2::Catch2WithMain Threads::Threads)
catch_discover_tests(test_contact_guard)
```

- [ ] **Step 3: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_contact_guard`
Expected: FAIL — `contact/contact_guard.hpp` does not exist.

- [ ] **Step 4: Write `src/contact/contact.hpp`**

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// A message from the public contact form. This is the only untrusted content
// in the system: it is stored raw and escaped at render, and never passes
// through the Markdown path that trusted copy uses.
struct contact_submission_entry
{
	long long     id{0};
	std::string   name;
	std::string   email;
	std::string   subject;
	std::string   body;
	Wt::WDateTime received_at;
	std::string   source_ip;
	bool          handled{false};
};

struct contact_submission_record
{
	std::string   name;
	std::string   email;
	std::string   subject;
	std::string   body;
	Wt::WDateTime received_at;
	std::string   source_ip;
	bool          handled{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, name, "name");
		Wt::Dbo::field(a, email, "email");
		Wt::Dbo::field(a, subject, "subject");
		Wt::Dbo::field(a, body, "body");
		Wt::Dbo::field(a, received_at, "received_at");
		Wt::Dbo::field(a, source_ip, "source_ip");
		Wt::Dbo::field(a, handled, "handled");
	}
};
```

- [ ] **Step 5: Write `src/contact/contact_guard.hpp`**

```cpp
#pragma once

#include <cstddef>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace contact
{
	struct submission_input
	{
		std::string name;
		std::string email;
		std::string subject;
		std::string body;
		std::string honeypot; // must stay empty; hidden from sight and from AT
		std::string source_ip;
		long long   form_rendered_at_ms{0};
		long long   submitted_at_ms{0};
	};

	struct limits
	{
		std::size_t max_name{100};
		std::size_t max_email{254}; // RFC 5321 maximum path length
		std::size_t max_subject{200};
		std::size_t max_body{5000};
		long long   min_submit_ms{3000}; // faster than a human could type
		int         max_per_ip_per_hour{5};
	};

	enum class reject_reason
	{
		none,
		honeypot,
		too_fast,
		field_too_long,
		missing_required,
		bad_email,
		rate_limited
	};

	// Everything except the rate limit, which needs state.
	reject_reason validate(const submission_input& in, const limits& lim);

	// User-facing text. Abuse rejections share one generic message: naming the
	// control that fired teaches a spammer how to avoid it. Genuine user errors
	// say what to fix.
	std::string_view message_for(reject_reason reason);

	// Per-IP sliding window over the last hour. In-memory and per-process, which
	// is sufficient for this single-process deployment; a shared store becomes
	// necessary only if the site is ever run multi-process.
	//
	// Single-process is NOT single-threaded. Wt's built-in httpd serves
	// concurrent sessions from a thread pool, and one shared limiter instance
	// necessarily sees every visitor's submissions — so allow() is called from
	// multiple request threads at once and MUST synchronise. Without the lock,
	// two simultaneous submissions race on the map and deque, which is undefined
	// behaviour and would silently corrupt the only volume cap on the site's one
	// unauthenticated surface.
	class rate_limiter
	{
	public:
		explicit rate_limiter(int max_per_hour);

		// Records the attempt and reports whether it is within the cap.
		// Thread-safe.
		bool allow(const std::string& ip, long long now_ms);

	private:
		int                                                    m_max_per_hour;
		std::mutex                                             m_mutex;
		std::unordered_map<std::string, std::deque<long long>> m_attempts;
	};
} // namespace contact
```

- [ ] **Step 6: Write `src/contact/contact_guard.cpp`**

```cpp
#include "contact_guard.hpp"

namespace
{
	constexpr long long an_hour_ms = 60LL * 60LL * 1000LL;

	// Deliberately permissive: the goal is to catch obvious mistakes, not to
	// adjudicate RFC 5322. A real address that this rejects is a bug.
	bool plausible_email(const std::string& email)
	{
		const auto at = email.find('@');
		if(at == std::string::npos || at == 0 || at + 1 >= email.size())
		{
			return false;
		}
		if(email.find('@', at + 1) != std::string::npos)
		{
			return false;
		}

		const auto domain = email.substr(at + 1);
		const auto dot    = domain.find('.');
		return dot != std::string::npos && dot != 0 && dot + 1 < domain.size();
	}
} // namespace

namespace contact
{
	reject_reason validate(const submission_input& in, const limits& lim)
	{
		if(!in.honeypot.empty())
		{
			return reject_reason::honeypot;
		}

		if(in.submitted_at_ms - in.form_rendered_at_ms < lim.min_submit_ms)
		{
			return reject_reason::too_fast;
		}

		if(in.name.size() > lim.max_name || in.email.size() > lim.max_email || in.subject.size() > lim.max_subject
		   || in.body.size() > lim.max_body)
		{
			return reject_reason::field_too_long;
		}

		if(in.name.empty() || in.email.empty() || in.body.empty())
		{
			return reject_reason::missing_required;
		}

		if(!plausible_email(in.email))
		{
			return reject_reason::bad_email;
		}

		return reject_reason::none;
	}

	std::string_view message_for(reject_reason reason)
	{
		switch(reason)
		{
		case reject_reason::none:
			return "";
		case reject_reason::missing_required:
			return "Please fill in your name, your email address, and a message.";
		case reject_reason::bad_email:
			return "That email address does not look right. Please check it and try again.";
		case reject_reason::field_too_long:
			return "That message is longer than we can accept. Please shorten it and try again.";
		case reject_reason::honeypot:
		case reject_reason::too_fast:
		case reject_reason::rate_limited:
			break;
		}
		// One shared message for every abuse control, so a rejection never
		// reveals which one fired.
		return "We could not send that message. Please try again in a few minutes.";
	}

	rate_limiter::rate_limiter(int max_per_hour)
	    : m_max_per_hour{max_per_hour}
	{
	}

	bool rate_limiter::allow(const std::string& ip, long long now_ms)
	{
		// Called concurrently from Wt's request threads — see the header.
		const std::scoped_lock guard{m_mutex};

		auto& attempts = m_attempts[ip];

		while(!attempts.empty() && now_ms - attempts.front() >= an_hour_ms)
		{
			attempts.pop_front();
		}

		if(static_cast<int>(attempts.size()) >= m_max_per_hour)
		{
			return false;
		}

		attempts.push_back(now_ms);
		return true;
	}
} // namespace contact
```

- [ ] **Step 7: Run the test to verify it passes**

Run: `cmake --build build -j --target test_contact_guard && ./build/tests/test_contact_guard`
Expected: PASS, all thirteen test cases.

- [ ] **Step 8: Commit**

```bash
git add src/contact tests/test_contact_guard.cpp tests/CMakeLists.txt
git commit -m "feat: add contact form abuse controls with per-IP rate limiting"
```

---

## Task 19: Contact form

**Files:**
- Create: `src/contact/contact_db.hpp`, `src/contact/contact_db.cpp`
- Create: `src/widgets/contact_form_section.hpp`, `src/widgets/contact_form_section.cpp`
- Modify: `src/widgets/section_renderers.hpp`, `src/widgets/section_renderers.cpp`
- Modify: `src/pages/content_page.cpp`, `src/northtown_app.cpp`
- Create: `resources/scss/_forms.scss`
- Modify: `resources/scss/northtown.scss`, `content/pages.json`
- Create: `tests/test_contact_db.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `contact::validate`, `contact::rate_limiter`, `contact::message_for`, `contact::limits` (Task 18); `contact_submission_entry` (Task 18).
- Produces: `class contact_db` with `explicit contact_db(const std::string& db_path)`, `long long record(const contact_submission_entry&)`, `std::size_t submission_count()`; `std::unique_ptr<Wt::WWidget> make_contact_form_section(const section_entry&, contact_db&, contact::rate_limiter&)`.

Submissions are stored, not emailed. Outbound mail waits for sub-project 2 — a form that silently fails to deliver is worse than one that visibly stores.

- [ ] **Step 1: Write the failing test**

`tests/test_contact_db.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <Wt/WDateTime.h>

#include "contact/contact_db.hpp"

TEST_CASE("a submission round-trips")
{
	contact_db db{":memory:"};
	REQUIRE(db.submission_count() == 0);

	contact_submission_entry entry;
	entry.name        = "A. Parent";
	entry.email       = "parent@example.com";
	entry.subject     = "Joining the team";
	entry.body        = "How does my student join?";
	entry.received_at = Wt::WDateTime::currentDateTime();
	entry.source_ip   = "203.0.113.10";

	REQUIRE(db.record(entry) > 0);
	REQUIRE(db.submission_count() == 1);
}

TEST_CASE("submission text is stored verbatim, never interpreted")
{
	// Contact input is the only untrusted content in the system. It must reach
	// the database exactly as typed, so escaping is decided at render time
	// rather than guessed at write time.
	contact_db db{":memory:"};

	contact_submission_entry entry;
	entry.name        = "<script>alert('x')</script>";
	entry.email       = "attacker@example.com";
	entry.body        = "**not markdown** <img src=x onerror=alert(1)>";
	entry.received_at = Wt::WDateTime::currentDateTime();

	const auto id = db.record(entry);
	REQUIRE(id > 0);

	const auto stored = db.find(id);
	REQUIRE(stored.has_value());
	REQUIRE(stored->name == "<script>alert('x')</script>");
	REQUIRE(stored->body == "**not markdown** <img src=x onerror=alert(1)>");
}

TEST_CASE("submissions start unhandled")
{
	contact_db db{":memory:"};

	contact_submission_entry entry;
	entry.name        = "A. Parent";
	entry.email       = "parent@example.com";
	entry.body        = "Hello";
	entry.received_at = Wt::WDateTime::currentDateTime();

	const auto stored = db.find(db.record(entry));
	REQUIRE(stored.has_value());
	REQUIRE_FALSE(stored->handled);
}
```

- [ ] **Step 2: Add the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_contact_db — submission persistence
add_executable(test_contact_db test_contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_contact_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_contact_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_contact_db)
```

- [ ] **Step 3: Run the test to verify it fails**

Run: `cmake -S . -B build && cmake --build build -j --target test_contact_db`
Expected: FAIL — `contact/contact_db.hpp` does not exist.

- [ ] **Step 4: Write `src/contact/contact_db.hpp`**

```cpp
#pragma once

#include <Wt/Dbo/Session.h>

#include <cstddef>
#include <optional>
#include <string>

#include "contact.hpp"

// Submissions are readable only through the database until sub-project 2 adds
// an authenticated admin view. No outbound email in this sub-project.
class contact_db
{
public:
	explicit contact_db(const std::string& db_path);

	long long                               record(const contact_submission_entry& entry);
	std::optional<contact_submission_entry> find(long long id);
	std::size_t                             submission_count();

private:
	Wt::Dbo::Session m_dbo;
};
```

- [ ] **Step 5: Write `src/contact/contact_db.cpp`**

```cpp
#include "contact_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>

#include "db/migrator.hpp"

contact_db::contact_db(const std::string& db_path)
{
	m_dbo.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
	m_dbo.mapClass<contact_submission_record>("contact_submission");

	// db::migrator::run calls session.createTables() itself on a brand-new
	// database and stamps the baseline version. Calling createTables() here
	// first would hide that, leaving the domain permanently at version 0.
	db::migrator::run(m_dbo, "contact", {});
}

long long contact_db::record(const contact_submission_entry& entry)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 r = std::make_unique<contact_submission_record>();
	r->name                = entry.name;
	r->email               = entry.email;
	r->subject             = entry.subject;
	r->body                = entry.body;
	r->received_at         = entry.received_at;
	r->source_ip           = entry.source_ip;
	r->handled             = false;
	const auto p = m_dbo.add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p. Without it, id() returns the unset sentinel: Dbo only
	// flushes automatically before a query or a commit, and neither has
	// happened yet inside this transaction.
	m_dbo.flush();
	return p.id();
}

std::optional<contact_submission_entry> contact_db::find(long long id)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           r = m_dbo.find<contact_submission_record>().where("id = ?").bind(id).resultValue();
	if(!r)
	{
		return std::nullopt;
	}

	contact_submission_entry entry;
	entry.id          = r.id();
	entry.name        = r->name;
	entry.email       = r->email;
	entry.subject     = r->subject;
	entry.body        = r->body;
	entry.received_at = r->received_at;
	entry.source_ip   = r->source_ip;
	entry.handled     = r->handled;
	return entry;
}

std::size_t contact_db::submission_count()
{
	Wt::Dbo::Transaction t{m_dbo};
	return static_cast<std::size_t>(m_dbo.find<contact_submission_record>().resultList().size());
}
```

- [ ] **Step 6: Run the test to verify it passes**

Run: `cmake --build build -j --target test_contact_db && ./build/tests/test_contact_db`
Expected: PASS, all three test cases.

- [ ] **Step 7: Write `src/widgets/contact_form_section.hpp`**

```cpp
#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "contact/contact_db.hpp"
#include "contact/contact_guard.hpp"
#include "content/page.hpp"

// Renders section type "contact_form".
//
// The only input surface in this sub-project. Forms are where accessibility
// most often fails, so every control has a real <label>, errors are associated
// by aria-describedby, the error summary takes focus on failure, and success
// is announced through a live region.
std::unique_ptr<Wt::WWidget> make_contact_form_section(const section_entry&   section,
                                                       contact_db&            store,
                                                       contact::rate_limiter& limiter,
                                                       const std::string&     source_ip);
```

- [ ] **Step 8: Write `src/widgets/contact_form_section.cpp`**

```cpp
#include "contact_form_section.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WDateTime.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <chrono>

namespace
{
	long long now_ms()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(
		         std::chrono::system_clock::now().time_since_epoch())
		  .count();
	}

	// A label bound to its control, plus a description element the control
	// points at with aria-describedby. Errors go in the description, never in
	// the placeholder and never signalled by color alone.
	struct field
	{
		Wt::WFormWidget* control{nullptr};
		Wt::WText*       error{nullptr};
	};

	field add_field(Wt::WContainerWidget*             parent,
	                const std::string&                id,
	                const std::string&                label_text,
	                std::unique_ptr<Wt::WFormWidget>  control,
	                bool                              required)
	{
		auto* const group = parent->addNew<Wt::WContainerWidget>();
		group->setStyleClass("field");

		auto* const label = group->addNew<Wt::WLabel>(label_text);

		auto* const widget = group->addWidget(std::move(control));
		widget->setId(id);
		label->setBuddy(widget);

		if(required)
		{
			widget->setAttributeValue("required", "required");
			// WLabel is a WInteractWidget, not a container — it has no addNew.
			// The marker goes into the label's own text as inline XHTML.
			// label_text is always one of this file's hard-coded strings, never
			// user input, so this does not touch the untrusted-content path.
			label->setText(
			  Wt::WString::fromUTF8(label_text + " <span class=\"field-required\">(required)</span>"));
		}

		auto* const error = group->addNew<Wt::WText>("");
		error->setId(id + "-error");
		error->setInline(false);
		error->setStyleClass("field-error");
		widget->setAttributeValue("aria-describedby", id + "-error");

		return field{widget, error};
	}
} // namespace

std::unique_ptr<Wt::WWidget> make_contact_form_section(const section_entry&   section,
                                                       contact_db&            store,
                                                       contact::rate_limiter& limiter,
                                                       const std::string&     source_ip)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-contact");

	if(!section.heading.empty())
	{
		auto* const heading = container->addNew<Wt::WText>(section.heading);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	auto* const form = container->addNew<Wt::WContainerWidget>();
	form->setHtmlTagName("form");
	form->setStyleClass("contact-form");

	// Focus lands here when submission fails, so a screen reader user learns
	// the form was not sent rather than silently re-reading the fields.
	auto* const summary = form->addNew<Wt::WText>("");
	summary->setId("form-summary");
	summary->setInline(false);
	summary->setStyleClass("form-summary");
	summary->setAttributeValue("tabindex", "-1");
	summary->setAttributeValue("role", "alert");
	summary->hide();

	const auto name    = add_field(form, "contact-name", "Your name", std::make_unique<Wt::WLineEdit>(), true);
	const auto email   = add_field(form, "contact-email", "Your email address", std::make_unique<Wt::WLineEdit>(), true);
	const auto subject = add_field(form, "contact-subject", "Subject", std::make_unique<Wt::WLineEdit>(), false);
	const auto body    = add_field(form, "contact-body", "Message", std::make_unique<Wt::WTextArea>(), true);

	email.control->setAttributeValue("type", "email");
	email.control->setAttributeValue("autocomplete", "email");
	name.control->setAttributeValue("autocomplete", "name");

	// The honeypot is hidden from sight AND from assistive technology, so a
	// screen reader user is never asked to fill in a trap field.
	auto* const honeypot_group = form->addNew<Wt::WContainerWidget>();
	honeypot_group->setStyleClass("honeypot");
	honeypot_group->setAttributeValue("aria-hidden", "true");
	auto* const honeypot = honeypot_group->addNew<Wt::WLineEdit>();
	honeypot->setAttributeValue("tabindex", "-1");
	honeypot->setAttributeValue("autocomplete", "off");

	auto* const submit = form->addNew<Wt::WPushButton>("Send message");
	submit->setStyleClass("button button-primary");

	// Announced politely on success, so the confirmation is not missed.
	auto* const live = form->addNew<Wt::WText>("");
	live->setInline(false);
	live->setStyleClass("form-success");
	live->setAttributeValue("role", "status");
	live->setAttributeValue("aria-live", "polite");

	const auto rendered_at = now_ms();

	submit->clicked().connect(
	  [=, &store, &limiter]
	  {
		  for(const auto* const f: {&name, &email, &subject, &body})
		  {
			  f->error->setText("");
			  f->control->removeStyleClass("has-error");
			  f->control->setAttributeValue("aria-invalid", "");
		  }
		  summary->hide();
		  live->setText("");

		  contact::submission_input input;
		  input.name                = name.control->valueText().toUTF8();
		  input.email               = email.control->valueText().toUTF8();
		  input.subject             = subject.control->valueText().toUTF8();
		  input.body                = body.control->valueText().toUTF8();
		  input.honeypot            = honeypot->text().toUTF8();
		  input.source_ip           = source_ip;
		  input.form_rendered_at_ms = rendered_at;
		  input.submitted_at_ms     = now_ms();

		  auto reason = contact::validate(input, contact::limits{});

		  if(reason == contact::reject_reason::none && !limiter.allow(source_ip, input.submitted_at_ms))
		  {
			  reason = contact::reject_reason::rate_limited;
		  }

		  if(reason != contact::reject_reason::none)
		  {
			  summary->setText(std::string{contact::message_for(reason)});
			  summary->show();
			  summary->setFocus();

			  // Point at the specific field only for genuine user errors.
			  if(reason == contact::reject_reason::bad_email)
			  {
				  email.error->setText("Please enter a valid email address.");
				  email.control->addStyleClass("has-error");
				  email.control->setAttributeValue("aria-invalid", "true");
			  }
			  else if(reason == contact::reject_reason::missing_required)
			  {
				  for(const auto* const f: {&name, &email, &body})
				  {
					  if(f->control->valueText().empty())
					  {
						  f->error->setText("This field is required.");
						  f->control->addStyleClass("has-error");
						  f->control->setAttributeValue("aria-invalid", "true");
					  }
				  }
			  }
			  return;
		  }

		  contact_submission_entry entry;
		  entry.name        = input.name;
		  entry.email       = input.email;
		  entry.subject     = input.subject;
		  entry.body        = input.body;
		  entry.received_at = Wt::WDateTime::currentDateTime();
		  entry.source_ip   = input.source_ip;

		  store.record(entry);

		  name.control->setValueText("");
		  email.control->setValueText("");
		  subject.control->setValueText("");
		  body.control->setValueText("");

		  live->setText("Thank you. Your message has been received.");
	  });

	return container;
}
```

- [ ] **Step 9: Thread the contact store through the section factory**

In `src/widgets/section_renderers.hpp`, extend the signature:

```cpp
#include "contact/contact_db.hpp"
#include "contact/contact_guard.hpp"

std::unique_ptr<Wt::WWidget> render_section(const section_entry&   section,
                                            content_db&            content,
                                            media_db&              media,
                                            contact_db&            contact_store,
                                            contact::rate_limiter& limiter,
                                            const std::string&     source_ip);
```

In `src/widgets/section_renderers.cpp`, add `#include "contact_form_section.hpp"`, update the definition, and add before the unknown-type fallback:

```cpp
	if(section.type == "contact_form")
	{
		return make_contact_form_section(section, contact_store, limiter, source_ip);
	}
```

In `src/pages/content_page.hpp` and `.cpp`, add the same parameters to the constructor and forward them.

In `src/northtown_app.hpp`, add:

```cpp
	std::unique_ptr<contact_db> m_contact;
	std::string                 m_source_ip;
```

and a file-scope shared limiter in `src/northtown_app.cpp`, because the limit must span sessions:

```cpp
namespace
{
	// Shared across sessions: a per-session limiter would reset every time an
	// attacker opened a new connection.
	contact::rate_limiter& shared_limiter()
	{
		static contact::rate_limiter limiter{contact::limits{}.max_per_ip_per_hour};
		return limiter;
	}
} // namespace
```

Initialise `m_contact` in the constructor initialiser list and set `m_source_ip = env.clientAddress();`.

- [ ] **Step 10: Write `resources/scss/_forms.scss`**

```scss
@use 'variables' as v;

.contact-form {
  max-width: 36rem;
}

.field {
  margin-bottom: v.$space-md;
}

.field label {
  display: block;
  font-weight: 600;
  margin-bottom: v.$space-xs;
}

.field-required {
  color: v.$text-muted;
  font-weight: 400;
}

.field input,
.field textarea {
  width: 100%;
  padding: v.$space-sm;
  font: inherit;
  color: v.$text-body;
  background: v.$white;
  border: 2px solid v.$ink;
  border-radius: 4px;
}

.field textarea {
  min-height: 8rem;
}

// Errors are never signalled by color alone: the border thickens, the message
// is text, and aria-invalid is set.
.field .has-error {
  border-width: 3px;
  border-color: v.$ink;
}

.field-error:empty {
  display: none;
}

.field-error {
  margin-top: v.$space-xs;
  font-weight: 600;
  color: v.$text-body;
}

.form-summary {
  padding: v.$space-md;
  margin-bottom: v.$space-md;
  border-left: 4px solid v.$brand-purple;
  background: v.$surface;
  color: v.$text-body-surface;
  font-weight: 600;
}

.form-success:empty {
  display: none;
}

.form-success {
  margin-top: v.$space-md;
  padding: v.$space-md;
  background: v.$purple-pale;
  color: v.$ink;
  font-weight: 600;
}

.button {
  font: inherit;
  padding: v.$space-sm v.$space-lg;
  border: 2px solid v.$ink;
  border-radius: 4px;
  cursor: pointer;
}

// Ink on purple, never white on purple: white is 3.54:1 and fails AA.
.button-primary {
  background: v.$brand-purple;
  color: v.$text-on-purple;
}

// Visually hidden and removed from the tab order, but NOT display:none —
// some bots skip hidden inputs, which would defeat the trap.
.honeypot {
  position: absolute;
  left: -9999px;
  width: 1px;
  height: 1px;
  overflow: hidden;
}
```

- [ ] **Step 11: Add the partial and the page**

Add `@use 'forms';` to `resources/scss/northtown.scss`.

In `content/pages.json`, add `contact` with `title: "Contact"`, `nav_label: "Contact"`, `nav_order: 9`, **`published: false`**, and sections:

The title must be exactly `"Contact"` — Task 20's route table asserts on it.

```json
"sections": [
  {"type": "text", "heading": "Get in touch",
   "body": "Questions about joining, sponsoring, or hosting us? Send us a message."},
  {"type": "contact_form", "heading": "Contact us"}
]
```

- [ ] **Step 12: Verify the form works, including without JavaScript**

```bash
rm -f /tmp/ntr-dev/northtown.db && cp -r content /tmp/ntr-dev/content
cmake --build build -j && ctest --test-dir build --output-on-failure
```

Task 20's `contact.spec.ts` covers all of the below automatically against a test content copy where `/contact` is published, so this manual pass is a one-time sanity check rather than the regression net.

Temporarily set `contact`'s `published` to `true`, restart the server, and check by hand in a browser:

1. Submit with an empty name — the summary appears, takes focus, and the name field says "This field is required."
2. Submit with `nope` as the email — the summary appears and the email field is flagged.
3. Submit immediately after load (under 3 seconds) — the generic message appears, with no field flagged.
4. Submit six valid messages — the sixth is refused with the same generic message.
5. Submit a valid message — the confirmation appears and the fields clear.

Then set `published` back to `false`.

- [ ] **Step 13: Commit**

```bash
git add src resources content tests/test_contact_db.cpp tests/CMakeLists.txt
git commit -m "feat: add accessible contact form storing submissions to the database"
```

---

## Task 20: End-to-end suite and accessibility gates

**Files:**
- Create: `e2e/package.json`, `e2e/tsconfig.json`, `e2e/playwright.config.ts`, `e2e/global-setup.ts`
- Create: `e2e/routes.ts`, `e2e/specs/routes.spec.ts`, `e2e/specs/a11y.spec.ts`, `e2e/specs/contact.spec.ts`, `e2e/specs/assets.spec.ts`
- Modify: `.gitignore`

**Interfaces:**
- Consumes: the built `northtown` binary and every page from Tasks 13–19.
- Produces: `e2e/routes.ts` exporting `routes`, the single table that drives the sweep. Adding a page means adding one row.

- [ ] **Step 1: Set up the harness**

```bash
mkdir -p e2e/specs
cd e2e
npm init -y
npm install --save-dev @playwright/test @axe-core/playwright typescript
npx playwright install --with-deps chromium
cd ..
```

Append to `.gitignore`:

```
e2e/node_modules/
e2e/test-results/
e2e/playwright-report/
e2e/.media/
e2e/.content/
```

- [ ] **Step 2: Write `e2e/tsconfig.json`**

```json
{
  "compilerOptions": {
    "target": "ES2022",
    "module": "commonjs",
    "moduleResolution": "node",
    "strict": true,
    "esModuleInterop": true,
    "skipLibCheck": true,
    "types": ["node"]
  },
  "include": ["**/*.ts"]
}
```

- [ ] **Step 3: Write `e2e/playwright.config.ts`**

```ts
import { defineConfig } from '@playwright/test';
import * as path from 'path';

const PROJECT_ROOT = path.resolve(__dirname, '..');
const TEST_DIR = '/tmp/northtown-e2e';
const PORT = 9120;
const BINARY = path.join(PROJECT_ROOT, 'build', 'northtown');
const DOCROOT = path.join(PROJECT_ROOT, 'build', 'resources');
// Tests use the committed template, not a local wt_config.xml, so config edits
// never change test behavior and a fresh clone always works.
const WT_CONFIG = path.join(PROJECT_ROOT, 'wt_config.template.xml');
// The real media store is gitignored and may be absent on CI, so the suite
// provisions its own fixture media directory in global-setup.
const MEDIA_DIR = path.join(__dirname, '.media');
// global-setup writes a copy of content/ with /contact published, so the
// contact specs actually run. What ships is unchanged: /contact stays
// published:false in the committed fixtures.
const CONTENT_DIR = path.join(__dirname, '.content');

export default defineConfig({
  testDir: './specs',
  timeout: 30_000,
  retries: 1,
  workers: 3,
  expect: { timeout: 10_000 },
  use: {
    baseURL: `http://localhost:${PORT}`,
    actionTimeout: 10_000,
  },
  globalSetup: './global-setup.ts',
  reporter: [['list'], ['html', { open: 'never' }]],
  webServer: {
    command: [
      `rm -rf ${TEST_DIR} &&`,
      `mkdir -p ${TEST_DIR} &&`,
      `cp -r ${CONTENT_DIR} ${TEST_DIR}/content &&`,
      BINARY,
      `--approot ${TEST_DIR}`,
      `--docroot "${DOCROOT};/css,/js,/fonts"`,
      `--media-dir ${MEDIA_DIR}`,
      `--http-address 0.0.0.0`,
      `--http-port ${PORT}`,
      `--config ${WT_CONFIG}`,
    ].join(' '),
    url: `http://localhost:${PORT}`,
    reuseExistingServer: false,
    timeout: 15_000,
  },
});
```

- [ ] **Step 4: Write `e2e/global-setup.ts`**

```ts
import { mkdirSync, rmSync, writeFileSync, readFileSync, existsSync } from 'node:fs';
import { join, dirname } from 'node:path';

// Build a fixture media store from the asset keys the content fixtures
// reference, so the suite runs on a machine that has never provisioned the
// real media directory. Every key resolves, which is what lets the
// unresolved-asset check in assets.spec.ts be a hard failure.
export default function globalSetup() {
  const mediaDir = join(__dirname, '.media');
  rmSync(mediaDir, { recursive: true, force: true });
  mkdirSync(join(mediaDir, 'img'), { recursive: true });

  // A 1x1 transparent PNG.
  const pixel = Buffer.from(
    'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==',
    'base64',
  );

  const contentDir = join(__dirname, '..', 'content');
  const keys = new Set<string>();

  for (const file of ['pages.json', 'robots.json', 'sponsors.json']) {
    const path = join(contentDir, file);
    if (!existsSync(path)) continue;
    const text = readFileSync(path, 'utf8');
    for (const match of text.matchAll(/"(?:asset_key|hero_asset_key|logo_asset_key)":\s*"([^"]+)"/g)) {
      if (match[1]) keys.add(match[1]);
    }
  }

  const assets = [];
  for (const key of keys) {
    const file = `img/${key.replace(/[^a-z0-9]+/gi, '-')}.png`;
    const full = join(mediaDir, file);
    mkdirSync(dirname(full), { recursive: true });
    writeFileSync(full, pixel);
    assets.push({ key, file, alt: `Placeholder for ${key}`, width: 1, height: 1 });
  }

  writeFileSync(
    join(mediaDir, 'manifest.json'),
    JSON.stringify({ assets, media_items: [], alumni: [] }, null, 2),
  );

  console.log(`e2e: provisioned ${assets.length} fixture assets`);

  // Build a content copy in which /contact is published.
  //
  // /contact ships published:false, but a spec that skips itself is a spec
  // that never runs — and the abuse controls and focus management are exactly
  // the parts that break silently. The committed fixtures are untouched;
  // only the test server sees this copy.
  const contentSrc = join(__dirname, '..', 'content');
  const contentDst = join(__dirname, '.content');
  rmSync(contentDst, { recursive: true, force: true });
  cpSync(contentSrc, contentDst, { recursive: true });

  const pagesPath = join(contentDst, 'pages.json');
  const pages = JSON.parse(readFileSync(pagesPath, 'utf8'));
  const contact = pages.pages.find((p: { slug: string }) => p.slug === 'contact');
  if (!contact) {
    throw new Error('e2e: no /contact page in content/pages.json — contact specs cannot run');
  }
  contact.published = true;
  writeFileSync(pagesPath, JSON.stringify(pages, null, 2));

  // /schedule and /alumni stay dark, so routes.spec.ts still covers the
  // published:false gate.
  for (const slug of ['schedule', 'alumni']) {
    const page = pages.pages.find((p: { slug: string }) => p.slug === slug);
    if (page?.published) {
      throw new Error(`e2e: /${slug} must ship unpublished for the gate test to mean anything`);
    }
  }

  console.log('e2e: published /contact in the test content copy');
}
```

Add `cpSync` to the `node:fs` import at the top of the file.

Note: gallery sections name an album in `asset_key`, so those keys become fixture assets with no album behind them. That is correct — a gallery with no `media_item` rows renders an empty grid, which is the real empty-state behavior.

- [ ] **Step 5: Write `e2e/routes.ts`**

The single source of truth for the sweep. Adding a page means adding a row here; no new spec file.

```ts
export interface Route {
  path: string;
  /** The page's <h1>, or null for routes expected to 404. */
  heading: string | null;
  /** Published pages are reachable and appear in the nav. */
  published: boolean;
  /** Present in the main navigation. Robot pages are reachable but unlisted. */
  inNav: boolean;
}

export const routes: Route[] = [
  { path: '/', heading: 'Northtown Robotics', published: true, inNav: true },
  { path: '/frc', heading: 'FRC', published: true, inNav: true },
  { path: '/ftc-1', heading: 'FTC', published: true, inNav: true },
  { path: '/media', heading: 'Media', published: true, inNav: true },
  { path: '/resources', heading: 'Resources', published: true, inNav: true },
  { path: '/sponsors', heading: 'Sponsors', published: true, inNav: true },
  { path: '/upcoming-events', heading: 'Upcoming Events', published: true, inNav: true },
  { path: '/members', heading: 'Members', published: true, inNav: true },

  // Ship dark until the team decides to use them.
  // Ships published:false; global-setup publishes it in the test content copy
  // so the contact specs run. published/inNav here describe what the TEST
  // server renders, which is what every assertion in this suite reads. The
  // page's title must be "Contact" for the heading assertion to hold.
  { path: '/contact', heading: 'Contact', published: true, inNav: true },
  { path: '/schedule', heading: null, published: false, inNav: false },
  { path: '/alumni', heading: null, published: false, inNav: false },

  // Reachable by URL, deliberately absent from the nav.
  { path: '/robots/unnamed-robot-2025', heading: 'Unnamed Robot (2025)', published: true, inNav: false },
  { path: '/robots/louis-the-xvi-v-2024', heading: 'Louis The XVI.V (2024)', published: true, inNav: false },
  { path: '/robots/win-nguyen-2023', heading: 'Win-Nguyen (2023)', published: true, inNav: false },
  { path: '/robots/ritter-critter-2022', heading: 'Ritter Critter (2022)', published: true, inNav: false },
  { path: '/robots/heckroot-copperbot-2020', heading: 'Heckroot Copperbot (2020)', published: true, inNav: false },
  { path: '/robots/tim-v2-2019', heading: 'Tim V2 (2019)', published: true, inNav: false },
  { path: '/robots/king-scott-2018', heading: 'King Scott (2018)', published: true, inNav: false },
  { path: '/robots/dennis-copperbottom-2017', heading: 'Dennis Copperbottom (2017)', published: true, inNav: false },
  { path: '/robots/tim-2016', heading: 'Tim (2016)', published: true, inNav: false },
  { path: '/robots/guido-2015', heading: 'Guido (2015)', published: true, inNav: false },
  { path: '/robots/robbie-2014', heading: 'Robbie (2014)', published: true, inNav: false },
];

/** Retired GoDaddy paths that must redirect rather than 404. */
export const legacyRedirects: Array<{ from: string; to: string }> = [
  { from: '/robbie-14', to: '/robots/robbie-2014' },
  { from: '/guido-15', to: '/robots/guido-2015' },
  { from: '/tim-16', to: '/robots/tim-2016' },
  { from: '/dennis-copperbottom-17', to: '/robots/dennis-copperbottom-2017' },
  { from: '/king-scott-18', to: '/robots/king-scott-2018' },
  { from: '/tim-v2-19-1', to: '/robots/tim-v2-2019' },
  { from: '/heckroot-copperbot-20', to: '/robots/heckroot-copperbot-2020' },
  { from: '/ritter-critter-22', to: '/robots/ritter-critter-2022' },
  { from: '/win-nguyen-23-1', to: '/robots/win-nguyen-2023' },
  { from: '/louis-the-xvi-v-24-1', to: '/robots/louis-the-xvi-v-2024' },
  { from: '/unnamed-robot-25-1', to: '/robots/unnamed-robot-2025' },
];

export const publishedRoutes = routes.filter((r) => r.published);
```

- [ ] **Step 6: Write `e2e/specs/routes.spec.ts`**

```ts
import { test, expect } from '@playwright/test';
import { routes, publishedRoutes, legacyRedirects } from '../routes';

for (const route of publishedRoutes) {
  test(`${route.path} renders its heading`, async ({ page }) => {
    await page.goto(route.path);
    const h1 = page.locator('main h1');
    await expect(h1).toHaveCount(1);
    await expect(h1).toContainText(route.heading!);
  });
}

for (const route of routes.filter((r) => !r.published)) {
  test(`${route.path} is not reachable while unpublished`, async ({ page }) => {
    await page.goto(route.path);
    // published:false gates routing, not just navigation.
    await expect(page.locator('main h1')).toContainText('Page not found');
    await expect(page.locator('nav a[href$="' + route.path + '"]')).toHaveCount(0);
  });
}

test('the landmark structure is present on every published page', async ({ page }) => {
  for (const route of publishedRoutes) {
    await page.goto(route.path);
    await expect(page.locator('header')).toHaveCount(1);
    await expect(page.locator('nav[aria-label="Main"]')).toHaveCount(1);
    await expect(page.locator('main#main-content')).toHaveCount(1);
    await expect(page.locator('footer')).toHaveCount(1);
  }
});

test('heading levels never skip', async ({ page }) => {
  for (const route of publishedRoutes) {
    await page.goto(route.path);
    const levels = await page
      .locator('main h1, main h2, main h3, main h4, main h5, main h6')
      .evaluateAll((nodes) => nodes.map((n) => Number(n.tagName.slice(1))));

    let previous = 0;
    for (const level of levels) {
      if (previous !== 0) {
        expect(level, `${route.path}: jumped from h${previous} to h${level}`).toBeLessThanOrEqual(previous + 1);
      }
      previous = level;
    }
  }
});

test('the nav contains exactly the pages marked inNav', async ({ page }) => {
  await page.goto('/');
  const hrefs = await page.locator('nav[aria-label="Main"] a').evaluateAll((links) =>
    links.map((a) => new URL((a as HTMLAnchorElement).href).pathname),
  );

  for (const route of routes.filter((r) => r.inNav)) {
    expect(hrefs, `${route.path} should be in the nav`).toContain(route.path);
  }
  for (const route of routes.filter((r) => !r.inNav)) {
    expect(hrefs, `${route.path} should not be in the nav`).not.toContain(route.path);
  }
});

for (const redirect of legacyRedirects) {
  test(`${redirect.from} redirects to ${redirect.to}`, async ({ page }) => {
    await page.goto(redirect.from);
    await expect(page).toHaveURL(new RegExp(`${redirect.to}$`));
  });
}

test('an unknown path renders the 404 inside the shell', async ({ page }) => {
  await page.goto('/no-such-page');
  await expect(page.locator('main h1')).toContainText('Page not found');
  // The 404 is a real page, not a bare error: chrome is still present.
  await expect(page.locator('nav[aria-label="Main"]')).toHaveCount(1);
  await expect(page.locator('footer')).toHaveCount(1);
});

test('pages render without JavaScript', async ({ browser }) => {
  // Progressive bootstrap is the reason this site is crawlable. If this test
  // fails, the config regressed and search engines see an empty page.
  const context = await browser.newContext({ javaScriptEnabled: false });
  const page = await context.newPage();

  await page.goto('/');
  await expect(page.locator('main h1')).toContainText('Northtown Robotics');
  await expect(page.locator('nav[aria-label="Main"] a')).not.toHaveCount(0);

  await context.close();
});

test('the contact form submits without JavaScript', async ({ browser }) => {
  // The nested-<form> bug that broke submission with JS enabled was fixed by
  // removing a setHtmlTagName("form") call. That fix is architecturally sound,
  // but it touched the element the no-JS path posts through — so the no-JS path
  // needs its own check rather than an argument that it should still work.
  const context = await browser.newContext({ javaScriptEnabled: false });
  const page = await context.newPage();

  await page.goto('/contact');
  await expect(page.locator('main h1')).toContainText('Contact');

  // The controls must be real form fields the browser can post, not
  // JS-populated widgets.
  await page.fill('#contact-name', 'A. Parent');
  await page.fill('#contact-email', 'parent@example.org');
  await page.fill('#contact-body', 'Sent with JavaScript disabled.');

  // Past the minimum submit time, so the timing gate is not what answers.
  await page.waitForTimeout(3500);
  await page.locator('.button-primary').click();

  // Either outcome proves the round trip reached the server and came back:
  // a confirmation, or a validation summary. What must NOT happen is nothing
  // at all, which is exactly how the JS-path bug presented.
  await expect(
    page.locator('.form-success, #form-summary'),
  ).not.toHaveText('', { timeout: 10_000 });

  await context.close();
});

test('the mobile nav opens and closes by keyboard', async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await page.goto('/');

  const toggle = page.locator('.nav-toggle');
  await expect(toggle).toBeVisible();
  await expect(toggle).toHaveAttribute('aria-expanded', 'false');

  await toggle.focus();
  await page.keyboard.press('Enter');
  await expect(toggle).toHaveAttribute('aria-expanded', 'true');
  await expect(page.locator('nav[aria-label="Main"]')).toBeVisible();

  await page.keyboard.press('Escape');
  await expect(toggle).toHaveAttribute('aria-expanded', 'false');
});

test('the skip link is the first focusable element and moves focus to main', async ({ page }) => {
  await page.goto('/');
  await page.keyboard.press('Tab');

  const focused = page.locator(':focus');
  await expect(focused).toHaveClass(/skip-link/);

  await page.keyboard.press('Enter');
  await expect(page.locator(':focus')).toHaveAttribute('id', 'main-content');
});
```

- [ ] **Step 7: Write `e2e/specs/a11y.spec.ts`**

```ts
import { test, expect } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';
import { publishedRoutes } from '../routes';

for (const route of publishedRoutes) {
  test(`${route.path} has no accessibility violations`, async ({ page }) => {
    await page.goto(route.path);

    const results = await new AxeBuilder({ page })
      .withTags(['wcag2a', 'wcag2aa'])
      .analyze();

    // Print the detail rather than only a count, so a failure is actionable.
    if (results.violations.length > 0) {
      console.error(
        `${route.path}:\n` +
          results.violations
            .map((v) => `  [${v.impact}] ${v.id}: ${v.help}\n    ${v.nodes.map((n) => n.target.join(' ')).join('\n    ')}`)
            .join('\n'),
      );
    }

    expect(results.violations).toEqual([]);
  });
}

test('the 404 page is accessible too', async ({ page }) => {
  await page.goto('/no-such-page');
  const results = await new AxeBuilder({ page }).withTags(['wcag2a', 'wcag2aa']).analyze();
  expect(results.violations).toEqual([]);
});

test('the mobile layout is accessible', async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await page.goto('/');
  const results = await new AxeBuilder({ page }).withTags(['wcag2a', 'wcag2aa']).analyze();
  expect(results.violations).toEqual([]);
});
```

- [ ] **Step 8: Write `e2e/specs/assets.spec.ts`**

```ts
import { test, expect } from '@playwright/test';
import { publishedRoutes } from '../routes';

test('no page references an unresolved asset', async ({ page }) => {
  // Assets are absent at build time by design, so this is the hard gate that
  // replaces a build-time asset check.
  const unresolved: string[] = [];

  for (const route of publishedRoutes) {
    await page.goto(route.path);
    const count = await page.locator('.asset-placeholder').count();
    if (count > 0) unresolved.push(`${route.path} (${count})`);
  }

  expect(unresolved, `pages rendering placeholder images: ${unresolved.join(', ')}`).toEqual([]);
});

test('every image has non-empty alt text', async ({ page }) => {
  const offenders: string[] = [];

  for (const route of publishedRoutes) {
    await page.goto(route.path);
    const bad = await page.locator('main img').evaluateAll((images) =>
      images.filter((img) => !(img as HTMLImageElement).alt.trim()).length,
    );
    if (bad > 0) offenders.push(`${route.path} (${bad})`);
  }

  expect(offenders, `images missing alt text: ${offenders.join(', ')}`).toEqual([]);
});

test('no referenced asset 404s', async ({ page }) => {
  const failures: string[] = [];
  page.on('response', (response) => {
    if (response.status() >= 400) failures.push(`${response.status()} ${response.url()}`);
  });

  for (const route of publishedRoutes) {
    await page.goto(route.path);
  }

  expect(failures, `failed requests: ${failures.join(', ')}`).toEqual([]);
});
```

- [ ] **Step 9: Write `e2e/specs/contact.spec.ts`**

The contact page ships unpublished, so this spec publishes it against its own server instance.

```ts
import { test, expect } from '@playwright/test';

// The contact page ships with published:false. global-setup publishes it in
// e2e/.content/, which is what the test server reads — so these tests always
// run, without changing what the site ships.
//
// There is deliberately no test.skip here. A spec that can skip itself is a
// spec that stops running the day someone changes a fixture, and nobody
// notices.
test.describe('contact form', () => {
  test.beforeEach(async ({ page }) => {
    const response = await page.goto('/contact');
    expect(response?.status()).toBeLessThan(400);
    // Fail loudly if global-setup did not publish it, rather than skipping.
    await expect(page.locator('main h1')).not.toContainText('Page not found');
  });

  test('every control has a real label', async ({ page }) => {
    for (const id of ['contact-name', 'contact-email', 'contact-body']) {
      const label = page.locator(`label[for="${id}"]`);
      await expect(label).toHaveCount(1);
      await expect(label).not.toBeEmpty();
    }
  });

  test('submitting empty flags the required fields and focuses the summary', async ({ page }) => {
    await page.locator('.button-primary').click();

    await expect(page.locator('#form-summary')).toBeVisible();
    await expect(page.locator(':focus')).toHaveAttribute('id', 'form-summary');

    await expect(page.locator('#contact-name-error')).not.toBeEmpty();
    await expect(page.locator('#contact-name')).toHaveAttribute('aria-invalid', 'true');
  });

  test('an implausible email is reported on the email field', async ({ page }) => {
    await page.fill('#contact-name', 'A. Parent');
    await page.fill('#contact-email', 'nope');
    await page.fill('#contact-body', 'Hello there');

    // Wait past the minimum submit time so the honeypot timer is not what fires.
    await page.waitForTimeout(3500);
    await page.locator('.button-primary').click();

    await expect(page.locator('#contact-email-error')).not.toBeEmpty();
    await expect(page.locator('#contact-email')).toHaveAttribute('aria-invalid', 'true');
  });

  test('a submission faster than the minimum is refused without naming the control', async ({ page }) => {
    await page.fill('#contact-name', 'A. Parent');
    await page.fill('#contact-email', 'parent@example.com');
    await page.fill('#contact-body', 'Hello there');
    await page.locator('.button-primary').click();

    const summary = page.locator('#form-summary');
    await expect(summary).toBeVisible();
    // The message must not reveal which control fired.
    await expect(summary).not.toContainText(/honeypot|too fast|rate/i);
  });

  test('a valid submission is confirmed through a live region', async ({ page }) => {
    await page.fill('#contact-name', 'A. Parent');
    await page.fill('#contact-email', 'parent@example.com');
    await page.fill('#contact-body', 'How does my student join?');

    await page.waitForTimeout(3500);
    await page.locator('.button-primary').click();

    const success = page.locator('.form-success');
    await expect(success).toHaveAttribute('aria-live', 'polite');
    await expect(success).toContainText('received');
    await expect(page.locator('#contact-name')).toHaveValue('');
  });

  test('the honeypot is hidden from assistive technology', async ({ page }) => {
    const honeypot = page.locator('.honeypot');
    await expect(honeypot).toHaveAttribute('aria-hidden', 'true');
    await expect(honeypot.locator('input')).toHaveAttribute('tabindex', '-1');
  });
});
```

- [ ] **Step 10: Add the npm scripts**

In `e2e/package.json`, set:

```json
{
  "scripts": {
    "test": "playwright test",
    "report": "playwright show-report"
  }
}
```

- [ ] **Step 11: Run the suite**

```bash
cmake --build build -j
cd e2e && npm test; cd ..
```

Expected: every spec passes. If axe reports violations, fix the markup — do not add exclusions to `AxeBuilder`. The whole point of the gate is that it is not negotiable.

- [ ] **Step 12: Run everything together**

```bash
cmake --build build -j && ctest --test-dir build --output-on-failure && (cd e2e && npm test)
```

Expected: all Catch2 suites pass, the CSS contrast gate passes, and every Playwright spec passes.

- [ ] **Step 13: Commit**

```bash
git add e2e .gitignore
git commit -m "test: add route sweep, axe accessibility gates, and asset checks"
```

---

## Task 21: Deployment stubs and README

Committed but unwired. The cutover happens when the site is ready to take the domain, not before.

**Files:**
- Create: `Dockerfile`, `Caddyfile`, `README.md`
- Modify: `.gitignore`

**Interfaces:**
- Consumes: the built binary and its command-line options (Task 13).
- Produces: nothing code depends on.

- [ ] **Step 1: Write `Dockerfile`**

```dockerfile
# Deployment stub. Modeled on altinf's, not wired to a host — the cutover
# happens when the site is ready to take over the domain.
FROM ubuntu:24.04 AS build

RUN apt-get update && apt-get install -y --no-install-recommends \
      build-essential cmake pkg-config git \
      libboost-all-dev libssl-dev libsqlite3-dev libcmark-dev \
      ca-certificates curl \
    && rm -rf /var/lib/apt/lists/*

# Dart Sass is not packaged; fetch the release binary.
ARG SASS_VERSION=1.99.0
RUN curl -fsSL "https://github.com/sass/dart-sass/releases/download/${SASS_VERSION}/dart-sass-${SASS_VERSION}-linux-x64.tar.gz" \
      | tar -xz -C /opt \
    && ln -s /opt/dart-sass/sass /usr/local/bin/sass

# Wt is built from source: Ubuntu's packaged version lags 4.13.
ARG WT_VERSION=4.13.1
RUN git clone --depth 1 --branch "${WT_VERSION}" https://github.com/emweb/wt.git /tmp/wt \
    && cmake -S /tmp/wt -B /tmp/wt/build \
         -DCMAKE_BUILD_TYPE=Release -DBUILD_EXAMPLES=OFF -DENABLE_QT4=OFF -DENABLE_QT5=OFF \
    && cmake --build /tmp/wt/build -j"$(nproc)" \
    && cmake --install /tmp/wt/build \
    && rm -rf /tmp/wt

WORKDIR /src
COPY . .
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build -j"$(nproc)"

FROM ubuntu:24.04

RUN apt-get update && apt-get install -y --no-install-recommends \
      libboost-thread1.83.0 libboost-program-options1.83.0 libboost-filesystem1.83.0 \
      libssl3 libsqlite3-0 libcmark0.30.2 ca-certificates \
    && rm -rf /var/lib/apt/lists/*

COPY --from=build /usr/local/lib/libwt*.so* /usr/local/lib/
RUN ldconfig

WORKDIR /app
COPY --from=build /src/build/northtown        /app/northtown
COPY --from=build /src/build/resources        /app/resources
COPY --from=build /src/content                /app/content
COPY --from=build /src/wt_config.template.xml /app/wt_config.xml

# The media store is a mounted volume: it is never baked into the image and
# never committed, because it holds student photographs.
VOLUME ["/app/media", "/app/data"]

EXPOSE 8080

CMD ["/app/northtown", \
     "--approot", "/app/data", \
     "--docroot", "/app/resources;/css,/js,/fonts", \
     "--media-dir", "/app/media", \
     "--http-address", "0.0.0.0", \
     "--http-port", "8080", \
     "--config", "/app/wt_config.xml"]
```

- [ ] **Step 2: Write `Caddyfile`**

```
# Deployment stub. Not wired to a host.
#
# Caddy serves /media/* straight from disk, so image requests never reach the
# application. The media directory is a bind mount holding student
# photographs — it is not in the image and not in git.

northtownrobotics.com {
	encode gzip zstd

	handle_path /media/* {
		root * /srv/northtown/media
		file_server
		header Cache-Control "public, max-age=3600"
	}

	handle {
		reverse_proxy northtown:8080
	}

	header {
		X-Content-Type-Options nosniff
		Referrer-Policy strict-origin-when-cross-origin
		# The app serves its own JS and CSS and loads nothing third-party.
		Content-Security-Policy "default-src 'self'; img-src 'self' data:; style-src 'self' 'unsafe-inline'"
	}
}
```

- [ ] **Step 3: Write `README.md`**

It must cover:

- What this is: a C++/Wt recreation of northtownrobotics.com for FIRST Team 5098 STING-R, replacing GoDaddy Website Builder.
- Prerequisites: Wt 4.13.1, CMake ≥ 3.16, a C++23 compiler, Dart Sass, libcmark, Node 22.
- **Media is not in this repository.** Run `./scripts/provision-media.sh media` after cloning, then write `media/manifest.json` with real alt text. Nothing renders images until you do. State plainly that this is deliberate: the store holds student photographs.
- Build: `cmake -S . -B build && cmake --build build -j`
- Run: the full command from Task 13 Step 14.
- Test: `ctest --test-dir build --output-on-failure` and `(cd e2e && npm test)`.
- **Accessibility is enforced, not reviewed.** Three gates: `ensure-contrast()` at SCSS compile time, `tests/js/test_contrast.mjs` over the compiled CSS, axe-core across every route. Link to `docs/style-guide.md`.
- Adding a page: add a row to `content/pages.json` and a row to `e2e/routes.ts`. No C++ changes.
- Adding a robot: add a row to `content/robots.json` and an entry to `e2e/routes.ts`.
- Swapping a logo: drop the file in `media/`, update one manifest line. No rebuild.
- Where the project is going: sub-projects 2–4, with a pointer to the spec.

- [ ] **Step 4: Verify a clean clone builds**

```bash
cd /tmp && rm -rf ntr-clean
git clone /home/altainia/code/northtownrobotics ntr-clean
cd ntr-clean
cmake -S . -B build && cmake --build build -j
ctest --test-dir build --output-on-failure
cd /home/altainia/code/northtownrobotics
```

Expected: the clone builds and all unit tests pass with no media directory present. If a test needs media, it is testing the wrong thing.

- [ ] **Step 5: Confirm no media or images were ever committed**

```bash
git log --all --numstat --format= \
  | awk '{print $3}' | sort -u \
  | grep -iE '\.(png|jpe?g|gif|webp)$|^media/' || echo "CLEAN: no images or media in history"
```

Expected: `CLEAN: no images or media in history`. If anything prints, stop — history needs rewriting before this repository goes anywhere.

- [ ] **Step 6: Commit**

```bash
git add Dockerfile Caddyfile README.md .gitignore
git commit -m "docs: add README and unwired deployment stubs"
```

---

## Verification Checklist

Run before calling sub-project 1 done.

- [ ] `cmake --build build -j` succeeds from clean
- [ ] `ctest --test-dir build --output-on-failure` — every Catch2 suite and the CSS contrast gate pass
- [ ] `(cd e2e && npm test)` — every route, a11y, asset, and contact spec passes
- [ ] `curl -s localhost:9110/ | grep '<h1'` returns markup — progressive bootstrap intact
- [ ] Server startup logs no `unresolved asset key` lines
- [ ] `git log --all --numstat --format= | awk '{print $3}' | sort -u | grep -iE '\.(png|jpe?g|gif|webp)$|^media/'` prints nothing
- [ ] `docs/style-guide.md` exists and its ratios match the Task 9 Step 3 output
- [ ] `/fonts/titillium-web-400.woff2` returns 200 — otherwise the type scale silently falls back to `system-ui`
- [ ] `/contact`, `/schedule`, and `/alumni` all 404 while unpublished
- [ ] All 11 legacy robot URLs redirect
