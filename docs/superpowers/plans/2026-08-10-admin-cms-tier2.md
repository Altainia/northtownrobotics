# Admin CMS, Part B — Inbox, Tier-2 Editing, Upload — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Finish the admin CMS: a readable contact inbox, browser editing of the tier-2 media store through a manifest writer that can never write a manifest that fails to scan, image upload with metadata stripping, security headers on every media response, and the tier-2 accessibility coverage that has never existed.

**Architecture:** `media_scanner.cpp` is split into a parser, a validator and the reconciling `scan()` that already exists, so one validation implementation serves both startup and the CMS. A new `manifest_writer` owns every write to `media/manifest.json` — it validates a candidate document in memory, refuses if the file changed underneath, backs up, replaces atomically, and re-scans. Two new admin screens (`media_editor`, `people_editor`) drive it. `upload_guard` sniffs type by magic bytes and re-emits JPEG and PNG from image-critical segments only, discarding all metadata. `media_resource` and the `Caddyfile` both gain the CSP that makes an uploaded SVG inert.

**Tech Stack:** C++23, Wt 4.13.1, Wt::Dbo + SQLite, `Wt::Json`, `Wt::WFileUpload`, Catch2 v3 + `Wt::Test::WTestEnvironment`, Playwright + axe-core, Dart Sass.

**Spec:** `docs/superpowers/specs/2026-08-03-admin-cms-design.md` (milestones 4–7)

**Part A**, already merged, built the admin shell, the `/admin` route tree, `administer_site`, the section-type registry, tier-1 editors, `content_revision` and `--export-content`. This plan writes to `media/` for the first time.

## Global Constraints

Every task's requirements implicitly include this section.

- **C++23.** `std::expected` and `std::optional` are available and used below.
- **Formatting matches the existing codebase:** tabs for indentation, Allman braces, `snake_case` for types and functions, `m_` prefix on members, comments that explain *why* rather than *what*.
- **`media/` is not in this repository and must never be committed.** It holds student photographs, staff contacts and alumni entries. No test may write into the real `media/`; every test uses a temp directory. `media/backups/` is inside the gitignored store — confirm `.gitignore` covers it before Task 6 writes there.
- **Person-identifying text is tier 2, never tier 1.** Nothing this plan builds may put a name, an email address or a photo caption into `content/*.json`, into `content_revision`, or into a server log line.
- **`manifest_writer` is the only thing that writes `media/manifest.json`.** No other file opens it for writing, ever.
- **Tier-2 gets no revision history.** Do not call `revision_db::record` from any tier-2 code path. A revision retains what a row used to say, and for tier-2 that silently breaks the takedown guarantee `README.md` makes.
- **Only `src/media/media_db.cpp` touches the tier-2 tables**, and only `src/contact/contact_db.cpp` touches `contact_submission`. Widgets call those classes; they never open a `Dbo::Transaction` themselves.
- **One capability: `auth::capability::administer_site`**, already held by `coach` and `admin`. Never branch on `role` outside `role.hpp`.
- **Unauthorized `/admin/*` renders the 404 page**, never a "forbidden" page. Existence is not disclosed. `northtown_app::try_admin_path` already does this; nothing in this plan may weaken it.
- **Every mutation is a POST.** Nothing destructive is reachable by GET. CSRF protection rests on the session cookie's existing `SameSite=Strict`.
- **Never nest a `<form>` element.** Wt's progressive-bootstrap fallback already wraps the page body in one, and HTML5 forbids a form inside a form — browsers silently drop the inner one. Use a `<div>` with a form style class, exactly as `contact_form_section.cpp` documents at lines 40–45.
- **`WText` sanitises inside `setText()` against whatever format is current at that instant.** Always `setTextFormat(Wt::TextFormat::Plain)` *before* `setText()`, or construct with the format argument, or use `admin::set_plain_text` from `editor_widgets.hpp`. This shipped wrong four times in sub-project 2. The contact inbox is the first screen whose input is hostile by assumption rather than by accident.
- **Submissions are never rendered as Markdown.** The only untrusted content in the system never touches the Markdown → XHTML path.
- **Accessibility is not optional.** Every control gets a real `<label>` bound with `setBuddy()` via `add_form_field()`, errors live in an `aria-describedby` target and are never signalled by colour alone, focus moves to the error summary on failure, confirmations go through an `aria-live` region. Exactly one `<h1>` per rendered page — the shell owns it, so screens start at `<h2>`. Heading levels never skip. Every `<table>` has a `<caption>` and `scope` on every `<th>`.
- **The core admin flow works with JavaScript disabled.** Upload is the one exception and it is stated as such in the UI; everything else is a plain form post.
- **No raw hex colours outside `resources/scss/_variables.scss`.** Gates 1 and 2 cannot see a colour written directly into a component rule.
- **Per `CLAUDE.md`, every test in this plan is verified by deleting or breaking the code it covers and confirming the test fails.** Each task has an explicit step for this; it is not optional. The manifest writer and the metadata stripper are places where a test that passes against broken code costs a privacy guarantee, not a bug.
- **Commit the implementation BEFORE running any mutation.** The restore step is `git checkout -- <file>`, which reverts to the last *commit* — so running a mutation against uncommitted work reverts the work, not the mutation. This bit two implementers on this plan before it was written down. Each task's steps already put the commit last; move it before the break-the-code step, or stage the implementation with `git add` first so `git checkout --` has the right thing to restore to.
- **`touch` a source file after restoring it, before rebuilding.** A restored file with an older mtime does not get recompiled, so a clean `git status` can still be running a mutated binary — which produces false "KILLED" and false "survived" readings alike. `git checkout -- <file> && touch <file> && cmake --build build -j`.
- **Run `ctest --test-dir build --output-on-failure` before every commit.**
- **Never narrow a run with `ctest -R <target-name>`.** `catch_discover_tests` registers each CTest test under its **Catch2 test-case name**, not its executable name, so `-R contact_db` matches nothing, prints `Total Tests: 0`, and **exits 0** — a green tick over zero tests run. Discovered during Task 1 of this plan. To run one target, invoke its binary directly (`./build/tests/test_contact_db`), optionally with a Catch2 tag (`./build/tests/test_upload_guard "[jpeg]"`). The trap is specifically that `-R` with a **test binary's** name matches nothing — not that `-R` never works. Five tests here are registered with an explicit `add_test(NAME ...)` and those names do filter correctly: `contrast_css`, `export_guard_reset`, `export_guard_make_approot`, `export_content_refuses_a_missing_database` and `export_content_refuses_a_missing_database_with_a_failing_exit_code`.

---

## File Structure

**Created — `src/media/`**

| File | Responsibility |
|---|---|
| `manifest_document.{hpp,cpp}` | The manifest as an in-memory value: parse, validate, serialise. No database, no I/O beyond `exists()` |
| `manifest_writer.{hpp,cpp}` | The only writer of `media/manifest.json`: load, save, backup, atomic replace, re-scan, purge |
| `upload_guard.{hpp,cpp}` | Magic-byte type sniffing, the size cap, and JPEG/PNG re-emission from image-critical segments only |

**Created — `src/admin/`**

| File | Responsibility |
|---|---|
| `inbox_view.{hpp,cpp}` | `/admin/inbox` list and `/admin/inbox/<id>` detail |
| `media_editor.{hpp,cpp}` | `/admin/media` — assets, media items, and the upload form |
| `people_editor.{hpp,cpp}` | `/admin/media/people` — staff and alumni, and the takedown flow |

**Modified**

| File | Change |
|---|---|
| `src/media/media_scanner.{hpp,cpp}` | `scan()` rewritten on top of `manifest_document`; behaviour unchanged |
| `src/media/media_db.{hpp,cpp}` | `find_orphan_files` support: `load_asset_paths()` |
| `src/media/media_resource.cpp` | CSP and `nosniff` on every response |
| `src/contact/contact_db.{hpp,cpp}` | The inbox read/mutate surface |
| `src/widgets/render_context.hpp` | Gains `media_dir` and `manifest_writer&` |
| `src/northtown_app.{hpp,cpp}` | Owns the `manifest_writer`; passes the two new context members |
| `src/admin/admin_routes.hpp` | `media` and `inbox` flip to `implemented` |
| `src/admin/admin_shell.cpp` | Dispatches the three new paths |
| `src/admin/dashboard_view.cpp` | Unhandled-submission count, orphan-file list |
| `tests/admin_test_fixture.hpp` | Gains a temp media directory and a `manifest_writer` |
| `tests/CMakeLists.txt` | Six new test executables |
| `wt_config.template.xml` | `max-request-size` raised for uploads |
| `Caddyfile` | CSP on the `/asset/img/*` block |
| `e2e/global-setup.ts` | Fixture staff, alumni and events; publishes `/schedule` and `/alumni`; adds a draft-gate page |
| `e2e/routes.ts` | `/schedule` and `/alumni` become published; `/e2e-draft-gate` added unpublished |
| `resources/scss/` | Styles for the three new screens |
| `README.md`, `docs/known-issues.md`, `CLAUDE.md` | Documentation deliverables |

`manifest_document` is not in the spec's file table. It is split out of `manifest_writer` because the spec requires that a save "runs the full scan validation against the candidate document **in memory**" — which means startup and the CMS must share one validator, and the only way they can is if the validator knows nothing about files or databases. Writing that logic twice is how the two would drift, and the drift would be invisible until a CMS save wrote a manifest that startup then refused.

---

## Task 1: The contact inbox's database surface

**Files:**
- Modify: `src/contact/contact_db.hpp`, `src/contact/contact_db.cpp`
- Test: `tests/test_contact_db.cpp`

**Interfaces:**
- Consumes: `contact_submission_entry` from `src/contact/contact.hpp` (unchanged).
- Produces:
  - `std::vector<contact_submission_entry> contact_db::list_submissions(bool unhandled_only)` — newest first.
  - `std::size_t contact_db::unhandled_count()`
  - `bool contact_db::set_handled(long long id, bool handled)` — false when no such row.
  - `bool contact_db::remove_submission(long long id)` — false when no such row. Hard delete.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_contact_db.cpp`:

```cpp
TEST_CASE("the inbox lists submissions newest first", "[contact_db]")
{
	const temp_db db_file{"inbox-list"};
	contact_db    store{db_file.path};

	contact_submission_entry older;
	older.name        = "Older";
	older.email       = "a@example.com";
	older.subject     = "First";
	older.body        = "one";
	older.received_at = Wt::WDateTime{Wt::WDate{2026, 1, 1}, Wt::WTime{9, 0}};
	const auto older_id = store.record(older);

	contact_submission_entry newer;
	newer.name        = "Newer";
	newer.email       = "b@example.com";
	newer.subject     = "Second";
	newer.body        = "two";
	newer.received_at = Wt::WDateTime{Wt::WDate{2026, 2, 1}, Wt::WTime{9, 0}};
	const auto newer_id = store.record(newer);

	const auto all = store.list_submissions(false);
	REQUIRE(all.size() == 2);
	// Newest first: an inbox opened to answer today's mail should not have to
	// scroll past two years of it.
	CHECK(all[0].id == newer_id);
	CHECK(all[1].id == older_id);
	CHECK(all[0].subject == "Second");
}

TEST_CASE("marking a submission handled takes it out of the unhandled view", "[contact_db]")
{
	const temp_db db_file{"inbox-handled"};
	contact_db    store{db_file.path};

	contact_submission_entry entry;
	entry.name        = "Someone";
	entry.email       = "s@example.com";
	entry.subject     = "Question";
	entry.body        = "text";
	entry.received_at = Wt::WDateTime{Wt::WDate{2026, 3, 1}, Wt::WTime{9, 0}};
	const auto id     = store.record(entry);

	CHECK(store.unhandled_count() == 1);
	CHECK(store.list_submissions(true).size() == 1);

	REQUIRE(store.set_handled(id, true));
	CHECK(store.unhandled_count() == 0);
	CHECK(store.list_submissions(true).empty());
	// Still there — marking handled is not deleting.
	CHECK(store.list_submissions(false).size() == 1);
	CHECK(store.find(id).value().handled);

	// And it goes back, because "handled" is a judgement someone can revise.
	REQUIRE(store.set_handled(id, false));
	CHECK(store.unhandled_count() == 1);
}

TEST_CASE("deleting a submission removes it entirely", "[contact_db]")
{
	const temp_db db_file{"inbox-delete"};
	contact_db    store{db_file.path};

	contact_submission_entry entry;
	entry.name        = "Please Remove Me";
	entry.email       = "r@example.com";
	entry.subject     = "Takedown";
	entry.body        = "remove my message";
	entry.received_at = Wt::WDateTime{Wt::WDate{2026, 4, 1}, Wt::WTime{9, 0}};
	const auto id     = store.record(entry);

	REQUIRE(store.remove_submission(id));
	// A hard delete, for the same reason every other person-identifying record
	// on this site gets one: someone who wrote in asking to be removed should
	// not have their message retained.
	CHECK_FALSE(store.find(id).has_value());
	CHECK(store.submission_count() == 0);

	// A second delete is not an error worth throwing over, but it must report
	// that it did nothing.
	CHECK_FALSE(store.remove_submission(id));
}
```

If `tests/test_contact_db.cpp` has no `temp_db` helper, use whatever fixture the existing cases in that file already use for a database path, unchanged.

- [ ] **Step 2: Run the tests to verify they fail**

```bash
cmake --build build -j && ./build/tests/test_contact_db
```

Expected: compilation FAILS — `list_submissions`, `unhandled_count`, `set_handled` and `remove_submission` are not members of `contact_db`.

- [ ] **Step 3: Declare the surface**

In `src/contact/contact_db.hpp`, replace the stale class comment and add the four methods:

```cpp
// Submissions are stored here and read by the admin inbox
// (src/admin/inbox_view.cpp). No outbound email: a form that silently fails to
// deliver is worse than one that visibly stores.
class contact_db
{
public:
	explicit contact_db(const std::string& db_path);

	long long                               record(const contact_submission_entry& entry);
	std::optional<contact_submission_entry> find(long long id);
	std::size_t                             submission_count();

	// Newest first. Whole entries rather than a summary row: the site's entire
	// submission history is a few hundred short messages, and a summary type
	// would be a second definition of "a submission" that the detail screen
	// then has to reconcile with this one.
	std::vector<contact_submission_entry> list_submissions(bool unhandled_only);

	// What the dashboard reports. Counted in SQL rather than by measuring
	// list_submissions(), so the dashboard does not load every message body to
	// print one number.
	std::size_t unhandled_count();

	// False when no row has that id — the caller decides whether that is worth
	// a message. Neither throws: both are reachable from a URL a visitor typed.
	bool set_handled(long long id, bool handled);
	bool remove_submission(long long id);

private:
	Wt::Dbo::Session m_dbo;
};
```

Add `#include <vector>` to the header's include list.

- [ ] **Step 4: Implement**

In `src/contact/contact_db.cpp`, following the transaction and mapping style the existing `find()` uses:

```cpp
std::vector<contact_submission_entry> contact_db::list_submissions(bool unhandled_only)
{
	Wt::Dbo::Transaction transaction{m_dbo};

	auto query = m_dbo.find<contact_submission_record>();
	if(unhandled_only)
	{
		query.where("handled = ?").bind(false);
	}
	// Descending id as the tie-break, not as the sort: two submissions can
	// share a received_at (the column has second resolution and a bot can
	// submit twice inside one), and an unstable order makes a list that
	// reshuffles between two loads of the same page.
	query.orderBy("received_at desc, id desc");

	std::vector<contact_submission_entry> out;
	for(const auto& row: query.resultList())
	{
		contact_submission_entry entry;
		entry.id          = row.id();
		entry.name        = row->name;
		entry.email       = row->email;
		entry.subject     = row->subject;
		entry.body        = row->body;
		entry.received_at = row->received_at;
		entry.source_ip   = row->source_ip;
		entry.handled     = row->handled;
		out.push_back(std::move(entry));
	}
	return out;
}

std::size_t contact_db::unhandled_count()
{
	Wt::Dbo::Transaction transaction{m_dbo};
	return static_cast<std::size_t>(
	  m_dbo.find<contact_submission_record>().where("handled = ?").bind(false).resultList().size());
}

bool contact_db::set_handled(long long id, bool handled)
{
	Wt::Dbo::Transaction transaction{m_dbo};

	Wt::Dbo::ptr<contact_submission_record> row = m_dbo.find<contact_submission_record>().where("id = ?").bind(id);
	if(!row)
	{
		return false;
	}
	row.modify()->handled = handled;
	return true;
}

bool contact_db::remove_submission(long long id)
{
	Wt::Dbo::Transaction transaction{m_dbo};

	Wt::Dbo::ptr<contact_submission_record> row = m_dbo.find<contact_submission_record>().where("id = ?").bind(id);
	if(!row)
	{
		return false;
	}
	// A hard delete. This is the same takedown logic applied to the same kind
	// of request as every other person-identifying record on the site.
	row.remove();
	return true;
}
```

- [ ] **Step 5: Run the tests to verify they pass**

```bash
cmake --build build -j && ./build/tests/test_contact_db
```

Expected: PASS.

- [ ] **Step 6: Verify the tests are not vacuous**

Three separate mutations, each restored with `touch` before the next:

1. Change `orderBy("received_at desc, id desc")` to `orderBy("received_at asc, id asc")`. Expected: the newest-first case FAILS.
2. Change `remove_submission`'s `row.remove()` to `row.modify()->handled = true`. Expected: the delete case FAILS on `find(id).has_value()`.
3. Change `set_handled` to `return true;` without modifying the row. Expected: the handled case FAILS on `unhandled_count() == 0`.

```bash
git checkout -- src/contact/contact_db.cpp && touch src/contact/contact_db.cpp && cmake --build build -j
```

- [ ] **Step 7: Commit**

```bash
git add src/contact/contact_db.hpp src/contact/contact_db.cpp tests/test_contact_db.cpp
git commit -m "feat(contact): add the read and mutate surface the inbox needs"
```

---

## Task 2: The contact inbox screen

**Files:**
- Create: `src/admin/inbox_view.hpp`, `src/admin/inbox_view.cpp`
- Modify: `src/admin/admin_routes.hpp`, `src/admin/admin_shell.cpp`, `src/admin/dashboard_view.cpp`
- Create test: `tests/test_inbox_view.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `contact_db::list_submissions`, `unhandled_count`, `set_handled`, `remove_submission`, `find` (Task 1); `admin::admin_shell`, `admin::set_plain_text`, `add_table`, `add_cell`, `add_paragraph`, `add_heading` (`editor_widgets.hpp`); `add_error_summary`, `add_live_region` (`widgets/form_field.hpp`).
- Produces:
  - `std::unique_ptr<Wt::WWidget> admin::make_inbox_list(const render_context& ctx)`
  - `std::unique_ptr<Wt::WWidget> admin::make_inbox_detail(long long id, const render_context& ctx)`

- [ ] **Step 1: Write the failing test**

Create `tests/test_inbox_view.cpp`:

```cpp
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin/inbox_view.hpp"
#include "admin_test_fixture.hpp"

namespace
{
	long long add_submission(contact_db& store, const std::string& name, const std::string& body, bool handled)
	{
		contact_submission_entry entry;
		entry.name        = name;
		entry.email       = "sender@example.com";
		entry.subject     = "Subject for " + name;
		entry.body        = body;
		entry.received_at = Wt::WDateTime{Wt::WDate{2026, 5, 1}, Wt::WTime{12, 0}};
		entry.source_ip   = "203.0.113.7";
		const auto id     = store.record(entry);
		if(handled)
		{
			store.set_handled(id, true);
		}
		return id;
	}
} // namespace

TEST_CASE("the inbox renders a submission's text as plain text", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-escaping"};
	// The whole point of this screen's rendering rules. A submission is the
	// only genuinely attacker-controlled text on the site, and WText defaults
	// to XHTML — so a helper that sets the text before the format would run
	// this through Wt's XSS filter and silently drop it from the STORED
	// string, not merely from the render.
	const auto id = add_submission(fixture.contact_store,
	                               "<script>alert('name')</script>",
	                               "<script>alert('body')</script> and <b>bold</b>",
	                               false);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	// Escaped, so the browser renders it as characters rather than markup.
	CHECK(html.find("&lt;script&gt;") != std::string::npos);
	// And no live tag anywhere in the document.
	CHECK(html.find("<script>") == std::string::npos);
	CHECK(html.find("<b>bold</b>") == std::string::npos);
}

TEST_CASE("the inbox list shows every submission and marks which are handled", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-list"};
	add_submission(fixture.contact_store, "Unhandled Person", "please reply", false);
	add_submission(fixture.contact_store, "Handled Person", "already answered", true);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_list(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("Unhandled Person") != std::string::npos);
	CHECK(html.find("Handled Person") != std::string::npos);
	// The list never shows a body. A message body is the longest and most
	// person-identifying field, and an inbox that prints all of them is a
	// screen someone reads over a coach's shoulder.
	CHECK(html.find("please reply") == std::string::npos);
}

TEST_CASE("marking handled and deleting drive the store, not just the markup", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-actions"};
	const auto     id = add_submission(fixture.contact_store, "Someone", "text", false);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "inbox-mark-handled");
	CHECK(fixture.contact_store.find(id).value().handled);
	CHECK(fixture.contact_store.unhandled_count() == 0);

	click(*widget, "inbox-delete");
	CHECK_FALSE(fixture.contact_store.find(id).has_value());
}

TEST_CASE("an inbox detail path with no such submission renders nothing", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-missing"};
	auto           ctx = fixture.context();

	// nullptr, which routing turns into the site's 404 — the same answer a
	// typo gets, rather than an empty frame that looks like a working screen.
	CHECK(admin::make_inbox_detail(999, ctx) == nullptr);
}
```

- [ ] **Step 2: Add the test executable and run it to verify it fails**

Append to `tests/CMakeLists.txt`:

```cmake
# test_inbox_view — the contact inbox, including its plain-text rendering rule
add_executable(test_inbox_view test_inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/dashboard_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/sponsor_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/event_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/session_data.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_inbox_view PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/tests)
target_link_libraries(test_inbox_view PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 PkgConfig::CMARK OpenSSL::Crypto)
catch_discover_tests(test_inbox_view)
```

Copy the source and link lists from the nearest existing admin test target in that file (`test_page_editor` or `test_admin_shell`) if they differ from the above — those targets are the authority on what the admin widgets currently need to link.

```bash
cmake -S . -B build && cmake --build build -j
```

Expected: FAILS — `src/admin/inbox_view.hpp` does not exist.

- [ ] **Step 3: Write the header**

Create `src/admin/inbox_view.hpp`:

```cpp
#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "widgets/render_context.hpp"

namespace admin
{
	// The contact inbox: list at /admin/inbox, one submission at
	// /admin/inbox/<id>.
	//
	// This is the only screen in the application rendering genuinely
	// attacker-controlled text. Every field of a submission goes through
	// admin::set_plain_text, which sets TextFormat::Plain BEFORE setText() —
	// the reverse order parses the string in XHTML mode and silently drops
	// flagged markup from the stored value. That ordering shipped wrong four
	// times in sub-project 2; tests/test_inbox_view.cpp pins it here with an
	// actual <script> tag.
	//
	// Submissions never touch content::markdown_to_html.
	std::unique_ptr<Wt::WWidget> make_inbox_list(const render_context& ctx);

	// nullptr when no submission has that id, which routing turns into the
	// site's 404.
	std::unique_ptr<Wt::WWidget> make_inbox_detail(long long id, const render_context& ctx);
} // namespace admin
```

- [ ] **Step 4: Write the implementation**

Create `src/admin/inbox_view.cpp`:

```cpp
#include "inbox_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/editor_widgets.hpp"
#include "paths.hpp"
#include "widgets/form_field.hpp"

namespace admin
{
	namespace
	{
		std::string detail_path(long long id)
		{
			return std::string{paths::admin_path} + "/inbox/" + std::to_string(id);
		}

		class inbox_list_screen: public admin_shell
		{
		public:
			explicit inbox_list_screen(const render_context& ctx);

		private:
			void build();

			contact_db&           m_store;
			Wt::WContainerWidget* m_rows_host{nullptr};
		};

