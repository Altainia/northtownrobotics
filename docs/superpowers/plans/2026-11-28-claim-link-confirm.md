# Claim-link confirmation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Nobody mints a claim link for their own account, and a claimed account asks before a new
link is minted.

**Architecture:** A `self_claim` refusal in `user_db::mint_claim_token`; in `account_manage`, the own
row loses its button, and a claimed row's button opens a confirmation shaped exactly like
`show_delete_confirm` (body swap in the popup, `/admin/accounts/<id>/claim-link` as a page).

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2, Playwright.

**Spec:** `docs/superpowers/specs/2026-11-28-claim-link-confirm-design.md`

## Global Constraints

- Build with `cmake --build build -j8`, never a bare `-j` (memory: cap build parallelism).
- Confirmation copy, verbatim: "Anyone with this link can set a new password for <name> (<username>)
  and sign them out everywhere. Their current password keeps working until then." — `<name>` is
  `account_name(user)`, as the delete confirmation uses it.
- Own-row copy, verbatim: "To change your own password, use My account." with "My account" a
  `ui::page_link(paths::members_path)`.
- The confirm button is `button button-secondary`, never `.button-destructive`; Cancel comes first in
  the DOM and has focus in the popup.
- Every UI string uses `ui::set_plain_text` / `ui::add_paragraph`; links use `ui::page_link`.
- American spelling in UI copy.
- `actor_id == 0` (the system, used by `begin_password_reset`) is never refused as self.

## Review Focus

1. `/admin/accounts/<id>/claim-link` opened for an account that is not (or no longer) claimed: it
   mints at once and shows the link, never a 404 or an empty page. Test in Task 2.
2. `/admin/accounts/<own id>/claim-link`: no confirm button, the My account sentence. Test in Task 2.
3. A forged mint on one's own account: refused with `self_claim` in the data layer (Task 1), and
   `show_claim_confirm()` on one's own id shows the note, never a confirm button (Task 2).
4. Cancel in the popup returns focus to `new-claim-link-<id>` and the title to the person's name.
   Test in Task 2.
5. A failed confirm (actor demoted between the confirmation and the press) shows no stale link.
   Covered by adapting the existing demoted-actor test in Task 2.

---

### Task 1: `self_claim` in the data layer

**Files:**
- Modify: `src/auth/user_db.hpp:170-196` (enum), `src/auth/user_db.hpp:265-275` (doc comment)
- Modify: `src/auth/user_db.cpp:660` (`mint_claim_token`)
- Modify: every `switch` over `auth::admin_error` (`src/admin/account_manage.cpp:361,611,771`; grep
  `admin_error::invalid_role` for any others)
- Test: `tests/test_user_db.cpp`

**Interfaces:**
- Produces: `auth::admin_error::self_claim` — "a claim link is always minted for someone else".

- [ ] **Step 1: Write the failing tests** in `tests/test_user_db.cpp`:
  - `TEST_CASE("a claim link cannot be minted for one's own account")`: an admin `a`;
    `db.mint_claim_token(a, a)` → `error() == admin_error::self_claim`; `claim_token_count()`
    unchanged.
  - `TEST_CASE("the system may mint a claim link for any account")`: `mint_claim_token(a, 0)` has a value.
  - Order: an actor who is not permitted gets `not_permitted` for their own id too (`not_permitted`
    is checked first; the self check follows it, before the user lookup).
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R user_db --output-on-failure` — FAIL (no `self_claim`).
- [ ] **Step 3: Implement.** Add `self_claim` after `self_removal` with a comment; in
  `mint_claim_token`, after the permission check, `if(actor_id != 0 && actor_id == user_id) return
  std::unexpected{admin_error::self_claim};`. In the other switches add the case beside the
  "returns none of these" group.
- [ ] **Step 4: Run** the same command — PASS; then full `ctest --test-dir build` to catch
  `-Wswitch` fallout.
- [ ] **Step 5: Commit** `feat(auth): a claim link is never minted for one's own account`.

### Task 2: Manage — own row, the confirmation, and the page route

**Files:**
- Modify: `src/admin/account_manage.hpp` (declare `show_claim_confirm()` public beside
  `show_delete_confirm()`; private `void perform_mint();`)
