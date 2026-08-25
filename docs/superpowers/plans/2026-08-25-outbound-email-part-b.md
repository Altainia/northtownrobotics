# Outbound Email — Part B Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Let a member optionally attach an email address to their account, prove they own it, and remove it again — so that Parts C and D have somewhere safe to send.

**Architecture:** A nullable address and verification timestamp on the account, plus a single-use verification token that mirrors the claim token exactly. Nothing sends to an address until it is verified, and present-but-unverified is treated identically to absent by every sender. The `auth` domain gets its first migration, because `northtown.db` must be upgraded in place rather than re-seeded.

**Tech Stack:** C++23, Wt 4.13.1, Wt::Dbo over SQLite, OpenSSL (already linked, for the token RNG and SHA-256), Catch2 3.

**Spec:** `docs/superpowers/specs/2026-08-24-outbound-email-design.md` (Part B)

## Global Constraints

- **An account email is OPTIONAL and never prompted for.** Nothing nags, and an account without one is fully functional forever. Most members of this team are minors; an address is a choice.
- **Unverified is treated exactly as absent.** No sender may use an address whose owner has not proved they hold it. A claim link is a complete account takeover (`docs/known-issues.md`), so this is a security boundary, not politeness.
- **Two accounts may share an address.** No uniqueness constraint: password reset looks up by *username*, so uniqueness buys nothing — and enforcing it would disclose that some other account already uses that address.
- **The `auth` domain's migration list is empty today.** Part B is the first change to an existing auth table, and the path that matters is the UPGRADE: `northtown.db` holds every account, the whole task board and every contact submission, and `CLAUDE.md` forbids deleting it to re-seed. The `tasks` domain's version 2 is the worked precedent, schema-equality test included.
- **`/verify/` becomes the ELEVENTH `paths::claimed_prefixes` entry.** `seed_loader.cpp` reserves those as page slugs and fails loudly at seed time; `CLAUDE.md` says to add a line there when mounting a prefix.
- **New `src/*.cpp` files need no CMake edit** — the root `CMakeLists.txt` globs `src/*.cpp` with `CONFIGURE_DEPENDS`. New **test** targets must be appended to `tests/CMakeLists.txt`.
- **House test discipline (`CLAUDE.md`):** after adding a test, break the code it covers and confirm the test fails before trusting it. `touch` a restored file before rebuilding, or `make` skips it and you get a false reading.
- **Widgets are unit-testable** with `Wt::Test::WTestEnvironment` — see `tests/test_members_section.cpp`.

---

### Task 1: wake the sending loop for immediate mail

**Files:**
- Modify: `src/mail/mail_service.hpp`
- Modify: `src/mail/mail_service.cpp`
- Test: `tests/test_mail_service.cpp`

**Interfaces:**
- Consumes: `mail::message`, `mail::queue`, `mail::service` (Part A).
- Produces: `void mail::service::send_now(const message& m)` — enqueues and wakes the loop; `bool mail::service::wake_requested_for_test() const`.

**Why this task exists:** Part A shipped `message_kind::immediate` inert. The loop calls `tick_now()` and then `wait_for(lock, 15min, pred)`; a bare `notify_all()` does NOT wake it, because `wait_for` re-waits when its predicate is false. So an immediate message currently waits up to fifteen minutes — and Part B's verification link is the first thing a person sits and waits for.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_mail_service.cpp`:

```cpp
TEST_CASE("send_now enqueues and asks the loop to wake")
{
	// message_kind::immediate shipped inert in Part A: the loop's wait_for
	// re-waits when its predicate is false, so a bare notify does nothing and
	// an immediate message waits up to fifteen minutes. A verification link
	// that arrives a quarter of an hour after someone pressed a button is a
	// broken form — they will press it again.
	mail::config cfg;
	cfg.smtp_host         = "127.0.0.1";
	cfg.smtp_port         = 1; // nothing listens; the drain fails temporarily
	cfg.from_address      = "site@example.org";
	cfg.contact_notify_to = "team@example.org";

	mail::service service{cfg, ":memory:", "https://northtownrobotics.com"};

	mail::message m;
	m.to      = "member@example.org";
	m.subject = "Confirm your email address";
	m.body    = "Follow this link.";
	m.kind    = mail::message_kind::immediate;

	service.send_now(m);

	CHECK(service.wake_requested_for_test());
}

TEST_CASE("an unconfigured service ignores send_now without throwing")
{
	// Same rule as everything else in this class: with no SMTP host there is
	// no thread, no database, and nothing for a caller to guard against.
	mail::config  cfg; // no smtp_host
	mail::service service{cfg, "/nonexistent-directory-for-mail-test/mail.db",
	                      "https://northtownrobotics.com"};

	mail::message m;
	m.to      = "member@example.org";
	m.subject = "Confirm your email address";
	m.body    = "Follow this link.";
	m.kind    = mail::message_kind::immediate;

	CHECK_NOTHROW(service.send_now(m));
	CHECK_FALSE(service.wake_requested_for_test());
}
```

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — no member `send_now`.

- [ ] **Step 3: Declare the surface in `src/mail/mail_service.hpp`**

Add to the public section, after `tick_now()`:

```cpp
		// Enqueue a message and ask the loop to send it NOW rather than at the
		// next quarter-hour tick.
		//
		// This is what makes message_kind::immediate mean anything. The loop
		// waits with a predicate, and wait_for RE-WAITS when that predicate is
		// false — so a bare notify_all() does not wake it. m_wake_requested is
		// the predicate's other term, and this is what sets it.
		//
		// A no-op when unconfigured, like every other entry point here.
		void send_now(const message& m);

		// Whether a wake has been asked for and not yet consumed. Exists
		// because "the loop was asked to wake" has no other observable form in
		// a test that does not want to wait fifteen minutes for the
		// alternative.
		bool wake_requested_for_test() const { return m_wake_requested; }
```

Add to the private members, beside `m_stopping`:

```cpp
		// Set by send_now, cleared by the loop when it wakes. Separate from
		// m_stopping because "wake up and work" and "wake up and exit" are
		// different instructions and the loop must be able to tell them apart.
		std::atomic<bool> m_wake_requested{false};
```

- [ ] **Step 4: Implement in `src/mail/mail_service.cpp`**

Add the function:

```cpp
	void service::send_now(const message& m)
	{
		if(!m_config.configured())
		{
			return;
		}

		{
			// Under the same mutex the loop waits on, for the reason stop()
			// takes it: a flag stored outside it can be set between the loop's
			// predicate check and its wait, and the notify then lands on a
			// thread that is not yet waiting.
			std::lock_guard<std::mutex> lock{m_tick_mutex};
			if(!m_queue)
			{
				m_queue = std::make_unique<queue>(m_db_path);
			}
			m_queue->enqueue(m);
		}

		{
			std::lock_guard<std::mutex> lock{m_wake_mutex};
			m_wake_requested = true;
		}
		m_wake.notify_all();
	}
```

Change `loop()`'s wait so the predicate admits a wake, and clear it on the way out:

```cpp
	void service::loop()
	{
		while(m_running)
		{
			m_wake_requested = false;
			tick_now();

			std::unique_lock<std::mutex> lock{m_wake_mutex};
			// Two terms, not one. m_stopping means leave; m_wake_requested
			// means an immediate message is waiting and fifteen minutes is too
			// long to hold it. Without the second term wait_for re-waits and
			// send_now's notify is swallowed.
			m_wake.wait_for(lock, std::chrono::minutes{tick_minutes},
			                [this] { return m_stopping.load() || m_wake_requested.load(); });
		}
	}
```

- [ ] **Step 5: Run the tests and confirm they pass**

```bash
cmake --build build -j8 && ctest --test-dir build -R "send_now enqueues|unconfigured service ignores send_now"
```

Expected: 2 tests, PASS.

- [ ] **Step 6: Break the code and confirm the tests catch it**

In `send_now`, delete the `m_wake_requested = true;` line, rebuild, re-run.

Expected: "send_now enqueues and asks the loop to wake" FAILS. Restore it, `touch src/mail/mail_service.cpp`, rebuild.

- [ ] **Step 7: Run the whole suite**

```bash
ctest --test-dir build
```

