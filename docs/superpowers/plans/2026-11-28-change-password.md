# Change Password and Signing Out Everywhere Else — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A signed-in member changes their own password from My account, and every credential
change (password change, claim, reset) actually signs out open tabs elsewhere — at their next
navigation or server-backed press — landing them on `/members` and returning them to their page
after they sign in again.

**Architecture:** `session_data` learns which sign-in token it belongs to, and
`user_db::refresh_session` answers a new `sign_in_ended` when that token row is gone. The existing
`admin::refresh_actor` re-check, already run on every navigation and by admin/attendance presses,
is extended to the task board, the bell, attendance sorting and My account through one injected
`ui::actor_check`. Signing a tab out is deferred until the current Wt event's handlers have
returned (an override of `WApplication::notify`), so no handler's widget is destroyed under it.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo over SQLite, Catch2, Playwright + axe-core.

**Spec:** `docs/superpowers/specs/2026-11-28-change-password-design.md` — read it first; this plan
argues from it and does not repeat its reasons.

## Global Constraints

- Build with `cmake --build build -j8` (never bare `-j`: it has run the machine out of memory).
  Unit tests: `ctest --test-dir build -R <name> --output-on-failure`. e2e: `cd e2e && npx playwright test <spec>`.
- Every `CLAUDE.md` hazard applies; in particular: `ui::set_plain_text` / `add_*` for text,
  `ui::status_region` for outcomes, `ui::modal_dialog` (one per screen) for the popup,
  `ui::scripted_slot` for a script-only control, `ui::page_link` for links, `ui::form_checkbox`
  for any checkbox, `.button-destructive` only for deleting buttons, no `Wt::JSlot`, no `title`.
- A new route prefix goes in `paths::claimed_prefixes`, and `CLAUDE.md`'s count ("fourteen
  entries") is updated with it.
- Every new popup, error state and page goes in `e2e/specs/a11y-states.spec.ts`'s `states`; scans
  go through `scanBothSchemes`.
- American spelling in all copy. Exact copy fixed by the spec:
  - change success: `Password changed. You've been signed out everywhere else; tabs in this browser stay signed in.`
  - signed-out notice on `/members`: `You've been signed out. Sign in again.`
  - account-gone notice on `/members`: `This account no longer exists, so you've been signed out.`
- Mail is optional: with no `NORTHTOWN_SMTP_HOST`, nothing is sent and every change still works.
- After restoring a mutated source in a "delete the code, watch the test fail" check, `touch` it
  before rebuilding (`CLAUDE.md`, Testing).

## Review Focus

1. **A stale tab in the same browser after a fresh sign-in** — tab B (old token) must not remove
   the cookie tab C just signed in with. Pinned in Task 2's e2e.
2. **A handler that discovers the sign-out keeps running** — any code after `refresh_actor` /
   `actor_check` returning "signed out" that touches the screen's widgets is a use-after-free once
   the deferred redirect runs. Pinned by Task 3's unit test (nothing written, nothing rebuilt) and
   reviewed per call site.
3. **No-JavaScript form posts** — the deferred redirect and the return-to-page must work on a plain
   HTML post, not only Ajax. Pinned in Task 2's and Task 6's `javaScriptEnabled: false` e2e.
4. **A forged return path** — the remembered path is only ever one this tab was on; never read from
   the URL or a post, never `/members`, `/claim/…`, `/verify/…`. Pinned by Task 2's unit test of
   `paths::is_return_path`.
5. **A right current-password guess with a rejected new password** must be indistinguishable from
   a wrong guess. Pinned by Task 4's ordering test.

---

### Task 1: A session knows its sign-in; `refresh_session` answers `sign_in_ended`

**Files:**
- Modify: `src/auth/session_data.hpp` (add `token_hash`)
- Modify: `src/auth/user_db.hpp`, `src/auth/user_db.cpp` (`verify_session_token`,
  `create_session_token`, `refresh_session`, `refresh_result`; remove `load_session`)
- Modify: `src/admin/revocation.hpp` (`refresh_actor` handles the new value)
- Modify: `src/widgets/members_section.cpp:352-353` (sign-in sets the token hash)
- Create: `tests/sign_in_fixture.hpp`
- Modify: every test calling `load_session` (13 files; `grep -rln "load_session(" tests`),
  including `tests/admin_test_fixture.hpp:293`
