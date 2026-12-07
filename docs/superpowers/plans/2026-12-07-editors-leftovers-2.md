# Editors leftovers, round 2 — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Close the minors left after the editors leftovers (merged into main on 2026-12-07).

**Architecture:** Two tasks.
- Task 1 gives every upload one "the server's limit" sentence, built from the size the running server enforces.
- Task 2 covers the notification wording tests, the delete-notice e2e test and a script comment.

**Tech Stack:** C++23, Wt 4.15, Catch2 under ctest, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-06-editors-design.md`

## Global Constraints

- **Build and test:**
  - Build with `cmake --build build -j8`. JS also needs `copy_resources`.
  - Run test binaries directly.
  - Run e2e one spec at a time on port 9120, in the background.
  - Never `pgrep -f` or `pkill -f` on a pattern in your own command line. A stray server: find it with `ss -ltnp` and kill it by pid.
- **TDD:** watch every behavior test fail first.
- **Docs:** update CLAUDE.md, the spec and `docs/known-issues.md` in the same commit as the rule they describe. American spelling.
- **Commits:** end each with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

- **An operator raises `max-request-size`:** every upload's "larger than the server accepts" sentence names the new size. That covers `/admin/media`, the picker's Add tab, the Photos tab and task attachments. None of them still says 50 MB.
- **A server limit under 1 MB:** the sentence never says "0 MB".

---

### Task 1: One sentence for the server's limit

**Files:**
- Create: `src/media/request_limit.hpp` (header-only, no Wt).
- Modify:
  - `src/tasks/attachment_limits.hpp`
  - `src/northtown_app.cpp`
  - `src/tasks/comment_thread.cpp`
  - `src/admin/upload_form.cpp`
  - `src/admin/image_picker.cpp`
  - `src/admin/photo_tray_view.cpp`
- Tests: as named below, and a test-support restore guard.

**What:**
1. **Move the recorded size.** Move "the size the running server accepts" out of `tasks::` into `media::`:
   - `media::set_max_request_bytes` and `media::max_request_bytes()`, the stored atomic.
   - `northtown_app` records it there.
   - `tasks::attachment_ceiling_mb()` reads it.
   - `tasks::max_request_mb()` goes. Its callers use the new text function in step 2.
2. **The text.**
   - `media::request_limit_text(std::int64_t bytes)` gives:
     - `"N MB"` for 1 MB and up, in whole MB rounded down (a limit of 50.5 MB reads 50 MB; understating is safe);
     - `"N KB"` below 1 MB, rounded down, but never below 1 KB.
   - `media::server_refused_sentence(std::string_view nothing_was)` gives `"That file is larger than the server accepts (<text>). Nothing was <nothing_was>."`, built from the recorded size.
3. **Use it everywhere.**
   - The four `fileTooLarge` handlers use the sentence:
     - `upload_form.cpp` and `image_picker.cpp` with "uploaded";
     - `photo_tray_view.cpp` with "uploaded";
     - `comment_thread.cpp` with "attached".
   - Delete `server_limit_sentence` and fix its comment, and the 50 MB comment in `upload_form.cpp`.
   - Grep `src` for any other hard-coded "50 MB" that states the server's limit.
4. **Tests.**
   - **Unit tests of `request_limit_text`:**
     - 51200 KB → "50 MB";
     - 50.5 MB → "50 MB";
     - 128 KB → "128 KB";
     - 1 MB → "1 MB";
     - 1 byte → "1 KB".
   - **Unit tests of `server_refused_sentence`** after `set_max_request_bytes`.
   - **Restore guard.** Add `test_support::request_limit_guard` in `tests/`, an RAII object that records the size on construction and restores it on destruction. Use it in every test that calls `set_max_request_bytes`, so a failing `REQUIRE` cannot leak the setting.
   - **Merge the two `fileTooLarge` cases** in `test_comment_thread.cpp`, which take one code path, into one case. That case checks the sentence at two server sizes, one in MB and one in KB.
   - **A widget test for each admin upload screen** (`upload_form`, the picker, the Photos tab): after `set_max_request_bytes(20 MB)`, the screen's `fileTooLarge` sentence says 20 MB. If one screen cannot emit `fileTooLarge` from a test, test that screen's handler function directly and say so in your report.

**Verification:**
- Run the full ctest.
- Run `photo-tray.spec.ts`, `admin.spec.ts` and `tasks.spec.ts` on their own.

---

### Task 2: Notification wording, the delete-notice e2e test, a script comment

**Files:**
- `tests/test_notifications_view.cpp`
- the digest test file (`tests/test_digest_source.cpp` or the existing one covering `digest_source.cpp`)
- `e2e/specs/tasks.spec.ts`
- `resources/js/part_toggle.js`

**What:**
1. **Wording tests.**
   - A table test of `tasks::verb_phrase` for every notification kind, including "comment_deleted" → "deleted your comment" and "comment_edited".
   - A test of the digest's verb for the same kinds, through the digest source's public output if `digest_verb` is internal.
   - Each test must fail when that kind's branch is removed. Check this for "comment_deleted" by deleting its branch, then restore it.
2. **The delete-notice e2e test** (`tasks.spec.ts`, "a coach deletes a member's comment…"):
   - Before opening `/notifications`, assert the member's bell count went up by one.
   - Then open the task and assert the notification is read: the bell count drops back, and the row reads as read on `/notifications` with "Show read notifications" on.
   - Tighten its wait to the specific element it waits for, as the edit test beside it does.
3. **`part_toggle.js`:** add a line to its header comment. `aria-required` is set again only on a box's `change` event and on nodes arriving. A server-side `setChecked` on a box already on the page must rebuild the fields, as the event editor does, or must call the script.

**Verification:**
- Run the full ctest.
- Run `tasks.spec.ts` on its own.

**Commits:** one or a few, each ending with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
