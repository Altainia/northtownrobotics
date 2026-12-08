# Signing in with Google Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Members can link a Google account and sign in with it, set up a claimed account with Google,
and remove their password once Google is linked, every change proved with a method that still works.

**Architecture:** `auth::user_db` gains a Google link per account (Google's `sub`, unique) and the
credential operations, each in one immediate transaction with its event, session ending and notice mail.
`Wt::Auth::GoogleService` runs the exchange (popup with JavaScript, redirect without); a subclass of its
process forces a fresh Google sign-in for proofs. The sign-in page, the claim page, My account and Manage
use it through a `google_sign_in` service held for the server's lifetime.

**Tech Stack:** C++23, Wt 4.15 (`Wt::Auth::GoogleService`, `OAuthProcess`), Wt::Dbo/SQLite, Catch2,
Playwright (with a fake Google on localhost).

**Spec:** `docs/superpowers/specs/2026-12-08-google-sign-in-design.md`

## Global Constraints

- Build `cmake --build build -j8` (never bare `-j`; JS/SCSS also `--target copy_resources`), one build at a
  time; full `ctest --test-dir build -j8` before each commit. e2e one spec at a time on port 9120 in the
  background, `ss -ltnp` first; **never `pkill -f` or `pgrep -f`, and never a wait loop that greps for its
  own text** (kill by pid; wait with the harness's own notification). 10 sign-ins per username an hour on
  the e2e server.
- TDD: every behavior test fails first; `touch` a restored source before rebuilding.
- CLAUDE.md binds: `ui::add_button`, `ui::form_checkbox`, `ui::confirm_popup` / `add_inline_confirmation`,
  `status_region`, `dirty_form.hpp`, `ui::actor_check` / `admin::refresh_actor`, `ui::page_link`,
  `db::begin_immediate`, `display::` dates, no `JSlot`, no `<dialog>`/`<details>` built in an Ajax update,
  `paths::claimed_prefixes`, American spelling.
- **Exact copy:** "Sign in with Google", "Set up with a password", "or set up with Google", "Link Google
  account", "Unlink Google…", "Remove password…", "Set a password…", "Linked to <email>",
  "That Google account isn't linked to an account here. Sign in with your password and link it in My
  account, or ask a coach for a claim link.", Manage's "Password", "Google", "Password, Google",
  "Google (off)", "Not set up".
- **The proof rule:** change password ← current password; set a password ← fresh Google; remove password
  ← fresh Google; link Google ← current password; unlink Google ← current password. A fresh Google answer
  is `prompt=login&max_age=0` on the authorization request and an ID-token `auth_time` no older than 300 s,
  for the linked `sub`.
- **Never no way in:** each remove or unlink re-checks inside its write transaction.
- **Tier 2:** a Google email or `sub` never in `content/*.json`, History, exports, logs or URLs.
- **Google off:** with `GoogleService::configured()` false (or a redirect path empty or `/`), no Google
  control renders anywhere and no route answers but the 404.
- **Claim order:** password first, then "or set up with Google"; the order is one constant
  (`auth::claim_google_first`, `false`).

## Review Focus

- **The proof on a lab computer:** a still-signed-in Google session must not pass a proof without Google
  asking for the password (`prompt=login`); a proof whose `auth_time` is old, or whose `sub` is not the
  linked one, changes nothing. Pinned in Task 2 (process) and Task 4 (e2e with the fake Google returning
  a stale `auth_time` and a different `sub`).
- **The popup under the site's CSP:** Wt's OAuth popup and its redirect page post back through inline
  script; under Caddy's CSP that may fail silently. Pinned in Task 2's `verify-deployment.sh` check and
  Task 3's e2e with scripts.
- **Two tabs and a removal:** removing the password in one tab ends the other browsers' sign-ins and
  retires their tabs at the next press, as Change password does. Pinned in Task 4.
- **A claim without JavaScript:** the claim token and typed name survive the redirect to Google and back.
  Pinned in Task 3 (`javaScriptEnabled: false`).
- **Google turned off with Google-only accounts:** startup warns with the count, Manage shows "Google
  (off)", nothing Google renders. Pinned in Task 5.

---

### Task 1: The account's Google link and the credential rules

**Files:**
- Modify: `src/auth/user_db.hpp/.cpp` (link fields, new operations), `src/auth/auth_migrations.cpp`
  (version 8), `src/mail/` (one notice composer for the four changes)
- Test: `tests/test_user_db_google.cpp` (new), `tests/test_auth_migrations.cpp`

**Interfaces — Produces:**
- `auth_user.google_sub` (text, null when unlinked, unique index `idx_auth_user_google_sub` over non-null)
  and `auth_user.google_email`; auth migration **version 8**, each column guarded on `pragma_table_info`,
  the index on `sqlite_master`.
- `struct google_identity { std::string sub; std::string email; };`
- `struct google_proof { std::string sub; std::chrono::sys_seconds auth_time; };` — what a fresh Google
  answer carries.
- `enum class credential_error { none, not_found, wrong_password, google_mismatch, stale_google,
  google_taken, last_credential, weak_password, busy };` and `struct credential_result { credential_error
  error; std::string sentence; };`
- `std::optional<user_entry> find_by_google(const std::string& sub)`
- `bool sign_in_google(const google_identity&, session_data& out)` — false for an unlinked `sub`;
  refreshes `google_email`; records `signed_in_google`.
- `credential_result link_google(long long user_id, const std::string& current_password,
  const google_identity&)`
- `credential_result unlink_google(long long user_id, const std::string& keep_token_hash,
  const std::string& keep_browser_id, const std::string& current_password)`
- `credential_result set_password_with_google(long long user_id, const google_proof&,
  const std::string& replacement)`
- `credential_result remove_password(long long user_id, const std::string& keep_token_hash,
  const std::string& keep_browser_id, const google_proof&)`
- `claim_result redeem_claim_with_google(const std::string& raw_token, const google_identity&,
  std::optional<std::string> display_name)`
- `can_remove_credential` → "password and Google both present"; `has_usable_credential_locked` counts a
  link. A password `redeem_claim` clears any link; `redeem_claim_with_google` clears any password.
- Events: `google_linked`, `google_unlinked`, `password_set`, `password_removed`, `signed_in_google`.
- `mail::compose_sign_in_changed(to, what, when_text)` with `what` one of the four changes; queued in the
  change's transaction to a verified address, as `change_password` does.

- [ ] **Step 1: Write the failing tests** in `test_user_db_google.cpp`: a linked `sub` signs in and an
  unlinked one does not; `link_google` refuses a wrong password and a `sub` linked elsewhere
  (`google_taken`, sentence names no account); `unlink_google` refuses the last credential and a wrong
  password, ends every other token but the kept browser's; `remove_password` refuses a `google_mismatch`
  `sub`, an `auth_time` older than 300 s (`stale_google`) and the last credential, and ends other tokens;
  `set_password_with_google` refuses the same two and a weak password; `can_remove_credential` true only
  with both; each change records its event and queues one notice with a verified address and none
  without; `redeem_claim_with_google` sets no password, clears an old one, refuses a taken `sub` leaving the
  token unspent; a password claim clears a link. In `test_auth_migrations.cpp`: version 8 on a version 7
  database adds the columns and the index once (run twice).
- [ ] **Step 2: Run** `ctest --test-dir build -R "user_db_google|auth_migrations"`. Expected: FAIL (does
  not compile).
- [ ] **Step 3: Implement** the operations in `user_db.cpp`, each in `db::begin_immediate`, the "never no
  way in" check inside the transaction, sessions ended by the same rule as `change_password`.
- [ ] **Step 4: Run** the same tests, then full ctest. Expected: PASS.
- [ ] **Step 5: Commit** `feat(auth): a Google link per account, and the credential rules`.

### Task 2: The Google service, the fresh-sign-in proof, and its route

**Files:**
- Create: `src/auth/google_sign_in.hpp/.cpp`, `e2e/fake-google.ts`
- Modify: `src/main.cpp`, `src/widgets/render_context.hpp`, `src/paths.hpp` (`oauth_prefix`,
  `claimed_prefixes` 18 → 19), `Caddyfile`, `scripts/verify-deployment.sh`, `e2e/playwright.config.ts`,
  `README.md`
- Test: `tests/test_google_sign_in.cpp`, `tests/test_paths.cpp`

**Interfaces — Produces:**
- `class auth::google_sign_in` (server lifetime): `static std::unique_ptr<google_sign_in> from_config()`
  (null when not configured or the redirect path is empty or `/`, saying why once on stderr);
  `const Wt::Auth::OAuthService& service() const`; `std::unique_ptr<Wt::Auth::OAuthProcess>
  start(bool fresh) const` (fresh adds `prompt=login&max_age=0` by overriding
  `OAuthProcess::authorizationEndpoint()`); `static std::optional<std::chrono::sys_seconds>
  auth_time_of(const Wt::Auth::OAuthAccessToken&)` (the ID token's payload claim, decoded, not
  re-verified: it came straight from the token endpoint over TLS).
- `render_context::google` — `const auth::google_sign_in*`, null when off.
- **Test-only endpoints:** with `NORTHTOWN_E2E_GOOGLE_BASE` set, the service's auth, token and userinfo
  endpoints point there and stderr says "Google endpoints overridden (test-only; must not be set in
  production)", as `NORTHTOWN_SIGNIN_MAX_PER_HOUR` does.
- The redirect path `/oauth2callback`: in `claimed_prefixes`, a `handle /oauth2callback*` block in the
  `Caddyfile` passing it to the app, a `verify-deployment.sh` check that it reaches the app.
- `e2e/fake-google.ts`: a small OIDC server the e2e `webServer` starts, with per-test identities
  (`sub`, `email`, `auth_time`) set over a test-only endpoint, and a record of whether `prompt=login` was
  asked.

- [ ] **Step 1: Write the failing tests:** `from_config` null without settings and with a redirect path of
  `/`; `start(true)`'s authorization URL contains `prompt=login` and `max_age=0` and `start(false)`'s does
  not; `auth_time_of` reads a crafted ID token and answers nullopt for a malformed one;
  `paths::reserved_slugs()` holds `oauth2callback`.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement**, following `altinf/src/main.cpp`'s startup guard; README documents the three
  `wt_config.xml` settings, the Google Cloud console steps, publishing the consent screen, and the school
  Workspace admin's "trusted app" step.
- [ ] **Step 4: Run** the tests and full ctest; run `scripts/verify-deployment.sh` if Docker is available
  and record the result. Expected: PASS.
- [ ] **Step 5: Commit** `feat(auth): the Google service, a fresh-sign-in proof, and /oauth2callback`.

### Task 3: Signing in and claiming with Google

**Files:**
- Modify: `src/widgets/members_section.cpp/.hpp` (sign-in form), `src/pages/claim_page.cpp/.hpp`
- Test: `tests/test_members_section.cpp`, `tests/test_claim_page.cpp`, `e2e/specs/google-sign-in.spec.ts`
  (new), `e2e/specs/a11y-states.spec.ts`

**Interfaces — Consumes:** Task 1's `sign_in_google`, `redeem_claim_with_google`; Task 2's
`render_context::google`, `google_sign_in::start(false)`.

- [ ] **Step 1: Write the failing tests:** `/members` signed out shows `#signin-google` "Sign in with
  Google" above the form only when `google` is set; an unlinked identity shows the exact refusal sentence
  in the form's error summary; a linked one signs in as a password sign-in does (session, return path,
  member area). The claim page shows the password form first and `#claim-google` "or set up with Google"
  after it (`auth::claim_google_first == false`); setting up with Google spends the token, applies the
  typed name, signs in; a taken Google account refuses with nothing spent and the typed name kept. e2e
  (fake Google): sign in, claim with Google, both with and without JavaScript; the refusal state and the
  claim page join `a11y-states.spec.ts`.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement.** The claim token and typed name survive the no-JavaScript redirect through the
  Wt session that started the process (the process's `authenticated()` fires in it).
- [ ] **Step 4: Run** unit tests, full ctest, `google-sign-in.spec.ts`, `claim-flow` users
  (`accounts.spec.ts`), and the new a11y states. Expected: PASS.
- [ ] **Step 5: Commit** `feat(auth): sign in and claim an account with Google`.

### Task 4: My account — link, unlink, set and remove

**Files:**
- Create: `src/widgets/sign_in_methods.hpp/.cpp` (the Signing in card's Google and password rows, their
  proofs and confirmations)
- Modify: `src/widgets/members_section.cpp`, `src/northtown_app.cpp` (`try_account_path`:
  `/account/google/link`, `/account/google/unlink`, `/account/password/set`, `/account/password/remove`
  without JavaScript)
- Test: `tests/test_sign_in_methods.cpp`, `e2e/specs/google-sign-in.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces — Consumes:** Task 1's operations and `can_remove_credential`; Task 2's `start(true)` and
`auth_time_of`.

- [ ] **Step 1: Write the failing tests:** the card shows "Linked to <email>" and "Unlink Google…" only
  with a password, "Link Google account" without a link, "Remove password…" only with a link (and never
  while Google is off), "Set a password…" without a password; Link asks the current password then runs the
  process; Unlink asks the password, then the in-place confirmation ("Keep it" first and focused, a press
  within a second ignored, naming that Google sign-in stops); Remove password runs a fresh Google proof,
  then the confirmation; Set a password runs a fresh Google proof, then the new password twice; a proof
  with a different `sub` or an old `auth_time` changes nothing and says so; Remove and Unlink end other
  browsers and retire their tabs at the next press. e2e with and without JavaScript through the fake
  Google, including a stale `auth_time` and a different `sub`; each state joins `a11y-states.spec.ts`.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement** in `sign_in_methods`, every press running `ui::actor_check` first.
- [ ] **Step 4: Run** unit tests, full ctest, `google-sign-in.spec.ts`, `members.spec.ts`, the new a11y
  states. Expected: PASS.
- [ ] **Step 5: Commit** `feat(account): link and unlink Google, set and remove a password`.

### Task 5: Manage, Google off, and the docs

**Files:**
- Modify: `src/admin/account_manage.cpp`, `src/main.cpp` (startup count), `CLAUDE.md`, `docs/future-work.md`
  (remove "Ask before removing a password"), `docs/known-issues.md`
- Test: `tests/test_account_manage.cpp`, `e2e/specs/accounts.spec.ts`

- [ ] **Step 1: Write the failing tests:** Manage's grid shows "Signs in with" as "Password", "Google",
  "Password, Google", "Not set up", and "Google (off)" for a link while Google is off; startup with Google
  off and N Google-only accounts prints one warning naming N; with Google off no Google control renders on
  `/members`, the claim page or My account and `/oauth2callback` is the 404.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement**; CLAUDE.md gets the completed paragraph naming the spec, the
  `oauth2callback` prefix in the hazards list, and the test-only variable.
- [ ] **Step 4: Run** unit tests, full ctest, `accounts.spec.ts`. Expected: PASS.
- [ ] **Step 5: Commit** `feat(admin): how an account signs in, and Google turned off`.