		inbox_list_screen::inbox_list_screen(const render_context& ctx):
		  admin_shell{screen::inbox, "Contact submissions"}, m_store{ctx.contact_store}
		{
			m_rows_host = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void inbox_list_screen::build()
		{
			m_rows_host->clear();

			const auto submissions = m_store.list_submissions(false);

			add_paragraph(m_rows_host,
			              "Messages sent through the contact form, newest first. Open one to read it, mark it "
			              "handled once someone has replied, or delete it — deleting is permanent, and it is what "
			              "to do when someone asks for their message to be removed.");

			if(submissions.empty())
			{
				add_paragraph(m_rows_host, "Nobody has sent a message through the contact form yet.")
				  ->setId("inbox-empty");
				return;
			}

			auto* const rows =
			  add_table(m_rows_host, "Contact submissions", {"Received", "From", "Subject", "Status", ""});

			for(const auto& submission: submissions)
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				add_cell(row, submission.received_at.toString("yyyy-MM-dd HH:mm").toUTF8());
				// Every one of these is person-typed and hostile by assumption.
				// add_cell routes through set_plain_text; nothing here may
				// bypass it.
				add_cell(row, submission.name);
				add_cell(row, submission.subject);
				// A word, not a colour. Colour alone must never be what carries
				// the meaning, and "Handled"/"Needs a reply" is also what a
				// screen reader announces.
				add_cell(row, submission.handled ? "Handled" : "Needs a reply");

				auto* const action = row->addNew<Wt::WContainerWidget>();
				action->setHtmlTagName("td");
				auto* const open =
				  action->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, detail_path(submission.id)});
				open->setTextFormat(Wt::TextFormat::Plain);
				// The subject in the link text, not just "Read": a screen reader
				// reading the links out of this table gets fifteen identical
				// ones otherwise.
				open->setText(Wt::WString::fromUTF8("Read the message from " + submission.name));
			}
		}

		class inbox_detail_screen: public admin_shell
		{
		public:
			inbox_detail_screen(contact_submission_entry entry, const render_context& ctx);

		private:
			void build();
			void mark(bool handled);
			void remove();

			contact_db&              m_store;
			contact_submission_entry m_entry;

			Wt::WText*            m_summary{nullptr};
			Wt::WText*            m_live{nullptr};
			Wt::WContainerWidget* m_host{nullptr};
		};

		inbox_detail_screen::inbox_detail_screen(contact_submission_entry entry, const render_context& ctx):
		  admin_shell{screen::inbox, "Contact submission"}, m_store{ctx.contact_store}, m_entry{std::move(entry)}
		{
			m_summary = add_error_summary(body(), "inbox-summary");
			m_live    = add_live_region(body());
			m_host    = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void inbox_detail_screen::build()
		{
			m_host->clear();

			auto* const back =
			  m_host->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, std::string{paths::admin_path} + "/inbox"});
			back->setTextFormat(Wt::TextFormat::Plain);
			back->setText("Back to all submissions");

			add_heading(m_host, "h2", m_entry.subject);

			auto* const facts = add_table(m_host, "Who sent this and when", {"Field", "Value"});
			const auto  add_fact = [facts](const std::string& label, const std::string& value, const std::string& id)
			{
				auto* const row = facts->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");
				auto* const header = row->addNew<Wt::WContainerWidget>();
				header->setHtmlTagName("th");
				header->setAttributeValue("scope", "row");
				set_plain_text(header->addNew<Wt::WText>(), label);
				add_cell(row, value)->setId(id);
			};

			add_fact("From", m_entry.name, "inbox-name");
			add_fact("Email", m_entry.email, "inbox-email");
			add_fact("Received", m_entry.received_at.toString("yyyy-MM-dd HH:mm").toUTF8(), "inbox-received");
			add_fact("Status", m_entry.handled ? "Handled" : "Needs a reply", "inbox-status");
			// Recorded by the contact form's rate limiter and shown because it
			// is the only thing that distinguishes a flood from fifteen people
			// writing in on the same day.
			add_fact("Sender address", m_entry.source_ip, "inbox-source-ip");

			add_heading(m_host, "h3", "Message");

			// A <pre>, so the line breaks a person typed survive, and plain
			// text, because this is the only untrusted content in the system.
			// It never goes near content::markdown_to_html: sub-project 1 drew
			// that line deliberately and this screen is where it holds.
			auto* const message = m_host->addNew<Wt::WText>();
			message->setHtmlTagName("pre");
			message->setInline(false);
			message->setStyleClass("inbox-body");
			set_plain_text(message, m_entry.body);
			message->setId("inbox-body");

			auto* const actions = m_host->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			auto* const toggle =
			  actions->addNew<Wt::WPushButton>(m_entry.handled ? "Mark as needing a reply" : "Mark as handled");
			toggle->setId("inbox-mark-handled");
			toggle->setStyleClass("button button-primary");
			const bool next = !m_entry.handled;
			toggle->clicked().connect([this, next] { mark(next); });

			auto* const destroy = actions->addNew<Wt::WPushButton>("Delete this message permanently");
			destroy->setId("inbox-delete");
			destroy->setStyleClass("button button-danger");
			destroy->clicked().connect([this] { remove(); });
		}

		void inbox_detail_screen::mark(bool handled)
		{
			if(!m_store.set_handled(m_entry.id, handled))
			{
				set_plain_text(m_summary, "This message is no longer in the inbox — someone else deleted it.");
				m_summary->show();
				m_summary->setFocus();
				return;
			}
			m_entry.handled = handled;
			m_summary->hide();
			set_plain_text(m_live, handled ? "Marked as handled." : "Marked as needing a reply.");
			build();
		}

		void inbox_detail_screen::remove()
		{
			if(!m_store.remove_submission(m_entry.id))
			{
				set_plain_text(m_summary, "This message is no longer in the inbox — someone else deleted it.");
				m_summary->show();
				m_summary->setFocus();
				return;
			}

			m_host->clear();
			m_summary->hide();
			set_plain_text(m_live, "The message was deleted. It cannot be recovered.");
			// Nothing left to act on, so the screen says so and offers the way
			// back rather than leaving an empty frame that looks broken.
			add_paragraph(m_host, "This message has been deleted permanently.")->setId("inbox-deleted");
			auto* const back =
			  m_host->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, std::string{paths::admin_path} + "/inbox"});
			back->setTextFormat(Wt::TextFormat::Plain);
			back->setText("Back to all submissions");
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_inbox_list(const render_context& ctx)
	{
		return std::make_unique<inbox_list_screen>(ctx);
	}

	std::unique_ptr<Wt::WWidget> make_inbox_detail(long long id, const render_context& ctx)
	{
		auto entry = ctx.contact_store.find(id);
		if(!entry.has_value())
		{
			return nullptr;
		}
		return std::make_unique<inbox_detail_screen>(std::move(*entry), ctx);
	}
} // namespace admin
```

- [ ] **Step 5: Route it**

In `src/admin/admin_routes.hpp`, flip the inbox row:

```cpp
	  {screen::inbox, "/admin/inbox", "Inbox", true},
```

In `src/admin/admin_shell.cpp`, add `#include "admin/inbox_view.hpp"` and, alongside the other prefix matches before `find_screen`:

```cpp
		if(path.starts_with("/admin/inbox/"))
		{
			const auto id = parse_id(std::string_view{path}.substr(std::string_view{"/admin/inbox/"}.size()));
			return id.has_value() ? make_inbox_detail(*id, ctx) : nullptr;
		}
```

and a case in the switch:

```cpp
			case screen::inbox:
			{
				return make_inbox_list(ctx);
			}
```

- [ ] **Step 6: Put the unhandled count on the dashboard**

In `src/admin/dashboard_view.cpp`: capture `ctx.contact_store` as a new `contact_db& m_contact;` member initialised from `ctx.contact_store`, read the count inside the existing `try` block that gathers everything else —

```cpp
				unhandled = static_cast<int>(m_contact.unhandled_count());
```

declared as `int unhandled = 0;` beside `markers`, and add the row after the existing counts:

```cpp
			add_count_row("Contact messages needing a reply", unhandled, "count-unhandled");
```

Add `#include "contact/contact_db.hpp"` if it is not already reached through `render_context.hpp`.

- [ ] **Step 7: Run the tests to verify they pass**

```bash
cmake --build build -j && ./build/tests/test_inbox_view && ./build/tests/test_admin_shell && ./build/tests/test_dashboard_view 2>/dev/null || ctest --test-dir build --output-on-failure
```

Expected: PASS.

- [ ] **Step 8: Verify the tests are not vacuous**

The escaping test is the one that matters. Mutate `inbox_view.cpp`'s message rendering to the wrong order and confirm the test fails:

```cpp
			message->setText(Wt::WString::fromUTF8(m_entry.body));
			message->setTextFormat(Wt::TextFormat::Plain);
```

Expected: the escaping case FAILS — the `<b>bold</b>` assertion, or the `&lt;script&gt;` one, depending on what Wt's filter drops. If it does *not* fail, stop and investigate before going further: that would mean the test cannot see the defect it exists for.

Then, separately: make `make_inbox_detail` return a screen for a missing id (construct from a default `contact_submission_entry`) and confirm the missing-id case FAILS. And make `inbox_detail_screen::remove()` call `set_handled(m_entry.id, true)` instead of `remove_submission` and confirm the actions case FAILS.

```bash
git checkout -- src/admin/inbox_view.cpp && touch src/admin/inbox_view.cpp && cmake --build build -j
```

- [ ] **Step 9: Commit**

```bash
git add src/admin/inbox_view.hpp src/admin/inbox_view.cpp src/admin/admin_routes.hpp \
        src/admin/admin_shell.cpp src/admin/dashboard_view.cpp \
        tests/test_inbox_view.cpp tests/CMakeLists.txt
git commit -m "feat(admin): read, answer and delete contact submissions"
```

---

## Task 3: Split the manifest into a value, a parser and a validator

**Files:**
- Create: `src/media/manifest_document.hpp`, `src/media/manifest_document.cpp`
- Modify: `src/media/media_scanner.cpp` (rewritten on top of the new pieces), `src/media/media_scanner.hpp` (comment only)
- Create test: `tests/test_manifest_document.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `asset_entry`, `media_item_entry`, `alumni_entry`, `staff_entry` from `src/media/asset.hpp`.
- Produces:
  - `struct media::manifest_document { std::vector<asset_entry> assets; std::vector<media_item_entry> media_items; std::vector<alumni_entry> alumni; std::vector<staff_entry> staff; };`
  - `struct media::parse_result { manifest_document document; std::vector<std::string> errors; };`
  - `media::parse_result media::parse_manifest(const std::string& text, const std::string& source_name)`
  - `std::vector<std::string> media::validate_manifest(const manifest_document& candidate, const std::filesystem::path& media_dir, manifest_document& accepted)`

**Why this task exists before any writing happens.** The spec requires that a CMS save "runs the full scan validation against the candidate document **in memory**, and refuses with field-level errors if it would not come back clean". A CMS capable of writing a manifest that startup then refuses is a CMS capable of silently disabling takedowns for every category at once. The only way startup and the CMS can be guaranteed to agree is if there is exactly one validator and it knows nothing about files being written or databases being upserted.

**This task changes no behaviour.** `tests/test_media_scanner.cpp` is the regression gate and must pass unmodified at the end of it.

- [ ] **Step 1: Write the failing test**

Create `tests/test_manifest_document.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <unistd.h>

#include "media/manifest_document.hpp"

namespace
{
	// A directory that cleans itself up, holding whatever image files a case
	// needs to exist for validation to accept an asset.
	struct temp_media_dir
	{
		std::filesystem::path path;

		explicit temp_media_dir(const std::string& stem):
		  path{std::filesystem::temp_directory_path()
		       / (stem + "-" + std::to_string(::getpid()) + "-" + std::to_string(next_serial()))}
		{
			std::filesystem::create_directories(path / "img");
		}

		~temp_media_dir()
		{
			std::error_code ec;
			std::filesystem::remove_all(path, ec);
		}

		temp_media_dir(const temp_media_dir&)            = delete;
		temp_media_dir& operator=(const temp_media_dir&) = delete;

		void write_image(const std::string& relative) const
		{
			std::ofstream out{path / relative, std::ios::binary};
			out << "not really an image, but a real file";
		}

	private:
		static int next_serial()
		{
			static int counter = 0;
			return counter++;
		}
	};
} // namespace

TEST_CASE("parsing reads every category out of a manifest", "[manifest]")
{
	const std::string text = R"({
	  "assets": [{"key": "logo.site", "file": "img/logo.png", "alt": "The team logo", "credit": "A photographer", "width": 10, "height": 20}],
	  "media_items": [{"album": "2025", "caption": "At competition", "asset_key": "logo.site", "year": 2025, "ordinal": 1}],
	  "alumni": [{"name": "A Person", "team_role": "Driver", "note": "Studying engineering", "asset_key": "logo.site", "grad_year": 2020, "published": true}],
	  "staff": [{"name": "A Coach", "role": "Head coach", "email": "coach@example.edu", "ordinal": 1, "published": true}]
	})";

	const auto parsed = media::parse_manifest(text, "test");
	CHECK(parsed.errors.empty());

	REQUIRE(parsed.document.assets.size() == 1);
	CHECK(parsed.document.assets[0].key == "logo.site");
	CHECK(parsed.document.assets[0].path == "img/logo.png");
	CHECK(parsed.document.assets[0].alt_text == "The team logo");
	CHECK(parsed.document.assets[0].credit == "A photographer");
	CHECK(parsed.document.assets[0].width == 10);
	CHECK(parsed.document.assets[0].height == 20);

	REQUIRE(parsed.document.media_items.size() == 1);
	CHECK(parsed.document.media_items[0].album == "2025");
	CHECK(parsed.document.media_items[0].year == 2025);

	REQUIRE(parsed.document.alumni.size() == 1);
	CHECK(parsed.document.alumni[0].name == "A Person");
	CHECK(parsed.document.alumni[0].grad_year == 2020);
	CHECK(parsed.document.alumni[0].published);

	REQUIRE(parsed.document.staff.size() == 1);
	CHECK(parsed.document.staff[0].email == "coach@example.edu");
}

TEST_CASE("parsing never throws on malformed input", "[manifest]")
{
	// scan() runs at server startup, where one typo'd manifest must not stop
	// the site from booting — and a CMS save must report a problem rather than
	// take down the session that made it.
	CHECK_FALSE(media::parse_manifest("{ not json", "test").errors.empty());
	CHECK_FALSE(media::parse_manifest(R"({"assets": "a string"})", "test").errors.empty());
	CHECK_FALSE(media::parse_manifest(R"({"assets": ["a string"]})", "test").errors.empty());
	CHECK(media::parse_manifest("{}", "test").errors.empty());
}

TEST_CASE("validation refuses an asset with empty alt text", "[manifest]")
{
	const temp_media_dir media_dir{"manifest-alt"};
	media_dir.write_image("img/logo.png");

	media::manifest_document candidate;
	asset_entry              described;
	described.key      = "logo.described";
	described.path     = "img/logo.png";
	described.alt_text = "The team logo";
	asset_entry bare;
	bare.key  = "logo.bare";
	bare.path = "img/logo.png";
	candidate.assets = {described, bare};

	media::manifest_document accepted;
	const auto               errors = media::validate_manifest(candidate, media_dir.path, accepted);

	// The accessibility gate. An asset without alt text never enters the
	// database, so a page can never render it bare.
	REQUIRE(errors.size() == 1);
	CHECK(errors[0].find("logo.bare") != std::string::npos);
	CHECK(errors[0].find("alt") != std::string::npos);

	// The described one still got through. Validation reports what is wrong; it
	// does not discard everything because one entry was.
	REQUIRE(accepted.assets.size() == 1);
	CHECK(accepted.assets[0].key == "logo.described");
}

TEST_CASE("validation refuses an asset outside img/ and one with no file on disk", "[manifest]")
{
	const temp_media_dir media_dir{"manifest-paths"};

	media::manifest_document candidate;
	asset_entry              escaping;
	escaping.key      = "escaping";
	escaping.path     = "../manifest.json";
	escaping.alt_text = "described";
	asset_entry missing;
	missing.key      = "missing";
	missing.path     = "img/absent.png";
	missing.alt_text = "described";
	candidate.assets = {escaping, missing};

	media::manifest_document accepted;
	const auto               errors = media::validate_manifest(candidate, media_dir.path, accepted);

	REQUIRE(errors.size() == 2);
	CHECK(errors[0].find("img/") != std::string::npos);
	CHECK(errors[1].find("not found") != std::string::npos);
	// The key, never the path: an operator-chosen filename like
	// "jane-smith-2024.jpg" is person-identifying and this string reaches a log.
	CHECK(errors[1].find("absent.png") == std::string::npos);
	CHECK(accepted.assets.empty());
}

TEST_CASE("validation refuses a duplicate staff entry without naming the person", "[manifest]")
{
	const temp_media_dir media_dir{"manifest-staff"};

	media::manifest_document candidate;
	staff_entry              first;
	first.name      = "A Coach";
	first.role      = "Head coach";
	first.ordinal   = 1;
	first.published = true;
	staff_entry second = first;
	second.ordinal     = 2;
	second.published   = false;
	candidate.staff    = {first, second};

	media::manifest_document accepted;
	const auto               errors = media::validate_manifest(candidate, media_dir.path, accepted);

	REQUIRE(errors.size() == 1);
	// The ordinal, not the name. This string reaches stderr and from there the
	// container log; a real person's name belongs in the manifest, not in logs
	// an operator did not choose to expose.
	CHECK(errors[0].find("A Coach") == std::string::npos);
	CHECK(errors[0].find("ordinal 2") != std::string::npos);

	// First entry wins, including its published flag — the one way an unrelated
	// edit could otherwise republish someone who opted out.
	REQUIRE(accepted.staff.size() == 1);
	CHECK(accepted.staff[0].published);
}

TEST_CASE("validation refuses entries missing the field that identifies them", "[manifest]")
{
	const temp_media_dir media_dir{"manifest-identity"};

	media::manifest_document candidate;
	candidate.assets.push_back({});                       // no key
	candidate.media_items.push_back({});                  // no asset_key
	candidate.alumni.push_back({});                       // no name
	candidate.staff.push_back({});                        // no name

	media::manifest_document accepted;
	const auto               errors = media::validate_manifest(candidate, media_dir.path, accepted);

	CHECK(errors.size() == 4);
	CHECK(accepted.assets.empty());
	CHECK(accepted.media_items.empty());
	CHECK(accepted.alumni.empty());
	CHECK(accepted.staff.empty());
}
```

- [ ] **Step 2: Add the test target and run it to verify it fails**

Append to `tests/CMakeLists.txt`:

```cmake
# test_manifest_document — the manifest as a value: parse, validate, serialise.
# No database and no writing; this is the validator both startup and the CMS use.
add_executable(test_manifest_document test_manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp)
target_include_directories(test_manifest_document PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_manifest_document PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_manifest_document)
```

```bash
cmake -S . -B build && cmake --build build -j
```

Expected: FAILS — `src/media/manifest_document.hpp` does not exist.

- [ ] **Step 3: Write the header**

Create `src/media/manifest_document.hpp`:

```cpp
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "asset.hpp"

namespace media
{
	// media/manifest.json as an in-memory value.
	//
	// Split out of media_scanner so there is exactly ONE implementation of
	// "is this manifest acceptable", usable both at startup (scan) and against
	// a candidate document the CMS has not written yet (manifest_writer).
	//
	// This matters more than it sounds. A single error anywhere in the manifest
	// disables reconciliation for EVERY category — so a CMS able to write a
	// manifest that startup then refuses would be a CMS able to silently
	// disable takedowns. The only way the two can be guaranteed to agree is if
	// they run the same code, which is why nothing in this file touches a
	// database or writes a file.
	struct manifest_document
	{
		std::vector<asset_entry>      assets;
		std::vector<media_item_entry> media_items;
		std::vector<alumni_entry>     alumni;
		std::vector<staff_entry>      staff;
	};

	struct parse_result
	{
		manifest_document        document;
		std::vector<std::string> errors;
	};

	// Structure only: is this JSON, is each declared array an array, is each
	// element an object. Field-level rules are validate_manifest's job.
	//
	// Never throws. Wt::Json's conversion operators throw TypeException on a
	// type mismatch, and this runs at server startup where one typo'd manifest
	// must not stop the site from booting, and inside a Wt event handler where
	// an escaping exception is a 500 rather than a message.
	//
	// `source_name` appears in error text so a reader knows which document
	// failed — a file path at startup, something like "the form you just
	// submitted" from the CMS.
	parse_result parse_manifest(const std::string& text, const std::string& source_name);

	// Field-level rules, in the order scan() has always applied them: assets,
	// then media items, then alumni, then staff.
	//
	// Entries that pass are appended to `accepted`; entries that fail are named
	// in the returned errors and left out. A caller that requires a clean
	// document (the CMS) checks that the result is empty. A caller that
	// tolerates a dirty one (startup) upserts `accepted` and skips
	// reconciliation — which is what keeps a typo from being mistaken for
	// "everything was removed".
	//
	// `media_dir` is consulted only to check that each asset's file exists.
	std::vector<std::string> validate_manifest(const manifest_document&     candidate,
	                                           const std::filesystem::path& media_dir,
	                                           manifest_document&           accepted);

} // namespace media
```

`serialise_manifest` is **not** declared here — Task 4 adds its declaration and its definition together. Nothing in this task needs it, and a header declaring a function no translation unit defines either fails to link or invites a stub that does nothing, which is dead code however temporary.

- [ ] **Step 4: Write the implementation**

Create `src/media/manifest_document.cpp`. Move the four `get_*` helpers and the two structural guards out of `media_scanner.cpp` verbatim — they are already correct and already carry their reasoning:

```cpp
#include "manifest_document.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Value.h>

#include <set>
#include <sstream>
#include <string>
#include <utility>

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
	// and parsing must never throw. Every structural conversion is therefore
	// type-checked first, and a mismatch becomes an error entry.
	//
	// The scalar getters above need no such guard — toString()/toNumber()/
	// toBool() coerce and fall back rather than throwing.
	const Wt::Json::Array* array_field(const Wt::Json::Object& root, const char* name, std::vector<std::string>& errors)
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

	const Wt::Json::Object* object_element(const Wt::Json::Value& value, const char* field, std::vector<std::string>& errors)
	{
		if(value.type() != Wt::Json::Type::Object)
		{
			errors.push_back(std::string{"media: '"} + field + "' contains an entry that is not an object");
			return nullptr;
		}
		return &static_cast<const Wt::Json::Object&>(value);
	}

	// JSON string escaping. Written out rather than delegated to Wt::Json
	// because Wt's serialiser emits an object's members in its own container
	// order, and this file's whole purpose is a stable, diffable key order.
	std::string quote(const std::string& value)
	{
		std::string out;
		out.reserve(value.size() + 2);
		out.push_back('"');
		for(const unsigned char c: value)
		{
			switch(c)
			{
				case '"':
					out += "\\\"";
					break;
				case '\\':
					out += "\\\\";
					break;
				case '\n':
					out += "\\n";
					break;
				case '\r':
					out += "\\r";
					break;
				case '\t':
					out += "\\t";
					break;
				default:
					if(c < 0x20)
					{
						// Control characters have no literal form in JSON.
						// \u escapes rather than dropping them: a caption with
						// a stray control character must round-trip, not be
						// silently rewritten.
						static const char* const digits = "0123456789abcdef";
						out += "\\u00";
						out.push_back(digits[(c >> 4) & 0xF]);
						out.push_back(digits[c & 0xF]);
					}
					else
					{
						// UTF-8 continuation bytes pass through untouched: the
						// manifest is UTF-8 and JSON permits raw UTF-8 in
						// strings, so re-encoding names with non-ASCII
						// characters would be a change with no benefit.
						out.push_back(static_cast<char>(c));
					}
					break;
			}
		}
		out.push_back('"');
		return out;
	}
} // namespace

namespace media
{
	parse_result parse_manifest(const std::string& text, const std::string& source_name)
	{
		parse_result result;

		Wt::Json::Object root;
		try
		{
			Wt::Json::parse(text, root);
		}
		catch(const std::exception& e)
		{
			result.errors.push_back("media: " + source_name + " is not valid JSON: " + e.what());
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
				asset_entry e;
				e.key      = get_string(*entry, "key");
				e.path     = get_string(*entry, "file");
				e.alt_text = get_string(*entry, "alt");
				e.credit   = get_string(*entry, "credit");
				e.width    = get_int(*entry, "width");
				e.height   = get_int(*entry, "height");
				result.document.assets.push_back(std::move(e));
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
				media_item_entry e;
				e.album     = get_string(*entry, "album");
				e.caption   = get_string(*entry, "caption");
				e.asset_key = get_string(*entry, "asset_key");
				e.year      = get_int(*entry, "year");
				e.ordinal   = get_int(*entry, "ordinal");
				result.document.media_items.push_back(std::move(e));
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
				alumni_entry e;
				e.name      = get_string(*entry, "name");
				e.team_role = get_string(*entry, "team_role");
				e.note      = get_string(*entry, "note");
				e.asset_key = get_string(*entry, "asset_key");
				e.grad_year = get_int(*entry, "grad_year");
				e.published = get_bool(*entry, "published");
				result.document.alumni.push_back(std::move(e));
			}
		}

		if(const Wt::Json::Array* const staff = array_field(root, "staff", result.errors); staff != nullptr)
		{
			for(const Wt::Json::Value& value: *staff)
			{
				const Wt::Json::Object* const entry = object_element(value, "staff", result.errors);
				if(entry == nullptr)
				{
					continue;
				}
				staff_entry e;
				e.name      = get_string(*entry, "name");
				e.role      = get_string(*entry, "role");
				e.email     = get_string(*entry, "email");
				e.ordinal   = get_int(*entry, "ordinal");
				e.published = get_bool(*entry, "published");
				result.document.staff.push_back(std::move(e));
			}
		}

		return result;
	}

	std::vector<std::string> validate_manifest(const manifest_document&     candidate,
	                                           const std::filesystem::path& media_dir,
	                                           manifest_document&           accepted)
	{
		std::vector<std::string> errors;

		for(const auto& e: candidate.assets)
		{
			if(e.key.empty())
			{
				errors.push_back("media: asset with no key");
				continue;
			}
			// Assets are served from <media-dir>/img/ only (see
			// media_resource::safe_resolve). A "file" pointing outside that
			// tree would either 404 at render time or, worse, name something
			// that happens to resolve — so it fails loudly here instead.
			if(e.path.rfind("img/", 0) != 0)
			{
				errors.push_back("media: asset '" + e.key + "' file must be under img/: " + e.path);
				continue;
			}
			// Alt text is the accessibility gate. An asset without it never
			// enters the database, so a page can never render it bare.
			if(e.alt_text.empty())
			{
				errors.push_back("media: asset '" + e.key + "' has empty alt text");
				continue;
			}
			if(!std::filesystem::exists(media_dir / e.path))
			{
				// The key, not the path: an operator-chosen filename like
				// "jane-smith-2024.jpg" would otherwise land in a log line.
				errors.push_back("media: asset '" + e.key + "' file not found on disk");
				continue;
			}
			accepted.assets.push_back(e);
		}

		for(const auto& e: candidate.media_items)
		{
			if(e.asset_key.empty())
			{
				errors.push_back("media: media_item with no asset_key");
				continue;
			}
			accepted.media_items.push_back(e);
		}

		for(const auto& e: candidate.alumni)
		{
			if(e.name.empty())
			{
				errors.push_back("media: alumni entry with no name");
				continue;
			}
			accepted.alumni.push_back(e);
		}

		// A same-(name, role) collision within one manifest would otherwise
		// silently overwrite an earlier entry's published flag — the one way an
		// unrelated edit could republish someone who opted out. Reported, not
		// merged: the first entry wins.
		std::set<std::pair<std::string, std::string>> seen_staff;
		for(const auto& e: candidate.staff)
		{
			if(e.name.empty())
			{
				errors.push_back("media: staff entry with no name");
				continue;
			}
			if(!seen_staff.insert({e.name, e.role}).second)
			{
				// The ordinal, not the name: this line reaches stderr and, from
				// there, the container log.
				errors.push_back("media: duplicate staff entry at ordinal " + std::to_string(e.ordinal) +
				                 " — the later entry would silently overwrite the earlier one, "
				                 "including its published flag");
				continue;
			}
			accepted.staff.push_back(e);
		}

		return errors;
	}
} // namespace media
```

Do **not** add a `serialise_manifest` stub. Task 4 adds its declaration and definition in one step.

- [ ] **Step 5: Rewrite `scan()` on top of the split**

Replace the whole body of `media::scan` in `src/media/media_scanner.cpp` with the composition, and delete the helpers that moved:

```cpp
#include "media_scanner.hpp"

