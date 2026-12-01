# The System Actor Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace `user_db`'s `actor_id == 0` ("the system") with a type that cannot be confused with an id, so a stray `0` fails closed; then audit `docs/known-issues.md`'s debt list down to real debt.

**Architecture:** A header-only value type `auth::actor` (system, or a user id) replaces `long long actor_id` on every `user_db` entry point that grants or checks authority. The integer encoding survives only where an event row is written. The documentation work is a separate commit that moves entries, corrects two stale facts and closes the actor entry.

**Tech Stack:** C++23, Wt 4.15 / Wt::Dbo over SQLite, Catch2, CMake.

**Spec:** `docs/superpowers/specs/2026-11-30-system-actor-design.md`

## Global Constraints

- Build with a job cap: `cmake --build build -j8`, never a bare `-j`.
- No schema change and no migration: `auth_event.actor_id` stays `0` for the system.
- Only `auth::user_db` changes its actor parameters. `task_db`, `attendance_db` and `revision_db` actor ids are out of scope.
- `actor::user(id)` with `id <= 0` is never the system; every authority check refuses it with the function's ordinary refusal. No exception is thrown.
- No implicit conversion from an integer to `auth::actor`.
- After restoring a mutated file, `touch` it before rebuilding (CLAUDE.md, Testing).
- The actor change and the documentation are separate commits.

## Review Focus

