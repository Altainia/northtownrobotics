# Display Names and the Task Grant Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** People can choose their display name (when claiming an account, from My account), and a coach can override it with a logged history. A per-person grant lets a student or mentor create, assign and archive tasks.

**Architecture:** One pure rule module, `auth::display_name_rules`, defines a name and its key. `user_db` stores a unique key, the two grants and a name-history table (auth migration version 7). The screens (My account, Manage, the claim page) call one shared name form.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo on SQLite, Catch2 under ctest, Playwright with axe.

**Spec:** `docs/superpowers/specs/2026-12-05-accounts-names-and-task-grant-design.md`

## Global Constraints

- **Build and test:**
  - Build with `cmake --build build -j8`. SCSS changes need `copy_resources`.
  - Run test binaries directly (`ctest -R` matches case names).
  - Run e2e one spec at a time, on port 9120.
  - Never `pgrep -f` or `pkill -f` on a pattern that appears in your own command line.
- **Name rules:**
  - Trim the ends and collapse inner whitespace runs to one space.
  - Refuse a name that is empty, contains `@`, is longer than 40 code points, or contains Unicode Cc or Cf characters (our own table, no ICU).
  - The key is the normalized name with ASCII letters lower-cased.
  - Refusal for a taken name: "That name is already in use. Choose another." It never names the other account.
- **Labels:**
  - "Allow changing their own name": `auth_user.name_self_service`, default 1, session grant `change_own_name`.
  - "Allow creating, assigning and archiving tasks": `auth_user.task_creator`, default 0, session grant `create_tasks`. Students and mentors only.
- **Session grants:** both are OR-ed into the session, never returned by `capabilities_for()`. A role change clears `task_creator` for anything but student or mentor.
- **Auth migration version 7:**
  - Columns are guarded on `pragma_table_info`.
  - The `display_name_change` table is guarded on `sqlite_master`.
  - Existing names are normalized in place. The migration fails loudly, naming the accounts, on a key clash or a name still refused after normalizing.
- **UI rules:**
  - Text goes through `ui_text`, in American spelling.
  - Buttons go through `ui::add_button`, checkboxes through `ui::form_checkbox`, and questions through `ui::confirm_popup`.
  - Saves follow `dirty_form.hpp`.
  - A press re-checks the actor with `ui::actor_check`.
  - Never use a `Wt::JSlot`.
  - A `<dialog>` is built on the full render only.
- **Test coverage:** every new visible state goes into `a11y-states` (both palettes), and every new signed-in route into `no-sideways-scroll`.
- **TDD:** watch every behavior test fail first.
- **Commits:** end every commit message with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- **Docs:** CLAUDE.md and `docs/known-issues.md` are updated in the same commit as the rule they describe.

## Review Focus

1. **Two people save the same new name at once.** The second gets "That name is already in use. Choose another.", not an error page or a 500. The unique index answers inside the write (Task 1).
2. **A name made only of spaces or invisible characters** (`"   "`, `"​"`, `"Sam​Lee"`) is refused, or normalizes to a refused empty name. It never stores a name that looks blank or identical to another (Task 1).
3. **A renamed person and mentions.** Comments that mentioned them before the rename still notify them, because stored ids are unchanged. A new comment mentioning the new name reaches them, and the old name no longer resolves to them (Task 3).
4. **A grant holder whose role changes to parent while their board is open.** The next press re-derives the permissions, and "+ New task" no longer works (Task 2).
5. **A claim whose chosen name is refused.** The token stays unspent, and the same link works again with a different name (Task 5).

---

### Task 1: The name rules, the schema and user_db

**Files:**
- Create: `src/auth/display_name_rules.hpp`, `src/auth/display_name_rules.cpp`
- Modify: `src/auth/user.hpp` (`auth_user` fields), `src/auth/auth_migrations.cpp` (version 7), `src/auth/user_db.hpp`, `src/auth/user_db.cpp`, `src/auth/capability.hpp` (two grant bits), `src/auth/role.hpp` (`may_hold_task_grant`), the seed loader and `--create-admin` paths, the CMake lists
- Test: `tests/test_display_name_rules.cpp` (new), `tests/test_user_db.cpp`, `tests/test_auth_migration.cpp`