#include <fstream>
#include <set>
#include <sstream>
#include <utility>

#include "manifest_document.hpp"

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

		auto parsed = parse_manifest(text, manifest_path.string());
		result.errors = std::move(parsed.errors);

		// The same validator manifest_writer runs against a candidate document
		// before it writes one. That is the whole reason this is a shared
		// function rather than logic inlined here: a CMS that could write a
		// manifest this scan then refuses would silently disable takedowns for
		// every category at once.
		manifest_document accepted;
		for(auto& error: validate_manifest(parsed.document, media_dir, accepted))
		{
			result.errors.push_back(std::move(error));
		}

		// Identities actually upserted. Reconciliation below prunes anything in
		// the store whose identity is not in these lists — but only when the
		// whole scan came back with zero errors.
		std::vector<std::string>                      seen_asset_keys;
		std::vector<std::string>                      seen_media_item_keys;
		std::vector<std::pair<std::string, int>>      seen_alumni;
		std::vector<std::pair<std::string, std::string>> seen_staff;

		for(const auto& e: accepted.assets)
		{
			db.upsert_asset(e);
			++result.assets_upserted;
			seen_asset_keys.push_back(e.key);
		}
		for(const auto& e: accepted.media_items)
		{
			db.upsert_media_item(e);
			++result.media_items_upserted;
			seen_media_item_keys.push_back(e.asset_key);
		}
		for(const auto& e: accepted.alumni)
		{
			db.upsert_alumni(e);
			++result.alumni_upserted;
			seen_alumni.emplace_back(e.name, e.grad_year);
		}
		for(const auto& e: accepted.staff)
		{
			db.upsert_staff(e);
			++result.staff_upserted;
			seen_staff.emplace_back(e.name, e.role);
		}

		// Reconcile: the manifest is the source of truth, so an entry removed
		// from it must disappear from the site. This is how a takedown request
		// is honoured.
		//
		// ONLY when the scan was clean. A manifest that failed to parse, or one
		// file among several that did, would otherwise look like "everything
		// was removed" and wipe the store — turning a typo into a data-loss
		// event.
		if(result.errors.empty())
		{
			result.assets_removed      = db.prune_assets(seen_asset_keys);
			result.staff_removed       = db.prune_staff(seen_staff);
			result.alumni_removed      = db.prune_alumni(seen_alumni);
			result.media_items_removed = db.prune_media_items(seen_media_item_keys);
		}
		else
		{
			result.reconciliation_skipped = true;
		}

		return result;
	}

	// find_unresolved is unchanged — leave the existing definition in place.
} // namespace media
```

Keep the existing `find_unresolved` body exactly as it is, and keep its `#include <algorithm>`.

Add `manifest_document.cpp` to every test target in `tests/CMakeLists.txt` that already lists `media_scanner.cpp` — at time of writing that is `test_media_scanner`, `test_media_db`, `test_media_resource`, `test_admin_shell`, `test_page_editor`, `test_entity_editors`, `test_history_view`, `test_content_export`, and the new `test_inbox_view`. Find them with:

```bash
grep -n "media_scanner.cpp" tests/CMakeLists.txt
```

- [ ] **Step 6: Run every media test to verify nothing changed**

```bash
cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure
```

Expected: PASS, including `tests/test_media_scanner.cpp` **unmodified**. That file is the regression gate for this task: it is what proves the split changed no behaviour.

If a case in it fails on the *order* of `errors`, stop and read it. Parse errors now all precede validation errors, where before they interleaved by category. Fix by making the assertion order-independent only if the case was asserting on ordering incidentally; if a case genuinely depends on the old interleaving, the split has changed observable behaviour and that needs saying out loud rather than editing away.

- [ ] **Step 7: Verify the new tests are not vacuous**

Four mutations, each restored with `touch` before the next:

1. In `validate_manifest`, delete the `e.alt_text.empty()` arm. Expected: the alt-text case FAILS.
2. Change the duplicate-staff message to include `e.name`. Expected: the duplicate-staff case FAILS on the "does not name the person" assertion.
3. Change `e.path.rfind("img/", 0) != 0` to `false`. Expected: the paths case FAILS.
4. In `parse_manifest`, remove the `try`/`catch` around `Wt::Json::parse`. Expected: the never-throws case FAILS by terminating the test binary — which is itself the finding, and is why that guard exists.

```bash
git checkout -- src/media/manifest_document.cpp && touch src/media/manifest_document.cpp && cmake --build build -j
```

- [ ] **Step 8: Commit**

```bash
git add src/media/manifest_document.hpp src/media/manifest_document.cpp src/media/media_scanner.cpp \
        tests/test_manifest_document.cpp tests/CMakeLists.txt
git commit -m "refactor(media): make the manifest a value with one shared validator"
```

---

## Task 4: Serialise a manifest with stable key ordering

**Files:**
- Modify: `src/media/manifest_document.hpp`, `src/media/manifest_document.cpp`
- Test: `tests/test_manifest_document.cpp`

**Interfaces:**
- Consumes: `media::manifest_document`, `media::parse_manifest` (Task 3).
- Produces: `std::string media::serialise_manifest(const manifest_document& document)` — pretty-printed, tab-indented, keys in declared order, round-trips through `parse_manifest`.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_manifest_document.cpp`:

```cpp
TEST_CASE("serialising round-trips through the parser", "[manifest]")
{
	media::manifest_document original;

	asset_entry asset;
	asset.key      = "logo.site";
	asset.path     = "img/logo.png";
	asset.alt_text = R"(A logo with "quotes", a backslash \ and a
newline)";
	asset.credit   = "A photographer";
	asset.width    = 800;
	asset.height   = 600;
	original.assets.push_back(asset);

	media_item_entry item;
	item.album     = "2025";
	item.caption   = "At the regional";
	item.asset_key = "logo.site";
	item.year      = 2025;
	item.ordinal   = 3;
	original.media_items.push_back(item);

	alumni_entry alumnus;
	alumnus.name      = "A Person";
	alumnus.team_role = "Driver";
	alumnus.note      = "Studying engineering";
	alumnus.asset_key = "logo.site";
	alumnus.grad_year = 2020;
	alumnus.published = true;
	original.alumni.push_back(alumnus);

	staff_entry coach;
	coach.name      = "A Coach";
	coach.role      = "Head coach";
	coach.email     = "coach@example.edu";
	coach.ordinal   = 1;
	coach.published = false;
	original.staff.push_back(coach);

	const auto text   = media::serialise_manifest(original);
	const auto parsed = media::parse_manifest(text, "round trip");
	REQUIRE(parsed.errors.empty());

	REQUIRE(parsed.document.assets.size() == 1);
	CHECK(parsed.document.assets[0].key == asset.key);
	CHECK(parsed.document.assets[0].path == asset.path);
	// The awkward one. A caption or an alt text is person-typed and can contain
	// anything; a serialiser that loses a quote or a newline silently rewrites
	// what someone wrote about a photograph of their child.
	CHECK(parsed.document.assets[0].alt_text == asset.alt_text);
	CHECK(parsed.document.assets[0].credit == asset.credit);
	CHECK(parsed.document.assets[0].width == 800);
	CHECK(parsed.document.assets[0].height == 600);

	REQUIRE(parsed.document.media_items.size() == 1);
	CHECK(parsed.document.media_items[0].caption == item.caption);
	CHECK(parsed.document.media_items[0].ordinal == 3);

	REQUIRE(parsed.document.alumni.size() == 1);
	CHECK(parsed.document.alumni[0].name == alumnus.name);
	CHECK(parsed.document.alumni[0].note == alumnus.note);
	CHECK(parsed.document.alumni[0].grad_year == 2020);
	CHECK(parsed.document.alumni[0].published);

	REQUIRE(parsed.document.staff.size() == 1);
	CHECK(parsed.document.staff[0].email == coach.email);
	CHECK_FALSE(parsed.document.staff[0].published);
}

TEST_CASE("serialising is byte-stable and orders keys the same way every time", "[manifest]")
{
	media::manifest_document document;
	asset_entry              asset;
	asset.key      = "logo.site";
	asset.path     = "img/logo.png";
	asset.alt_text = "The team logo";
	document.assets.push_back(asset);

	const auto once  = media::serialise_manifest(document);
	const auto twice = media::serialise_manifest(document);
	// Byte-stable, so an export that changed nothing produces no diff. A
	// serialiser whose key order follows a hash container's iteration order
	// produces a different file on a different build.
	CHECK(once == twice);

	// Declared order, so a hand-diff of a backup against the live file is
	// readable rather than a reshuffle.
	CHECK(once.find(R"("key")") < once.find(R"("file")"));
	CHECK(once.find(R"("file")") < once.find(R"("alt")"));
	CHECK(once.find(R"("assets")") < once.find(R"("media_items")"));
	CHECK(once.find(R"("media_items")") < once.find(R"("alumni")"));
	CHECK(once.find(R"("alumni")") < once.find(R"("staff")"));
}

TEST_CASE("an empty manifest serialises to something that parses", "[manifest]")
{
	// The state a fresh media store starts in, and the state a takedown of the
	// last remaining person leaves behind. Neither may produce a file that
	// startup then refuses.
	const auto text   = media::serialise_manifest(media::manifest_document{});
	const auto parsed = media::parse_manifest(text, "empty");
	CHECK(parsed.errors.empty());
	CHECK(parsed.document.assets.empty());
	CHECK(parsed.document.staff.empty());
}
```

- [ ] **Step 2: Run the tests to verify they fail**

```bash
cmake --build build -j && ./build/tests/test_manifest_document
```

Expected: compilation FAILS — `serialise_manifest` is not declared. Task 3 deliberately left it out so that its declaration and definition land together.

- [ ] **Step 3: Implement**

Declare `serialise_manifest` in `src/media/manifest_document.hpp`, at the end of the `media` namespace:

```cpp
	// The document as JSON, pretty-printed with stable key ordering so that
	// hand-diffing a backup against the live file stays readable.
	//
	// HAND-APPLIED FORMATTING IS LOST when the CMS saves. That is the accepted
	// cost of letting the CMS own writes; README.md says so.
	std::string serialise_manifest(const manifest_document& document);
```

Then define it in `src/media/manifest_document.cpp`. Add these helpers to the anonymous namespace, beside `quote`:

```cpp
	// One "key": value pair at one indent level, with the trailing comma
	// managed by the caller through `last`.
	void emit(std::string& out, const char* key, const std::string& value, bool last)
	{
		out += "\t\t\t";
		out += quote(key);
		out += ": ";
		out += quote(value);
		out += last ? "\n" : ",\n";
	}

	void emit(std::string& out, const char* key, int value, bool last)
	{
		out += "\t\t\t";
		out += quote(key);
		out += ": ";
		out += std::to_string(value);
		out += last ? "\n" : ",\n";
	}

	void emit(std::string& out, const char* key, bool value, bool last)
	{
		out += "\t\t\t";
		out += quote(key);
		out += ": ";
		out += value ? "true" : "false";
		out += last ? "\n" : ",\n";
	}

	// An array of objects, or "[]" when empty. `write_entry` emits one
	// object's members; this owns the punctuation between them, which is the
	// part that is easy to get wrong by hand and impossible to get wrong twice.
	template<class Entry, class Writer>
	void emit_array(std::string&              out,
	                const char*               name,
	                const std::vector<Entry>& entries,
	                Writer                    write_entry,
	                bool                      last)
	{
		out += "\t";
		out += quote(name);
		out += ": ";
		if(entries.empty())
		{
			out += last ? "[]\n" : "[],\n";
			return;
		}

		out += "[\n";
		for(std::size_t i = 0; i < entries.size(); ++i)
		{
			out += "\t\t{\n";
			write_entry(out, entries[i]);
			out += "\t\t}";
			out += i + 1 == entries.size() ? "\n" : ",\n";
		}
		out += "\t]";
		out += last ? "\n" : ",\n";
	}
```

And the function itself:

```cpp
namespace media
{
	std::string serialise_manifest(const manifest_document& document)
	{
		// Written out by hand rather than through Wt::Json::serialize, because
		// Wt emits an object's members in its own container order and this
		// file's whole purpose is a stable, hand-diffable one. The key order
		// below matches the order the fields are declared in asset.hpp, and
		// matches what scripts/provision-media.sh tells an operator to write.
		//
		// HAND-APPLIED FORMATTING IS LOST when the CMS saves. That is the
		// accepted cost of letting the CMS own writes.
		std::string out = "{\n";

		emit_array(out,
		           "assets",
		           document.assets,
		           [](std::string& buffer, const asset_entry& e)
		           {
			           emit(buffer, "key", e.key, false);
			           emit(buffer, "file", e.path, false);
			           emit(buffer, "alt", e.alt_text, false);
			           emit(buffer, "credit", e.credit, false);
			           emit(buffer, "width", e.width, false);
			           emit(buffer, "height", e.height, true);
		           },
		           false);

		emit_array(out,
		           "media_items",
		           document.media_items,
		           [](std::string& buffer, const media_item_entry& e)
		           {
			           emit(buffer, "album", e.album, false);
			           emit(buffer, "asset_key", e.asset_key, false);
			           emit(buffer, "caption", e.caption, false);
			           emit(buffer, "year", e.year, false);
			           emit(buffer, "ordinal", e.ordinal, true);
		           },
		           false);

		emit_array(out,
		           "alumni",
		           document.alumni,
		           [](std::string& buffer, const alumni_entry& e)
		           {
			           emit(buffer, "name", e.name, false);
			           emit(buffer, "grad_year", e.grad_year, false);
			           emit(buffer, "team_role", e.team_role, false);
			           emit(buffer, "note", e.note, false);
			           emit(buffer, "asset_key", e.asset_key, false);
			           emit(buffer, "published", e.published, true);
		           },
		           false);

		emit_array(out,
		           "staff",
		           document.staff,
		           [](std::string& buffer, const staff_entry& e)
		           {
			           emit(buffer, "name", e.name, false);
			           emit(buffer, "role", e.role, false);
			           emit(buffer, "email", e.email, false);
			           emit(buffer, "ordinal", e.ordinal, false);
			           emit(buffer, "published", e.published, true);
		           },
		           true);

		out += "}\n";
		return out;
	}
} // namespace media
```

Add `#include <cstddef>` and `#include <vector>` to the file's includes if they are not already reached through the header.

- [ ] **Step 4: Run the tests to verify they pass**

```bash
cmake --build build -j && ./build/tests/test_manifest_document
```

Expected: PASS.

- [ ] **Step 5: Verify the tests are not vacuous**

Two mutations, each restored with `touch` before the next:

1. In `quote`, delete the `case '"':` arm so quotes pass through raw. Expected: the round-trip case FAILS — the document no longer parses.
2. Swap the `"key"` and `"file"` emissions in the assets writer. Expected: the byte-stable case FAILS on the declared-order assertion.

```bash
git checkout -- src/media/manifest_document.cpp && touch src/media/manifest_document.cpp && cmake --build build -j
```

- [ ] **Step 6: Commit**

```bash
git add src/media/manifest_document.cpp tests/test_manifest_document.cpp
git commit -m "feat(media): serialise a manifest with stable, diffable key order"
```

---

## Task 5: The manifest writer

**Files:**
- Create: `src/media/manifest_writer.hpp`, `src/media/manifest_writer.cpp`
- Create test: `tests/test_manifest_writer.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `media::manifest_document`, `parse_manifest`, `validate_manifest`, `serialise_manifest` (Tasks 3–4); `media::scan`, `media::scan_result` (`media_scanner.hpp`); `media_db`.
- Produces:

```cpp
namespace media
{
	struct loaded_manifest
	{
		manifest_document        document;
		std::string              on_disk_text;   // hand back to save() unchanged
		std::vector<std::string> errors;
		bool                     exists{false};
	};

	struct save_result
	{
		bool                     ok{false};
		bool                     changed_on_disk{false};
		std::vector<std::string> errors;
		scan_result              rescan;
		std::filesystem::path    backup;
	};

	class manifest_writer
	{
	public:
		manifest_writer(media_db& db, std::filesystem::path media_dir);
		loaded_manifest load();
		save_result     save(const manifest_document& candidate, const std::string& expected_on_disk_text);
		int             purge_backups();                      // Task 6
		std::filesystem::path backups_dir() const;
	};
}
```

- [ ] **Step 1: Write the failing test**

Create `tests/test_manifest_writer.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <unistd.h>

#include "media/manifest_writer.hpp"
#include "media/media_db.hpp"

namespace
{
	struct writer_fixture
	{
		std::filesystem::path root;
		std::filesystem::path db_path;
		media_db              db;
		media::manifest_writer writer;

		explicit writer_fixture(const std::string& stem):
		  root{std::filesystem::temp_directory_path()
		       / (stem + "-" + std::to_string(::getpid()) + "-" + std::to_string(next_serial()))},
		  db_path{root / "northtown.db"},
		  db{(std::filesystem::create_directories(root / "img"), db_path.string())},
		  writer{db, root}
		{
		}

		~writer_fixture()
		{
			std::error_code ec;
			std::filesystem::remove_all(root, ec);
		}

		writer_fixture(const writer_fixture&)            = delete;
		writer_fixture& operator=(const writer_fixture&) = delete;

		void write_image(const std::string& name) const
		{
			std::ofstream out{root / "img" / name, std::ios::binary};
			out << "a real file";
		}

		void write_manifest(const std::string& text) const
		{
			std::ofstream out{root / "manifest.json"};
			out << text;
		}

		std::string read_manifest() const
		{
			std::ifstream     in{root / "manifest.json"};
			std::stringstream buffer;
			buffer << in.rdbuf();
			return buffer.str();
		}

		media::manifest_document one_described_asset() const
		{
			media::manifest_document document;
			asset_entry              asset;
			asset.key      = "logo.site";
			asset.path     = "img/logo.png";
			asset.alt_text = "The team logo";
			document.assets.push_back(asset);
			return document;
		}

	private:
		static int next_serial()
		{
			static int counter = 0;
			return counter++;
		}
	};
} // namespace

TEST_CASE("a save writes the manifest and re-scans it into the database", "[manifest_writer]")
{
	writer_fixture fixture{"writer-save"};
	fixture.write_image("logo.png");
	fixture.write_manifest("{}");

	const auto loaded = fixture.writer.load();
	REQUIRE(loaded.errors.empty());

	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	REQUIRE(result.ok);
	CHECK(result.errors.empty());

	// Re-scanned immediately, so the derived database and the editor agree
	// before the screen redraws. This is what makes a takedown take effect
	// without a restart.
	CHECK(result.rescan.errors.empty());
	CHECK(result.rescan.assets_upserted == 1);
	CHECK(fixture.db.find_asset("logo.site").has_value());
}

TEST_CASE("a save refuses a document that would fail validation and leaves the file untouched", "[manifest_writer]")
{
	writer_fixture fixture{"writer-invalid"};
	fixture.write_image("logo.png");
	fixture.write_manifest("{}");
	const auto before = fixture.read_manifest();

	const auto loaded = fixture.writer.load();

	media::manifest_document candidate;
	asset_entry              bare;
	bare.key  = "logo.bare";
	bare.path = "img/logo.png";
	// No alt text. An empty alt is refused at startup by the scan; requiring it
	// here means the accessibility gate is never the thing that discovers the
	// problem, and — far more importantly — the file is never where a bad
	// document is discovered.
	candidate.assets.push_back(bare);

	const auto result = fixture.writer.save(candidate, loaded.on_disk_text);
	CHECK_FALSE(result.ok);
	REQUIRE_FALSE(result.errors.empty());
	CHECK(result.errors[0].find("logo.bare") != std::string::npos);

	CHECK(fixture.read_manifest() == before);
	CHECK_FALSE(fixture.db.find_asset("logo.bare").has_value());
}

TEST_CASE("a save refuses when the file changed underneath", "[manifest_writer]")
{
	writer_fixture fixture{"writer-conflict"};
	fixture.write_image("logo.png");
	fixture.write_manifest("{}");

	const auto loaded = fixture.writer.load();

	// Hand-editing the manifest is documented and supported, so this is
	// expected rather than exotic. Never clobber an edit made outside the CMS.
	fixture.write_manifest(R"({"assets": []})");
	const auto interloper = fixture.read_manifest();

	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	CHECK_FALSE(result.ok);
	CHECK(result.changed_on_disk);
	CHECK(fixture.read_manifest() == interloper);
}

TEST_CASE("a save backs up the previous manifest before replacing it", "[manifest_writer]")
{
	writer_fixture fixture{"writer-backup"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": []})");
	const auto before = fixture.read_manifest();

	const auto loaded = fixture.writer.load();
	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	REQUIRE(result.ok);

	// Inside the gitignored store, on the same side of the privacy boundary as
	// the manifest itself.
	REQUIRE(std::filesystem::exists(result.backup));
	CHECK(result.backup.parent_path() == fixture.writer.backups_dir());
	CHECK(fixture.writer.backups_dir().parent_path() == fixture.root);

	std::ifstream     in{result.backup};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str() == before);
}

TEST_CASE("saving into a store with no manifest at all works", "[manifest_writer]")
{
	// A fresh checkout that has never run provision-media.sh. The first save
	// must create the file rather than refuse because there was nothing to
	// compare against.
	writer_fixture fixture{"writer-fresh"};
	fixture.write_image("logo.png");

	const auto loaded = fixture.writer.load();
	CHECK_FALSE(loaded.exists);
	CHECK(loaded.on_disk_text.empty());

	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	REQUIRE(result.ok);
	CHECK(std::filesystem::exists(fixture.root / "manifest.json"));
	// Nothing to back up, so no backup — not an empty file pretending to be one.
	CHECK(result.backup.empty());
}

TEST_CASE("the manifest on disk is never a partial document", "[manifest_writer]")
{
	writer_fixture fixture{"writer-atomic"};
	fixture.write_image("logo.png");
	fixture.write_manifest("{}");

	const auto loaded = fixture.writer.load();
	REQUIRE(fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text).ok);

	// The write is temp-file-plus-rename, so no reader can observe a truncated
	// manifest — and a crash mid-write leaves the old one, never a half one.
	// What is checkable here is the invariant the rename guarantees: whatever
	// is at the path parses, always.
	const auto parsed = media::parse_manifest(fixture.read_manifest(), "after save");
	CHECK(parsed.errors.empty());

	// And no temp file was left behind to be picked up as manifest.json.tmp by
	// a backup script or a curious operator.
	int strays = 0;
	for(const auto& entry: std::filesystem::directory_iterator{fixture.root})
	{
		if(entry.path().filename().string().find("manifest.json") == 0 &&
		   entry.path().filename() != "manifest.json")
		{
			++strays;
		}
	}
	CHECK(strays == 0);
}
```

- [ ] **Step 2: Add the test target and run it to verify it fails**

Append to `tests/CMakeLists.txt`:

```cmake
# test_manifest_writer — the ONLY writer of media/manifest.json. Refusal,
# backup, atomic replace and re-scan. A test that passes against a broken
# writer costs a privacy guarantee, not a bug.
add_executable(test_manifest_writer test_manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_manifest_writer PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_manifest_writer PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_manifest_writer)
```

```bash
cmake -S . -B build && cmake --build build -j
```

Expected: FAILS — `src/media/manifest_writer.hpp` does not exist.

- [ ] **Step 3: Write the header**

Create `src/media/manifest_writer.hpp`:

```cpp
#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "manifest_document.hpp"
#include "media_db.hpp"
#include "media_scanner.hpp"

namespace media
{
	struct loaded_manifest
	{
		manifest_document document;
		// The file's bytes exactly as they were read. Hand this back to save()
		// unchanged: it is what proves nothing changed underneath.
		std::string              on_disk_text;
		std::vector<std::string> errors;
		bool                     exists{false};
	};

	struct save_result
	{
		bool ok{false};
		// True when the refusal was specifically "someone else edited this".
		// Separate from errors because the screen offers a reload for it and
		// nothing else.
		bool                     changed_on_disk{false};
		std::vector<std::string> errors;
		scan_result              rescan;
		// Empty when there was nothing to back up.
		std::filesystem::path backup;
	};

	// The ONLY thing that writes media/manifest.json.
	//
	// This matters more than it first sounds. A single error anywhere in the
	// manifest disables reconciliation for EVERY category — so a CMS capable of
	// writing a broken manifest would be a CMS capable of silently disabling
	// takedowns. A save therefore runs the full scan validation against the
	// candidate document IN MEMORY and refuses if it would not come back clean.
	// The file is never where a bad document is discovered.
	//
	// Writes are serialised by a mutex. The deployment is single-process,
	// matching the existing rate limiters' assumption.
	class manifest_writer
	{
	public:
		manifest_writer(media_db& db, std::filesystem::path media_dir);

		manifest_writer(const manifest_writer&)            = delete;
		manifest_writer& operator=(const manifest_writer&) = delete;

		// Read what is on disk now. `errors` non-empty means the file is
		// already broken — an editor should say so rather than present its
		// contents as though they were the site's state.
		loaded_manifest load();

		// The write sequence, in order:
		//   1. Re-read and compare against expected_on_disk_text. Hand-editing
		//      is documented, so a change underneath is expected rather than
		//      exotic. Refuse and offer a reload; never clobber an edit made
		//      outside the CMS.
		//   2. Validate the candidate in memory. Refuse with field-level errors.
		//   3. Back up the current file to backups/manifest-<timestamp>.json.
		//   4. Write atomically: temp file in the same directory, fsync,
		//      rename over the target. A crash mid-write leaves the old
		//      manifest, never a truncated one.
		//   5. Re-scan, so the derived database and the editor agree before the
		//      screen redraws.
		save_result save(const manifest_document& candidate, const std::string& expected_on_disk_text);

		// purge_backups() is Task 6. Do not declare it here and do not stub it:
		// a member function no translation unit defines is dead weight, and one
		// that returns 0 while claiming to purge a takedown's backups is worse
		// than dead weight for the one task it exists across.

		std::filesystem::path backups_dir() const;
		std::filesystem::path manifest_path() const;

