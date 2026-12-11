# Shared database connections, and no sessions for junk requests

Short design. Approved approach: B (one set of connections per server thread) plus a Caddy rule.

## Why

On 2026-12-10 the live site ran out of open files at about 100 sessions: every request answered "Internal
Server Error" with `unable to open database file`. v1.0.1 raised the container's limit to 65536 and answered
`/sw.js` in Caddy, which moved the ceiling but did not remove it. The goal is that **no number of visitors can
exhaust the server's files again**.

Today every Wt session (`northtown_app`'s constructor) makes all ten stores (`content_db`, `media_db`,
`contact_db`, `auth::user_db`, `admin::revision_db`, `media::tray_db`, `admin::draft_db`, `tasks::task_db`,
`attendance::attendance_db`, `documents::document_db`). Each opens its own `db::immediate_sqlite3`: about three
files apiece under WAL, so about 30 per visitor, whatever the visitor reads. A session that never runs
JavaScript (a bot, a stray fetch) lives the whole session timeout after one request.

## Goals

- The number of SQLite connections is bounded by the server's worker threads, never by the number of
  sessions: at most threads × domains (about 40 to 80).
- A request whose path cannot be a page never reaches the app, so it makes no session at all.
- Nothing a person sees changes. No store's public interface changes; no caller changes.

## Non-goals and anti-goals

- No change to Wt's session timeout, bootstrap timeout or plain-HTML session limits: the site supports
  visitors without JavaScript on purpose, and those settings would cut them off.
- **Never weaken the write-lock-first rule** (`db::begin_immediate`, `read_then_write`, `immediate_sqlite3`'s
  `request_immediate_next_transaction`). Every write still takes SQLite's write lock at BEGIN.
- No connection pool shared between threads: a SQLite connection and a `Wt::Dbo::Session` are each used by
  one thread at a time, always.

## Approaches considered

- **A. Open each store on first use.** A public visitor would open about 3 of 10. Small, but connections still
  grow with sessions. Not chosen.
- **B. One connection and `Dbo::Session` per domain per thread (chosen).** Every Wt event runs on one of Wt's
  pool threads; a store borrows that thread's connection for its domain. Bounded by threads.
- **C. Wt's `Dbo::SqlConnectionPool` behind each store's session.** Ruled out: the write-lock-first rule
  marks a specific connection (`request_immediate_next_transaction`) before the Dbo transaction starts, and a
  pooled connection is not known until the transaction has taken it.

## Design

**Each store splits into its per-session part and its per-thread part.**

- The per-thread part is the domain's `Wt::Dbo::Session` with its `immediate_sqlite3`, opened by
  `db::open_domain` exactly as today (connect, map, migrate), the first time a given thread asks for that
  domain on that database path, and kept for the thread's life (`thread_local`, keyed by path and domain).
  The migration check therefore runs once per thread per domain; the baseline stamp makes repeats no-ops.
- The per-session part is the store object itself, still made in `northtown_app`'s constructor, still holding
  what is per session: `user_db`'s `sign_in_notice_writer`, `attendance_db`'s `person_lookup` /
  `editor_lookup` / `clock_fn`, `contact_db`'s counter, and anything else the audit finds. It opens nothing.
- Inside each store, `m_dbo` and `m_conn` become accessors (`dbo()`, `conn()`) returning the current thread's
  pair. This is a mechanical change within each store's own files.

**What must hold for this to be safe (the audit, one store at a time):**

- No store keeps a `Wt::Dbo::ptr`, collection, query or open `Transaction` from one event to the next. A
  member transaction (`content_db`'s and `user_db`'s `transaction_scope`, `task_db`'s) must begin and end
  inside one call chain on one thread. Any that does not is moved inside the call or the plan stops and says
  why.
- A Dbo session's cache now serves several Wt sessions on that thread in turn. Rows are not private to a Wt
  session, and each store already reads across other sessions' writes, so the staleness rules are unchanged;
  the audit confirms no code assumes a cached object was loaded by "its" session.
- Threads outside Wt's pool (the mail sender, `main`'s startup, a test) get their own pair the same way; the
  mail queue's own connection is unchanged.
- The `--create-admin` and other command-line paths keep working; their single thread gets one pair.

**Tests.** Every existing store test must pass unchanged, which is most of the proof. New tests:
- Two store objects of one domain, used on the same thread, share one connection
  (`immediate_sqlite3::transactions_opened` counts both), and on two threads use two.
- A store's per-session setting (a `user_db` notice writer) is its own, never another store object's, on the
  same thread.
- The connection count stays fixed while many `northtown_app`s are constructed (unit, with
  `Wt::Test::WTestEnvironment`).
- A load check, reported in the plan's verification rather than as a ctest: about 500 sessions against a
  local server leave the process's open files at a few dozen.

**Caddy: no session for an address that cannot be a page.** Page slugs, the claimed prefixes and the retired
robot paths never contain a dot in their first segment; `/wp-login.php`, `/xmlrpc.php`, `/.env` and the like
always do. A `handle` matching a path whose **first segment contains a dot** answers `404` with a short plain
body ("Not found.") and never proxies. `/sw.js` keeps its own block, which Caddy matches first.
`/favicon.ico`'s 404 is folded into the rule. `/asset/…`, `/js/…`, `/css/…`, `/fonts/…`, `/wt-resources/…`
are untouched (their dots are deeper). `scripts/verify-deployment.sh` checks one such path answers 404 and does
not appear in the app's log. `paths::claimed_prefixes` gains nothing: the editors already refuse a slug with anything but
lowercase letters, digits and hyphens.

## Left to the builder

- Where the thread-local registry lives (a `db::` header beside `open.hpp` is the natural home), and its
  exact key.
- The order the ten stores are converted, one commit each, ctest green after each.
- Whether a store's constructor still validates its schema eagerly (it should, on the constructing thread, so
  a bad database still fails at startup with `fatal:`).