**Interfaces (produced):**
- In `display_name_rules.hpp`:
  - `std::string auth::normalize_display_name(std::string_view)`
  - `std::optional<std::string> auth::display_name_refusal(std::string_view normalized)`: the sentence, or nullopt.
  - `std::string auth::display_name_key(std::string_view normalized)`
- `capability::change_own_name` and `capability::create_tasks`: the next free bits after `draft_content`. `constexpr bool auth::may_hold_task_grant(role)` is true for student and mentor.
- `struct name_change { long long subject_id; long long actor_id; std::string old_name; std::string new_name; Wt::WDateTime at; }`
- On `user_db`:
  - `std::expected<void, std::string> set_display_name(const actor& by, long long subject_id, std::string_view name)`.
    - The error is the refusal sentence.
    - It allows `by` equal to the subject only when the subject holds `change_own_name`, and anyone else only with `manage_users`.
    - It writes the history row in the same immediate transaction, and an unchanged name writes nothing.
  - `std::vector<name_change> name_history(long long subject_id)`, newest first.
  - `bool set_name_self_service(const actor& by, long long user_id, bool granted)`, which refuses for one's own account.
  - `bool set_task_creator(const actor& by, long long user_id, bool granted)`, which refuses for any role outside `may_hold_task_grant`.
  - Grants and removals record `auth_event` rows `name_permission_given` / `name_permission_removed` / `task_grant_given` / `task_grant_removed`.
  - `create_user` and the seed normalize and check names, and refuse a taken one with the same sentence.
  - `change_role` clears `task_creator`.
  - The account deletion removes the subject's history rows.

- [ ] **Step 1: Write failing unit tests.**
  - Normalize cases:
    - `normalize_display_name("  Sam   Lee ") == "Sam Lee"`
    - a tab and a newline collapse to one space
  - Refusal cases:
    - `""` gives a refusal
    - `"a@b"` gives a refusal
    - 41 code points `"é"` gives a refusal; 40 gives none
    - `"Sam​Lee"` (Cf) gives a refusal
    - `"Sam\u0007"` (Cc) gives a refusal
    - `"‮evil"` gives a refusal
  - The key: `display_name_key("Sam Lee") == display_name_key("sAM lEE")`, and `"Zoë"`'s key keeps `ë`.
  - user_db:
    - "two accounts cannot share a key": a second `set_display_name` to "sam lee" returns the sentence.
    - "a self change without the permission is refused".
    - "a coach may change anyone's name, permission or not".
    - "each change writes one history row with actor and old and new names".
    - "an unchanged name writes no row".
    - "task_creator cannot be granted to a parent or coach".
    - "change_role to parent clears task_creator".
    - "the session holds change_own_name by default and create_tasks only when granted".
  - Migration:
    - "version 7 normalizes ' Sam  Lee ' to 'Sam Lee' and sets keys".
    - "version 7 fails naming both accounts when two names share a key".
    - "version 7 fails naming the account when a name still contains @".
    - "version 7 sets name_self_service 1 and task_creator 0 on existing rows".
- [ ] **Step 2: Run** `build/tests/test_display_name_rules`, `build/tests/test_user_db` and `build/tests/test_auth_migration`. Expected: FAIL, as compile errors or failed checks.
- [ ] **Step 3: Implement.**
  - The Cf table covers U+00AD, U+061C, U+180E, U+200B–U+200F, U+202A–U+202E, U+2060–U+2064, U+2066–U+206F, U+FEFF and U+FFF9–U+FFFB. Cc is U+0000–U+001F and U+007F–U+009F.
  - Decode strictly as UTF-8. Invalid UTF-8 is refused.
  - The unique index is on `display_name_key`.
  - A Dbo constraint failure on that index maps to the taken-name sentence.
- [ ] **Step 4: Run** the three binaries, then the full ctest. Expected: PASS. Make the e2e fixtures' display names unique wherever a seed or helper gives two accounts the same name; grep `e2e/` for name helpers.
- [ ] **Step 5:** Update CLAUDE.md's migrations paragraph ("the `tasks` and `auth` ones are at version 6"; auth is now 7, and say what 7 holds) and the grants list. Commit `feat(auth): display name rules, unique keys, the name history and two grants`.

