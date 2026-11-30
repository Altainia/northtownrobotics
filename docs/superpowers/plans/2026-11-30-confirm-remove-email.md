# Ask Before Removing Your Email — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** My account's "Remove my email" asks in place before removing the address, and cannot be confirmed by repeated clicks or key presses.

**Architecture:** `members_section` gains one piece of state, the moment the question was asked (`std::optional` steady-clock time). `build_email_panel` renders either the "Remove my email" button or, while that state is set, the question with Keep it and Remove email; the handlers set or clear it and call `rebuild()`. A press of Remove email less than 1000 ms after the question was asked is ignored. The clock is injectable for unit tests.

**Tech Stack:** C++20 / Wt 4.15, doctest unit tests with `Wt::Test::WTestEnvironment`, Playwright.

**Spec:** `docs/superpowers/specs/2026-11-30-confirm-remove-email-design.md`

## Global Constraints

- Button label "Remove my email", id `email-remove`, `ui::button_kind::destructive`; Keep it is `secondary` and comes first; Remove email is `destructive`.
- New ids: the question's group `email-remove-ask` (`role="group"`, `aria-labelledby="email-remove-question"`), its paragraph `email-remove-question`, Keep it `email-remove-keep`, Remove email `email-remove-confirm`.
- Copy, confirmed address: `Remove <address> from your account? Password reset links and task summary emails stop. To use it again you would add it and confirm it by mail again.`
- Copy, unconfirmed address: `Remove <address> from your account? The confirmation link we sent will stop working.`
- After removal: announce `Email removed.` through `m_signin_status`; focus `email-address`. After Keep it: focus `email-remove`. When the question opens: focus `email-remove-keep`. All focus moves through `ui::focus_in_place({...})`, never `setFocus`.
- Guard: Remove email pressed < 1000 ms after the question was built is ignored — no removal, no rebuild, no announcement.
- Every press (Remove my email, Keep it, Remove email) starts `if(!m_check()) { return; }` with nothing after the return.
- The question text goes through `ui::set_plain_text` / `ui::add_paragraph`; buttons through `ui::add_button`.
- `cmake --build build -j8`, never bare `-j`.

## Review Focus

1. **Signed out in another tab while the question is open** — pressing Remove email must not remove the address (the re-check returns first). Pinned in Task 1 (`removal re-checks the sign-in`).
2. **An address with markup characters** (`a&b<c@example.org` if `set_email` accepts it, else `a&b@example.org`) — the question shows it literally, not as HTML. Pinned in Task 1 (`the question shows the address as text`).
3. **A long address at 390px** wraps the question to several lines, which moves the buttons — Remove email must still not sit under the old button. Pinned in Task 2's geometry test, run with a 60-character address.
4. **Wall-clock changes** (NTP step) must not shorten or stretch the guard: the clock is `std::chrono::steady_clock`. Pinned by Task 1's injected-clock tests and the type of the seam.
5. **Another tab removed the address while this one shows the question** — Remove email then calls `remove_email` on an account with no address, which succeeds; the card rebuilds with none and still announces. No crash, no stale address. Pinned in Task 1 (`removing an already removed address`).

---

### Task 1: The question, its buttons and the guard

**Files:**
- Modify: `src/widgets/members_section.hpp` (state, clock seam)
- Modify: `src/widgets/members_section.cpp:1290-1304` (the `if(!state.address.empty())` block of `build_email_panel`)
- Test: `tests/test_members_section.cpp` (rewrite the `email-remove` case at ~2070; add the cases below)

**Interfaces:**
- Produces: `using members_clock = std::chrono::steady_clock;` in `members_section.hpp`; members `std::optional<members_clock::time_point> m_remove_asked_at;` and `std::function<members_clock::time_point()> m_now{[] { return members_clock::now(); }};`; public `void set_clock_for_test(std::function<members_clock::time_point()> now);`; the ids in Global Constraints.

- [ ] **Step 1: Write the failing tests** in `tests/test_members_section.cpp`, each building the section the way the existing email-remove case does (an account with an address, a real session token, mail configured), reaching the `members_section` through `dynamic_cast` on the factory's result to call `set_clock_for_test` with a lambda over a local `members_clock::time_point t`:
  - `the first press asks and removes nothing`: click `email-remove` → address unchanged; `email-remove-question` text contains the address; `email-remove-keep` and `email-remove-confirm` exist; `email-remove` does not.
  - `Keep it puts the button back`: click `email-remove`, then `email-remove-keep` → address unchanged; `email-remove` exists; `email-remove-ask` does not.
  - `Remove email after a second removes the address`: click `email-remove`; `t += 1000ms`; click `email-remove-confirm` → `email_for(id).address` empty; `email-remove-ask` gone.
  - `Remove email inside the guard is ignored`: click `email-remove`; `t += 999ms`; click `email-remove-confirm` → address unchanged and `email-remove-confirm` still present; then `t += 1ms`; click again → removed.
  - `a confirmed address is warned about resets and summaries`: verify the address (`mint_verification_token` + `redeem` as `tests/test_user_email.cpp` does), click `email-remove` → question contains "Password reset links and task summary emails stop."
  - `an unconfirmed address is warned about its link`: question contains "The confirmation link we sent will stop working." and not "Password reset".
  - `the question shows the address as text`: address with `&` (and `<` if `set_email` accepts it) → the `WText` has `TextFormat::Plain` and its text equals the copy with the raw address.
  - `removal re-checks the sign-in`: click `email-remove`; `t += 1000ms`; revoke the session token (as the existing actor-check tests do); click `email-remove-confirm` → address unchanged.
  - `removing an already removed address`: click `email-remove`; `db.remove_email(id, id)` behind its back; `t += 1000ms`; click `email-remove-confirm` → no throw, address empty, `email-remove` absent.