Expected: every test passes — including the existing unconfigured-path test that asserts no database is opened.

- [ ] **Step 8: Commit**

```bash
git add src/mail/mail_service.hpp src/mail/mail_service.cpp tests/test_mail_service.cpp
git commit -m "feat(mail): wake the loop for immediate mail

message_kind::immediate shipped inert in Part A. The loop waits with a
predicate and wait_for RE-WAITS when that predicate is false, so a bare
notify_all() never woke it and an immediate message sat until the next
quarter-hour tick.

m_wake_requested is the predicate's second term. m_stopping means leave;
this means an immediate message is waiting and fifteen minutes is too long
to hold it — which is exactly what Part B's verification link is: a thing
someone presses a button for and then sits waiting on."
```

---

### Task 2: the `auth` domain's first migration and the email columns

**Files:**
- Modify: `src/auth/user.hpp`
- Modify: `src/auth/user_db.cpp` (the constructor's `db::migrator::run` call)
- Create: `src/auth/auth_migrations.hpp`
- Create: `src/auth/auth_migrations.cpp`
- Test: `tests/test_auth_migration.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `db::migrator::migration`, `db::migrator::sql_migration`, `db::migrator::run`, `db::migrator::current_version` (`src/db/migrator.hpp`).
- Produces: `std::vector<db::migrator::migration> auth::part_b_migrations();`; `user_record` gains `std::string email;` and `Wt::WDateTime email_verified_at;`.

**Read first:** `tests/test_task_migration.cpp` — the `tasks` domain's version-2 migration and its schema-equality test are the worked precedent for this entire task. `src/tasks/task_db.cpp`'s `part_b_migrations()` is the shape to copy.

- [ ] **Step 1: Write the failing test**

Create `tests/test_auth_migration.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <unistd.h>

#include "auth/user_db.hpp"
#include "db/migrator.hpp"

namespace
{
	std::filesystem::path temp_path(const std::string& stem)
	{
		return std::filesystem::temp_directory_path() /
		       (stem + "-" + std::to_string(::getpid()) + ".sqlite3");
	}

	// Every column of a table, as SQLite reports it. Comparing these is how
	// "an upgraded database and a fresh one are the same database" becomes an
	// assertion rather than a hope.
	std::set<std::string> columns_of(const std::string& db_path, const std::string& table)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));

		std::set<std::string> out;
		Wt::Dbo::Transaction  t{session};
		// pragma_table_info is a table-valued function, so this reads as an
		// ordinary query rather than needing a separate pragma statement.
		for(const auto& name:
		    session.query<std::string>("select name from pragma_table_info('" + table + "')").resultList())
		{
			out.insert(name);
		}
		t.commit();
		return out;
	}
} // namespace

TEST_CASE("a fresh auth database is stamped at the current version")
{
	const auto path = temp_path("auth-fresh");
	std::filesystem::remove(path);

	{
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 2);
	}

	std::filesystem::remove(path);
}

TEST_CASE("an auth database created before the email columns is upgraded in place")
{
	// The path that actually matters. northtown.db holds every account, the
	// whole task board and every contact submission, and CLAUDE.md forbids
	// deleting it to re-seed — so the upgrade is the only route a live
	// database can take.
	const auto path = temp_path("auth-upgrade");
	std::filesystem::remove(path);

	// Build the PRE-Part-B schema by hand: auth_user without the two new
	// columns, stamped at the baseline.
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{session};
		session.execute(
		  "create table \"auth_user\" ("
		  "\"id\" integer primary key autoincrement, \"version\" integer not null, "
		  "\"username\" text not null, \"display_name\" text not null, "
		  "\"password_hash\" text not null, \"role_name\" text not null, "
		  "\"created_at\" text)");
		session.execute("create table \"schema_version\" (\"domain\" text primary key, \"version\" integer not null)");
		session.execute("insert into schema_version (domain, version) values ('auth', 1)");
		t.commit();
	}

	long long id = 0;
	{
		// Opening it runs the migration.
		auth::user_db db{path.string()};
		CHECK(db.schema_version() == 2);

		// And the rows that were there before still work.
		const auto created = db.create_user("rivera", "Coach Rivera", auth::role::coach, 0);
		REQUIRE(created.has_value());
		id = created->user_id;
	}

	const auto upgraded = columns_of(path.string(), "auth_user");
	CHECK(upgraded.contains("email"));
	CHECK(upgraded.contains("email_verified_at"));

	std::filesystem::remove(path);
	CHECK(id > 0);
}

TEST_CASE("an upgraded auth database has the same columns as a fresh one")
{
	// The single highest-value assertion in this task: a migration that
	// produces a DIFFERENT shape from createTables() is a database that works
	// today and breaks on whatever the next migration assumes.
	const auto fresh_path   = temp_path("auth-shape-fresh");
	const auto upgraded_path = temp_path("auth-shape-upgraded");
	std::filesystem::remove(fresh_path);
	std::filesystem::remove(upgraded_path);

	{
		auth::user_db fresh{fresh_path.string()};
		CHECK(fresh.schema_version() == 2);
	}

	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(upgraded_path.string()));
		Wt::Dbo::Transaction t{session};
		session.execute(
		  "create table \"auth_user\" ("
		  "\"id\" integer primary key autoincrement, \"version\" integer not null, "
		  "\"username\" text not null, \"display_name\" text not null, "
		  "\"password_hash\" text not null, \"role_name\" text not null, "
		  "\"created_at\" text)");
		session.execute("create table \"schema_version\" (\"domain\" text primary key, \"version\" integer not null)");
		session.execute("insert into schema_version (domain, version) values ('auth', 1)");
		t.commit();
	}
	{
		auth::user_db upgraded{upgraded_path.string()};
		CHECK(upgraded.schema_version() == 2);
	}

	CHECK(columns_of(fresh_path.string(), "auth_user") == columns_of(upgraded_path.string(), "auth_user"));

	std::filesystem::remove(fresh_path);
	std::filesystem::remove(upgraded_path);
}
```

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL — either to compile (no `schema_version()` on `user_db`) or on the version being 1.

- [ ] **Step 3: Add the columns to `src/auth/user.hpp`**

Add the two fields to `user_record`, and their `persist` lines:

```cpp
	// Optional, and never prompted for. Most members of this team are minors;
	// an email address is a choice they make, and an account without one is
	// fully functional forever.
	//
	// This replaces the comment that used to say there is deliberately no
	// email column at all. That reasoning was correct for a sub-project that
	// sent no mail — this is a decision to change it, not a correction of an
	// error.
	//
	// Empty means no address, exactly as an empty password_hash means no
	// password. A null email_verified_at means the address is not verified,
	// and UNVERIFIED IS TREATED EXACTLY AS ABSENT by every sender: a claim
	// link is a complete account takeover, so mailing one to an address
	// nobody proved they hold would hand the account over.
	std::string   email;
	Wt::WDateTime email_verified_at;
```

and inside `persist`:

```cpp
		Wt::Dbo::field(a, email, "email");
		Wt::Dbo::field(a, email_verified_at, "email_verified_at");
```

Rewrite the file-level comment above `user_record` that currently says there is deliberately no email column — do not delete it, replace it with what is true now, and say that the change was a decision.

- [ ] **Step 4: Write `src/auth/auth_migrations.hpp`**

```cpp
#pragma once

#include <vector>

#include "db/migrator.hpp"

namespace auth
{
	// The auth domain's migrations. Empty until Part B: every auth database in
	// existence got its schema from createTables() and none had ever been
	// upgraded.
	//
	// The upgrade path is the one that matters. northtown.db holds every
	// account, the whole task board and every contact submission, and
	// CLAUDE.md forbids deleting it to re-seed — so a live database can only
	// reach the new schema through here.
	std::vector<db::migrator::migration> part_b_migrations();
} // namespace auth
```

- [ ] **Step 5: Write `src/auth/auth_migrations.cpp`**

```cpp
#include "auth/auth_migrations.hpp"

