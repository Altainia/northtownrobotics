# Shared connections Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** SQLite connections bounded by threads × domains, never by sessions; a request whose first path
segment holds a dot never reaches the app.

**Architecture:** A header-only per-thread registry (`src/db/shared_connection.hpp`) holds one
`Wt::Dbo::Session` + `db::immediate_sqlite3` per (database path, domain key) per thread, opened by the
store's own opener (its existing `open_domain` call and index creation) on first use. Each store keeps
its per-session state and replaces `m_dbo` / `m_conn` with `dbo()` / `conn()` accessors over a
`db::shared_domain` member. Caddy answers a dotted first segment with a 404 before proxying.

**Tech Stack:** C++23, Wt 4.15 Dbo/SQLite3, Catch2/ctest, Caddy.

**Spec:** `docs/superpowers/specs/2026-12-11-shared-connections-design.md`

## Global Constraints

- Never weaken write-lock-first: `db::begin_immediate`, `read_then_write`, `request_immediate_next_transaction` unchanged.
- No connection or `Dbo::Session` is ever used by two threads; no pool shared between threads.
- No store's public interface changes; no caller changes (tests included, except new ones).
- `mail::queue` keeps its own connection (unchanged).
- No change to Wt session/bootstrap timeouts or plain-HTML limits.
- Build `cmake --build build -j8`; ctest `-j8`; clang-format 21 on changed lines only.

## Review Focus

1. A database file deleted and recreated at the same path on one thread (tests, `--seed` paths): a store
   constructed afterwards must not reuse the stale connection to the unlinked file. Pinned in Task 1
   (`a replaced file is reopened at construction`).
2. Two store objects of one domain on one thread with a `transaction_scope` open on one: the other's
   guarded write now sees the shared connection's open transaction and refuses as nested (rather than a
   second connection waiting 5 s for BUSY). `content_db`'s "scope open" flag must become per-connection,
   not per-object. Pinned in Task 2 (`content_db scope is refused through a second object`).