- Test: `tests/test_user_db.cpp`

**Interfaces:**
- Produces:
  - `auth::session_data::token_hash` — `std::string`, the SHA-256 hex of this browser's raw token;
    empty when signed out.
  - `enum class auth::refresh_result { not_signed_in, refreshed, account_gone, sign_in_ended }`.
  - `std::string user_db::create_session_token(session_data& out, int lifetime_days = session_lifetime_days)`
    — mints a token for `out.user_id`, sets `out.token_hash`, returns the raw token. (The existing
    `create_session_token(long long, int)` stays for callers that have no session.)
  - `verify_session_token` sets `out.token_hash` on success.
  - `refresh_session`: for a signed-in `out`, `sign_in_ended` when `out.token_hash` is empty, or no
    row has that hash, or the row's `user_id` differs from `out.user_id`, or it has expired;
    `account_gone` as today when the account does not resolve (checked first).
  - `admin::refresh_actor` treats `sign_in_ended` exactly as `account_gone` (callback, clear,
    `signed_out`).
  - `tests/sign_in_fixture.hpp`: `inline bool sign_in_for_test(auth::user_db& users, long long user_id, auth::session_data& out)`
    — `verify_session_token(create_session_token(user_id), out)`.

- [ ] **Step 1: Write the failing tests** in `tests/test_user_db.cpp`:
  - `TEST_CASE("refresh_session answers sign_in_ended once the session's token is deleted")` —
    sign in with `sign_in_for_test`; `REQUIRE(db.refresh_session(s) == auth::refresh_result::refreshed)`;
    end every sign-in for the account with `redeem_claim` on a `mint_claim_token(id, 0)` link;
    `CHECK(db.refresh_session(s) == auth::refresh_result::sign_in_ended)`.
  - `TEST_CASE("refresh_session answers sign_in_ended for a signed-in session with no token")` —
    `s.logged_in = true; s.user_id = id;` (no hash) → `sign_in_ended`.
  - `TEST_CASE("refresh_session answers sign_in_ended for an expired token")` —
    `create_session_token(s, -1)` style (lifetime in the past) → `sign_in_ended`.
  - `TEST_CASE("refresh_session answers sign_in_ended for another account's token")` — `s.token_hash`
    from user B, `s.user_id` = A → `sign_in_ended`.
  - `TEST_CASE("an account that is gone is still account_gone, not sign_in_ended")` — `remove_user`
    then refresh → `account_gone`.
  - `TEST_CASE("verify_session_token and create_session_token(session) fill token_hash")` — both
    non-empty, and equal for the same raw token.
- [ ] **Step 2: Run them; expect compile failure** (`token_hash`, `sign_in_ended` undefined).
  `cmake --build build -j8 --target test_user_db`
- [ ] **Step 3: Implement** the Produces list. The token query in `refresh_session` goes inside the
  transaction it already opens. Remove `user_db::load_session` (no production caller) and add
  `tests/sign_in_fixture.hpp`; replace every `load_session(id, s)` in `tests/` with
  `sign_in_for_test(users, id, s)` (the fixture must be included where used).
- [ ] **Step 4: Run all unit tests.** `cmake --build build -j8 && ctest --test-dir build --output-on-failure`
  Expected: all pass. A test that now fails with a signed-out actor is a test that built a session
  by hand (`logged_in = true`): give it a token through `sign_in_for_test`, never by exempting an
  empty `token_hash` in `refresh_session`.
- [ ] **Step 5: Delete the token check in `refresh_session`, confirm the first four new tests fail,
  restore, `touch src/auth/user_db.cpp`, rebuild, confirm they pass.**
- [ ] **Step 6: Commit** — `feat(auth): a session knows its sign-in, and refresh_session sees it end`

### Task 2: A signed-out tab goes to `/members`, and back to its page after signing in

**Files:**
- Modify: `src/northtown_app.hpp`, `src/northtown_app.cpp` (`notify` override, after-event queue,
  `end_sign_in`, `forget_session`, `handle_path`, `on_signed_in`, `on_signed_out`)