1. A signed-out session (`session.user_id == 0`) reaching `list_users_with_capability`: today it is the system and lists every holder's name; it must return an empty vector. Test in Task 2.
2. A negative id (`actor::user(-1)`): refused exactly like `actor::user(0)`. Test in Task 1 (`is_valid_user`) and Task 2 (`create_user`).
3. Self-service reset (`begin_password_reset`) must still mint a link for the account itself, which `mint_claim_token`'s self-claim rule would refuse for a user actor; it must pass `actor::system()`. The existing reset tests in `tests/test_user_db.cpp` / `tests/test_reset_mail.cpp` cover it and must stay green.
4. `remove_user`'s "cannot delete yourself" and `set_email`'s "actor is the holder" comparisons must compare the actor's id, and a system actor is never "the holder". Test in Task 2.
5. Events written by the system still store `actor_id == 0` (the history and account_manage's "link created" read the stored rows). Test in Task 2.

---

### Task 1: `auth::actor`

**Files:**
- Create: `src/auth/actor.hpp`
- Create: `tests/test_actor.cpp`
- Modify: `tests/CMakeLists.txt` (a `test_actor` target and `catch_discover_tests`, following the pattern of an existing header-only test target such as `test_auth_role`)

**Interfaces:**
- Produces, in namespace `auth`:
  ```cpp
  class actor {
  public:
      static constexpr actor system() noexcept;
      static constexpr actor user(long long id) noexcept;
      constexpr bool is_system() const noexcept;
      // The id of a user actor, nullopt for the system.
      constexpr std::optional<long long> user_id() const noexcept;
      // A user actor whose id is positive. The system is not a valid user.
      constexpr bool is_valid_user() const noexcept;
      // Only for writing an auth_event row: 0 for the system, else the id.
      constexpr long long stored_id() const noexcept;
      friend constexpr bool operator==(const actor&, const actor&) = default;
  private:
      constexpr actor(bool system, long long id) noexcept;
      bool m_system; long long m_id;
  };
  ```

- [ ] **Step 1: Write the failing tests** in `tests/test_actor.cpp`:
  - `"the system is the system and has no user id"`: `actor::system().is_system()`, `!actor::system().user_id()`, `!actor::system().is_valid_user()`, `actor::system().stored_id() == 0`.
  - `"a user actor carries its id"`: `actor::user(42)`: `!is_system()`, `user_id() == 42`, `is_valid_user()`, `stored_id() == 42`.
  - `"a zero or negative user id is not the system and not valid"`: for `0` and `-1`: `!is_system()`, `!is_valid_user()`, `actor::user(0) != actor::system()`.
  - `"an integer does not convert to an actor"`: `STATIC_REQUIRE(!std::is_convertible_v<long long, auth::actor>)` and `STATIC_REQUIRE(!std::is_constructible_v<auth::actor, long long>)`.
- [ ] **Step 2: Build and run; expect a compile failure** (`actor.hpp` missing): `cmake --build build -j8 --target test_actor`.
- [ ] **Step 3: Implement `src/auth/actor.hpp`** to the interface above, with a header comment saying why it exists (a signed-out session's id is 0, and 0 used to mean the system).
- [ ] **Step 4: Run** `cmake --build build -j8 --target test_actor && ctest --test-dir build -R actor --output-on-failure`. Expected: all pass.
- [ ] **Step 5: Commit** `feat(auth): an actor type that is the system or a user, never a bare id`.

### Task 2: `user_db` takes an actor, and every caller passes one

**Files:**
- Modify: `src/auth/user_db.hpp` (the signatures at lines 262, 278, 357, 358, 387, 475, 492, 500, 504, 571, 671, 693, 694, 699, 710 and their comments)
- Modify: `src/auth/user_db.cpp` (every `actor_id == 0` / `!= 0`, lines ~379–1910)
- Modify: `src/main.cpp:238`; `src/admin/account_manage.cpp` (326, 504, 699, 851, 1007); `src/admin/accounts_view.cpp:229`; `src/widgets/members_section.cpp` (1281, 1295, 1426); `src/tasks/archive_form.cpp:24`, `tasks_shell.cpp:288`, `task_details_panel.cpp:296`, `new_task_form.cpp:125`, `timeline_view.cpp:110`, `comment_thread.cpp:939`
- Modify: every test calling these functions (34 files; the compiler lists them)
- Test: `tests/test_user_db.cpp`

**Interfaces:**
- Consumes: `auth::actor` (Task 1).
- Produces — the new `user_db` signatures (parameter order unchanged; only the type changes):
  - `create_user(..., const actor& by)`, `mint_claim_token(long long user_id, const actor& by, int lifetime_days = ...)`
  - `set_email(long long user_id, const std::string&, const actor& by)`, `remove_email(long long user_id, const actor& by)`, `mint_verification_token(long long user_id, const actor& by, ...)`
  - `list_users(const actor& by)`, `list_users_with_capability(const actor& by, capability)`
  - `change_role(long long user_id, role, const actor& by)`, `remove_user(long long user_id, const actor& by)`
  - `set_attendance_editor(const actor& by, long long user_id, bool)`
  - private: `record_event_locked(const actor& by, long long subject_id, const std::string&)`, `actor_is_permitted_locked(const actor&)`, `actor_holds_capability_locked(const actor&, capability)`, `manager_tally_locked(std::optional<long long> excluding)`, `manager_count_locked(std::optional<long long> excluding)`. `actor_capabilities_locked(long long)` keeps its id.
- Rules inside `user_db.cpp`: `is_system()` replaces `== 0`; an actor that is neither the system nor `is_valid_user()` is refused by `actor_is_permitted_locked` and `actor_holds_capability_locked`; "actor is the holder" (`set_email`, `remove_email`, `mint_verification_token`), "self claim" (`mint_claim_token`) and "deleting yourself" (`remove_user`) compare `by.user_id() == user_id`, which is false for the system; `set_attendance_editor` refuses the system as today (it has no admin row); `record_event_locked` writes `by.stored_id()`; `begin_password_reset` passes `actor::system()` and keeps its safety comment, reworded to name `actor::system()`; the manager count's "exclude nothing" is `std::nullopt`.
- Callers: screens pass `auth::actor::user(m_deps.session.user_id)` (or the `viewer_id` they hold); `--create-admin` and fixtures that create as the system pass `auth::actor::system()`.

- [ ] **Step 1: Write the fail-closed tests** in `tests/test_user_db.cpp`, under a new comment heading "An id of 0 is not the system". Each first creates `root` (admin) and `sam` (student) as `actor::system()`:
  - `"an actor id of 0 cannot create an account"`: `create_user("x","X",role::student, actor::user(0))` is `unexpected(create_error::not_permitted)`; same for `actor::user(-1)`.
  - `"an actor id of 0 cannot mint a claim link"`: `mint_claim_token(sam, actor::user(0))` is `unexpected(admin_error::not_permitted)`.
  - `"an actor id of 0 cannot change a role or remove an account"`: `change_role(sam, role::coach, actor::user(0)) == admin_error::not_permitted`; `remove_user(sam, actor::user(0)) == admin_error::not_permitted`; sam's role still student, sam still present.
  - `"an actor id of 0 lists nobody"`: `list_users(actor::user(0)).empty()`; `list_users_with_capability(actor::user(0), capability::use_task_board).empty()` while `list_users_with_capability(actor::system(), ...)` is not empty (sam holds use_task_board).
  - `"an actor id of 0 cannot set someone's email"`: `set_email(sam, "s@example.invalid", actor::user(0))` is `email_error::not_permitted` and sam's email is unchanged.
  - `"the system is never the account holder"`: `remove_user(root, actor::system())` is not `admin_error::self_removal` (it may be `last_manager`).
  - `"the system's events are stored with actor 0"`: after `create_user(..., actor::system())`, `events_for(id)` holds a `"created"` row with `actor_id == 0`; after `mint_claim_token(sam, actor::user(root))`, the `"claim_reissued"` row has `actor_id == root`.
- [ ] **Step 2: Change the signatures and bodies in `user_db.hpp` / `user_db.cpp`** per the Interfaces block.
- [ ] **Step 3: Convert every caller** in `src/` (the files listed) and in `tests/`, letting `cmake --build build -j8 2>&1 | grep error:` drive the list until it is empty. In tests, a literal `0` actor becomes `auth::actor::system()`, an id variable becomes `auth::actor::user(id)`.
- [ ] **Step 4: Run** `ctest --test-dir build -j8 --output-on-failure`. Expected: every test passes, the new ones included.
- [ ] **Step 5: Confirm the new tests bite.** Temporarily make `actor_is_permitted_locked` and `actor_holds_capability_locked` treat `by.user_id() == 0` as the system (today's behaviour). Rebuild; expected: every Step 1 test except the two storage/holder ones FAILS. Undo that edit by hand (not `git checkout`, which would also discard Step 2), `touch src/auth/user_db.cpp`, rebuild and rerun; expected: all pass.
- [ ] **Step 6: Run the e2e account specs** (the screens' callers changed): `cd e2e && npx playwright test specs/accounts.spec.ts specs/admin.spec.ts --project=main`. Expected: pass.
- [ ] **Step 7: Commit** `fix(auth): an actor id of 0 is refused, never the system` with a body naming the signed-out-session case.

### Task 3: known-issues audit, `.clang-format`, future work

**Files:**
- Modify: `docs/known-issues.md` (the "Deferred technical debt" section, lines ~1867–2076, and the destination sections named below)
- Modify: `docs/future-work.md`, `.clang-format`, `README.md` (the "A robot:" line, ~842)

**Interfaces:** none (documentation). Consumes Task 2's result: the `actor_id == 0` entry is closed by it.

- [ ] **Step 1: Delete the closed entries** (un-delete, `upsert_media_item`, sRGB, `BUILD_VERSION`, contact admin view, `--create-admin` on host, Enter submits, `change_role` validation, password reset) and the WText ordering entry, first moving each still-true fact: the restore-refused-while-slug-taken rule to the tier-2 editing section (line ~521); `link-surface` at exactly 4.5:1 with no margin to "The dark theme" (~3156); "a member with no confirmed email still needs a coach, on purpose" to "Self-service password reset (Part C)" (~2147); Enter's "check with real keyboard users" to the new list in Step 3.
- [ ] **Step 2: Add `## By design: user_db's transaction rules`** after "Operational behaviour worth knowing", holding the nested-refusal and `transaction_scope` entries verbatim, then the rate-limiting entry, then the clang-format entry reworded to record option (b) as taken (keep its table).
- [ ] **Step 3: Add `## Hand checks before release`** listing the Enter keyboard check and a pointer to "Board drag and drop"'s real-phone long press.
- [ ] **Step 4: Move the rest:** `can_remove_credential` into `future-work.md`'s "Ask before removing a password", dropping the stale "`.remove-credential` carries no colour-modifier class" sentence (it is destructive since the button system); `has_usable_credential` to "Changing a password, and signing out elsewhere" (~3807) as how-it-works; the e2e cap override to "Testing traps"; the robot-slug note's `legacy_redirects` sentence onto README's "A robot:" line; correct the contact inbox's "no outbound email, deliberately" (sub-project 5 shipped mail; the inbox still stores every message) wherever it lands.
- [ ] **Step 5: Close the actor entry.** Replace "Deferred technical debt"'s contents with one line: nothing is owed today; a new debt goes here, and an entry leaves when paid. Record the fix (the `auth::actor` type, `actor::user(0)` refused) in one short paragraph under the accounts material.
- [ ] **Step 6: `.clang-format`**: a comment block at the top saying it describes a style this repository has never followed, that `ColumnLimit: 0` un-wraps hand-wrapped lines, that it must not be run on the tree, and pointing to `docs/known-issues.md`'s "By design" clang-format entry. Then confirm it still parses: `clang-format --dump-config > /dev/null` from the repo root, exit 0.
- [ ] **Step 7: `future-work.md`**: an entry "Format the tree, then format automatically", **From:** the debt audit; when the repository gets its own remote, choose a real `ColumnLimit`, reformat in one commit on a quiet branch, and format automatically from then on (a hook or CI check).
- [ ] **Step 8: Check** `grep -n 'actor_id == 0' docs/known-issues.md` returns only the closed-fix paragraph, and every `known-issues.md#` anchor linked from README/CLAUDE.md still resolves (`grep -rn 'known-issues.md#' README.md CLAUDE.md docs`).
- [ ] **Step 9: Commit** `docs: the debt list holds only debt; clang-format left unrun by design`.