	private:
		media_db&             m_db;
		std::filesystem::path m_media_dir;
		std::mutex            m_write_lock;
	};
} // namespace media
```

- [ ] **Step 4: Write the implementation**

Create `src/media/manifest_writer.cpp`:

```cpp
#include "manifest_writer.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

namespace
{
	std::string read_file(const std::filesystem::path& path)
	{
		std::ifstream     in{path, std::ios::binary};
		std::stringstream buffer;
		buffer << in.rdbuf();
		return buffer.str();
	}

	// Local time, seconds resolution, with a counter appended when two saves
	// land inside the same second. A backup silently overwriting the backup
	// taken a moment earlier is the one way this directory could fail to be
	// the rollback it exists to be.
	std::filesystem::path unused_backup_path(const std::filesystem::path& directory)
	{
		const auto now  = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
		std::tm    local{};
		::localtime_r(&now, &local);

		char stamp[32] = {};
		std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);

		const auto base = directory / (std::string{"manifest-"} + stamp + ".json");
		if(!std::filesystem::exists(base))
		{
			return base;
		}
		for(int suffix = 2; suffix < 1000; ++suffix)
		{
			const auto candidate = directory / (std::string{"manifest-"} + stamp + "-" + std::to_string(suffix) + ".json");
			if(!std::filesystem::exists(candidate))
			{
				return candidate;
			}
		}
		return {};
	}

	// Temp file in the same directory, fsync, rename over the target, then
	// fsync the directory so the rename itself is durable. Same directory
	// because rename(2) is only atomic within one filesystem.
	//
	// Returns an error string, empty on success. The temp file is removed on
	// every failure path: a stray manifest.json.tmp-1234 beside the real one is
	// exactly the sort of thing a backup script picks up later.
	std::string write_atomically(const std::filesystem::path& target, const std::string& text)
	{
		const auto directory = target.parent_path();
		const auto temp      = directory / (target.filename().string() + ".tmp-" + std::to_string(::getpid()));

		const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if(fd < 0)
		{
			return "could not create a temporary file beside " + target.string();
		}

		std::size_t written = 0;
		while(written < text.size())
		{
			const auto wrote = ::write(fd, text.data() + written, text.size() - written);
			if(wrote <= 0)
			{
				::close(fd);
				std::error_code ec;
				std::filesystem::remove(temp, ec);
				return "could not write " + target.string();
			}
			written += static_cast<std::size_t>(wrote);
		}

		// Before the rename, not after: a rename that lands before the data is
		// flushed can leave a correctly-named, empty manifest after a crash,
		// which is the one outcome the temp-file dance exists to prevent.
		if(::fsync(fd) != 0)
		{
			::close(fd);
			std::error_code ec;
			std::filesystem::remove(temp, ec);
			return "could not flush " + target.string() + " to disk";
		}
		::close(fd);

		std::error_code ec;
		std::filesystem::rename(temp, target, ec);
		if(ec)
		{
			std::error_code cleanup;
			std::filesystem::remove(temp, cleanup);
			return "could not replace " + target.string() + ": " + ec.message();
		}

		// Durability of the rename itself.
		const int dir_fd = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY);
		if(dir_fd >= 0)
		{
			::fsync(dir_fd);
			::close(dir_fd);
		}

		return {};
	}
} // namespace

namespace media
{
	manifest_writer::manifest_writer(media_db& db, std::filesystem::path media_dir):
	  m_db{db}, m_media_dir{std::move(media_dir)}
	{
	}

	std::filesystem::path manifest_writer::manifest_path() const
	{
		return m_media_dir / manifest_filename;
	}

	std::filesystem::path manifest_writer::backups_dir() const
	{
		// Inside the gitignored store, on the same side of the privacy boundary
		// as the manifest itself. A backup of the manifest is a copy of every
		// staff contact and alumni entry it holds.
		return m_media_dir / "backups";
	}

	loaded_manifest manifest_writer::load()
	{
		loaded_manifest loaded;

		std::error_code ec;
		if(!std::filesystem::exists(manifest_path(), ec) || ec)
		{
			// Not an error. A fresh checkout that has never run
			// provision-media.sh has no manifest, and the first save creates it.
			return loaded;
		}

		loaded.exists       = true;
		loaded.on_disk_text = read_file(manifest_path());

		auto parsed      = parse_manifest(loaded.on_disk_text, manifest_path().string());
		loaded.errors    = std::move(parsed.errors);

		manifest_document accepted;
		for(auto& error: validate_manifest(parsed.document, m_media_dir, accepted))
		{
			loaded.errors.push_back(std::move(error));
		}

		// The parsed document, not the accepted one: an editor has to show a
		// coach the entry that is wrong so they can fix it. Showing only the
		// entries that validated would make a broken row invisible in the one
		// screen built to repair it — and a save would then silently drop it.
		loaded.document = std::move(parsed.document);
		return loaded;
	}

	save_result manifest_writer::save(const manifest_document& candidate, const std::string& expected_on_disk_text)
	{
		const std::lock_guard<std::mutex> guard{m_write_lock};

		save_result result;

		// 1. Re-read and compare. Hand-editing media/manifest.json is
		// documented and supported, so a change underneath is expected rather
		// than exotic. The comparison is over the whole file rather than a
		// timestamp or a size: those are both cheap to fool and this is the
		// check standing between the CMS and someone else's edit.
		std::error_code ec;
		const bool      exists = std::filesystem::exists(manifest_path(), ec) && !ec;
		const std::string current = exists ? read_file(manifest_path()) : std::string{};
		if(current != expected_on_disk_text)
		{
			result.changed_on_disk = true;
			result.errors.push_back(
			  "The media manifest changed on disk since this screen loaded it — someone edited it by hand, or "
			  "in another window. Nothing was written. Reload to see what it says now.");
			return result;
		}

		// 2. Validate in memory. The file is never where a bad document is
		// discovered, because a single error anywhere in the manifest disables
		// reconciliation for every category — a broken manifest is a silently
		// disabled takedown.
		manifest_document accepted;
		result.errors = validate_manifest(candidate, m_media_dir, accepted);
		if(!result.errors.empty())
		{
			return result;
		}

		const auto text = serialise_manifest(candidate);

		// Belt and braces, and cheap: re-parse and re-validate what is about to
		// be written. validate_manifest saw the in-memory document; this sees
		// the bytes. A serialiser bug that produced unparseable output would
		// otherwise be discovered by the next server start.
		auto round_trip = parse_manifest(text, "the manifest about to be written");
		if(!round_trip.errors.empty())
		{
			result.errors = std::move(round_trip.errors);
			return result;
		}

		// 3. Back up.
		if(exists)
		{
			std::filesystem::create_directories(backups_dir(), ec);
			if(ec)
			{
				result.errors.push_back("Could not create " + backups_dir().string() + ": " + ec.message() +
				                        ". Nothing was written.");
				return result;
			}

			const auto backup = unused_backup_path(backups_dir());
			if(backup.empty())
			{
				result.errors.push_back("Could not find an unused backup filename in " + backups_dir().string() +
				                        ". Nothing was written.");
				return result;
			}

			std::filesystem::copy_file(manifest_path(), backup, std::filesystem::copy_options::none, ec);
			if(ec)
			{
				// Refuse rather than proceed. A save that cannot be rolled back
				// is exactly the save someone will want to roll back.
				result.errors.push_back("Could not back up the current manifest to " + backup.string() + ": " +
				                        ec.message() + ". Nothing was written.");
				return result;
			}
			result.backup = backup;
		}

		// 4. Write atomically.
		if(const auto error = write_atomically(manifest_path(), text); !error.empty())
		{
			result.errors.push_back(error + ". The previous manifest is intact.");
			result.backup.clear();
			return result;
		}

		// 5. Re-scan, so the derived database and the editor agree before the
		// screen redraws. This is what makes a takedown take effect without a
		// restart.
		result.rescan = scan(m_db, m_media_dir);
		result.ok     = true;
		return result;
	}
} // namespace media
```

Do **not** add a `purge_backups` stub. Task 6 adds its declaration and definition in one step.

- [ ] **Step 5: Run the tests to verify they pass**

```bash
cmake --build build -j && ./build/tests/test_manifest_document && ./build/tests/test_manifest_writer
```

Expected: PASS.

- [ ] **Step 6: Verify the tests are not vacuous**

Five mutations, each restored with `touch` before the next. This is the most important verification step in the plan: every one of these is a way the writer could silently disable a takedown.

1. Delete the `current != expected_on_disk_text` guard. Expected: the changed-underneath case FAILS.
2. Delete the `if(!result.errors.empty()) return result;` after `validate_manifest`. Expected: the invalid-document case FAILS — a bad manifest reaches disk.
3. Replace `write_atomically(...)` with a plain `std::ofstream out{manifest_path()}; out << text;`. Expected: the strays assertion still passes (a plain stream leaves no temp file), so this mutation **survives** — record that. It is the one property in this task no unit test can reach, because it needs a crash between write and rename. Say so in the commit message rather than pretending the test covers it.
4. Delete the backup copy block. Expected: the backup case FAILS.
5. Delete the `result.rescan = scan(...)` line. Expected: the save case FAILS on `find_asset("logo.site")`.

```bash
git checkout -- src/media/manifest_writer.cpp && touch src/media/manifest_writer.cpp && cmake --build build -j
```

- [ ] **Step 7: Commit**

```bash
git add src/media/manifest_writer.hpp src/media/manifest_writer.cpp \
        tests/test_manifest_writer.cpp tests/CMakeLists.txt
git commit -m "feat(media): give the manifest one writer that cannot write a broken one

The atomicity of the write is the one property here no unit test reaches:
proving it needs a crash between write and rename. Mutating the atomic
write to a plain ofstream leaves every test green. What the tests do pin
is refusal on a changed file, refusal on an invalid document, the backup,
and the re-scan."
```

---

## Task 6: Purging backups, and why a takedown does it

**Files:**
- Modify: `src/media/manifest_writer.hpp`, `src/media/manifest_writer.cpp`
- Test: `tests/test_manifest_writer.cpp`

**Interfaces:**
- Consumes: `manifest_writer::backups_dir()` (Task 5).
- Produces: `int media::manifest_writer::purge_backups()` — the number of files removed.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_manifest_writer.cpp`:

```cpp
TEST_CASE("purging removes every backup, not only the ones naming a person", "[manifest_writer]")
{
	writer_fixture fixture{"writer-purge"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": []})");

	// Three saves, three backups, only one of which mentions the person being
	// removed.
	auto document = fixture.one_described_asset();
	for(int i = 0; i < 3; ++i)
	{
		const auto loaded = fixture.writer.load();
		staff_entry coach;
		coach.name = i == 1 ? "A Person Asking To Be Removed" : "Someone Else";
		coach.role = "Mentor";
		document.staff = {coach};
		REQUIRE(fixture.writer.save(document, loaded.on_disk_text).ok);
	}

	int before = 0;
	for(const auto& entry: std::filesystem::directory_iterator{fixture.writer.backups_dir()})
	{
		(void)entry;
		++before;
	}
	REQUIRE(before == 3);

	// ALL of them. A selective scrub is one missed field away from an
	// incomplete takedown with nothing to make the failure visible, whereas a
	// whole-directory purge cannot fail partially. The cost — rollback for
	// unrelated recent edits is discarded too — is real, and the confirmation
	// dialog says exactly that before the delete proceeds.
	CHECK(fixture.writer.purge_backups() == 3);

	int after = 0;
	for(const auto& entry: std::filesystem::directory_iterator{fixture.writer.backups_dir()})
	{
		(void)entry;
		++after;
	}
	CHECK(after == 0);

	// The live manifest is untouched: purging discards rollback, it does not
	// undo the takedown that prompted it.
	CHECK(std::filesystem::exists(fixture.writer.manifest_path()));
}

TEST_CASE("purging a store that has never been backed up is not an error", "[manifest_writer]")
{
	writer_fixture fixture{"writer-purge-empty"};
	CHECK(fixture.writer.purge_backups() == 0);
}
```

- [ ] **Step 2: Run the tests to verify they fail**

```bash
cmake --build build -j && ./build/tests/test_manifest_writer
```

Expected: compilation FAILS — `purge_backups` is not a member of `manifest_writer`. Task 5 deliberately left it undeclared.

- [ ] **Step 3: Implement**

Declare it on the class in `src/media/manifest_writer.hpp`, where Task 5 left the note:

```cpp
		// Every file in backups/, removed; returns how many.
		//
		// Called when a person is deleted — and it purges ALL of them, not only
		// the ones naming that person. A selective scrub is one missed field
		// away from an incomplete takedown with nothing to make the failure
		// visible, whereas a whole-directory purge cannot fail partially. The
		// cost is real: rollback for unrelated recent edits is discarded too,
		// and the confirmation dialog says exactly that before the delete
		// proceeds.
		int purge_backups();
```

Then define it in `src/media/manifest_writer.cpp`:

```cpp
	int manifest_writer::purge_backups()
	{
		// Under the same lock as save(): a purge running concurrently with a
		// save could otherwise remove the backup that save just took, leaving
		// the takedown's own rollback behind and nothing else.
		const std::lock_guard<std::mutex> guard{m_write_lock};

		std::error_code ec;
		if(!std::filesystem::exists(backups_dir(), ec) || ec)
		{
			return 0;
		}

		int removed = 0;
		// Collected first, removed afterwards: mutating a directory while
		// iterating it is undefined, and a takedown is not the place to find
		// that out.
		std::vector<std::filesystem::path> doomed;
		for(const auto& entry: std::filesystem::directory_iterator{backups_dir(), ec})
		{
			if(entry.is_regular_file())
			{
				doomed.push_back(entry.path());
			}
		}
		if(ec)
		{
			return 0;
		}

		for(const auto& path: doomed)
		{
			std::error_code remove_error;
			if(std::filesystem::remove(path, remove_error) && !remove_error)
			{
				++removed;
			}
		}
		return removed;
	}
```

- [ ] **Step 4: Run the tests to verify they pass**

```bash
cmake --build build -j && ./build/tests/test_manifest_writer
```

Expected: PASS.

- [ ] **Step 5: Verify the test is not vacuous**

Mutate `purge_backups` to remove only files whose name contains a person's name — the selective scrub the design rejects:

```cpp
			if(path.filename().string().find("A Person") != std::string::npos)
```

Expected: the purge case FAILS on `== 3`. That failure is the design decision, executable.

```bash
git checkout -- src/media/manifest_writer.cpp && touch src/media/manifest_writer.cpp && cmake --build build -j
```

- [ ] **Step 6: Confirm the backup directory is gitignored**

```bash
git check-ignore -v media/backups/manifest-20260810-120000.json
```

Expected: a line naming `.gitignore` and the pattern that covers it. If it prints nothing, `media/backups/` is **not** ignored — add `media/` to `.gitignore` if it is somehow absent, and do not proceed until this command reports a match. A backup of the manifest is a copy of every staff contact and alumni entry in it.

- [ ] **Step 7: Commit**

```bash
git add src/media/manifest_writer.cpp tests/test_manifest_writer.cpp
git commit -m "feat(media): purge every backup on a takedown, not a selected few"
```

---

## Task 7: Give the render context a media directory and a manifest writer

**Files:**
- Modify: `src/widgets/render_context.hpp`, `src/northtown_app.hpp`, `src/northtown_app.cpp`, `src/main.cpp`
- Modify: `tests/admin_test_fixture.hpp`
- Test: `tests/test_admin_shell.cpp`

**Interfaces:**
- Consumes: `media::manifest_writer` (Task 5).
- Produces: two new `render_context` members, appended **after** `on_signed_out`:
  - `media::manifest_writer& manifest;`
  - `std::filesystem::path media_dir;`
- Produces: `editor_fixture::media_root` (a temp directory) and `editor_fixture::manifest` (a `media::manifest_writer` over it).

**Appended, not inserted.** `editor_fixture::context()` builds a `render_context` by aggregate initialisation in declaration order. Inserting a member in the middle silently rebinds every reference after it to the wrong object — the same type in three of the positions, so it compiles. Appending breaks at compile time instead, which is the failure you want.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_admin_shell.cpp`:

```cpp
TEST_CASE("the render context carries the media store's location and its writer", "[admin_shell]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"context-media"};
	auto           ctx = fixture.context();

	// The tier-2 editors write media/manifest.json, and a widget cannot be
	// handed a path through a global. Both come through the context for the
	// reason the struct exists: a renderer that needs nothing new is untouched
	// when a dependency is added.
	CHECK(ctx.media_dir == fixture.media_root);
	CHECK(ctx.manifest.manifest_path() == fixture.media_root / "manifest.json");
	CHECK(ctx.manifest.backups_dir() == fixture.media_root / "backups");
}
```

- [ ] **Step 2: Run it to verify it fails**

```bash
cmake --build build -j && ./build/tests/test_admin_shell
```

Expected: compilation FAILS — `render_context` has no `media_dir` and `editor_fixture` has no `media_root`.

- [ ] **Step 3: Extend `render_context`**

In `src/widgets/render_context.hpp`, add the includes and append the two members after `on_signed_out`:

```cpp
#include <filesystem>

#include "media/manifest_writer.hpp"
```

```cpp
	// Called on sign-out, so the application can clear the cookie.
	std::function<void()> on_signed_out;

	// The tier-2 store. media/manifest.json stays authoritative — media::scan
	// reconciles the database against it on every start, which is what makes a
	// takedown request actionable — so the editors write the file and let the
	// scan derive the database, never the other way round.
	//
	// APPENDED, not inserted. tests/admin_test_fixture.hpp builds this struct
	// by aggregate initialisation in declaration order, and three of the
	// members above share a type: inserting one in the middle rebinds later
	// references to the wrong object and still compiles. Appending breaks the
	// fixture at compile time, which is the failure you want. Add the member to
	// the fixture; never reorder this struct to make it fit.
	media::manifest_writer& manifest;
	std::filesystem::path   media_dir;
```

- [ ] **Step 4: Own the writer in the application**

In `src/northtown_app.hpp`, beside `m_media`:

```cpp
	// One writer for the whole process. Its mutex serialises manifest writes,
	// and a per-session writer would give every browser tab its own lock, which
	// is not a lock.
	std::unique_ptr<media::manifest_writer> m_manifest;
	std::filesystem::path                   m_media_dir;
```

`northtown_app` is constructed per session, so a per-instance writer would defeat the mutex. Check how the existing shared-across-sessions dependencies (the rate limiters, per `render_context.hpp`'s comment) are held and follow that: they are constructed once in `main.cpp` and passed in by reference. Do the same here — add a `media::manifest_writer&` and a `std::filesystem::path` to `northtown_app`'s constructor parameters, store them, and pass them through `make_render_context()`:

```cpp
render_context northtown_app::make_render_context()
{
	return render_context{*m_content,
	                      // ... every existing member, unchanged and in order ...
	                      m_on_signed_out,
	                      m_manifest,
	                      m_media_dir};
}
```

In `src/main.cpp`, construct the writer once after the media directory is resolved and the startup scan has run, and capture it in the application-creation lambda alongside the limiters:

```cpp
		media_db                media_store{db_path};
		media::manifest_writer  manifest{media_store, media_dir};
```

Take care with lifetime: the writer must outlive the server, exactly as the rate limiters do. Place its declaration in the same scope as theirs.

- [ ] **Step 5: Extend the test fixture**

In `tests/admin_test_fixture.hpp`, add the temp media root and the writer as members, and append the two arguments in `context()`:

```cpp
		std::filesystem::path  db_path;
		std::filesystem::path  media_root;
		content_db             content;
		media_db               media;
		contact_db             contact_store;
		auth::user_db          users;
		admin::revision_db     revisions;
		media::manifest_writer manifest;
		contact::rate_limiter  contact_limiter{10};
		contact::rate_limiter  login_ip_limiter{100};
		contact::rate_limiter  login_username_limiter{10};
		auth::session_data     session;

		explicit editor_fixture(const std::string& stem = "admin-test"):
		  db_path{std::filesystem::temp_directory_path()
		          / (stem + "-" + std::to_string(::getpid()) + "-" + std::to_string(next_serial())
		             + ".sqlite3")},
		  // Beside the database file and named after it, so a leaked directory
		  // is traceable to the test that leaked it.
		  media_root{db_path.string() + "-media"},
		  content{db_path.string()},
		  media{db_path.string()},
		  contact_store{db_path.string()},
		  users{db_path.string()},
		  revisions{db_path.string()},
		  manifest{media, media_root}
		{
			// img/ exists from the start: validate_manifest checks that an
			// asset's file is on disk, and a test that adds an asset should not
			// have to remember to create the directory first.
			std::filesystem::create_directories(media_root / "img");
		}

		~editor_fixture()
		{
			std::error_code ec;
			std::filesystem::remove(db_path, ec);
			// NEVER the real media directory. media_root is always under
			// temp_directory_path() by construction above; if that ever stops
			// being true, this line becomes a way to delete student
			// photographs.
			std::filesystem::remove_all(media_root, ec);
		}
```

and in `context()`, after the two callables:

```cpp
			                      [] {},
			                      manifest,
			                      media_root};
```

Add a helper the tier-2 editor tests will use:

```cpp
		// An image file on disk, so validate_manifest accepts an asset naming
		// it. The bytes are not a real image; nothing in the manifest path
		// decodes them.
		void write_media_file(const std::string& relative_to_media_root) const
		{
			std::ofstream out{media_root / relative_to_media_root, std::ios::binary};
			out << "a real file";
		}

		// Put a manifest on disk and scan it in, so a screen opens onto
		// something rather than an empty store.
		media::save_result seed_manifest(const media::manifest_document& document)
		{
			return manifest.save(document, manifest.load().on_disk_text);
		}
```

Add `#include <fstream>` and `#include "media/manifest_writer.hpp"` to the fixture header.

- [ ] **Step 6: Add the new sources to every test target that builds the fixture**

Every target that compiles a file including `admin_test_fixture.hpp` now needs `manifest_writer.cpp` and `manifest_document.cpp`:

```bash
grep -ln "admin_test_fixture.hpp" tests/*.cpp
```

For each, add both to its `add_executable` source list in `tests/CMakeLists.txt`.

- [ ] **Step 7: Run the whole suite**

```bash
cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure
```

Expected: PASS, all of it. This task changes no behaviour; it is wiring.

- [ ] **Step 8: Verify the new test is not vacuous**

Change `editor_fixture`'s `manifest{media, media_root}` to `manifest{media, db_path.parent_path()}`. Expected: the context case FAILS on `manifest_path()`.

```bash
git checkout -- tests/admin_test_fixture.hpp && touch tests/admin_test_fixture.hpp && cmake --build build -j
```

- [ ] **Step 9: Commit**

```bash
git add src/widgets/render_context.hpp src/northtown_app.hpp src/northtown_app.cpp src/main.cpp \
        tests/admin_test_fixture.hpp tests/test_admin_shell.cpp tests/CMakeLists.txt
git commit -m "feat(admin): put the media store's writer and location in the render context"
```

---

## Task 8: The media editor — assets and media items

**Files:**
- Create: `src/admin/media_editor.hpp`, `src/admin/media_editor.cpp`
- Modify: `src/admin/admin_routes.hpp`, `src/admin/admin_shell.cpp`
- Create test: `tests/test_media_editor.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `render_context::manifest`, `render_context::media_dir` (Task 7); `media::loaded_manifest`, `save_result`, `manifest_document` (Tasks 3–5); `admin_shell`, `editor_widgets.hpp`, `form_field.hpp`.
- Produces:
  - `std::unique_ptr<Wt::WWidget> admin::make_media_editor(const render_context& ctx)` — `/admin/media`.

**Scope.** Assets and media items only. Staff and alumni are Task 9's `people_editor` at `/admin/media/people`; upload is Task 13, which adds a form to this same screen. Splitting people out is not cosmetic: the two screens have different deletion semantics — deleting an asset is an edit, deleting a person is a takedown that purges the backup directory.

- [ ] **Step 1: Write the failing test**

Create `tests/test_media_editor.cpp`:

```cpp
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin/media_editor.hpp"
#include "admin_test_fixture.hpp"

namespace
{
	media::manifest_document with_one_asset()
	{
		media::manifest_document document;
		asset_entry              asset;
		asset.key      = "logo.site";
		asset.path     = "img/logo.png";
		asset.alt_text = "The team logo";
		asset.credit   = "A photographer";
		document.assets.push_back(asset);
		return document;
	}
} // namespace

TEST_CASE("the media editor lists what the manifest holds", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-list"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("logo.site") != std::string::npos);
	CHECK(html.find("The team logo") != std::string::npos);
}

TEST_CASE("saving an asset's alt text writes the manifest and rescans it", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-save"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "asset-alt-logo.site", "A better description of the team logo");
	click(*widget, "asset-save-logo.site");

	// Through the file, not around it. The manifest stays authoritative; the
	// database is derived from it by the rescan the writer performs.
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].alt_text == "A better description of the team logo");
	CHECK(fixture.media.find_asset("logo.site").value().alt_text == "A better description of the team logo");
}

TEST_CASE("an asset cannot be saved with empty alt text", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-alt-required"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "asset-alt-logo.site", "   ");
	click(*widget, "asset-save-logo.site");

	// Refused at the form, so the accessibility gate is never the thing that
	// discovers the problem — and the manifest never reaches a state where a
	// single bad entry disables reconciliation for every category.
	CHECK_FALSE(text_of(*widget, "asset-alt-error-logo.site").empty());
	CHECK(fixture.manifest.load().document.assets[0].alt_text == "The team logo");
}

TEST_CASE("deleting an asset removes it from the manifest and from the store", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-delete"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	REQUIRE(fixture.media.find_asset("logo.site").has_value());

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "asset-delete-logo.site");

	CHECK(fixture.manifest.load().document.assets.empty());
	// Pruned by the rescan, which is how a takedown takes effect without a
	// restart.
	CHECK_FALSE(fixture.media.find_asset("logo.site").has_value());
}

TEST_CASE("a media item is edited and removed through the same file", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-items"};
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	media_item_entry item;
	item.album     = "2025";
	item.asset_key = "logo.site";
	item.caption   = "At the regional";
	item.year      = 2025;
	item.ordinal   = 1;
	document.media_items.push_back(item);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "item-caption-logo.site", "At the state championship");
	click(*widget, "item-save-logo.site");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.media_items.size() == 1);
	CHECK(reloaded.document.media_items[0].caption == "At the state championship");
}

