# Outbound Email Part D — the task digest — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A member with a verified email address and a chosen digest time receives one daily message listing the task-board activity they have not read and have not already been emailed about.

**Architecture:** The scheduler built in Part A already anticipated this — `mail::is_due(now_local, minutes_from_midnight, watermark)` and `tick_minutes = 15` exist and are tested. Part D adds a per-member time preference (the `tasks` domain's third migration), a pure composer, and a tick that walks due recipients. Mail stays free of `tasks/` and `auth/` includes: the composer takes a plain `mail::digest_item`, and an injected source callback does the domain work.

**Tech Stack:** C++23, Wt 4.13.1, `Wt::Dbo`, `db::migrator`, Catch2 3, CTest, Playwright + axe-core.

**Spec:** `docs/superpowers/specs/2026-08-24-outbound-email-design.md` (Part D section)

## Global Constraints

- **A VERIFIED address, or nothing.** `auth::user_db::verified_email()` collapses "no address" and "unverified address" into one answer; no digest path may distinguish them or reach an unverified address.
- **Every entry links back rather than reproducing thread content** — the reason the contact digest omits bodies. Carry task title, actor name, kind and time; never comment text.
- **Nothing to report means no message.** `nullopt`, not a "nothing happened" mail. That is the fastest way to teach someone to filter this sender to trash.
- **The digest lists only what is UNREAD and not yet emailed.** Both conditions. Unread alone repeats yesterday's items forever; emailed-watermark alone mails people things they already dealt with in the app.
- **Digest time is on the quarter hour** because `tick_minutes` is 15. Offering finer would promise a punctuality the tick cannot honour.
- **The digest is OFF until a member turns it on.** See the note below Task 1.
- **At most 10 entries**, then "and N more" with a link. (The spec left this number to implementation; 10 fits a phone screen.)
- **`northtown.db` must never be deleted to re-seed** (CLAUDE.md). The migration path is the only one that matters.
- Project rule: a test is not trusted until the code it covers has been broken and the test observed to fail. After restoring a mutated file, **`touch` it before rebuilding**.

### A decision this plan makes that the spec left open

The spec says watchers with a verified address "receive one daily message ... governed by the preferences panel". It does not say whether the digest is on or off for a member who has simply verified an address.

**This plan defaults it OFF** (`digest_at_minutes = -1`), opt-in through the panel. A member verified their address in Part B/C so they could reset their own password; silently beginning to email them daily is a thing they did not ask for, and most members of this team are minors. Turning it on is one control on a panel they already have.

Cost if wrong: the feature is invisible until someone finds the setting, and adoption depends on the coach mentioning it. Reversing it is a one-line default change plus a migration decision for existing rows.

---

## File Structure

| File | Responsibility |
|---|---|
| `src/tasks/task.hpp` | `task_user_prefs_record` and `user_prefs_entry` gain `digest_at_minutes`. |
| `src/tasks/task_db.cpp` | `part_c_migrations()` — version 3, one `ALTER TABLE`. `prefs_for`/`set_prefs` carry the field. |
| `tests/test_task_migration.cpp` | Schema-equality: a migrated database matches a freshly created one. |
| `src/mail/task_digest.hpp/.cpp` | **Create.** `digest_item`, `compose_task_digest`. Pure, no `tasks/` include. |
| `tests/test_task_digest.cpp` | **Create.** Composer tests. |
| `src/tasks/task_db.cpp` (collab) | `digest_candidates()` — members with a digest time set. |
| `src/mail/mail_service.hpp/.cpp` | `set_task_digest_source()`; the tick walks due recipients. |
| `src/main.cpp` | Wires the source: `task_db` + `user_db` → `std::vector<task_digest_recipient>`. |
| `src/widgets/members_section.cpp` | The digest-time control on the existing preferences panel. |
| `scripts/verify-deployment.sh` | One check that a task digest reaches a real SMTP server. |
| `README.md`, `docs/known-issues.md` | Documentation deliverables. |

---

### Task 1: The `tasks` domain's third migration — a digest time on `task_user_prefs`

**Files:**
- Modify: `src/tasks/task.hpp` (`task_user_prefs_record` ~line 322, `user_prefs_entry` ~line 521)
- Modify: `src/tasks/task_db.cpp` (`part_b_migrations` ~line 64, `task_db` ctor ~line 116)
- Modify: `src/tasks/task_db_collab.cpp` (`prefs_for` ~line 567, `set_prefs` ~line 582)
- Test: `tests/test_task_migration.cpp`, `tests/test_task_prefs.cpp` (whichever holds the existing prefs tests — check both)

**Interfaces:**
- Consumes: `db::migrator::migration`, `db::migrator::run`, the existing `part_b_migrations()` pattern.
- Produces: `tasks::user_prefs_entry::digest_at_minutes` (`int`, `-1` = off, otherwise 0–1425 and a multiple of 15). `tasks::task_db::schema_version()` returns 3.

- [ ] **Step 1: Read the precedent first**

Read `part_b_migrations()` in `src/tasks/task_db.cpp` and the whole of `tests/test_task_migration.cpp`. Part B's migration ran `tableCreationSql()` statement by statement because it created tables. **This one adds a column to an existing table, so it is a single `ALTER TABLE` and must NOT reuse the statement-splitting loop.**

Note the existing comment explaining why `CREATE INDEX` lives OUTSIDE the migration — the schema-equality test compares a migrated database against a freshly created one, and anything the migration does that `createTables()` does not do (or vice versa) shows up as a diff. An added column must appear in BOTH paths: `createTables()` gets it automatically from the `persist()` change, and the migration adds it to existing databases.

- [ ] **Step 2: Write the failing schema-equality test**

Append to `tests/test_task_migration.cpp`, matching the fixture idiom already in that file:

```cpp
TEST_CASE("a database migrated to version 3 matches a freshly created one", "[task_migration]")
{
	// The whole point of the domain's migration discipline: production's
	// northtown.db is upgraded in place and must end up structurally
	// identical to what a fresh install would have produced. A column added
	// to persist() but forgotten in the migration passes every other test in
	// this suite and diverges only here.
	const auto migrated = schema_of_database_migrated_from_version_2();
	const auto fresh    = schema_of_freshly_created_database();
	CHECK(migrated == fresh);
}

TEST_CASE("the tasks domain is at version 3", "[task_migration]")
{
	auto db = make_task_db_on_fresh_file();
	CHECK(db.schema_version() == 3);
}
```

The two `schema_of_*` helpers and `make_task_db_on_fresh_file` almost certainly exist already in that file under different names — **use the file's own helpers rather than adding these**, and compare column *types* as well as names. The existing suite's own comment records that a name-only comparison passed against a wrong column type.

- [ ] **Step 3: Run it and watch it fail**

```
cmake --build build -j8 && ctest --test-dir build -R task_migration
```
Expected: the version test fails with `2 == 3`.

- [ ] **Step 4: Add the field to the record and the entry**

In `src/tasks/task.hpp`, `task_user_prefs_record`:

```cpp
	struct task_user_prefs_record
	{
		long long user_id{0};
		bool      watch_on_assign{true};
		bool      watch_on_create{true};
		// Minutes from midnight, local, on the quarter hour. -1 means no
		// digest, and is the default: a member verified an address so they
		// could reset their own password, and turning that into a daily mail
		// they did not ask for is not ours to decide for them.
		int       digest_at_minutes{-1};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, watch_on_assign, "watch_on_assign");
			Wt::Dbo::field(a, watch_on_create, "watch_on_create");
			Wt::Dbo::field(a, digest_at_minutes, "digest_at_minutes");
		}
	};
```

And `user_prefs_entry`:

```cpp
	struct user_prefs_entry
	{
		bool watch_on_assign{true};
		bool watch_on_create{true};
		int  digest_at_minutes{-1};
	};
```

- [ ] **Step 5: Add the migration**

In `src/tasks/task_db.cpp`, rename `part_b_migrations()` to `task_migrations()` (it is no longer only Part B) and append:

```cpp
		std::vector<db::migrator::migration> task_migrations()
		{
			return {db::migrator::migration{
			          2, "Part B: comments, watching, mentions, notifications, attachments",
			          [](Wt::Dbo::Session& session) {
				          /* ... existing body, unchanged ... */
			          }},
			        db::migrator::migration{
			          3, "Part D: a per-member task digest time",
			          [](Wt::Dbo::Session& session) {
				          // One statement, so no splitting loop: unlike
				          // version 2 this adds a column rather than creating
				          // tables. SQLite's ALTER TABLE ADD COLUMN fills
				          // existing rows with the DEFAULT, which is what
				          // leaves every member opted out until they choose a
				          // time.
				          session.execute(
				            "ALTER TABLE task_user_prefs ADD COLUMN digest_at_minutes integer not null default -1");
			          }}};
		}
```

Update the `db::migrator::run(m_dbo, "tasks", part_b_migrations());` call site to the new name.

**Check the default matches what `createTables()` produces.** If Wt::Dbo emits `not null` without a default for an `int` field, the fresh-database column definition and the migrated one will differ and Step 2's test will catch it. Adjust the `ALTER TABLE` text to match whatever `tableCreationSql()` actually emits for this field — read it, do not guess.

- [ ] **Step 6: Carry the field through `prefs_for` and `set_prefs`**

In `src/tasks/task_db_collab.cpp`, add `digest_at_minutes` to both the read and the write, alongside the two existing booleans.

**Clamp on write, in `set_prefs`:**

```cpp
		// Anything not -1 is forced onto the quarter hour and into a real
		// day. The UI only offers valid values, but set_prefs is a public
		// method on the store and a stored 7:03 would silently never fire —
		// is_due compares against an exact instant the 15-minute tick lands
		// on.
		int minutes = next.digest_at_minutes;
		if(minutes != -1)
		{
			minutes = std::clamp(minutes, 0, 1425);
			minutes = (minutes / 15) * 15;
		}
```

- [ ] **Step 7: Write the prefs round-trip tests**

Find the existing `prefs_for`/`set_prefs` tests and add, in their idiom:

```cpp
TEST_CASE("a member with no preferences row has no digest", "[task_prefs]")
{
	// The default every existing account lands on after the migration.
	CHECK(db.prefs_for(member).digest_at_minutes == -1);
}

TEST_CASE("a digest time round-trips", "[task_prefs]")
{
	tasks::user_prefs_entry next;
	next.digest_at_minutes = 8 * 60;
	db.set_prefs(member, next);
	CHECK(db.prefs_for(member).digest_at_minutes == 480);
}

TEST_CASE("a digest time off the quarter hour is forced onto it", "[task_prefs]")
{
	// 7:03 would never fire: the tick lands on :00/:15/:30/:45 and is_due
	// compares against an exact instant.
	tasks::user_prefs_entry next;
	next.digest_at_minutes = 7 * 60 + 3;
	db.set_prefs(member, next);
	CHECK(db.prefs_for(member).digest_at_minutes == 7 * 60);
}

TEST_CASE("an out-of-range digest time is clamped, not stored", "[task_prefs]")
{
	tasks::user_prefs_entry next;
	next.digest_at_minutes = 99999;
	db.set_prefs(member, next);
	CHECK(db.prefs_for(member).digest_at_minutes == 1425);
}

TEST_CASE("setting a digest time leaves the watch preferences alone", "[task_prefs]")
{
	// set_prefs writes the whole row, so a panel that saves one field must
	// not silently reset the other two.
	tasks::user_prefs_entry first;
	first.watch_on_assign = false;
	first.watch_on_create = false;
	db.set_prefs(member, first);

	auto next = db.prefs_for(member);
	next.digest_at_minutes = 18 * 60;
	db.set_prefs(member, next);

	const auto after = db.prefs_for(member);
	CHECK(after.digest_at_minutes == 1080);
	CHECK_FALSE(after.watch_on_assign);
	CHECK_FALSE(after.watch_on_create);
}
```

- [ ] **Step 8: Run everything**

```
cmake --build build -j8 && ctest --test-dir build
```
Expected: all pass.

- [ ] **Step 9: Break the code**

Delete the `ALTER TABLE` statement from the version-3 migration (leave the migration registered, so the version still stamps). Rebuild, re-run `ctest --test-dir build -R task_migration`.
Expected: the schema-equality test FAILS — a migrated database is missing a column the fresh one has. This is the assertion that protects a database you are not allowed to delete.

Then restore it, **`touch src/tasks/task_db.cpp`**, rebuild, confirm green.

- [ ] **Step 10: Commit**

```bash
git add src/tasks/task.hpp src/tasks/task_db.cpp src/tasks/task_db_collab.cpp tests/
git commit -m "feat(tasks): a per-member digest time, migration version 3"
```

---

### Task 2: `mail::compose_task_digest` — the pure composer

**Files:**
- Create: `src/mail/task_digest.hpp`, `src/mail/task_digest.cpp`
- Create: `tests/test_task_digest.cpp`
- Modify: `tests/CMakeLists.txt` (append a target, matching the `test_reset_mail` block)

**Interfaces:**
- Consumes: `mail::message` (`src/mail/message.hpp`), `mail::to_local` (`src/mail/scheduler.hpp`).
- Produces:
  ```cpp
  struct mail::digest_item {
      long long     task_id{0};
      std::string   task_title;
      std::string   actor_name;
      std::string   kind;          // "commented" | "mentioned" | "edited" | "moved" | ...
      Wt::WDateTime occurred_at;   // UTC
  };
  std::optional<mail::message> mail::compose_task_digest(
      const std::vector<digest_item>& items,
      const std::string& to,
      const std::string& site_url,
      const std::string& display_zone);
  ```

- [ ] **Step 1: Read the precedent**

Read `src/mail/contact_digest.hpp` and `.cpp` and `src/mail/reset_mail.cpp`. Match their file layout, namespace style, include order, and how the target is registered in `tests/CMakeLists.txt`.

Note that `compose_contact_digest` takes a `contact_submission_entry` — a domain type. **This composer deliberately does NOT take `tasks::notification_entry`**, for two reasons: `notification_entry` carries `actor_id` but no name, so the composer would need a resolver it has no business holding; and keeping `mail/` free of `tasks/` means this stays a pure function over plain data. The adapter that resolves ids to names lives in Task 4.

- [ ] **Step 2: Write the failing tests**

Create `tests/test_task_digest.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "mail/task_digest.hpp"

namespace
{
	mail::digest_item item(const std::string& title, const std::string& actor, const std::string& kind,
	                       int hour_utc)
	{
		mail::digest_item d;
		d.task_id     = 7;
		d.task_title  = title;
		d.actor_name  = actor;
		d.kind        = kind;
		d.occurred_at = Wt::WDateTime{Wt::WDate{2026, 8, 25}, Wt::WTime{hour_utc, 0}};
		return d;
	}

	std::vector<mail::digest_item> many(int count)
	{
		std::vector<mail::digest_item> items;
		for(int i = 0; i < count; ++i)
		{
			items.push_back(item("Task " + std::to_string(i), "Ada", "commented", 12));
		}
		return items;
	}
} // namespace

TEST_CASE("nothing to report composes no message at all")
{
	// Not an empty message, and not "nothing happened today" — a digest that
	// arrives every morning saying nothing is how a sender gets filtered to
	// trash. This is the same rule compose_contact_digest follows.
	CHECK_FALSE(mail::compose_task_digest({}, "ada@example.org",
	                                       "https://northtownrobotics.com", "America/Chicago")
	              .has_value());
}

TEST_CASE("a digest names the task, the actor and what happened")
{
	const auto m = mail::compose_task_digest({item("Rebuild the intake", "Ada", "commented", 12)},
	                                          "ada@example.org", "https://northtownrobotics.com",
	                                          "America/Chicago");
	REQUIRE(m.has_value());
	CHECK(m->to == "ada@example.org");
	CHECK(m->body.find("Rebuild the intake") != std::string::npos);
	CHECK(m->body.find("Ada") != std::string::npos);
	CHECK(m->body.find("commented") != std::string::npos);
}

TEST_CASE("every entry links back to its task rather than reproducing it")
{
	const auto m = mail::compose_task_digest({item("Rebuild the intake", "Ada", "commented", 12)},
	                                          "ada@example.org", "https://northtownrobotics.com",
	                                          "America/Chicago");
	REQUIRE(m.has_value());
	CHECK(m->body.find("https://northtownrobotics.com/tasks/7") != std::string::npos);
}

TEST_CASE("times are shown in the display zone, not UTC")
{
	// 12:00 UTC is 07:00 in Chicago on this date. A digest printing UTC would
	// name an hour nothing happened at.
	const auto m = mail::compose_task_digest({item("Rebuild the intake", "Ada", "commented", 12)},
	                                          "ada@example.org", "https://northtownrobotics.com",
	                                          "America/Chicago");
	REQUIRE(m.has_value());
	CHECK(m->body.find("07:00") != std::string::npos);
	CHECK(m->body.find("12:00") == std::string::npos);
}

TEST_CASE("at most ten entries are listed")
{
	const auto m = mail::compose_task_digest(many(14), "ada@example.org",
	                                          "https://northtownrobotics.com", "America/Chicago");
	REQUIRE(m.has_value());
	CHECK(m->body.find("Task 9") != std::string::npos);
	CHECK(m->body.find("Task 10") == std::string::npos);
}

TEST_CASE("a truncated digest says how many it left out")
{
	const auto m = mail::compose_task_digest(many(14), "ada@example.org",
	                                          "https://northtownrobotics.com", "America/Chicago");
	REQUIRE(m.has_value());
	CHECK(m->body.find("and 4 more") != std::string::npos);
}

TEST_CASE("exactly ten entries are not truncated")
{
	// The off-by-one that would say "and 0 more".
	const auto m = mail::compose_task_digest(many(10), "ada@example.org",
	                                          "https://northtownrobotics.com", "America/Chicago");
	REQUIRE(m.has_value());
	CHECK(m->body.find("more") == std::string::npos);
}

TEST_CASE("the subject says how much there is without naming any of it")
{
	const auto m = mail::compose_task_digest(many(3), "ada@example.org",
	                                          "https://northtownrobotics.com", "America/Chicago");
	REQUIRE(m.has_value());
	CHECK(m->subject.find("3") != std::string::npos);
	CHECK(m->subject.find("Task 0") == std::string::npos);
}
```

- [ ] **Step 3: Run and watch them fail**

```
cmake --build build -j8 && ctest --test-dir build -R task_digest
```
Expected: compile failure, `mail/task_digest.hpp` does not exist.

- [ ] **Step 4: Write the header**

```cpp
#pragma once

#include <Wt/WDateTime.h>

#include <optional>
#include <string>
#include <vector>

#include "mail/message.hpp"

namespace mail
{
	// At most this many entries are listed; the rest become "and N more".
	// Ten fits a phone screen without scrolling, which is what makes the mail
	// readable as a summary rather than a wall. The spec left the number to
	// implementation.
	inline constexpr std::size_t digest_entry_cap = 10;

	// One thing that happened, already resolved to what the mail needs to
	// print.
	//
	// Deliberately NOT tasks::notification_entry, which this could otherwise
	// have taken the way compose_contact_digest takes a contact type: that
	// struct carries actor_id but no name, so this function would need an id
	// resolver it has no business holding, and mail/ would gain a dependency
	// on tasks/. The adapter that resolves ids lives at the wiring site.
	struct digest_item
	{
		long long     task_id{0};
		std::string   task_title;
		std::string   actor_name;
		// "commented" | "mentioned" | a task_event type ("edited", "moved", …)
		std::string   kind;
		Wt::WDateTime occurred_at; // UTC, converted on print
	};

	// nullopt when there is nothing to report. A digest that arrives every
	// morning saying "nothing happened" is the fastest way to teach someone
	// to filter this sender to trash.
	//
	// Carries a title, an actor's name, what happened and a link — never a
	// comment's text. The thread is behind the members gate; mail is not.
	//
	// `display_zone` is an IANA zone name: each occurred_at (stored UTC) goes
	// through mail::to_local before printing, so a Chicago team reads Chicago
	// times.
	std::optional<message> compose_task_digest(const std::vector<digest_item>& items,
	                                            const std::string&              to,
	                                            const std::string&              site_url,
	                                            const std::string&              display_zone);
} // namespace mail
```

- [ ] **Step 5: Write the implementation**

```cpp
#include "mail/task_digest.hpp"

#include <string>

#include "mail/scheduler.hpp"

namespace mail
{
	std::optional<message> compose_task_digest(const std::vector<digest_item>& items,
	                                            const std::string&              to,
	                                            const std::string&              site_url,
	                                            const std::string&              display_zone)
	{
		if(items.empty())
		{
			return std::nullopt;
		}

		const auto count = items.size();

		message m;
		m.to      = to;
		m.subject = "Northtown Robotics: " + std::to_string(count) + (count == 1 ? " update" : " updates")
		          + " on tasks you watch";

		std::string body = "Activity on tasks you watch that you have not read yet.\n\n";

		const auto listed = count < digest_entry_cap ? count : digest_entry_cap;
		for(std::size_t i = 0; i < listed; ++i)
		{
			const auto& d     = items[i];
			const auto  local = to_local(d.occurred_at, display_zone);
			body += local.time().toString("HH:mm").toUTF8() + "  " + d.actor_name + " " + d.kind + " on \""
			      + d.task_title + "\"\n" + "    " + site_url + "/tasks/" + std::to_string(d.task_id) + "\n\n";
		}

		if(count > digest_entry_cap)
		{
			body += "and " + std::to_string(count - digest_entry_cap) + " more.\n\n";
		}

		body += "All of it: " + site_url + "/tasks\n"
		      + "Change when this arrives, or stop it, on " + site_url + "/members\n";

		m.body = body;
		return m;
	}
} // namespace mail
```

- [ ] **Step 6: Register the test target**

In `tests/CMakeLists.txt`, copy the `test_reset_mail` block exactly, substituting `test_task_digest` and `src/mail/task_digest.cpp`. Check whether `src/mail/scheduler.cpp` also needs listing — this composer calls `to_local`.

- [ ] **Step 7: Run and watch them pass**

```
cmake --build build -j8 && ctest --test-dir build -R task_digest
```
Expected: 8/8 pass.

- [ ] **Step 8: Break the code**

Change `count > digest_entry_cap` to `count >= digest_entry_cap`. Rebuild.
Expected: "exactly ten entries are not truncated" FAILS with an "and 0 more" in the body.

Restore, **`touch src/mail/task_digest.cpp`**, rebuild, confirm green.

- [ ] **Step 9: Commit**

```bash
git add src/mail/task_digest.hpp src/mail/task_digest.cpp tests/test_task_digest.cpp tests/CMakeLists.txt
git commit -m "feat(mail): compose the daily task digest"
```

---

### Task 3: `task_db::digest_candidates` — who has a digest time, and what is unread

**Files:**
- Modify: `src/tasks/task_db.hpp` (declare, in the Part B notifications block ~line 402)
- Modify: `src/tasks/task_db_collab.cpp` (implement, beside `unread_for`)
- Test: the file holding the existing `unread_for` tests

**Interfaces:**
- Consumes: `tasks::notification_entry`, `task_db::unread_for(user_id, limit)`, `user_prefs_entry::digest_at_minutes` (Task 1).
- Produces:
  ```cpp
  struct tasks::digest_candidate {
      long long user_id{0};
      int       digest_at_minutes{0};   // never -1: only members who opted in
  };
  std::vector<digest_candidate> task_db::digest_candidates();
  ```

- [ ] **Step 1: Write the failing tests**

Match the fixture idiom of the existing `unread_for` tests in the same file.

```cpp
TEST_CASE("members with no digest time are not candidates", "[task_digest_candidates]")
{
	// The default after the migration. Nobody is mailed until they ask.
	CHECK(db.digest_candidates().empty());
}

TEST_CASE("a member who set a digest time is a candidate, with that time", "[task_digest_candidates]")
{
	tasks::user_prefs_entry next;
	next.digest_at_minutes = 8 * 60;
	db.set_prefs(ada, next);

	const auto candidates = db.digest_candidates();
	REQUIRE(candidates.size() == 1);
	CHECK(candidates[0].user_id == ada);
	CHECK(candidates[0].digest_at_minutes == 480);
}

TEST_CASE("a member who turned the digest back off stops being a candidate",
          "[task_digest_candidates]")
{
	tasks::user_prefs_entry on;
	on.digest_at_minutes = 8 * 60;
	db.set_prefs(ada, on);
	REQUIRE(db.digest_candidates().size() == 1);

	auto off = db.prefs_for(ada);
	off.digest_at_minutes = -1;
	db.set_prefs(ada, off);
	CHECK(db.digest_candidates().empty());
}

TEST_CASE("candidates are independent of whether anything is unread",
          "[task_digest_candidates]")
{
	// Deliberate: this query answers "who opted in", and the tick asks
	// unread_for separately. Folding the two together would mean one query
	// that has to be re-reasoned about every time either rule changes.
	tasks::user_prefs_entry next;
	next.digest_at_minutes = 8 * 60;
	db.set_prefs(ada, next);
	REQUIRE(db.unread_for(ada, 0).empty());
	CHECK(db.digest_candidates().size() == 1);
}
```

- [ ] **Step 2: Run and watch them fail**

```
cmake --build build -j8 && ctest --test-dir build -R task_digest_candidates
```
Expected: compile failure, `digest_candidates` is not a member.

- [ ] **Step 3: Declare it**

In `src/tasks/task_db.hpp`, beside `unread_for`:

```cpp
		// Members who have chosen a digest time. NOT filtered by whether
		// anything is unread and NOT filtered by whether they have a
		// verified address: this class knows nothing about addresses, and
		// the caller must ask auth::user_db. Keeping the three rules in
		// three places is what makes each one testable on its own.
		struct digest_candidate
		{
			long long user_id{0};
			int       digest_at_minutes{0}; // never -1
		};

		std::vector<digest_candidate> digest_candidates();
```

(Declare `digest_candidate` in `src/tasks/task.hpp` beside `user_prefs_entry` instead if that file is where the other plain entry structs live — check, and follow whatever the file already does.)

- [ ] **Step 4: Implement it**

In `src/tasks/task_db_collab.cpp`:

```cpp
	std::vector<task_db::digest_candidate> task_db::digest_candidates()
	{
		Wt::Dbo::Transaction t{m_dbo};
		std::vector<digest_candidate> out;
		const auto rows = m_dbo.find<task_user_prefs_record>().where("digest_at_minutes >= 0").resultList();
		for(const auto& row : rows)
		{
			out.push_back(digest_candidate{row->user_id, row->digest_at_minutes});
		}
		t.commit();
		return out;
	}
```

- [ ] **Step 5: Run and watch them pass**

```
cmake --build build -j8 && ctest --test-dir build
```

- [ ] **Step 6: Break the code**

Change `where("digest_at_minutes >= 0")` to `where("digest_at_minutes >= -1")`. Rebuild.
Expected: "members with no digest time are not candidates" and "a member who turned the digest back off" both FAIL — that mutation mails everyone who never asked.

Restore, **`touch src/tasks/task_db_collab.cpp`**, rebuild, confirm green.

- [ ] **Step 7: Commit**

```bash
git add src/tasks/task_db.hpp src/tasks/task_db_collab.cpp src/tasks/task.hpp tests/
git commit -m "feat(tasks): list the members who asked for a digest"
```

---

### Task 4: The tick — send to whoever is due

**Files:**
- Modify: `src/mail/mail_service.hpp`, `src/mail/mail_service.cpp`
- Modify: `src/main.cpp` (~line 471, where `mail::service` is constructed)
- Test: `tests/test_mail_service.cpp`

**Interfaces:**
- Consumes: `mail::compose_task_digest`, `mail::digest_item` (Task 2); `mail::is_due`, `mail::to_local`, `mail::local_now` (existing); `tasks::task_db::digest_candidates` (Task 3); `auth::user_db::verified_email`.
- Produces:
  ```cpp
  struct mail::task_digest_recipient {
      std::string             address;
      int                     digest_at_minutes{0};
      std::vector<digest_item> items;
  };
  void mail::service::set_task_digest_source(std::function<std::vector<task_digest_recipient>()> source);
  ```

- [ ] **Step 1: Read how the contact digest ticks**

Read `service::tick_now()` in `src/mail/mail_service.cpp` end to end, and the watermark handling in `src/mail/mail_queue.cpp` (`digest_watermark_record`, keyed on `recipient`).

**The task digest reuses that same watermark table**, keyed on the member's address. No new table, so no `email` migration. Confirm this by reading the record — if `recipient` is not a plain string key, stop and report it rather than working around it.

**Note the existing clock discipline**, which a previous round of this project got wrong: a stored watermark is UTC, `is_due` takes a LOCAL now, and the watermark must be converted with `to_local` before the comparison. Mixing the two let a digest re-report what the previous one already covered.

- [ ] **Step 2: Write the failing tests**

Append to `tests/test_mail_service.cpp`, matching its fixture idiom (it already builds a `service` with a fake transport):

```cpp
TEST_CASE("a due recipient with unread activity is sent a digest", "[mail_service]")
{
	service.set_task_digest_source([] {
		mail::task_digest_recipient r;
		r.address           = "ada@example.org";
		r.digest_at_minutes = 0; // midnight: due at any hour of the test's day
		r.items             = {some_item()};
		return std::vector<mail::task_digest_recipient>{r};
	});
	service.tick_now();
	CHECK(transport.sent_to("ada@example.org") == 1);
}

TEST_CASE("a recipient with nothing unread is sent nothing", "[mail_service]")
{
	// compose_task_digest returns nullopt, and the tick must treat that as
	// "no message", not as an error and not as an empty send.
	service.set_task_digest_source([] {
		mail::task_digest_recipient r;
		r.address           = "ada@example.org";
		r.digest_at_minutes = 0;
		r.items             = {};
		return std::vector<mail::task_digest_recipient>{r};
	});
	service.tick_now();
	CHECK(transport.sent_to("ada@example.org") == 0);
}

TEST_CASE("a second tick the same day sends nothing more", "[mail_service]")
{
	// The whole reason the watermark exists: the loop ticks every fifteen
	// minutes, and without this a member gets four digests an hour.
	service.set_task_digest_source(one_due_recipient_with_one_item);
	service.tick_now();
	service.tick_now();
	service.tick_now();
	CHECK(transport.sent_to("ada@example.org") == 1);
}

TEST_CASE("a recipient whose time has not come today is not sent yet", "[mail_service]")
{
	// digest_at_minutes past "now" in the test's zone.
	service.set_task_digest_source(one_recipient_due_late_today);
	service.tick_now();
	CHECK(transport.sent_to("ada@example.org") == 0);
}

TEST_CASE("with mail unconfigured the digest source is never even asked", "[mail_service]")
{
	// tick_now returns before any of this when !configured(). Asking the
	// source anyway would run a database query on every tick of a site that
	// has no mail at all — today's production.
	bool asked = false;
	unconfigured_service.set_task_digest_source([&asked] {
		asked = true;
		return std::vector<mail::task_digest_recipient>{};
	});
	unconfigured_service.tick_now();
	CHECK_FALSE(asked);
}

TEST_CASE("no digest source set is not an error", "[mail_service]")
{
	// main.cpp sets one, but tick_now is a documented seam a test can call
	// directly, and every other test in this file constructs a service
	// without one.
	service.tick_now();
	SUCCEED("tick_now with no digest source did not throw");
}

TEST_CASE("one recipient's failure does not stop the next", "[mail_service]")
{
	// Two recipients, the first of which the transport refuses. The second
	// must still be enqueued: a digest loop that gives up on the first bad
	// address silently stops mailing everyone after it.
	service.set_task_digest_source(two_due_recipients);
	transport.refuse("ada@example.org");
	service.tick_now();
	CHECK(transport.sent_to("bob@example.org") == 1);
}
```

Use whatever the fixture in that file actually offers for a fake transport and a "now"; the names above are indicative. **If the fixture has no way to control "now" or to make one address fail, add it to the fixture rather than weakening the test.**

- [ ] **Step 3: Run and watch them fail**

```
cmake --build build -j8 && ctest --test-dir build -R mail_service
```
Expected: compile failure, `set_task_digest_source` is not a member.

- [ ] **Step 4: Add the source hook to the header**

```cpp
		// One thing to mail one member, already resolved by the caller: the
		// address is VERIFIED (auth::user_db::verified_email), the time came
		// from their preferences, and the items are what they have not read.
		// This class does none of that work — it holds no task_db and no
		// user_db, and injecting the result is what keeps mail/ free of both.
		struct task_digest_recipient
		{
			std::string              address;
			int                      digest_at_minutes{0};
			std::vector<digest_item> items;
		};

		// Called once per tick, only when mail is configured. Not set in
		// tests that do not care; an unset source is a no-op, not an error.
		void set_task_digest_source(std::function<std::vector<task_digest_recipient>()> source);
```

- [ ] **Step 5: Implement the tick half**

Inside `tick_now()`, after the existing contact-digest work and still under `m_tick_mutex`:

```cpp
			if(m_task_digest_source)
			{
				const auto zone     = m_config.digest_timezone;
				const auto now_local = local_now(zone);

				for(const auto& r : m_task_digest_source())
				{
					// Each recipient in its own try: one bad address must not
					// stop everyone after it in the list from being mailed.
					try
					{
						const auto stored = m_queue->watermark_for(r.address);
						const auto local_watermark =
						  stored.has_value() ? std::optional{to_local(*stored, zone)} : std::nullopt;

						if(!is_due(now_local, r.digest_at_minutes, local_watermark))
						{
							continue;
						}

						const auto m = compose_task_digest(r.items, r.address, m_site_url, zone);
						if(!m.has_value())
						{
							// Nothing unread. The watermark is deliberately
							// NOT advanced: advancing it here would mean the
							// items that arrive later today are treated as
							// already covered by a digest that was never sent.
							continue;
						}

						m_queue->enqueue(*m);
						m_queue->set_watermark(r.address, Wt::WDateTime::currentDateTime());
					}
					catch(const std::exception& e)
					{
						std::cerr << "mail: task digest for one recipient failed: " << e.what() << "\n";
					}
				}
			}
```

**Read `mail_queue.hpp` for the real names** of the watermark getter and setter — `watermark_for`/`set_watermark` above are indicative, and the contact digest already calls them.

- [ ] **Step 6: Run and watch them pass**

```
cmake --build build -j8 && ctest --test-dir build
```

- [ ] **Step 7: Wire it in `main.cpp`**

Where `mail_service` is constructed (~line 471), after construction and before `mail_service.start()`:

```cpp
		// The adapter: task_db knows who opted in and what is unread,
		// user_db knows which addresses are verified, and mail::service knows
		// neither. Composing them here is what keeps that true.
		//
		// Its own task_db and user_db, NOT the request-scoped ones: this runs
		// on the sending thread, and Wt::Dbo sessions are not thread-safe.
		mail_service.set_task_digest_source([db_path] {
			std::vector<mail::task_digest_recipient> out;
			tasks::task_db  tasks_store{db_path};
			auth::user_db   users{db_path};

			for(const auto& candidate : tasks_store.digest_candidates())
			{
				const auto address = users.verified_email(candidate.user_id);
				if(!address.has_value())
				{
					// No address, or an unverified one — the two are
					// deliberately indistinguishable here, as everywhere.
					continue;
				}

				mail::task_digest_recipient r;
				r.address           = *address;
				r.digest_at_minutes = candidate.digest_at_minutes;
				for(const auto& n : tasks_store.unread_for(candidate.user_id, 0))
				{
					mail::digest_item d;
					d.task_id     = n.task_id;
					d.task_title  = n.task_title;
					d.actor_name  = users.display_name_for(n.actor_id);
					d.kind        = n.kind;
					d.occurred_at = n.occurred_at;
					r.items.push_back(d);
				}
				out.push_back(r);
			}
			return out;
		});
```

**`users.display_name_for(long long)` may not exist.** Check `src/auth/user_db.hpp`. If there is no such method, use whatever the notifications UI already uses to turn an `actor_id` into a name (read `src/tasks/notifications_view.cpp`) and follow it exactly — do not add a second way of naming people.

- [ ] **Step 8: Run the whole suite**

```
cmake --build build -j8 && ctest --test-dir build
```

- [ ] **Step 9: Break the code**

Delete the `m_queue->set_watermark(...)` line. Rebuild.
Expected: "a second tick the same day sends nothing more" FAILS with 3 sends instead of 1 — the fifteen-minute loop mailing four times an hour.

Restore, **`touch src/mail/mail_service.cpp`**, rebuild, confirm green.

- [ ] **Step 10: Commit**

```bash
git add src/mail/mail_service.hpp src/mail/mail_service.cpp src/main.cpp tests/test_mail_service.cpp
git commit -m "feat(mail): send each member their digest at the time they chose"
```

---

### Task 5: The digest-time control on the preferences panel

**Files:**
- Modify: `src/widgets/members_section.cpp` (`build_task_preferences_panel`, ~lines 565–615)
- Test: `tests/test_members_section.cpp`

**Interfaces:**
- Consumes: `tasks::user_prefs_entry::digest_at_minutes` (Task 1), `m_tasks_store.prefs_for`, `m_tasks_store.set_prefs`.
- Produces: a `<select>` with id `task-pref-digest-at`.

- [ ] **Step 1: Read the panel and its existing tests**

Read `build_task_preferences_panel` in full (it starts ~line 560) and every existing test for it. Note: the heading is `<h2>` because the members gate's own heading is empty — **do not change it to `<h3>`**, which breaks a pre-existing heading-order pin in the axe suite. Every control has a real `WLabel` with `setBuddy`.

- [ ] **Step 2: Write the failing tests**

```cpp
TEST_CASE("the preferences panel offers a digest time", "[members_section]")
{
	// A real <select> with a real label: this page is rendered under axe with
	// zero exclusions and an unlabelled control fails there.
	REQUIRE(find_widget(section, "task-pref-digest-at") != nullptr);
}

TEST_CASE("the digest is off until a member chooses a time", "[members_section]")
{
	CHECK(selected_value_of(section, "task-pref-digest-at") == "-1");
}

TEST_CASE("choosing a time saves it", "[members_section]")
{
	select_value(section, "task-pref-digest-at", "480");
	click(section, "task-preferences-save");
	CHECK(tasks_store.prefs_for(member).digest_at_minutes == 480);
}

TEST_CASE("a saved time is what the panel shows on the next render", "[members_section]")
{
	tasks::user_prefs_entry next;
	next.digest_at_minutes = 18 * 60;
	tasks_store.set_prefs(member, next);
	auto* const fresh = render_panel_again();
	CHECK(selected_value_of(fresh, "task-pref-digest-at") == "1080");
}

TEST_CASE("turning the digest off saves that too", "[members_section]")
{
	tasks::user_prefs_entry on;
	on.digest_at_minutes = 8 * 60;
	tasks_store.set_prefs(member, on);

	select_value(section, "task-pref-digest-at", "-1");
	click(section, "task-preferences-save");
	CHECK(tasks_store.prefs_for(member).digest_at_minutes == -1);
}

TEST_CASE("saving a digest time does not reset the watch checkboxes",
          "[members_section]")
{
	// The save handler writes the whole user_prefs_entry, so a handler that
	// forgot a field would silently turn the other preferences back on.
	tasks::user_prefs_entry off;
	off.watch_on_assign = false;
	off.watch_on_create = false;
	tasks_store.set_prefs(member, off);

	auto* const fresh = render_panel_again();
	select_value(fresh, "task-pref-digest-at", "480");
	click(fresh, "task-preferences-save");

	const auto after = tasks_store.prefs_for(member);
	CHECK(after.digest_at_minutes == 480);
	CHECK_FALSE(after.watch_on_assign);
	CHECK_FALSE(after.watch_on_create);
}

TEST_CASE("every offered time is on the quarter hour", "[members_section]")
{
	// The tick is every fifteen minutes; offering 7:03 would promise a
	// punctuality it cannot honour.
	for(const auto& value : option_values_of(section, "task-pref-digest-at"))
	{
		if(value == "-1") continue;
		CHECK(std::stoi(value) % 15 == 0);
	}
}
```

The helper names above (`find_widget`, `selected_value_of`, `select_value`, `click`, `option_values_of`, `render_panel_again`) are indicative — **use the file's own existing helpers**, which the panel's current tests already establish. If a helper genuinely does not exist, add it to the fixture rather than weakening the assertion.

- [ ] **Step 3: Run and watch them fail**

```
cmake --build build -j8 && ctest --test-dir build -R members_section
```

- [ ] **Step 4: Add the control**

In `build_task_preferences_panel`, after the `create_row` block and before the Save button:

```cpp
	auto* const digest_row = section->addNew<Wt::WContainerWidget>();
	digest_row->setStyleClass("task-preference-row");
	auto* const digest_label = digest_row->addNew<Wt::WLabel>();
	digest_label->setTextFormat(Wt::TextFormat::Plain);
	digest_label->setText("Email me a daily summary at");
	auto* const digest_select = digest_row->addWidget(std::make_unique<Wt::WComboBox>());
	digest_select->setId("task-pref-digest-at");
	digest_label->setBuddy(digest_select);

	// Quarter-hour steps, because mail::tick_minutes is 15. The stored value
	// is minutes from midnight; -1 is off and is the first option, so the
	// default a member lands on is "no mail".
	digest_select->addItem("Don't email me");
	std::vector<int> offered{-1};
	for(int minutes = 0; minutes < 24 * 60; minutes += 15)
	{
		const Wt::WTime at{minutes / 60, minutes % 60};
		digest_select->addItem(at.toString("HH:mm").toUTF8());
		offered.push_back(minutes);
	}
	const auto current = std::find(offered.begin(), offered.end(), prefs.digest_at_minutes);
	digest_select->setCurrentIndex(current == offered.end()
	                                 ? 0
	                                 : static_cast<int>(std::distance(offered.begin(), current)));
```

And in the Save handler, extend it — **without dropping the two existing fields**:

```cpp
	save->clicked().connect([this, assign_box, create_box, digest_select, offered, live] {
		tasks::user_prefs_entry next;
		next.watch_on_assign   = assign_box->isChecked();
		next.watch_on_create   = create_box->isChecked();
		next.digest_at_minutes = offered.at(static_cast<std::size_t>(digest_select->currentIndex()));
		m_tasks_store.set_prefs(m_session.user_id, next);
		live->setText("Preferences saved.");
	});
```

`offered` must be captured by value; it is a local vector.

**A `WComboBox` renders as a `<select>`.** If the fixture's helpers cannot drive one, check how any other `<select>` on the site is tested before inventing a new approach.

- [ ] **Step 5: Run and watch them pass**

```
cmake --build build -j8 && ctest --test-dir build
```

- [ ] **Step 6: Run the accessibility suite**

```
cd e2e && npm test
```
Expected: all pass. This panel is on `/members`, which axe checks with zero exclusions. A `<select>` without a bound label fails there and not in ctest.

- [ ] **Step 7: Break the code**

Delete `next.watch_on_assign = assign_box->isChecked();` from the Save handler. Rebuild.
Expected: "saving a digest time does not reset the watch checkboxes" FAILS.

Restore, **`touch src/widgets/members_section.cpp`**, rebuild, confirm green.

- [ ] **Step 8: Commit**

```bash
git add src/widgets/members_section.cpp tests/test_members_section.cpp
git commit -m "feat(members): let a member choose when their digest arrives"
```

---

### Task 6: Deployment check and documentation

**Files:**
- Modify: `scripts/verify-deployment.sh` (the "mail leaves the building" section)
- Modify: `README.md`, `docs/known-issues.md`
- Modify: `docs/superpowers/specs/2026-08-24-outbound-email-design.md` (mark Part D done)

**Interfaces:** none.

- [ ] **Step 1: Add the deployment check**

The existing section already stands up mailpit and seeds a contact submission by talking to SQLite directly. Add an equivalent for the task digest, in the same style and with the same "a broken fixture must SKIP, not FAIL" discipline the contact-digest seeding already uses:

- set one member's `task_user_prefs.digest_at_minutes` to `0` (midnight, so it is due at any hour the check runs),
- give that member a verified address (`auth_user.email`, `email_verified_at`),
- create a watched task with a comment from somebody else so `unread_for` returns something,
- backdate that address's row in `email_digest_watermark` so the next tick is due,
- restart the app, wait, and assert mailpit received a message addressed to that member.

Assert on the recipient, not just on a count — the existing check already counts `"To"` occurrences and would pass on the contact digest alone.

- [ ] **Step 2: Run it**

```
bash scripts/verify-deployment.sh
```
Expected: every check passes, including the new one. It takes several minutes and rebuilds the image.

- [ ] **Step 3: Verify the check has teeth**

Set the seeded member's `digest_at_minutes` back to `-1` in the fixture, re-run, and confirm the new check FAILS. Then restore it.

This matters because the check could otherwise pass on the contact digest's message and never notice the task digest was never sent.

- [ ] **Step 4: Update `README.md`**

In the outbound email section, after the password-reset paragraph, record: watchers with a verified address can opt into one daily summary at a time they choose on `/members`; it lists only what they have not read and have not already been emailed; it links back and never carries comment text; at most ten entries then "and N more"; and **it is off until they turn it on**, with the reason.

- [ ] **Step 5: Update `docs/known-issues.md`**

Record, in that file's voice:

- **The digest is deliberately delayed.** Up to fifteen minutes late, because the loop ticks every fifteen minutes; the quarter-hour setting exists so the offer matches what can be delivered. The in-app badge is the real-time channel.
- **A digest is not proof of delivery.** Enqueued is not sent; a permanent SMTP failure redacts the row (see Part A's entries) and nothing tells the member.
- **Two conditions, not one.** Unread AND not-yet-emailed. A member who reads everything in the app gets no mail, which is intended and will look like a bug to anyone who only reads the spec's "watchers receive one daily message".
- **The watermark is not advanced when there is nothing to send.** Otherwise activity arriving later the same day would be treated as covered by a digest that never went out.
- **Its own `try` per recipient.** One bad address must not stop the rest of the list; the failure goes to the log and nowhere else.
- **The task digest reuses `email_digest_watermark`**, keyed on the member's address, so a member who changes their address starts from a fresh watermark and gets one catch-up digest of everything still unread.

- [ ] **Step 6: Mark the spec's Part D milestone complete**

In `docs/superpowers/specs/2026-08-24-outbound-email-design.md`, mark milestone 6 done in whatever way milestones 1–5 were marked. Check `CLAUDE.md`'s "Read before changing anything" section too: it describes sub-project status and should now say sub-project 5 is complete.

- [ ] **Step 7: Grep for stale claims**

```bash
grep -rn "Part D\|task digest\|not yet built\|deferred" README.md docs/known-issues.md CLAUDE.md
```
Correct anything that still says the task digest is unbuilt. **Verify each claim against the code before writing it down** — a doc that says something false is worse than one that says nothing.

- [ ] **Step 8: Commit**

```bash
git add scripts/verify-deployment.sh README.md docs/known-issues.md docs/superpowers/specs/ CLAUDE.md
git commit -m "docs(mail): the task digest, and what it deliberately does not do"
```

---

## Self-Review

**1. Spec coverage.**

| Spec requirement | Task |
|---|---|
| Watchers with a verified address get one daily message | 4 (source resolves `verified_email`) |
| Covers comments, mentions, assignments not yet emailed | 3 + 4 (`unread_for` + watermark) |
| Governed by the preferences panel on `/members` | 5 |
| Per-member digest time, quarter hour, site timezone | 1 (storage), 5 (UI), 4 (`is_due`) |
| Joins `task_user_prefs` rather than a second preferences home | 1 |
| The `tasks` domain's third migration, version 3 | 1 |
| Schema-equality test, following the domain's own precedent | 1 |
| Entries link back rather than reproducing thread content | 2 |
| "and N more" cutoff, number left to implementation | 2 (ten) |
| `verify-deployment.sh` covers a real SMTP server | 6 |
| Documentation deliverables | 6 |

No gaps.

**2. Placeholder scan.** No "TBD"/"handle edge cases"/"similar to Task N". Three places deliberately say *check the codebase rather than trust this plan* — the fixture helper names in Tasks 4 and 5, `display_name_for` in Task 4, and the `ALTER TABLE` default text in Task 1. Each names exactly what to check and what to do if it differs. That is a real instruction, not a placeholder: inventing names for helpers in a ~2500-line test file would produce code that does not compile.

**3. Type consistency.** `digest_at_minutes` is `int` everywhere (`-1` = off). `digest_item` fields match between Task 2's header, Task 4's adapter and the composer body. `digest_candidate` is `{user_id, digest_at_minutes}` in Tasks 3 and 4. `compose_task_digest(items, to, site_url, display_zone)` has the same parameter order in Task 2's header, its body, and Task 4's call.

**One risk this plan cannot resolve from reading alone:** Task 4's `main.cpp` adapter opens its own `task_db` and `user_db` on the sending thread, once per tick. That is correct for thread safety, but on a site with many opted-in members it is a query per member per fifteen minutes. The team is a high-school robotics club, so this is tens of rows at most; if the reviewer disagrees, the fix is a batch query in `task_db`, not a shared session.
