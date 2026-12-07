# Editors leftovers — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Close the minors deferred from group 5 (editors, merged at ab26bf6), and tell a comment's author when someone else deletes it.

**Architecture:** Two tasks. Task 1 is the deletion notice, a small behavior change in the comment and notification code. Task 2 is the deferred minors, small and independent, across events, attachments, the editor toolbar, mentions and tests.

**Tech Stack:** C++23, Wt 4.15, Catch2 under ctest, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-06-editors-design.md` (Task 7's rules are under its comment-edit section).

## Global Constraints

- **Build and test:**
  - Build with `cmake --build build -j8`. JS and SCSS also need `copy_resources`.
  - Run test binaries directly.
  - Run e2e one spec at a time on port 9120, in the background.
  - Never `pgrep -f` or `pkill -f` on a pattern in your own command line. A stray server: find it with `ss -ltnp` and kill it by pid.
- **Notifications:** one `task_notification` row per recipient, written in the activity's own transaction through `task_db::notify_locked`. A person gets at most one row per event, the most specific kind winning.
- **Shared rules:** every date a person reads goes through `display::`. Saves follow `dirty_form.hpp`. Buttons go through `ui::add_button`.
- **TDD:** watch every behavior test fail first.
- **Docs:** update CLAUDE.md, the spec and `docs/known-issues.md` in the same commit as the rule they describe. American spelling.
- **Commits:** end each with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

- A coach deleting a member's comment notifies that member once. The member's bell and `/notifications` show "deleted your comment", and opening the task marks it read. The deleted comment's text appears nowhere in the notification.
- Deleting your own comment notifies nobody. Neither does deleting a comment whose author no longer holds `use_task_board`.

---

### Task 1: Tell a comment's author when someone else deletes it

**Files:** `src/tasks/` (the comment delete path and `task_db_collab.cpp` beside `edited your comment`), the notification wording in the bell, `/notifications` and the task digest, plus tests and docs.

**What:**
1. **When to notify.** When a comment is deleted by someone other than its author, the author gets one row of a new kind. It reads "<deleter> deleted your comment" wherever "edited your comment" is worded: `/notifications`, the digest, and the bell's count.
2. **What is left out.** The row carries no part of the comment's text. It links to the task as the other kinds do.
3. **Who is skipped.** Nothing is sent when the author deletes their own comment, or when the author no longer holds `use_task_board` (check through `tasks::board_roster`, as Task 7 did).
4. **Same transaction.** The row is written in the delete's own transaction, through `notify_locked`. Watchers get whatever the delete gives them today; the author's row replaces any watcher row they would also get for this event (one row per person per event).
5. **Docs.** Remove the gap from `docs/known-issues.md` (around line 1013). Add the kind to CLAUDE.md's notifications paragraph and to the spec.

**Tests (watch each fail first):**
- Unit tests in `tests/test_task_notification_rows.cpp`:
  - a coach deletes a member's comment, and the member gets exactly one row of the new kind;
  - the author deletes their own comment, and gets no row;
  - the author has no `use_task_board`, and gets no row;
  - the author is also a watcher, and gets one row, of the new kind.
- An e2e test in `e2e/specs/tasks.spec.ts`: a coach deletes a member's comment, and the member's `/notifications` shows "deleted your comment" without the comment's text.

**Verification:** run the full ctest, `tasks.spec.ts` and `notifications.spec.ts`.

---

### Task 2: The deferred minors

**Files:** as named per item.

**What:**
1. **Events:**
   - (a) In `event_editor.cpp`'s `list_end`, a timed event with an end date and no end time must not say "all day". Show the end date alone, in the same format the editor's date picker takes.
   - (b) Mark "Starts at" `aria-required` while All day is unticked, through the same `part_toggle.js` mechanism that hides its parts. Without JavaScript, leave it unmarked: every field shows then, and the refusal names the field.
   - (c) Add an e2e test in `event-drafts.spec.ts` with JavaScript off: a box rendered ticked is unticked and saved, and it stays unticked.
   - (d) In `schedule_section.cpp`, replace the `erase_if` with a side-effecting predicate with a plain partition or loop. Behavior must not change.
   - (e) Add a unit test that checks date order and clock separately (a day-first, 12-hour format).
   - (f) `e2e/specs/event-drafts.spec.ts`'s `shown()` must take "this year" from the team's zone, as the server does, not from the browser's UTC.
2. **Attachments:**
   - (a) Today the `fileTooLarge` handler says "the board's limit" for any file. When the file is an image, or the board limit is not what refused it, say the server's limit instead. Pick one sentence naming the right limit, and test both.
   - (b) Derive the "40 MB" and "8 MB" in the two help texts from `media::max_received_bytes` / `max_upload_bytes`.
   - (c) Make `kind_name`'s unreachable `"jpeg"` fallback `std::unreachable()` or a throw.
3. **The Markdown toolbar:**
   - (a) Italic inserts `*` rather than `_`, so it works inside a word. Update the JS test and any e2e test that expects `_`.
   - (b) Add an `add_md_editor(Wt::WTextArea*, …)` overload that finds the field's parent itself, and remove the `dynamic_cast` from each call site.
   - (c) Strengthen the external-link assertion in `test_md_editor.cpp`: a link to `/robots` stays unmarked and an external one is marked, each checked by name rather than `<= 2`.
   - (d) Add an e2e test: Escape on `#link-dialog` returns focus to the field it was opened from.
4. **Mentions:**
   - (a) An edit that newly names someone starts a watch for them, as a post does. Remove the matching line from `docs/known-issues.md`.
   - (b) Add a unit test: a name removed by one edit and typed back by the next notifies nobody again.
   - (c) Add an e2e test: Escape on an open suggestion list inside the task quick look closes only the list.
   - (d) Add an e2e test: choosing a name marks the form unsaved.
   - (e) Delete the undo-losing fallback in `mention_suggest.js`'s `choose`, which is dead because `md_editor.js` is always loaded first.
   - (f) Put the `board_roster.hpp` include in `comment_thread.cpp` in order.
5. **Tidying:**
   - (a) Fix the parameter alignment of `record_comment_event_locked`.
   - (b) Rewrap the `focus_in_place` line in CLAUDE.md that is over 160 characters, without changing its words.

**Verification:**
- Watch each new behavior test fail first.
- Run the full ctest.
- Run `event-drafts.spec.ts`, `tasks.spec.ts`, `task-quick-look.spec.ts`, `page-drafts.spec.ts` and `a11y-states.spec.ts` on their own.

**Commits:** one or a few per area.