- Modify: `src/paths.hpp` (`is_return_path`)
- Modify: `src/widgets/render_context.hpp` (`sign_in_notice`)
- Modify: `src/widgets/members_section.hpp/.cpp`, `src/widgets/section_renderers.cpp:227`
  (show the notice above the sign-in form)
- Test: `tests/test_paths.cpp` (or the existing paths test file), `tests/test_members_section.cpp`,
  `e2e/specs/sign-out-elsewhere.spec.ts` (new)

**Interfaces:**
- Consumes: Task 1's `sign_in_ended`, `token_hash`.
- Produces:
  - `bool paths::is_return_path(std::string_view path)` — `ui::is_in_session_path(path)`'s rule,
    and not `/members`, not under `claim_prefix` or `verify_prefix`.
  - `northtown_app::notify(const Wt::WEvent&) override` — calls the base, then runs and clears
    `m_after_event` (`std::vector<std::function<void()>>`). The constructor runs it once at its end
    too, for anything queued during the first `handle_path`.
  - `void northtown_app::end_sign_in()` — the `on_signed_out` given to every screen and the
    callback `handle_path` passes to `refresh_actor`. Called while `m_session` still holds the
    account (refresh_actor clears it after). It decides the cause with
    `m_users->find_user_by_id(m_session.user_id).has_value()` (present = sign-in ended, absent =
    account gone); records `m_return_path = internalPath()` when the sign-in ended and
    `is_return_path` holds (for a navigation, the path being navigated to); sets `m_sign_in_notice`
    to the matching Global Constraints copy; ends the session **without removing the browser
    cookie when the sign-in ended** (see the spec's "does not remove the browser's cookie");
    queues `setInternalPath("/members", true)` on `m_after_event`. Never touches `content()`
    synchronously.
  - `forget_session(bool remove_cookie = true)` — the explicit Sign out keeps `true`.
  - `render_context::sign_in_notice` — `std::string`; members_section shows it as a
    `status_region` announcement above the sign-in form when non-empty; the app clears it once a
    sign-in succeeds or the visitor navigates elsewhere.
  - In `on_signed_in`: when `m_return_path` is set, queue `setInternalPath(m_return_path, true)`
    on `m_after_event` (members_section calls `rebuild()` after `on_signed_in` returns, so the
    navigation must not run synchronously), then clear it.
  - `handle_path`: when `refresh_actor` signs the session out, return after the badge/member-area
    refresh without dispatching — the queued redirect renders `/members`.

- [ ] **Step 1: Spike-check the deferral.** Before building on it, confirm with a throwaway e2e
  (or by hand) that a `setInternalPath(..., true)` queued in `notify` after the base call reaches
  the same response, both with Ajax and on a `javaScriptEnabled: false` form post. If it does not,
  stop and report — the rest of the task depends on it. Delete the spike.
- [ ] **Step 2: Write the failing unit tests.**
  - `TEST_CASE("is_return_path accepts the site's own paths and refuses the sign-in and claim pages")`:
    `CHECK(paths::is_return_path("/tasks/12"))`, `CHECK(paths::is_return_path("/admin/inbox"))`,
    `CHECK_FALSE(paths::is_return_path("/members"))`, `CHECK_FALSE(paths::is_return_path("/claim/abc"))`,
    `CHECK_FALSE(paths::is_return_path("/verify/abc"))`, `CHECK_FALSE(paths::is_return_path("//evil.org/x"))`,
    `CHECK_FALSE(paths::is_return_path("https://evil.org/"))`, `CHECK_FALSE(paths::is_return_path(""))`.
  - `TEST_CASE("the sign-in form shows the signed-out notice it is given")` in
    `test_members_section.cpp` — a signed-out render with `sign_in_notice` set contains the copy
    in the polite live region; without it, nothing.
- [ ] **Step 3: Run; expect failure.** `cmake --build build -j8 && ctest --test-dir build -R "paths|members_section"`
- [ ] **Step 4: Implement** the Produces list.
- [ ] **Step 5: Write `e2e/specs/sign-out-elsewhere.spec.ts`** (first half; Task 4 adds the
  password-change cases). A fresh member is created and claimed per test (`accounts.ts`'s
  `createAccount`, `claim-flow.ts`'s `claimAccount`). Tests:
  - `a claim elsewhere signs an open tab out at its next navigation and returns it after sign-in` —
    context A signed in on `/tasks`; admin mints a new link; context B redeems it; A clicks a
    board link → lands on `/members`, sees `You've been signed out. Sign in again.`; signs in with
    the new password → back on the board path.
  - `a reset elsewhere does the same`.
  - `a stale tab does not sign out a newer sign-in in the same browser` — context A, tabs 1 and 2;
    a claim elsewhere; tab 1 navigates (signed out) and signs in again; tab 2 (old token)
    navigates (signed out); tab 1 reloads → still signed in.
  - `without JavaScript, a signed-out tab lands on /members and returns after sign-in`
    (`markUnscripted`).
  - `signing out in one tab signs out the browser's other tabs at their next navigation`.
- [ ] **Step 6: Run** `cd e2e && npx playwright test sign-out-elsewhere.spec.ts` — expected: pass.
  Then the whole of `members.spec.ts`, `admin.spec.ts`, `accounts.spec.ts`: no regressions (the
  admin mid-session demotion test in `admin.spec.ts` in particular).
- [ ] **Step 7: Add `a11y-states` entries**: `/members` showing the signed-out notice, and the
  account-gone notice.
- [ ] **Step 8: Commit** — `feat: a signed-out tab goes to sign-in, and back to its page after`

### Task 3: The task board, the bell, attendance sorting and My account re-check at the press

**Files:**
- Create: `src/widgets/actor_check.hpp`
- Modify: `src/tasks/tasks_shell.cpp` and the screens it constructs: `board_view`,
  `new_task_form`, `task_editor`, `task_details_panel`, `settings_view` (and its
  `delete_type_page` / type pages), `archive_form` / `archive_task_page`, `archive_view`,
  `comment_thread`, `notifications_view`, `timeline_view` (any handler that fetches)
- Modify: `src/tasks/notification_badge.hpp/.cpp` (opening the panel), `src/northtown_app.cpp`
  where the badge is built
- Modify: the attendance view's `ui::in_place` sort handler (`grep -rn "in_place(" src/attendance`)
- Modify: `src/widgets/members_section.cpp` (each card's Save / save-as-you-change handler)
- Test: `tests/test_task_editor.cpp` (or the tasks test that already builds a `task_editor` with
  `tasks_test_fixture.hpp`), `tests/test_members_section.cpp`

**Interfaces:**
- Consumes: Task 1's `refresh_actor` behavior; Task 2's deferred `end_sign_in` (as `ctx.on_signed_out`).
- Produces:
  - `src/widgets/actor_check.hpp`:
    `namespace ui { using actor_check = std::function<std::optional<auth::capability_set>()>; actor_check make_actor_check(const render_context& ctx); }`
    — `make_actor_check` returns a function that calls
    `admin::refresh_actor(ctx.users, ctx.session, ctx.on_signed_out)` and yields
    `ctx.session.capabilities` when `present`, `std::nullopt` otherwise. Capture the references
    `ctx` holds (users, session, a copy of on_signed_out), never `ctx` itself: it is a temporary.
  - **The call-site rule**, at every handler in the files above that writes or makes the server
    fetch or calculate data (not one that only reveals what the page already holds):
    `const auto held = m_check(); if(!held) { return; }` as its first statement, then
    `permissions_for(*held, …)` in place of the captured `m_viewer_capabilities` /
    `ctx.capabilities`. **Nothing after a `nullopt` may touch `this`.** Find them with
    `grep -n "clicked()\|changed()\|enterPressed()\|activated()\|connect(" src/tasks/*.cpp`.
  - Each task screen's constructor takes a `ui::actor_check` (replacing the captured
    `auth::capability_set` where the screen only used it for permission checks; keep it where it
    is also used to decide what to draw at construction).
  - members_section's saves call `ui::make_actor_check(ctx)` likewise; its sign-in, reset and
    Sign out handlers do not (a signed-out visitor has no actor).

- [ ] **Step 1: Write the failing tests.**
  - `TEST_CASE("a task save after the sign-in ended writes nothing and touches no widget")` —
    build a `task_editor` with an `actor_check` returning `std::nullopt`; change the title; press
    Save; `CHECK` the task's stored title is unchanged and its history has no new entry, and the
    status region is empty (it returned before reporting).
  - The same shape for: posting a comment (`comment_thread`), creating a task (`new_task_form`),
    saving board settings (`settings_view`), and a My account Dates and times save
    (`members_section`).
  - `TEST_CASE("a task save uses the capabilities the re-check returns, not those it was built with")`
    — editor built for a member holding `edit_details`; `actor_check` returns a set without it;
    a title change is refused with `You are no longer permitted to edit this task's details.`
- [ ] **Step 2: Run; expect compile failure** (`ui::actor_check` undefined).
- [ ] **Step 3: Implement** `actor_check.hpp` and the call-site rule across the files listed.
  `notification_badge`: opening the panel (the press that loads the list) runs the check first.
- [ ] **Step 4: Run all unit tests.** Expected: pass.
- [ ] **Step 5: Extend `e2e/specs/sign-out-elsewhere.spec.ts`:**
  `an in-place press signs the tab out` — after a claim elsewhere, context A, still on a task
  page, presses Save (no navigation) → lands on `/members` with the notice; after sign-in, back on
  `/tasks/<id>`. The same for opening the bell, and for an admin editor's Save.
- [ ] **Step 6: Run** the new spec and `tasks.spec.ts`, `attendance.spec.ts`, `members.spec.ts` —
  expected: pass.
- [ ] **Step 7: Commit** — `feat: the task board, the bell and My account re-check the sign-in at a press`

### Task 4: `user_db::change_password` and the notice email

**Files:**
- Modify: `src/auth/user_db.hpp/.cpp`
- Create: `src/mail/password_changed_mail.hpp`, `src/mail/password_changed_mail.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt` (new source and test target, following
  `test_reset_mail`'s block at `tests/CMakeLists.txt:1759`)
- Test: `tests/test_user_db.cpp`, `tests/test_password_changed_mail.cpp` (new)

**Interfaces:**
- Produces:
  - `enum class auth::change_password_error { none, wrong_current, rejected_new, no_password, busy }`.
  - `struct auth::change_password_result { change_password_error error; password_problem problem; };`
  - `change_password_result user_db::change_password(long long user_id, const std::string& keep_token_hash, const std::string& current, const std::string& replacement)`.
    Order (spec, "The change itself"): `check_password(replacement, username)` first
    (`rejected_new` with its `problem`), then verify `current` at `authenticate()`'s cost
    (`wrong_current`; an account with no usable credential is `no_password`), then hash outside
    the write, then one `db::begin_immediate` transaction (`busy` when one is already open):
    re-read the account, store the hash, delete every `session_token_record` for `user_id` whose
    hash is not `keep_token_hash`, delete every `claim_token_record` for `user_id`,
    `record_event_locked(user_id, user_id, "password_changed")`, commit. A replacement equal to the
    current password is accepted (my call: refusing it adds a fourth message for no security gain).
  - `mail::message mail::compose_password_changed(const std::string& to, const std::string& when_text, const std::string& site_url)`
    — plain text; subject `Your Northtown Robotics password was changed`; body says when
    (`when_text`, formatted by the caller with `display::date_time` and the member's
    `display_prefs_of`), and that if it was not them they should use "Forgot your password?" on
    `<site_url>/members` or contact a coach; no password and no token in it.

- [ ] **Step 1: Write the failing tests.**
  - `change_password with a rejected new password changes nothing, even with the right current password`
    — right current, replacement `"short"` → `rejected_new`, `too_short`; old password still
    authenticates; token count unchanged; no `password_changed` event.
  - `change_password with a wrong current password changes nothing` → `wrong_current`, as above.
  - `a bad replacement is reported before the current password is checked` — WRONG current +
    `"short"` → `rejected_new` (not `wrong_current`): the reply never depends on the guess.
  - `change_password keeps exactly the given token and deletes the account's others` — three
    tokens for the user, one for another user; after success the kept one and the other user's
    remain (`session_token_count() == 2`), the new password authenticates, the old does not.
  - `change_password deletes an outstanding claim link` — `mint_claim_token(id, 0)` first;
    afterwards `claim_token_user(raw)` is `nullopt`.
  - `change_password records a password_changed event`.
  - `change_password refuses inside an open transaction` → `busy`, nothing changed.
  - `compose_password_changed says when and what to do, and carries no secret` — subject exact;
    body contains `when_text` and `/members`; body does not contain `claim/`.
- [ ] **Step 2: Run; expect compile failure.**
- [ ] **Step 3: Implement** the Produces list.
- [ ] **Step 4: Run** `ctest --test-dir build -R "user_db|password_changed_mail" --output-on-failure` — expected: pass.
- [ ] **Step 5: Mutation check:** remove the "except `keep_token_hash`" condition → the keep test
  fails; swap the order of the two checks → `a bad replacement is reported before…` fails.
  Restore, `touch src/auth/user_db.cpp`, rebuild, pass.
- [ ] **Step 6: Commit** — `feat(auth): change_password, keeping this browser and ending every other sign-in`

### Task 5: The claim page signs its own tab out

**Files:**
- Modify: `src/pages/claim_page.hpp/.cpp`, `src/northtown_app.cpp:677`
- Test: `tests/test_claim_page.cpp`, `e2e/specs/sign-out-elsewhere.spec.ts`

**Interfaces:**
- Produces: `claim_page(const std::string& raw_token, auth::user_db& users, std::function<void()> on_redeemed)`;
  `on_redeemed` runs after a successful `redeem_claim`, before `build_done()`. The app passes
  `[this] { if(m_session.logged_in) { forget_session(); } }` — the claimed account's token is
  already gone; another account's is deleted with the cookie, as an explicit Sign out. Synchronous
  is safe: `forget_session` rebuilds only the member area, and `claim_page` rebuilds itself.
- `build_done()`'s text adds `Any other browser signed in to this account has been signed out.`

- [ ] **Step 1: Failing tests** — `a successful claim calls on_redeemed once`; `a refused claim
  (bad password, spent token) never calls it`; the done text contains the new sentence.
- [ ] **Step 2: Run; fail. Step 3: Implement. Step 4: Run; pass.**
- [ ] **Step 5: e2e** — `redeeming a link in a browser signed in as someone else signs that tab out`
  (admin signed in, opens a member's claim link, claims; the header shows signed out).
- [ ] **Step 6: Commit** — `feat(claim): the redeeming tab signs out whoever was signed in`

### Task 6: Change password in My account, popup and page

**Files:**
- Create: `src/widgets/change_password_form.hpp`, `src/widgets/change_password_form.cpp`
- Modify: `src/widgets/members_section.hpp/.cpp` (`build_signin_card`, the comment "No 'Change
  password'…", the popup)
- Modify: `src/paths.hpp` (`account_prefix = "/account/"`, `change_password_path = "/account/password"`,
  into `claimed_prefixes`, now 15), `src/northtown_app.cpp` (route ahead of page lookup: signed in
  → the page; otherwise the ordinary 404), `src/seed_loader.cpp` needs nothing (it reads the list)
- Modify: `render_context` if the form needs `mail`, `site_url`, the two login limiters (already
  there) and the session's `token_hash` (in `session`)
- Modify: `CMakeLists.txt` / `tests/CMakeLists.txt` for the new source
- Test: `tests/test_change_password_form.cpp` (new, `Wt::Test::WTestEnvironment`),
  `e2e/specs/sign-out-elsewhere.spec.ts`, `e2e/specs/members.spec.ts`,
  `e2e/specs/a11y-states.spec.ts`, `e2e/specs/no-sideways-scroll.spec.ts` (add `/account/password`)

**Interfaces:**
- Consumes: Task 3's `ui::make_actor_check`, Task 4's `change_password`, `compose_password_changed`.
- Produces: `class change_password_form : public Wt::WContainerWidget` — `change_password_form(const render_context& ctx, std::function<void()> on_done)`.
  Fields (ids): `#change-password-current` (`current-password`), `#change-password-new`,
  `#change-password-again` (both `new-password`); buttons `Change password` (`button-primary`)
  and `Cancel`. The press, in order: `actor_check` (signed out → return); new fields match, else
  `The new passwords don't match.` against `#change-password-again`; `check_password` →
  `password_message` against `#change-password-new`; both login limiters (`allow` on username and
  source IP; refused → `pay_authentication_cost`, then `Too many attempts. Try again later.`);
  `change_password(user_id, session.token_hash, …)`; `wrong_current` →
  `That isn't your current password.` against `#change-password-current`; success → announce the
  Global Constraints copy, clear all three fields, queue the notice with `ctx.mail.send_now` when
  `ctx.mail.configured()` and `email_for(user_id)` is verified, call `on_done`.
- In the Signing in card: the password row reads `Password: set` and, when
  `has_usable_credential`, a `ui::scripted_slot` holding a `Change password…` button that opens
  the screen's `ui::modal_dialog` (heading `Change password`) refilled with a
  `change_password_form` (`on_done` closes it; the success announcement goes to the card's own
  status region so it survives the close), and for the no-JS visitor a `ui::page_link` to
  `/account/password` with the same words. The page renders `h1` `Change password` and the form,
  and on success shows the announcement and a link `Back to My account` (`/members`).

- [ ] **Step 1: Failing unit tests** (`test_change_password_form.cpp`) — one per refusal, each
  asserting the message, the field it is reported against, and that the password is unchanged and
  no token deleted: mismatch; `too_short`; wrong current; rate-limited (limiter pre-filled); and
  success: message, fields cleared, other tokens gone, kept token present, mail queued only when
  configured with a verified address (use the `mail::service` test seam the reset tests use).
- [ ] **Step 2: Run; fail. Step 3: Implement. Step 4: Run; pass.**
- [ ] **Step 5: e2e** in `sign-out-elsewhere.spec.ts`:
  - `changing the password keeps this browser's tabs and signs out other browsers` — contexts A
    (tabs 1, 2) and B signed in as one member; change in A1 via the popup; A2 navigates → still
    signed in; B navigates → `/members` with the notice; the old password no longer signs in, the
    new one does.
  - `without JavaScript, the change page works` — `/account/password`, same assertions for B.
  - `a signed-out visitor to /account/password gets the 404`.
  In `members.spec.ts`: the popup's Close / Escape with typed text asks "Discard what you've
  entered?" (the dialog's existing dirty rule).
- [ ] **Step 6: a11y-states entries:** the popup open; the popup with the mismatch error; the
  popup after success; the no-JS page; the page with an error. Both schemes.
- [ ] **Step 7: Run** `cd e2e && npm test` — the full suite, both projects. Expected: pass.
- [ ] **Step 8: Commit** — `feat(members): change your own password`

### Task 7: Documentation

**Files:** `docs/future-work.md`, `docs/known-issues.md`, `README.md`, `CLAUDE.md`

- [ ] **Step 1:** `docs/future-work.md` — remove "Change your own password"; add the spec's two
  entries verbatim in substance ("Confirm before re-issuing a claim link for an account that has
  already been claimed"; "A signed-out visitor following a link to a members-only page").
- [ ] **Step 2:** `docs/known-issues.md` — a section "Changing a password, and signing out
  elsewhere": per-browser not per-device; this browser's cookie is kept on a change (a copied
  cookie survives a change, not a claim or reset); an idle tab learns at its next click; signing
  out in one tab now signs out its sibling tabs; a stale tab never clears the cookie; the
  after-event deferral (`northtown_app::notify`) and the rule that nothing after a "signed out"
  re-check may touch the screen.
- [ ] **Step 3:** `CLAUDE.md` — the status paragraph for this work, `claimed_prefixes` now fifteen
  with `account`, and a hazard line: "A handler that re-checks the actor (`admin::refresh_actor`,
  `ui::actor_check`) returns at once on 'signed out'; the sign-out itself is deferred to after the
  event, so the screen is torn down only then." Add `ui::actor_check` to the shared-utilities list
  (twenty-three headers). `README.md` — the matching status line.
- [ ] **Step 4: Commit** — `docs: change password, and signing out everywhere else`
