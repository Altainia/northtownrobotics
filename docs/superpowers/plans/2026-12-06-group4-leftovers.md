# Group 4 leftovers — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Close the items deferred from display names and the task grant (group 4, merged at fc0d728).

**Architecture:** One task of small, independent fixes in the name forms, Manage, the comment thread and the tests.

**Tech Stack:** C++23, Wt 4.15, Catch2 under ctest, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-05-accounts-names-and-task-grant-design.md`

## Global Constraints

- Build with `cmake --build build -j8`.
- Run test binaries directly.
- Run e2e specs one at a time, with long ones in the background.
- Never `pgrep -f` or `pkill -f` on a pattern your own command line contains. If a stray `northtown` holds port 9120, find it with `ss -ltnp` and kill it by pid.
- Move focus with `ui::focus_in_place` or `ui::focus_heading_in_place` (`src/widgets/focus.hpp`), never `setFocus`, wherever the focused control is rebuilt.
- Watch every behavior test fail first.
- When a documented rule changes, update CLAUDE.md and known-issues in the same commit.

## Review Focus

- A name form opened in Manage before someone else renamed the account must not refuse a coach's attempt to set the name back.
- A Manage popup whose account was deleted while the name form was open must close cleanly, with focus on a visible control, never `<body>`.

---

### Task 1: The leftovers

**Files:**
- `src/widgets/name_form.*`
- `src/admin/account_manage.cpp` and `src/admin/accounts_view.cpp`
- `src/tasks/comment_thread.*`
- `tests/test_name_form.cpp`, `test_account_manage.cpp`, `test_accounts_view.cpp` and `test_comment_thread.cpp`
- `e2e/specs/tasks.spec.ts`

**What:**

1. **"Nothing changed." against the stored name, not the drawn one.**
   - Today `ui::name_form` says "Nothing changed." when the typed name equals the name it was drawn with.
   - Picture a coach whose Manage form was drawn with "Alice". The member then renames themselves "Bob", and the coach types "Alice" to put it back. The form refuses with "Nothing changed.".
   - Keep the drawn-name check only for the purpose it exists for: an untouched form must not overwrite a newer name.
   - The rule becomes:
     - if the typed name equals the drawn name and the stored name differs from the drawn name, nothing is written;
     - if the typed name differs from the stored name, it is saved.
   - Test it with the coach case, Alice to Bob to Alice. My account and `/account/name` keep their behavior.
2. **A deleted account while the name form is open.** Save currently shows "That account no longer exists." in the form, over a Manage that still shows the account.
   - Close the name dialog, then let Manage handle the account as gone, as its other presses already do through `account_vanished`.
   - Do this through a deferred hook, so the form is not destroyed while its own handler runs. One option is the name dialog's `on_next_close`.
   - Set `return_focus_to` on the name dialog in the `gone` hook (accounts_view.cpp, around line 437), so focus lands on a visible control.
   - Write a unit test first.
3. **Test the "by the site" wording.** Add a unit test for a Name history row whose actor is 0. It reads "by the site".
4. **The test-only cancel branch.** `name_form_cancel::signal` in Manage's popup mode is reached only by tests (account_manage.cpp, around lines 682 and 714).
   - Remove the branch, and make those tests build Manage the way production does: with a name dialog.
   - If something real still needs it, keep it, and say what needs it.
5. **The test's date helper.** In `test_account_manage.cpp`, `when()` formats dates exactly as the widget does. Assert a fixed, literal date string from a fixed timestamp and format instead, so the test does not mirror the code under test.
6. **The comment thread's alert.**
   - Focus `#comment-thread-summary` with `ui::focus_in_place`, since the Delete row that held focus is removed in the same redraw.
   - Correct the comment that says the summary is "first in the thread": it sits after the feed and before the post form.
7. **The task-grant e2e group** in `tasks.spec.ts` sets `retries: 0`. Either remove that so the file's normal retry policy applies, or, if the group cannot be retried because of its one-shot fixtures, say why in a comment.

**Verification:**
- Watch each new test fail first.
- Run the full ctest.
- Run `accounts.spec.ts` and `tasks.spec.ts` on their own, in the background.

**Commits:** one or a few, each ending with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
