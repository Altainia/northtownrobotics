# Editors leftovers, round 3 — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Close the minors left after round 2 (merged into main on 2026-12-07).

**Architecture:** Two tasks.
- Task 1 makes the sponsor-logo accessibility state reliable when the whole suite runs at once.
- Task 2 covers four small fixes.

**Tech Stack:** C++23, Wt 4.15, Catch2 under ctest, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-06-editors-design.md`

## Global Constraints

- **Build and test:**
  - Build with `cmake --build build -j8`.
  - Run test binaries directly.
  - Run e2e one spec at a time on port 9120, in the background.
  - Never `pgrep -f` or `pkill -f` on a pattern in your own command line. A stray server: find it with `ss -ltnp` and kill it by pid.
  - A single a11y state needs its fixture: `-g "provisions a coach|<state name>"`.
- **TDD:** watch every behavior test fail first.
- **Docs:** update CLAUDE.md, the spec and `docs/known-issues.md` in the same commit as the rule they describe. American spelling.
- **Commits:** end each with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

- **The full suite:** `a11y-states.spec.ts`'s "sponsor editor logo placement fields" state no longer fails its cleanup when the full suite runs, in either color scheme.

---

### Task 1: The sponsor-logo state's cleanup under the full suite

**Background:**
- In one full `npm test` run, the light-scheme "sponsor editor logo placement fields" state (`e2e/specs/a11y-states.spec.ts`, near line 3360) failed in `undo`.
- `deleteTrayPhotos` (near line 668) pressed Delete and confirmed, but the a11y coach's tray card stayed: expected 0, received 1, after 10 s.
- The state passes on its own, and the whole spec passed on its own (426/426).
- The state uploads a tray photo, types its key into a sponsor's draft editor without saving, and its `undo` goes to `/admin/photos` and deletes the a11y coach's photos.

**What:**
1. **Find the cause.** Read the Photos tab's delete path (`src/admin/photo_tray_view.cpp`) for every way a confirmed delete can leave the card: a refusal sentence, a use by a draft or an unsaved copy, or a stale card. Then read which other specs or states could make that happen for the a11y coach's photo during a parallel run, for example:
   - another state's draft or unsaved copy naming the newest tray photo;
   - `newestTrayPhotoOf` picking a photo another worker uploaded;
   - the editor's dirty form leaving something stored.

   Reproduce it if you can, for example with `--repeat-each` on the state plus its neighbors, or by running `photo-tray.spec.ts` and the drafts specs in parallel with it. Write the cause in your report, or say plainly that you could not reproduce it.
2. **Fix it at the cause.** If the cause is in the test, make the state own exactly the photo it uploaded:
   - identify that photo by its key from the upload, not "newest";
   - make sure nothing it did is stored as a use;
   - delete only that photo.

   If the cause is in the app, fix the app with a unit test that fails first.
3. **Make a refused delete diagnosable.** `deleteTrayPhotos` must fail with the page's status or refusal text when a delete does not take, not only with a count.

**Verification:**
- Run `a11y-states.spec.ts` on its own.
- Then run the full `npm test` once. It must pass.

---

### Task 2: Four small fixes

**What:**
1. **Bytes below 1 KB.** `media::request_limit_text` (`src/media/request_limit.hpp`) reads a size under 1 KB as "N bytes" ("1 byte" for one), never "1 KB". Update its unit tests (watch them fail first), and its comment and CLAUDE.md's Shared utilities entry.
2. **A relative bell count.** In `e2e/specs/tasks.spec.ts`, the delete-notice test (near line 4440) reads the member's bell count before the coach deletes, then asserts one more after the delete and the starting count again after the task is opened. It does not assume a clean bell. Do the same for the edit test beside it (near line 4416) if it makes the same assumption.
3. **The comment.** Fix the comment "The bell counts it before anyone opens the list." (near line 4447) so it says what the assertion does: it checks the bell before the task is opened.
4. **The duplicate check.** Delete the second `CHECK(tasks::verb_phrase("no-such-kind") == "updated this task")` in `tests/test_notifications_view.cpp` (near line 1116). Keep the one near line 1087.

**Verification:**
- Run the full ctest.
- Run `tasks.spec.ts` on its own.

**Commits:** one or a few, each ending with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