TEST_CASE("the editor says so when the manifest on disk is already broken", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-broken"};
	{
		std::ofstream out{fixture.media_root / "manifest.json"};
		out << "{ not json at all";
	}

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	// The screen a coach opens to find out what is wrong has to render
	// something rather than an empty list that reads as "the store is empty".
	// A broken manifest means reconciliation is disabled for every category —
	// a takedown processed in this state did not apply.
	CHECK(html.find("could not be read") != std::string::npos);
}
```

- [ ] **Step 2: Add the target and run it to verify it fails**

Append a `test_media_editor` target to `tests/CMakeLists.txt`, copying the source and link lists from `test_inbox_view` (Task 2) and adding `${CMAKE_SOURCE_DIR}/src/admin/media_editor.cpp`.

```bash
cmake -S . -B build && cmake --build build -j
```

Expected: FAILS — `src/admin/media_editor.hpp` does not exist.

- [ ] **Step 3: Write the header**

Create `src/admin/media_editor.hpp`:

```cpp
#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/media — the assets and media items in media/manifest.json.
	//
	// The manifest stays authoritative. Every save goes through
	// media::manifest_writer, which validates the candidate document in memory,
	// refuses if the file changed underneath, backs up, replaces atomically and
	// re-scans. Nothing here writes the file or the tier-2 tables directly.
	//
	// Staff and alumni are NOT here: people_editor owns them, because deleting
	// a person is a takedown that purges the backup directory and deleting an
	// asset is an edit. Two screens, because they are two operations.
	std::unique_ptr<Wt::WWidget> make_media_editor(const render_context& ctx);
} // namespace admin
```

- [ ] **Step 4: Write the implementation**

Create `src/admin/media_editor.cpp`. The shape, in full:

```cpp
#include "media_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <string>
#include <utility>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/editor_widgets.hpp"
#include "paths.hpp"
#include "widgets/form_field.hpp"

namespace admin
{
	namespace
	{
		class media_editor_screen: public admin_shell
		{
		public:
			explicit media_editor_screen(const render_context& ctx);

		private:
			void build();
			void build_assets();
			void build_items();
			// Applies `mutate` to a fresh load of the manifest and saves the
			// result. Every mutation on this screen goes through here, so the
			// load-mutate-save-report sequence exists once.
			//
			// Reloading rather than editing a held copy is deliberate: the
			// writer refuses a save whose expected text does not match the
			// file, and a screen holding a document from five minutes ago would
			// refuse every save after someone else touched the file once.
			// Reloading means the conflict check catches a real concurrent
			// edit, not merely an old screen.
			template<class Mutate>
			void apply(Mutate mutate, const std::string& confirmation);

			void report(const std::string& message);
			void announce(const std::string& message);

			media::manifest_writer& m_manifest;

			Wt::WText*            m_summary{nullptr};
			Wt::WText*            m_live{nullptr};
			Wt::WContainerWidget* m_host{nullptr};

			// The document the controls were built from, so a save sends back
			// every field including the ones this screen does not edit.
			media::manifest_document m_document;
			std::vector<std::string> m_load_errors;

			// Keyed by asset key, because that is what the manifest keys on and
			// what a control's DOM id is built from.
			std::map<std::string, form_field> m_alt_fields;
			std::map<std::string, form_field> m_credit_fields;
			std::map<std::string, form_field> m_caption_fields;
		};
	} // namespace
} // namespace admin
```

Write the body against these rules, each of which a test above pins:

1. **The constructor loads once.** `const auto loaded = ctx.manifest.load(); m_document = loaded.document; m_load_errors = loaded.errors;`. When `m_load_errors` is non-empty, `build()` emits a paragraph beginning "The media manifest could not be read" listing every error, and renders **no** editing controls — an empty list on a broken manifest reads as "the store is empty", and a takedown processed in that state did not apply. Give that paragraph the id `media-load-error`.

2. **Each asset renders one row of controls**, with ids built from the key so a test and an e2e selector can address them: `asset-alt-<key>`, `asset-credit-<key>`, `asset-save-<key>`, `asset-delete-<key>`, and the error target `asset-alt-error-<key>` that `add_form_field` creates. Use `add_form_field(host, "asset-alt-" + key, "Alt text for " + key, std::make_unique<Wt::WLineEdit>(), true)` — the label names the key, because fifteen fields all labelled "Alt text" are fifteen identical labels to a screen reader.

3. **Alt text is required, trimmed.** On save, `admin::trim` the value; if empty, `set_field_error(field, "Every image needs alt text — a sentence describing what is in it, for anyone who cannot see it. An image without it is refused when the site starts.")`, focus the summary, and **do not call the writer**.

4. **A save calls `apply`**, which does:

```cpp
		template<class Mutate>
		void media_editor_screen::apply(Mutate mutate, const std::string& confirmation)
		{
			auto loaded = m_manifest.load();
			if(!loaded.errors.empty())
			{
				report("The media manifest could not be read, so nothing was saved: " + loaded.errors.front());
				return;
			}

			mutate(loaded.document);

			const auto result = m_manifest.save(loaded.document, loaded.on_disk_text);
			if(!result.ok)
			{
				std::string joined;
				for(const auto& error: result.errors)
				{
					joined += joined.empty() ? "" : " ";
					joined += error;
				}
				report(joined);
				return;
			}

			m_document = std::move(loaded.document);
			announce(confirmation);
			build();
		}
```

5. **Delete is a `WPushButton` with `button-danger`**, and it removes the asset from `document.assets` **and** every media item naming it — a media item pointing at a deleted asset is the one shape `validate_manifest` accepts and `media_db::load_album` then renders as a gap. Say so in the confirmation: "Deleted <key>, and the N gallery entries that used it."

6. **The file on disk is not deleted.** Removing the manifest entry removes the image from the site; the file becomes an orphan, which Task 13 surfaces on the dashboard. Say so in the delete confirmation, because a coach processing a takedown needs to know the file is still there: "The image file is still in the media store — delete it from the server if it must not exist at all."

7. **Media items** render `item-caption-<asset_key>`, `item-album-<asset_key>`, `item-year-<asset_key>`, `item-ordinal-<asset_key>`, `item-save-<asset_key>`, `item-delete-<asset_key>`. Numbers go through `admin::parse_int(text, existing_value)` so a malformed number leaves the stored value alone rather than zeroing it.

8. **A link to the people screen**, and only from here: `/admin/media/people`, labelled "Staff and alumni — the people on the site".

- [ ] **Step 5: Route it**

In `src/admin/admin_routes.hpp`, flip the media row to `true`. In `src/admin/admin_shell.cpp`, add `#include "admin/media_editor.hpp"` and the case:

```cpp
			case screen::media:
			{
				return make_media_editor(ctx);
			}
```

The `/admin/media/people` path is Task 9; it must be matched **before** `find_screen` for the same reason `/admin/pages/<slug>` is.

- [ ] **Step 6: Run the tests to verify they pass**

```bash
cmake --build build -j && ./build/tests/test_media_editor && ./build/tests/test_admin_shell
```

Expected: PASS.

- [ ] **Step 7: Verify the tests are not vacuous**

Four mutations, each restored with `touch` before the next:

1. Delete the empty-alt guard in the save handler. Expected: the empty-alt case FAILS.
2. Make `apply` ignore `result.ok` and always `build()`. Expected: nothing fails — the mutation is invisible, because every seeded save in these tests succeeds. **Add a case** that pins it: save while the file has been changed underneath (`fixture.write_media_file` then overwrite `manifest.json` directly), and assert the screen reports it and the file is unchanged. Then re-run this mutation and confirm the new case fails.
3. Make delete remove the asset but leave media items naming it. Expected: add the assertion to the delete case if it is not already there — the deleted asset's items must be gone — then confirm it fails.
4. Make the constructor ignore `loaded.errors`. Expected: the broken-manifest case FAILS.

```bash
git checkout -- src/admin/media_editor.cpp && touch src/admin/media_editor.cpp && cmake --build build -j
```

- [ ] **Step 8: Commit**

```bash
git add src/admin/media_editor.hpp src/admin/media_editor.cpp src/admin/admin_routes.hpp \
        src/admin/admin_shell.cpp tests/test_media_editor.cpp tests/CMakeLists.txt
git commit -m "feat(admin): edit assets and gallery entries through the manifest"
```

---

## Task 9: The people editor, and the takedown

**Files:**
- Create: `src/admin/people_editor.hpp`, `src/admin/people_editor.cpp`
- Modify: `src/admin/admin_shell.cpp`
- Create test: `tests/test_people_editor.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: everything Task 8 consumes, plus `media::manifest_writer::purge_backups()` (Task 6).
- Produces: `std::unique_ptr<Wt::WWidget> admin::make_people_editor(const render_context& ctx)` — `/admin/media/people`.

- [ ] **Step 1: Write the failing test**

Create `tests/test_people_editor.cpp`:

```cpp
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <string>

#include "admin/people_editor.hpp"
#include "admin_test_fixture.hpp"

namespace
{
	media::manifest_document with_one_of_each()
	{
		media::manifest_document document;

		staff_entry coach;
		coach.name      = "A Coach";
		coach.role      = "Head coach";
		coach.email     = "coach@example.edu";
		coach.ordinal   = 1;
		coach.published = true;
		document.staff.push_back(coach);

		alumni_entry alumnus;
		alumnus.name      = "A Graduate";
		alumnus.grad_year = 2020;
		alumnus.team_role = "Driver";
		alumnus.note      = "Studying engineering";
		alumnus.published = true;
		document.alumni.push_back(alumnus);

		return document;
	}

	int count_files(const std::filesystem::path& directory)
	{
		if(!std::filesystem::exists(directory))
		{
			return 0;
		}
		int found = 0;
		for(const auto& entry: std::filesystem::directory_iterator{directory})
		{
			if(entry.is_regular_file())
			{
				++found;
			}
		}
		return found;
	}
} // namespace

TEST_CASE("the people editor lists staff and alumni", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-list"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("A Coach") != std::string::npos);
	CHECK(html.find("A Graduate") != std::string::npos);
}

TEST_CASE("unpublishing hides someone without deleting them", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-unpublish"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-unpublish-0");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.staff.size() == 1);
	// Still there, not shown. This stays available and unchanged for the case
	// where the data may be wanted again.
	CHECK_FALSE(reloaded.document.staff[0].published);
	CHECK(fixture.media.load_staff(true).empty());
	CHECK(fixture.media.load_staff(false).size() == 1);
}

TEST_CASE("deleting a person removes them from the manifest and from the store", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-delete"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);
	REQUIRE(fixture.media.load_staff(false).size() == 1);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-delete-0");

	// The full takedown sequence: rewrite the manifest without the entry, then
	// re-scan, which prunes their database rows. No restart.
	CHECK(fixture.manifest.load().document.staff.empty());
	CHECK(fixture.media.load_staff(false).empty());
}

TEST_CASE("deleting a person purges every manifest backup", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-purge"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	// A second save, so there is a backup naming nobody in particular as well
	// as one naming the person about to be removed.
	auto second = with_one_of_each();
	second.alumni[0].note = "A different note";
	REQUIRE(fixture.seed_manifest(second).ok);
	REQUIRE(count_files(fixture.manifest.backups_dir()) >= 1);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-delete-0");

	// ALL of them. A backup is a copy of the manifest, and a manifest that
	// still names someone who asked to be removed is a retained record of
	// exactly what they asked to have removed. A selective scrub is one missed
	// field away from an incomplete takedown with nothing to make the failure
	// visible.
	CHECK(count_files(fixture.manifest.backups_dir()) == 0);
}

TEST_CASE("the delete control says what it will destroy before it is pressed", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-warning"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	// The cost of the whole-directory purge is real — rollback for unrelated
	// recent edits is discarded too — so the screen says so before the delete
	// proceeds rather than after.
	CHECK(html.find("cannot be undone") != std::string::npos);
	CHECK(html.find("every backup") != std::string::npos);
}

TEST_CASE("no tier-2 edit records a revision", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-no-history"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-unpublish-0");
	click(*widget, "alumni-delete-0");

	// Tier-2 gets NO revision history. A revision retains what a row used to
	// say, which for tier-2 means retaining a student's name or an alumni entry
	// after they have asked to be removed — quietly breaking the guarantee
	// README.md makes in as many words. The timestamped manifest backups are
	// the rollback mechanism, and a takedown purges those.
	CHECK(fixture.revisions.recent(50).empty());
}
```

- [ ] **Step 2: Add the target and run it to verify it fails**

Append a `test_people_editor` target copying `test_media_editor`'s lists and adding `${CMAKE_SOURCE_DIR}/src/admin/people_editor.cpp`.

```bash
cmake -S . -B build && cmake --build build -j
```

Expected: FAILS — `src/admin/people_editor.hpp` does not exist.

- [ ] **Step 3: Write the header**

Create `src/admin/people_editor.hpp`:

```cpp
#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/media/people — staff and alumni. Tier 2: real people's names,
	// school email addresses and photo captions.
	//
	// Three rules this screen exists to hold, none of which is obvious from
	// reading it:
	//
	//   NO REVISION HISTORY. Never call revision_db::record from here. A
	//   revision retains what a row used to say, which for tier-2 means
	//   retaining a name after someone has asked to be removed.
	//
	//   DELETING PURGES EVERY MANIFEST BACKUP. Not only the ones naming that
	//   person — all of them. A backup is a copy of the manifest, so a backup
	//   naming them is a retained record of exactly what they asked to have
	//   removed, and a selective scrub is one missed field away from an
	//   incomplete takedown with nothing to make the failure visible.
	//
	//   UNPUBLISHING IS THE OTHER ANSWER, and stays available unchanged, for
	//   the case where the data may be wanted again.
	std::unique_ptr<Wt::WWidget> make_people_editor(const render_context& ctx);
} // namespace admin
```

- [ ] **Step 4: Write the implementation**

Create `src/admin/people_editor.cpp`, following `media_editor.cpp`'s `apply` shape exactly — load, mutate, save, report, rebuild — with these differences:

1. **Rows are keyed by index, not by name.** Ids are `staff-name-0`, `staff-role-0`, `staff-email-0`, `staff-ordinal-0`, `staff-save-0`, `staff-unpublish-0`, `staff-delete-0`, and the same shape for `alumni-`. A person's name is not an id: it is person-identifying, it appears in the DOM, and it changes when someone corrects a spelling. Index against the document the screen loaded, and re-`build()` after every mutation so the indices stay true.

2. **Editable fields.** Staff: name, role, email, ordinal, published. Alumni: name, graduation year, team role, note, asset key, published. Name is required and trimmed; everything else may be empty. Ordinal and graduation year go through `admin::parse_int(text, existing)`.

3. **Delete is the takedown**, and it is the only place `purge_backups()` is called:

```cpp
		void people_editor_screen::delete_staff(std::size_t index)
		{
			std::string removed_count;
			apply(
			  [index](media::manifest_document& document)
			  {
				  if(index < document.staff.size())
				  {
					  document.staff.erase(document.staff.begin() + static_cast<std::ptrdiff_t>(index));
				  }
			  },
			  "Removed. Their details are gone from the site and from every backup.");

			// AFTER the save, and unconditionally once it succeeded. Purging
			// first would discard the rollback for a save that then failed,
			// which is the worst of both: the person is still on the site and
			// the history that could have restored the previous state is gone.
			//
			// Every backup, not the ones naming them. See people_editor.hpp.
			m_manifest.purge_backups();
		}
```

Guard that `purge_backups()` runs only when `apply` succeeded — give `apply` a `bool` return and check it.

4. **The confirmation text is on the screen, not in a dialog.** The core admin flow works without JavaScript, so a `window.confirm` is not the gate. Render a paragraph above the delete buttons, with id `people-delete-warning`:

> "Deleting someone removes their name, role and any note from the site immediately, and **cannot be undone**. It also deletes every backup of the media manifest — including backups of edits that had nothing to do with them — because a backup still naming someone is a copy of exactly what they asked to have removed. If you only want to hide someone for now, use **Unpublish** instead."

Emit the emphasis as a separate `<strong>` element rather than as markup inside a plain-text `WText`; `set_plain_text` would escape it, correctly.

5. **Nothing here logs a name.** No `std::cerr`, no `std::cout`, in any path.

- [ ] **Step 5: Route it**

In `src/admin/admin_shell.cpp`, add the include and match the exact path **before** `find_screen`:

```cpp
		// Before find_screen, which matches exactly: /admin/media/people claims
		// no screen of its own and the media screen it sits under would
		// otherwise never see it. Exact rather than a prefix, so
		// /admin/media/people/anything resolves to nothing and becomes a 404.
		if(path == "/admin/media/people")
		{
			return make_people_editor(ctx);
		}
```

- [ ] **Step 6: Run the tests to verify they pass**

```bash
cmake --build build -j && ./build/tests/test_people_editor && ./build/tests/test_media_editor && ./build/tests/test_admin_shell
```

Expected: PASS.

- [ ] **Step 7: Verify the tests are not vacuous**

Four mutations, each restored with `touch` before the next:

1. Delete the `m_manifest.purge_backups()` call. Expected: the purge case FAILS.
2. Make delete set `published = false` instead of erasing. Expected: the delete case FAILS.
3. Add a `ctx.revisions.record(...)` call to the staff save path. Expected: the no-history case FAILS. **This mutation is the point of that test** — it is the only thing standing between a future edit and a silently retained name.
4. Remove the warning paragraph. Expected: the warning case FAILS.

```bash
git checkout -- src/admin/people_editor.cpp && touch src/admin/people_editor.cpp && cmake --build build -j
```

- [ ] **Step 8: Commit**

```bash
git add src/admin/people_editor.hpp src/admin/people_editor.cpp src/admin/admin_shell.cpp \
        tests/test_people_editor.cpp tests/CMakeLists.txt
git commit -m "feat(admin): edit staff and alumni, and make a takedown purge the backups"
```

---

## Task 10: Type sniffing and the size cap

**Files:**
- Create: `src/media/upload_guard.hpp`, `src/media/upload_guard.cpp`
- Create test: `tests/test_upload_guard.cpp`
- Modify: `tests/CMakeLists.txt`, `wt_config.template.xml`

**Interfaces:**
- Produces:
  - `enum class media::image_kind { jpeg, png };`
  - `std::optional<media::image_kind> media::sniff(std::string_view bytes)`
  - `inline constexpr std::size_t media::max_upload_bytes = 8u * 1024u * 1024u;`
  - `std::string media::extension_for(image_kind kind)` — `".jpg"` / `".png"`
  - `std::string media::filename_for(const std::string& asset_key, image_kind kind)`

**A note on where the size cap really lives.** The spec says the cap is "applied to the stream, before the file is written". `Wt::WFileUpload` spools the request body to a temporary file before any application code sees it, so the only cap that can act before a byte is written is Wt's own `<max-request-size>`. That is set in `wt_config.template.xml` here, and `max_upload_bytes` is a second, smaller check the guard applies to the spooled file. Both exist: the config stops a multi-gigabyte body from ever being spooled, the guard stops an 9 MB image from becoming an asset. Task 13 wires the second one.

- [ ] **Step 1: Write the failing test**

Create `tests/test_upload_guard.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>
#include <string>

#include "media/upload_guard.hpp"

namespace
{
	// The smallest byte sequences that carry each format's signature. Nothing
	// in sniff() looks past them.
	const std::string png_magic{"\x89PNG\r\n\x1a\n", 8};
	const std::string jpeg_magic{"\xFF\xD8\xFF\xE0", 4};
} // namespace

TEST_CASE("type is decided by magic bytes, never by extension", "[upload_guard]")
{
	CHECK(media::sniff(png_magic) == media::image_kind::png);
	CHECK(media::sniff(jpeg_magic) == media::image_kind::jpeg);

	// The case this exists for: a .png that is not a PNG. An extension is
	// attacker-chosen and a browser will happily be told a file is an image
	// when it is a script.
	CHECK_FALSE(media::sniff("GIF89a...").has_value());
	CHECK_FALSE(media::sniff("<?php echo 1; ?>").has_value());
	CHECK_FALSE(media::sniff("<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>").has_value());
	CHECK_FALSE(media::sniff("").has_value());

	// Truncated signatures. A file shorter than the signature must not read
	// past its end.
	CHECK_FALSE(media::sniff(png_magic.substr(0, 4)).has_value());
	CHECK_FALSE(media::sniff(jpeg_magic.substr(0, 2)).has_value());
}

TEST_CASE("a JPEG is recognised whatever APPn marker follows the signature", "[upload_guard]")
{
	// JFIF is APP0, Exif is APP1, and a phone may emit either. Matching the
	// full four bytes of one of them would reject the other.
	CHECK(media::sniff(std::string{"\xFF\xD8\xFF\xE1", 4}) == media::image_kind::jpeg);
	CHECK(media::sniff(std::string{"\xFF\xD8\xFF\xDB", 4}) == media::image_kind::jpeg);
}

TEST_CASE("the generated filename comes from the asset key, never from the client", "[upload_guard]")
{
	// A client-supplied filename is attacker-controlled and lands on a
	// filesystem. Deriving it from the asset key means no upload can name a
	// path, and no upload can name a person: an operator's phone calls a photo
	// IMG_1234.JPG, but a parent's phone might not.
	CHECK(media::filename_for("robot.tim.hero", media::image_kind::png) == "robot-tim-hero.png");
	CHECK(media::filename_for("media.2025.1", media::image_kind::jpeg) == "media-2025-1.jpg");

	// Traversal and separators cannot survive slugification.
	CHECK(media::filename_for("../../etc/passwd", media::image_kind::png) == "etc-passwd.png");
	CHECK(media::filename_for("a key with spaces", media::image_kind::jpeg) == "a-key-with-spaces.jpg");
}

TEST_CASE("the size cap is a real number and smaller than what Wt will spool", "[upload_guard]")
{
	// 8 MB: comfortably above a full-resolution phone photograph and well
	// below the 10 MB max-request-size in wt_config.template.xml, so the
	// guard's refusal — which can explain itself — is what a coach hits first,
	// not Wt's, which cannot.
	CHECK(media::max_upload_bytes == 8u * 1024u * 1024u);
}
```

- [ ] **Step 2: Add the target and run it to verify it fails**

```cmake
# test_upload_guard — sniffing, the size cap, and metadata stripping. This
# parses untrusted binary; per the spec it is the most important test group in
# the sub-project.
add_executable(test_upload_guard test_upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp)
target_include_directories(test_upload_guard PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_upload_guard PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_upload_guard)
```

```bash
cmake -S . -B build && cmake --build build -j
```

Expected: FAILS — `src/media/upload_guard.hpp` does not exist.

- [ ] **Step 3: Write the header**

Create `src/media/upload_guard.hpp`:

```cpp
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace media
{
	enum class image_kind
	{
		jpeg,
		png,
	};

	// Type by magic bytes, NEVER by extension. A .png that is not a PNG is
	// refused: an extension is attacker-chosen, and a browser told a file is an
	// image when it is markup is the whole of stored XSS.
	//
	// Only JPEG and PNG are uploadable. SVG remains servable — the existing
	// store holds logos — but not uploadable through the browser, because
	// stripping metadata from SVG means parsing untrusted XML, and an XML
	// sanitiser against a script vector is a well-known way to be almost right.
	// SVG that is already in the store is made inert by the CSP on every media
	// response instead.
	std::optional<image_kind> sniff(std::string_view bytes);

	// 8 MB. Above a full-resolution phone photograph, below the
	// max-request-size in wt_config.template.xml — so this refusal, which can
	// explain itself, is what a coach hits first rather than Wt's, which cannot.
	inline constexpr std::size_t max_upload_bytes = 8u * 1024u * 1024u;

	std::string extension_for(image_kind kind);

	// Derived from the asset key, never taken from the client. No upload can
	// name a path, and no upload can name a person.
	std::string filename_for(const std::string& asset_key, image_kind kind);
} // namespace media
```

`strip_result`, `strip_jpeg`, `strip_png` and `strip_metadata` are **not** declared here. Task 11 adds `strip_result` and `strip_jpeg`; Task 12 adds `strip_png` and the `strip_metadata` dispatcher that calls both. Declaring them now would mean stubs returning "not implemented" — dead code that a reader cannot distinguish from a refusal path, in the one file where a wrong refusal path publishes a student's GPS coordinates.

- [ ] **Step 4: Implement sniffing and naming**

Create `src/media/upload_guard.cpp` with everything except the strippers, which Tasks 11 and 12 add:

```cpp
#include "upload_guard.hpp"

#include <cctype>

namespace media
{
	std::optional<image_kind> sniff(std::string_view bytes)
	{
		// Compared as unsigned: char is signed on this platform, so a literal
		// comparison against '\x89' would be a comparison against a negative
		// number and silently never match.
		const auto at = [bytes](std::size_t index) -> unsigned char
		{
			return static_cast<unsigned char>(bytes[index]);
		};

		if(bytes.size() >= 8 && at(0) == 0x89 && at(1) == 'P' && at(2) == 'N' && at(3) == 'G' && at(4) == 0x0D &&
		   at(5) == 0x0A && at(6) == 0x1A && at(7) == 0x0A)
		{
			return image_kind::png;
		}

		// SOI followed by any marker. Matching the full JFIF signature would
		// reject an Exif JPEG, and every phone emits one or the other.
		if(bytes.size() >= 4 && at(0) == 0xFF && at(1) == 0xD8 && at(2) == 0xFF)
		{
			return image_kind::jpeg;
		}

		return std::nullopt;
	}

	std::string extension_for(image_kind kind)
	{
		return kind == image_kind::png ? ".png" : ".jpg";
	}

	std::string filename_for(const std::string& asset_key, image_kind kind)
	{
		// Deliberately not paths::slugify: this must not grow a dependency on a
		// header about URL paths, and the rule here is narrower — every run of
		// anything that is not a letter or a digit becomes one hyphen, and the
		// result is trimmed. That is enough to make traversal, separators and
		// leading dots unrepresentable.
		std::string out;
		out.reserve(asset_key.size());
		bool pending_hyphen = false;
		for(const unsigned char c: asset_key)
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
		return out + extension_for(kind);
	}

} // namespace media
```

Nothing else. The three stripping functions arrive with their implementations in Tasks 11 and 12.

- [ ] **Step 5: Raise the request-size ceiling**

In `wt_config.template.xml`, change:

```xml
    <max-request-size>1024</max-request-size>