- Modify: `src/admin/account_manage.cpp:556-616` (`build_links`, `mint_link`), add `show_claim_confirm`
- Modify: `src/admin/accounts_view.cpp:622-631` (route `/claim-link`)
- Test: `tests/test_account_manage.cpp`, `tests/test_accounts_view.cpp`

**Interfaces:**
- Consumes: `admin_error::self_claim` (Task 1); `user_db::has_usable_credential(long long)`.
- Produces: element ids `new-claim-link-<id>` (button or anchor), `account-claim-own-note`,
  `account-claim-confirm-text`, `account-claim-cancel`, `account-claim-confirm`; heading/retitle
  "Make a new claim link?"; route `/admin/accounts/<id>/claim-link`.

Behaviour of `build_links` (replacing the comment at 556-561 with one that states the new rule):
- own account → `account-claim-own-note` paragraph, no `new-claim-link-<id>`;
- unclaimed → button "New claim link (with QR code)" → `mint_link()` (mints at once, as now);
- claimed, popup → button "New claim link…" → `show_claim_confirm()`;
- claimed, page → anchor "New claim link…" to `/admin/accounts/<id>/claim-link`, classes
  `button button-secondary new-claim-link`.

`show_claim_confirm()` mirrors `show_delete_confirm()`: vanished → `account_vanished()`; own account →
rebuild as `refresh()` (the note shows); unclaimed → `mint_link()` directly; else clear, retitle,
the text, Cancel (popup: button → `m_status.clear(); refresh("new-claim-link-<id>")`; page: anchor
to `/admin/accounts/<id>`), then "Make a new link" → `perform_mint()`, focus Cancel in the popup.
`perform_mint()` is `mint_link()`'s body (actor check, mint, link/QR, errors); `mint_link()` calls
it. Add `case auth::admin_error::self_claim: m_status.report("You cannot make a claim link for your
own account. Use My account to change your password.");`. After a successful mint in page mode from
the confirmation, the heading returns to the person's name (refresh rebuilds the sections with the
link shown, as today).