### Task 2: The task grant on the board, and Manage's two permissions

**Files:**
- Modify: `src/tasks/permissions.cpp`, `src/admin/account_manage.cpp`, `src/admin/accounts_view.cpp` if the list shows grants
- Test: `tests/test_task_permissions.cpp`, `tests/test_account_manage.cpp`, `e2e/specs/accounts.spec.ts`, `e2e/specs/tasks.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: `capability::create_tasks`, `capability::change_own_name`, `user_db::set_task_creator`, `set_name_self_service` and `may_hold_task_grant` (Task 1).
- Produces: `permissions_for` sets `create_tasks`, `archive_tasks`, `reassign` and `edit_details` for a `create_tasks` holder, never subtracted by the toggles. It does not set `manage_settings` or `take_down_attachments`.

- [ ] **Step 1: Write failing tests.**
  - Table rows in `test_task_permissions`:
    - "a student holding create_tasks may create, archive, reassign and edit with every toggle off";
    - "and may not manage settings or take down attachments".
  - Manage:
    - "Permissions lists 'Allow changing their own name' Yes for a new student and 'Allow creating, assigning and archiving tasks' No";
    - "the task row is absent for a parent and a coach";
    - "the name row is absent on one's own account";
    - "Allow and Remove record auth_event rows".
  - e2e:
    - a student given the grant sees "+ New task", creates a task assigned to another member, and archives it;
    - **(Review Focus 4)** a holder whose role is changed to parent in another tab presses "+ New task" and is refused, with the board redrawn without the button.
- [ ] **Step 2: Run them.** Expected: FAIL.
- [ ] **Step 3: Implement.** The Manage rows follow the existing grant rows' pattern: Yes / No, Allow / Remove, `ui::set_button_label` full names, without JavaScript too.
- [ ] **Step 4: Run.**
  - Unit: the full ctest.
  - e2e: `accounts.spec.ts`, then `tasks.spec.ts` (in the background).
  - Add a11y state "Manage showing both new permissions".
- [ ] **Step 5: Commit** `feat(tasks): a grant to create, assign and archive tasks`.

### Task 3: Changing your own name from My account

**Files:**
- Create: `src/widgets/name_form.hpp`, `src/widgets/name_form.cpp`. This is the one form for a name (a field, the hint "Up to 40 characters. No @.", Save, Cancel, a refusal line), used by Tasks 3, 4 and 5.
- Modify:
  - `src/widgets/members_section.cpp`, the Signing in card;
  - `src/northtown_app.cpp`, routing `/account/name`, with the same gate as `/account/password`;
  - the header name refresh.
- Test: `tests/test_name_form.cpp`, `tests/test_members_section.cpp`, `e2e/specs/members.spec.ts`, `e2e/specs/a11y-states.spec.ts`, `e2e/specs/no-sideways-scroll.spec.ts`

**Interfaces:**
- Consumes: `user_db::set_display_name` (Task 1).
- Produces: `ui::name_form`, a `WContainerWidget`. It is built with the current name and a `submit(std::string) -> std::expected<void, std::string>` callback. It exposes `saved()` (a `Wt::Signal<std::string>`, the stored name) and `cancelled()`. Its ids are prefixed by a caller-given id (`change-name`, `manage-name`, `claim-name`).

- [ ] **Step 1: Write failing tests.**
  - Unit:
    - "Signing in shows the name and 'Change name…'";
    - "without change_own_name it shows 'Your name can be changed by a coach.' and no button";
    - "a refused name keeps the typing and shows the sentence";
    - "a saved name updates the header card's name and initials".
  - e2e:
    - change the name in the popup and see it in the header;
    - the same without JavaScript at `/account/name`;
    - **(Review Focus 3)** after renaming Sam to Samwise:
      - a comment written earlier that mentioned "@Sam" still lists Sam among the mentioned, and its notification still reaches them;
      - a new comment with "@Samwise" notifies them;
      - a new comment with "@Sam" notifies no one.
- [ ] **Step 2: Run them.** Expected: FAIL.
- [ ] **Step 3: Implement.** The popup is a `ui::modal_dialog` built in My account's constructor. The page `/account/name` mirrors `/account/password`. The signed-out and no-permission answers follow the spec's sentences.
- [ ] **Step 4: Run.**
  - Unit: the full ctest.
  - e2e: `members.spec.ts`.
  - Add a11y states "My account's Change name popup" and "/account/name without the permission".
  - Add `/account/name` to `no-sideways-scroll`.
- [ ] **Step 5:**
  - Rewrite `tasks/mentions.hpp`'s hazard note: the bound is the name rules, not who sets names.
  - Commit `feat(account): change your own name`.

### Task 4: The coach's override and the name history in Manage

**Files:**
- Modify: `src/admin/account_manage.cpp` and its no-JavaScript pages (`/admin/accounts/<id>`)
- Test: `tests/test_account_manage.cpp`, `e2e/specs/accounts.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:** consumes `ui::name_form` (Task 3), and `user_db::set_display_name` and `name_history` (Task 1).