```

to:

```xml
    <!-- Kilobytes. Raised from 1024 for image upload: a full-resolution phone
         photograph routinely exceeds 1 MB, and Wt refuses the whole request
         before any application code sees it, so the old ceiling made upload
         fail with a message nothing in this codebase could improve on.
         media::max_upload_bytes is 8 MB, deliberately below this, so the
         refusal a coach actually hits is the one that can explain itself. -->
    <max-request-size>10240</max-request-size>
```

- [ ] **Step 6: Run the tests to verify they pass**

```bash
cmake --build build -j && ./build/tests/test_upload_guard
```

Expected: PASS.

- [ ] **Step 7: Verify the tests are not vacuous**

Three mutations, each restored with `touch` before the next:

1. Change `sniff` to decide by looking for `"PNG"` anywhere in the input rather than at offset 1. Expected: the magic-bytes case FAILS — `"<?php"` will not match, but add `"a file mentioning PNG somewhere"` to the negative list first if it does not already fail.
2. Remove the `bytes.size() >= 8` guard. Expected: the truncated case FAILS, or crashes under a sanitiser — either is the finding.
3. Make `filename_for` return `asset_key + extension_for(kind)`. Expected: the filename case FAILS on the traversal input.

```bash
git checkout -- src/media/upload_guard.cpp && touch src/media/upload_guard.cpp && cmake --build build -j
```

- [ ] **Step 8: Commit**

```bash
git add src/media/upload_guard.hpp src/media/upload_guard.cpp tests/test_upload_guard.cpp \
        tests/CMakeLists.txt wt_config.template.xml
git commit -m "feat(media): sniff upload types by magic bytes and name files ourselves"
```

---

## Task 11: Strip metadata from JPEG

**Files:**
- Modify: `src/media/upload_guard.hpp`, `src/media/upload_guard.cpp`
- Test: `tests/test_upload_guard.cpp`

**Interfaces:**
- Produces: `media::strip_result media::strip_jpeg(std::string_view input)`.

**What is kept and what is dropped.** A JPEG is SOI, then a sequence of marker segments, then SOS followed by entropy-coded data to EOI. Kept: `SOI` (D8), `SOF0`–`SOF15` (C0–CF, except C4/C8/CC which are DHT/JPG/DAC), `DHT` (C4), `DQT` (DB), `DRI` (DD), `SOS` (DA) and everything after it, `EOI` (D9). Dropped: every `APPn` (E0–EF) — which is where Exif GPS, timestamps and camera serial numbers live — and `COM` (FE).

`DRI` is kept though the spec's illustrative list does not name it: a JPEG using restart intervals does not decode without it, so it is image-critical by the spec's own rule rather than an addition to it.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_upload_guard.cpp`:

```cpp
namespace
{
	// A JPEG assembled from named segments, so a case can say what it is
	// building rather than carry an opaque blob.
	struct jpeg_builder
	{
		std::string bytes{"\xFF\xD8", 2}; // SOI

		jpeg_builder& segment(unsigned char marker, const std::string& payload)
		{
			bytes.push_back('\xFF');
			bytes.push_back(static_cast<char>(marker));
			const auto length = payload.size() + 2; // the length field counts itself
			bytes.push_back(static_cast<char>((length >> 8) & 0xFF));
			bytes.push_back(static_cast<char>(length & 0xFF));
			bytes += payload;
			return *this;
		}

		// SOS, then entropy-coded data, then EOI.
		jpeg_builder& scan(const std::string& entropy)
		{
			segment(0xDA, std::string(4, '\x01'));
			bytes += entropy;
			bytes += std::string{"\xFF\xD9", 2};
			return *this;
		}
	};

	bool contains(const std::string& haystack, const std::string& needle)
	{
		return haystack.find(needle) != std::string::npos;
	}
} // namespace

TEST_CASE("stripping a JPEG drops every APPn and keeps the image", "[upload_guard][jpeg]")
{
	jpeg_builder builder;
	// APP1 carrying an Exif block with something that looks exactly like what
	// a phone puts there. This is the payload the whole feature exists for.
	builder.segment(0xE1, std::string{"Exif\0\0", 6} + "GPSLatitude 41.8781 GPSLongitude -87.6298");
	builder.segment(0xE0, std::string{"JFIF\0", 5} + "\x01\x01\x00\x00\x01\x00\x01\x00\x00");
	builder.segment(0xFE, "A comment naming the photographer");
	builder.segment(0xDB, std::string(64, '\x10')); // DQT
	builder.segment(0xC0, std::string(15, '\x08')); // SOF0
	builder.segment(0xC4, std::string(20, '\x00')); // DHT
	builder.scan("entropy coded scan data");

	const auto result = media::strip_jpeg(builder.bytes);
	REQUIRE(result.error.empty());

	CHECK_FALSE(contains(result.bytes, "GPSLatitude"));
	CHECK_FALSE(contains(result.bytes, "GPSLongitude"));
	CHECK_FALSE(contains(result.bytes, "Exif"));
	CHECK_FALSE(contains(result.bytes, "JFIF"));
	CHECK_FALSE(contains(result.bytes, "A comment naming the photographer"));

	// And the image survives: signature, quantisation, frame, Huffman, scan.
	CHECK(result.bytes.substr(0, 2) == std::string{"\xFF\xD8", 2});
	CHECK(contains(result.bytes, std::string{"\xFF\xDB", 2}));
	CHECK(contains(result.bytes, std::string{"\xFF\xC0", 2}));
	CHECK(contains(result.bytes, std::string{"\xFF\xC4", 2}));
	CHECK(contains(result.bytes, "entropy coded scan data"));
	CHECK(result.bytes.substr(result.bytes.size() - 2) == std::string{"\xFF\xD9", 2});
	// Strictly smaller: something was actually removed.
	CHECK(result.bytes.size() < builder.bytes.size());
}

TEST_CASE("a restart interval survives stripping", "[upload_guard][jpeg]")
{
	// DRI is not in the spec's illustrative keep-list, but a JPEG using restart
	// intervals does not decode without it — so it is image-critical by the
	// rule the spec states rather than an addition to it.
	jpeg_builder builder;
	builder.segment(0xDB, std::string(64, '\x10'));
	builder.segment(0xDD, std::string{"\x00\x10", 2}); // DRI
	builder.segment(0xC0, std::string(15, '\x08'));
	builder.segment(0xC4, std::string(20, '\x00'));
	builder.scan("scan");

	const auto result = media::strip_jpeg(builder.bytes);
	REQUIRE(result.error.empty());
	CHECK(contains(result.bytes, std::string{"\xFF\xDD", 2}));
}

TEST_CASE("stripping refuses malformed and adversarial JPEGs", "[upload_guard][jpeg]")
{
	jpeg_builder valid;
	valid.segment(0xDB, std::string(64, '\x10'));
	valid.segment(0xC0, std::string(15, '\x08'));
	valid.segment(0xC4, std::string(20, '\x00'));
	valid.scan("scan");

	SECTION("truncated at every length")
	{
		// Every prefix of a valid file. Each must be refused or accepted
		// without reading past the buffer — never crash, never hang. This is
		// the case that catches an off-by-one in a length field, which is the
		// classic way a hand-rolled parser of untrusted binary goes wrong.
		for(std::size_t length = 1; length < valid.bytes.size(); ++length)
		{
			const auto result = media::strip_jpeg(std::string_view{valid.bytes}.substr(0, length));
			// No assertion on which answer: a prefix ending exactly at EOI is
			// legitimately complete. The assertion is that this loop returns.
			(void)result;
		}
		SUCCEED("no truncation read past the buffer");
	}

	SECTION("a segment length that runs past the end of the file")
	{
		// The attack: a length field claiming more bytes than exist. A parser
		// that trusts it reads whatever is after the buffer.
		std::string hostile{"\xFF\xD8", 2};
		hostile += std::string{"\xFF\xE1", 2};
		hostile += std::string{"\xFF\xFF", 2}; // claims 65535 bytes
		hostile += "short";
		const auto result = media::strip_jpeg(hostile);
		CHECK_FALSE(result.error.empty());
	}

	SECTION("a segment length below the two bytes it counts itself")
	{
		std::string hostile{"\xFF\xD8", 2};
		hostile += std::string{"\xFF\xE1\x00\x01", 4}; // length 1: impossible
		hostile += "data";
		const auto result = media::strip_jpeg(hostile);
		CHECK_FALSE(result.error.empty());
	}

	SECTION("no scan at all")
	{
		std::string headers_only{"\xFF\xD8", 2};
		const auto  result = media::strip_jpeg(headers_only);
		// A JPEG with no image data is not an image. Refusing means an upload
		// cannot produce a zero-byte asset that renders as a broken icon.
		CHECK_FALSE(result.error.empty());
	}

	SECTION("a run of padding bytes between segments")
	{
		// 0xFF fill bytes before a marker are legal and real encoders emit
		// them. Refusing a valid image is a bug too.
		std::string padded{"\xFF\xD8", 2};
		padded += std::string(8, '\xFF');
		padded += std::string{"\xDB\x00\x43", 3} + std::string(64, '\x10');
		padded += std::string{"\xFF\xC0\x00\x11", 4} + std::string(15, '\x08');
		padded += std::string{"\xFF\xC4\x00\x16", 4} + std::string(20, '\x00');
		padded += std::string{"\xFF\xDA\x00\x06", 4} + std::string(4, '\x01');
		padded += "scan";
		padded += std::string{"\xFF\xD9", 2};
		const auto result = media::strip_jpeg(padded);
		CHECK(result.error.empty());
	}

	SECTION("not a JPEG at all")
	{
		CHECK_FALSE(media::strip_jpeg("").error.empty());
		CHECK_FALSE(media::strip_jpeg("plain text").error.empty());
		CHECK_FALSE(media::strip_jpeg(std::string(1000, '\xFF')).error.empty());
	}
}
```

- [ ] **Step 2: Run the tests to verify they fail**

```bash
cmake --build build -j && ./build/tests/test_upload_guard "[jpeg]"
```

Expected: compilation FAILS — the function is not declared. Task 10 deliberately left the strippers out so each lands with its implementation.

- [ ] **Step 3: Implement**

First declare the result type and this stripper in `src/media/upload_guard.hpp`:

```cpp
	struct strip_result
	{
		// The re-emitted image. Empty when error is non-empty.
		std::string bytes;
		// Non-empty means refused. Names the rule, so a coach can act on it.
		std::string error;
	};

	// Re-emit the image from its image-critical segments only, discarding all
	// metadata.
	//
	// Phone photographs carry GPS coordinates, timestamps and camera serial
	// numbers. Publishing a student's photograph with home-address-precision
	// GPS attached would be a worse privacy failure than anything the tier
	// split was built to prevent, and making upload easy makes it likelier.
	//
	// Hand-rolled rather than delegated to an image library: libvips or
	// ImageMagick would strip metadata as a side effect of re-encoding, but
	// they are heavyweight for a project whose entire dependency list is Wt,
	// OpenSSL and libcmark, and re-encoding loses quality on every upload. The
	// cost of hand-rolling is that this parses untrusted binary, which is why
	// tests/test_upload_guard.cpp covers truncated, malformed and adversarial
	// inputs at length.
	strip_result strip_jpeg(std::string_view input);
```

Then define it in `src/media/upload_guard.cpp`:

```cpp
	namespace
	{
		// Markers with no length field and no payload.
		bool is_standalone_marker(unsigned char marker)
		{
			// RST0-RST7, SOI, EOI, TEM.
			return (marker >= 0xD0 && marker <= 0xD9) || marker == 0x01;
		}

		// Kept because dropping it produces a file that does not decode.
		// Everything not named here is metadata by elimination — which is the
		// safe direction to be wrong in: a new APPn marker invented tomorrow is
		// dropped by default rather than passed through by default.
		bool is_image_critical_jpeg_segment(unsigned char marker)
		{
			if(marker == 0xC4 || marker == 0xDB || marker == 0xDD || marker == 0xDA)
			{
				return true; // DHT, DQT, DRI, SOS
			}
			// SOF0-SOF15. C4 is DHT, C8 is JPG and CC is DAC — none of them a
			// frame header, and the first is already accepted above.
			if(marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC)
			{
				return true;
			}
			return false;
		}
	} // namespace

	strip_result strip_jpeg(std::string_view input)
	{
		if(sniff(input) != image_kind::jpeg)
		{
			return {{}, "That file is not a JPEG."};
		}

		const auto at = [input](std::size_t index) -> unsigned char
		{
			return static_cast<unsigned char>(input[index]);
		};

		std::string out{"\xFF\xD8", 2};
		std::size_t pos      = 2; // past SOI
		bool        saw_scan = false;

		while(pos < input.size())
		{
			// Fill bytes before a marker are legal and real encoders emit them.
			if(at(pos) != 0xFF)
			{
				return {{}, "That JPEG is malformed and was not uploaded."};
			}
			while(pos < input.size() && at(pos) == 0xFF)
			{
				++pos;
			}
			if(pos >= input.size())
			{
				return {{}, "That JPEG ends in the middle of a marker and was not uploaded."};
			}

			const unsigned char marker = at(pos);
			++pos;

			if(marker == 0xD9) // EOI
			{
				out += std::string{"\xFF\xD9", 2};
				// Anything after EOI is trailing junk — a favourite place to
				// hide a payload — and is discarded with everything else.
				break;
			}

			if(is_standalone_marker(marker))
			{
				// RSTn outside a scan is meaningless; inside one it is copied
				// with the entropy data below, not here.
				continue;
			}

			if(pos + 2 > input.size())
			{
				return {{}, "That JPEG ends in the middle of a segment and was not uploaded."};
			}
			const std::size_t length = (static_cast<std::size_t>(at(pos)) << 8) | at(pos + 1);
			// The length counts its own two bytes, so anything below 2 is
			// impossible and anything past the end is a claim about memory this
			// file does not own.
			if(length < 2 || pos + length > input.size())
			{
				return {{}, "That JPEG's internal lengths do not add up and was not uploaded."};
			}

			if(marker == 0xDA) // SOS: header, then entropy data to EOI
			{
				saw_scan = true;
				out.push_back('\xFF');
				out.push_back(static_cast<char>(marker));
				out += input.substr(pos, length);

				std::size_t scan = pos + length;
				// Copy entropy-coded data verbatim until EOI. A 0xFF inside it
				// is escaped as FF 00, and RSTn markers are legal within it, so
				// neither ends the scan.
				while(scan + 1 < input.size())
				{
					if(at(scan) == 0xFF && at(scan + 1) != 0x00 && !(at(scan + 1) >= 0xD0 && at(scan + 1) <= 0xD7))
					{
						break;
					}
					++scan;
				}
				out += input.substr(pos + length, scan - (pos + length));
				pos = scan;
				continue;
			}

			if(is_image_critical_jpeg_segment(marker))
			{
				out.push_back('\xFF');
				out.push_back(static_cast<char>(marker));
				out += input.substr(pos, length);
			}
			// Everything else — every APPn, every COM — is dropped without
			// being copied anywhere. That is the whole point.

			pos += length;
		}

		if(!saw_scan)
		{
			return {{}, "That file has no image data in it and was not uploaded."};
		}
		if(out.size() < 2 || out.compare(out.size() - 2, 2, std::string{"\xFF\xD9", 2}) != 0)
		{
			// A file that ran out before EOI. Refuse rather than close it
			// ourselves: an image we had to repair is an image we do not
			// understand.
			return {{}, "That JPEG is incomplete and was not uploaded."};
		}
		return {out, {}};
	}
```

Add `#include <string>` and `#include <cstddef>` if not already present.

- [ ] **Step 4: Run the tests to verify they pass**

```bash
cmake --build build -j && ./build/tests/test_upload_guard
```

Expected: PASS. If the truncation loop hangs, that is a real infinite loop in the parser and the finding is the hang — fix the advance, do not shorten the loop.

- [ ] **Step 5: Run it under BOTH builds — and know what each one can and cannot see**

The truncation section exists to catch reads past the buffer, and neither build alone catches all of them. This was established empirically during Task 10; do not substitute one run for the other.

```bash
# The sanitiser build. RelWithDebInfo, not Debug: it defines NDEBUG, matching the
# Release build the Dockerfile ships, so libstdc++'s own bounds assertions are
# compiled out and what you are testing is the code as shipped plus instrumentation.
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build build-asan -j --target test_upload_guard
./build-asan/tests/test_upload_guard

# The plain build. NOT redundant — see below.
cmake --build build -j --target test_upload_guard
./build/tests/test_upload_guard
```

Both must pass with no sanitiser report.

**ASan is blind to an overread that stays inside a `std::string`'s small-string buffer.** libstdc++ stores strings of 15 bytes or fewer inline in the object rather than on the heap, so reading one byte past a short literal touches the object's own storage and ASan sees nothing. Verified during Task 10: the identical overread on a `make_unique<char[]>(4)` allocation is caught immediately (`heap-buffer-overflow`, `READ of size 1`, `0 bytes after 4-byte region`), while on a short `std::string` it passes clean.

Two consequences, both binding:

1. **Any fixture whose bounds you want ASan to police must be heap-allocated and comfortably past the SSO threshold** — 16 bytes minimum, and pad generously. A truncation case built from a short string literal is invisible to the sanitiser however correct the test looks. For the truncation loop below, the short prefixes (1–15 bytes) are exactly the ones ASan cannot see.
2. **The plain build is a second, non-redundant gate**, because it is the one where libstdc++'s bounds assertions are live and therefore the one that catches the short-input SSO cases ASan misses. Run both. A task that runs only the sanitiser build has not checked the short prefixes; one that runs only the plain build has not checked anything in the configuration that ships.

`build-asan/` is scratch and is not covered by `.gitignore`'s `build/` pattern. Task 10 added the line; confirm it is there before your first commit:

```bash
git check-ignore -v build-asan/CMakeCache.txt
```

- [ ] **Step 6: Verify the tests are not vacuous**

Four mutations, each restored with `touch` before the next:

1. Add `0xE1` to `is_image_critical_jpeg_segment`. Expected: the APPn case FAILS on `GPSLatitude`. **This is the mutation that matters** — it is precisely the defect that would publish a student's home coordinates.
2. Delete the `pos + length > input.size()` guard. Expected: the runs-past-the-end case FAILS, and the sanitiser build reports a heap overread on the truncation loop.
3. Delete the `length < 2` guard. Expected: the length-below-two case FAILS or the parser loops.
4. Delete the `saw_scan` check. Expected: the no-scan case FAILS.

```bash
git checkout -- src/media/upload_guard.cpp && touch src/media/upload_guard.cpp && cmake --build build -j
```

- [ ] **Step 7: Commit**

```bash
git add src/media/upload_guard.cpp tests/test_upload_guard.cpp
git commit -m "feat(media): re-emit JPEGs without Exif, GPS or any other APPn"
```

---

## Task 12: Strip metadata from PNG

**Files:**
- Modify: `src/media/upload_guard.hpp`, `src/media/upload_guard.cpp`
- Test: `tests/test_upload_guard.cpp`

**Interfaces:**
- Produces: `media::strip_result media::strip_png(std::string_view input)`.

**What is kept and what is dropped.** A PNG is the 8-byte signature followed by chunks, each `length:4 | type:4 | data:length | crc:4`. Kept: `IHDR`, `PLTE`, `IDAT`, `IEND`, and `tRNS`. Dropped: everything else — `tEXt`, `iTXt`, `zTXt` (where comments and software names live), `eXIf` (where GPS lives), `tIME`, and every other ancillary chunk.

`tRNS` is kept though the spec's illustrative list does not name it: it carries transparency for palette images, so dropping it visibly changes the picture. That is image-critical by the spec's own rule, the same argument as `DRI` in Task 11.

CRCs are **verified but not recomputed** — chunks are copied whole, including their CRC, so the bytes stay valid. Verification is what makes "a malformed image is refused" real rather than aspirational.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_upload_guard.cpp`:

```cpp
namespace
{
	// The CRC-32 PNG uses, so a test can build chunks a strict parser accepts.
	std::uint32_t png_crc(const std::string& type_and_data)
	{
		static std::uint32_t table[256];
		static bool          built = false;
		if(!built)
		{
			for(std::uint32_t n = 0; n < 256; ++n)
			{
				std::uint32_t c = n;
				for(int k = 0; k < 8; ++k)
				{
					c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
				}
				table[n] = c;
			}
			built = true;
		}

		std::uint32_t crc = 0xFFFFFFFFu;
		for(const unsigned char byte: type_and_data)
		{
			crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8);
		}
		return crc ^ 0xFFFFFFFFu;
	}

	std::string be32(std::uint32_t value)
	{
		std::string out(4, '\0');
		out[0] = static_cast<char>((value >> 24) & 0xFF);
		out[1] = static_cast<char>((value >> 16) & 0xFF);
		out[2] = static_cast<char>((value >> 8) & 0xFF);
		out[3] = static_cast<char>(value & 0xFF);
		return out;
	}

	std::string png_chunk(const std::string& type, const std::string& data)
	{
		const auto body = type + data;
		return be32(static_cast<std::uint32_t>(data.size())) + body + be32(png_crc(body));
	}

	struct png_builder
	{
		std::string bytes{"\x89PNG\r\n\x1a\n", 8};

		png_builder& chunk(const std::string& type, const std::string& data)
		{
			bytes += png_chunk(type, data);
			return *this;
		}
	};
} // namespace

TEST_CASE("stripping a PNG drops text and Exif chunks and keeps the image", "[upload_guard][png]")
{
	png_builder builder;
	builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
	builder.chunk("eXIf", "GPSLatitude 41.8781 GPSLongitude -87.6298");
	builder.chunk("tEXt", std::string{"Software\0Some Phone Camera 12.3", 31});
	builder.chunk("tIME", std::string{"\x07\xE9\x08\x0A\x0C\x00\x00", 7});
	builder.chunk("PLTE", std::string(3, '\x00'));
	builder.chunk("tRNS", std::string(1, '\x00'));
	builder.chunk("IDAT", "compressed image data");
	builder.chunk("IEND", "");

	const auto result = media::strip_png(builder.bytes);
	REQUIRE(result.error.empty());

	CHECK_FALSE(contains(result.bytes, "GPSLatitude"));
	CHECK_FALSE(contains(result.bytes, "eXIf"));
	CHECK_FALSE(contains(result.bytes, "Some Phone Camera"));
	CHECK_FALSE(contains(result.bytes, "tEXt"));
	CHECK_FALSE(contains(result.bytes, "tIME"));

	CHECK(result.bytes.substr(0, 8) == std::string{"\x89PNG\r\n\x1a\n", 8});
	CHECK(contains(result.bytes, "IHDR"));
	CHECK(contains(result.bytes, "PLTE"));
	CHECK(contains(result.bytes, "IDAT"));
	CHECK(contains(result.bytes, "compressed image data"));
	CHECK(contains(result.bytes, "IEND"));
	// tRNS carries transparency for palette images, not metadata: dropping it
	// visibly changes the picture, so it is image-critical by the same rule
	// that keeps DRI in a JPEG.
	CHECK(contains(result.bytes, "tRNS"));
	CHECK(result.bytes.size() < builder.bytes.size());
}

TEST_CASE("multiple IDAT chunks all survive and stay in order", "[upload_guard][png]")
{
	// Real encoders split image data across many IDATs. Keeping only the first
	// produces a file that decodes to a truncated image rather than failing —
	// the worst kind of wrong.
	png_builder builder;
	builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
	builder.chunk("IDAT", "first part ");
	builder.chunk("tEXt", std::string{"Comment\0dropped", 15});
	builder.chunk("IDAT", "second part");
	builder.chunk("IEND", "");

	const auto result = media::strip_png(builder.bytes);
	REQUIRE(result.error.empty());
	CHECK(contains(result.bytes, "first part "));
	CHECK(contains(result.bytes, "second part"));
	CHECK(result.bytes.find("first part ") < result.bytes.find("second part"));
	CHECK_FALSE(contains(result.bytes, "dropped"));
}

TEST_CASE("stripping refuses malformed and adversarial PNGs", "[upload_guard][png]")
{
	png_builder valid;
	valid.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
	valid.chunk("IDAT", "compressed image data");
	valid.chunk("IEND", "");

	SECTION("truncated at every length")
	{
		for(std::size_t length = 1; length < valid.bytes.size(); ++length)
		{
			const auto result = media::strip_png(std::string_view{valid.bytes}.substr(0, length));
			// Every prefix short of the whole file is incomplete, so every one
			// must be refused — unlike JPEG, where a prefix ending at EOI is
			// legitimately complete.
			CHECK_FALSE(result.error.empty());
		}
	}

	SECTION("a chunk length claiming more than the file holds")
	{
		std::string hostile{"\x89PNG\r\n\x1a\n", 8};
		hostile += be32(0xFFFFFFF0u) + "IDAT" + "short";
		CHECK_FALSE(media::strip_png(hostile).error.empty());
	}

	SECTION("a chunk whose CRC does not match its contents")
	{
		std::string corrupt{"\x89PNG\r\n\x1a\n", 8};
		corrupt += png_chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		// A valid IDAT whose data is then altered, leaving the CRC stale.
		auto idat = png_chunk("IDAT", "compressed image data");
		idat[idat.size() - 5] = static_cast<char>(idat[idat.size() - 5] ^ 0xFF);
		corrupt += idat;
		corrupt += png_chunk("IEND", "");
		// Verified, not recomputed. Copying a chunk with a stale CRC would
		// produce a file every decoder rejects, discovered by a visitor rather
		// than at upload.
		CHECK_FALSE(media::strip_png(corrupt).error.empty());
	}

	SECTION("no IHDR")
	{
		std::string headerless{"\x89PNG\r\n\x1a\n", 8};
		headerless += png_chunk("IDAT", "data");
		headerless += png_chunk("IEND", "");
		CHECK_FALSE(media::strip_png(headerless).error.empty());
	}

	SECTION("no IDAT")
	{
		std::string imageless{"\x89PNG\r\n\x1a\n", 8};
		imageless += png_chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		imageless += png_chunk("IEND", "");
		CHECK_FALSE(media::strip_png(imageless).error.empty());
	}

	SECTION("trailing bytes after IEND")
	{
		// A favourite place to hide a payload. Dropped with everything else,
		// and the file is still accepted, because the image itself is intact.
		auto padded = valid.bytes;
		padded += "a hidden appendix";
		const auto result = media::strip_png(padded);
		REQUIRE(result.error.empty());
		CHECK_FALSE(contains(result.bytes, "a hidden appendix"));
	}

	SECTION("not a PNG at all")
	{
		CHECK_FALSE(media::strip_png("").error.empty());
		CHECK_FALSE(media::strip_png("plain text").error.empty());
		CHECK_FALSE(media::strip_png(std::string(1000, '\x00')).error.empty());
	}
}
```

- [ ] **Step 2: Run the tests to verify they fail**

```bash
cmake --build build -j && ./build/tests/test_upload_guard "[png]"
```

Expected: compilation FAILS — the function is not declared. Task 10 deliberately left the strippers out so each lands with its implementation.

- [ ] **Step 3: Implement**

First declare this stripper and the dispatcher in `src/media/upload_guard.hpp`, beside `strip_jpeg`:

```cpp
	strip_result strip_png(std::string_view input);

	// Sniffs, then dispatches. The single entry point every caller outside this
	// file uses: a caller that picked the stripper itself would be a caller
	// deciding an image's type, and type is decided by magic bytes here and
	// nowhere else.
	strip_result strip_metadata(std::string_view input);
