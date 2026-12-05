# Deferred minors, round 2 — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Close the minors left after `docs/superpowers/plans/2026-12-04-deferred-minors.md` (merged at 8052272).

**Architecture:** Tightens tests and does cosmetic cleanups, then checks the two Chromium-only browser behaviors in WebKit and Firefox.

**Tech Stack:** C++23 and Wt 4.15, Catch2 under ctest, browser JavaScript, and Playwright (projects `main`, `serial-after-all`, `webkit-iphone`).

**Spec:** `docs/superpowers/specs/2026-12-03-confirmation-popups-design.md`

## Global Constraints

- **Build and test:**
  - Build with `cmake --build build -j8`. JS needs `copy_resources`.
  - Run one e2e spec at a time (port 9120).
  - When waiting on a background job, never poll with `pgrep -f` on a pattern your own command line contains.
- **Tests:**
  - A tightened test must still pass, and it must fail when the behavior it guards is broken. Show that once by mutating the code, then restore it and `touch` the file (CLAUDE.md's testing traps).
  - Changing a documented rule updates CLAUDE.md and `docs/known-issues.md` in the same commit.

## Review Focus

- A tightened assertion that now passes trivially, or one that has become flaky.
- A WebKit or Firefox run that is skipped or never reaches the state under test, then reported as passing.

---

### Task 1: Tighter tests and cosmetic cleanups

**Files:**
- `e2e/specs/preview-unsaved.spec.ts`
- `e2e/specs/admin.spec.ts`, `page-drafts.spec.ts`, `robot-drafts.spec.ts`, `sponsor-drafts.spec.ts`
- `e2e/specs/task-quick-look.spec.ts`
- `resources/js/field_value.js` and `tests/js/test_field_value.mjs`
- `src/tasks/activity_feed.cpp`, `src/tasks/board_view.cpp`
- CLAUDE.md

**What:**
1. **preview-unsaved: the two `#leave-dialog[open]` count-0 checks.**
   - Today they run after `waitForURL` has already reached a new document, so they cannot fail.
   - Make each check the editor's own page before navigation finishes. For example, record in an init script whether `#leave-dialog` ever opened on that page, and assert false.
2. **"Pick, then type the key back, Save stays enabled".** Today this covers coach (staff) photos only. Add the same test for:
   - a page section's image;
   - a robot's hero;
   - a sponsor's logo;
   - alumni, if its row has a picker.
3. **Task 7's body-Escape test.** Assert the question is still visible after the blur and before the Escape.
4. **The quick-look "type at once" test.** Assert that the patched `ntrDialog.clean` wrapper actually ran, for example with a flag it sets, so that renaming it fails the test rather than making it vacuous.
5. **Body Escape in a dirty nested popup.** Add a test for this case: the inner question opens, and a second body-Escape closes only that question.
6. **Cosmetic cleanups:**
   - Remove `field_value.js`'s unused `has()` and its test.
   - Inline `activity_feed.cpp`'s `and_list` into `text::join_and`.
   - Move `board_view.cpp`'s `#include "text.hpp"` into its include group.
   - Rewrap CLAUDE.md lines longer than 120 columns that the last two branches added: the `form_dirty.js` hazard, the `text.hpp` entry and the Testing paragraph.

**Commit:** `test: tighter guards for the deferred minors, and cosmetic cleanups`

### Task 2: Escape and the Revert focus fix in WebKit and Firefox

**Files:**
- `e2e/playwright.config.ts`, if a project is added or widened
- `resources/js/dialog.js` and `resources/js/field_value.js`, only if a fix is needed
- `docs/known-issues.md`

**What:**
1. **Run the existing tests in WebKit,** using the `webkit-iphone` setup (CLAUDE.md, Testing). Run them in Firefox too if `npx playwright install firefox` works. The tests are:
   - the two body-Escape tests and the dirty-nested one from Task 1, in `task-quick-look.spec.ts`;
   - the Revert-then-type test in `tasks.spec.ts`;
   - the quick-look "type at once" test.
2. **If a browser passes,** record that in known-issues, which today says these are Chromium-only.
3. **If a browser fails,** write the fix in `dialog.js` / `field_value.js` with the failing run as RED, and keep Chromium green.
4. **Keeping them in the suite:** add these tests to a cross-browser project only if the suite's run time grows by less than 2 minutes. Otherwise document a one-line command to run them by hand before a release.

**Commit:** `test(dialog): Escape and Revert checked in WebKit and Firefox` (or `fix(dialog): …` if code changed)