- [ ] **Step 1: Write failing tests.**
  - Unit:
    - "Manage's grid has a Display name row with Change… for another account";
    - "no Change… on one's own account";
    - "a coach's change records the coach as actor";
    - "Name history lists 'Sam → Samwise, by Coach Rivera, <date>' newest first";
    - "'by themselves' for a self change";
    - "a removed actor shows auth::removed_member_name";
    - "'No changes.' with none".
  - e2e:
    - a coach renames a student whose own permission is off, and the history shows it;
    - **(Review Focus 1)** two tabs race the same new name for two accounts. The second gets "That name is already in use. Choose another."
- [ ] **Step 2: Run them.** Expected: FAIL.
- [ ] **Step 3: Implement.**
  - The form is stacked over Manage as a `confirm_popup`-style question, or in place without JavaScript.
  - Dates go through `display::short_date_time` via `ui::short_when`.
- [ ] **Step 4: Run.**
  - Unit: the full ctest.
  - e2e: `accounts.spec.ts`.
  - Add a11y state "Manage with the name form open and a history".
- [ ] **Step 5: Commit** `feat(accounts): a coach can change a name, and Manage shows its history`.

### Task 5: Choosing a name when claiming an account

**Files:**
- Modify: `src/pages/claim_page.cpp`, `src/auth/user_db.cpp` (`redeem_claim` gains an optional name)
- Test: `tests/test_claim_page.cpp`, `tests/test_user_db.cpp`, `e2e/specs/accounts.spec.ts` (or wherever claims are driven), `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: the Task 1 rules, and `ui::name_form`'s field markup where it fits a plain form (the claim page has no popup).
- Produces: `claim_result redeem_claim(const std::string& raw_token, const std::string& password, std::optional<std::string> display_name)`. A refused name returns a new `claim_result` value carrying the sentence and spends nothing.

- [ ] **Step 1: Write failing tests.**
  - Unit:
    - "the claim page shows Display name pre-filled with the current name";
    - "blank or unchanged keeps the name and writes no history";
    - "a changed name is stored and recorded with the account as actor";
    - **(Review Focus 5)** "a refused name refuses the claim, keeps the token unspent, keeps the typed name and clears the passwords";
    - "a taken name gives the taken sentence";
    - "without change_own_name: no field, and 'Your name on the site: <name>.'".
  - e2e: claim with a new name and see it in the header; claim with a taken name, then again with another, using the same link.
- [ ] **Step 2: Run them.** Expected: FAIL.
- [ ] **Step 3: Implement.** The password and the name are applied in one immediate transaction.
- [ ] **Step 4: Run.**
  - Unit: the full ctest.
  - e2e: the claim specs.
  - Add a11y states "the claim page with the name field" and "the claim page without the name permission".
- [ ] **Step 5:**
  - Update CLAUDE.md, adding a paragraph for the finished feature and the spec to the reading list.
  - Commit `feat(claim): choose your name when you claim your account`.