- [ ] **Step 2: Run them to verify they fail**

  Run: `cmake --build build -j8 && ctest --test-dir build -R "asks|Keep it|Remove email|confirmed address|unconfirmed address|address as text|re-checks the sign-in|already removed" --output-on-failure`
  Expected: build error on `set_clock_for_test` / `members_clock` (then, once declared, FAIL on the missing ids).

- [ ] **Step 3: Implement** in `members_section.{hpp,cpp}`: the state and seam above; in `build_email_panel`, when the address is non-empty, either the `email-remove` button (label "Remove my email"; press: re-check, set `m_remove_asked_at = m_now()`, `rebuild()`, `ui::focus_in_place({"email-remove-keep"})`) or, while `m_remove_asked_at` is set, the `email-remove-ask` group in the same place (paragraph, then Keep it, then Remove email). Keep it: re-check, reset, `rebuild()`, `ui::focus_in_place({"email-remove"})`. Remove email: re-check; if `m_now() - *m_remove_asked_at < 1000ms` return; `remove_email`, reset, `rebuild()`, `m_signin_status.announce("Email removed.")`, `ui::focus_in_place({"email-address"})`. Reset `m_remove_asked_at` whenever the panel is built with no address, so a later address does not open asking.

- [ ] **Step 4: Run them to verify they pass**, then the whole member-section file

  Run: `ctest --test-dir build -R "members|email" --output-on-failure`
  Expected: all PASS.

- [ ] **Step 5: Commit** `feat(account): ask in place before removing your email`.

### Task 2: In the browser, and the docs

**Files:**
- Create: `e2e/fresh-member.ts` — `adminPage`, `newContext`, `freshMember(browser, name, role?)` and the cleanup of created accounts, moved out of `e2e/specs/sign-out-elsewhere.spec.ts` unchanged and imported back there.
- Create: `e2e/specs/remove-email.spec.ts`
- Modify: `e2e/specs/a11y-states.spec.ts` (one state), `docs/future-work.md`

**Interfaces:**
- Consumes: Task 1's ids.
- Produces: `export async function freshMember(browser: Browser, name: string, role?: string): Promise<{ username: string; password: string }>` and `export async function deleteFreshMembers(browser: Browser): Promise<void>` in `e2e/fresh-member.ts`.

- [ ] **Step 1: Move the helpers**; run `npx playwright test specs/sign-out-elsewhere.spec.ts --project=main` → PASS (nothing changed in behavior).

- [ ] **Step 2: Write `remove-email.spec.ts`.** Each test: a fresh member, signed in, an address saved with `#email-address` + `#email-save` (unconfirmed is enough). `afterAll` deletes the members.
  - `asking puts focus on Keep it`: click `#email-remove` → `#email-remove-question` contains the address; `#email-remove-keep` is focused (`toBeFocused`).
  - `Enter held on Remove my email never removes`: focus `#email-remove`; press Enter six times with 150 ms between → address still in `#email-address` after `reloadSettled`.
  - `a double or triple click never removes`: `page.click('#email-remove', { clickCount: 3 })` → reload → address still there.
  - `Remove email is never under Remove my email` at 390×844 and 1280×800, with a 60-character address: record `#email-remove`'s box; click it; `document.elementFromPoint(centre)` is not `#email-remove-confirm` and `#email-remove-confirm`'s box does not intersect the recorded one.
  - `Keep it, then Remove email after a pause, removes it`: click `#email-remove`, `#email-remove-keep` → `#email-remove` focused; click `#email-remove`; wait 1100 ms; click `#email-remove-confirm` → `[role="status"]` contains "Email removed."; `#email-address` empty and focused; after reload, still empty.
  - `without JavaScript`: `newContext(browser, false)` (marked unscripted); the same Keep-then-remove flow by form posts, waiting 1100 ms before the confirm → address gone after reload.

- [ ] **Step 3: Run it** — `npx playwright test specs/remove-email.spec.ts --project=main`. Expected: PASS. Then break it on purpose to see each guard bite: (a) focus `email-remove-confirm` instead of Keep it → the focus and Enter tests FAIL; (b) set the guard to 0 ms and put the group's buttons before the paragraph → the triple-click or geometry test FAILs. Restore (and `touch` the file) and rerun → PASS.

- [ ] **Step 4: Add the a11y state** `/members signed in, asking before removing the email address` (session `coach`; `reach`: save `a11y-coach@example.invalid` through `#email-address` + `#email-save`, then click `#email-remove`; `undo`: Keep it, then Remove my email, wait 1100 ms, Remove email, so the coach is left with no address as every other state expects); `present`: `#email-remove-ask[role="group"][aria-labelledby="email-remove-question"]`, `#email-remove-keep`, `#email-remove-confirm`. Run `npx playwright test specs/a11y-states.spec.ts --project=main --grep "a11y state fixtures|removing the email"` → PASS in both schemes.

- [ ] **Step 5: Docs.** In `docs/future-work.md`, cut the entry down to "Remove password" alone (it still needs its confirmation when a second sign-in method lets it render); the email half shipped.

- [ ] **Step 6: Full run.** `ctest --test-dir build -j8` → all pass; `cd e2e && npm test` → all pass. Commit `test(account): the removal question in the browser, with and without JavaScript`.