namespace auth
{
	std::vector<db::migrator::migration> part_b_migrations()
	{
		return {
		  db::migrator::sql_migration(2, "auth_user gains an optional email address",
		                              "alter table \"auth_user\" add column \"email\" text not null default ''"),
		  db::migrator::sql_migration(
		    2 + 0, "auth_user gains the email verification timestamp",
		    "alter table \"auth_user\" add column \"email_verified_at\" text"),
		};
	}
} // namespace auth
```

**Note for the implementer:** two `alter table` statements cannot share a version number — `db::migrator` requires strictly increasing versions. Read `src/db/migrator.hpp` and decide between (a) one migration at version 2 whose `apply` runs both statements, or (b) versions 2 and 3. **Prefer (a)**, one version for one logical change, and make the test's expected `schema_version()` match whichever you choose. The code above is deliberately wrong on this point so you cannot copy it without reading the migrator's contract; fix it.

Also: `alter table ... add column "email" text not null default ''` gives existing rows the empty string, which is what "no address" means. The verified timestamp column is nullable with no default, which is what "not verified" means.

- [ ] **Step 6: Wire it into `src/auth/user_db.cpp`**

Change the constructor's migration call from the empty list:

```cpp
		db::migrator::run(m_dbo, "auth", part_b_migrations());
```

Add `#include "auth/auth_migrations.hpp"` and, if `user_db` has no `schema_version()` yet, add one mirroring `task_db`'s:

```cpp
	int user_db::schema_version() { return db::migrator::current_version(m_dbo, "auth"); }
```

with its declaration in `user_db.hpp`.

- [ ] **Step 7: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_auth_migration — the auth domain's FIRST migration. The upgrade path
# is the only one a live northtown.db can take (CLAUDE.md forbids deleting it
# to re-seed), and the schema-equality case is the highest-value assertion
# here: a migration that produces a different shape from createTables() works
# today and breaks on whatever the next migration assumes.
add_executable(test_auth_migration test_auth_migration.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_auth_migration PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_auth_migration PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_auth_migration)
```

- [ ] **Step 8: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "fresh auth database|upgraded in place|same columns as a fresh"
```

Expected: 3 tests, PASS.

- [ ] **Step 9: Break the code and confirm the tests catch it**

Change the `email_verified_at` migration's SQL to add a column named `email_verified` instead, rebuild, re-run.

Expected: "an upgraded auth database has the same columns as a fresh one" FAILS — which is exactly the drift this test exists to catch. Restore, `touch src/auth/auth_migrations.cpp`, rebuild.

- [ ] **Step 10: Run the whole suite**

```bash
ctest --test-dir build
```

Expected: every test passes. If an existing auth test fails on the new columns, read it before changing it — a real regression here is more likely than a stale expectation.

- [ ] **Step 11: Commit**

```bash
git add src/auth/user.hpp src/auth/auth_migrations.hpp src/auth/auth_migrations.cpp src/auth/user_db.cpp src/auth/user_db.hpp tests/test_auth_migration.cpp tests/CMakeLists.txt
git commit -m "feat(auth): the auth domain's first migration, and the email columns

Every auth database in existence got its schema from createTables() and
none had ever been upgraded — db::migrator::run was called with an empty
list. That changes here, and the upgrade is the path that matters:
northtown.db holds every account, the whole task board and every contact
submission, and CLAUDE.md forbids deleting it to re-seed.

user.hpp's 'there is deliberately no email column' comment is rewritten
rather than deleted. The reasoning was correct for a sub-project that sent
no mail; this is a decision to change it, not a correction.

The schema-equality test is the one to keep if any of these go: a migration
that produces a different shape from createTables() works today and breaks
on whatever the next migration assumes."
```

---

### Task 3: the verification token and `user_db`'s email surface

**Files:**
- Create: `src/auth/verification_token.hpp`
- Modify: `src/auth/user_db.hpp`
- Modify: `src/auth/user_db.cpp`
- Test: `tests/test_user_email.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `user_record` with `email` and `email_verified_at` (Task 2); the existing private helpers `random_token_hex()`, `sha256_hex()`, `record_event_locked(actor_id, user_id, event)` in `user_db.cpp`.
- Produces, on `auth::user_db`:
  - `enum class email_error { none, not_found, not_permitted, invalid_address };`
  - `email_error set_email(long long user_id, const std::string& address, long long actor_id);`
  - `email_error remove_email(long long user_id, long long actor_id);`
  - `struct email_state { std::string address; bool verified{false}; };`
  - `email_state email_for(long long user_id);`
  - `std::optional<std::string> verified_email(long long user_id);`
  - `std::expected<std::string, email_error> mint_verification_token(long long user_id);`
  - `bool redeem_verification(const std::string& raw_token);`
  - `inline constexpr int verification_lifetime_days = 7;`
- Also produces `struct verification_token_record` mapped as `"auth_verification_token"`.

**Read first:** `src/auth/claim_token.hpp` and `user_db::mint_claim_token` / `redeem_claim` in `src/auth/user_db.cpp`. This task mirrors them deliberately: same hashing rule (raw value returned once, only the SHA-256 stored), same expiry shape.

- [ ] **Step 1: Write the failing test**

Create `tests/test_user_email.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "auth/role.hpp"
#include "auth/user_db.hpp"

namespace
{
	long long make_member(auth::user_db& db, const std::string& username)
	{
		const auto created = db.create_user(username, username, auth::role::student, 0);
		REQUIRE(created.has_value());
		return created->user_id;
	}
} // namespace

TEST_CASE("an account starts with no email and is not verified")
{
	// The default, and the state most accounts will stay in forever. Nothing
	// prompts for an address.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");

	const auto state = db.email_for(id);
	CHECK(state.address.empty());
	CHECK_FALSE(state.verified);
	CHECK_FALSE(db.verified_email(id).has_value());
}

TEST_CASE("setting an address stores it UNVERIFIED")
{
	// The security boundary. An address nobody has proved they hold must be
	// invisible to every sender — a claim link is a complete account takeover.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");

	CHECK(db.set_email(id, "ada@example.org", id) == auth::email_error::none);

	const auto state = db.email_for(id);
	CHECK(state.address == "ada@example.org");
	CHECK_FALSE(state.verified);
	// The whole point: present but unverified reads as absent to a sender.
	CHECK_FALSE(db.verified_email(id).has_value());
}

TEST_CASE("redeeming a verification token verifies the address, once")
{
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", id) == auth::email_error::none);

	const auto token = db.mint_verification_token(id);
	REQUIRE(token.has_value());

	CHECK(db.redeem_verification(*token));

	CHECK(db.email_for(id).verified);
	REQUIRE(db.verified_email(id).has_value());
	CHECK(*db.verified_email(id) == "ada@example.org");

	// Single use, exactly as a claim token is: a link that keeps working is a
	// link that keeps being a way in.
	CHECK_FALSE(db.redeem_verification(*token));
}

TEST_CASE("an unknown or malformed verification token is refused")
{
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", id) == auth::email_error::none);

	CHECK_FALSE(db.redeem_verification("not-a-real-token"));
	CHECK_FALSE(db.redeem_verification(""));
	CHECK_FALSE(db.email_for(id).verified);
}

TEST_CASE("changing the address un-verifies it and kills outstanding tokens")
{
	// Otherwise someone could verify an address they control, change it to
	// somebody else's, and keep the verified flag — which is a way to have the
	// site mail a takeover link to an address its owner never proved.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", id) == auth::email_error::none);

	const auto token = db.mint_verification_token(id);
	REQUIRE(token.has_value());
	REQUIRE(db.redeem_verification(*token));
	REQUIRE(db.email_for(id).verified);

	CHECK(db.set_email(id, "someone-else@example.org", id) == auth::email_error::none);

	CHECK(db.email_for(id).address == "someone-else@example.org");
	CHECK_FALSE(db.email_for(id).verified);
	CHECK_FALSE(db.verified_email(id).has_value());
}

TEST_CASE("an outstanding token does not survive an address change")
{
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", id) == auth::email_error::none);

	const auto token = db.mint_verification_token(id);
	REQUIRE(token.has_value());

	// The address moves before the first link is followed.
	REQUIRE(db.set_email(id, "moved@example.org", id) == auth::email_error::none);

	// The old link must not verify the NEW address.
	CHECK_FALSE(db.redeem_verification(*token));
	CHECK_FALSE(db.email_for(id).verified);
}

