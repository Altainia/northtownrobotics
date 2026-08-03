# Admin CMS, Part A — Shell and Tier-1 Editing — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Give a coach or admin a working `/admin` surface that edits every tier-1 entity — pages, sections, robots, sponsors and events — with revision history, revert, and an export back to `content/*.json`.

**Architecture:** A new `src/admin/` module owns the admin surface. One new capability, `auth::capability::administer_site`, gates it. `/admin/*` is a code-owned route dispatched in `northtown_app::handle_path` alongside `/claim/` and `/robots/`. Tier-1 writes go through new `content_db` methods and are snapshotted into a `content_revision` table on a new `db::migrator` domain `"revision"`. A declared section-type registry replaces the string-comparison chain in `section_renderers.cpp` and tells the editor which fields each type uses.

**Tech Stack:** C++23, Wt 4.13.1, Wt::Dbo + SQLite, `Wt::Json` (already used by `seed_loader.cpp`), libcmark via `content::markdown_to_html`, Catch2 v3 + `Wt::Test::WTestEnvironment`, Playwright + axe-core, Dart Sass.

**Spec:** `docs/superpowers/specs/2026-08-03-admin-cms-design.md` (milestones 1–3)

**Part B**, planned separately, covers the contact inbox, `manifest_writer`, tier-2 editors, upload, CSP, and the tier-2 axe fixtures. Nothing in this plan writes to `media/`.

## Global Constraints

Every task's requirements implicitly include this section.

- **C++23.** `std::expected` and `std::optional` are available and used below.
- **Formatting matches the existing codebase:** tabs for indentation, Allman braces, `snake_case` for types and functions, `m_` prefix on members, comments that explain *why* rather than *what*.
- **Only `src/content/content_db.cpp` touches the tier-1 tables**, and only `src/admin/revision_db.cpp` touches `content_revision`. Widgets call those classes; they never open a `Dbo::Transaction` themselves.
- **One capability: `auth::capability::administer_site`**, held by `coach` and `admin` only. Never branch on `role` outside `role.hpp`.
- **Unauthorized `/admin/*` renders the 404 page**, never a "forbidden" page. Existence is not disclosed.
- **Every mutation is a POST.** Nothing destructive is reachable by GET. CSRF protection rests on the session cookie's existing `SameSite=Strict`.
- **Never nest a `<form>` element.** Wt's progressive-bootstrap fallback already wraps the page body in one. Use a `<div>` with a form style class, exactly as `contact_form_section.cpp` documents at lines 83–95.
- **`WText` sanitises inside `setText()` against whatever format is current at that instant.** Always `setTextFormat(Wt::TextFormat::Plain)` *before* `setText()`, or construct with the format argument. This branch's predecessor shipped the wrong order four times; `form_field.hpp` documents it at lines 30–35.
- **Accessibility is not optional.** Every control gets a real `<label>` bound with `setBuddy()` via `add_form_field()`, errors live in an `aria-describedby` target and are never signalled by colour alone, focus moves to the error summary on failure, and confirmations go through an `aria-live` region. Exactly one `<h1>` per rendered page. Heading levels never skip.
- **The core admin flow works with JavaScript disabled.** Create, edit, save, delete, reorder and publish are plain form posts. Reorder is an ordinal field. Enhancements may layer on top but nothing may *require* JS.
- **No raw hex colours outside `resources/scss/_variables.scss`.** Gates 1 and 2 cannot see a colour written directly into a component rule; only axe would catch it, and only if that state is rendered.
- **Per `CLAUDE.md`, every test in this plan is verified by deleting or breaking the code it covers and confirming the test fails.** Earlier rounds of this project shipped tests that passed against broken code. Each task has an explicit step for this; it is not optional and not a formality.
- **Run `ctest --test-dir build --output-on-failure` before every commit.**

---

## File Structure

**Created — `src/admin/`**

| File | Responsibility |
|---|---|
| `admin_shell.{hpp,cpp}` | The `/admin` frame: sub-nav, capability gate, `<h1>`, active-item marking |
| `admin_routes.hpp` | The `/admin` path table — one declared list of screens, consumed by routing and sub-nav |
| `revision_db.{hpp,cpp}` | The only file touching `content_revision` |
| `entity_snapshot.{hpp,cpp}` | Tier-1 entity ⇄ JSON, shared by revisions and export. No I/O |
| `dashboard_view.{hpp,cpp}` | `/admin` landing: counts, warnings, export button |
| `page_editor.{hpp,cpp}` | `/admin/pages` list and `/admin/pages/<slug>` editor, sections inline |
| `robot_editor.{hpp,cpp}` | `/admin/robots` list and editor |
| `sponsor_editor.{hpp,cpp}` | `/admin/sponsors` list and editor |
| `event_editor.{hpp,cpp}` | `/admin/events` list and editor |
| `history_view.{hpp,cpp}` | `/admin/history` revision list and revert |
| `content_export.{hpp,cpp}` | Database → `content/*.json` |

`entity_snapshot` is not in the spec's file table. It is a split out of `revision_db` so the JSON shape is testable without a database, and because `content_export` needs the same serialisation — writing it twice is how the two would drift.

**Created — `src/content/`**

| File | Responsibility |
|---|---|
| `section_types.hpp` | The declared section-type registry and the sponsor tier list |

**Created — tests**

| File | Covers |
|---|---|
| `tests/test_section_types.cpp` | Registry completeness, field meanings, tier list |
| `tests/test_entity_snapshot.cpp` | Snapshot round-trips, unknown-field tolerance |
| `tests/test_revision_db.cpp` | Snapshot, list, revert, revert-of-revert |
| `tests/test_content_writes.cpp` | `content_db` update/delete/reorder |
| `tests/test_content_export.cpp` | Export → seed → export idempotence |
| `tests/test_admin_shell.cpp` | Capability gate, sub-nav, heading structure |
| `tests/test_page_editor.cpp` | Field rendering per section type, publish toggle, reorder |
| `tests/test_entity_editors.cpp` | Robot, sponsor and event editors, including the tier picker |
| `e2e/specs/admin.spec.ts` | Sign in → edit → publish → verify; 404s; no-JS |

**Modified**

| File | Change |
|---|---|
| `src/auth/capability.hpp` | Add `administer_site` bit |
| `src/auth/role.hpp` | `capabilities_for()` grants it to `coach` and `admin` |
| `src/auth/user_db.{hpp,cpp}` | Nested calls refuse via `admin_error::nested_transaction`; `transaction_scope` |
| `src/widgets/user_admin_widget.cpp` | Handle the new `admin_error` enumerator |
| `src/paths.hpp` | Declared table of application-claimed prefixes; `/admin/` prefix |
| `src/content/seed_loader.cpp` | Derive `is_reserved_slug` from that table |
| `src/content/content_db.{hpp,cpp}` | Write methods for all five tier-1 entities |
| `src/widgets/section_renderers.cpp` | Dispatch from the registry instead of a string chain |
| `src/widgets/section_renderers.hpp` | Drop the drift-prone known-types comment |
| `src/widgets/sponsors_section.cpp` | Read tiers from `section_types.hpp` |
| `src/northtown_app.{hpp,cpp}` | `try_admin_path`; administrator preview of unpublished pages |
| `src/main.cpp` | `--export-content <dir>` |
| `resources/scss/` | `_admin.scss`, imported by `northtown.scss` |
| `tests/CMakeLists.txt` | Eight new test executables |
| `e2e/global-setup.ts` | Create the coach and mentor fixtures this plan's specs sign in as |
| `README.md`, `docs/known-issues.md`, `CLAUDE.md` | See Task 17 |

---

## Task 1: The `administer_site` capability

**Files:**
- Modify: `src/auth/capability.hpp`
- Modify: `src/auth/role.hpp:87-100`
- Test: `tests/test_auth_role.cpp`

**Interfaces:**
- Consumes: nothing.
- Produces: `auth::capability::administer_site`; `auth::capabilities_for(role)` returns it for `role::coach` and `role::admin` only.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_auth_role.cpp`:

```cpp
TEST_CASE("only coach and admin can administer the site")
{
	CHECK(auth::can(auth::capabilities_for(auth::role::coach), auth::capability::administer_site));
	CHECK(auth::can(auth::capabilities_for(auth::role::admin), auth::capability::administer_site));

	// Mentors still hold nothing. Sub-project 2 kept manage_users away from
	// them on the grounds that being a mentor is not itself grounds for
	// administering forty students' accounts; the same argument applies to
	// changing what the public sees.
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::mentor), auth::capability::administer_site));
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::student), auth::capability::administer_site));
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::parent), auth::capability::administer_site));
}

TEST_CASE("the two capability bits are distinct")
{
	// A single-bit typo — two enumerators sharing a value — would make every
	// can() check pass for both, and no behavioural test would notice.
	CHECK(auth::to_set(auth::capability::manage_users) != auth::to_set(auth::capability::administer_site));
}
```

The existing `TEST_CASE("student, parent and mentor hold no capabilities at all")` already asserts `capabilities_for(r) == 0` for those three, so it keeps covering the new bit without modification.

- [ ] **Step 2: Run the test and watch it fail**

```bash
cmake --build build -j && ./build/tests/test_auth_role
```

Expected: compile error — `administer_site` is not a member of `auth::capability`.

- [ ] **Step 3: Add the bit**

In `src/auth/capability.hpp`, extend the enum:

```cpp
	enum class capability : std::uint32_t
	{
		manage_users    = 1U << 0,
		// Editing the site's content: pages, sections, robots, sponsors,
		// events, the media manifest, and the contact inbox.
		//
		// One capability rather than the four an earlier draft split it
		// into (edit/publish/media/inbox). Exactly two roles hold it and
		// they hold all of it identically, so a split would document a
		// distinction no test could exercise. Splitting later is one edit
		// to capabilities_for().
		administer_site = 1U << 1,
	};
```

- [ ] **Step 4: Grant it**

In `src/auth/role.hpp`, replace the body of `capabilities_for`:

```cpp
	// The single mapping from what someone is to what the code lets them do.
	//
	// coach and admin now hold identical sets. They stay distinct because
	// they describe different jobs — a coach administers people, an admin
	// administers the site — and because sub-project 4 is the likely place
	// they diverge. Until then the distinction is descriptive, not enforced,
	// and no test asserts otherwise.
	constexpr capability_set capabilities_for(role r)
	{
		switch(r)
		{
		case role::coach:
		case role::admin:
			return to_set(capability::manage_users) | to_set(capability::administer_site);
		case role::student:
		case role::parent:
		case role::mentor:
			return 0;
		}
		return 0;
	}
```

- [ ] **Step 5: Run the test and watch it pass**

```bash
cmake --build build -j && ./build/tests/test_auth_role
```

Expected: PASS.

- [ ] **Step 6: Verify the test can fail**

Temporarily change `administer_site` to `1U << 0` (colliding with `manage_users`). Rebuild and run: `the two capability bits are distinct` must FAIL. Then change `capabilities_for`'s `coach`/`admin` arm back to `to_set(capability::manage_users)` alone — `only coach and admin can administer the site` must FAIL. Restore both.

- [ ] **Step 7: Run the full suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src/auth/capability.hpp src/auth/role.hpp tests/test_auth_role.cpp
git commit -m "feat(auth): add the administer_site capability

One capability, not the four an earlier draft split it into. Exactly two
roles hold it and they hold all of it identically, so edit/publish/media/
inbox as separate bits would have documented a distinction no test could
exercise. Splitting later is one edit to capabilities_for().

Mentors still hold nothing, for the same reason sub-project 2 kept
manage_users away from them."
```

---

## Task 2: One declared table of application-claimed prefixes

`docs/known-issues.md` records that `seed_loader.cpp`'s reserved-slug set is hand-maintained, duplicates the `--docroot` allow-list that appears in four places, and **has already drifted once** — `wt-resources` was missing until final review. This task adds the fourth entry (`admin`) and stops the hand-maintenance at the same time.

**Files:**
- Modify: `src/paths.hpp`
- Modify: `src/content/seed_loader.cpp:76-107`
- Test: `tests/test_paths.cpp`, `tests/test_seed_loader.cpp`

**Interfaces:**
- Consumes: `auth::capability::administer_site` (Task 1) — not directly, but this task adds the `/admin/` prefix that Task 7 dispatches.
- Produces: `paths::admin_prefix` (`"/admin/"`), `paths::admin_path` (`"/admin"`), `paths::claimed_prefixes` (a `std::array` of every path segment the application or docroot claims), and `paths::reserved_slugs()` returning those segments as a `std::set<std::string>`.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_paths.cpp`:

```cpp
TEST_CASE("every claimed prefix contributes exactly one reserved slug")
{
	const auto reserved = paths::reserved_slugs();

	// The point of the table: nothing is reserved that is not declared, and
	// nothing declared is missed. The old hand-written set drifted out of
	// sync with paths::media_prefix once already, and a literal is how it
	// drifted.
	CHECK(reserved.size() == paths::claimed_prefixes.size());

	for(const auto claimed: paths::claimed_prefixes)
	{
		std::string_view sv{claimed};
		const auto       segment = paths::take_segment(sv);
		INFO("claimed prefix: " << claimed);
		CHECK(reserved.contains(std::string{segment}));
	}
}

TEST_CASE("the reserved set covers every prefix the app and docroot claim")
{
	const auto reserved = paths::reserved_slugs();

	// Application-mounted: a page slugged any of these is unreachable,
	// because Wt's httpd answers under a mounted resource's prefix before
	// the request reaches the application at all.
	CHECK(reserved.contains("asset"));
	CHECK(reserved.contains("claim"));
	CHECK(reserved.contains("robots"));
	CHECK(reserved.contains("admin"));

	// Served straight from the docroot allow-list documented in README.md.
	CHECK(reserved.contains("css"));
	CHECK(reserved.contains("js"));
	CHECK(reserved.contains("fonts"));
	CHECK(reserved.contains("wt-resources"));
}

TEST_CASE("admin paths agree with the admin prefix")
{
	// admin_path is what a link points at; admin_prefix is what routing
	// matches. A mismatch would make the sub-nav link to a 404.
	std::string_view sv{paths::admin_prefix};
	CHECK(paths::take_segment(sv) == "admin");
	CHECK(paths::admin_path == "/admin");
}
```

Append to `tests/test_seed_loader.cpp`:

```cpp
TEST_CASE("a page slugged with any claimed prefix is refused")
{
	// Wt's httpd claims a whole path prefix for a mounted resource or a
	// static directory before a request ever reaches the application, so a
	// page seeded with one of these slugs is permanently and silently
	// unreachable no matter what published says. Driven from the table so a
	// prefix added later cannot be forgotten here.
	for(const auto claimed: paths::claimed_prefixes)
	{
		std::string_view sv{claimed};
		const std::string slug{paths::take_segment(sv)};

		const auto dir = make_content_dir("reserved-" + slug);
		write_file(dir / "pages.json",
		           R"({"pages": [{"slug": ")" + slug +
		             R"(", "title": "Nope", "nav_label": "Nope", "nav_order": 1, "published": true}]})");

		content_db db{":memory:"};
		const auto result = content::seed_from_directory(db, dir);

		INFO("slug: " << slug);
		CHECK_FALSE(result.errors.empty());
		CHECK(result.pages == 0);
	}
}
```

Add `#include "paths.hpp"` to both test files if not already present.

- [ ] **Step 2: Run the tests and watch them fail**

```bash
cmake --build build -j && ./build/tests/test_paths
./build/tests/test_seed_loader
```

Expected: compile error — `paths::claimed_prefixes` and `paths::reserved_slugs` do not exist.

- [ ] **Step 3: Declare the table**

In `src/paths.hpp`, after the existing prefix constants, add:

```cpp
	inline constexpr std::string_view admin_path   = "/admin";
	inline constexpr std::string_view admin_prefix = "/admin/";

	// Every path prefix something other than a content page answers on.
	//
	// Two sources, one list. The first four are mounted by the application
	// (the media resource, claim links, robot pages, the admin surface); the
	// last four are served straight from the docroot allow-list README.md
	// documents. Both kinds fail the same way: Wt's built-in httpd answers
	// under a mounted resource's or a static directory's prefix before the
	// request reaches the application, so a page seeded with a colliding
	// slug is unreachable by URL, silently, with no redirect.
	//
	// This list exists because seed_loader.cpp used to hold the same
	// information as a hand-written set of literals, and that set drifted out
	// of sync twice — once with paths::media_prefix, once by omitting
	// wt-resources until a final review caught it. Adding a static prefix or
	// mounting a resource means adding one line here and nothing else.
	inline constexpr std::array<std::string_view, 8> claimed_prefixes{
	  media_prefix,      // "/asset/"
	  claim_prefix,      // "/claim/"
	  robot_prefix,      // "/robots/"
	  admin_prefix,      // "/admin/"
	  "/css/",
	  "/js/",
	  "/fonts/",
	  "/wt-resources/",
	};

	// claimed_prefixes reduced to first path segments — the form a page slug
	// is compared against.
	inline std::set<std::string> reserved_slugs()
	{
		std::set<std::string> out;
		for(const auto claimed: claimed_prefixes)
		{
			std::string_view sv{claimed};
			out.emplace(paths::take_segment(sv));
		}
		return out;
	}
```

Add `#include <array>` and `#include <set>` to `src/paths.hpp`.

- [ ] **Step 4: Derive the reserved set in the seed loader**

In `src/content/seed_loader.cpp`, replace the whole `is_reserved_slug` function and its comment block (lines 76–107) with:

```cpp
	// Path segments something other than a content page answers on. The list
	// itself lives in paths.hpp, next to the prefixes it is derived from —
	// keeping it here as literals is exactly how it drifted twice.
	bool is_reserved_slug(const std::string& slug)
	{
		static const std::set<std::string> reserved = paths::reserved_slugs();
		return reserved.contains(slug);
	}
```

`<set>` is already included by `seed_loader.cpp`.

- [ ] **Step 5: Run the tests and watch them pass**

```bash
cmake --build build -j && ./build/tests/test_paths
./build/tests/test_seed_loader
```

Expected: PASS.

- [ ] **Step 6: Verify the tests can fail**

Remove `"/wt-resources/"` from `claimed_prefixes` and change the array size to 7. Rebuild: `the reserved set covers every prefix the app and docroot claim` must FAIL. Restore it. Then make `is_reserved_slug` return `false` unconditionally: `a page slugged with any claimed prefix is refused` must FAIL. Restore.

- [ ] **Step 7: Run the full suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src/paths.hpp src/content/seed_loader.cpp tests/test_paths.cpp tests/test_seed_loader.cpp
git commit -m "refactor(paths): derive reserved slugs from one declared table

The reserved-slug set in seed_loader.cpp was hand-maintained, duplicated
the docroot allow-list that appears in four places, and had already
drifted twice — once out of sync with paths::media_prefix, once by
omitting wt-resources until a final review caught it.

