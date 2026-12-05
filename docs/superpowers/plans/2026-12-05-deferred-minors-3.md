# Deferred minors, round 3 — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Close the four minors left after `docs/superpowers/plans/2026-12-04-deferred-minors-2.md` (merged at 52e87c1).

**Architecture:** Two independent tasks: a test-config and docs task, and a WebKit assignee-picker investigation.

**Tech Stack:** Playwright config (TypeScript), browser JavaScript in `resources/js/`, CLAUDE.md.

**Spec:** `docs/superpowers/specs/2026-11-27-layout-overhaul-design.md` (the assignee picker), and `docs/superpowers/specs/2026-12-03-confirmation-popups-design.md`.

## Global Constraints

- **Build and run:**
  - Build with `cmake --build build -j8`; JS changes also need `copy_resources`.
  - Run e2e one spec at a time, on port 9120.
  - Never `pgrep -f` or `pkill -f` on a pattern your own command line contains.
- **Tests:** a behavior fix needs a test you watched fail first.
- **Docs:** a change to a documented rule updates CLAUDE.md and `docs/known-issues.md` in the same commit.

## Review Focus

- The default `npm test` run must stay exactly the projects it has today (1037 tests listed).
- With JavaScript, the assignee picker must still hide its list while its field is scrolled out of the popup's view. That rule exists so a list is never drawn detached from its field.

---

### Task 1: The engine run guards itself, and CLAUDE.md tidy

**Files:** `e2e/playwright.config.ts`, `docs/known-issues.md`, CLAUDE.md

**What:**

1. **Engine selection in the config.** When `NORTHTOWN_E2E_ENGINES` is set, the config defines only the engine projects, never `main`, `serial-after-all` or `webkit-iphone`. Its value chooses which engine: `webkit` or `firefox`. Any other value is an error at config load, with a message saying what is accepted.
   - So `NORTHTOWN_E2E_ENGINES=webkit npm test` cannot race the main run for the claim links.
   - Check with `--list`: the default run lists 1037 tests, `webkit` lists 7 and `firefox` lists 7.
   - Update the command in known-issues and CLAUDE.md to match.
2. **CLAUDE.md line widths.** Rewrap every CLAUDE.md line longer than 120 columns to at most 100, changing no words. Verify with a token-stream diff that compares whitespace-split words before and after.
3. **CLAUDE.md board drag.** The board drag paragraph calls the suite "Chromium-only", but `webkit-iphone` runs `board-drag.spec.ts` in WebKit. Reword that sentence to match: the suite runs in Chromium and WebKit, and a real phone's long press is still a hand check before release.

**Commit:** `test(e2e): one engine per run, and CLAUDE.md tidied`

### Task 2: The assignee picker in WebKit

**Files:** `resources/js/assignee_picker.js`; `e2e/task-board.ts` (`addAssignee`'s scroll workaround); a test in `e2e/specs/tasks.spec.ts`, or wherever the picker is tested.

**What:**

1. **Find out whether a real person hits this in WebKit.** When the "Add a person…" field is focused by Tab or a click and then typed into with real key presses, not `fill`, is the field scrolled into view? Is the list of matches shown?
   - Try it in the `webkit-dialogs` setup from Task 1, or with a one-off WebKit Playwright script, on the task page and in the New task popup at phone width (390px) and desktop width.
2. **If it reproduces with real typing:**
   - Write that test first and watch it fail in WebKit.
   - Make the picker bring its field into view on input (`scrollIntoView({block: 'nearest'})` on the field, or equivalent), so the existing hide-while-out-of-view rule never hides a list the person is typing into.
   - Remove `addAssignee`'s `scrollIntoViewIfNeeded` workaround, and check its callers still pass in Chromium and WebKit.
   - If the test reproduces in WebKit only, add it to the `webkit` engine project's selection and update the expected count (7) everywhere it is written.
3. **If it does not reproduce with real typing,** it is a test artifact:
   - Keep the workaround, and fix its comment to say why: `fill` does not scroll in WebKit, and real typing does.
   - Record the finding in known-issues.

**Commit:** `fix(tasks): the assignee list stays with its field in WebKit`, or `test: …` if no product change was needed.