TEST_CASE("removing the address clears it and its verification")
{
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", id) == auth::email_error::none);
	const auto token = db.mint_verification_token(id);
	REQUIRE(token.has_value());
	REQUIRE(db.redeem_verification(*token));

	CHECK(db.remove_email(id, id) == auth::email_error::none);

	CHECK(db.email_for(id).address.empty());
	CHECK_FALSE(db.email_for(id).verified);
	CHECK_FALSE(db.verified_email(id).has_value());
}

TEST_CASE("an address with no @ is refused, and nothing is stored")
{
	// Deliberately the shallowest possible check. A regex that tries to decide
	// what a valid address looks like refuses real ones; the actual proof that
	// an address works is that its owner followed the link sent to it.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");

	CHECK(db.set_email(id, "not-an-address", id) == auth::email_error::invalid_address);
	CHECK(db.set_email(id, "", id) == auth::email_error::invalid_address);
	CHECK(db.email_for(id).address.empty());
}

TEST_CASE("only the account holder or a manager may change an address")
{
	auth::user_db db{":memory:"};
	const auto    ada   = make_member(db, "ada");
	const auto    grace = make_member(db, "grace");

	// A member editing somebody else's account.
	CHECK(db.set_email(ada, "hijack@example.org", grace) == auth::email_error::not_permitted);
	CHECK(db.email_for(ada).address.empty());
}

TEST_CASE("two accounts may hold the same address")
{
	// No uniqueness constraint, deliberately. Reset looks up by USERNAME, so
	// uniqueness buys nothing — and enforcing it would disclose that some
	// other account already uses that address.
	auth::user_db db{":memory:"};
	const auto    ada   = make_member(db, "ada");
	const auto    grace = make_member(db, "grace");

	CHECK(db.set_email(ada, "shared@example.org", ada) == auth::email_error::none);
	CHECK(db.set_email(grace, "shared@example.org", grace) == auth::email_error::none);

	CHECK(db.email_for(ada).address == "shared@example.org");
	CHECK(db.email_for(grace).address == "shared@example.org");
}

TEST_CASE("setting, verifying and removing an address are all recorded in the audit")
{
	// Same rule every other account change follows: an admin reading the
	// history must be able to see that an address was attached, proved, or
	// taken off.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");

	REQUIRE(db.set_email(id, "ada@example.org", id) == auth::email_error::none);
	const auto token = db.mint_verification_token(id);
	REQUIRE(token.has_value());
	REQUIRE(db.redeem_verification(*token));
	REQUIRE(db.remove_email(id, id) == auth::email_error::none);

	const auto events = db.events_for(id);
	const auto has = [&events](const std::string& type) {
		return std::any_of(events.begin(), events.end(),
		                   [&type](const auto& e) { return e.event_type == type; });
	};
	CHECK(has("email_set"));
	CHECK(has("email_verified"));
	CHECK(has("email_removed"));
}
```

Add `#include <algorithm>` at the top of the test file for `std::any_of`.

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — no `email_error`, no `set_email`.

- [ ] **Step 3: Write `src/auth/verification_token.hpp`**

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// A single-use proof that somebody reads the address they typed.
//
// Deliberately the same shape as claim_token_record, including the hashing
// rule: the raw value is returned once and only its SHA-256 is stored, so a
// stolen database does not yield working links.
//
// `address` is stored alongside the user id on purpose. Verification proves a
// specific address, not "whatever address this account happens to hold when
// the link is opened" — otherwise changing the address after requesting a link
// would let the old link verify the new one.
struct verification_token_record
{
	std::string   token_hash;
	long long     user_id{0};
	std::string   address;
	Wt::WDateTime expires_at;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, token_hash, "token_hash");
		Wt::Dbo::field(a, user_id, "user_id");
		Wt::Dbo::field(a, address, "address");
		Wt::Dbo::field(a, expires_at, "expires_at");
	}
};
```

**Note for the implementer:** because this is a NEW table, it must be created by the same migration that adds the columns in Task 2 — a live database will not get it from `createTables()`. Add its `create table` to Task 2's migration if you have already run it, or fold it in if you are doing these together. The schema-equality test in Task 2 covers `auth_user`; extend it to compare this table too.

- [ ] **Step 4: Declare the surface in `src/auth/user_db.hpp`**

```cpp
	inline constexpr int verification_lifetime_days = 7;

	// Why a change to an address failed. Distinct from admin_error because
	// these are a member's own actions on their own account, not an
	// administrator's on someone else's.
	enum class email_error
	{
		none,
		not_found,
		// The actor is neither the account holder nor a manage_users holder.
		not_permitted,
		// The address does not contain an '@'. Deliberately the shallowest
		// possible check: a regex that decides what a valid address looks like
		// refuses real ones, and the actual proof is that its owner follows
		// the link.
		invalid_address,
	};

	struct email_state
	{
		std::string address;
		bool        verified{false};
	};
```

and on the class:

```cpp
		// An address is optional and never prompted for. Setting one always
		// leaves it UNVERIFIED, and clears any outstanding verification token
		// — otherwise a link minted for the previous address would verify the
		// new one.
		email_error set_email(long long user_id, const std::string& address, long long actor_id);
		email_error remove_email(long long user_id, long long actor_id);

		// What the member's own screen shows: the address as typed, and
		// whether it has been proved.
		email_state email_for(long long user_id);

		// What a SENDER asks. Empty unless an address is present AND verified:
		// unverified and absent are the same answer, because a claim link is a
		// complete account takeover and mailing one to an unproved address
		// hands the account over.
		std::optional<std::string> verified_email(long long user_id);

		// The raw token, returned once and never stored — only its SHA-256 is.
		// Mirrors mint_claim_token exactly.
		std::expected<std::string, email_error> mint_verification_token(long long user_id);

		// True when the token was current and its address still matches the
		// one on the account. Single use: the row is removed on success.
		bool redeem_verification(const std::string& raw_token);

		int schema_version();
```

- [ ] **Step 5: Implement in `src/auth/user_db.cpp`**

Map the new record in the constructor, beside the others:

```cpp
		m_dbo.mapClass<verification_token_record>("auth_verification_token");
```

Then the functions. Use the file's existing private helpers rather than writing new ones — `random_token_hex()`, `sha256_hex()`, `record_event_locked()`, and whatever actor check `change_role` uses:

```cpp
	namespace
	{
		// The shallowest check that is still worth making. Anything more
		// clever refuses addresses that work; the real proof of an address is
		// that somebody reads mail sent to it.
		bool looks_like_an_address(const std::string& value)
		{
			const auto at = value.find('@');
			return at != std::string::npos && at > 0 && at + 1 < value.size();
		}
	} // namespace

	email_error user_db::set_email(long long user_id, const std::string& address, long long actor_id)
	{
		if(!looks_like_an_address(address))
		{
			return email_error::invalid_address;
		}

		Wt::Dbo::Transaction t{m_dbo};

		auto user = m_dbo.find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return email_error::not_found;
		}
		// The holder themselves, or somebody who administers accounts.
		if(actor_id != user_id && !actor_is_permitted_locked(actor_id))
		{
			return email_error::not_permitted;
		}

		user.modify()->email = address;
		// ALWAYS unverified, even if the address is unchanged. Re-typing the
		// same address is not proof of anything, and treating it as a no-op
		// would leave a verified flag attached to a value the caller believes
		// they just re-entered.
		user.modify()->email_verified_at = Wt::WDateTime{};

		// Any outstanding link is for the previous address. Leaving it alive
		// would let it verify the new one.
		for(auto row: m_dbo.find<verification_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}

		record_event_locked(actor_id, user_id, "email_set");

		t.commit();
		return email_error::none;
	}

	email_error user_db::remove_email(long long user_id, long long actor_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto user = m_dbo.find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return email_error::not_found;
		}
		if(actor_id != user_id && !actor_is_permitted_locked(actor_id))
		{
			return email_error::not_permitted;
		}

		user.modify()->email             = "";
		user.modify()->email_verified_at = Wt::WDateTime{};

		for(auto row: m_dbo.find<verification_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}

		record_event_locked(actor_id, user_id, "email_removed");

		t.commit();
		return email_error::none;
	}

	email_state user_db::email_for(long long user_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 user = m_dbo.find<user_record>().where("id = ?").bind(user_id).resultValue();

		email_state state;
		if(user)
		{
			state.address  = user->email;
			state.verified = !user->email.empty() && user->email_verified_at.isValid();
		}
		t.commit();
		return state;
	}

	std::optional<std::string> user_db::verified_email(long long user_id)
	{
		const auto state = email_for(user_id);
		if(!state.verified)
		{
			return std::nullopt;
		}
		return state.address;
	}

	std::expected<std::string, email_error> user_db::mint_verification_token(long long user_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto user = m_dbo.find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return std::unexpected{email_error::not_found};
		}
		if(user->email.empty())
		{
			return std::unexpected{email_error::invalid_address};
		}

		const auto raw    = random_token_hex();
		auto       token  = std::make_unique<verification_token_record>();
		token->token_hash = sha256_hex(raw);
		token->user_id    = user_id;
		// The address is captured HERE, so this link proves THIS address and
		// not whatever the account holds when it is opened.
		token->address    = user->email;
		token->expires_at = Wt::WDateTime::currentDateTime().addDays(verification_lifetime_days);
		m_dbo.add(std::move(token));

		t.commit();
		return raw;
	}

	bool user_db::redeem_verification(const std::string& raw_token)
	{
		if(raw_token.empty())
		{
			return false;
		}

		Wt::Dbo::Transaction t{m_dbo};

		auto row = m_dbo.find<verification_token_record>()
		             .where("token_hash = ?")
		             .bind(sha256_hex(raw_token))
		             .resultValue();
		if(!row)
		{
			return false;
		}
		if(row->expires_at < Wt::WDateTime::currentDateTime())
		{
			return false;
		}

		auto user = m_dbo.find<user_record>().where("id = ?").bind(row->user_id).resultValue();
		if(!user)
		{
			return false;
		}
		// The address must still be the one this link was minted for. If it
		// changed, set_email already deleted this row — this is the second
		// guard, for the case where two links raced.
		if(user->email != row->address)
		{
			return false;
		}

		user.modify()->email_verified_at = Wt::WDateTime::currentDateTime();
		row.remove();
		record_event_locked(row->user_id, row->user_id, "email_verified");

		t.commit();
		return true;
	}