This commit adds the fourth entry, /admin/, which is the right moment to
stop hand-maintaining it. The table lives next to the prefix constants it
is derived from, and the seed-loader test is driven from the table, so a
prefix added later cannot be reserved in one place and forgotten in the
other."
```

---

## Task 3: A nested `change_role`/`remove_user` refuses instead of degrading

`docs/known-issues.md` names sub-project 3's admin UI as the likely tripwire: the guard is a one-shot flag, so calling `change_role` or `remove_user` from inside an existing `Wt::Dbo::Transaction` on the same session silently reverts to a deferred transaction **and leaks the flag into the next call**. It fails toward weaker locking rather than a crash, which is what makes it easy to miss.

**Why the obvious fix does not work.** Wt::Dbo treats multiple `Transaction` objects on one session as nested, and **only the outermost calls `startTransaction()` on the connection** (`Wt/Dbo/Session.h`, `setAllowNestedTransaction`). So depth-counting inside `startTransaction()` cannot see a nested call — the nested `Transaction` never reaches the connection at all. That is also precisely why the flag leaks: nothing consumes it.

Detection therefore lives in `request_immediate_next_transaction()`, which asks whether a backend transaction is already open. `startTransaction` / `commitTransaction` / `rollbackTransaction` *are* each called once per outermost transaction, so a single bool tracks that reliably.

**And the guard refuses rather than proceeding.** `change_role`'s correctness argument is that the write lock is taken *before* the last-manager read. When a caller already holds a transaction, that ordering is impossible — so the safe answer is to not act. A new `admin_error::nested_transaction` makes it a compile-visible outcome for Part B's editors instead of silently weaker locking.

**Files:**
- Modify: `src/auth/user_db.hpp`, `src/auth/user_db.cpp`
- Modify: `src/widgets/user_admin_widget.cpp` (handle the new enum value)
- Test: `tests/test_user_db.cpp`

**Interfaces:**
- Consumes: nothing.
- Produces:
  - `auth::admin_error::nested_transaction` — new enumerator
  - `bool user_db::in_transaction() const` — whether a backend transaction is currently open on this connection
  - `class user_db::transaction_scope` — RAII, opens a transaction on the user_db's own session. Public so a test (and any future caller that must compose several `user_db` calls atomically) can create the nested condition deliberately.

- [ ] **Step 1: Write the failing test**

Add to `tests/test_user_db.cpp`:

```cpp
TEST_CASE("change_role refuses inside a caller's transaction rather than degrading")
{
	auth::user_db db{":memory:"};

	const auto first = db.create_user("coach1", "Coach One", auth::role::coach, 0);
	REQUIRE(first.has_value());
	const auto second = db.create_user("coach2", "Coach Two", auth::role::coach, 0);
	REQUIRE(second.has_value());

	{
		// The shape docs/known-issues.md predicted for this sub-project's
		// editors: a caller already holds a transaction and calls in.
		auth::user_db::transaction_scope outer{db};
		REQUIRE(db.in_transaction());

		// The last-manager guard is only correct when the write lock is
		// taken before its read. Inside someone else's transaction that
		// ordering cannot happen, so acting anyway would run the guard
		// unprotected — the exact concurrent-demotion race BEGIN IMMEDIATE
		// exists to close.
		CHECK(db.change_role(second->user_id, auth::role::student, first->user_id) ==
		      auth::admin_error::nested_transaction);
	}

	// Refused means refused: no write happened.
	const auto unchanged = db.find_user_by_id(second->user_id);
	REQUIRE(unchanged.has_value());
	CHECK(unchanged->user_role == auth::role::coach);
}

TEST_CASE("remove_user refuses inside a caller's transaction too")
{
	auth::user_db db{":memory:"};

	const auto first = db.create_user("coach1", "Coach One", auth::role::coach, 0);
	REQUIRE(first.has_value());
	const auto second = db.create_user("coach2", "Coach Two", auth::role::coach, 0);
	REQUIRE(second.has_value());

	{
		auth::user_db::transaction_scope outer{db};
		CHECK(db.remove_user(second->user_id, first->user_id) == auth::admin_error::nested_transaction);
	}

	CHECK(db.find_user_by_id(second->user_id).has_value());
}

TEST_CASE("a refused nested call leaves no immediate request behind")
{
	auth::user_db db{":memory:"};

	const auto first = db.create_user("coach1", "Coach One", auth::role::coach, 0);
	REQUIRE(first.has_value());
	const auto second = db.create_user("coach2", "Coach Two", auth::role::coach, 0);
	REQUIRE(second.has_value());

	{
		auth::user_db::transaction_scope outer{db};
		CHECK(db.change_role(second->user_id, auth::role::student, first->user_id) ==
		      auth::admin_error::nested_transaction);
	}

	// The leak half of the documented defect: a request set but never
	// consumed makes the NEXT top-level transaction open IMMEDIATE without
	// asking. Nothing observable would reveal it, which is why it is
	// asserted directly.
	CHECK_FALSE(db.has_pending_immediate_request());
}

TEST_CASE("a top-level call still takes the write lock first")
{
	auth::user_db db{":memory:"};

	const auto first = db.create_user("coach1", "Coach One", auth::role::coach, 0);
	REQUIRE(first.has_value());
	const auto second = db.create_user("coach2", "Coach Two", auth::role::coach, 0);
	REQUIRE(second.has_value());

	// Refusing when nested must not disable the mechanism when not nested,
	// or the concurrent-demotion race the existing threaded test covers
	// reopens silently.
	CHECK(db.change_role(second->user_id, auth::role::student, first->user_id) == auth::admin_error::none);
	CHECK(db.last_transaction_was_immediate());
}
```

- [ ] **Step 2: Run the test and watch it fail**

```bash
cmake --build build -j && ./build/tests/test_user_db
```

Expected: compile error — `transaction_scope`, `in_transaction`, `has_pending_immediate_request`, `last_transaction_was_immediate` and `admin_error::nested_transaction` do not exist.

- [ ] **Step 3: Track whether a transaction is open**

In `src/auth/user_db.cpp`, extend `immediate_sqlite3`. Note what is NOT done here: no depth counting inside `startTransaction()`, because a nested `Wt::Dbo::Transaction` never calls it.

```cpp
	class immediate_sqlite3 final : public Wt::Dbo::backend::Sqlite3
	{
	public:
		using Wt::Dbo::backend::Sqlite3::Sqlite3;

		void startTransaction() override
		{
			m_in_transaction = true;
			if(m_next_is_immediate)
			{
				m_next_is_immediate  = false;
				m_last_was_immediate = true;
				executeSql("begin immediate transaction");
				return;
			}
			m_last_was_immediate = false;
			Wt::Dbo::backend::Sqlite3::startTransaction();
		}

		void commitTransaction() override
		{
			m_in_transaction = false;
			Wt::Dbo::backend::Sqlite3::commitTransaction();
		}

		void rollbackTransaction() override
		{
			m_in_transaction = false;
			Wt::Dbo::backend::Sqlite3::rollbackTransaction();
		}

		// Callers ask BEFORE opening their transaction. Returning false here
		// is what lets change_role refuse instead of running its guard
		// under someone else's deferred transaction.
		bool request_immediate_next_transaction()
		{
			if(m_in_transaction)
			{
				return false;
			}
			m_next_is_immediate = true;
			return true;
		}

		bool in_transaction() const { return m_in_transaction; }
		bool pending_immediate_request() const { return m_next_is_immediate; }
		bool last_transaction_was_immediate() const { return m_last_was_immediate; }

	private:
		bool m_next_is_immediate{false};
		bool m_last_was_immediate{false};
		bool m_in_transaction{false};
	};
```

- [ ] **Step 4: Add the enumerator, the accessors and `transaction_scope`**

In `src/auth/user_db.hpp`, add to `admin_error`:

```cpp
		// The caller already holds a transaction on this session, so the
		// write lock cannot be taken before the last-manager read. Acting
		// anyway would run the guard unprotected, so the call refuses.
		// Call these functions at the top level.
		nested_transaction,
```

And to the `user_db` class:

```cpp
		// Whether a backend transaction is currently open on this
		// connection.
		bool in_transaction() const;

		// Transaction-mode inspection, for tests: whether a transaction
		// opened IMMEDIATE or deferred is invisible from every return
		// value, and that difference is the whole correctness argument for
		// the last-manager guard.
		bool has_pending_immediate_request() const;
		bool last_transaction_was_immediate() const;

		// Opens a transaction on this user_db's own session. For a caller
		// that must compose several user_db calls atomically — and for the
		// tests that verify change_role and remove_user refuse when one is
		// open.
		class transaction_scope
		{
		public:
			explicit transaction_scope(user_db& db);
			~transaction_scope();
			transaction_scope(const transaction_scope&)            = delete;
			transaction_scope& operator=(const transaction_scope&) = delete;

			void commit();

		private:
			std::unique_ptr<Wt::Dbo::Transaction> m_transaction;
		};
