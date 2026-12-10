# Students Have No Email Address Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A Student account never holds an email address and is never mailed; everyone else is unchanged.

**Architecture:** The rule lives in `auth::user_db`: the email writes refuse a Student, a role change to Student clears the address in its own transaction, and every address a sender reads (`verified_email`, the sign-in notice) answers nothing for a Student. The screens then stop offering what a Student cannot have.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2 (ctest), Playwright + axe.

**Spec:** `docs/superpowers/specs/2026-12-09-students-no-email-design.md`

## Global Constraints

- Who: the Student role (`auth::role::student`) and only it. Mentors, parents, coaches, admins unchanged.
- Refusal sentence, exact: "Student accounts don't have an email address. Ask a coach if you need a new link to sign in."
- My account line for a Student, exact: "Ask a coach if you need a new link to sign in."
- Forgot page line, exact: "Students: ask a coach for a new link."
- No data migration; no new reset flow; Google sign-in unchanged (`google_email` is shown only, never mailed).
- Project rules in CLAUDE.md apply (build `cmake --build build -j8`, `ctest --test-dir build -j8`; e2e on port 9120, one spec file per invocation; `ui::` helpers for text, buttons, checkboxes; every axe scan through `scanBothSchemes`; a control reached only by a state gets an `a11y-states.spec.ts` entry).

## Rulings made while planning

- "Checked where mail is queued": `mail::queue` sees only a recipient address and cannot know a role, so the check sits on the two places every sender gets an account's address from: `user_db::verified_email` and `user_db::notify_locked`. The change-password notice (`change_password_form.cpp:~220`) reads `email_for` directly; it moves to `verified_email`, so no sender reads an address any other way.
- Dropping a Student's unsent outbox rows: the outbox is keyed by recipient address, so the role change deletes unsent rows (`failed = 0`) whose `recipient` is the account's old address, **only when no other account holds that address** (a parent sharing a family address keeps their mail). Through a statement on `user_db`'s session, like `mail::enqueue_on`; skipped when the outbox table does not exist (mail never configured).

## Review Focus

1. A forged post to My account's email form by a Student (no form rendered): refused with the sentence, nothing stored — Task 1 test on `set_email`, Task 2 test that the page has no form.
2. A coach changing a student's role while a verification link is outstanding: the link no longer verifies anything — Task 1 test (`redeem_verification` false after the change).
3. A Student → mentor change: no address appears, the mentor may then add one — Task 1 test.
4. An outbox row for an address a parent also holds survives the student's role change — Task 1 test.
5. A Student who had chosen a digest time before: no digest is sent (no verified address), and saving My account's other preferences leaves the stored time alone — Task 2 test.

---

### Task 1: The rule in `user_db`

**Files:**
- Modify: `src/auth/user_db.hpp` (`email_error`), `src/auth/user_db.cpp` (`set_email`, `mint_verification_token`, `verified_email`, `notify_locked`, `change_role`), `src/widgets/change_password_form.cpp` (the notice reads `verified_email`)
- Add the sentence: `auth::student_email_sentence` (a `constexpr std::string_view` in `src/auth/user_db.hpp`, beside `email_error`)
- Test: `tests/test_user_db.cpp` (or the existing email test file it uses; keep them together)

**Interfaces:**
- Produces: `auth::email_error::student_account` (new enumerator); `auth::student_email_sentence` = "Student accounts don't have an email address. Ask a coach if you need a new link to sign in."; `verified_email(id)` answers nullopt for a Student whatever is stored.

- [ ] **Step 1: Write the failing tests** (`[email][student]`):
  - `set_email` on a Student, by themselves and by a coach, answers `email_error::student_account`; `email_for(id).address` stays empty.
  - `mint_verification_token` on a Student answers `student_account` and mints nothing.
  - A mentor with a verified address changed to Student by a coach: `email_for(id)` is `{"", false}`, a verification token minted before the change no longer redeems, an unsent outbox row to that address is gone, an outbox row to the same address held by a parent account stays, and a sent/failed row is untouched.
  - Student → mentor: `email_for` empty; then `set_email` succeeds.
  - `verified_email` and the sign-in notice writer get nothing for a Student whose row was hand-set to a verified address (write the row directly in the test).
- [ ] **Step 2: Run** `ctest --test-dir build -j8 -R user_db` — Expected: the new cases FAIL.
- [ ] **Step 3: Implement.** The refusals come after the existing `not_found` / `not_permitted` checks (a non-holder still gets `not_permitted`, never learning the role). The role-change clearing sits beside the content and task grant clearing in `change_role`'s transaction, recording no new event type. `change_password_form` reads `verified_email`.
- [ ] **Step 4: Run** `cmake --build build -j8 && ctest --test-dir build -j8` — Expected: all pass.
- [ ] **Step 5: Commit** `feat(auth): a Student account holds no email address`

### Task 2: The screens

**Files:**
- Modify: `src/widgets/members_section.cpp/.hpp` (Signing in card, `build_email_panel`, `build_task_preferences`, `build_reset_form`), `src/admin/account_manage.cpp` (`email_text` / line ~353), and any screen mapping `email_error` (grep for `email_error::`) to say `student_email_sentence`
- Test: `e2e/specs/members.spec.ts` (or the spec holding My account's email tests), `e2e/specs/accounts.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 1's `email_error::student_account`, `auth::student_email_sentence`.
- Produces: ids `#signin-student-note` (My account line) and `#reset-student-note` (Forgot page line).

- [ ] **Step 1: Write the failing e2e tests:**
  - A Student's My account (mail configured, as the suite runs): no `#email-address`, no `.account-email`, no `#task-pref-digest-at`; `#signin-student-note` reads "Ask a coach if you need a new link to sign in."; with and without JavaScript.
  - A mentor's My account still has `#email-address` and `#task-pref-digest-at`.
  - Signed-out `/members`: `#reset-student-note` reads "Students: ask a coach for a new link." under "Forgot your password?".
  - Manage for a Student shows no email text in its line; for a mentor without one it still says "No email address".
  - Saving a Student's task preferences leaves `digest_at_minutes` as stored (read through the server's database as other specs do).
- [ ] **Step 2: Run** each spec file alone — Expected: the new tests FAIL.
- [ ] **Step 3: Implement.** A Student gets no email panel and no digest row (the save handler already leaves the time alone when `m_digest_select` is null). The Signing in card's line is shown for a Student whatever mail's configuration. The Forgot line is a `field-help` paragraph after the existing explanation.
- [ ] **Step 4: Add** an `a11y-states.spec.ts` entry "My account, as a student" (`present: ['#signin-student-note']`), and take screenshots of a Student's My account and of signed-out `/members` at 390 and 1280 into the workspace; look at them (the line must sit naturally in the card, no empty card left behind).
- [ ] **Step 5: Run** the touched spec files, `a11y-states.spec.ts`, then `ctest --test-dir build -j8` — Expected: all pass.
- [ ] **Step 6: Commit** `feat(members): My account and Manage offer no email to a Student`