3. A store used from two threads at once (main's long-lived `media_store` behind `manifest_writer`,
   resources' per-request stores): each thread its own pair. Pinned in Task 1 (`two threads, two
   connections`).
4. Read-only variants (`user_db` / `document_db` with `read_only_*`) must not share a session with the
   full mapping, and must never migrate: distinct keys. Pinned in Task 2 (user_db) test.
5. A bad database (stamped above the build) must still fail at construction on the constructing thread
   (`fatal:` at startup): constructors open eagerly. Covered by existing migrator/store tests passing.

---

### Task 1: The per-thread registry

**Files:**
- Create: `src/db/shared_connection.hpp` (header-only: no test CMake churn)
- Test: `tests/test_shared_connection.cpp`, registered in `tests/CMakeLists.txt` beside `test_immediate_transaction`

**Interfaces — Produces:**
- `struct db::domain_connection { Wt::Dbo::Session session; db::immediate_sqlite3* conn; bool scope_open{false}; dev/ino of the file at open; }`
- `using db::domain_opener = std::function<void(Wt::Dbo::Session&, std::unique_ptr<db::immediate_sqlite3>)>;`
- `class db::shared_domain { shared_domain(std::string path, std::string key, domain_opener open); domain_connection& get() const; Wt::Dbo::Session& dbo() const; immediate_sqlite3& conn() const; }`
  — the constructor interns (path, key) to a process-wide slot (mutex-guarded), then opens on the
  constructing thread, reopening when the file's (dev, ino) differs from the open one's and no
  transaction is open on it. `get()` indexes a `thread_local` vector by slot, opening on first use.
- `std::size_t db::shared_connections_on_this_thread()`; `long long db::shared_connections_opened()` (process total, atomic).

- [ ] Step 1: tests: `two objects of one key on one thread share one connection` (same `&conn()`, a transaction through one counts in the other's `transactions_opened()`); `two threads, two connections` (std::thread gets a different `&conn()`; opened total +1); `different keys or paths are different connections`; `the opener runs once per thread per key` (counter in opener); `a replaced file is reopened at construction` (remove file, construct, `&conn()` differs and sees the new file's tables); `many objects open nothing more` (1000 constructions, `shared_connections_on_this_thread()` unchanged).
- [ ] Step 2: run, fail (header missing).
- [ ] Step 3: implement.
- [ ] Step 4: run, pass. Commit.

### Task 2: Convert the stores, one commit each

Order: `content_db`, `media_db`, `contact_db`, `revision_db`, `tray_db`, `draft_db`, `document_db`,
`attendance_db`, `task_db`, `user_db`. For each: the member becomes `db::shared_domain m_shared;`
(declared first among members after per-session state needed by the opener), `m_dbo` → `dbo()`,
`*m_conn` / `m_conn->` → `conn()` / `conn().`, and the constructor's `open_domain` + index creation
move into the opener lambda (capturing nothing but what it needs). Keys: the domain name
(`"content"`, `"media"`, `"contact"`, `"revision"`, `"tray"`, `"draft"`, `"documents"`,
`"attendance"`, `"tasks"`, `"auth"`), and `"auth:read-only"` / `"documents:read-only"` for the
no-migrate constructors. `content_db::m_scope_open` → `m_shared.get().scope_open`.

- [ ] Step 1 (first store only, then per store as relevant): failing tests in the store's own test file:
  `content_db`: `two content_db objects share a connection` and `content_db scope is refused through a
  second object` (scope open on A → constructing a scope on B throws `std::logic_error`). `user_db`:
  `each user_db keeps its own sign-in notice writer` and `read-only and full user_db do not share`.
  `attendance_db`: `each attendance_db keeps its own clock` (two objects, different `clock_fn`).
- [ ] Step 2: run, fail for the right reason.
- [ ] Step 3: convert; build; full ctest green.
- [ ] Step 4: `git add -u && git clang-format`; commit `refactor(db): <store> borrows its thread's connection`.

### Task 3: The session-count unit test

**Files:** Test: `tests/test_shared_connection_sessions.cpp` (links the ten stores' sources like the
existing store tests).

- [ ] Step 1: `a thousand sessions' stores open no more connections`: construct the ten stores as
  `northtown_app`'s constructor does (same order, same arguments) 1000 times on one thread; assert
  `shared_connections_on_this_thread()` after equals after the first round, and `/proc/self/fd`'s count
  grows by 0. (Ruling: the stores, not `northtown_app` itself, because no test target compiles
  `northtown_app.cpp`; every store it opens is one of these ten.) Fails before Task 2 for any store not
  yet converted; written last, so watch it fail by temporarily reverting one store's accessor.
- [ ] Step 2: pass; commit.

### Task 4: Caddy and the deployment check

**Files:** Modify `Caddyfile`, `scripts/verify-deployment.sh`.

- [ ] `@dotted path_regexp dotted ^/[^/]*\.` and `handle @dotted { respond "Not found." 404 }` (with
  the reason as a comment); remove `handle /favicon.ico` (folded). `/sw.js` stays a path-matcher
  `handle`, which Caddy sorts before named matchers.
- [ ] verify-deployment.sh: `/wp-login.php` and `/favicon.ico` are 404 with body `Not found.`;
  `/sw.js` still 200; none of `/wp-login.php`, `/sw.js`, `/favicon.ico` appear in the app's log;
  `/asset/img/<missing>.png` is not answered by the new rule (still the file_server's).
- [ ] `caddy validate` if installed; else reason it through and say so. Commit.

### Task 5: Load check (verification, not ctest)

- [ ] Start a server from `build/` on port 9130 with a scratch copy of the e2e database setup
  (`--docroot "build/resources;/css,/js,/fonts,/wt-resources"`), fire 500 cookie-less `GET /` (each a
  session), read `ls /proc/<pid>/fd | wc -l` before and after; expected: a few dozen, not growing with
  sessions. Stop the server by pid. Record numbers in the report. Compare with `main`'s binary if
  cheap.