```

- [ ] **Step 5: Refuse in the two guarded functions**

In `src/auth/user_db.cpp`, change both call sites from requesting-and-proceeding to requesting-or-refusing:

```cpp
	admin_error user_db::change_role(long long user_id, role new_role, long long actor_id)
	{
		// Requested before the transaction opens: the guard below is only
		// meaningful if nobody else can commit a conflicting role change
		// between our read of manager_count_locked() and our write. If a
		// caller already holds a transaction we cannot take the write lock
		// first, so we do not act at all — see admin_error::nested_transaction.
		if(!m_conn->request_immediate_next_transaction())
		{
			return admin_error::nested_transaction;
		}
		Wt::Dbo::Transaction t{m_dbo};
```

Same shape in `remove_user`.

- [ ] **Step 6: Handle the new enum value in the widget**

`src/widgets/user_admin_widget.cpp` switches on `admin_error`. Add a `nested_transaction` arm whose message says the operation could not be completed and to try again — it is unreachable from the shipped UI, which calls these at the top level, but an unhandled enumerator is a warning and a silent fall-through is worse.

- [ ] **Step 7: Run the tests and watch them pass**

```bash
cmake --build build -j && ./build/tests/test_user_db
```

Expected: PASS, including the pre-existing concurrent-demotion threaded test — that one is why the mechanism has to keep working, not merely stop leaking.

- [ ] **Step 8: Verify the tests can fail**

Make `request_immediate_next_transaction()` always set the flag and return `true` (the old behaviour): `change_role refuses inside a caller's transaction rather than degrading` and `a refused nested call leaves no immediate request behind` must both FAIL. Restore.

Then remove the `m_in_transaction = false;` from `commitTransaction()`: `a top-level call still takes the write lock first` must FAIL, because the second top-level call would be seen as nested. Restore.

Then delete the `!m_conn->request_immediate_next_transaction()` check in `remove_user` only: `remove_user refuses inside a caller's transaction too` must FAIL while the `change_role` tests still pass — confirming the two are independently covered.

- [ ] **Step 9: Run the full suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src/auth/user_db.hpp src/auth/user_db.cpp src/widgets/user_admin_widget.cpp tests/test_user_db.cpp
git commit -m "fix(auth): refuse change_role/remove_user inside a caller's transaction

docs/known-issues.md named this sub-project's admin UI as the likely
tripwire, and it was right: the editors here wrap multi-entity saves in
transactions, so these will be called from inside one.

The obvious fix does not work. Wt::Dbo treats multiple Transaction
objects on one session as nested and only the outermost reaches the
connection, so depth-counting inside startTransaction() cannot see a
nested call — which is also exactly why the one-shot flag leaked, since
nothing consumed it. Detection moves to the request itself, which asks
whether a backend transaction is already open.

And the call now refuses rather than proceeding. change_role's
correctness argument is that the write lock precedes the last-manager
read; inside someone else's transaction that ordering is impossible, so
acting anyway would run the guard unprotected. admin_error::nested_transaction
makes that a compile-visible outcome instead of silently weaker locking.

transaction_scope is public because the defect is otherwise untestable
from outside user_db — and because a caller that legitimately needs to
compose several calls atomically now has a supported way to do it."
```

---

## Task 4: The section-type registry

`Section.type` is dispatched today by a chain of string comparisons in `section_renderers.cpp`, with the known types listed only in a header comment that will drift the moment someone adds a renderer. The editor needs to *enumerate* types and know which fields each uses — and one type overloads a column, which an editor that guessed would get wrong.

**Files:**
- Create: `src/content/section_types.hpp`
- Create: `tests/test_section_types.cpp`
- Modify: `src/widgets/section_renderers.cpp`, `src/widgets/section_renderers.hpp`
- Modify: `src/widgets/sponsors_section.cpp:14-19`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing.
- Produces:
  - `content::section_field` — `enum class { heading, body, asset_key }`
  - `content::section_type_info` — `{ std::string_view id; std::string_view label; std::string_view asset_key_label; std::string_view asset_key_help; std::uint8_t fields; }`
  - `content::section_types` — `std::array<section_type_info, 11>`
  - `content::find_section_type(std::string_view id) -> const section_type_info*` (null when unknown)
  - `content::uses_field(const section_type_info&, section_field) -> bool`
  - `content::sponsor_tiers` — `std::array<std::string_view, 3>`

- [ ] **Step 1: Write the failing test**

Create `tests/test_section_types.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

#include "content/section_types.hpp"

TEST_CASE("every declared type has a non-empty id and label")
{
	// The label is what the editor's type picker shows. An empty one renders
	// a blank option, which is unpickable and invisible in a diff.
	for(const auto& info: content::section_types)
	{
		INFO("type id: " << info.id);
		CHECK_FALSE(info.id.empty());
		CHECK_FALSE(info.label.empty());
	}
}

TEST_CASE("type ids are unique")
{
	std::set<std::string> seen;
	for(const auto& info: content::section_types)
	{
		INFO("type id: " << info.id);
		CHECK(seen.insert(std::string{info.id}).second);
	}
}

TEST_CASE("authored types carry a body; data-driven types do not")
{
	// hero, text, cards and gallery are authored copy. The rest render from
	// their own tables and have nothing in Section.body to edit — showing a
	// body field for them would invite a coach to type text that never
	// appears anywhere.
	for(const auto* const id: {"hero", "text", "cards", "gallery"})
	{
		const auto* const info = content::find_section_type(id);
		REQUIRE(info != nullptr);
		INFO("type id: " << id);
		CHECK(content::uses_field(*info, content::section_field::body));
	}

	for(const auto* const id: {"schedule", "upcoming", "alumni", "staff", "sponsors", "contact_form", "members_gate"})
	{
		const auto* const info = content::find_section_type(id);
		REQUIRE(info != nullptr);
		INFO("type id: " << id);
		CHECK_FALSE(content::uses_field(*info, content::section_field::body));
		CHECK_FALSE(content::uses_field(*info, content::section_field::asset_key));
	}
}

TEST_CASE("every type uses the heading field")
{
	// Every renderer in section_renderers.cpp emits section.heading when it
	// is non-empty, including the data-driven ones. A type that dropped the
	// heading field from the editor would make an existing heading
	// uneditable but still rendered.
	for(const auto& info: content::section_types)
	{
		INFO("type id: " << info.id);
		CHECK(content::uses_field(info, content::section_field::heading));
	}
}

TEST_CASE("gallery labels its asset_key column as an album")
{
	// The one column overload in the model. render_gallery passes
	// section.asset_key to media_db::load_album — it names an ALBUM, not an
	// asset. An editor labelling it "Asset key" would be actively
	// misleading, and a coach typing a real asset key into it gets an empty
	// gallery with no error at all.
	const auto* const gallery = content::find_section_type("gallery");
	REQUIRE(gallery != nullptr);
	CHECK(content::uses_field(*gallery, content::section_field::asset_key));
	CHECK(gallery->asset_key_label == "Album");
	CHECK_FALSE(gallery->asset_key_help.empty());

	// hero and text use the same column for what it says on the tin.
	const auto* const hero = content::find_section_type("hero");
	REQUIRE(hero != nullptr);
	CHECK(hero->asset_key_label == "Asset key");
}

TEST_CASE("an unknown type id resolves to nothing")
{
	CHECK(content::find_section_type("not_a_type") == nullptr);
	CHECK(content::find_section_type("") == nullptr);
}

TEST_CASE("the sponsor tier list is non-empty and unique")
{
	// sponsors_section.cpp renders exactly these, in this order, and a
	// Sponsor whose tier does not match one of them renders nowhere at all.
	// The editor offers a picker over this list so an unrenderable tier
	// cannot be typed.
	std::set<std::string> seen;
	for(const auto tier: content::sponsor_tiers)
	{
		INFO("tier: " << tier);
		CHECK_FALSE(tier.empty());
		CHECK(seen.insert(std::string{tier}).second);
	}
	CHECK(content::sponsor_tiers.size() == 3);
}
```

- [ ] **Step 2: Register the test executable**

Append to `tests/CMakeLists.txt`:

```cmake
# test_section_types — the declared registry the renderer dispatches from and
# the editor reads. Header-only, no database and no widgets.
add_executable(test_section_types test_section_types.cpp)
target_include_directories(test_section_types PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_section_types PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_section_types)
```

- [ ] **Step 3: Run the test and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j && ./build/tests/test_section_types
```

Expected: compile error — `content/section_types.hpp` does not exist.

- [ ] **Step 4: Write the registry**

Create `src/content/section_types.hpp`:

```cpp
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace content
{
	// Which of section_entry's editable columns a type actually uses.
	enum class section_field : std::uint8_t
	{
		heading   = 1U << 0,
		body      = 1U << 1,
		asset_key = 1U << 2,
	};

	constexpr std::uint8_t to_bits(section_field f)
	{
		return static_cast<std::uint8_t>(f);
	}

	struct section_type_info
	{
		std::string_view id;
		// Shown in the editor's type picker.
		std::string_view label;
		// What the asset_key column means for THIS type. Meaningless when
		// the type does not use the field.
		std::string_view asset_key_label;
		std::string_view asset_key_help;
		std::uint8_t     fields{0};
	};

	// Every section type the renderer knows, and what each one edits.
	//
	// This replaces a chain of string comparisons in section_renderers.cpp
	// whose only inventory was a header comment — which would have drifted
	// the first time someone added a renderer without updating it. The
	// editor needs to enumerate types anyway, so there is now one list and
	// both read it.
	//
	// The per-field labels matter more than they look. `gallery` overloads
	// asset_key to name an ALBUM, which it hands to media_db::load_album;
	// it is not an asset key at all. An editor that assumed one meaning for
	// the column would silently mislabel that field, and a coach who typed
	// a real asset key into it would get an empty gallery with no error.
	inline constexpr std::array<section_type_info, 11> section_types{{
	  {"hero", "Hero", "Asset key", "Key of the image shown above the heading.",
	   to_bits(section_field::heading) | to_bits(section_field::body) | to_bits(section_field::asset_key)},

	  {"text", "Text", "Asset key", "Key of an image shown below the body. Optional.",
	   to_bits(section_field::heading) | to_bits(section_field::body) | to_bits(section_field::asset_key)},

	  {"cards", "Cards", "Asset key", "Key of an image shown with the cards. Optional.",
	   to_bits(section_field::heading) | to_bits(section_field::body) | to_bits(section_field::asset_key)},

	  {"gallery", "Gallery", "Album",
	   "Name of the album to show, matching the album field on media items in the media manifest.",
	   to_bits(section_field::heading) | to_bits(section_field::body) | to_bits(section_field::asset_key)},

	  {"schedule", "Season schedule", "", "", to_bits(section_field::heading)},
	  {"upcoming", "Upcoming events", "", "", to_bits(section_field::heading)},
	  {"alumni", "Alumni list", "", "", to_bits(section_field::heading)},
	  {"staff", "Staff list", "", "", to_bits(section_field::heading)},
	  {"sponsors", "Sponsor list", "", "", to_bits(section_field::heading)},
	  {"contact_form", "Contact form", "", "", to_bits(section_field::heading)},
	  {"members_gate", "Members gate", "", "", to_bits(section_field::heading)},
	}};

	constexpr bool uses_field(const section_type_info& info, section_field f)
	{
		return (info.fields & to_bits(f)) != 0;
	}

	// Null for anything not in the table. An unknown type renders nothing
	// and logs, so a bad value degrades to a missing section rather than a
	// broken page.
	constexpr const section_type_info* find_section_type(std::string_view id)
	{
		for(const auto& info: section_types)
		{
			if(info.id == id)
			{
				return &info;
			}
		}
		return nullptr;
	}

	// The sponsor tiers sponsors_section.cpp renders, in display order.
	//
	// Sponsor.tier is free text in the fixtures, and a sponsor whose tier
	// does not match one of these strings renders NOWHERE — no error, no
	// warning, just absent. The editor offers a picker over this list so an
	// unrenderable value cannot be entered by hand.
	inline constexpr std::array<std::string_view, 3> sponsor_tiers{"Business", "Foundations", "Education"};
} // namespace content
```

- [ ] **Step 5: Run the test and watch it pass**

```bash
cmake --build build -j && ./build/tests/test_section_types
```

Expected: PASS.

- [ ] **Step 6: Dispatch the renderer from the registry**

The registry must be the *same* list the renderer uses, or it is just a second thing to keep in sync — which is the problem it was written to solve.

In `src/widgets/section_renderers.cpp`, replace the chain of `if(section.type == ...)` comparisons in `render_section` with a lookup that fails the same way it does today:

```cpp
std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, const render_context& ctx)
{
	// The registry is the inventory. A type absent from it has no renderer,
	// and a renderer with no registry entry is unreachable from the editor —
	// both are the same mistake, and keeping one list means it cannot be
	// made in only one direction.
	if(content::find_section_type(section.type) == nullptr)
	{
		std::cerr << "content: unknown section type '" << section.type << "', rendering nothing\n";
		return nullptr;
	}

	if(section.type == "hero")
	{
		return render_hero(section, ctx.media);
	}
	if(section.type == "text")
	{
		return render_text(section, ctx.media);
	}
	if(section.type == "cards")
	{
		return render_cards(section, ctx.media);
	}
	if(section.type == "gallery")
	{
		return render_gallery(section, ctx.media);
	}
	if(section.type == "schedule" || section.type == "upcoming")
	{
		return make_schedule_section(section, ctx.content);
	}
	if(section.type == "alumni")
	{
		return make_alumni_section(section, ctx.media);
	}
	if(section.type == "staff")
	{
		return make_staff_section(section, ctx.media);
	}
	if(section.type == "sponsors")
	{
		return make_sponsors_section(section, ctx.content, ctx.media);
	}
	if(section.type == "contact_form")
	{
		return make_contact_form_section(section, ctx);
	}
	if(section.type == "members_gate")
	{
		return make_members_section(section, ctx);
	}

	// Unreachable: the registry check above already rejected anything with
	// no branch here. Kept as a hard failure rather than a silent nullptr so
	// a type added to the registry without a branch is caught immediately.
	std::cerr << "content: section type '" << section.type << "' is registered but has no renderer\n";
	return nullptr;
}
```

Add `#include "content/section_types.hpp"` to `section_renderers.cpp`.

In `src/widgets/section_renderers.hpp`, replace the known-types comment with:

```cpp
// Maps section_entry::type to a widget. Adding a section type means adding a
// renderer here AND an entry in content/section_types.hpp — the registry is
// the inventory, and it is what the admin editor enumerates. An unregistered
// type renders nothing and logs, so a bad fixture value degrades to a missing
// section rather than a broken page.
```

- [ ] **Step 7: Point the sponsors widget at the shared tier list**

In `src/widgets/sponsors_section.cpp`, delete the local `tiers` array (lines 14–19) and its comment, add `#include "content/section_types.hpp"`, and change the loop to:

```cpp
	// The tiers, in display order, from the one list the admin editor's tier
	// picker also reads. A Sponsor whose tier matches none of these renders
	// nowhere, so the two must not be able to disagree.
	for(const auto tier: content::sponsor_tiers)
	{
		auto* const tier_heading = container->addNew<Wt::WText>(std::string{tier});
```

Adjust the `load_sponsors_by_tier` call in the same loop to `content.load_sponsors_by_tier(std::string{tier})`.

- [ ] **Step 8: Run the full suite**

```bash
cmake --build build -j && ctest --test-dir build --output-on-failure
```

Expected: PASS, including `test_sponsors_section` — the tier grouping and ordering it pins must be unchanged by the move.

- [ ] **Step 9: Verify the tests can fail**

Change `gallery`'s `asset_key_label` to `"Asset key"`: `gallery labels its asset_key column as an album` must FAIL. Restore. Add `to_bits(section_field::body)` to the `staff` entry: `authored types carry a body; data-driven types do not` must FAIL. Restore. Remove `"Foundations"` from `sponsor_tiers` and set the array size to 2: both `the sponsor tier list is non-empty and unique` and `test_sponsors_section` must FAIL. Restore.

- [ ] **Step 10: Commit**

```bash
git add src/content/section_types.hpp src/widgets/section_renderers.cpp src/widgets/section_renderers.hpp \
        src/widgets/sponsors_section.cpp tests/test_section_types.cpp tests/CMakeLists.txt
git commit -m "refactor(content): declare section types in one registry

The renderer dispatched from a chain of string comparisons whose only
inventory was a header comment. The admin editor needs to enumerate types
and know which fields each uses, so both now read one declared table.

Two column meanings had to be made explicit to do it. gallery overloads
asset_key to name an ALBUM, which it hands to media_db::load_album — an
editor labelling that 'Asset key' would be actively misleading, and a
coach typing a real asset key into it gets an empty gallery with no
error. And sponsors_section.cpp hardcoded its three tiers while
Sponsor.tier is free text, so a mismatched tier renders nowhere at all;
the tier list moves next to the registry and the widget reads it, which
is what lets the editor offer a picker instead of a text field."
```

---

## Task 5: Tier-1 write operations

`content_db` is read-mostly today: it has `add_*` methods used by the seed loader and a set of loaders. The editors need updates, deletes and reordering, and they need them to be the only path to those tables.

**Files:**
- Modify: `src/content/content_db.hpp`, `src/content/content_db.cpp`
- Create: `tests/test_content_writes.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing.
- Produces, all on `content_db`:
  - `bool update_page(const page_entry& e)` — matches on `e.id`; false if absent
  - `bool delete_page(long long page_id)` — cascades to its sections
  - `bool update_section(const section_entry& e)`
  - `bool delete_section(long long section_id)`
  - `void renumber_sections(long long page_id)` — rewrites ordinals to 1..n in current order, closing gaps
  - `bool update_robot(const robot_entry& e)`, `bool delete_robot(long long id)`
  - `bool update_sponsor(const sponsor_entry& e)`, `bool delete_sponsor(long long id)`
  - `bool update_event(const event_entry& e)`, `bool delete_event(long long id)`
  - `std::optional<page_entry> find_page_by_id(long long id)`
  - `std::vector<sponsor_entry> load_sponsors_all()` — every tier, ordered by tier then `sort_order` then name
  - `std::vector<event_entry> load_events_all()` — newest `starts_at` first
  - `std::optional<robot_entry> find_robot_by_id(long long id)`
  - `std::optional<sponsor_entry> find_sponsor_by_id(long long id)`
  - `std::optional<event_entry> find_event_by_id(long long id)`

- [ ] **Step 1: Write the failing test**

Create `tests/test_content_writes.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "content/content_db.hpp"

namespace
{
	long long seed_page(content_db& db, const std::string& slug, bool published)
	{
		page_entry p;
		p.slug      = slug;
		p.title     = "Title " + slug;
		p.nav_label = "Nav " + slug;
		p.nav_order = 1;
		p.published = published;
		return db.add_page(p);
	}

	long long seed_section(content_db& db, long long page_id, int ordinal, const std::string& type)
	{
		section_entry s;
		s.page_id = page_id;
		s.ordinal = ordinal;
		s.type    = type;
		s.heading = "Heading " + std::to_string(ordinal);
		return db.add_section(s);
	}
} // namespace

TEST_CASE("a page's editable fields round-trip through update_page")
{
	content_db db{":memory:"};
	const auto id = seed_page(db, "frc", false);

	auto page = db.find_page_by_id(id);
	REQUIRE(page.has_value());

	page->title            = "FRC Team 5098";
	page->nav_label        = "FRC";
	page->meta_description = "Our FIRST Robotics Competition team.";
	page->nav_order        = 4;
	page->published        = true;
	CHECK(db.update_page(*page));

	const auto reloaded = db.find_page_by_id(id);
	REQUIRE(reloaded.has_value());
	CHECK(reloaded->title == "FRC Team 5098");
	CHECK(reloaded->nav_label == "FRC");
	CHECK(reloaded->meta_description == "Our FIRST Robotics Competition team.");
	CHECK(reloaded->nav_order == 4);
	CHECK(reloaded->published);
}

TEST_CASE("updating an absent page reports failure rather than inserting one")
{
	content_db db{":memory:"};

	page_entry ghost;
	ghost.id    = 9999;
	ghost.slug  = "ghost";
	ghost.title = "Ghost";
	CHECK_FALSE(db.update_page(ghost));
	CHECK(db.page_count() == 0);
}

TEST_CASE("deleting a page deletes its sections too")
{
	content_db db{":memory:"};
	const auto id = seed_page(db, "frc", true);
	seed_section(db, id, 1, "hero");
	seed_section(db, id, 2, "text");

	REQUIRE(db.load_sections(id).size() == 2);
	CHECK(db.delete_page(id));

	// Orphaned sections would be invisible — nothing loads a section except
	// through its page — but they would come back if the id were reused.
	CHECK(db.load_sections(id).empty());
	CHECK_FALSE(db.find_page_by_id(id).has_value());
}

TEST_CASE("renumbering sections closes gaps left by a delete")
{
	content_db db{":memory:"};
	const auto page = seed_page(db, "frc", true);
	seed_section(db, page, 1, "hero");
	const auto middle = seed_section(db, page, 2, "text");
	seed_section(db, page, 3, "cards");

	CHECK(db.delete_section(middle));
	db.renumber_sections(page);

	const auto sections = db.load_sections(page);
	REQUIRE(sections.size() == 2);
	// Contiguous from 1: the editor's reorder field asks a coach to type an
	// ordinal, and gaps make that arithmetic wrong in a way that shows up as
	// sections jumping when saved.
	CHECK(sections[0].ordinal == 1);
	CHECK(sections[1].ordinal == 2);
	CHECK(sections[0].type == "hero");
	CHECK(sections[1].type == "cards");
}

TEST_CASE("a section's type and body round-trip through update_section")
{
	content_db db{":memory:"};
	const auto page = seed_page(db, "frc", true);
	const auto id   = seed_section(db, page, 1, "text");

	auto sections = db.load_sections(page);
	REQUIRE(sections.size() == 1);

	sections[0].type      = "gallery";
	sections[0].heading   = "Season photos";
	sections[0].body      = "Pictures from **2025**.";
	sections[0].asset_key = "2025";
	CHECK(db.update_section(sections[0]));

	const auto reloaded = db.load_sections(page);
	REQUIRE(reloaded.size() == 1);
	CHECK(reloaded[0].type == "gallery");
	CHECK(reloaded[0].heading == "Season photos");
	CHECK(reloaded[0].body == "Pictures from **2025**.");
	CHECK(reloaded[0].asset_key == "2025");
	CHECK(reloaded[0].id == id);
}

TEST_CASE("robots, sponsors and events round-trip through their updates")
{
	content_db db{":memory:"};

	robot_entry r;
	r.year        = 2025;
	r.name        = "Unnamed Robot";
	r.slug        = "unnamed-robot-2025";
	r.season      = "2025";
	r.description = "NEEDS-INPUT";
	const auto robot_id = db.add_robot(r);

	auto robot = db.find_robot_by_id(robot_id);
	REQUIRE(robot.has_value());
	robot->name  = "Stinger";
	robot->specs = "Swerve drive.";
	CHECK(db.update_robot(*robot));
	CHECK(db.find_robot_by_id(robot_id)->name == "Stinger");
	CHECK(db.find_robot_by_id(robot_id)->specs == "Swerve drive.");

	sponsor_entry s;
	s.name = "Example Foundation";
	s.tier = "Foundations";
	s.url  = "https://example.org";
	const auto sponsor_id = db.add_sponsor(s);

	auto sponsor = db.find_sponsor_by_id(sponsor_id);
	REQUIRE(sponsor.has_value());
	sponsor->tier = "Business";
	CHECK(db.update_sponsor(*sponsor));
	CHECK(db.find_sponsor_by_id(sponsor_id)->tier == "Business");

	event_entry e;
	e.title     = "Kickoff";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
	e.season    = 2026;
	e.kind      = "competition";
	const auto event_id = db.add_event(e);

	auto event = db.find_event_by_id(event_id);
	REQUIRE(event.has_value());
	event->location = "North Kansas City High School";
	CHECK(db.update_event(*event));
	CHECK(db.find_event_by_id(event_id)->location == "North Kansas City High School");

	CHECK(db.delete_robot(robot_id));
	CHECK(db.delete_sponsor(sponsor_id));
	CHECK(db.delete_event(event_id));
	CHECK_FALSE(db.find_robot_by_id(robot_id).has_value());
	CHECK_FALSE(db.find_sponsor_by_id(sponsor_id).has_value());
	CHECK_FALSE(db.find_event_by_id(event_id).has_value());
}

TEST_CASE("load_sponsors_all returns every tier, not one")
{
	content_db db{":memory:"};

	for(const auto* const tier: {"Business", "Foundations", "Education"})
	{
		sponsor_entry s;
		s.name = std::string{"Sponsor "} + tier;
		s.tier = tier;
		db.add_sponsor(s);
	}

	// The editor lists every sponsor on one screen; load_sponsors_by_tier
	// would need three calls and would silently omit a sponsor whose tier is
	// a typo — which is exactly the row a coach opened the editor to fix.
	CHECK(db.load_sponsors_all().size() == 3);

	sponsor_entry typo;
	typo.name = "Typo Inc";
	typo.tier = "Busines";
	db.add_sponsor(typo);
	CHECK(db.load_sponsors_all().size() == 4);
	CHECK(db.load_sponsors_by_tier("Business").size() == 1);
}

TEST_CASE("load_events_all retains past events")
{
	content_db db{":memory:"};

	event_entry past;
	past.title     = "2024 Regional";
	past.starts_at = Wt::WDateTime{Wt::WDate{2024, 3, 1}, Wt::WTime{9, 0}};
	past.season    = 2024;
	db.add_event(past);

	event_entry future;
	future.title     = "2030 Kickoff";
	future.starts_at = Wt::WDateTime{Wt::WDate{2030, 1, 5}, Wt::WTime{9, 0}};
	future.season    = 2030;
	db.add_event(future);

	// load_upcoming_events filters to the future; the editor must not, or a
	// past event becomes uneditable the moment it passes.
	const auto all = db.load_events_all();
	REQUIRE(all.size() == 2);
	CHECK(all[0].title == "2030 Kickoff");
	CHECK(all[1].title == "2024 Regional");
}
```

- [ ] **Step 2: Register the test executable**

Append to `tests/CMakeLists.txt`:

```cmake
# test_content_writes — the update/delete/reorder path the admin editors use.
# Separate from test_content_db, which covers seeding and the read queries.
add_executable(test_content_writes test_content_writes.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_content_writes PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_content_writes PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_content_writes)
```

- [ ] **Step 3: Run the test and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j && ./build/tests/test_content_writes
```

Expected: compile errors — `update_page`, `find_page_by_id`, `renumber_sections` and friends do not exist.

- [ ] **Step 4: Declare the writes**

In `src/content/content_db.hpp`, add to the public section:

```cpp
	// ── Writes ────────────────────────────────────────────────────────────
	// Every one matches on the entry's `id` and returns false when no row
	// has it — an update must never turn into an insert, or a stale editor
	// tab resurrects a page a coach deleted.
	bool update_page(const page_entry& e);
	bool update_section(const section_entry& e);
	bool update_robot(const robot_entry& e);
	bool update_sponsor(const sponsor_entry& e);
	bool update_event(const event_entry& e);

	// delete_page cascades to the page's sections: nothing loads a section
	// except through its page, so an orphan is invisible until an id is
	// reused and it reappears under someone else's page.
	bool delete_page(long long page_id);
	bool delete_section(long long section_id);
	bool delete_robot(long long robot_id);
	bool delete_sponsor(long long sponsor_id);
	bool delete_event(long long event_id);

	// Rewrite this page's section ordinals to 1..n in their current order.
	// Called after a delete or a reorder, because the editor asks a coach to
	// type an ordinal and gaps make that arithmetic behave unpredictably.
	void renumber_sections(long long page_id);

	// ── Reads the editors need ────────────────────────────────────────────
	std::optional<page_entry>    find_page_by_id(long long id);
	std::optional<robot_entry>   find_robot_by_id(long long id);
	std::optional<sponsor_entry> find_sponsor_by_id(long long id);
	std::optional<event_entry>   find_event_by_id(long long id);

	// Every sponsor, ordered by tier then sort_order. load_sponsors_by_tier
	// would silently omit a sponsor whose tier is a typo — which is exactly
	// the row someone opened the editor to fix.
	std::vector<sponsor_entry> load_sponsors_all();

	// Every event, newest first. Deliberately unlike load_upcoming_events:
	// a past event must stay editable after it passes.
	std::vector<event_entry> load_events_all();
```

- [ ] **Step 5: Implement them**

In `src/content/content_db.cpp`, follow the existing file's transaction and mapping conventions. The page update, as the pattern for all five:

```cpp
bool content_db::update_page(const page_entry& e)
{
	Wt::Dbo::Transaction t{m_dbo};

	auto row = m_dbo.find<page_record>().where("id = ?").bind(e.id).resultValue();
	if(!row)
	{
		return false;
	}

	row.modify()->slug             = e.slug;
	row.modify()->title            = e.title;
	row.modify()->nav_label        = e.nav_label;
	row.modify()->meta_description = e.meta_description;
	row.modify()->nav_order        = e.nav_order;
	row.modify()->published        = e.published;

	t.commit();
	return true;
}
```

`update_section`, `update_robot`, `update_sponsor` and `update_event` follow the same shape over their own records and fields. `delete_page` removes the sections first, in the same transaction:

```cpp
bool content_db::delete_page(long long page_id)
{
	Wt::Dbo::Transaction t{m_dbo};

	auto row = m_dbo.find<page_record>().where("id = ?").bind(page_id).resultValue();
	if(!row)
	{
		return false;
	}

	// One transaction, sections first: a page removed while its sections
	// survive leaves rows nothing can reach, and they reappear under
	// whatever page next takes that id.
	for(auto section: m_dbo.find<section_record>().where("page_id = ?").bind(page_id).resultList())
	{
		section.remove();
	}
	row.remove();

	t.commit();
	return true;
}
```

`renumber_sections`:

```cpp
void content_db::renumber_sections(long long page_id)
{
	Wt::Dbo::Transaction t{m_dbo};

	int next = 1;
	for(auto section: m_dbo.find<section_record>()
	                    .where("page_id = ?")
	                    .bind(page_id)
	                    .orderBy("ordinal, id")
	                    .resultList())
	{
		section.modify()->ordinal = next++;
	}

	t.commit();
}
```

`orderBy("ordinal, id")` breaks ties by insertion order, so two sections a coach gave the same ordinal land in a defined order rather than whatever SQLite returns.

`load_sponsors_all` orders by `"tier, sort_order, name"`; `load_events_all` by `"starts_at desc"`. The `find_*_by_id` functions mirror the existing `find_page`/`find_robot` slug lookups with an `id = ?` predicate.

- [ ] **Step 6: Run the test and watch it pass**

```bash
cmake --build build -j && ./build/tests/test_content_writes
```

Expected: PASS.

- [ ] **Step 7: Verify the tests can fail**

Make `update_page` insert a new row when the id is absent instead of returning false: `updating an absent page reports failure rather than inserting one` must FAIL. Restore. Remove the section-removal loop from `delete_page`: `deleting a page deletes its sections too` must FAIL. Restore. Make `renumber_sections` start at 0: `renumbering sections closes gaps left by a delete` must FAIL. Restore.

- [ ] **Step 8: Run the full suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src/content/content_db.hpp src/content/content_db.cpp tests/test_content_writes.cpp tests/CMakeLists.txt
git commit -m "feat(content): add the tier-1 write path the editors need

content_db was read-mostly: add_* for the seed loader plus loaders. The
admin editors need updates, deletes and reordering, and content_db stays
the only thing touching these tables.

Three decisions worth stating. An update matches on id and returns false
rather than inserting, so a stale editor tab cannot resurrect a page
someone deleted. delete_page cascades to its sections in one transaction,
because an orphaned section is invisible — nothing loads a section except
through its page — right up until an id is reused. And renumber_sections
closes ordinal gaps, because the no-JS reorder control asks a coach to
type an ordinal and gaps make that arithmetic behave unpredictably."
```

---

## Task 6: Entity snapshots

Revisions and export both need a tier-1 entity as JSON, in a shape the seed loader can read back. Writing that serialisation twice is how the two would drift, so it lands once, with no I/O, and is tested without a database.

**Files:**
- Create: `src/admin/entity_snapshot.hpp`, `src/admin/entity_snapshot.cpp`
- Create: `tests/test_entity_snapshot.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `page_entry`, `section_entry`, `robot_entry`, `sponsor_entry`, `event_entry`.
- Produces, in namespace `admin`:
  - `enum class entity_kind { page, robot, sponsor, event }` plus `to_string(entity_kind)` and `entity_kind_from_string(std::string_view) -> std::optional<entity_kind>`
  - `struct page_snapshot { page_entry page; std::vector<section_entry> sections; }`
  - `std::string to_json(const page_snapshot&)` / `std::optional<page_snapshot> page_from_json(const std::string&)`
  - `std::string to_json(const robot_entry&)` / `std::optional<robot_entry> robot_from_json(const std::string&)`
  - `std::string to_json(const sponsor_entry&)` / `std::optional<sponsor_entry> sponsor_from_json(const std::string&)`
  - `std::string to_json(const event_entry&)` / `std::optional<event_entry> event_from_json(const std::string&)`
  - `inline constexpr const char* datetime_format = "yyyy-MM-ddTHH:mm"`

- [ ] **Step 1: Write the failing test**

Create `tests/test_entity_snapshot.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "admin/entity_snapshot.hpp"

TEST_CASE("a page and its sections round-trip through JSON")
{
	admin::page_snapshot snap;
	snap.page.id               = 7;
	snap.page.slug             = "frc";
	snap.page.title            = "FRC";
	snap.page.nav_label        = "FRC";
	snap.page.meta_description = "Our FRC team.";
	snap.page.nav_order        = 3;
	snap.page.published        = true;

	section_entry hero;
	hero.id        = 11;
	hero.page_id   = 7;
	hero.ordinal   = 1;
	hero.type      = "hero";
	hero.heading   = "Team 5098";
	hero.asset_key = "logo.site";
	snap.sections.push_back(hero);

	section_entry text;
	text.id      = 12;
	text.page_id = 7;
	text.ordinal = 2;
	text.type    = "text";
	text.body    = "We are **STING-R**.";
	snap.sections.push_back(text);

	const auto json   = admin::to_json(snap);
	const auto parsed = admin::page_from_json(json);
	REQUIRE(parsed.has_value());

	CHECK(parsed->page.slug == "frc");
	CHECK(parsed->page.title == "FRC");
	CHECK(parsed->page.meta_description == "Our FRC team.");
	CHECK(parsed->page.nav_order == 3);
	CHECK(parsed->page.published);
	REQUIRE(parsed->sections.size() == 2);
	CHECK(parsed->sections[0].type == "hero");
	CHECK(parsed->sections[0].asset_key == "logo.site");
	CHECK(parsed->sections[1].ordinal == 2);
	CHECK(parsed->sections[1].body == "We are **STING-R**.");
}

TEST_CASE("section order is preserved by ordinal, not by array position")
{
	admin::page_snapshot snap;
	snap.page.slug  = "media";
	snap.page.title = "Media";

	section_entry second;
	second.ordinal = 2;
	second.type    = "gallery";
	second.heading = "2024";
	snap.sections.push_back(second);

	section_entry first;
	first.ordinal = 1;
	first.type    = "text";
	first.heading = "Photos";
	snap.sections.push_back(first);

	// A revert writes these straight back, so a snapshot that lost the
	// ordering would silently reorder a page on restore — the one operation
	// whose entire promise is that nothing changes except going back.
	const auto parsed = admin::page_from_json(admin::to_json(snap));
	REQUIRE(parsed.has_value());
	REQUIRE(parsed->sections.size() == 2);
	CHECK(parsed->sections[0].ordinal == 1);
	CHECK(parsed->sections[0].type == "text");
	CHECK(parsed->sections[1].ordinal == 2);
	CHECK(parsed->sections[1].type == "gallery");
}

TEST_CASE("text with quotes, newlines and markup survives a round trip")
{
	admin::page_snapshot snap;
	snap.page.slug  = "home";
	snap.page.title = R"(He said "hello" & left)";

	section_entry s;
	s.ordinal = 1;
	s.type    = "text";
	// Markdown bodies contain newlines and backslashes routinely, and a page
	// title with an ampersand is ordinary editorial copy. A serialiser that
	// mangled either would corrupt content on the first save.
	s.body = "Line one\nLine two\n\n- item \"quoted\"\n- back\\slash";
	snap.sections.push_back(s);

	const auto parsed = admin::page_from_json(admin::to_json(snap));
	REQUIRE(parsed.has_value());
	CHECK(parsed->page.title == R"(He said "hello" & left)");
	REQUIRE(parsed->sections.size() == 1);
	CHECK(parsed->sections[0].body == "Line one\nLine two\n\n- item \"quoted\"\n- back\\slash");
}

TEST_CASE("robots, sponsors and events round-trip")
{
	robot_entry r;
	r.id             = 3;
	r.year           = 2019;
	r.name           = "Tim V2";
	r.slug           = "tim-v2-2019";
	r.season         = "Destination: Deep Space";
	r.description    = "NEEDS-INPUT: the live site does not publish a description.";
	r.specs          = "";
	r.awards         = "";
	r.hero_asset_key = "robot.tim-v2.hero";

	const auto robot = admin::robot_from_json(admin::to_json(r));
	REQUIRE(robot.has_value());
	CHECK(robot->year == 2019);
	CHECK(robot->slug == "tim-v2-2019");
	CHECK(robot->season == "Destination: Deep Space");
	// NEEDS-INPUT markers are content. A serialiser that dropped or
	// "cleaned" them would erase the record of what the team still owes.
	CHECK(robot->description.starts_with("NEEDS-INPUT"));
	CHECK(robot->specs.empty());

	sponsor_entry s;
	s.id             = 4;
	s.name           = "Example Foundation";
	s.tier           = "Foundations";
	s.url            = "https://example.org/give?a=1&b=2";
	s.logo_asset_key = "logo.example";
	s.sort_order     = 2;

	const auto sponsor = admin::sponsor_from_json(admin::to_json(s));
	REQUIRE(sponsor.has_value());
	CHECK(sponsor->tier == "Foundations");
	CHECK(sponsor->url == "https://example.org/give?a=1&b=2");
	CHECK(sponsor->sort_order == 2);

	event_entry e;
	e.id          = 5;
	e.title       = "Greater Kansas City Regional";
	e.starts_at   = Wt::WDateTime{Wt::WDate{2026, 3, 12}, Wt::WTime{8, 30}};
	e.ends_at     = Wt::WDateTime{Wt::WDate{2026, 3, 14}, Wt::WTime{17, 0}};
	e.location    = "Municipal Auditorium";
	e.description = "District event.";
	e.season      = 2026;
	e.kind        = "competition";

	const auto event = admin::event_from_json(admin::to_json(e));
	REQUIRE(event.has_value());
	CHECK(event->starts_at == e.starts_at);
	CHECK(event->ends_at == e.ends_at);
	CHECK(event->season == 2026);
	CHECK(event->kind == "competition");
}

TEST_CASE("an event with no end date round-trips as having none")
{
	// content/events.json is empty today and the live site had no future
	// events, so the first real event will be typed by hand — very likely
	// without an end time. An invalid WDateTime must stay invalid rather
	// than becoming the epoch, which would render as a 1970 date range.
	event_entry e;
	e.title     = "Build session";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 9, 1}, Wt::WTime{18, 0}};
	e.season    = 2027;

	const auto parsed = admin::event_from_json(admin::to_json(e));
	REQUIRE(parsed.has_value());
	CHECK(parsed->starts_at.isValid());
	CHECK_FALSE(parsed->ends_at.isValid());
}

TEST_CASE("malformed JSON yields nothing rather than a default entity")
{
	// A corrupted snapshot must not restore as an empty page — that would
	// blank a page's content and record the blanking as a successful revert.
	CHECK_FALSE(admin::page_from_json("not json at all").has_value());
	CHECK_FALSE(admin::page_from_json("").has_value());
	CHECK_FALSE(admin::robot_from_json("{").has_value());
	CHECK_FALSE(admin::event_from_json("[]").has_value());
}

TEST_CASE("entity kinds round-trip through their stored strings")
{
	for(const auto kind: {admin::entity_kind::page,
	                      admin::entity_kind::robot,
	                      admin::entity_kind::sponsor,
	                      admin::entity_kind::event})
	{
		const auto text = admin::to_string(kind);
		CHECK_FALSE(text.empty());

		const auto parsed = admin::entity_kind_from_string(text);
		REQUIRE(parsed.has_value());
		CHECK(*parsed == kind);
	}

	// Stored as text so the table is legible when read by hand, and an
	// unknown value is rejected rather than coerced — a coerced kind would
	// revert the wrong entity.
	CHECK_FALSE(admin::entity_kind_from_string("staff").has_value());
	CHECK_FALSE(admin::entity_kind_from_string("").has_value());
}
```

- [ ] **Step 2: Register the sources and the test executable**

No change to the top-level `CMakeLists.txt` is needed: it uses `file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS src/*.cpp)`, so a new source under `src/` is picked up automatically. Only `tests/CMakeLists.txt` names its targets explicitly.

Append to `tests/CMakeLists.txt`:

```cmake
# test_entity_snapshot — tier-1 entity <-> JSON, shared by revisions and
# export. No database and no widgets: the serialisation is the unit.
add_executable(test_entity_snapshot test_entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp)
target_include_directories(test_entity_snapshot PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_entity_snapshot PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_entity_snapshot)
```

`Wt::Wt` is needed for `Wt::Json` and `Wt::WDateTime`; `wtdbo` for the `Wt::Dbo::field` declarations the entity headers include.

- [ ] **Step 3: Run the test and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j && ./build/tests/test_entity_snapshot
```

Expected: compile error — `admin/entity_snapshot.hpp` does not exist.

- [ ] **Step 4: Write the header**

Create `src/admin/entity_snapshot.hpp`:

```cpp
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "content/event.hpp"
#include "content/page.hpp"
#include "content/robot.hpp"
#include "content/sponsor.hpp"

namespace admin
{
	// Which tier-1 entity a revision describes.
	//
	// Tier-2 is deliberately absent. A revision retains what a row used to
	// say, which for staff, alumni and media items means retaining a
	// person's name or photo caption after they have asked to be removed —
	// quietly breaking the guarantee README.md makes in as many words.
	// Tier-2 gets timestamped manifest backups instead (Part B).
	enum class entity_kind
	{
		page,
		robot,
		sponsor,
		event,
	};

	std::string_view           to_string(entity_kind kind);
	std::optional<entity_kind> entity_kind_from_string(std::string_view text);

	// A page and its sections as one unit. Reverting a section
	// independently of the page that orders it produces states that never
	// existed, so the snapshot is the pair.
	struct page_snapshot
	{
		page_entry                 page;
		std::vector<section_entry> sections;
	};

	// The same format seed_loader.cpp reads, so a snapshot and an exported
	// fixture are the same text.
	inline constexpr const char* datetime_format = "yyyy-MM-ddTHH:mm";

	std::string to_json(const page_snapshot& snap);
	std::string to_json(const robot_entry& e);
	std::string to_json(const sponsor_entry& e);
	std::string to_json(const event_entry& e);

	// nullopt for anything that does not parse. A corrupted snapshot must
	// not restore as a default-constructed entity: that would blank a page
	// and record the blanking as a successful revert.
	std::optional<page_snapshot> page_from_json(const std::string& text);
	std::optional<robot_entry>   robot_from_json(const std::string& text);
	std::optional<sponsor_entry> sponsor_from_json(const std::string& text);
	std::optional<event_entry>   event_from_json(const std::string& text);
} // namespace admin
```

- [ ] **Step 5: Write the implementation**

Create `src/admin/entity_snapshot.cpp` using `Wt::Json::Object`, `Wt::Json::Array`, `Wt::Json::serialize` and `Wt::Json::parse` — the same API `seed_loader.cpp` already uses, so the two agree on escaping and number handling without either having to know about the other.

Key points the tests pin:

```cpp
namespace
{
	// Mirrors seed_loader.cpp's readers. Kept private here rather than
	// shared with it: the seed loader tolerates absent keys because a
	// fixture is hand-written, and a snapshot is machine-written, but both
	// must survive the same text.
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

	// An absent or empty value stays an INVALID WDateTime rather than
	// becoming the epoch — an event with no end time is ordinary, and a
	// 1970 end date would render as a date range going backwards.
	Wt::WDateTime get_datetime(const Wt::Json::Object& obj, const char* name)
	{
		const auto text = get_string(obj, name);
		if(text.empty())
		{
			return {};
		}
		return Wt::WDateTime::fromString(text, admin::datetime_format);
	}

	std::string put_datetime(const Wt::WDateTime& value)
	{
		return value.isValid() ? value.toString(admin::datetime_format).toUTF8() : std::string{};
	}
} // namespace
```

`page_from_json` sorts the parsed sections by `ordinal` before returning, so the round-trip test's out-of-order input comes back ordered. Every `*_from_json` wraps `Wt::Json::parse` in a `try`/`catch(const std::exception&)` returning `std::nullopt`, and additionally returns `nullopt` when the parsed root is not an object with the expected key (`event_from_json("[]")` must fail, not yield a default event).

- [ ] **Step 6: Run the test and watch it pass**

```bash
cmake --build build -j && ./build/tests/test_entity_snapshot
```

Expected: PASS.

- [ ] **Step 7: Verify the tests can fail**

Remove the sort in `page_from_json`: `section order is preserved by ordinal, not by array position` must FAIL. Restore. Make `get_datetime` return `Wt::WDateTime::fromString(text, ...)` unconditionally, without the empty check: `an event with no end date round-trips as having none` must FAIL. Restore. Make `page_from_json` return a default `page_snapshot` on a parse exception instead of `nullopt`: `malformed JSON yields nothing rather than a default entity` must FAIL. Restore.

- [ ] **Step 8: Run the full suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src/admin/entity_snapshot.hpp src/admin/entity_snapshot.cpp \
        tests/test_entity_snapshot.cpp tests/CMakeLists.txt CMakeLists.txt
git commit -m "feat(admin): serialise tier-1 entities to the fixture JSON shape

Revisions and content export both need an entity as JSON, in a form the
seed loader can read back. Writing it twice is how the two would drift,
so it lands once, with no I/O, and is tested without a database.

A page snapshots with its sections as one unit, because reverting a
section independently of the page that orders it produces states that
never existed. Sections come back sorted by ordinal, so a revert cannot
silently reorder the page it was supposed to leave alone.

Two failure modes are pinned rather than assumed: a malformed snapshot
yields nullopt rather than a default entity — restoring one would blank a
page and record the blanking as a successful revert — and an absent
datetime stays invalid rather than becoming the epoch, since an event
with no end time is ordinary and 1970 would render as a backwards range.

entity_kind covers tier-1 only. Tier-2 gets manifest backups in Part B:
a revision retains what a row used to say, which for a staff or alumni
row means retaining a person's data after they asked to be removed."
```

---

## Task 7: The revision table

**Files:**
- Create: `src/admin/revision_db.hpp`, `src/admin/revision_db.cpp`
- Create: `tests/test_revision_db.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `admin::entity_kind`, `admin::page_snapshot`, `admin::to_json`, `admin::page_from_json` (Task 6); `content_db` writes (Task 5).
- Produces, in namespace `admin`:
  - `struct revision_entry { long long id; entity_kind kind; long long entity_id; int revision_no; std::string snapshot_json; long long actor_id; Wt::WDateTime created_at; std::string summary; }`
  - `class revision_db` with:
    - `explicit revision_db(const std::string& db_path)`
    - `long long record(entity_kind kind, long long entity_id, const std::string& snapshot_json, long long actor_id, const std::string& summary)`
    - `std::vector<revision_entry> history_for(entity_kind kind, long long entity_id)` — newest first
    - `std::vector<revision_entry> recent(int limit)` — newest first, across all kinds
    - `std::optional<revision_entry> find_revision(long long revision_id)`
    - `int schema_version()`

- [ ] **Step 1: Write the failing test**

Create `tests/test_revision_db.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "admin/revision_db.hpp"

TEST_CASE("revision numbers increase per entity, independently")
{
	admin::revision_db db{":memory:"};

	db.record(admin::entity_kind::page, 1, R"({"page":{}})", 10, "Edited FRC");
	db.record(admin::entity_kind::page, 1, R"({"page":{}})", 10, "Edited FRC again");
	db.record(admin::entity_kind::page, 2, R"({"page":{}})", 10, "Edited Media");

	const auto page_one = db.history_for(admin::entity_kind::page, 1);
	REQUIRE(page_one.size() == 2);
	// Newest first: the history screen's first row is the current state, and
	// a coach scanning for "what did I just break" reads downward.
	CHECK(page_one[0].revision_no == 2);
	CHECK(page_one[1].revision_no == 1);

	const auto page_two = db.history_for(admin::entity_kind::page, 2);
	REQUIRE(page_two.size() == 1);
	// Per-entity, not global: a page edited once is at revision 1 however
	// busy the rest of the site has been.
	CHECK(page_two[0].revision_no == 1);
}

TEST_CASE("the same entity id in two kinds keeps separate histories")
{
	admin::revision_db db{":memory:"};

	// Ids are per-table, so page 1 and robot 1 both exist and are unrelated.
	// A history keyed on the id alone would interleave them and offer a
	// revert that restored a robot's JSON into a page.
	db.record(admin::entity_kind::page, 1, R"({"page":{}})", 10, "Page edit");
	db.record(admin::entity_kind::robot, 1, R"({"robot":{}})", 10, "Robot edit");

	CHECK(db.history_for(admin::entity_kind::page, 1).size() == 1);
	CHECK(db.history_for(admin::entity_kind::robot, 1).size() == 1);
	CHECK(db.history_for(admin::entity_kind::page, 1)[0].summary == "Page edit");
}

TEST_CASE("a revision retains its snapshot, actor and summary verbatim")
{
	admin::revision_db db{":memory:"};

	const std::string snapshot = R"({"page":{"slug":"frc","title":"FRC"},"sections":[]})";
	const auto        id       = db.record(admin::entity_kind::page, 4, snapshot, 42, "Changed the title");

	const auto found = db.find_revision(id);
	REQUIRE(found.has_value());
	CHECK(found->kind == admin::entity_kind::page);
	CHECK(found->entity_id == 4);
	CHECK(found->snapshot_json == snapshot);
	// Actors are ids, never names, matching auth_event: a removed account
	// leaves revisions that say what happened without saying who it was.
	CHECK(found->actor_id == 42);
	CHECK(found->summary == "Changed the title");
	CHECK(found->created_at.isValid());
}

TEST_CASE("recent spans every kind, newest first")
{
	admin::revision_db db{":memory:"};

	db.record(admin::entity_kind::page, 1, "{}", 1, "One");
	db.record(admin::entity_kind::robot, 1, "{}", 1, "Two");
	db.record(admin::entity_kind::sponsor, 1, "{}", 1, "Three");
	db.record(admin::entity_kind::event, 1, "{}", 1, "Four");

	const auto recent = db.recent(3);
	REQUIRE(recent.size() == 3);
	CHECK(recent[0].summary == "Four");
	CHECK(recent[1].summary == "Three");
	CHECK(recent[2].summary == "Two");
}

TEST_CASE("history for an entity with no revisions is empty, not an error")
{
	admin::revision_db db{":memory:"};
	CHECK(db.history_for(admin::entity_kind::page, 999).empty());
	CHECK_FALSE(db.find_revision(999).has_value());
}

TEST_CASE("the revision domain is stamped at the migrator baseline")
{
	admin::revision_db db{":memory:"};
	// Same contract as every other domain: createTables() on a fresh
	// database, then the baseline stamp, so a later migration has somewhere
	// to start from. A domain left at 0 silently re-runs migration 1.
	CHECK(db.schema_version() == db::migrator::baseline_version);
}
```

- [ ] **Step 2: Register the sources and the test executable**

The top-level `CMakeLists.txt` globs `src/*.cpp`, so the new source needs no entry there.

Append to `tests/CMakeLists.txt`:

```cmake
# test_revision_db — content history: numbering, per-entity isolation, and
# the actor/summary fields the history screen reads.
add_executable(test_revision_db test_revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_revision_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_revision_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_revision_db)
```

- [ ] **Step 3: Run the test and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j && ./build/tests/test_revision_db
```

Expected: compile error — `admin/revision_db.hpp` does not exist.

- [ ] **Step 4: Write the header**

Create `src/admin/revision_db.hpp`:

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <optional>
#include <string>
#include <vector>

#include "db/migrator.hpp"
#include "entity_snapshot.hpp"

namespace admin
{
	struct revision_entry
	{
		long long     id{0};
		entity_kind   kind{entity_kind::page};
		long long     entity_id{0};
		int           revision_no{0};
		std::string   snapshot_json;
		// The user who saved it, by id only — never a name, matching
		// auth_event. A removed account leaves revisions that say what
		// happened without saying who it was.
		long long     actor_id{0};
		Wt::WDateTime created_at;
		std::string   summary;
	};

	struct revision_record
	{
		// Stored as text, like role and event_type: this table is read by
		// hand, and 'sponsor' is legible where 3 is not.
		std::string   entity_kind_name;
		long long     entity_id{0};
		int           revision_no{0};
		std::string   snapshot_json;
		long long     actor_id{0};
		Wt::WDateTime created_at;
		std::string   summary;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, entity_kind_name, "entity_kind");
			Wt::Dbo::field(a, entity_id, "entity_id");
			Wt::Dbo::field(a, revision_no, "revision_no");
			Wt::Dbo::field(a, snapshot_json, "snapshot_json");
			Wt::Dbo::field(a, actor_id, "actor_id");
			Wt::Dbo::field(a, created_at, "created_at");
			Wt::Dbo::field(a, summary, "summary");
		}
	};

	// The only class that touches content_revision.
	//
	// History is append-only. A revert does not delete anything: it writes a
	// NEW revision whose snapshot is the old content, so reverting a revert
	// is just another revert and nothing can remove history from the UI.
	class revision_db
	{
	public:
		explicit revision_db(const std::string& db_path);

		// Returns the new revision's id. revision_no is assigned per
		// (kind, entity_id) inside the same transaction as the insert, so
		// two concurrent saves cannot both claim the same number.
		long long record(entity_kind        kind,
		                 long long          entity_id,
		                 const std::string& snapshot_json,
		                 long long          actor_id,
		                 const std::string& summary);

		// Newest first.
		std::vector<revision_entry> history_for(entity_kind kind, long long entity_id);
		std::vector<revision_entry> recent(int limit);

		std::optional<revision_entry> find_revision(long long revision_id);

		int schema_version();

	private:
		Wt::Dbo::Session m_dbo;
	};
} // namespace admin
```

- [ ] **Step 5: Write the implementation**

Create `src/admin/revision_db.cpp` following `contact_db.cpp`'s constructor shape:

```cpp
	revision_db::revision_db(const std::string& db_path)
	{
		auto conn = std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path);
		m_dbo.setConnection(std::move(conn));
		m_dbo.mapClass<revision_record>("content_revision");

		// db::migrator::run calls createTables() itself on a brand-new
		// database and stamps the baseline. Calling createTables() here
		// first would hide that, leaving the domain permanently at version
		// 0 — see contact_db.
		db::migrator::run(m_dbo, "revision", {});
	}

	long long revision_db::record(entity_kind        kind,
	                              long long          entity_id,
	                              const std::string& snapshot_json,
	                              long long          actor_id,
	                              const std::string& summary)
	{
		Wt::Dbo::Transaction t{m_dbo};

		// Read the current maximum and insert inside ONE transaction. Two
		// admins saving the same page at the same instant would otherwise
		// both read the same number and write duplicate revision_no values,
		// which makes the history screen's ordering ambiguous and a revert
		// target unidentifiable.
		const std::string kind_name{to_string(kind)};
		const int         previous = m_dbo.query<int>("select coalesce(max(revision_no), 0) from content_revision")
		                       .where("entity_kind = ?")
		                       .bind(kind_name)
		                       .where("entity_id = ?")
		                       .bind(entity_id)
		                       .resultValue();

		auto row              = std::make_unique<revision_record>();
		row->entity_kind_name = kind_name;
		row->entity_id        = entity_id;
		row->revision_no      = previous + 1;
		row->snapshot_json    = snapshot_json;
		row->actor_id         = actor_id;
		row->created_at       = Wt::WDateTime::currentDateTime();
		row->summary          = summary;

		auto ptr = m_dbo.add(std::move(row));
		ptr.flush();
		const long long id = ptr.id();

		t.commit();
		return id;
	}
```

`history_for` orders by `"revision_no desc"`; `recent` orders by `"created_at desc, id desc"` with `.limit(limit)`. Both map `revision_record` to `revision_entry`, resolving `entity_kind_name` through `entity_kind_from_string` and **skipping any row whose kind does not parse** — an unrecognised kind is a corrupted row, and offering a revert from it would restore the wrong entity. Log such a row to `std::cerr` rather than dropping it silently.

- [ ] **Step 6: Run the test and watch it pass**

```bash
cmake --build build -j && ./build/tests/test_revision_db
```

Expected: PASS.

- [ ] **Step 7: Verify the tests can fail**

Change `record` to key `revision_no` on `entity_id` alone, dropping the `entity_kind` predicate: `the same entity id in two kinds keeps separate histories` must still pass, but `revision numbers increase per entity, independently` will FAIL once a robot and a page share an id — extend the first test with `db.record(admin::entity_kind::robot, 1, ...)` before running it to confirm. Restore. Then change `history_for` to order ascending: `revision numbers increase per entity, independently` must FAIL. Restore. Then call `createTables()` before `db::migrator::run`: `the revision domain is stamped at the migrator baseline` must FAIL. Restore.

- [ ] **Step 8: Run the full suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src/admin/revision_db.hpp src/admin/revision_db.cpp \
        tests/test_revision_db.cpp tests/CMakeLists.txt CMakeLists.txt
git commit -m "feat(admin): add append-only content revision history

Moving content authority off git-diffable fixtures gives up history,
attribution and revert. This table restores all three for tier-1.

History is append-only: a revert writes a NEW revision whose snapshot is
the old content, so reverting a revert is just another revert and nothing
in the UI can remove history. Actors are ids only, matching auth_event —
a removed account leaves revisions that say what happened without saying
who it was.

revision_no is assigned inside the same transaction as the insert and is
keyed on (kind, entity_id): ids are per-table, so page 1 and robot 1 both
exist, and a history keyed on the id alone would interleave them and
offer a revert that restored a robot's JSON into a page."
```

---

## Task 8: `/admin` routing and the shell

**Files:**
- Create: `src/admin/admin_routes.hpp`, `src/admin/admin_shell.hpp`, `src/admin/admin_shell.cpp`
- Create: `tests/test_admin_shell.cpp`
- Modify: `src/widgets/render_context.hpp`, `src/northtown_app.hpp`, `src/northtown_app.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `auth::capability::administer_site` (Task 1), `paths::admin_prefix` / `paths::admin_path` (Task 2), `admin::revision_db` (Task 7).
- Produces:
  - `admin::screen` — `enum class { dashboard, pages, robots, sponsors, events, media, inbox, history }`
  - `admin::screen_info` — `{ screen id; std::string_view path; std::string_view label; bool implemented; }`
  - `admin::admin_screens` — `std::array<screen_info, 8>`
  - `admin::find_screen(std::string_view path) -> const screen_info*`
  - `class admin_shell : public Wt::WContainerWidget` with `explicit admin_shell(screen active, const std::string& title)` and `Wt::WContainerWidget* body()`
  - `render_context::revisions` — a `admin::revision_db&` member
  - `northtown_app::try_admin_path(const std::string& path) -> bool`

- [ ] **Step 1: Write the failing test**

Create `tests/test_admin_shell.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <set>
#include <string>

#include "admin/admin_routes.hpp"
#include "admin/admin_shell.hpp"

namespace
{
	// Widgets need an application context to construct; without one the
	// process segfaults rather than failing a check. Same pattern as
	// tests/test_staff_section.cpp.
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}
} // namespace

TEST_CASE("every admin screen has a distinct path under the admin prefix")
{
	std::set<std::string> paths;
	for(const auto& screen: admin::admin_screens)
	{
		INFO("screen: " << screen.label);
		CHECK_FALSE(screen.label.empty());
		CHECK(screen.path.starts_with(paths::admin_path));
		CHECK(paths.insert(std::string{screen.path}).second);
	}
}

TEST_CASE("the dashboard is reachable at the bare admin path")
{
	const auto* const found = admin::find_screen(paths::admin_path);
	REQUIRE(found != nullptr);
	CHECK(found->id == admin::screen::dashboard);
}

TEST_CASE("an unknown admin path resolves to nothing")
{
	// Routing turns this into the site's 404, so a typo does not silently
	// render an empty admin frame that looks like a working screen.
	CHECK(admin::find_screen("/admin/nope") == nullptr);
	CHECK(admin::find_screen("/admin/pages/frc/../../etc") == nullptr);
	CHECK(admin::find_screen("/members") == nullptr);
}

TEST_CASE("the shell renders exactly one h1 and a nav landmark")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auto shell = std::make_unique<admin::admin_shell>(admin::screen::pages, "Pages");
	const auto html = render(*shell);

	// One h1 per page is a site-wide rule and an axe rule; the admin frame
	// owns it so no individual editor can forget or duplicate it.
	CHECK(html.find("<h1") != std::string::npos);
	CHECK(html.find("<h1") == html.rfind("<h1"));
	CHECK(html.find("Pages") != std::string::npos);

	// The sub-nav is a real landmark with an accessible name, so a screen
	// reader can distinguish it from the site nav in the same document.
	CHECK(html.find("<nav") != std::string::npos);
	CHECK(html.find("aria-label") != std::string::npos);
}

TEST_CASE("the active screen is marked with aria-current")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auto       shell = std::make_unique<admin::admin_shell>(admin::screen::events, "Events");
	const auto html  = render(*shell);

	// Colour alone must never carry meaning. aria-current is what tells a
	// non-visual user which screen they are on.
	CHECK(html.find("aria-current=\"page\"") != std::string::npos);
}

TEST_CASE("unimplemented screens are absent from the sub-nav")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auto       shell = std::make_unique<admin::admin_shell>(admin::screen::dashboard, "Admin");
	const auto html  = render(*shell);

	// Part B builds the media and inbox screens. Linking to them now would
	// give a coach two links that 404, which is worse than not offering
	// them: the table declares them so routing and Part B agree, and
	// `implemented` is what keeps them out of the UI until they exist.
	CHECK(html.find("/admin/pages") != std::string::npos);
	CHECK(html.find("/admin/history") != std::string::npos);
	CHECK(html.find("/admin/inbox") == std::string::npos);
	CHECK(html.find("/admin/media") == std::string::npos);
}
```

- [ ] **Step 2: Register sources and the test executable**

The top-level `CMakeLists.txt` globs `src/*.cpp`, so the new source needs no entry there.

Append to `tests/CMakeLists.txt`:

```cmake
# test_admin_shell — the admin frame's structure. A missing or duplicated h1
# is an axe failure, and the sub-nav's aria-current is the only non-visual
# signal of which screen is active.
add_executable(test_admin_shell test_admin_shell.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp)
target_include_directories(test_admin_shell PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_admin_shell PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo)
catch_discover_tests(test_admin_shell)
```

- [ ] **Step 3: Run the test and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j && ./build/tests/test_admin_shell
```

Expected: compile error — `admin/admin_routes.hpp` does not exist.

- [ ] **Step 4: Declare the screen table**

Create `src/admin/admin_routes.hpp`:

```cpp
#pragma once

#include <array>
#include <string_view>

#include "paths.hpp"

namespace admin
{
	enum class screen
	{
		dashboard,
		pages,
		robots,
		sponsors,
		events,
		media,
		inbox,
		history,
	};

	struct screen_info
	{
		screen           id;
		std::string_view path;
		std::string_view label;
		// False for screens Part B builds. They are declared here so
		// routing and Part B agree on their paths from the start, but a
		// sub-nav link to a screen that 404s is worse than no link, so the
		// shell filters on this.
		bool             implemented;
	};

	inline constexpr std::array<screen_info, 8> admin_screens{{
	  {screen::dashboard, "/admin", "Overview", true},
	  {screen::pages, "/admin/pages", "Pages", true},
	  {screen::robots, "/admin/robots", "Robots", true},
	  {screen::sponsors, "/admin/sponsors", "Sponsors", true},
	  {screen::events, "/admin/events", "Events", true},
	  {screen::history, "/admin/history", "History", true},
	  {screen::media, "/admin/media", "Media", false},
	  {screen::inbox, "/admin/inbox", "Inbox", false},
	}};

	// Exact match only. Editors that take an identifier (/admin/pages/frc)
	// match their list path as a prefix themselves; routing resolves the
	// list screen first, so a traversal-looking path resolves to nothing
	// and becomes the site's 404.
	constexpr const screen_info* find_screen(std::string_view path)
	{
		for(const auto& info: admin_screens)
		{
			if(info.path == path)
			{
				return &info;
			}
		}
		return nullptr;
	}
} // namespace admin
```

- [ ] **Step 5: Write the shell**

Create `src/admin/admin_shell.{hpp,cpp}`. The shell renders, in order: an `<h1>` carrying the screen title, a `<nav aria-label="Admin sections">` of links to every `implemented` screen with `aria-current="page"` on the active one, and an empty `<div>` returned by `body()` that each screen fills.

Every `Wt::WText` is constructed with `Wt::TextFormat::Plain` or has `setTextFormat` called before `setText` — the ordering hazard `form_field.hpp` documents.

- [ ] **Step 6: Give `render_context` the revision database**

In `src/widgets/render_context.hpp`, add `#include "admin/revision_db.hpp"` and a member **immediately after `session`** — Tasks 9 and 12 aggregate-initialise this struct positionally, in the order `content, media, contact_store, contact_limiter, users, session, revisions, login_ip_limiter, login_username_limiter, source_ip, on_signed_in, on_signed_out`, so the position is load-bearing:

```cpp
	// Content history. Editors record a snapshot on every save; the history
	// screen reads it. Bundled here for the reason the struct exists —
	// sub-project 3 adds a dependency without another signature change
	// across every renderer.
	admin::revision_db& revisions;
```

In `src/northtown_app.hpp`, add `std::unique_ptr<admin::revision_db> m_revisions;` and declare `bool try_admin_path(const std::string& path);`. Construct `m_revisions` alongside the other databases and pass it in `make_render_context()`.

- [ ] **Step 7: Dispatch `/admin`**

In `src/northtown_app.cpp`, add `try_admin_path` to `handle_path` **after** `try_claim_path` and before `try_robot_path`:

```cpp
	if(try_admin_path(path))
	{
		return;
	}
```

And implement it:

```cpp
bool northtown_app::try_admin_path(const std::string& path)
{
	if(path != paths::admin_path && !path.starts_with(paths::admin_prefix))
	{
		return false;
	}

	// A viewer without the capability gets the site's 404 — not a 403, and
	// not a sign-in prompt. Both of those disclose that the surface exists,
	// and the claim page already establishes that this site answers
	// "you may not know" with one indistinguishable response.
	//
	// Returning true rather than false matters: falling through would let a
	// page slugged "admin" answer instead, and seed_loader.cpp reserves that
	// slug precisely so no such page can exist.
	if(!auth::can(m_session.capabilities, auth::capability::administer_site))
	{
		show_not_found();
		return true;
	}

	auto ctx = make_render_context();
	if(auto screen = admin::render_admin_screen(path, ctx); screen)
	{
		m_shell->content()->addWidget(std::move(screen));
		m_shell->set_active("");
		return true;
	}

	show_not_found();
	return true;
}
```

`admin::render_admin_screen(const std::string& path, const render_context& ctx)` is declared in `admin_shell.hpp` and, for this task, returns the dashboard for `/admin` and `nullptr` for everything else. Tasks 10–13 add the remaining screens to it. This keeps routing in one place instead of spreading path parsing through every editor.

- [ ] **Step 8: Run the tests and watch them pass**

```bash
cmake --build build -j && ./build/tests/test_admin_shell
```

Expected: PASS.

- [ ] **Step 9: Verify the tests can fail**

Set `implemented` to `true` on the media and inbox rows: `unimplemented screens are absent from the sub-nav` must FAIL. Restore. Remove the `aria-current` attribute from the active link: `the active screen is marked with aria-current` must FAIL. Restore. Change `find_screen` to match by prefix instead of exact equality: `an unknown admin path resolves to nothing` must FAIL. Restore.

- [ ] **Step 10: Verify the gate by hand**

```bash
mkdir -p /tmp/ntr-dev && cp -r content /tmp/ntr-dev/content
./build/northtown --approot /tmp/ntr-dev --create-admin coach1
./build/northtown --approot /tmp/ntr-dev \
  --docroot "build/resources;/css,/js,/fonts,/wt-resources" \
  --media-dir media --http-address 127.0.0.1 --http-port 9110 \
  --config wt_config.template.xml
```

Visit `/admin` signed out — expect the 404 page, not a sign-in prompt. Claim the printed link, sign in at `/members`, revisit `/admin` — expect the dashboard with its sub-nav.

- [ ] **Step 11: Run the full suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src/admin/admin_routes.hpp src/admin/admin_shell.hpp src/admin/admin_shell.cpp \
        src/widgets/render_context.hpp src/northtown_app.hpp src/northtown_app.cpp \
        tests/test_admin_shell.cpp tests/CMakeLists.txt CMakeLists.txt
git commit -m "feat(admin): add the /admin route tree and its shell

/admin is code-owned rather than a tier-1 page: the surface is large,
needs its own sub-navigation, and has no business in the public nav
model. Routing resolves it in one place so no editor parses paths itself.

A viewer without administer_site gets the site's 404 — not a 403 and not
a sign-in prompt, both of which disclose that the surface exists. The
claim page already establishes that this site answers 'you may not know'
with one indistinguishable response. try_admin_path returns true even
when refusing, because falling through would let a page slugged 'admin'
answer instead; the reserved-slug table is what stops that page existing,
and this is the second half of the same guarantee.

The screen table declares the media and inbox screens Part B builds, so
both halves agree on their paths from the start, but marks them
unimplemented — a sub-nav link that 404s is worse than no link."
```

---

## Task 9: Administrators can preview unpublished pages

Unpublished pages 404 for everyone today, which is what lets `/contact`, `/schedule` and `/alumni` ship dark. An editor who cannot see a page before publishing it is editing blind.

**Files:**
- Modify: `src/northtown_app.cpp:101-108`
- Modify: `src/pages/content_page.hpp`, `src/pages/content_page.cpp`
- Test: `e2e/specs/admin.spec.ts` (Task 15), `tests/test_admin_shell.cpp`

**Interfaces:**
- Consumes: `auth::capability::administer_site` (Task 1).
- Produces: `content_page(const page_entry& page, const render_context& ctx, bool show_unpublished_banner)` — the third parameter defaults to `false`, so every existing call site is unchanged.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_admin_shell.cpp`:

```cpp
#include "pages/content_page.hpp"
#include "widgets/render_context.hpp"

TEST_CASE("an unpublished page previewed by an administrator says so")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db            content{":memory:"};
	media_db              media{":memory:"};
	contact_db            contact{":memory:"};
	auth::user_db         users{":memory:"};
	admin::revision_db    revisions{":memory:"};
	contact::rate_limiter contact_limiter{5, std::chrono::minutes{10}};
	contact::rate_limiter ip_limiter{20, std::chrono::minutes{10}};
	contact::rate_limiter name_limiter{5, std::chrono::minutes{10}};
	auth::session_data    session;

	page_entry page;
	page.slug      = "alumni";
	page.title     = "Alumni";
	page.published = false;
	page.id        = content.add_page(page);

	const render_context ctx{content,     media,       contact,    contact_limiter, users,
	                         session,     revisions,   ip_limiter, name_limiter,    "127.0.0.1",
	                         nullptr,     nullptr};

	std::stringstream banner_out;
	content_page      with_banner{page, ctx, true};
	with_banner.htmlText(banner_out);

	// The banner is text, not a colour or a border. A previewing coach who
	// cannot tell a draft from the live page will publish the wrong thing.
	CHECK(banner_out.str().find("Not published") != std::string::npos);

	std::stringstream plain_out;
	content_page      without_banner{page, ctx, false};
	without_banner.htmlText(plain_out);
	CHECK(plain_out.str().find("Not published") == std::string::npos);

	// One h1 either way: the banner must not introduce a second heading, and
	// it must not be one itself.
	const auto html = banner_out.str();
	CHECK(html.find("<h1") == html.rfind("<h1"));
}
```

Add the corresponding includes to the test file's header block.

- [ ] **Step 2: Run the test and watch it fail**

```bash
cmake --build build -j && ./build/tests/test_admin_shell
```

Expected: compile error — `content_page` takes two arguments.

- [ ] **Step 3: Add the banner**

In `src/pages/content_page.hpp`, add the third parameter with a default:

```cpp
	// show_unpublished_banner marks a draft being previewed by someone
	// holding administer_site. Defaulted so every existing call site is
	// unchanged, and so forgetting it fails closed — toward not showing a
	// banner on a live page rather than toward leaking a draft.
	content_page(const page_entry& page, const render_context& ctx, bool show_unpublished_banner = false);
```

In `src/pages/content_page.cpp`, emit the banner *before* the `<h1>`, as a `<p>` with a style class, using `Wt::TextFormat::Plain`:

```cpp
	if(show_unpublished_banner)
	{
		auto* const banner =
		  addNew<Wt::WText>("Not published — only administrators can see this page.", Wt::TextFormat::Plain);
		banner->setInline(false);
		banner->setStyleClass("draft-banner");
	}
```

Not a heading: the page already owns exactly one `<h1>`, and a banner promoted to a heading would put an `<h2>` above the `<h1>` and break heading order.

- [ ] **Step 4: Let routing reach an unpublished page**

In `src/northtown_app.cpp`, replace the published check in `handle_path`:

```cpp
	const auto page = m_content->find_page(slug);
	if(!page.has_value())
	{
		show_not_found();
		return;
	}

	// An unpublished page stays unreachable for everyone else — that is what
	// lets /contact, /schedule and /alumni ship dark, and the e2e suite
	// asserts it anonymously. Someone holding administer_site sees it with a
	// banner instead, because an editor who cannot look at a page before
	// publishing it is editing blind.
	const bool may_preview = auth::can(m_session.capabilities, auth::capability::administer_site);
	if(!page->published && !may_preview)
	{
		show_not_found();
		return;
	}
```

And in `show_page`, pass `!page.published` as the banner flag.

- [ ] **Step 5: Run the tests and watch them pass**

```bash
cmake --build build -j && ctest --test-dir build --output-on-failure
```

Expected: PASS, including `test_nav_model` — previewing must not put an unpublished page into the navigation, which is built from `published` rows only and is unchanged by this task.

- [ ] **Step 6: Verify the tests can fail**

Drop the `!page->published &&` condition so administrators see no banner: `an unpublished page previewed by an administrator says so` must FAIL. Restore. Then remove `&& !may_preview` so unpublished pages 404 for everyone again — the e2e assertion added in Task 15 must FAIL. Note this and confirm it there.

- [ ] **Step 7: Commit**

```bash
git add src/northtown_app.cpp src/pages/content_page.hpp src/pages/content_page.cpp tests/test_admin_shell.cpp
git commit -m "feat(admin): let administrators preview unpublished pages

An editor who cannot see a page before publishing it is editing blind,
and /contact, /schedule and /alumni all ship unpublished today.

The bypass is narrow. Only administer_site sees the page, it renders at
its normal slug with a text banner rather than a colour cue, and the
banner is a <p> not a heading — promoting it would put an h2 above the
page's only h1 and break heading order. Navigation is untouched: it is
built from published rows and stays that way.

The e2e assertion that unpublished routes 404 runs anonymous, so it stays
valid; Task 15 adds the signed-in case so the bypass is tested rather
than assumed."
```

---

## Task 10: The page editor

The largest screen in this plan. It lists pages, edits one page's own fields, and edits its sections inline — with the fields each section type actually uses, driven by the registry from Task 4.

**Files:**
- Create: `src/admin/page_editor.hpp`, `src/admin/page_editor.cpp`
- Create: `tests/test_page_editor.cpp`
- Modify: `src/admin/admin_shell.cpp` (add the screens to `render_admin_screen`)
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `content::section_types`, `content::uses_field`, `content::sponsor_tiers` (Task 4); `content_db` writes (Task 5); `admin::to_json`, `admin::page_snapshot` (Task 6); `admin::revision_db::record` (Task 7); `admin::admin_shell` (Task 8); `add_form_field`, `add_error_summary`, `add_live_region`, `set_field_error`, `clear_field_error` (`widgets/form_field.hpp`).
- Produces:
  - `std::unique_ptr<Wt::WWidget> admin::make_page_list(const render_context& ctx)`
  - `std::unique_ptr<Wt::WWidget> admin::make_page_editor(const std::string& slug, const render_context& ctx)` — null when no page has that slug
  - `std::string admin::describe_page_change(const page_snapshot& before, const page_snapshot& after)` — the revision summary

- [ ] **Step 1: Write the failing test**

Create `tests/admin_test_fixture.hpp` holding the shared fixture, and `tests/test_page_editor.cpp` using it.

The fixture lives in its own header rather than being copied into each test file: Task 12 needs the identical setup, Part B's inbox and tier-2 editor tests will need it again, and it is ~40 lines of database construction rather than something small enough to duplicate honestly.

`tests/admin_test_fixture.hpp`:

```cpp
#include <catch2/catch_test_macros.hpp>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <chrono>
#include <memory>
#include <sstream>
#include <string>

#include "admin/entity_snapshot.hpp"
#include "admin/page_editor.hpp"
#include "admin/revision_db.hpp"
#include "widgets/render_context.hpp"

namespace
{
	// Every database in one place so a test can name only what it cares
	// about. Held by value in the fixture, so each test gets fresh
	// :memory: databases with no cross-test leakage.
	struct editor_fixture
	{
		content_db            content{":memory:"};
		media_db              media{":memory:"};
		contact_db            contact{":memory:"};
		auth::user_db         users{":memory:"};
		admin::revision_db    revisions{":memory:"};
		contact::rate_limiter contact_limiter{5, std::chrono::minutes{10}};
		contact::rate_limiter ip_limiter{20, std::chrono::minutes{10}};
		contact::rate_limiter name_limiter{5, std::chrono::minutes{10}};
		auth::session_data    session;

		render_context context()
		{
			return render_context{content,    media,      contact,    contact_limiter, users,
			                      session,    revisions,  ip_limiter, name_limiter,    "127.0.0.1",
			                      nullptr,    nullptr};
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
	};

	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}
} // namespace

TEST_CASE("the page list shows published state as text, not colour")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	fx.add_page("home", true);
	fx.add_page("alumni", false);

	auto       ctx  = fx.context();
	auto       list = admin::make_page_list(ctx);
	const auto html = render(*list);

	CHECK(html.find("home") != std::string::npos);
	CHECK(html.find("alumni") != std::string::npos);
	// "Published"/"Draft" in words. A green dot alone fails WCAG 1.4.1 and
	// is invisible to a screen reader.
	CHECK(html.find("Draft") != std::string::npos);
	CHECK(html.find("Published") != std::string::npos);
}

TEST_CASE("the editor shows a body field for authored types only")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page = fx.add_page("frc", true);
	fx.add_section(page, 1, "text");
	fx.add_section(page, 2, "staff");

	auto       ctx  = fx.context();
	auto       ed   = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The text section gets a body field; the staff section does not,
	// because staff renders from the media store and has nothing in
	// Section.body. Offering the field would invite a coach to type copy
	// that appears nowhere.
	CHECK(html.find("section-1-body") != std::string::npos);
	CHECK(html.find("section-2-body") == std::string::npos);
}

TEST_CASE("a gallery section labels its asset_key field as an album")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page = fx.add_page("media", true);
	fx.add_section(page, 1, "gallery");
	fx.add_section(page, 2, "hero");

	auto       ctx  = fx.context();
	auto       ed   = admin::make_page_editor("media", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The one column overload in the model: render_gallery hands
	// section.asset_key to media_db::load_album. Labelling it "Asset key"
	// would be actively misleading, and typing a real asset key into it
	// yields an empty gallery with no error at all.
	CHECK(html.find("Album") != std::string::npos);
	CHECK(html.find("Asset key") != std::string::npos);
}

TEST_CASE("the editor offers every registered section type")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page = fx.add_page("frc", true);
	fx.add_section(page, 1, "text");

	auto       ctx  = fx.context();
	auto       ed   = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// Driven from the registry, so a type added there appears here without
	// touching this file — which is the point of having a registry.
	for(const auto& info: content::section_types)
	{
		INFO("type label: " << info.label);
		CHECK(html.find(std::string{info.label}) != std::string::npos);
	}
}

TEST_CASE("an unknown slug yields no editor")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	auto           ctx = fx.context();

	// Routing turns null into the site's 404 rather than an empty frame.
	CHECK(admin::make_page_editor("no-such-page", ctx) == nullptr);
}

TEST_CASE("a page title containing markup is stored and rendered as text")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	page_entry     p;
	p.slug      = "frc";
	p.title     = "<script>alert(1)</script>Robotics";
	p.nav_label = "FRC";
	p.published = true;
	p.id        = fx.content.add_page(p);

	auto       ctx  = fx.context();
	auto       ed   = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// WText sanitises inside setText() against whatever format is current
	// at that instant, so setText()-then-setTextFormat(Plain) silently drops
	// flagged content from the STORED string. This branch's predecessor
	// shipped that ordering four times. The title survives intact and
	// escaped.
	CHECK(html.find("&lt;script&gt;") != std::string::npos);
	CHECK(html.find("<script>alert(1)</script>") == std::string::npos);

	const auto reloaded = fx.content.find_page_by_id(p.id);
	REQUIRE(reloaded.has_value());
	CHECK(reloaded->title == "<script>alert(1)</script>Robotics");
}

TEST_CASE("a change summary names what actually changed")
{
	admin::page_snapshot before;
	before.page.slug      = "frc";
	before.page.title     = "FRC";
	before.page.published = false;

	admin::page_snapshot after = before;
	after.page.title           = "FRC Team 5098";
	after.page.published       = true;

	// The history screen is only useful if a row says what happened. "Edited
	// page" on every row is a log, not a history.
	const auto summary = admin::describe_page_change(before, after);
	CHECK(summary.find("title") != std::string::npos);
	CHECK(summary.find("published") != std::string::npos);

	// An unchanged snapshot still produces a non-empty summary rather than
	// an empty cell — a save that changed nothing is worth seeing.
	CHECK_FALSE(admin::describe_page_change(before, before).empty());
}
```

- [ ] **Step 2: Register sources and the test executable**

The top-level `CMakeLists.txt` globs `src/*.cpp`. Append to `tests/CMakeLists.txt`, which does not glob:

```cmake
# test_page_editor — which fields render for which section type, and that
# person-typed text survives WText's format-before-text ordering.
add_executable(test_page_editor test_page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_page_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_page_editor PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_page_editor)
```

- [ ] **Step 3: Run the test and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j && ./build/tests/test_page_editor
```

Expected: compile error — `admin/page_editor.hpp` does not exist.

- [ ] **Step 4: Write the page list**

`make_page_list` renders an `admin_shell` for `screen::pages` containing a table of every page from `ctx.content.load_pages(false)`, each row carrying the slug, title, nav order, the word `Published` or `Draft`, and a link to `/admin/pages/<slug>`. A "New page" control creates a page with a generated slug and opens its editor.

The slug field validates against `paths::reserved_slugs()` on save and refuses with a field-level message naming the prefix — the same check the seed loader applies at seed time, applied here because the CMS is now the other way a slug can be set.

- [ ] **Step 5: Write the page editor**

`make_page_editor` renders an `admin_shell` for `screen::pages` containing:

- The page's own fields — slug, title, nav label, meta description, nav order, published — each through `add_form_field()`.
- One block per section, ordered by ordinal, each with: an ordinal field, a type picker over `content::section_types` (labels from the registry), and then only the fields `content::uses_field()` reports for the selected type. The `asset_key` field's label and help text come from `info.asset_key_label` and `info.asset_key_help`, which is what makes a gallery's field read "Album".
- Per-section Delete and per-page Delete, both POST.
- A Save control.

Field ids follow `section-<ordinal>-<field>` so the test can assert presence, and so each `<label for>` has a stable target.

On save: load the current state into a `page_snapshot`, apply the form values, write through `ctx.content.update_page` / `update_section`, call `renumber_sections`, then record a revision:

```cpp
	// Snapshot the state BEFORE the write. A revision records what the page
	// used to be, so reverting to it restores that state; snapshotting after
	// would make every revision a copy of the thing it is supposed to undo.
	const auto summary = describe_page_change(before, after);
	ctx.revisions.record(entity_kind::page, page.id, to_json(before), ctx.session.user_id, summary);
```

- [ ] **Step 6: Wire the screens into routing**

In `src/admin/admin_shell.cpp`, extend `render_admin_screen`:

```cpp
	if(path == "/admin/pages")
	{
		return make_page_list(ctx);
	}
	if(path.starts_with("/admin/pages/"))
	{
		// The remainder is a slug, not a path: a slug containing '/' cannot
		// exist (slugify strips it), so anything with a further separator is
		// a probe and resolves to nullptr — which routing turns into a 404.
		const std::string slug = path.substr(std::string_view{"/admin/pages/"}.size());
		if(slug.empty() || slug.find('/') != std::string::npos)
		{
			return nullptr;
		}
		return make_page_editor(slug, ctx);
	}
```

- [ ] **Step 7: Run the tests and watch them pass**

```bash
cmake --build build -j && ./build/tests/test_page_editor
```

Expected: PASS.

- [ ] **Step 8: Verify the tests can fail**

Render the body field unconditionally instead of consulting `uses_field`: `the editor shows a body field for authored types only` must FAIL. Restore. Hardcode the asset-key label to `"Asset key"`: `a gallery section labels its asset_key field as an album` must FAIL. Restore. Change the title `WText` to call `setText()` before `setTextFormat(Plain)`: `a page title containing markup is stored and rendered as text` must FAIL. Restore. Make `describe_page_change` return a constant string: `a change summary names what actually changed` must FAIL. Restore.

- [ ] **Step 9: Run the full suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src/admin/page_editor.hpp src/admin/page_editor.cpp src/admin/admin_shell.cpp \
        tests/test_page_editor.cpp tests/CMakeLists.txt CMakeLists.txt
git commit -m "feat(admin): edit pages and their sections

The editor renders only the fields a section type actually uses, from the
registry rather than a hardcoded list — a staff section gets no body
field, because staff renders from the media store and copy typed there
would appear nowhere. A gallery's asset_key field is labelled 'Album',
which is what that column means to render_gallery.

Snapshots are taken BEFORE the write. A revision records what the page
used to be, so reverting to it restores that state; snapshotting after
would make every revision a copy of the thing it is meant to undo.

The slug field re-runs the reserved-prefix check the seed loader applies
at seed time. The CMS is now the other way a slug can be set, and a page
slugged 'admin' or 'asset' is unreachable however it got there.

Page titles are person-typed text, so the WText format-before-text
ordering is pinned with an actual <script> tag — the ordering this
project's predecessor shipped wrong four times."
```

---

## Task 11: History and revert

**Files:**
- Create: `src/admin/history_view.hpp`, `src/admin/history_view.cpp`
- Modify: `src/admin/revision_db.hpp`, `src/admin/revision_db.cpp` (add `apply_revision`)
- Modify: `src/admin/admin_shell.cpp`, `tests/test_revision_db.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: everything from Tasks 5–8.
- Produces:
  - `std::unique_ptr<Wt::WWidget> admin::make_history_view(const render_context& ctx)`
  - `bool admin::revert_to(long long revision_id, content_db& content, revision_db& revisions, long long actor_id)` — declared in `history_view.hpp`, since it needs `content_db` and `revision_db` both and belongs to neither

- [ ] **Step 1: Write the failing test**

Append to `tests/test_revision_db.cpp`:

```cpp
#include "admin/history_view.hpp"
#include "content/content_db.hpp"

TEST_CASE("reverting restores the earlier content and appends a new revision")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug      = "frc";
	p.title     = "Original title";
	p.published = false;
	p.id        = content.add_page(p);

	section_entry s;
	s.page_id = p.id;
	s.ordinal = 1;
	s.type    = "text";
	s.body    = "Original body.";
	s.id      = content.add_section(s);

	// Snapshot the original, then change it — the order a save uses.
	admin::page_snapshot before;
	before.page     = *content.find_page_by_id(p.id);
	before.sections = content.load_sections(p.id);
	const auto rev  = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "First edit");

	auto edited = *content.find_page_by_id(p.id);
	edited.title     = "Changed title";
	edited.published = true;
	content.update_page(edited);

	auto edited_section = content.load_sections(p.id)[0];
	edited_section.body = "Changed body.";
	content.update_section(edited_section);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));

	const auto restored = content.find_page_by_id(p.id);
	REQUIRE(restored.has_value());
	CHECK(restored->title == "Original title");
	CHECK_FALSE(restored->published);
	CHECK(content.load_sections(p.id)[0].body == "Original body.");

	// Append-only: the revert did not delete the revision it restored, and
	// it recorded one of its own, so reverting a revert is just another
	// revert.
	const auto history = revisions.history_for(admin::entity_kind::page, p.id);
	REQUIRE(history.size() == 2);
	CHECK(history[0].revision_no == 2);
	CHECK(history[0].summary.find("Revert") != std::string::npos);
}

TEST_CASE("reverting a page restores its section set, not just their fields")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "media";
	p.title = "Media";
	p.id    = content.add_page(p);

	section_entry first;
	first.page_id = p.id;
	first.ordinal = 1;
	first.type    = "text";
	content.add_section(first);

	admin::page_snapshot before;
	before.page     = *content.find_page_by_id(p.id);
	before.sections = content.load_sections(p.id);
	const auto rev  = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "Before");

	// Add a section after the snapshot. A revert that only rewrote existing
	// rows would leave this one behind — the page would come back with
	// content the revision never contained.
	section_entry added;
	added.page_id = p.id;
	added.ordinal = 2;
	added.type    = "gallery";
	content.add_section(added);
	REQUIRE(content.load_sections(p.id).size() == 2);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));
	const auto sections = content.load_sections(p.id);
	REQUIRE(sections.size() == 1);
	CHECK(sections[0].type == "text");
	CHECK(sections[0].ordinal == 1);
}

TEST_CASE("reverting to an unknown or corrupt revision changes nothing")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "Kept";
	p.id    = content.add_page(p);

	CHECK_FALSE(admin::revert_to(9999, content, revisions, 7));

	// A snapshot that does not parse must not restore as an empty page —
	// that would blank the page and record the blanking as a success.
	const auto corrupt = revisions.record(admin::entity_kind::page, p.id, "{not json", 7, "Corrupt");
	CHECK_FALSE(admin::revert_to(corrupt, content, revisions, 7));

	CHECK(content.find_page_by_id(p.id)->title == "Kept");
	// The failed reverts appended nothing.
	CHECK(revisions.history_for(admin::entity_kind::page, p.id).size() == 1);
}
```

- [ ] **Step 2: Run the test and watch it fail**

```bash
cmake --build build -j && ./build/tests/test_revision_db
```

Expected: compile error — `admin/history_view.hpp` does not exist. Add `src/admin/history_view.cpp` and `src/content/content_db.cpp` to `test_revision_db`'s source list in `tests/CMakeLists.txt` first.

- [ ] **Step 3: Implement `revert_to`**

In `src/admin/history_view.cpp`:

```cpp
	bool revert_to(long long revision_id, content_db& content, revision_db& revisions, long long actor_id)
	{
		const auto revision = revisions.find_revision(revision_id);
		if(!revision.has_value())
		{
			return false;
		}

		if(revision->kind != entity_kind::page)
		{
			return revert_simple_entity(*revision, content, revisions, actor_id);
		}

		const auto snapshot = page_from_json(revision->snapshot_json);
		if(!snapshot.has_value())
		{
			// A snapshot that does not parse is a corrupted row. Restoring a
			// default-constructed page would blank the page AND record the
			// blanking as a successful revert, which is the one outcome
			// history exists to make impossible.
			std::cerr << "admin: revision " << revision_id << " has an unreadable snapshot; revert refused\n";
			return false;
		}

		// Snapshot the CURRENT state first, so the revert is itself
		// revertible before anything is overwritten.
		page_snapshot current;
		const auto    live = content.find_page_by_id(revision->entity_id);
		if(!live.has_value())
		{
			return false;
		}
		current.page     = *live;
		current.sections = content.load_sections(revision->entity_id);
		revisions.record(entity_kind::page,
		                 revision->entity_id,
		                 to_json(current),
		                 actor_id,
		                 "Revert to revision " + std::to_string(revision->revision_no));

		auto restored = snapshot->page;
		restored.id   = revision->entity_id;
		content.update_page(restored);

		// The section SET is restored, not just each section's fields: a
		// section added after the snapshot must go, or the page comes back
		// carrying content the revision never contained.
		for(const auto& existing: content.load_sections(revision->entity_id))
		{
			content.delete_section(existing.id);
		}
		for(auto section: snapshot->sections)
		{
			section.page_id = revision->entity_id;
			content.add_section(section);
		}
		content.renumber_sections(revision->entity_id);

		return true;
	}
```

`revert_simple_entity` does the equivalent for robots, sponsors and events: parse, snapshot current, `update_*`, return false if the entity is gone or the JSON does not parse.

- [ ] **Step 4: Write the history screen**

`make_history_view` renders an `admin_shell` for `screen::history` containing `ctx.revisions.recent(100)` as a table: when, what kind and which entity, the summary, the actor's display name resolved through `ctx.users.find_user_by_id()` — falling back to `"(deleted user)"` when the id no longer resolves — and a **Revert** button per row, POST.

Register `/admin/history` in `render_admin_screen`.

- [ ] **Step 5: Run the tests and watch them pass**

```bash
cmake --build build -j && ./build/tests/test_revision_db
```

Expected: PASS.

- [ ] **Step 6: Verify the tests can fail**

Remove the section-deletion loop so a revert only rewrites existing rows: `reverting a page restores its section set, not just their fields` must FAIL. Restore. Make `revert_to` construct a default `page_snapshot` when parsing fails: `reverting to an unknown or corrupt revision changes nothing` must FAIL. Restore. Remove the `revisions.record` of the current state: `reverting restores the earlier content and appends a new revision` must FAIL. Restore.

- [ ] **Step 7: Run the full suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src/admin/history_view.hpp src/admin/history_view.cpp src/admin/admin_shell.cpp \
        tests/test_revision_db.cpp tests/CMakeLists.txt CMakeLists.txt
git commit -m "feat(admin): show content history and revert from it

A revert snapshots the current state before overwriting anything, so it
is itself revertible, and it appends rather than deleting — reverting a
revert is just another revert.

Restoring a page restores its section SET, not merely each section's
fields. A section added after the snapshot has to go, or the page comes
back carrying content the revision never contained, which would make the
history screen lie about what it restored.

An unreadable snapshot refuses. Restoring a default-constructed page
would blank the page and record the blanking as a successful revert,
which is the one outcome history exists to make impossible.

Actors resolve to '(deleted user)' when the id no longer exists, matching
how auth_event already renders a removed account."
```

---

## Task 12: The robot, sponsor and event editors

Three smaller editors following the page editor's shape. They share the list-then-form pattern but not a generic engine — each fits its entity, which is the whole reason this plan chose hand-written editors.

**Files:**
- Create: `src/admin/robot_editor.{hpp,cpp}`, `src/admin/sponsor_editor.{hpp,cpp}`, `src/admin/event_editor.{hpp,cpp}`
- Create: `tests/test_entity_editors.cpp`
- Modify: `src/admin/admin_shell.cpp`, `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: Tasks 4–8, plus `admin::describe_page_change`'s siblings.
- Produces, each returning null for an unknown id:
  - `admin::make_robot_list(const render_context&)`, `admin::make_robot_editor(long long id, const render_context&)`
  - `admin::make_sponsor_list(const render_context&)`, `admin::make_sponsor_editor(long long id, const render_context&)`
  - `admin::make_event_list(const render_context&)`, `admin::make_event_editor(long long id, const render_context&)`

- [ ] **Step 1: Write the failing test**

Create `tests/test_entity_editors.cpp`, including `admin_test_fixture.hpp` from Task 10 for `editor_fixture` and `render`:

```cpp
TEST_CASE("the sponsor editor offers a tier picker, not a free-text field")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	sponsor_entry  s;
	s.name = "Example Foundation";
	s.tier = "Foundations";
	s.id   = fx.content.add_sponsor(s);

	auto       ctx = fx.context();
	auto       ed  = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// sponsors_section.cpp renders exactly three tiers and a sponsor whose
	// tier matches none of them renders NOWHERE — no error, no warning, just
	// absent. A free-text field makes that a one-typo mistake.
	CHECK(html.find("<select") != std::string::npos);
	for(const auto tier: content::sponsor_tiers)
	{
		INFO("tier: " << tier);
		CHECK(html.find(std::string{tier}) != std::string::npos);
	}
}

TEST_CASE("a sponsor whose stored tier is unrenderable is flagged in the editor")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	sponsor_entry  s;
	s.name = "Typo Inc";
	s.tier = "Busines";
	s.id   = fx.content.add_sponsor(s);

	auto       ctx  = fx.context();
	auto       ed   = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The picker cannot represent this value, so silently selecting the
	// first tier would change the sponsor's tier as a side effect of opening
	// the editor. Say so instead.
	CHECK(html.find("not shown on the site") != std::string::npos);
}

TEST_CASE("the robot editor keeps NEEDS-INPUT markers intact")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	robot_entry    r;
	r.year        = 2014;
	r.name        = "Robbie";
	r.slug        = "robbie-2014";
	r.description = "NEEDS-INPUT: the live page sits behind a member login.";
	r.id          = fx.content.add_robot(r);

	auto       ctx  = fx.context();
	auto       ed   = admin::make_robot_editor(r.id, ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The 35 NEEDS-INPUT markers record what the team owes. An editor that
	// hid or "cleaned" them would erase the record, and the README's
	// grep-based inventory would silently shrink.
	CHECK(html.find("NEEDS-INPUT") != std::string::npos);
}

TEST_CASE("the event editor accepts an event with no end time")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	event_entry    e;
	e.title     = "Build session";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 9, 1}, Wt::WTime{18, 0}};
	e.season    = 2027;
	e.id        = fx.content.add_event(e);

	auto       ctx  = fx.context();
	auto       ed   = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// content/events.json is empty, so the first real event is typed by
	// hand — very likely a weekly build session with no end time. An empty
	// end field must render empty, not as a 1970 date.
	CHECK(html.find("1970") == std::string::npos);
	CHECK(html.find("Ends") != std::string::npos);
}

TEST_CASE("the event list retains past events")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	event_entry    past;
	past.title     = "2024 Regional";
	past.starts_at = Wt::WDateTime{Wt::WDate{2024, 3, 1}, Wt::WTime{9, 0}};
	past.season    = 2024;
	fx.content.add_event(past);

	auto       ctx  = fx.context();
	auto       list = admin::make_event_list(ctx);
	const auto html = render(*list);

	// /upcoming-events filters to the future. The editor must not, or an
	// event with a typo in its date becomes uneditable the moment it passes.
	CHECK(html.find("2024 Regional") != std::string::npos);
}

TEST_CASE("an unknown entity id yields no editor")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	auto           ctx = fx.context();

	CHECK(admin::make_robot_editor(9999, ctx) == nullptr);
	CHECK(admin::make_sponsor_editor(9999, ctx) == nullptr);
	CHECK(admin::make_event_editor(9999, ctx) == nullptr);
}
```

- [ ] **Step 2: Register sources and the test executable**

The top-level `CMakeLists.txt` globs `src/*.cpp`, so the three new sources need no entry there. Add a `test_entity_editors` executable to `tests/CMakeLists.txt` with the same source and link lists as `test_page_editor`, plus the three new editor sources.

- [ ] **Step 3: Run the test and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j && ./build/tests/test_entity_editors
```

Expected: compile error — the editor headers do not exist.

- [ ] **Step 4: Write the three editors**

Each follows the page editor: an `admin_shell` for its screen, a list view over `load_robots()` / `load_sponsors_all()` / `load_events_all()`, and a form built from `add_form_field()`.

Type-specific points the tests pin:

- **Sponsor tier is a `Wt::WComboBox`** populated from `content::sponsor_tiers`. When the stored tier is not in the list, the combo box adds no entry for it and the form renders the message `This sponsor's tier is not shown on the site. Choose one of the tiers below to fix it.` above the picker. Selecting nothing leaves the tier unchanged — opening an editor must never rewrite data as a side effect.
- **Robot slug** goes through the same reserved-prefix check as page slugs. Robots live under `/robots/<slug>`, so their slugs cannot collide with the top-level table, but the check is cheap and the failure mode is identical.
- **Event dates** use two text fields in the `admin::datetime_format` shape (`2026-03-12T08:30`), with help text stating the format. An empty `Ends` field stores an invalid `WDateTime`, and the form renders an empty control for one — never a formatted epoch.

Each save records a revision the same way the page editor does: snapshot before, write, `ctx.revisions.record(...)` with a summary naming the changed fields.

- [ ] **Step 5: Register the routes**

Extend `render_admin_screen` with `/admin/robots`, `/admin/robots/<id>`, and the sponsor and event equivalents. Ids parse with `std::from_chars`; a non-numeric remainder returns `nullptr` and becomes the site's 404.

- [ ] **Step 6: Run the tests and watch them pass**

```bash
cmake --build build -j && ./build/tests/test_entity_editors
```

Expected: PASS.

- [ ] **Step 7: Verify the tests can fail**

Replace the sponsor combo box with a `WLineEdit`: `the sponsor editor offers a tier picker, not a free-text field` must FAIL. Restore. Drop the unrenderable-tier message: `a sponsor whose stored tier is unrenderable is flagged in the editor` must FAIL. Restore. Make the event editor format an invalid `WDateTime` unconditionally: `the event editor accepts an event with no end time` must FAIL. Restore. Point `make_event_list` at `load_upcoming_events`: `the event list retains past events` must FAIL. Restore.

- [ ] **Step 8: Run the full suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src/admin/robot_editor.hpp src/admin/robot_editor.cpp \
        src/admin/sponsor_editor.hpp src/admin/sponsor_editor.cpp \
        src/admin/event_editor.hpp src/admin/event_editor.cpp \
        src/admin/admin_shell.cpp tests/test_entity_editors.cpp tests/CMakeLists.txt CMakeLists.txt
git commit -m "feat(admin): edit robots, sponsors and events

Three editors rather than one engine, each fitting its entity — which is
what a field-descriptor abstraction over five dissimilar shapes would
have cost more to reach and read worse when it got there.

Sponsor tier is a picker over the same list sponsors_section.cpp renders.
Tier is free text in the schema and a sponsor whose tier matches none of
the three renders nowhere at all — no error, just absent — so a typo is
otherwise a silent disappearance. A stored tier the picker cannot
represent is flagged rather than quietly reset, because rewriting data as
a side effect of opening an editor is worse than the typo.

The event list retains past events, unlike /upcoming-events: an event
with a typo in its date would otherwise become uneditable the moment it
passed. An empty end time stays empty rather than rendering as 1970.

Robot descriptions keep their NEEDS-INPUT markers intact. Those 35
markers record what the team still owes, and an editor that tidied them
away would shrink the README's inventory silently."
```

---

## Task 13: Export the database back to fixtures

Closes the round trip and retires the README's most dangerous instruction.

**Files:**
- Create: `src/admin/content_export.{hpp,cpp}`, `src/admin/dashboard_view.{hpp,cpp}`
- Create: `tests/test_content_export.cpp`
- Modify: `src/main.cpp`, `src/admin/admin_shell.cpp`, `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `content_db` reads, `admin::to_json` (Task 6).
- Produces:
  - `struct admin::export_result { int pages{0}; int robots{0}; int sponsors{0}; int events{0}; std::vector<std::string> errors; }`
  - `admin::export_result admin::export_content(content_db& db, const std::filesystem::path& dir)`
  - `std::unique_ptr<Wt::WWidget> admin::make_dashboard(const render_context& ctx)`

- [ ] **Step 1: Write the failing test**

Create `tests/test_content_export.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "admin/content_export.hpp"
#include "content/seed_loader.hpp"

namespace
{
	std::filesystem::path make_dir(const std::string& name)
	{
		const auto dir = std::filesystem::temp_directory_path() / ("ntr-export-" + name);
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir);
		return dir;
	}

	std::string read_file(const std::filesystem::path& path)
	{
		std::ifstream     in{path};
		std::stringstream buffer;
		buffer << in.rdbuf();
		return buffer.str();
	}
} // namespace

TEST_CASE("export writes the four fixture files the seed loader reads")
{
	const auto dir = make_dir("files");
	content_db db{":memory:"};

	page_entry p;
	p.slug      = "home";
	p.title     = "Northtown Robotics";
	p.nav_label = "Home";
	p.published = true;
	p.id        = db.add_page(p);

	const auto result = admin::export_content(db, dir);
	REQUIRE(result.errors.empty());
	CHECK(result.pages == 1);

	// The same four names seed_from_directory looks for. A fifth file, or a
	// different name, exports something nothing can read back.
	CHECK(std::filesystem::exists(dir / "pages.json"));
	CHECK(std::filesystem::exists(dir / "robots.json"));
	CHECK(std::filesystem::exists(dir / "sponsors.json"));
	CHECK(std::filesystem::exists(dir / "events.json"));
}

TEST_CASE("export then seed then export produces identical text")
{
	const auto first_dir = make_dir("round-one");
	const auto second_dir = make_dir("round-two");

	content_db original{":memory:"};

	page_entry p;
	p.slug             = "frc";
	p.title            = "FRC";
	p.nav_label        = "FRC";
	p.meta_description = "Our FIRST Robotics Competition team.";
	p.nav_order        = 2;
	p.published        = true;
	p.id               = original.add_page(p);

	section_entry hero;
	hero.page_id   = p.id;
	hero.ordinal   = 1;
	hero.type      = "hero";
	hero.heading   = "Team 5098";
	hero.asset_key = "logo.site";
	original.add_section(hero);

	section_entry text;
	text.page_id = p.id;
	text.ordinal = 2;
	text.type    = "text";
	text.body    = "We are **STING-R**.\n\n- One\n- Two";
	original.add_section(text);

	robot_entry r;
	r.year        = 2019;
	r.name        = "Tim V2";
	r.slug        = "tim-v2-2019";
	r.description = "NEEDS-INPUT: no description on the live site.";
	original.add_robot(r);

	sponsor_entry s;
	s.name = "Example Foundation";
	s.tier = "Foundations";
	s.url  = "https://example.org";
	original.add_sponsor(s);

	event_entry e;
	e.title     = "Kickoff";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
	e.season    = 2026;
	e.kind      = "competition";
	original.add_event(e);

	REQUIRE(admin::export_content(original, first_dir).errors.empty());

	// Seed a fresh database from the export, then export again. Byte
	// equality is what makes the round trip trustworthy: anything the
	// exporter drops, reorders or reformats shows up here rather than as a
	// diff nobody notices three commits later.
	content_db reseeded{":memory:"};
	const auto seed = content::seed_from_directory(reseeded, first_dir);
	REQUIRE(seed.errors.empty());
	REQUIRE(admin::export_content(reseeded, second_dir).errors.empty());

	for(const auto* const name: {"pages.json", "robots.json", "sponsors.json", "events.json"})
	{
		INFO("file: " << name);
		CHECK(read_file(first_dir / name) == read_file(second_dir / name));
	}
}

TEST_CASE("an unwritable destination fails loudly and writes nothing partial")
{
	content_db db{":memory:"};
	page_entry p;
	p.slug  = "home";
	p.title = "Home";
	db.add_page(p);

	const auto result = admin::export_content(db, "/proc/nonexistent-directory/nope");
	CHECK_FALSE(result.errors.empty());
	// The path is in the message: an export that fails without saying where
	// sends a coach looking in the wrong directory.
	CHECK(result.errors[0].find("nope") != std::string::npos);
}

TEST_CASE("exporting an empty database writes empty collections, not missing files")
{
	const auto dir = make_dir("empty");
	content_db db{":memory:"};

	const auto result = admin::export_content(db, dir);
	REQUIRE(result.errors.empty());
	CHECK(result.pages == 0);

	// seed_from_directory treats a missing pages.json as an error and a
	// present-but-empty one as "nothing to seed". Writing the file keeps a
	// fresh checkout seeded from an export working.
	CHECK(std::filesystem::exists(dir / "pages.json"));
	CHECK(read_file(dir / "pages.json").find("\"pages\"") != std::string::npos);
}
```

- [ ] **Step 2: Register sources and the test executable**

The top-level `CMakeLists.txt` globs `src/*.cpp`, so the two new sources need no entry there. Add a `test_content_export` executable to `tests/CMakeLists.txt` linking `content_export.cpp`, `entity_snapshot.cpp`, `seed_loader.cpp`, `content_db.cpp` and `migrator.cpp`.

- [ ] **Step 3: Run the test and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j && ./build/tests/test_content_export
```

Expected: compile error — `admin/content_export.hpp` does not exist.

- [ ] **Step 4: Write the exporter**

`export_content` serialises through `entity_snapshot`'s writers into the four files, using `Wt::Json::serialize` with sorted, stable key order. Rows are emitted in a deterministic order — pages by `nav_order` then `slug`, sections by `ordinal`, robots by `year` descending, sponsors by tier then `sort_order` then name, events by `starts_at` — because byte equality across a round trip is the property the test pins, and SQLite's natural order is not a guarantee.

Each file is written to a temp path in the destination directory and renamed into place, so a failure partway through leaves the previous export intact rather than a truncated file. An unwritable directory produces an error naming the path and writes nothing.

- [ ] **Step 5: Add `--export-content`**

In `src/main.cpp`, add an argument parser alongside `create_admin_from_args` following the same `looks_like_a_flag` guard, and handle it in `main()` **before** `Wt::WServer` is constructed — same reasoning as `--create-admin`: boot-time work fails at boot, not on someone's first HTTP request.

```cpp
	// Runs and exits, like --create-admin. It needs only the database, so it
	// deliberately does not stand up a server — provisioning a docroot and a
	// listen address to write four files would make the command unusable on
	// a host that has neither.
	if(const auto exp = export_content_from_args(argc, argv); exp.state == arg_state::ok)
	{
		content_db db{(approot / "northtown.db").string()};
		const auto result = admin::export_content(db, exp.dir);
		for(const auto& error: result.errors)
		{
			std::cerr << error << '\n';
		}
		if(!result.errors.empty())
		{
			return 1;
		}
		std::cout << "content: exported " << result.pages << " pages, " << result.robots << " robots, "
		          << result.sponsors << " sponsors, " << result.events << " events to " << exp.dir << '\n';
		return 0;
	}
```

- [ ] **Step 6: Write the dashboard**

`make_dashboard` renders an `admin_shell` for `screen::dashboard` showing: page/robot/sponsor/event counts, the count of unresolved asset keys from `media::find_unresolved(ctx.media, ctx.content.referenced_asset_keys())`, the count of `NEEDS-INPUT` markers found across tier-1 text, the five most recent revisions, and an **Export content** button that writes to `<approot>/content` and confirms through an ARIA live region.

Register `/admin` in `render_admin_screen` to return it, replacing the placeholder from Task 8.

- [ ] **Step 7: Run the tests and watch them pass**

```bash
cmake --build build -j && ./build/tests/test_content_export
```

Expected: PASS.

- [ ] **Step 8: Verify the tests can fail**

Remove the deterministic ordering from the page query: `export then seed then export produces identical text` must FAIL — confirm by adding a second page and re-running. Restore. Skip writing `events.json` when there are no events: `exporting an empty database writes empty collections, not missing files` must FAIL. Restore. Swallow the filesystem error instead of recording it: `an unwritable destination fails loudly and writes nothing partial` must FAIL. Restore.

- [ ] **Step 9: Verify the round trip by hand**

```bash
./build/northtown --approot /tmp/ntr-dev --export-content /tmp/ntr-export
diff -r content /tmp/ntr-export
```

Differences are expected — the export is normalised and `content/` is hand-written — but every page, robot, sponsor and event must be present, and every `NEEDS-INPUT` marker must survive:

```bash
grep -c NEEDS-INPUT /tmp/ntr-export/*.json
```

- [ ] **Step 10: Run the full suite and commit**

```bash
ctest --test-dir build --output-on-failure
git add src/admin/content_export.hpp src/admin/content_export.cpp \
        src/admin/dashboard_view.hpp src/admin/dashboard_view.cpp \
        src/admin/admin_shell.cpp src/main.cpp \
        tests/test_content_export.cpp tests/CMakeLists.txt CMakeLists.txt
git commit -m "feat(admin): export the database back to content fixtures

Closes the round trip: fixtures seed the database, the CMS edits it,
export produces fixtures again. A team that wants a reviewable snapshot
commits one deliberately rather than pretending the fixtures stayed live.

This is what retires 'delete northtown.db to re-seed'. That instruction
was always a data-loss instruction — it destroys every contact
submission, which docs/known-issues.md identifies as the only
irreplaceable data on the site.

Export order is deterministic and the round trip is pinned by byte
equality, because anything the exporter drops or reorders otherwise shows
up as a diff nobody notices three commits later. Files are written to a
temp path and renamed, so a failure leaves the previous export intact.

--export-content runs before WServer exists, like --create-admin: it
needs only the database, and requiring a docroot and a listen address to
write four files would make it unusable on a host that has neither."
```

---

## Task 14: Admin styles

**Files:**
- Create: `resources/scss/_admin.scss`
- Modify: `resources/scss/northtown.scss`, `resources/scss/_variables.scss`
- Modify: `tests/js/test_contrast.mjs`

**Interfaces:**
- Consumes: `emit-contrast-pairs` and `ensure-contrast()` from `_contrast.scss`.
- Produces: style classes `admin-nav`, `admin-table`, `admin-form`, `admin-section-block`, `draft-banner`, `admin-status`.

- [ ] **Step 1: Add the pairs through `emit-contrast-pairs`**

Every new colour pair goes through `emit-contrast-pairs` in `_variables.scss`. **No raw hex may appear in `_admin.scss`** — gates 1 and 2 structurally cannot see a colour written directly into a component rule, and only axe would catch it, and only if that exact state is rendered.

The draft banner needs a pair that reads as a warning without relying on hue alone, since the banner's *text* carries the meaning and the colour is reinforcement.

- [ ] **Step 2: Write `_admin.scss`**

Tables scroll inside their own container (`overflow-x: auto`) rather than making the page scroll sideways — the admin tables are wide and this is a phone-hostile layout otherwise. Section blocks are visually grouped with a border and a legend-like heading. The draft banner is a block-level notice above the page title.

Focus indicators are inherited from the site's existing rules; do not override them.

- [ ] **Step 3: Extend the compiled-CSS gate**

`tests/js/test_contrast.mjs` verifies the *set* of declared pairs has not silently shrunk. Add the new pairs to its expected list so a future edit that drops one fails the gate rather than passing quietly.

- [ ] **Step 4: Build and verify both contrast gates**

```bash
cmake --build build -j
ctest --test-dir build -R contrast_css --output-on-failure
```

Expected: PASS. A failing pair breaks the SCSS build before this point, so a successful build is gate 1 passing.

(`contrast_css` is registered with `add_test`, so `-R` matches it by that exact name. The Catch2 suites are registered by `catch_discover_tests` under their *test-case* names instead, which is why every other verification step in this plan runs its binary directly.)

- [ ] **Step 5: Verify the gate can fail**

Change one new pair in `_variables.scss` to a combination below its WCAG target — the SCSS build must fail. Restore. Then remove one pair from `_variables.scss` and confirm `contrast_css` FAILS on the shrunken set. Restore.

- [ ] **Step 6: Reconfigure so the cache-busting version updates**

`docs/known-issues.md` records that `BUILD_VERSION` is computed at CMake **configure** time, not build time, and is the cache-busting query on `northtown.css`. A plain `cmake --build` after a CSS edit reuses the old value and returning visitors get stale CSS.

```bash
cmake -S . -B build && cmake --build build -j
```

- [ ] **Step 7: Commit**

```bash
git add resources/scss/_admin.scss resources/scss/northtown.scss resources/scss/_variables.scss tests/js/test_contrast.mjs
git commit -m "style(admin): add the admin surface's styles

Every pair goes through emit-contrast-pairs and none through a raw hex in
a component rule — gates 1 and 2 structurally cannot see the latter, and
axe only catches it if that exact state happens to be rendered.

Admin tables scroll inside their own container rather than making the
page scroll sideways; they are wide by nature and the alternative is a
phone-hostile layout. The draft banner carries its meaning in text, with
colour as reinforcement only."
```

---

## Task 15: End-to-end coverage

**Files:**
- Create: `e2e/specs/admin.spec.ts`
- Modify: `e2e/global-setup.ts`

**Interfaces:**
- Consumes: everything above.
- Produces: a `coach1` fixture account (role `coach`, claimed, known password) and a `mentor1` fixture account (role `mentor`, claimed), plus a signed-in-as-coach storage state the spec reuses.

- [ ] **Step 1: Provision the fixture accounts**

Extend `e2e/global-setup.ts` to create both accounts through `--create-admin` and the claim flow, following the pattern `members.spec.ts` already established for its own fixtures. These are test accounts, not real people, so — as sub-project 2 established for the auth UI — the tier-2 privacy constraint does not apply and they can be created freely in CI.

- [ ] **Step 2: Write the spec**

Create `e2e/specs/admin.spec.ts` covering:

```
1. /admin is a 404 for a signed-out visitor
   — not a sign-in prompt, not a 403. Assert the 404 page's heading, and
     that nothing in the response discloses that the surface exists.

2. /admin is a 404 for a signed-in mentor
   — the capability gate, not merely a signed-in check. This is the
     assertion that would catch administer_site being granted to the
     wrong role in capabilities_for().

3. Full cycle as coach: sign in -> /admin/pages -> open a draft page ->
   change its title -> publish -> the public route shows the new title,
   and the page now appears in the site navigation.

4. Unpublished preview: an unpublished page 404s anonymous, and renders
   with the "Not published" banner for the signed-in coach.
   — the two halves of Task 9, asserted together so neither can regress
     into the other.

5. Revert: edit a page twice, open /admin/history, revert to the first
   revision, confirm the public page shows the original text AND that the
   history now has one MORE row than before rather than one fewer.

6. Section reorder with JavaScript disabled
   — page.context() created with javaScriptEnabled: false, matching the
     existing contact-form spec. Change two ordinal fields, save, assert
     the public page's sections swapped order.

7. axe-core across /admin, /admin/pages, /admin/pages/<slug>,
   /admin/robots, /admin/sponsors, /admin/events and /admin/history,
   signed in as coach, each in its POPULATED state — a scan of an empty
   table proves almost nothing.
```

Each axe scan uses the suite's existing configuration with **no rule-tag filter and no exclusions**, matching the rest of the site.

- [ ] **Step 3: Run the suite**

```bash
cd e2e && npm ci && npm test
```

Expected: PASS.

- [ ] **Step 4: Verify the spec can fail**

Grant `administer_site` to `role::mentor` in `capabilities_for()`, rebuild, re-run: assertion 2 must FAIL. Restore. Remove the `!may_preview` condition from `handle_path`, rebuild, re-run: assertion 4's signed-in half must FAIL. Restore. Make `revert_to` delete the revision it restores instead of appending: assertion 5's row-count half must FAIL. Restore.

This step is the one that matters most in this task. An e2e suite that passes against a broken capability check is exactly the failure `CLAUDE.md` warns about, and authorization is where it costs most.

- [ ] **Step 5: Commit**

```bash
git add e2e/specs/admin.spec.ts e2e/global-setup.ts
git commit -m "test(e2e): cover the admin surface end to end

The two assertions worth naming: /admin is a 404 for a signed-in mentor,
not merely for a signed-out visitor — that is the capability gate rather
than a session check, and it is what would catch administer_site being
granted to the wrong role. And an unpublished page 404s anonymous while
rendering with its banner for a coach, asserted together so neither half
can regress into the other.

Reorder runs with JavaScript disabled, matching the contact-form spec:
the ordinal field is the no-JS path and drag-to-reorder is the
enhancement, so the plain form post is what has to keep working.

axe runs across all seven admin routes in their populated state. Scanning
an empty table proves close to nothing, which is the lesson
docs/known-issues.md already records about the tier-2 renderers."
```

---

## Task 16: Documentation and final verification

**Files:**
- Modify: `README.md`, `docs/known-issues.md`, `CLAUDE.md`

- [ ] **Step 1: Update `README.md`**

- Add an **Administering the site** section: who can reach `/admin` (coach and admin), what each screen does, and that unpublished pages are previewable by administrators at their normal URL.
- Document `--export-content <dir>`.
- **Remove the "delete `northtown.db` to re-seed" instruction** from "Adding content" and replace it with the export/edit workflow. Keep the startup message's explanation — the seeding behaviour has not changed, only the remedy.
- Update "Where this is going": sub-project 3 is partially complete (tier-1 editing merged; inbox, tier-2 and upload in Part B).
- Add `admin` to the reserved-slugs list, and replace "the seed loader rejects a page using one of these" with a pointer to `paths::claimed_prefixes` as the single source.

- [ ] **Step 2: Update `docs/known-issues.md`**

**Retire** these entries, now fixed:

- The reserved-slug list being hand-maintained (Task 2).
- The `BEGIN IMMEDIATE` guard being non-reentrant (Task 3).
- "Delete `northtown.db` to re-seed, which also deletes every contact submission" — the export path replaces it (Task 13).

**Do not retire** the tier-2 axe-coverage hole or the two axe-only-pinned fixes — those are Part B.

**Add:**

- Last-write-wins on concurrent tier-1 edits, and that the losing edit is recoverable from `/admin/history`.
- Revisions are unbounded; pruning by age would be safe because tier-1 carries no person-identifying data, but nothing prunes today.
- Deleting a whole page and later reverting recreates the entity with a **new id**, so links by slug survive and links by id do not.
- `--export-content` writes normalised JSON, so the first export after this lands produces a large diff against the hand-written `content/*.json`. That is formatting, not content; the `NEEDS-INPUT` count is the quick check.

- [ ] **Step 3: Update `CLAUDE.md`**

- Reserved slugs: add `admin`, and replace "That list is hand-maintained and has drifted once — check it when adding a static prefix" with "`paths::claimed_prefixes` is the single list; add a line there when mounting a resource or adding a static prefix."
- Under "Read before changing anything", add the sub-project 3 spec.
- Update the sub-project status line: 1 and 2 complete, 3 in progress (Part A merged).

- [ ] **Step 4: Full verification**

```bash
cmake -S . -B build && cmake --build build -j
ctest --test-dir build --output-on-failure
cd e2e && npm test
```

Both suites must be green. Record the actual counts in the commit message rather than asserting success generically.

- [ ] **Step 5: Confirm a clean checkout still builds without `media/`**

`README.md` promises that a checkout with no media directory builds and passes its tests. Nothing in this plan touches `media/`, but the promise is cheap to verify and expensive to discover broken:

```bash
git clone . /tmp/ntr-clean && cd /tmp/ntr-clean
cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure
```

- [ ] **Step 6: Commit**

```bash
git add README.md docs/known-issues.md CLAUDE.md
git commit -m "docs: record what the tier-1 CMS changed

Three known issues retire: the hand-maintained reserved-slug list, the
non-reentrant BEGIN IMMEDIATE guard, and 'delete northtown.db to re-seed'
— which was always an instruction to destroy every contact submission,
and now has an export-and-edit path instead.

Four are added, all of them things only obvious once the CMS exists:
concurrent tier-1 edits are last-write-wins with the loser recoverable
from history; revisions are unbounded; deleting a page and reverting
recreates it with a new id, so slug-based links survive and id-based ones
do not; and the first --export-content diff against the hand-written
fixtures is almost entirely formatting.

The tier-2 axe hole stays open — that is Part B, and it stays written
down until it is actually closed."
```

---

## Self-Review

Run against the spec after the plan was written, before execution starts.

**Spec coverage — milestones 1–3.**

| Spec requirement | Task |
|---|---|
| `administer_site`, held by coach and admin | 1 |
| Reserved-slug list derived from one table; `admin` added | 2 |
| Nested `change_role`/`remove_user` refuse rather than degrade | 3 |
| Section-type registry; per-field meaning; sponsor tier list | 4 |
| Tier-1 write path | 5 |
| Whole-entity snapshots in the fixture JSON shape | 6 |
| Append-only `content_revision`, actor by id only | 7 |
| `/admin` route tree, sub-nav, 404 for unauthorized | 8 |
| Administrator preview of unpublished pages with a banner | 9 |
| Page and section editor, registry-driven fields | 10 |
| History screen and revert | 11 |
| Robot, sponsor and event editors; tier picker | 12 |
| `--export-content`, dashboard, retiring the re-seed instruction | 13 |
| Admin styles through `emit-contrast-pairs` | 14 |
| e2e and axe across all seven admin routes; no-JS | 15 |
| README, known-issues, CLAUDE.md | 16 |

**Deferred to Part B, deliberately:** contact inbox, `manifest_writer`, tier-2 editors, takedown backup purge, upload and metadata stripping, SVG CSP in `media_resource` and the `Caddyfile`, tier-2 axe fixtures, and the two retroactive `WTestEnvironment` pins (`members_gate` heading order, role `<select>` `aria-label`). Every one is named in the spec and none is silently dropped.

**Interface consistency.** `entity_kind` (Task 6) is used unchanged in 7, 11 and 12. `render_context::revisions` is added in 8 and consumed in 10–13. `admin::screen` and `find_screen` (8) are consumed by `render_admin_screen` in 10, 11, 12 and 13. `content::uses_field` and `asset_key_label` (4) are consumed in 10. `describe_page_change` is produced in 10; Task 12 states its siblings follow the same pattern per entity rather than reusing the page-shaped signature.

**Two things execution must watch.**

1. `editor_fixture` (Task 10, in `tests/admin_test_fixture.hpp`) builds a `render_context` by aggregate
   initialisation with twelve members in declaration order: `content, media, contact_store, contact_limiter,
   users, session, revisions, login_ip_limiter, login_username_limiter, source_ip, on_signed_in, on_signed_out`.
   Adding a member to `render_context` later breaks this at compile time — the desired failure — but the fix is to
   add the member to the fixture, not to reorder the struct.

2. Task 7's Step 7 verification is the weakest in the plan: the first mutation it describes does not fail the existing test until the test is extended with a robot revision. That extension is written into the step, but it is the one place where "watch it fail" needs a change to the test first, so do not skip past it.