- [ ] **Step 1: Write the failing tests** in `tests/test_account_manage.cpp`, replacing
  `"every account offers a new claim link, the viewer's own included"`. A helper
  `claim(db, id)`: `db.redeem_claim(*db.mint_claim_token(id, 0), "a-perfectly-fine-passphrase")`,
  REQUIREing `claim_error::none` (as line 267 does).
  - `"no claim link for the viewer's own account, pointing to My account"`: `f.open(f.coach_id)` →
    no `new-claim-link-<coach>`; `text_of(..., "account-claim-own-note") == "To change your own
    password, use My account."`; its anchor's url ends with `/members`.
  - `"an unclaimed account mints at once"`: existing mint test still passes unchanged (Ada is unclaimed).
  - `"a claimed account asks first, naming whom, and only the confirmation mints"`: claim Ada;
    count tokens; click `new-claim-link-<ada>` → count unchanged, `f.title == "Make a new claim
    link?"`, confirm text == `"Anyone with this link can set a new password for Ada Quill (ada) and
    sign them out everywhere. Their current password keeps working until then."`; cancel id before
    confirm id in `render()`; confirm has class `button-secondary` and not `button-destructive`;
    click cancel → title "Ada Quill", button back, no `claim-link`; click again and confirm →
    `claim-link` shown, token count +1, success text as today.
  - `"a confirmation pressed after the actor is demoted mints nothing"`: as the existing demoted
    test, on a claimed target, demote between the confirmation and `account-claim-confirm`.
  - `"the confirmation is never offered on one's own account"`: `f.open(f.coach_id,
    admin::account_mode::page)`; `f.widget->show_claim_confirm()` → no `account-claim-confirm`,
    `account-claim-own-note` present, no `claim-link`, token count unchanged.
  - `"the page form links a claimed account's new claim link to a page"`: claimed Ada, page mode →
    `find_by_id<Wt::WAnchor>(..., "new-claim-link-<ada>")` url ends with
    `admin/accounts/<ada>/claim-link`.
  In `tests/test_accounts_view.cpp` beside the `/delete` route test: claim Ava; `f.screen(".../<ava>/claim-link")`
  → heading "Make a new claim link?"; click `account-claim-confirm` → `claim-link` present.
  Add `"/admin/accounts/1/claim"` to the junk-path list (still 404). An unclaimed account's
  `/claim-link` page mints at once and shows the link (Review Focus 1).
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R 'account' --output-on-failure` — FAIL.
- [ ] **Step 3: Implement** as described above; route `tail == "/claim-link"` alongside `/delete`
  in `accounts_view.cpp` (the accept check becomes `tail != "/delete" && tail != "/claim-link"`).
- [ ] **Step 4: Run** the same — PASS. Then delete the `has_usable_credential` check from
  `build_links` and confirm the "asks first" test fails; restore, `touch` the file, rebuild, PASS.
- [ ] **Step 5: Commit** `feat(admin): ask before a new claim link for a claimed account`.

### Task 3: e2e, the a11y state, and docs

**Files:**
- Modify: `e2e/specs/accounts.spec.ts` (lines ~324-330, ~551, ~715-724, ~752-760)
- Modify: `e2e/specs/sign-out-elsewhere.spec.ts:91-95`
- Modify: `e2e/specs/a11y-states.spec.ts` (new state after the delete-confirm one, ~line 461)
- Modify: `docs/future-work.md` (remove the entry), `CLAUDE.md` (Accounts / Manage description),
  `docs/known-issues.md` ("Changing a password, and signing out elsewhere" section: one paragraph
  on the confirmation and the self rule)

**Interfaces:**
- Consumes: ids and route from Task 2.

- [ ] **Step 1: Update the tests.**
  - accounts.spec.ts `mint` helper (~324) and the axe test (~752): mint on a freshly created
    `${PREFIX}…` student (unclaimed, mints at once) instead of the admin's own account; delete it in
    `finally`.
  - New test `'a claimed account asks before a new claim link, and Cancel keeps the old password'`:
    create and `claimAccount` a member; open Manage popup; press `.new-claim-link` →
    `#account-claim-confirm-text` contains the member's username, `#account-claim-cancel` focused;
    Cancel → `.new-claim-link` focused, no `#claim-link`; press again, `#account-claim-confirm` →
    `#claim-link` matches `CLAIM_LINK`. Also open Manage on the admin's own row: `.new-claim-link`
    count 0, `#account-claim-own-note` visible. Repeat the confirm path after a `page.goto` (dialog.js
    / JSlot hazard).
  - The no-JS test (~715): after the unclaimed mint, claim the member in a second context, reload
    the Manage page, press `#new-claim-link-${id}` → URL ends `/admin/accounts/${id}/claim-link`,
    heading "Make a new claim link?", Cancel href back to `/admin/accounts/${id}`; confirm → link shown.
  - sign-out-elsewhere.spec.ts:92: the account is claimed, so after the click expect
    `/claim-link`, then `clickSettled(admin.page, '#account-claim-confirm')`.
  - a11y-states: `'/admin/accounts, the Manage popup asking to confirm a new claim link'`, session
    `coach`, target a claimed account (the coach session's `A11Y_STUDENT` if claimed; otherwise
    create and claim one in `reach`), present `[`${ACCOUNT_DIALOG} #account-claim-confirm-text`,
    '#account-claim-cancel', '#account-claim-confirm']`.
- [ ] **Step 2: Run** `cd e2e && npx playwright test accounts sign-out-elsewhere a11y-states` — PASS
  (the server binary rebuilt from Task 2).
- [ ] **Step 3: Docs.** Remove the future-work entry; in CLAUDE.md's layout-overhaul paragraph,
  "a new claim link with its QR" becomes "a new claim link with its QR (asking first for an account
  already set up, and never on one's own)"; add the known-issues paragraph.
- [ ] **Step 4: Run** the full gates: `ctest --test-dir build` and `cd e2e && npm test` — all PASS.
- [ ] **Step 5: Commit** `test(e2e): the claim-link confirmation, with and without JavaScript` and
  `docs: the claim-link confirmation shipped`.