```

Then define both in `src/media/upload_guard.cpp` — first `strip_png`:

```cpp
	namespace
	{
		std::uint32_t crc32_png(const char* data, std::size_t size)
		{
			static std::uint32_t table[256];
			static bool          built = false;
			if(!built)
			{
				for(std::uint32_t n = 0; n < 256; ++n)
				{
					std::uint32_t c = n;
					for(int k = 0; k < 8; ++k)
					{
						c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
					}
					table[n] = c;
				}
				built = true;
			}

			std::uint32_t crc = 0xFFFFFFFFu;
			for(std::size_t i = 0; i < size; ++i)
			{
				crc = table[(crc ^ static_cast<unsigned char>(data[i])) & 0xFF] ^ (crc >> 8);
			}
			return crc ^ 0xFFFFFFFFu;
		}

		// Kept because dropping it changes the picture. Everything else is
		// metadata by elimination, which is the safe direction to be wrong in:
		// a chunk type invented tomorrow is dropped by default.
		bool is_image_critical_png_chunk(std::string_view type)
		{
			return type == "IHDR" || type == "PLTE" || type == "IDAT" || type == "IEND" || type == "tRNS";
		}
	} // namespace

	strip_result strip_png(std::string_view input)
	{
		if(sniff(input) != image_kind::png)
		{
			return {{}, "That file is not a PNG."};
		}

		std::string out{"\x89PNG\r\n\x1a\n", 8};
		std::size_t pos       = 8;
		bool        saw_ihdr  = false;
		bool        saw_idat  = false;
		bool        saw_iend  = false;

		while(pos < input.size())
		{
			// length:4 | type:4 | data:length | crc:4
			if(pos + 8 > input.size())
			{
				return {{}, "That PNG ends in the middle of a chunk and was not uploaded."};
			}

			const auto at = [input](std::size_t index) -> std::uint32_t
			{
				return static_cast<unsigned char>(input[index]);
			};
			const std::uint32_t length = (at(pos) << 24) | (at(pos + 1) << 16) | (at(pos + 2) << 8) | at(pos + 3);

			// Checked against the buffer before it is added to anything, so a
			// length near the top of the range cannot wrap the addition and
			// produce a small, passing sum.
			if(length > input.size() - pos - 8)
			{
				return {{}, "That PNG's internal lengths do not add up and was not uploaded."};
			}

			const std::size_t      body_start = pos + 4;               // type, then data
			const std::size_t      body_size  = 4 + length;
			const std::string_view type       = input.substr(body_start, 4);
			const std::size_t      crc_at     = body_start + body_size;

			const std::uint32_t declared =
			  (at(crc_at) << 24) | (at(crc_at + 1) << 16) | (at(crc_at + 2) << 8) | at(crc_at + 3);
			// Verified, not recomputed: chunks are copied whole, including
			// their CRC, so the bytes stay valid. Verifying is what makes
			// "a malformed image is refused" real — a chunk copied with a
			// stale CRC produces a file every decoder rejects, discovered by a
			// visitor rather than at upload.
			if(crc32_png(input.data() + body_start, body_size) != declared)
			{
				return {{}, "That PNG is damaged — one of its internal checksums does not match — and was not "
				            "uploaded."};
			}

			if(type == "IHDR")
			{
				saw_ihdr = true;
			}
			else if(type == "IDAT")
			{
				saw_idat = true;
			}

			if(is_image_critical_png_chunk(type))
			{
				out += input.substr(pos, 8 + length + 4);
			}

			pos = crc_at + 4;

			if(type == "IEND")
			{
				saw_iend = true;
				// Anything after IEND is trailing junk — a favourite place to
				// hide a payload — and is discarded with everything else.
				break;
			}
		}

		if(!saw_ihdr)
		{
			return {{}, "That PNG has no header chunk and was not uploaded."};
		}
		if(!saw_idat)
		{
			return {{}, "That file has no image data in it and was not uploaded."};
		}
		if(!saw_iend)
		{
			return {{}, "That PNG is incomplete and was not uploaded."};
		}
		return {out, {}};
	}
```

Add `#include <cstdint>`.

Then the dispatcher, which is what every caller outside this file uses:

```cpp
	strip_result strip_metadata(std::string_view input)
	{
		const auto kind = sniff(input);
		if(!kind.has_value())
		{
			return {{}, "That file is not a JPEG or a PNG. The name it was given does not decide this — the "
			            "contents do."};
		}
		return *kind == image_kind::png ? strip_png(input) : strip_jpeg(input);
	}
```

- [ ] **Step 4: Run the tests to verify they pass**

```bash
cmake --build build -j && ./build/tests/test_upload_guard
```

Expected: PASS.

- [ ] **Step 5: Run it under the sanitiser again**

```bash
cmake --build build-asan -j --target test_upload_guard && ./build-asan/tests/test_upload_guard
cmake --build build -j --target test_upload_guard && ./build/tests/test_upload_guard
```

Expected: PASS under both, with no sanitiser report. Both are required, for the reason Task 11's Step 5 sets out: ASan cannot see an overread that stays inside a short `std::string`'s inline buffer, and the plain build is where libstdc++'s own bounds assertions catch exactly those. The PNG chunk fixtures here are longer than the SSO threshold, so ASan does police them — but the truncation loop's short prefixes are still ASan-invisible and rely on the plain build.

- [ ] **Step 6: Verify the tests are not vacuous**

Five mutations, each restored with `touch` before the next:

1. Add `"eXIf"` to `is_image_critical_png_chunk`. Expected: the text-and-Exif case FAILS on `GPSLatitude`. **This is the mutation that matters.**
2. Change the length check to `if(pos + 8 + length + 4 > input.size())`. Expected: the length-claiming-too-much case FAILS — a 0xFFFFFFF0 length overflows the addition on a 32-bit sum and passes. If it does not fail on this platform's 64-bit `size_t`, say so and keep the subtraction form anyway: it is correct on both.
3. Delete the CRC verification. Expected: the stale-CRC case FAILS.
4. `break` after the first IDAT. Expected: the multiple-IDAT case FAILS.
5. Delete the `saw_iend` check. Expected: the truncation loop FAILS — prefixes ending mid-file would be accepted.

```bash
git checkout -- src/media/upload_guard.cpp && touch src/media/upload_guard.cpp && cmake --build build -j
```

- [ ] **Step 7: Commit**

```bash
git add src/media/upload_guard.cpp tests/test_upload_guard.cpp
git commit -m "feat(media): re-emit PNGs from image-critical chunks only"
```

---

## Task 13: Upload, and the orphan report

**Files:**
- Modify: `src/admin/media_editor.cpp`, `src/media/media_db.hpp`, `src/media/media_db.cpp`, `src/admin/dashboard_view.cpp`
- Test: `tests/test_media_editor.cpp`, `tests/test_media_db.cpp`

**Interfaces:**
- Consumes: `media::sniff`, `max_upload_bytes`, `filename_for`, `strip_metadata` (Tasks 10–12); `manifest_writer::save` (Task 5).
- Produces:
  - `std::vector<std::string> media_db::load_asset_paths()` — every asset's `path`, for the orphan report.
  - `std::vector<std::string> admin::find_orphan_files(media_db& db, const std::filesystem::path& media_dir)` — files under `img/` that no asset names, sorted. Declared in `src/admin/media_editor.hpp`.

**The ordering rule.** The file is written **before** the manifest entry, so a failure never leaves an entry pointing at a missing file. An orphaned file with no entry is harmless and is surfaced on the dashboard. That is the opposite of the intuitive order and it is deliberate.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_media_editor.cpp`:

```cpp
TEST_CASE("an upload refuses a file whose contents are not an image", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-type"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	// A .png that is not a PNG. The extension does not decide this.
	const auto refused = admin::accept_upload(ctx, "logo.new", "The team logo", "<?php echo 1; ?>");
	CHECK_FALSE(refused.empty());
	CHECK(fixture.manifest.load().document.assets.empty());
	// No file written, so a refusal cannot leave an orphan either.
	CHECK(admin::find_orphan_files(fixture.media, fixture.media_root).empty());
}

TEST_CASE("an upload refuses empty alt text before it writes anything", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-alt"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx = fixture.context();
	// NOT NULL accepts "", and an empty alt is refused at startup by the scan.
	// Requiring it at the point of entry means the accessibility gate is never
	// the thing that discovers the problem.
	const auto refused = admin::accept_upload(ctx, "logo.new", "   ", valid_png());
	CHECK_FALSE(refused.empty());
	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK(admin::find_orphan_files(fixture.media, fixture.media_root).empty());
}

TEST_CASE("an upload refuses a file over the size cap", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-size"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto        ctx  = fixture.context();
	std::string huge = valid_png();
	huge.resize(media::max_upload_bytes + 1, 'x');
	const auto refused = admin::accept_upload(ctx, "logo.new", "Described", huge);
	CHECK_FALSE(refused.empty());
	CHECK(fixture.manifest.load().document.assets.empty());
}

TEST_CASE("an accepted upload writes a stripped file and then the manifest entry", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-accept"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto       ctx      = fixture.context();
	const auto rejected = admin::accept_upload(ctx, "robot.tim.hero", "Tim on the field", png_with_exif());
	CHECK(rejected.empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "robot.tim.hero");
	// The filename is generated from the asset key, never taken from the client.
	CHECK(reloaded.document.assets[0].path == "img/robot-tim-hero.png");
	CHECK(reloaded.document.assets[0].alt_text == "Tim on the field");

	// The file is on disk and no longer carries what the camera put there.
	const auto written = fixture.media_root / reloaded.document.assets[0].path;
	REQUIRE(std::filesystem::exists(written));
	std::ifstream     in{written, std::ios::binary};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str().find("GPSLatitude") == std::string::npos);

	// And the scan the writer performs put it in the database, so the image
	// renders without a restart.
	CHECK(fixture.media.find_asset("robot.tim.hero").has_value());
}

TEST_CASE("a file with no manifest entry is reported as an orphan", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-orphan"};
	fixture.write_media_file("img/stray.png");
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	// Harmless — nothing serves it, because nothing names it — but a coach
	// who uploaded something and then hit a refusal deserves to know the file
	// is still there.
	const auto orphans = admin::find_orphan_files(fixture.media, fixture.media_root);
	REQUIRE(orphans.size() == 1);
	CHECK(orphans[0] == "img/stray.png");
}
```

Add two helpers to the anonymous namespace at the top of that file: `valid_png()` returning the smallest CRC-correct PNG (reuse the `png_chunk`/`png_crc` helpers from `tests/test_upload_guard.cpp` by extracting them to `tests/png_fixtures.hpp` and including it from both files), and `png_with_exif()` returning the same with an `eXIf` chunk carrying `"GPSLatitude 41.8781"`.

- [ ] **Step 2: Run to verify it fails**

```bash
cmake --build build -j
```

Expected: FAILS — `admin::accept_upload` and `admin::find_orphan_files` do not exist.

- [ ] **Step 3: Declare the two functions**

Append to `src/admin/media_editor.hpp`:

```cpp
	// Everything an upload does, with no widget involved, so the rules are
	// testable without driving a WFileUpload — which spools to a temp file and
	// cannot be exercised under Wt::Test.
	//
	// Returns an error message, empty on success. The ORDER matters and is the
	// opposite of the intuitive one: the file is written BEFORE the manifest
	// entry, so a failure never leaves an entry pointing at a missing file. An
	// orphaned file with no entry is harmless and is surfaced on the dashboard.
	std::string accept_upload(const render_context& ctx,
	                          const std::string&    asset_key,
	                          const std::string&    alt_text,
	                          const std::string&    file_bytes);

	// Files under <media_dir>/img/ that no asset names, sorted, relative to the
	// media directory.
	std::vector<std::string> find_orphan_files(media_db& db, const std::filesystem::path& media_dir);
```

with `#include <filesystem>`, `#include <string>`, `#include <vector>` and `#include "media/media_db.hpp"`.

- [ ] **Step 4: Implement**

In `src/admin/media_editor.cpp`:

```cpp
	std::string accept_upload(const render_context& ctx,
	                          const std::string&    asset_key,
	                          const std::string&    alt_text,
	                          const std::string&    file_bytes)
	{
		const auto key = trim(asset_key);
		if(key.empty())
		{
			return "Give the image a key — a short name like robot.tim.hero that the page content refers to.";
		}

		// Before anything is read or written. An empty alt is refused at
		// startup by the scan, and requiring it here means the accessibility
		// gate is never the thing that discovers the problem. Note that
		// Asset.alt_text is NOT NULL and NOT NULL accepts "", so the column is
		// not this check.
		const auto description = trim(alt_text);
		if(description.empty())
		{
			return "Every image needs alt text — a sentence describing what is in it, for anyone who cannot see "
			       "it. An image without it is refused when the site starts.";
		}

		if(file_bytes.size() > media::max_upload_bytes)
		{
			return "That file is larger than 8 MB. Nothing was uploaded.";
		}

		const auto kind = media::sniff(file_bytes);
		if(!kind.has_value())
		{
			return "That file is not a JPEG or a PNG. The name it was given does not decide this — the contents "
			       "do.";
		}

		const auto stripped = media::strip_metadata(file_bytes);
		if(!stripped.error.empty())
		{
			// The partial file is never written, so there is nothing to remove.
			return stripped.error;
		}

		const auto relative = std::string{"img/"} + media::filename_for(key, *kind);
		const auto target   = ctx.media_dir / relative;

		std::error_code ec;
		std::filesystem::create_directories(ctx.media_dir / "img", ec);
		if(ec)
		{
			return "Could not create " + (ctx.media_dir / "img").string() + ": " + ec.message();
		}

		{
			// THE FILE FIRST. A manifest entry naming a file that does not
			// exist fails validation for the whole document, which disables
			// reconciliation for every category — a broken manifest is a
			// silently disabled takedown. A file with no entry is harmless and
			// is reported on the dashboard.
			std::ofstream out{target, std::ios::binary | std::ios::trunc};
			if(!out)
			{
				return "Could not write " + target.string() + ". Nothing was uploaded.";
			}
			out.write(stripped.bytes.data(), static_cast<std::streamsize>(stripped.bytes.size()));
			if(!out)
			{
				out.close();
				std::filesystem::remove(target, ec);
				return "Could not write " + target.string() + ". Nothing was uploaded.";
			}
		}

		auto loaded = ctx.manifest.load();
		if(!loaded.errors.empty())
		{
			return "The media manifest could not be read, so the image was not added: " + loaded.errors.front();
		}

		// Replace an existing entry with the same key rather than adding a
		// second: two assets with one key is a state validate_manifest accepts
		// and media_db::upsert_asset then resolves arbitrarily.
		auto& assets = loaded.document.assets;
		auto  existing =
		  std::find_if(assets.begin(), assets.end(), [&key](const asset_entry& e) { return e.key == key; });

		asset_entry entry;
		entry.key      = key;
		entry.path     = relative;
		entry.alt_text = description;
		if(existing != assets.end())
		{
			entry.credit = existing->credit;
			*existing    = entry;
		}
		else
		{
			assets.push_back(entry);
		}

		const auto result = ctx.manifest.save(loaded.document, loaded.on_disk_text);
		if(!result.ok)
		{
			// The file stays. Removing it here would be right in the common
			// case and wrong in the one that matters: if the save refused
			// because someone else edited the manifest, that edit may already
			// name this file.
			std::string joined = "The image file was written, but the manifest was not updated, so it is not on "
			                     "the site yet. ";
			for(const auto& error: result.errors)
			{
				joined += error + " ";
			}
			return joined;
		}

		return {};
	}

	std::vector<std::string> find_orphan_files(media_db& db, const std::filesystem::path& media_dir)
	{
		std::set<std::string> named;
		for(const auto& path: db.load_asset_paths())
		{
			named.insert(path);
		}

		std::vector<std::string> orphans;
		std::error_code          ec;
		const auto               img = media_dir / "img";
		if(!std::filesystem::exists(img, ec) || ec)
		{
			return orphans;
		}

		for(const auto& entry: std::filesystem::recursive_directory_iterator{img, ec})
		{
			if(!entry.is_regular_file())
			{
				continue;
			}
			// Relative to the media directory, which is the form asset_entry
			// stores and therefore the form a coach can match against.
			const auto relative = std::filesystem::relative(entry.path(), media_dir, ec).generic_string();
			if(ec || named.count(relative) != 0)
			{
				continue;
			}
			orphans.push_back(relative);
		}

		std::sort(orphans.begin(), orphans.end());
		return orphans;
	}
```

Add `media_db::load_asset_paths()` to `src/media/media_db.{hpp,cpp}`, following `load_album_names()`'s shape, with a test in `tests/test_media_db.cpp` asserting it returns every asset's path.

- [ ] **Step 5: Add the upload form to the media screen**

In `media_editor_screen::build()`, above the asset list:

```cpp
			add_heading(m_host, "h2", "Add an image");

			add_paragraph(m_host,
			              "JPEG or PNG, up to 8 MB. The file is renamed after the key you give it, and every "
			              "camera detail it carries — location, date, camera serial number — is removed before it "
			              "is stored. Review every photograph of a student before uploading it.");
```

Then an `add_form_field` for the key (`upload-key`), one for the alt text (`upload-alt`, required), a `Wt::WFileUpload` with id `upload-file`, and a submit button `upload-submit` whose handler reads the spooled file and calls `accept_upload`.

`WFileUpload` needs JavaScript to upload without a full page submit, so this control is the one exception to the no-JS rule. Say so on the screen, in a paragraph with id `upload-nojs`:

> "Adding an image needs JavaScript. Everything else on this screen works without it. Without JavaScript, add the image to `media/img/` on the server and add its entry to `media/manifest.json` by hand — the site will pick it up, and this screen will show it."

Read the spooled file with `std::ifstream{upload->spoolFileName(), std::ios::binary}` inside `uploaded()`, and check `upload->empty()` first.

- [ ] **Step 6: Report orphans on the dashboard**

In `src/admin/dashboard_view.cpp`, inside the existing gather block:

```cpp
					orphans = find_orphan_files(m_media, m_media_dir);
```

with `std::vector<std::string> orphans;` declared beside `unresolved`, a `count-orphans` row, and — when non-empty — a paragraph with id `dashboard-orphans` naming them:

> "These image files are in the media store but no content refers to them: … They are not served and they are harmless, but if one of them is a photograph of a student it is still on the server."

`dashboard_screen` needs `ctx.media_dir` stored as a member alongside `m_media`.

- [ ] **Step 7: Run the tests to verify they pass**

```bash
cmake --build build -j && ctest --test-dir build --output-on-failure
```

Expected: PASS, the whole suite.

- [ ] **Step 8: Verify the tests are not vacuous**

Four mutations, each restored with `touch` before the next:

1. In `accept_upload`, skip `strip_metadata` and write `file_bytes` directly. Expected: the accepted-upload case FAILS on `GPSLatitude`.
2. Delete the empty-alt guard. Expected: the alt case FAILS.
3. The write ordering. Reordering the two writes does not fail any case above, because every accepted upload in them succeeds at both — so pin the ordering with a case that makes the *file* write fail while the manifest write would have succeeded. Add it before mutating:

```cpp
TEST_CASE("a failed file write leaves no manifest entry behind", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-write-fails"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	// img/ is where the file must go, so a regular FILE at that path makes
	// create_directories and the write fail while everything else is fine.
	std::filesystem::remove_all(fixture.media_root / "img");
	{
		std::ofstream blocker{fixture.media_root / "img"};
		blocker << "not a directory";
	}

	auto       ctx      = fixture.context();
	const auto refused  = admin::accept_upload(ctx, "logo.new", "Described", valid_png());
	CHECK_FALSE(refused.empty());
	// The file is written BEFORE the manifest entry precisely so this holds: an
	// entry naming a file that does not exist fails validation for the whole
	// document, and one invalid entry disables reconciliation for every
	// category — a broken manifest is a silently disabled takedown.
	CHECK(fixture.manifest.load().document.assets.empty());
}
```

Then move the manifest save above the file write. Expected: this new case FAILS — an entry lands naming a file that was never written.

4. `filename_for` taking a client-supplied filename is **unrepresentable**: `accept_upload` has no such parameter, which is the design rather than an omission. Record that this mutation cannot be performed, rather than reporting it as survived.

```bash
git checkout -- src/admin/media_editor.cpp && touch src/admin/media_editor.cpp && cmake --build build -j
```

- [ ] **Step 9: Commit**

```bash
git add src/admin/media_editor.hpp src/admin/media_editor.cpp src/admin/dashboard_view.cpp \
        src/media/media_db.hpp src/media/media_db.cpp \
        tests/test_media_editor.cpp tests/test_media_db.cpp tests/png_fixtures.hpp tests/CMakeLists.txt
git commit -m "feat(admin): upload images, stripped of everything the camera wrote"
```

---

## Task 14: Security headers on every media response

**Files:**
- Modify: `src/media/media_resource.cpp`, `Caddyfile`
- Test: `tests/test_media_resource.cpp`

**Interfaces:** none new.