```

**Note for the implementer:** `actor_is_permitted_locked` is the existing helper `change_role` uses; check its exact name and signature in the file and use whatever is there. If it does not exist under that name, use the same check `change_role` performs. Do NOT invent a new authority rule.

Also note `record_event_locked(row->user_id, ...)` is called AFTER `row.remove()` in the code above — read the row's fields into locals BEFORE removing it, or you are reading a removed row.

- [ ] **Step 6: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_user_email — the optional account address: stored unverified, proved
# once by a single-use token, un-verified again by any change, and invisible
# to senders until proved. verified_email() is the function every sender
# asks, and "present but unverified reads as absent" is the assertion that
# matters most in this file.
add_executable(test_user_email test_user_email.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_user_email PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_user_email PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_user_email)
```

- [ ] **Step 7: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "starts with no email|stores it UNVERIFIED|verifies the address, once|unknown or malformed verification|un-verifies it and kills|does not survive an address change|clears it and its verification|no @ is refused|account holder or a manager|same address|recorded in the audit"
```

Expected: 11 tests, all PASS.

- [ ] **Step 8: Break the code and confirm the tests catch it**

In `verified_email`, return `state.address` unconditionally instead of checking `state.verified`. Rebuild, re-run.

Expected: "setting an address stores it UNVERIFIED" FAILS — this is the security boundary of the whole part, and it must be the assertion that catches this. Restore, `touch src/auth/user_db.cpp`, rebuild.

- [ ] **Step 9: Run the whole suite**

```bash
ctest --test-dir build
```

- [ ] **Step 10: Commit**

```bash
git add src/auth/verification_token.hpp src/auth/user_db.hpp src/auth/user_db.cpp tests/test_user_email.cpp tests/CMakeLists.txt
git commit -m "feat(auth): an optional, verifiable account email address

Setting an address always leaves it UNVERIFIED, and verified_email() —
the function every sender asks — answers nothing until it is proved.
Present-but-unverified and absent are the same answer, because a claim
link is a complete account takeover and mailing one to an address nobody
proved they hold would hand the account over.

The token mirrors claim_token_record, including the hashing rule, and
additionally stores the address it was minted for: verification proves a
specific address, not whatever the account happens to hold when the link
is opened. Changing the address un-verifies it and deletes outstanding
tokens; redeem checks the address again for the case where two links raced.

Two accounts may share an address. Reset looks up by username so
uniqueness buys nothing, and enforcing it would disclose that some other
account already uses that address."
```

---

### Task 4: the `/verify/<token>` route and page

**Files:**
- Modify: `src/paths.hpp`
- Create: `src/pages/verify_page.hpp`
- Create: `src/pages/verify_page.cpp`
- Modify: `src/northtown_app.cpp` (add `try_verify_path`, call it beside `try_claim_path`)
- Modify: `src/northtown_app.hpp`
- Test: `tests/test_verify_page.cpp`
- Modify: `tests/test_paths.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `auth::user_db::redeem_verification(const std::string& raw_token) -> bool` (Task 3).
- Produces: `paths::verify_prefix` (`"/verify/"`), an 11th entry in `paths::claimed_prefixes`; `class verify_page: public Wt::WContainerWidget` with `verify_page(const std::string& raw_token, auth::user_db& users)`.

**Read first:** `src/pages/claim_page.{hpp,cpp}` and `northtown_app::try_claim_path`. This route is the same shape and should read like it.

- [ ] **Step 1: Write the failing test**

Add to `tests/test_paths.cpp`:

```cpp
TEST_CASE("verify is a reserved prefix, so no page can take that slug")
{
	// seed_loader.cpp fails loudly when a page slug collides with one of
	// these, and /verify/<token> is dispatched before page lookup — so a page
	// at that slug would be unreachable in a way nobody would diagnose
	// quickly.
	CHECK(paths::claimed_prefixes.size() == 11);
	CHECK(paths::reserved_slugs().contains("verify"));
}
```

Create `tests/test_verify_page.cpp`:

```cpp
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "pages/verify_page.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}
} // namespace

TEST_CASE("a valid verification link confirms the address and says so")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(created.has_value());
	REQUIRE(db.set_email(created->user_id, "ada@example.org", created->user_id) == auth::email_error::none);
	const auto token = db.mint_verification_token(created->user_id);
	REQUIRE(token.has_value());

	verify_page page{*token, db};

	CHECK(db.email_for(created->user_id).verified);
	CHECK(render(page).find("confirmed") != std::string::npos);
}

TEST_CASE("an invalid verification link explains itself rather than 404ing")
{
	// Same reasoning claim_page's own comment gives: the person following the
	// link did nothing wrong, and a 404 reads as "this site is broken".
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};

	verify_page page{"not-a-real-token", db};

	const auto html = render(page);
	CHECK(html.find("no longer valid") != std::string::npos);
	CHECK(html.find("confirmed") == std::string::npos);
}

TEST_CASE("the page never prints the token it was given")
{
	// A verification link is a capability. Echoing it into the page puts it in
	// browser history, in a screenshot, and in any referrer that follows.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(created.has_value());
	REQUIRE(db.set_email(created->user_id, "ada@example.org", created->user_id) == auth::email_error::none);
	const auto token = db.mint_verification_token(created->user_id);
	REQUIRE(token.has_value());

	verify_page page{*token, db};

	CHECK(render(page).find(*token) == std::string::npos);
}

TEST_CASE("the page never prints the address either")
{
	// It is person-identifying data, and the person reading this page already
	// knows which address they used — printing it only helps whoever else is
	// looking at the screen.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(created.has_value());
	REQUIRE(db.set_email(created->user_id, "ada@example.org", created->user_id) == auth::email_error::none);
	const auto token = db.mint_verification_token(created->user_id);
	REQUIRE(token.has_value());

	verify_page page{*token, db};

	CHECK(render(page).find("ada@example.org") == std::string::npos);
}
```

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL — `paths::claimed_prefixes.size()` is 10, and `pages/verify_page.hpp` does not exist.

- [ ] **Step 3: Reserve the prefix in `src/paths.hpp`**

