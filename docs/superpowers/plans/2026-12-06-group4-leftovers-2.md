# Group 4 leftovers, round 2 — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Close the minors left after the group 4 leftovers (merged at 3c295a3).

**Architecture:** One small task covering the name form, its hosts and tests.

**Tech Stack:** C++23, Wt 4.15, Catch2, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-05-accounts-names-and-task-grant-design.md`

## Global Constraints

- **Build and test:**
  - Build with `cmake --build build -j8`.
  - Run test binaries directly.
  - Run e2e one spec at a time.
  - Never use `pgrep -f` or `pkill -f` on a pattern your own command line contains.
- **Saves:** follow `dirty_form.hpp`.
- **Focus:** use `ui::focus_in_place` or `ui::focus_heading_in_place`.
- **TDD:** watch every behavior test fail first.

## Review Focus

- After the "changed since you opened the form" redraw, the person can still type the old name back and save it, with and without JavaScript.

---

### Task 1: The leftovers

**Files:**
- `src/widgets/name_form.*`
- `src/widgets/change_name_page.cpp`
- `src/widgets/members_section.cpp`
- `src/admin/account_manage.cpp`
- tests and e2e as named below
- CLAUDE.md

**What:**

1. **No leave question after the redraw.**
   - After the "This name was changed to <stored> since you opened the form." redraw, the form must not count as having unsaved work: the field holds exactly the stored name, so nothing would be lost. Mark the form clean (`ui::mark_clean`) instead of `mark_changed`. Save still saves when the old name is typed back: the baseline is re-taken at the next touch.
   - Update the e2e test (`accounts.spec.ts` around line 146) to type the old name back before saving.
   - Add an e2e check that, on `/account/name` with JavaScript, leaving the page right after the redraw asks no question (`#leave-dialog` not open).
2. **One spelling of "the name as stored".**
   - `change_name_page.cpp` (~533), `members_section.cpp` (~562) and `account_manage.cpp` (~266) each fall back from the display name to the username differently: none, `empty()` and `is_blank`.
   - Make one function, for example `auth::shown_name(display_name, username)` beside `auth::display_name_for`, using `is_blank`. Have all three use it, along with every other place that writes the same fallback by hand (grep for the pattern).
   - Add a unit test of the function.
3. **Tests:**
   - a `test_name_form` case with an empty `stored` callback: the drawn name stands in, and typing the drawn name says "Nothing changed.";
   - an e2e test in `accounts.spec.ts`: a coach opens Change… for an account, the account is deleted in another tab, and the coach presses Save. Then:
     - the name popup closes;
     - Manage reports the account gone;
     - `#accounts-summary` is focused.
4. **Wording and width:**
   - CLAUDE.md's text says Manage closes the popup "from its `on_next_close`". Reword it to say it runs inside the close, after `refused()` is emitted last.
   - Rewrap the long lines this work added in `name_form.hpp` (~733) and CLAUDE.md to the surrounding width, changing no words.

**Verification:**
- Watch each new test fail first.
- Run the full ctest.
- Run `accounts.spec.ts` and `members.spec.ts` on their own.

**Commits:** one or a few, each ending with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
