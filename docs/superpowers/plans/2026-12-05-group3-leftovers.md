# Group 3 leftovers — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Close the three items deferred after the group 3 minors (merged at fa49419).

**Architecture:** One small task covering a focus fix, wiring tests and a header move.

**Tech Stack:** C++23, Wt 4.15, Catch2 under ctest, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-05-navigation-notifications-design.md`

## Global Constraints

- **Build:** run `cmake --build build -j8`.
- **Unit tests:** run test binaries directly.
- **e2e:** run e2e specs one at a time. Never `pgrep -f` or `pkill -f` a pattern your own command line contains.
- **Focus:** move it with `ui::focus_in_place`, never `setFocus`. Never use a `Wt::JSlot`.
- **Test first:** watch every behaviour test fail before you implement.
- **Docs:** update CLAUDE.md in the same commit as any shared-utility move.

## Review Focus

- A member-area rebuild that removes a focused control must leave focus on a visible control, never on `<body>`.

---

### Task 1: The leftovers

**Files:**
- `src/northtown_app.cpp`: `populate_member_area`, and the rebuild at about line 472.
- `src/widgets/page_link.hpp`: `focus_heading_in_place` moves out of it.
- A new `src/widgets/focus_heading.hpp`, or whichever header holds `focus_in_place` if a better home exists.
- Tests, and CLAUDE.md.

**What:**

1. **Focus after a demotion or rebuild.** When `populate_member_area()` rebuilds the header controls (sign-in, demotion, a change of capabilities) while focus is inside a control it destroys (the mail icon, the bell or the member links), focus moves to the same control in the new header when one exists. Otherwise it goes to the main content's heading, through `focus_heading_in_place`. If focus was elsewhere, nothing moves.
   - Put the "was focus inside what is being removed" check in a helper that can be unit-tested without the whole app, the way `member_area_freshness` is.
   - Add an e2e test if the shared server can reach it. A coach's role can be changed in another tab while their mail icon has focus, as `admin.spec.ts`'s mid-session demotion test does.
2. **Wiring tests.** Add tests that prove the app uses the pieces already unit-tested:
   - The inbox list uses the one-query read marks (`read_among`, or whatever it is named). A unit test over `inbox_view` must fail if the per-row `is_read_by` path comes back, for example by counting `contact_db` calls through a test hook, or by checking an observable the per-row path cannot produce.
   - When the mail icon hides with focus inside it, focus goes to the bell when the bell is shown, and to the heading otherwise. If `northtown_app` cannot be unit-tested, test the decision as a pure function that `northtown_app` calls, and make `northtown_app` call it.
3. **Helper home.** Move `focus_heading_in_place` out of `page_link.hpp` into a header about focus, together with `focus_in_place` if that is cleaner. Keep every include compiling, and update CLAUDE.md's references.

**Verification:**
- Watch every new test fail first.
- Run the full ctest.
- Run e2e on `admin.spec.ts`, `sign-out-elsewhere.spec.ts` and `members.spec.ts`, one at a time, in the background.

**Commits:** one or more, each ending with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