Add beside `claim_prefix`:

```cpp
	inline constexpr std::string_view verify_prefix = "/verify/";
```

and grow the array to 11, adding the entry with a comment in the style of the ones already there:

```cpp
	inline constexpr std::array<std::string_view, 11> claimed_prefixes{
	  media_prefix,      // "/asset/"
	  claim_prefix,      // "/claim/"
	  verify_prefix,     // "/verify/"
	  robot_prefix,      // "/robots/"
	  admin_prefix,      // "/admin/"
	  tasks_prefix,      // "/tasks/"
	  attachment_prefix, // "/attachment/"
	  "/css/",
	  "/js/",
	  "/fonts/",
	  "/wt-resources/",
	};
```

- [ ] **Step 4: Write `src/pages/verify_page.hpp`**

```cpp
#pragma once

#include <Wt/WContainerWidget.h>

#include <string>

#include "auth/user_db.hpp"

// The page behind an email verification link.
//
// Deliberately shaped like claim_page: it redeems on CONSTRUCTION and then
// renders what happened, because there is nothing for the person to do here
// beyond arriving. An invalid link renders an explanation rather than a 404 —
// whoever followed it did nothing wrong, and a 404 reads as "this site is
// broken".
//
// It prints neither the token nor the address. The token is a capability, and
// echoing it puts it in browser history and in any screenshot; the address is
// person-identifying data the reader already knows.
class verify_page: public Wt::WContainerWidget
{
public:
	verify_page(const std::string& raw_token, auth::user_db& users);
};
```

- [ ] **Step 5: Write `src/pages/verify_page.cpp`**

```cpp
#include "pages/verify_page.hpp"

#include <Wt/WText.h>

verify_page::verify_page(const std::string& raw_token, auth::user_db& users)
{
	setStyleClass("verify-page");

	const bool confirmed = users.redeem_verification(raw_token);

	auto* const heading = addNew<Wt::WText>();
	heading->setInline(false);
	heading->setHtmlTagName("h1");
	// Plain before setText, always — the house rule this project has shipped
	// wrong more than once.
	heading->setTextFormat(Wt::TextFormat::Plain);
	heading->setText(confirmed ? "Email address confirmed" : "That link is no longer valid");

	auto* const body = addNew<Wt::WText>();
	body->setInline(false);
	body->setHtmlTagName("p");
	body->setTextFormat(Wt::TextFormat::Plain);
	body->setText(confirmed
	                ? "Your email address is confirmed. The site can now send you a password reset "
	                  "link and, if you turn them on, task notifications."
	                : "This link may already have been used, it may have expired, or the address on "
	                  "the account may have changed since it was sent. Sign in and ask for a new one "
	                  "from the Members page.");
}
```

- [ ] **Step 6: Dispatch the route in `src/northtown_app.cpp`**

Add the declaration to `src/northtown_app.hpp` beside `try_claim_path`:

```cpp
	bool try_verify_path(const std::string& path);
```

Add the function immediately after `try_claim_path`, and call it in the same place `try_claim_path` is called (find that call site and add the new one beside it, in the same if-chain):

```cpp
bool northtown_app::try_verify_path(const std::string& path)
{
	if(!path.starts_with(paths::verify_prefix))
	{
		return false;
	}

	setTitle("Confirm your email address | Northtown Robotics");
	// Valid or not, this is a real page — see claim_page's identical comment.
	setInternalPathValid(true);
	m_shell->set_active("");
	m_shell->content()->addNew<verify_page>(path.substr(paths::verify_prefix.size()), *m_users);
	return true;
}
```

Add `#include "pages/verify_page.hpp"` to `src/northtown_app.cpp`.

- [ ] **Step 7: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_verify_page — the page behind a verification link: it confirms on
# arrival, explains an invalid link rather than 404ing (whoever followed it
# did nothing wrong), and prints neither the token nor the address.
add_executable(test_verify_page test_verify_page.cpp
  ${CMAKE_SOURCE_DIR}/src/pages/verify_page.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_verify_page PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_verify_page PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_verify_page)
```

- [ ] **Step 8: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "verify is a reserved prefix|valid verification link|invalid verification link|never prints the token|never prints the address"
```

Expected: 5 tests, all PASS.

- [ ] **Step 9: Break the code and confirm the tests catch it**

Change `verify_page`'s heading to append the token: `heading->setText(std::string{"Email address confirmed: "} + raw_token);`. Rebuild, re-run.

Expected: "the page never prints the token it was given" FAILS. Restore, `touch src/pages/verify_page.cpp`, rebuild.

- [ ] **Step 10: Run the whole suite**

```bash
ctest --test-dir build
```

Expected: every test passes, **including `test_seed_loader`** — adding a reserved prefix changes what slugs are refused at seed time, and if a shipped page uses the slug `verify` this is where you find out.

- [ ] **Step 11: Commit**

```bash
git add src/paths.hpp src/pages/verify_page.hpp src/pages/verify_page.cpp src/northtown_app.hpp src/northtown_app.cpp tests/test_verify_page.cpp tests/test_paths.cpp tests/CMakeLists.txt
git commit -m "feat(auth): the /verify/<token> route and its page

The eleventh claimed prefix, dispatched before page lookup exactly as
/claim/ is — so seed_loader now reserves 'verify' as a page slug and fails
loudly if one ever collides.

The page redeems on construction and renders what happened, because there
is nothing to do here beyond arriving. An invalid link gets an explanation
rather than a 404: whoever followed it did nothing wrong, and a 404 reads
as 'this site is broken'.

It prints neither the token nor the address. The token is a capability —
echoing it puts it in browser history and in any screenshot — and the
address is person-identifying data the reader already knows."
```

---

### Task 5: the member's email panel on `/members`