**Why this is two places.** In production Caddy serves `/asset/img/*` straight from disk and the request never reaches the application, so a header set only in `media_resource` would cover development and vanish at cutover. A `Caddyfile` that ships without these headers turns an uploaded SVG into a stored XSS vector on the live domain.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_media_resource.cpp`, following the existing cases' way of driving `handleRequest`:

```cpp
TEST_CASE("every media response carries a CSP and nosniff", "[media_resource]")
{
	const temp_media_store store{"resource-headers"};
	store.write("img/logo.svg", R"(<svg xmlns="http://www.w3.org/2000/svg"><script>alert(1)</script></svg>)");

	media_resource resource{store.root};
	const auto     response = fetch(resource, "/img/logo.svg");

	// SVG remains servable — the store holds logos — and is made inert rather
	// than sanitised or rejected. asset_image renders SVG through <img src>,
	// which does not execute script in any current browser; the real vector is
	// a direct navigation to /asset/img/<key>.svg as a top-level document.
	CHECK(response.header("Content-Security-Policy") ==
	      "default-src 'none'; style-src 'unsafe-inline'; sandbox");
	// Without this, a browser may sniff a declared image/png that is really
	// markup and render it as HTML.
	CHECK(response.header("X-Content-Type-Options") == "nosniff");

	// On EVERY response, not only SVG ones. A header applied by content type is
	// a header that stops applying the moment someone adds a type to mime_for.
	store.write("img/logo.png", "not really a png");
	const auto png = fetch(resource, "/img/logo.png");
	CHECK(png.header("Content-Security-Policy") ==
	      "default-src 'none'; style-src 'unsafe-inline'; sandbox");
	CHECK(png.header("X-Content-Type-Options") == "nosniff");
}
```

If `tests/test_media_resource.cpp` has no `fetch`/`header` helper, add one: construct a `Wt::Http::Response` through Wt's test scaffolding used by the existing cases in that file, and read headers off it. If Wt's `Http::Response` exposes no header reader in this version, drive it through a `Wt::Test::WTestEnvironment`-backed request instead, and if that is also not reachable, assert at the e2e layer only (Task 18 does that already) and record in the commit message that the C++ half could not be pinned.

- [ ] **Step 2: Run it to verify it fails**

```bash
cmake --build build -j && ./build/tests/test_media_resource
```

Expected: FAIL — no such headers.

- [ ] **Step 3: Set them in the resource**

In `src/media/media_resource.cpp`'s `handleRequest`, beside the existing `Cache-Control`:

```cpp
	response.setMimeType(media_resource::mime_for(*resolved));
	response.addHeader("Cache-Control", "public, max-age=3600");

	// On every response, not only SVG ones — a header applied by content type
	// stops applying the moment someone adds a type to mime_for().
	//
	// SVG is servable and is made inert here rather than sanitised or
	// rejected: asset_image renders SVG through <img src>, which does not
	// execute script in any current browser, so the real vector is a direct
	// navigation to /asset/img/<key>.svg as a top-level document. 'sandbox'
	// with no allow-list gives that document a unique origin and no script.
	//
	// THIS IS HALF THE FIX. In production Caddy serves /asset/img/* straight
	// from disk and the request never reaches this code, so the same headers
	// are set in the Caddyfile. A Caddyfile that ships without them turns an
	// uploaded SVG into a stored XSS vector on the live domain —
	// docs/known-issues.md records it as a cutover blocker.
	response.addHeader("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; sandbox");
	response.addHeader("X-Content-Type-Options", "nosniff");
```

- [ ] **Step 4: Set them in the Caddyfile**

In the `handle_path /asset/img/*` block:

```
	handle_path /asset/img/* {
		root * /srv/northtown/media/img
		file_server
		header Cache-Control "public, max-age=3600"
		header X-Content-Type-Options nosniff
		# Identical to the headers src/media/media_resource.cpp sets. Caddy
		# serves this path from disk, so the app's copy never runs in
		# production — this line is the one that actually protects the live
		# domain. The site's media store accepts SVG, and an SVG opened as a
		# top-level document executes script unless it is sandboxed.
		# CUTOVER BLOCKER: do not deploy without this.
		header Content-Security-Policy "default-src 'none'; style-src 'unsafe-inline'; sandbox"
	}
```

Also update the file's header comment: the paragraph beginning "If a future change makes this a proxy instead" says the app's resource "serves .svg as image/svg+xml with no nosniff header and no CSP of its own". That is no longer true — rewrite it to say both layers now set both headers, and that they must stay in step.

- [ ] **Step 5: Run the test to verify it passes**

```bash
cmake --build build -j && ./build/tests/test_media_resource
```

Expected: PASS.

- [ ] **Step 6: Verify the test is not vacuous**

Delete the `Content-Security-Policy` line from `media_resource.cpp`. Expected: FAIL. Restore with `touch`.

- [ ] **Step 7: Commit**

```bash
git add src/media/media_resource.cpp Caddyfile tests/test_media_resource.cpp
git commit -m "fix(media): make an uploaded SVG inert in both the app and Caddy"
```

---

## Task 15: Styles for the three new screens

**Files:**
- Modify: `resources/scss/` — the admin partial Part A added, or a new `_admin-media.scss` beside it
- Test: `tests/js/test_contrast.mjs` (the existing gate, unmodified)

- [ ] **Step 1: Find where Part A's admin styles live**

```bash
grep -rn "admin-table\|admin-nav\|admin-title" resources/scss/
```

- [ ] **Step 2: Add the new rules**

Style, at minimum: `.inbox-body` (the `<pre>` — `white-space: pre-wrap` so a long line wraps rather than scrolling the page), `.admin-actions`, `.button-danger`, and the people screen's warning paragraph. Every colour goes through `emit-contrast-pairs`; no raw hex outside `_variables.scss`.

`.button-danger` is a new colour pair. Add it to the emitted set, or gate 2 cannot see it — and a destructive control is exactly the one whose contrast matters.

- [ ] **Step 3: Run both contrast gates**

```bash
cmake --build build -j && ctest --test-dir build --output-on-failure -R contrast_css
```

Expected: PASS.

- [ ] **Step 4: Verify the gate sees the new pair**

Set `.button-danger`'s foreground to a colour with almost no contrast against its background in `_variables.scss`, rebuild, and confirm `contrast_css` reports it. If it does not, the pair is not going through `emit-contrast-pairs` and the style is invisible to both gates — fix that before continuing.

Restore, `touch` the SCSS, rebuild.

- [ ] **Step 5: Commit**

```bash
git add resources/scss/
git commit -m "style(admin): add the inbox, media and people screens' styles"
```

---

## Task 16: The two retroactive test pins

**Files:**
- Modify: `tests/test_members_section.cpp`, `tests/test_user_admin_widget.cpp` (create the latter if absent)
- Modify: `tests/CMakeLists.txt` if a target is added

**Why now.** `docs/known-issues.md` records two axe-found fixes pinned **only** by a full Playwright run: the `members_gate` heading-order fix and the per-row `aria-label` on the admin role `<select>`. Both are markup-shape facts a `WTestEnvironment` test can check directly. The CMS adds many more facts of exactly that kind, so the cheap C++-level pattern for pinning them needs to exist.

- [ ] **Step 1: Write the failing tests**

In `tests/test_members_section.cpp`:

```cpp
TEST_CASE("the members gate's heading is an h2, not an h3", "[members_section]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	// A real regression axe caught during sub-project 2 review, and until now
	// the only thing standing between a revert and shipping it again was a full
	// Playwright run. The page's <h1> is the site shell's; a section heading
	// jumping to h3 skips a level, and a screen reader's heading list is the
	// document outline.
	editor_fixture fixture{"members-heading"};
	auto           ctx    = fixture.context();
	auto           widget = make_members_section(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("<h2") != std::string::npos);
	CHECK(html.find("<h3") == std::string::npos);
}
```

Adjust the construction call to whatever `members_section.hpp` actually exposes.

In `tests/test_user_admin_widget.cpp`:

```cpp
TEST_CASE("every role picker names the person it changes", "[user_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"role-labels"};
	// create_user(username, display_name, role, actor_id) returns
	// std::expected<created_account, create_error>. actor_id 0 is "the system",
	// which bypasses the actor-authority check — the same path --create-admin
	// uses, and the only one available with no accounts yet in existence.
	REQUIRE(fixture.users.create_user("first.member", "First Member", auth::role::student, 0).has_value());
	REQUIRE(fixture.users.create_user("second.member", "Second Member", auth::role::mentor, 0).has_value());

	auto ctx    = fixture.context();
	auto widget = make_user_admin_widget(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	// Another axe-found fix pinned only by Playwright until now. A table of
	// fifteen <select>s all announced as "Role" is fifteen controls a screen
	// reader user cannot tell apart.
	CHECK(html.find("aria-label=\"Role for first.member\"") != std::string::npos);
	CHECK(html.find("aria-label=\"Role for second.member\"") != std::string::npos);
}
```

Match the exact `aria-label` text `user_admin_widget.cpp` emits — read it rather than guessing, and if the shipped text differs, assert on what ships.

- [ ] **Step 2: Run to verify they fail against broken code**

These pin behaviour that already works, so they pass immediately. That is exactly the situation `CLAUDE.md` warns about, so verify by breaking the code first:

1. Change `members_section.cpp`'s gate heading tag from `h2` to `h3`. Expected: FAIL. Restore with `touch`.
2. Delete the `setAttributeValue("aria-label", ...)` on the role `<select>`. Expected: FAIL. Restore with `touch`.

Do not proceed until both have been seen to fail.

- [ ] **Step 3: Run the suite**

```bash
cmake --build build -j && ctest --test-dir build --output-on-failure
```

Expected: PASS.

- [ ] **Step 4: Commit**

```bash
git add tests/test_members_section.cpp tests/test_user_admin_widget.cpp tests/CMakeLists.txt
git commit -m "test: pin the two axe fixes that only a Playwright run protected"
```

---

## Task 17: Tier-2 fixtures for the e2e suite

**Files:**
- Modify: `e2e/global-setup.ts`, `e2e/routes.ts`

**Why.** `docs/known-issues.md` calls this the significant hole in gate 3: staff cards, alumni cards, the event list with its `<time datetime>` and h3/h4 season nesting, and gallery `<figure>`/`<figcaption>` have **never** been through axe, and `/schedule` and `/alumni` have **zero** coverage. The fix it prescribes is fixture people and events plus a published test-content copy — the pattern already used for `/contact` — and it says to do it *before publishing `/alumni`*, which after this sub-project is a button a coach can press.

**The gate test needs somewhere to live.** Today `routes.spec.ts`'s "not reachable while unpublished" loop runs over `/schedule` and `/alumni`. Publishing both would leave that loop empty and silently passing. So `global-setup.ts` adds a dedicated unpublished page, `/e2e-draft-gate`, and `routes.ts` lists it. The gate then tests the gate rather than testing two pages that were always going to be published.

- [ ] **Step 1: Provision fixture people in the manifest**

In `global-setup.ts`, extend the manifest written into the scratch media directory:

```ts
  // Fixture staff and alumni, so the tier-2 renderers are scanned POPULATED
  // rather than in their empty state. docs/known-issues.md calls this the
  // significant hole in the axe coverage: staff cards, alumni cards and the
  // gallery figure/figcaption have never been through axe, because real tier-2
  // data cannot exist in CI — which is the entire point of the tier split.
  //
  // These are not real people. They are invented for this suite, exactly as the
  // coach and member accounts in the auth specs are, so nothing here is tier-2
  // data in the sense the privacy guarantee means.
  const staff = [
    { name: 'Fixture Coach', role: 'Head coach', email: 'coach@example.invalid', ordinal: 1, published: true },
    { name: 'Fixture Mentor', role: 'Mentor', email: 'mentor@example.invalid', ordinal: 2, published: true },
  ];
  const alumni = [
    { name: 'Fixture Graduate', grad_year: 2020, team_role: 'Driver', note: 'Studying engineering.', asset_key: '', published: true },
    { name: 'Second Graduate', grad_year: 2019, team_role: 'Programmer', note: 'Now a mentor.', asset_key: '', published: true },
  ];

  // A gallery album, so figure/figcaption is scanned too.
  const galleryKey = assets.length > 0 ? assets[0].key : '';
  const mediaItems = galleryKey
    ? [
        { album: '2025', asset_key: galleryKey, caption: 'A fixture photograph', year: 2025, ordinal: 1 },
      ]
    : [];

  writeFileSync(
    join(mediaScratch, 'manifest.json'),
    JSON.stringify({ assets, media_items: mediaItems, alumni, staff }, null, 2),
  );
```

`example.invalid` is reserved by RFC 2606 and can never resolve, so a fixture address cannot reach anyone even by accident.

- [ ] **Step 2: Add fixture events and publish the two pages**

After the `/contact` block in the content copy:

```ts
  // Events, so the schedule's <time datetime> and its h3/h4 season nesting are
  // scanned. content/events.json ships empty because the live site had no
  // future events to transcribe.
  const eventsPath = join(contentScratch, 'events.json');
  writeFileSync(
    eventsPath,
    JSON.stringify(
      {
        events: [
          {
            name: 'Fixture Regional',
            location: 'Fixture High School',
            starts_on: '2026-03-14',
            ends_on: '2026-03-16',
            season: '2026',
            note: 'A fixture event, so the schedule renders populated.',
          },
          {
            name: 'Fixture Championship',
            location: 'Fixture Dome',
            starts_on: '2026-04-22',
            ends_on: '2026-04-25',
            season: '2026',
            note: '',
          },
        ],
      },
      null,
      2,
    ),
  );
```

Read `content/events.json` and `src/content/seed_loader.cpp` first and match the field names exactly — a mismatch here seeds nothing and the pages render their empty state again, which is the failure this task exists to end.

Then replace the block that throws when `/schedule` or `/alumni` is published:

```ts
  // Published in the TEST copy only, so axe finally sees the renderers they are
  // built from. docs/known-issues.md prescribes exactly this — "add the two
  // pages to the sweep via a published test-content copy, the pattern already
  // used for /contact" — and says to do it before publishing /alumni for real.
  // The committed fixtures are untouched.
  for (const slug of ['schedule', 'alumni']) {
    const page = pages.pages.find((p: { slug: string }) => p.slug === slug);
    if (!page) {
      throw new Error(`e2e: no /${slug} page in content/pages.json — the a11y sweep cannot cover it`);
    }
    page.published = true;
  }

  // A page that stays dark, so routes.spec.ts's unpublished gate still tests
  // something. Without it that loop would be empty and would pass by having
  // nothing to check — which is worse than not having the test.
  pages.pages.push({
    slug: 'e2e-draft-gate',
    title: 'Draft Gate',
    nav_label: 'Draft Gate',
    nav_order: 99,
    published: false,
    sections: [],
  });

  writeFileSync(pagesPath, JSON.stringify(pages, null, 2));
```

Match the page object's shape to what `content/pages.json` actually uses — read one entry and copy its keys.

- [ ] **Step 3: Update the route table**

In `e2e/routes.ts`, replace the two dark entries:

```ts
  // Ship published:false; global-setup publishes them in the test content copy
  // so the tier-2 renderers they are built from are finally scanned by axe.
  // published/inNav here describe what the TEST server renders.
  { path: '/schedule', heading: 'Schedule', published: true, inNav: true },
  { path: '/alumni', heading: 'Alumni', published: true, inNav: true },

  // Exists only in the test content copy, and only so the unpublished gate has
  // something to gate. Do not publish it.
  { path: '/e2e-draft-gate', heading: null, published: false, inNav: false },
```

Set the `heading` strings to the `title` values `content/pages.json` actually carries for those two slugs.

- [ ] **Step 4: Run the suite**

```bash
cd e2e && npx playwright test
```

Expected: PASS — and expect real failures first. These renderers have never been through axe, so this is the step that discovers what is wrong with them. Fix each violation in the widget, not by excluding it from the sweep. Common ones to expect: a heading level skip in the season nesting, a `<figure>` whose `<figcaption>` is not its first or last child, a `mailto:` link whose text is the address rather than the person.

- [ ] **Step 5: Verify the fixtures actually populate**

A suite that provisions fixtures the seed loader ignores passes exactly as it did before and proves nothing.

```bash
cd e2e && npx playwright test --grep "schedule|alumni" --reporter=list
```

Then assert it positively — add to `e2e/specs/routes.spec.ts`:

```ts
test('the tier-2 fixtures actually rendered, so the axe sweep saw something', async ({ page }) => {
  // Without this the suite provisions fixtures, the seed loader ignores them,
  // every renderer emits its empty state, and the axe sweep passes having
  // scanned nothing — which is the exact failure this fixture work exists to
  // end, wearing a green tick.
  await page.goto('/frc');
  await expect(page.getByText('Fixture Coach')).toBeVisible();

  await page.goto('/alumni');
  await expect(page.getByText('Fixture Graduate')).toBeVisible();

  await page.goto('/schedule');
  await expect(page.getByText('Fixture Regional')).toBeVisible();
  await expect(page.locator('time[datetime]').first()).toBeVisible();
});
```

- [ ] **Step 6: Commit**

```bash
git add e2e/global-setup.ts e2e/routes.ts e2e/specs/routes.spec.ts
git commit -m "test(e2e): scan the tier-2 renderers populated for the first time"
```

---

## Task 18: End-to-end coverage of the new surfaces

**Files:**
- Modify: `e2e/specs/admin.spec.ts`, `e2e/specs/assets.spec.ts`, `e2e/specs/a11y.spec.ts`

**Structure to preserve**, per `docs/known-issues.md`: coverage survives failures (assertions spread across independent tests, not chained through one long scenario); setup retries, assertions never do; save confirmations are read back from a server-rendered document, not the on-screen form.

- [ ] **Step 1: Add the admin specs**

In `e2e/specs/admin.spec.ts`, reusing the existing `coachBrowser` and `gotoSettled` helpers, one test each:

1. **The inbox renders a submission and marks it handled.** Submit through `/contact` first (the contact form is published in the test copy), then sign in as coach, open `/admin/inbox`, open the message, press **Mark as handled**, reload `/admin/inbox` and read the status back from the fresh document.
2. **The inbox escapes a hostile submission.** Submit a message whose body is `<script>window.__pwned = true</script>`, open it as a coach, and assert `await page.evaluate(() => (window as any).__pwned)` is undefined and that the body text is visible verbatim.
3. **`/admin/inbox` and `/admin/media` 404 for a signed-out visitor and for a signed-in mentor.** Extend the existing 404 test's path list rather than writing a new test.
4. **Upload → the image renders on a public page.** As a coach, upload a small PNG through `/admin/media`, then add its key to a page section through the page editor, then load the public page and assert the `<img>` resolves (`naturalWidth > 0`).
5. **Takedown without a restart.** As a coach, confirm `Fixture Coach` is on `/frc`, delete that staff entry through `/admin/media/people`, then reload `/frc` and assert the name is gone. The survives-a-restart half is a unit test over `media::scan`; restarting the server mid-suite is not worth the fixture complexity.
6. **The core editing flow with JavaScript disabled.** Follow `e2e/specs/contact.spec.ts`'s existing no-JS pattern. Cover the inbox and the people editor; upload is excluded and the screen says so, which the test asserts by checking `#upload-nojs` is visible.

- [ ] **Step 2: Add the header assertion**

In `e2e/specs/assets.spec.ts`:

```ts
test('media responses carry the CSP and nosniff headers', async ({ request }) => {
  // Asserted on an SVG specifically: it is the type that becomes script when a
  // browser is allowed to treat it as a document. The app-side half is what
  // this can reach; the Caddy half is a cutover blocker recorded in
  // docs/known-issues.md and cannot be tested from here.
  const response = await request.get('/asset/img/fixture.svg');
  expect(response.status()).toBe(200);
  expect(response.headers()['content-security-policy']).toBe(
    "default-src 'none'; style-src 'unsafe-inline'; sandbox",
  );
  expect(response.headers()['x-content-type-options']).toBe('nosniff');
});
```

`global-setup.ts` must write `img/fixture.svg` into the scratch media directory and add an asset entry for it — a one-line SVG with real alt text. Add that to Task 17's manifest block if it is not there.

- [ ] **Step 3: Add the new admin routes to the axe sweep**

`e2e/specs/admin.spec.ts` already sweeps the six implemented admin routes signed in as a coach. Add `/admin/inbox`, `/admin/media` and `/admin/media/people` to that list, and make sure each is **populated** when scanned — a submission in the inbox, an asset and a media item on the media screen, a staff member and an alumnus on the people screen. An admin screen scanned in its empty state proves nothing, which is the whole finding Task 17 exists to fix.

- [ ] **Step 4: Run the suite**

```bash
cd e2e && npx playwright test
```

Expected: PASS. Run it three times: `docs/known-issues.md` records that the Wt progressive-bootstrap race is a long tail and that four rounds of this work fixed four distinct sites. A test that passes once is not yet evidence.

Note that `e2e/specs/contact.spec.ts:67` fails under CPU load and is pre-existing — do not chase it, and do not treat a single failure there as this branch's.

- [ ] **Step 5: Commit**

```bash
git add e2e/specs/
git commit -m "test(e2e): cover the inbox, upload, takedown and the media CSP"
```

---

## Task 19: Documentation

**Files:**
- Modify: `README.md`, `docs/known-issues.md`, `CLAUDE.md`

- [ ] **Step 1: `README.md`**

- `/admin/inbox` and `/admin/media` in the list of what the admin surface does.
- How to upload an image: the key, the required alt text, the 8 MB cap, JPEG and PNG only, and that every camera detail is stripped.
- That hand-editing `media/manifest.json` still works, that the CMS detects a hand edit and refuses to clobber it, and that **hand-applied formatting is lost** the next time the CMS saves.
- `media/backups/` — what it holds, that it is inside the gitignored store, and that deleting a person purges all of it.
- Remove or correct anything that says contact submissions are readable only through the database.

- [ ] **Step 2: `docs/known-issues.md` — retire what is fixed**

Retire, and say in the retiring text what closed each one:
- The tier-2 axe-coverage hole (Task 17) — including the two axe-only-pinned fixes (Task 16).
- "Contact submissions have no admin view" in the deferred-debt list (Tasks 1–2).

Do **not** retire what is still open. In particular the `/schedule` and `/alumni` entries now describe pages that are published *in the test copy only*.

- [ ] **Step 3: `docs/known-issues.md` — add what this sub-project introduced**

- **The Caddyfile CSP is a cutover blocker.** Both layers must carry `Content-Security-Policy` and `X-Content-Type-Options` on `/asset/img/*`. Caddy serves that path from disk in production, so the app's copy never runs there. Shipping without it turns an uploaded SVG into a stored XSS vector on the live domain. The e2e suite pins the app-side half only.
- **The backup-purge tradeoff.** Deleting a person purges every manifest backup, including backups of unrelated recent edits, and the rollback they offered is gone. Deliberate: a selective scrub is one missed field away from an incomplete takedown with nothing to make the failure visible.
- **Manifest writes are last-write-wins against hand edits, but detected.** The CMS compares the whole file before writing and refuses if it changed. It does not merge; whoever loses reloads and reapplies.
- **SVG is servable but not uploadable.** Stripping metadata from SVG means parsing untrusted XML, and an XML sanitiser against a script vector is a well-known way to be almost right. Existing SVGs in the store are made inert by the CSP instead.
- **The atomicity of the manifest write is untested.** Proving it needs a crash between write and rename. Mutating the atomic write to a plain stream leaves every test green — recorded so nobody reads the test names as covering it.
- **The upload size cap is enforced twice and neither is a stream cap.** `WFileUpload` spools the whole request body before application code sees it, so `<max-request-size>` (10 MB, in `wt_config.template.xml`) is what stops a huge body and `media::max_upload_bytes` (8 MB) is a check on the spooled file. The spec's "applied to the stream, before the file is written" is not achievable through `WFileUpload`.
- **Upload needs JavaScript**, alone among the admin flows. The screen says so and gives the manual alternative.
- **`upsert_media_item` still keys on `asset_key` alone**, so one photo belongs to one album — unchanged by this sub-project, and the media editor inherits it.
- **`ctest -R <test-target-name>` silently runs nothing.** Add this under "Testing traps", beside the mtime trap it rhymes with. `catch_discover_tests` registers each CTest test under its Catch2 *test-case name*, so `ctest -R test_contact_db` — or `-R contact_db` — matches zero tests, prints `Total Tests: 0`, and exits 0. A verification step written that way reports success having run nothing, which is the same false-green the mtime trap produces by a different route. Run the binary directly (`./build/tests/test_contact_db`, optionally with a Catch2 tag) or run the whole suite. State the trap as "`-R` with a *binary's* name matches nothing", not "`-R` never works": five tests are registered with an explicit `add_test(NAME ...)` and do filter correctly — `contrast_css` and the four `export_guard`/`export_content` tests. Name them, so the next reader can tell which is which.
- Whatever else this sub-project defers, discovered during execution. Add it rather than leaving it for the next person to rediscover.

- [ ] **Step 4: `CLAUDE.md`**

- The "Sub-project 3 (admin CMS) is in progress" paragraph: Part B is now merged, so the whole sub-project is. Sub-project 4 is next and gets its own spec and plan.
- The `media/` hazard paragraph: images are now uploadable through `/admin/media`, and `media/backups/` exists and holds copies of the manifest.
- The reserved-slug note is already correct after Part A — verify rather than assume, and confirm `paths::claimed_prefixes` still lists what the code mounts.

- [ ] **Step 5: Check the documentation against the code**

Every claim in this task is checkable. Do it rather than trusting the plan:

```bash
grep -rn "NEEDS-INPUT" content/ | wc -l          # the marker count README quotes
grep -n "max-request-size" wt_config.template.xml
grep -n "max_upload_bytes" src/media/upload_guard.hpp
grep -rn "Content-Security-Policy" Caddyfile src/media/media_resource.cpp
```

Sub-project 3 Part A shipped a commit titled "correct two false claims" in its own documentation. Read what you wrote as though you did not write it.

- [ ] **Step 6: Commit**

```bash
git add README.md docs/known-issues.md CLAUDE.md
git commit -m "docs: record what tier-2 editing changed, and what it now owes"
```

---

## Self-Review

Run against the spec after the plan was written, before execution starts.

**Spec coverage — milestones 4–7.**

| Spec requirement | Task |
|---|---|
| Contact inbox: list, view, mark handled, delete | 1, 2 |
| Hard delete of a submission | 1 |
| One helper setting format before text, pinned with a `<script>` fixture | 2 |
| Submissions never rendered as Markdown | 2 (constraint + implementation) |
| Unhandled count on the dashboard | 2 |
| `manifest_writer` refuses a document that would fail validation | 3, 5 |
| Validation runs against the candidate in memory, shared with `scan` | 3 |
| Re-read and compare; refuse a save when the file changed underneath | 5 |
| Backup to `media/backups/manifest-<timestamp>.json` | 5 |
| Atomic write: temp file, fsync, rename | 5 |
| Re-scan immediately after a write | 5 |
| Pretty-printed, stable key ordering | 4 |
| Writes serialised by a mutex | 5 |
| Takedown purges the whole backup directory | 6, 9 |
| Tier-2 editors: assets, media items, staff, alumni | 8, 9 |
| Tier-2 gets no revision history | 9 (pinned by a test) |
| `"published": false` remains available | 9 |
| Upload: type by magic bytes | 10 |
| Upload: size cap | 10, 13 |
| Upload: filename generated from the asset key | 10 |
| Upload: alt text required, non-empty | 13 |
| File written before the manifest entry | 13 |
| Orphaned file surfaced on the dashboard | 13 |
| Metadata stripping, JPEG | 11 |
| Metadata stripping, PNG | 12 |
| Fuzz-style tests over truncated, malformed and adversarial input | 11, 12 |
| CSP and `nosniff` on every media response | 14 |
| The same headers in the `Caddyfile`, as a cutover blocker | 14, 19 |
| `/admin/media` and `/admin/inbox` join the route table and the sub-nav | 2, 8 |
| Unauthorized `/admin/*` still 404s | 18 (assertion), constraint |
| Tier-2 axe fixtures: two staff, two alumni, two events | 17 |
| `/schedule` and `/alumni` in the sweep via a published test copy | 17 |
| The two retroactive `WTestEnvironment` pins | 16 |
| axe across all admin routes, populated | 18 |
| e2e: upload → renders publicly; takedown without restart; no-JS; CSP header | 18 |
| README, known-issues, CLAUDE.md | 19 |

**Deferred deliberately, and named in `docs/known-issues.md` by Task 19 rather than dropped:** outbound email (the spec puts it outside this sub-project); a consent affirmation on upload (the spec's first open question — the answer depends on how the team actually handles consent, which is not knowable from here); retiring `/upcoming-events` (the spec's second open question, to be decided when the redirect table is next touched); revision pruning (the third); thumbnails and re-encoding (rejected with the image-library dependency).

**Two things execution must watch.**

1. **Task 3 is a refactor with no new behaviour, and its gate is a test file it must not edit.** `tests/test_media_scanner.cpp` passing unmodified is the whole proof. If a case there fails on the *order* of `errors` — parse errors now precede validation errors, where before they interleaved by category — that is a real observable change and belongs in the commit message, not in an edited assertion.

2. **Task 7 appends to `render_context` and must not insert.** `editor_fixture::context()` builds the struct by aggregate initialisation in declaration order, and three of the existing members are `contact::rate_limiter&`. Inserting a member in the middle rebinds later references to the wrong object *and still compiles*. Append, and add the member to the fixture; never reorder the struct to make a call site fit.

**A third, smaller one.** Tasks 11 and 12 each end with a sanitiser run, and that build directory is scratch. `.gitignore` carries `build/`, which does **not** match `build-asan/` — Task 11 adds the line, and it has to happen before that task's first commit or the directory lands in the repository.

**Verified against the tree while writing this plan**, so the executor does not have to re-derive them: `.gitignore` anchors the media store as `/media/` (deliberately, so it does not also match `src/media/`), so `media/backups/` is covered; `auth::user_db::create_user` is `(username, display_name, role, actor_id)` returning `std::expected<created_account, create_error>`; `admin::revision_db::recent(int)` is the dashboard's reader and Task 9's no-history assertion; `media_db` already exposes `load_staff(bool)` and `load_alumni(bool)`, which Task 9 asserts against. What was **not** verified and each task says so at the point of use: the exact field names in `content/events.json`, the constructor signatures of `members_section` and `user_admin_widget`, the `aria-label` text the role picker emits, and whether `tests/test_media_resource.cpp` can read response headers at all.
