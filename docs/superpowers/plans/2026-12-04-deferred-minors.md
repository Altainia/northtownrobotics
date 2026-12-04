# Deferred minors from confirmations as popups — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Fix the minors deferred while building confirmations as popups (merged to main at 6a3ca4c).

**Architecture:** Each task stands alone. It follows the conventions in CLAUDE.md, its shared-utilities section above all, and it changes no confirmation's meaning.

**Tech Stack:** C++23 and Wt 4.15, Catch2 under ctest, plain browser JavaScript in `resources/js/` with node tests in `tests/js/`, and Playwright.

**Spec:** `docs/superpowers/specs/2026-12-03-confirmation-popups-design.md`. These minors are gaps against that spec. There is no new design.

## Global Constraints

- **Build:**
  - Build with `cmake --build build -j8`, never a bare `-j`.
  - A JS or SCSS change also needs the `copy_resources` target.
  - e2e runs one at a time (port 9120). Run the specs a task touches, not the whole suite. The controller runs the full suite at the end.
- **Copy:** American spelling, and text set through `ui_text`.
- **Buttons:** every button goes through `ui::add_button`. Never use a `Wt::JSlot`.
- **New elements in an Ajax update:** never create a `<dialog>`, `<details>` or `<del>` there.
- **Test first:** every behavior fix needs a test you watched fail first. A pure refactor keeps its existing tests green.
- **Docs:** when a documented rule changes, update CLAUDE.md and `docs/known-issues.md` in the same commit.

## Review Focus

- A refactor of `dialog.js` / `form_dirty.js` that changes when a popup or editor counts as dirty. Checkboxes, selects with several options and file inputs must behave exactly as before, unless a task says otherwise.
- The task page's Revert followed at once by typing. A keystroke that lands right after a revert must still count.
- Without JavaScript, every inline question still works after the change.

---

### Task 1: One field-value module for popups and editors

**Files:**
- Create `resources/js/field_value.js`, loaded before `dialog.js` and `form_dirty.js` wherever they are loaded.
- Modify both of those scripts, and add a node test under `tests/js/` registered with ctest.

**What:**
- Move `UNKNOWN`, `valueOf`, `takeBaselines` and the baseline comparison into the one module (for example `window.ntrFieldValue`).
- Each caller keeps only its own rule for which controls count: `data-dirty-ignore` and nested forms for `form_dirty.js`, `data-dialog-ignore` for `dialog.js`.
- Where the two copies disagree today, a checkbox inside a popup among them, choose `form_dirty.js`'s behavior. Write the failing e2e test for the popup case first: tick then untick a checkbox in a popup, then close it with no question.
- Replace `dialog.js`'s deferred second `forget()` (the `setTimeout(0)` after `clean`) with a fix at its source. The task page's Revert must take its baselines after the reverted values have landed.
- Add an e2e test: Revert, then type at once. Save must be enabled.
- Add a unit test for `confirm.js`'s pure parts if they can be pulled out; if not, record why in the report.

**Commit:** `refactor(js): one field-value module for popups and editors`

### Task 2: "A, B and C" once

**Files:** `src/text.hpp` / `.cpp`, which gets `text::join_and(std::span<const std::string>)` (or a vector). Its callers are `task_editor.cpp`'s `field_list` and every other hand-written "A, B and C" join in `src/`; grep for `" and "` assembled in loops.

**What:**
- One item gives "A". Two give "A and B". Three or more give "A, B and C", with no serial comma, matching today's output.
- An empty list gives an empty string.
- Write the unit tests first.
- Update CLAUDE.md's `src/text.hpp` entry.

**Commit:** `refactor(text): one "A, B and C" join`

### Task 3: The leave question built by the confirmation helper

**Files:** `src/widgets/site_shell.cpp` (where `#leave-dialog` is built), `src/widgets/confirm_popup.*`, `resources/js/form_dirty.js`.

**What:**
- `#leave-dialog` hand-copies `confirm_popup`'s markup. Build its structure through the same code path: a shared builder, or a `confirm_popup` the script opens.
- Keep the ids `#leave-dialog`, `leave-keep` and `leave-discard`, and the words.
- Back while the link question is open must not lose the history guard. Write the failing test first.
- Add the missing e2e checks:
  - Escape, Close and an outside click on the Back question each count as Keep editing.
  - Discard through a plain `page_link`.
  - The three "no question" assertions also check that `#leave-dialog[open]` count is 0.

**Commit:** `refactor(leave): the leave question shares the confirmation's structure`

### Task 4: An image key typed back is not a change

**Files:** `src/admin/people_editor.cpp`, `src/admin/draft_editor_frame.cpp` and any other field with `mark_changed` on change. Also `resources/js/form_dirty.js`, CLAUDE.md and known-issues.

**What:**
- Today a field the server marks on change (the image key fields, placements) stays dirty after it is typed back.
- Typing in such a field is judged by value like any other field. Only a change the field cannot show (a picker choice, a chip, a restore) is a server mark.
- Write the e2e test first: type into a person's photo key, erase it, and Save is disabled again.
- Remove that exception from CLAUDE.md's `form_dirty.js` hazard and from known-issues' list of exceptions.

**Commit:** `fix(forms): an image key typed back is not a change`

### Task 5: Task attachments page

**Files:** `src/admin/attachment_review.cpp`, `src/tasks/quick_look.*`, and the a11y fixture in `e2e/`.

**What:**
- `link_for` recovers the task id by matching a URL suffix. Carry the id directly instead.
- The quick look hosted here says "no longer on the board" for a task it cannot show. The host supplies wording that fits this page ("This task is archived or was deleted." or similar); the board's and timeline's wording is unchanged.
- The a11y fixture's attachment is removed after its spec.
- Write a test first for the wording.

**Commit:** `fix(attachments): the quick look speaks for this page`

### Task 6: Confirmation wording and no-JavaScript states

**Files:**
- `src/widgets/confirm_popup.cpp`
- `src/admin/inbox_view.cpp`
- `src/admin/media_review.cpp` (the adopt step)
- `src/widgets/members_section.cpp`
- `e2e/specs/a11y-states.spec.ts`

**What:**
1. A refused typed delete reads "Type <text> to confirm." once: the field's label and its error do not both say it. Use `aria-invalid="false"`, not an empty value.
2. Without JavaScript, a refused inbox delete leaves a consistent state. Either the question is gone and the refusal is reported, or it stays asked; pick one and test it.
3. The adopt step's two "Cancel" buttons get distinct words saying what each cancels.
4. `members_section`'s local `scripted()` helper uses the shared check if one exists. If none does, leave it and note why.
5. Add the no-JavaScript in-row questions to `a11y-states` (People delete, a Media image Delete, an inbox delete), each reached with `javaScriptEnabled: false`.
6. Add e2e for:
   - a press that began before a question opened, which must not answer it;
   - the refusal-summary focus branch of `focus_after`;
   - Manage's JS close when another account is rebuilt.

**Commit:** `fix(confirm): one refusal sentence, distinct Cancels, no-JS states`

### Task 7: Nested-popup Escape

**Files:** `resources/js/dialog.js`, `e2e/specs/`.

**What:**
- Escape with focus on `<body>` while a nested question is open may close both dialogs. It must close only the question.
- Write the failing e2e test first: open a popup, open its close question, blur to `<body>`, press Escape. The outer popup stays open.
- Make the page's h2 tallies in specs ignore a closed question's h2, where a spec counts them.

**Commit:** `fix(dialog): Escape closes only the innermost popup`