**Files:**
- Modify: `src/widgets/members_section.hpp`
- Modify: `src/widgets/members_section.cpp`
- Modify: `src/render_context.hpp` *(or wherever `make_members_section`'s dependencies are assembled — find the real call site)*
- Test: `tests/test_members_section.cpp`

**Interfaces:**
- Consumes: `auth::user_db::set_email/remove_email/email_for/mint_verification_token` and `auth::email_error`, `auth::email_state` (Task 3); `mail::service::send_now(const mail::message&)` (Task 1); `paths::verify_prefix` (Task 4); the existing `contact::rate_limiter`.
- Produces: `void members_section::build_email_panel(Wt::WContainerWidget* panel);` and the widget ids `email-address`, `email-save`, `email-remove`, `email-status`, `email-summary`.

**Read first:** `members_section::build_task_preferences` in the same file — a member-editable panel that already exists, with the surrounding conventions (form fields, live region, how it re-reads state).

**A dependency note:** `members_section` needs a way to send. Take a `mail::service&` by reference, stored as a member, exactly as it takes `auth::user_db&` — NOT through `render_context`, which is a stack local that dies when the render returns and has already caused one use-after-return in this project (see `task_editor.hpp`'s class comment). If `mail::service` is not currently reachable from where `make_members_section` is called, thread it through the same way `tasks_store` is.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_members_section.cpp`:

```cpp
TEST_CASE("a signed-in member with no address is offered one, without being nagged")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg; // unconfigured: no mail leaves, panel still works
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto created = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(created.has_value());

	auth::session_data session;
	session.logged_in   = true;
	session.user_id     = created->user_id;
	session.username    = "ada";
	session.display_name = "Ada";
	session.user_role   = auth::role::student;

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service);

	const auto html = render(*widget);
	// The field exists...
	CHECK(find_by_id(widget.get(), "email-address") != nullptr);
	// ...and the copy says it is optional. Most members will never set one,
	// and a screen that implies they must is the thing this design refuses.
	CHECK(html.find("optional") != std::string::npos);
}

TEST_CASE("saving an address stores it unverified and reports that it is unconfirmed")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto created = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(created.has_value());

	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = created->user_id;
	session.username     = "ada";
	session.display_name = "Ada";
	session.user_role    = auth::role::student;

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service);

	type_into(widget.get(), "email-address", "ada@example.org");
	click(widget.get(), "email-save");

	const auto state = db.email_for(created->user_id);
	CHECK(state.address == "ada@example.org");
	CHECK_FALSE(state.verified);

	// And the screen says so, rather than implying the address is live.
	const auto html = render(*widget);
	CHECK(html.find("not confirmed") != std::string::npos);
}

TEST_CASE("a malformed address is refused with a message and stores nothing")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto created = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(created.has_value());

	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = created->user_id;
	session.username     = "ada";
	session.display_name = "Ada";
	session.user_role    = auth::role::student;

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service);

	type_into(widget.get(), "email-address", "not-an-address");
	click(widget.get(), "email-save");

	CHECK(db.email_for(created->user_id).address.empty());
	CHECK_FALSE(summary_of(widget.get(), "email-summary").empty());
}

TEST_CASE("removing an address clears it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto created = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(created.has_value());
	REQUIRE(db.set_email(created->user_id, "ada@example.org", created->user_id) == auth::email_error::none);

	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = created->user_id;
	session.username     = "ada";
	session.display_name = "Ada";
	session.user_role    = auth::role::student;

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service);

	click(widget.get(), "email-remove");

	CHECK(db.email_for(created->user_id).address.empty());
}

TEST_CASE("a signed-out visitor is offered no email panel at all")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	auth::session_data session; // signed out

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service);

	CHECK(find_by_id(widget.get(), "email-address") == nullptr);
	CHECK(find_by_id(widget.get(), "email-save") == nullptr);
}
```

**Note for the implementer:** `summary_of` may not exist in this test file — it has `summary_text(root)` for the sign-in summary. Add a small helper alongside it that reads an arbitrary id, or reuse whatever is already there. Do not invent a new pattern; match the file.

Every existing call to `make_members_section` in this test file will need the new `mail_service` argument. Update them all.

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — `make_members_section` takes no `mail::service&`.

- [ ] **Step 3: Thread `mail::service&` to the widget**

Add the parameter to `make_members_section` and to `members_section`'s constructor, store it as a reference member `mail::service& m_mail;`, and update every call site the compiler names. Follow how `tasks::task_db& m_tasks_store` is already threaded — same position in the signature, same kind of member.

- [ ] **Step 4: Build the panel**

In `members_section::build_account_panel`, call a new `build_email_panel(panel)` beside `build_task_preferences(panel)`. Implement it:

```cpp
void members_section::build_email_panel(Wt::WContainerWidget* panel)
{
	auto* const section = panel->addNew<Wt::WContainerWidget>();
	section->setStyleClass("account-email");

	auto* const heading = section->addNew<Wt::WText>();
	heading->setInline(false);
	heading->setHtmlTagName("h3");
	heading->setTextFormat(Wt::TextFormat::Plain);
	heading->setText("Email address (optional)");

	auto* const explain = section->addNew<Wt::WText>();
	explain->setInline(false);
	explain->setStyleClass("field-help");
	explain->setTextFormat(Wt::TextFormat::Plain);
	// Says what it is FOR and that it is a choice. A screen that implies an
	// address is required is exactly what this design refuses — most members
	// of this team are minors and most will never set one.
	explain->setText("You do not need one. If you add an address and confirm it, the site can send "
	                 "you a password reset link, and task notifications if you turn them on. "
	                 "You can remove it at any time.");

	auto* const summary = add_error_summary(section, "email-summary");

	const auto state = m_users.email_for(m_session.user_id);

	auto* const status = section->addNew<Wt::WText>();
	status->setInline(false);
	status->setId("email-status");
	status->setStyleClass("email-status");
	status->setTextFormat(Wt::TextFormat::Plain);
	if(state.address.empty())
	{
		status->setText("No address on this account.");
	}
	else if(state.verified)
	{
		status->setText("Your address is confirmed.");
	}
	else
	{
		// Never implies the address is usable. Unverified is treated exactly
		// as absent by every sender, and the screen must say the same thing
		// the code does.
		status->setText("Your address is not confirmed yet. Check your inbox for the link.");
	}

	const auto field =
	  add_form_field(section, "email-address", "Email address", std::make_unique<Wt::WLineEdit>(), false);
	field.control->setValueText(Wt::WString::fromUTF8(state.address));
	field.control->setAttributeValue("autocomplete", "email");

	auto* const save = section->addNew<Wt::WPushButton>("Save and send a confirmation link");
	save->setId("email-save");
	save->setStyleClass("button button-primary");
	save->clicked().connect([this, summary, field] {
		clear_field_error(field);
		summary->hide();

		const auto typed = field.control->valueText().toUTF8();

		// Both limiters, as sign-in uses them: this button sends mail to an
		// address the person typed, so without a limit it is a way to have the
		// site mail-bomb anyone.
		const auto now = now_ms();
		if(!m_login_ip_limiter.allow(m_source_ip, now) ||
		   !m_login_username_limiter.allow(m_session.username, now))
		{
			summary->setText("Too many attempts. Wait a while and try again.");
			summary->show();
			summary->setFocus();
			return;
		}

		if(m_users.set_email(m_session.user_id, typed, m_session.user_id) != auth::email_error::none)
		{
			set_field_error(field, "That does not look like an email address.");
			summary->setText("Your address was not saved.");
			summary->show();
			summary->setFocus();
			return;
		}

		const auto token = m_users.mint_verification_token(m_session.user_id);
		if(token.has_value())
		{
			mail::message m;
			m.to      = typed;
			m.subject = "Confirm your Northtown Robotics email address";
			m.body    = "Somebody added this address to a Northtown Robotics account.\n\n"
			            "Confirm it by opening this link:\n\n  " +
			            m_site_url + std::string{paths::verify_prefix} + *token +
			            "\n\nIf that was not you, ignore this message — nothing will be sent here "
			            "unless the link is opened.\n";
			m.kind = mail::message_kind::immediate;
			m_mail.send_now(m);
		}

		rebuild();
	});

	if(!state.address.empty())
	{
		auto* const remove = section->addNew<Wt::WPushButton>("Remove my address");
		remove->setId("email-remove");
		remove->setStyleClass("button");
		remove->clicked().connect([this] {
			m_users.remove_email(m_session.user_id, m_session.user_id);
			rebuild();
		});
	}
}
```

**Notes for the implementer:**
- `m_site_url` does not exist yet on this widget. Thread it in the same way as `mail::service&` — the URL is already read from `NORTHTOWN_SITE_URL` in `main.cpp` for `mail::service`. Do not hardcode it.
- `add_error_summary`, `add_form_field`, `set_field_error`, `clear_field_error` and `now_ms` are already used in this file; reuse them exactly.
- The mail body says "Somebody added this address", not "You added" — the recipient may not be the person who typed it, and that is precisely the case verification exists to catch.
- Declare `build_email_panel` in `members_section.hpp` beside `build_task_preferences`.

- [ ] **Step 5: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "no address is offered one|stores it unverified and reports|malformed address is refused|removing an address clears|signed-out visitor is offered no email"
```

Expected: 5 tests, all PASS.

- [ ] **Step 6: Break the code and confirm the tests catch it**

Change the unverified status text to "Your address is confirmed." (i.e. drop the distinction), rebuild, re-run.

Expected: "saving an address stores it unverified and reports that it is unconfirmed" FAILS. Restore, `touch src/widgets/members_section.cpp`, rebuild.

- [ ] **Step 7: Run the whole suite and the e2e suite**

```bash
ctest --test-dir build
cd e2e && npm test && cd ..
```

Expected: both green. The e2e suite signs in as a member and renders `/members`, so a broken panel shows up there — including in the axe scan, which is why the field has a real label and the status is text rather than colour.

- [ ] **Step 8: Commit**

```bash
git add src/widgets/members_section.hpp src/widgets/members_section.cpp tests/test_members_section.cpp
git commit -m "feat(members): an optional email address, with confirmation

The panel says what an address is FOR and that it is a choice, because
most members of this team are minors and most will never set one. A screen
that implies it is required is what this design refuses.

An unconfirmed address is reported as unconfirmed. Unverified is treated
exactly as absent by every sender, and the screen has to say the same
thing the code does rather than implying the address is live.

Both rate limiters, as sign-in uses them: this button sends mail to an
address somebody typed, so without a limit it is a way to make the site
mail-bomb an arbitrary person. And the message says 'somebody added this
address', not 'you added' — the recipient may not be who typed it, which
is exactly the case confirmation exists to catch."
```

---

### Task 6: show verification state on the Members admin list, and document Part B

**Files:**
- Modify: `src/widgets/user_admin_widget.cpp`
- Modify: `README.md`
- Modify: `docs/known-issues.md`
- Test: `tests/test_user_admin_widget.cpp`

**Interfaces:**
- Consumes: `auth::user_db::email_for(long long) -> auth::email_state` (Task 3).
- Produces: no new interfaces. A read-only column, and the written record.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_user_admin_widget.cpp`, matching the file's existing fixture style:

```cpp
TEST_CASE("the members list shows whether an account can receive mail")
{
	// So a coach can answer "why did X not get the reset link" without opening
	// the database. Read-only: an address is the member's own to set, and a
	// coach who could set one could point it at themselves.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    admin = db.create_user("boss", "The Boss", auth::role::admin, 0);
	REQUIRE(admin.has_value());

	const auto none_yet = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(none_yet.has_value());

	const auto unconfirmed = db.create_user("grace", "Grace", auth::role::student, 0);
	REQUIRE(unconfirmed.has_value());
	REQUIRE(db.set_email(unconfirmed->user_id, "grace@example.org", unconfirmed->user_id) ==
	        auth::email_error::none);

	const auto confirmed = db.create_user("kath", "Katherine", auth::role::student, 0);
	REQUIRE(confirmed.has_value());
	REQUIRE(db.set_email(confirmed->user_id, "kath@example.org", confirmed->user_id) ==
	        auth::email_error::none);
	const auto token = db.mint_verification_token(confirmed->user_id);
	REQUIRE(token.has_value());
	REQUIRE(db.redeem_verification(*token));

	const auto html = render_user_admin(db, admin->user_id);

	CHECK(html.find("No address") != std::string::npos);
	CHECK(html.find("Not confirmed") != std::string::npos);
	CHECK(html.find("Confirmed") != std::string::npos);
}

TEST_CASE("the members list never prints a member's actual address")
{
	// It is tier-2 person-identifying data. A coach needs to know whether mail
	// can reach someone, not what their address is — and this screen is on a
	// laptop in a shop with other people in the room.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    admin = db.create_user("boss", "The Boss", auth::role::admin, 0);
	REQUIRE(admin.has_value());
	const auto member = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(member.has_value());
	REQUIRE(db.set_email(member->user_id, "ada@example.org", member->user_id) == auth::email_error::none);

	CHECK(render_user_admin(db, admin->user_id).find("ada@example.org") == std::string::npos);
}
```

**Note for the implementer:** `render_user_admin(db, actor_id)` is a stand-in name. Read the file and use whatever helper it already has for building and rendering the widget; if there is none, write one small helper matching the file's conventions and use it in both tests.

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "shows whether an account can receive mail|never prints a member's actual address"
```

Expected: FAIL — the strings are absent.

- [ ] **Step 3: Add the indicator**

In the row-building loop of `user_admin_widget.cpp`, alongside the existing cells, add one that reads `m_users.email_for(row.id)` and renders exactly one of `"No address"`, `"Not confirmed"`, `"Confirmed"` as plain text. Give the cell a style class in the file's existing naming style. Do **not** render the address itself, and do not add any control that changes it.

Add a header cell for the column so the table stays well-formed — an added `<td>` without a matching `<th>` is an accessibility defect the e2e axe scan will catch.

- [ ] **Step 4: Run the tests and confirm they pass**

```bash
cmake --build build -j8 && ctest --test-dir build -R "shows whether an account can receive mail|never prints a member's actual address"
```

Expected: 2 tests, PASS.

- [ ] **Step 5: Break the code and confirm the tests catch it**

Render `state.address` in the cell instead of the three fixed words. Rebuild, re-run.

Expected: "the members list never prints a member's actual address" FAILS. Restore, `touch src/widgets/user_admin_widget.cpp`, rebuild.

- [ ] **Step 6: Document Part B in `README.md`**

Add to the members/accounts section:

```markdown
**An email address is optional.** A member can add one on `/members` and
confirm it by following a link; until they do, nothing is sent to it. They can
remove it at any time. Nothing prompts for an address and nothing depends on
having one — password reset without an address is still a coach minting a
claim link, exactly as before.

The Members admin list shows whether each account has **no address**, an
address that is **not confirmed**, or a **confirmed** one — never the address
itself, which is the member's own tier-2 data.
```

- [ ] **Step 7: Record what is true in `docs/known-issues.md`**

Add to the outbound-email section:

```markdown
### Optional account email (Part B)

**Unverified is treated exactly as absent, everywhere.** `verified_email()` is
the only function a sender may ask, and it answers nothing until the address
has been proved. A claim link is a complete account takeover, so mailing one
to an address nobody proved they hold would hand the account over — this is a
security boundary, not politeness.

**A verification token stores the address it was minted for.** Changing the
address deletes outstanding tokens, and redemption checks the address again
for the case where two links raced. Without that, a link requested for one
address could verify a different one.

**Two accounts may hold the same address, deliberately.** Password reset looks
up by username, so uniqueness buys nothing — and enforcing it would disclose
that some other account already uses that address.

**The address check is only `@`-shaped.** Anything cleverer refuses real
addresses; the actual proof that an address works is that its owner opened the
link sent to it.

**Adding an address is rate-limited on both limiters**, because the Save button
sends mail to an address somebody typed — without a limit it is a way to make
the site mail-bomb an arbitrary person.

**`/verify/` is the eleventh reserved prefix.** `seed_loader.cpp` refuses a
page slug of `verify` at seed time.
```

- [ ] **Step 8: Run everything and commit**

```bash
ctest --test-dir build
cd e2e && npm test && cd ..
git add src/widgets/user_admin_widget.cpp tests/test_user_admin_widget.cpp README.md docs/known-issues.md
git commit -m "feat(admin): show whether an account can receive mail, and document Part B

A coach needs to answer 'why did X not get the reset link' without opening
the database — but never needs the address itself, which is the member's
own tier-2 data and this screen is on a laptop in a shop with other people
in the room. Three fixed words, no control to change it: a coach who could
set a member's address could point it at themselves."
```

---

## Self-Review

Run against the spec after the plan was written; findings fixed inline.

**Spec coverage.** Part B's requirements map as: nullable `email` and
`email_verified_at` → Task 2; the verification-token table with the claim
token's shape → Tasks 2 and 3; "a member adds an address on `/members` and
receives a verification link" → Tasks 4 and 5; "until they follow it the
address is stored but unverified and no sender will use it" → Task 3's
`verified_email` and its tests; "`user.hpp`'s comment is rewritten, not
deleted" → Task 2 Step 3; the `auth` domain's first migration and its
schema-equality test → Task 2.

**Gap found and closed.** The spec calls verification an *immediate* message
but Part A shipped `message_kind` inert — nothing wakes the tick, so a
verification link would arrive up to fifteen minutes after the button press,
and the member would press it again. Task 1 exists for that and comes first;
it is the only task with no Part B dependency.

**Second gap found and closed.** The spec does not say what happens to an
outstanding verification link when the address changes. Left alone, a link
minted for one address would verify whatever address the account held when it
was opened. The token now stores its address, `set_email` deletes outstanding
tokens, and `redeem_verification` checks the address a second time for the
racing case — with a test for each.

**Third gap found and closed.** The spec does not mention rate limiting the
Save button, which sends mail to an arbitrary address the visitor types. Task 5
uses both existing limiters, as sign-in does.

**Type consistency.** `auth::email_error` and `auth::email_state` are used
identically in Tasks 3, 5 and 6. `verified_email` returns
`std::optional<std::string>` in its declaration, its tests, and every
description of it. `mint_verification_token` returns
`std::expected<std::string, email_error>` throughout. `mail::message_kind::immediate`
matches Part A's enum.

**A deliberate trap.** Task 2 Step 5's migration code is WRONG on purpose —
two migrations share version 2, which `db::migrator` refuses. The step says so
and tells the implementer to read the migrator's contract and choose. An
implementer who copies without reading gets a failing build immediately, which
is the cheapest possible place to find out they were not reading.

**Not in this plan:** password reset (Part C), task digest emails (Part D), and
anything touching `task_user_prefs`.
