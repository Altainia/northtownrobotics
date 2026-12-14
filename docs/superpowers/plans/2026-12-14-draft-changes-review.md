# Draft Changes and Review Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A changes view for every drafted item (inline word diff; image and album changes as large cards), review of student drafts as locked tasks on the task board with Send back, and drafting withdrawn from parents.

**Architecture:** Pure diff layers first (word diff, Markdown → styled runs, the change model over two `draft_payload`s), then storage (submissions and the sent-back state in the `draft` domain; the task ↔ draft link in the `tasks` domain), then the server-drawn view, then the review workflow wired into the drafted editors and the board. Everything is drawn by Wt on the server; nothing is computed in the browser.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo / SQLite, cmark, Catch2 (ctest), Playwright e2e with axe, SCSS colour roles.

**Spec:** `docs/superpowers/specs/2026-12-14-draft-changes-review-design.md`

## Global Constraints

- Read CLAUDE.md (repo root) first; its hazards and Shared utilities bind every task. Implementers may not edit CLAUDE.md (the controller does).
- Removed words: struck through (`<s>`, never `<del>`) on a red tint; added: underlined (`<u>`) on a green tint; never colour alone; visually hidden "removed:" / "added:" around each run.
- A whitespace-only change to a field is one line: `Spacing changed`.
- Unchanged sections fold to one line: `N section(s) unchanged — Show` (`1 section unchanged`, `2 sections unchanged`).
- Change kinds and their tag words, exactly: `Added`, `Removed`, `Replaced`, `Words changed`, `Moved`, and for text `Changed`.
- Card headings: `Photo N of M`; a removed photo `was photo N of M`; words-only `Photo N of M — same picture`.
- Album header: `Gallery · “<heading>” — N changes, M moved, K unchanged` (omit a zero part).
- Moves line: `Photo 1 → 4 (“Kickoff”), photo 4 → 1 (“Robot reveal”)` (caption, else key).
- Context strip heading: `The whole album as it will be`.
- Formatting-only changes named in words: `made bold`, `made italic`, `made a link to <url>`, `made a heading`, `made code`, and `no longer bold` etc. for removals.
- Every field that differs must appear; anything with no specific drawing is `<Field> changed` with old and new values.
- Comment quotes name a photo only by position (`Photo 6 of 12, replaced`), never by caption, alt text or credit.
- Review task title `Review: <subject_of label>`; type `Site review`; lock message `This review moves with its draft.`; description note `Only coaches and site drafters can open the changes.`; comment box note on a review task: `The task board is seen by the whole team. Keep students' names and photo descriptions out of comments.`
- Banner when sent back: `Sent back by <name> — see the review task` (the last words a link to the task).
- Send back question: `Send this draft back to <author>?`, safe `Cancel`, action `Send back` (secondary), optional note field `Note for <author> (optional)`.
- Archive reasons: `Published`, `Draft discarded`, `Deleted`.
- American spelling in UI copy (color, center).
- Build `cmake --build build -j8` (never bare `-j`); never two builds or ctests at once; never build during an e2e run. e2e: one spec file at a time, `cd e2e && npx playwright test specs/<file> --project=main`; an `a11y-states.spec.ts` `-g` must include "provisions a coach, a task"; an `admin.spec.ts` `-g` must include "provisions a coach and a mentor"; never `--repeat-each`; never `pkill -f`. Wait on a PID; **never `until ! pgrep -f` / `while pgrep -f` loops** (they match themselves forever). Stop only processes you started. No bare `git stash`. No subagents.
- clang-format 21 on changed lines (`git clang-format`); `clang_format_check` must pass.
- Every new control or state reached only by a click goes into `e2e/specs/a11y-states.spec.ts`'s `states`; every scan through `scanBothSchemes`.
- New colours: roles in both palettes, `$pair-*` + `$contrast-pairs` in both, names in `tests/js/test_contrast.mjs`'s `LIGHT_PAIRS`.
- Commit messages end with a blank line and `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- A test that passes before its code exists is a finding; delete the code a test covers and watch it fail before trusting it.

## Review Focus

1. **An old draft (made before this ships) and an item with no live row yet** (a new robot never published): the view must draw every field as Added, never crash or show nothing — Task 3 and Task 6 tests.
2. **A section moved *and* edited, or a photo moved *and* re-captioned**: both facts shown, once each — Task 3 test.
3. **The same photo twice in one album, and an album whose state has a key the image list lacks** (deleted image): cards keyed by position and key, a missing image drawn as `This image was deleted` — Task 3 and Task 7 tests.
4. **A drafter viewing a change to an image they may not see**: stand-in on both sides of Replaced, no alt text, no caption — Task 7 test.
5. **Two coaches: one sends back while the other publishes**, and a student pressing Submit after the item was published: the task ends archived and consistent with the draft, never in Review for a draft that no longer exists — Task 10 test.

---

### Task 1: Word diff

**Files:**
- Create: `src/diff/word_diff.hpp`, `src/diff/word_diff.cpp`
- Modify: `CMakeLists.txt` (library sources, a `test_word_diff` target)
- Test: `tests/test_word_diff.cpp`

**Interfaces:**
- Produces:
  ```cpp
  namespace diff {
    enum class op { same, removed, added };
    struct run { op kind; std::string text; };
    // Words and whitespace runs are separate tokens; punctuation attached to a word stays with it.
    std::vector<std::string> tokens(std::string_view text);
    // Adjacent runs of one kind merged; a removed run always precedes the added run it pairs with.
    std::vector<run> word_diff(std::string_view before, std::string_view after);
    // True when the two differ only in whitespace (spaces, tabs, line breaks).
    bool whitespace_only(std::string_view before, std::string_view after);
  }
  ```

- [ ] **Step 1: Write the failing tests** — `word_diff("placed fourth at", "placed third at")` is `{same "placed ", removed "fourth", added "third", same " at"}`; identical input is one `same` run; empty before is one `added` run; a word inserted at the end; `whitespace_only("a  b", "a b")` true, `whitespace_only("a b", "a c")` false; UTF-8 words ("Ava Martínez") are tokens intact; a 2,000-word text with one change returns in well under a second (time it in the test with a generous 1 s bound).
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R word_diff` — expect FAIL (does not compile / no target).
- [ ] **Step 3: Implement** — Myers or LCS over tokens; pure, no Wt, no project headers but `text.hpp`.
- [ ] **Step 4: Run** the same — expect PASS.
- [ ] **Step 5: Commit** `feat(diff): a word diff over whitespace-separated tokens`.

### Task 2: Markdown to styled runs, and their diff

**Files:**
- Create: `src/diff/md_runs.hpp`, `src/diff/md_runs.cpp`
- Test: `tests/test_md_runs.cpp`

**Interfaces:**
- Consumes: Task 1's `diff::tokens`, `diff::word_diff`.
- Produces:
  ```cpp
  namespace diff {
    struct style { bool bold{}, italic{}, code{}; std::string link; int heading{0}; bool operator==(const style&) const = default; };
    struct styled_word { std::string text; style st; };          // a token with the style it is drawn in
    std::vector<styled_word> md_words(std::string_view markdown);  // via cmark's AST; block breaks become "\n\n" tokens
    struct md_change { std::vector<run> runs; std::vector<std::string> format_notes; };
    // runs: the word diff of the plain text; format_notes: one sentence per span whose words are the same
    // but whose style changed, e.g. "“third” made bold", "“our sponsors” made a link to https://…".
    md_change md_diff(std::string_view before, std::string_view after);
  }
  ```

- [ ] **Step 1: Failing tests** — `md_words("**third** place")` gives "third" bold and "place" plain; `md_diff("third place", "**third** place")` has all-`same` runs and `format_notes == {"“third” made bold"}`; the reverse gives `"“third” no longer bold"`; a link added (`[sponsors](https://x.org)`) gives `"“sponsors” made a link to https://x.org"`; a word change inside bold text is a run change and no note; a heading change gives `made a heading`; raw `**` never appears in any run.
- [ ] **Step 2: Run** `ctest --test-dir build -R md_runs` — FAIL.
- [ ] **Step 3: Implement** with cmark (as `src/content/markdown.cpp` uses it); group consecutive same-text words whose style differs into one note.
- [ ] **Step 4: Run** — PASS.
- [ ] **Step 5: Commit** `feat(diff): Markdown read as styled words, formatting changes named`.

### Task 3: The change model

**Files:**
- Create: `src/admin/draft_changes.hpp`, `src/admin/draft_changes.cpp`, `src/admin/live_payload.hpp`, `src/admin/live_payload.cpp`
- Test: `tests/test_draft_changes.cpp`, `tests/test_live_payload.cpp`

**Interfaces:**
- Consumes: Tasks 1–2; `admin::draft_payload`, `album_state`, `placement` (`draft_payload.hpp`); `page_from_json` / `robot_from_json` / `sponsor_from_json` / `event_from_json` (`entity_snapshot.hpp`); `admin::rebased` / `merge_album_state` (`album_state.hpp`).
- Produces:
  ```cpp
  namespace admin {
    enum class change_kind { changed, added, removed, replaced, words_changed, moved, spacing };
    struct field_change { std::string field; diff::md_change text; std::string before, after; bool markdown{false}; bool spacing_only{false}; };
    struct photo_change {                    // an album photo, or an item's single image
      change_kind kind;                      // added | removed | replaced | words_changed
      std::string before_key, after_key;     // empty on the side that has none
      int position{0}, count{0};             // "Photo N of M" (removed: its old position, old count)
      std::vector<field_change> words;       // Caption, Alt text, Credit, Decorative
      std::string id;                        // stable within one comparison (editor_anchors spelling + suffix)
    };
    struct photo_move { std::string key, label; int from{0}, to{0}; };
    struct album_changes { std::string album, heading; std::vector<photo_change> photos; std::vector<photo_move> moves;
                           int unchanged{0}; std::vector<std::string> final_keys; };
    struct section_changes { long long section_id; int position; std::string type, heading;
                             change_kind kind;  // changed | added | removed | moved (moved may also carry fields)
                             std::optional<int> moved_from; std::vector<field_change> fields;
                             std::optional<photo_change> image; std::optional<album_changes> album; std::string id; };
    struct item_changes { entity_kind kind; std::vector<field_change> fields;          // the item's own fields
                          std::vector<section_changes> sections; int unchanged_sections{0};
                          std::optional<photo_change> image;                         // hero / logo
                          std::optional<album_changes> album;                        // a robot's gallery
                          bool empty() const; };
    // `live` is the payload of the item as it is live (live_payload below); `draft` what Publish would write.
    item_changes compare(entity_kind kind, const draft_payload& live, const draft_payload& draft);
  }
  // live_payload.hpp
  namespace admin {
    // The payload the editor builds over live when there is no draft (its base): snapshot, live words as
    // placements, live album states. nullopt for an item that does not exist; an item never published still
    // has its live row (Not on site) and so a payload.
    std::optional<draft_payload> live_payload(const render_context& ctx, entity_kind kind, long long id);
  }
  ```
  Field names (exact, as drawn): page `Title`, `Navigation label`, `Address`, `Description`; section `Heading`, `Body`, `Type`, `Display`, `Album`; robot `Name`, `Address`, `Season`, `Description`, `Specifications`, `Awards`; sponsor `Name`, `Tier`, `Website`; event `Title`, `Starts`, `Ends`, `All day`, `Location`, `Description`; words `Caption`, `Alt text`, `Credit`, `Decorative`. Any other differing field from the snapshot JSON: its JSON key, title-cased, through the generic `<Field> changed` path (Global Constraints).

- [ ] **Step 1: Failing tests** (`test_draft_changes.cpp`, payloads built inline as JSON):
  - identical payloads → `empty()`;
  - a body word changed → one section, kind `changed`, field `Body`, the word diff;
  - a section added (negative id) / removed / moved from 2 to 4 / moved *and* edited (both `moved_from == 2` and a `Body` field);
  - a page's `nav_order` difference is **not** a change (it is not in drafts);
  - an album: one photo added, one removed, one replaced (same position, different key), one words-only, two swapped → exactly those cards, `moves` with both, `unchanged` the rest, cards in album order;
  - the same key twice in one album: two distinct cards with distinct `id`s;
  - a photo moved and re-captioned → a `words_changed` card **and** a move;
  - whitespace-only body change → `spacing_only`;
  - an unknown snapshot key that differs → a generic field;
  - a robot with an empty live (new, never submitted before) → every non-empty field `added`.
  `test_live_payload.cpp`: a page with no draft gives a payload equal to the editor's base for it (`page_draft_base`), a robot the same through `item_draft_base<robot_entry>`; a missing id gives nullopt.
- [ ] **Step 2: Run** `ctest --test-dir build -R "draft_changes|live_payload"` — FAIL.
- [ ] **Step 3: Implement** — sections matched by id; album photos matched by the album-state rules `merge_album_state` uses (key plus occurrence); `live_payload` reuses the editors' base builders, never a second derivation.
- [ ] **Step 4: Run** — PASS.
- [ ] **Step 5: Commit** `feat(admin): what a draft changes, item by item and photo by photo`.

### Task 4: Submissions and the sent-back state

**Files:**
- Modify: `src/admin/draft_db.hpp`, `src/admin/draft_db.cpp` (tables, migration, API, strip)
- Test: `tests/test_draft_db.cpp` (add cases), `tests/test_draft_migration.cpp` (new)

**Interfaces:**
- Produces (in `admin::draft_db`):
  ```cpp
  struct submission { long long id; entity_kind kind; long long entity_id; int number; draft_payload submitted, live;
                      long long submitted_by; Wt::WDateTime submitted_at; };
  struct sent_back { long long by; Wt::WDateTime at; };
  // In the same transaction as a successful save(): numbered 1, 2, … per item. Also clears sent_back.
  draft_save save(..., std::optional<submission_record> record = std::nullopt);   // record = {live payload, submitter}
  std::vector<submission> submissions(entity_kind, long long id);                // oldest first
  std::optional<submission> find_submission(entity_kind, long long id, int number);
  bool set_sent_back(entity_kind, long long id, long long by);                   // false when there is no draft
  std::optional<sent_back> sent_back_of(entity_kind, long long id);
  bool forget_item(entity_kind, long long id);   // the item was deleted: its submissions and sent-back row go
  ```
  `strip_key_from_drafts` (and so `admin::strip_deleted_key`) also strips the key from every submission's `submitted` and `live` payloads through `strip_key_from_payload`. `discard()` clears `sent_back`; submissions stay. Submissions are **not** in `keys_in_use`, `image_keys_of` or any worklist.
  Migration: the `draft` domain's first, version 2: creates `draft_submission` and `draft_sent_back` under `sqlite_master` guards; on a fresh database `createTables()` makes them and the domain is stamped 2.

- [ ] **Step 1: Failing tests** — a save with a record writes submission 1, a second 2; `find_submission(…, 1)` returns the payloads as saved even after a later save; `set_sent_back` then `save` clears it; `discard` clears it, keeps submissions; `strip_key_from_drafts("photo.x")` removes it from a submission's both payloads; `forget_item` removes both; a migration test opening a version-1 database file (in its own directory, `test_support::unique_temp_path`) ends at version 2 with both tables and the backup written.
- [ ] **Step 2: Run** `ctest --test-dir build -R "draft_db|draft_migration"` — FAIL.
- [ ] **Step 3: Implement.** Item deletes (page, robot, sponsor, event) call `forget_item` after their content delete commits, as `remove_places` is called (`draft_publish_steps.hpp`); find the four delete paths by `discard_unsaved_for_item`'s callers.
- [ ] **Step 4: Run** — PASS.
- [ ] **Step 5: Commit** `feat(drafts): each submission kept, and a draft sent back`.

### Task 5: Review tasks in the task board's data layer

**Files:**
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db.cpp` (or `task_db_collab.cpp`), `src/tasks/task.hpp`
- Create: `src/tasks/review_link.hpp`
- Test: `tests/test_task_review.cpp`

**Interfaces:**
- Produces:
  ```cpp
  namespace tasks {
    struct review_of { std::string kind; long long entity_id; };   // kind: "page" | "robot" | "sponsor" | "event"
    // task_error gains: review_locked
    // task_entry gains: std::optional<review_of> review;
  }
  // task_db:
  long long review_type_id();                                         // finds by stored setting id, creates "Site review" when missing
  std::optional<task_entry> review_task_for(const review_of&);        // the live (unarchived) one, if any
  // Creates (title, description, Review status, the type, watchers) or, when one exists, retitles it and moves it to Review.
  std::expected<task_entry, task_error> submit_review(const review_of&, const std::string& title, const std::string& description,
                                                      long long actor, const std::vector<long long>& watchers);
  std::expected<task_entry, task_error> send_back_review(const review_of&, long long author, long long actor);   // In progress, assigned to author only
  std::expected<task_entry, task_error> close_review(const review_of&, const std::string& reason, long long actor); // Done, archived with the reason as its note
  ```
  `update_task`, `move_task` and `archive_task` refuse a task with a `review` with `task_error::review_locked` (nothing written), checked under their lock; the three review writes above are the only paths that change such a task's status, title, description, assignees or archive flag. Comments, watching and attachments are unaffected. The link lives in a new `task_review` table (task id unique, kind, entity id) — the `tasks` domain's first migration, version 2, `sqlite_master` guard. The type's id is stored in a one-row `task_review_settings` table made by the same migration (no column change to an existing table).

- [ ] **Step 1: Failing tests** — `submit_review` creates one task in Review with the type and watchers; a second `submit_review` for the same item reuses it (retitled, moved to Review); `send_back_review` sets In progress and assignees == {author}; `close_review` archives with the note; after close, `submit_review` makes a new task; `update_task`/`move_task`/`archive_task` on a review task return `review_locked` and change nothing; `review_type_id()` after the type was deleted makes a new one; the migration takes a version-1 database to 2 (own temp directory).
- [ ] **Step 2: Run** `ctest --test-dir build -R task_review` — FAIL.
- [ ] **Step 3: Implement** — every write under `begin_immediate`, writing its `task_event` rows and notifications as an ordinary move/assign does (`notify_locked`), so the author's bell says "assigned you to this task".
- [ ] **Step 4: Run** — PASS.
- [ ] **Step 5: Commit** `feat(tasks): a review task, locked to its draft`.

### Task 6: The changes view — routes and text

**Files:**
- Create: `src/admin/draft_changes_view.hpp`, `src/admin/draft_changes_view.cpp`, `resources/scss/_changes.scss`
- Modify: `src/admin/admin_routes.hpp` (paths and `may_open`), `src/admin/admin_shell.cpp` (dispatch), `resources/scss/_variables.scss`, `resources/scss/_contrast.scss`, `tests/js/test_contrast.mjs`, the main SCSS index
- Test: `tests/test_draft_changes_view.cpp`, `e2e/specs/draft-changes.spec.ts` (new), `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 3 `compare`, `live_payload`; Task 4 `find_submission`; `admin::find_unsaved` / `draft_db::find`.
- Produces: routes `/admin/pages/<slug>/changes`, `/changes/draft`, `/changes/submission/<n>` and the same under `robots/<id>`, `sponsors/<id>`, `events/<id>` (anything else under `/changes` the 404); `admin::changes_path(kind, id_or_slug, which)` where `which` is `mine | draft | submission n`; `admin::change_anchor(change id)`; colour roles `diff-removed`, `diff-added` (tints) with text pairs.
  - `…/changes`: the viewer's working copy if any, else the draft, compared with `live_payload` now; heading `Changes in your unsaved edits` or `Changes in the draft`.
  - `…/changes/draft`: the draft (404 with none); `…/changes/submission/<n>`: the stored `submitted` vs `live` (404 when absent), heading `Changes submitted <date> by <name>` (`ui::full_when`).
  - Same access as Preview. With nothing changed: `This draft changes nothing.`
  - Text layout per the spec's mockup A: a section box per changed section with tag, labelled fields, `<s>` / `<u>` runs with hidden "removed:" / "added:", `format_notes` as a list under the field, `Spacing changed`; folded unchanged sections through `ui::add_disclosure` (`N sections unchanged — Show`, its body the sections as they are). Each change an element with its `id` (anchor) and, when the view has a review task (Task 10 fills this; leave a hook `std::function<void(Wt::WContainerWidget*, const std::string& change_id)> comment_link`), the comment link.
- [ ] **Step 1: Failing unit tests** (`WTestEnvironment`, as `test_staff_section.cpp`): a page draft with one body word changed renders one `.changes-section` with `<s>fourth</s>` and `<u>third</u>` and the hidden words; an unchanged page renders `This draft changes nothing.`; a submission number that does not exist is the 404; a drafter without `draft_content` is the 404.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement**; roles and pairs in both palettes (contrast pairs for the run text on each tint, 4.5:1).
- [ ] **Step 4: Run** unit tests — PASS; add `e2e/specs/draft-changes.spec.ts` (a coach edits a body word, submits, opens `/changes/draft`: sees the struck and the added word; the folded line; a phone-width run at 390 does not scroll sideways) and an a11y-states entry "draft changes view" with the unchanged-sections disclosure opened; run both files alone — PASS. Add the new route to `no-sideways-scroll.spec.ts`'s list.
- [ ] **Step 5: Commit** `feat(admin): the changes view, text inline`.

### Task 7: The changes view — images and albums

**Files:**
- Modify: `src/admin/draft_changes_view.cpp`, `resources/scss/_changes.scss`
- Test: `tests/test_draft_changes_view.cpp`, `e2e/specs/draft-changes.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 3's `photo_change`, `album_changes`; `image_source` (`draft_images`, `withholding_images` for a drafter) and `ui::draw_asset_image` / `admin::picture_url`.
- Produces: cards per Global Constraints; Replaced side by side (`.changes-pair`, both halves at every width); the whole-album strip in `ui::add_scroll_region` named by its heading, changed tiles outlined per kind with a text label; the full-screen viewer `#changes-photo-dialog` (`ui::modal_dialog`, built in the view's constructor, refilled per photo; Before / After buttons in a Replaced card's viewer); without JavaScript each photo is a `ui::page_link` to the image. A key the image list lacks draws `This image was deleted`.
- [ ] **Step 1: Failing unit tests**: a robot draft with a replaced hero renders `.changes-pair` with both images and the alt text diff; an album with each card kind renders them in album order with the exact headings; the strip lists the final album with `data-change` on changed tiles; a drafter's view of a withheld key renders the stand-in on both sides and no alt text or caption; a deleted key renders `This image was deleted`.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** — PASS; extend `draft-changes.spec.ts` (an album change through the album editor, the cards visible, opening a Replaced photo full screen and switching to Before, Escape closes; at 390 px the pair is side by side and the strip scrolls in its region) and a11y-states entries "draft changes: album cards" and "draft changes: photo viewer open"; run alone — PASS.
- [ ] **Step 5: Commit** `feat(admin): album and image changes as cards`.

### Task 8: Ways in to the changes view

**Files:**
- Modify: `src/admin/draft_editor_frame.cpp` (banner "See changes"), `src/admin/draft_worklists.cpp` (drafts list "Changes" column), `src/admin/draft_publish.cpp` and the confirmation in the frame ("See all changes", new tab via `ui::mark_new_tab`)
- Test: `tests/test_draft_editor_frame.cpp`, `tests/test_draft_worklists.cpp`, `e2e/specs/draft-changes.spec.ts`

**Interfaces:**
- Consumes: Task 6's `changes_path`.
- Produces: `#draft-changes-link` in the banner (to `…/changes/draft`), `#draft-changes-<kind>-<id>` in the drafts list, `#publish-see-changes` in Publish's question (to `…/changes`, the viewer's pending copy included), all `ui::page_link`.
- [ ] Steps: failing tests for each id and href → implement → pass (unit and the spec's new case) → commit `feat(admin): see a draft's changes from the editor, the drafts list and Publish`.

### Task 9: Parents no longer draft

**Files:**
- Modify: `src/auth/role.hpp` (`may_hold_content_grant` → `may_hold_upload_grant` (student, mentor, parent) and `may_hold_draft_grant` (student, mentor)), `src/auth/user_db.cpp` (`set_person_grant` rules, `change_role`), `src/admin/account_manage.cpp` (a parent's Permissions block offers uploading only), the auth domain's migration, `docs/known-issues.md` if it names parents drafting
- Test: `tests/test_user_db.cpp`, `tests/test_account_manage.cpp`, `tests/test_auth_migration.cpp` (new)

**Interfaces:**
- Produces: the `auth` domain's migration to version 2: every parent with `content_drafter = 1` gets `content_drafter = 0` and `photo_uploader = 1`; their drafts and working copies are untouched. `set_person_grant` refuses drafting for a parent (as for any role outside the rule).
- [ ] Steps: failing tests (a parent's draft grant refused; Manage shows no drafting switch for a parent; the migration flips the flags and leaves a student's alone; the migration backup is written) → implement → pass → run `accounts.spec.ts` alone → commit `feat(accounts): drafting is a student's or mentor's grant`.

### Task 10: The review workflow

**Files:**
- Modify: `src/admin/draft_editor_frame.{hpp,cpp}` (Send back…, the sent-back banner), `src/admin/page_editor.cpp` and `src/admin/draft_item_editor.cpp` (Submit records the submission and the review; Publish / Discard / Delete close it), `src/admin/draft_publish_steps.cpp`, `src/admin/draft_worklists.cpp` (`Sent back` in the drafts list)
- Create: `src/admin/review_flow.hpp`, `src/admin/review_flow.cpp`
- Test: `tests/test_review_flow.cpp`, `e2e/specs/draft-review.spec.ts` (new), `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 4 (`save` with record, `set_sent_back`, `sent_back_of`, `submissions`), Task 5 (`submit_review`, `send_back_review`, `close_review`, `review_task_for`), Task 3 `live_payload`, `admin::subject_of`.
- Produces (`review_flow.hpp`), each re-checking the actor first and never throwing:
  ```cpp
  // After a successful Submit: records the submission (in save's transaction, through its record argument);
  // then, when the submitter lacks administer_site, submit_review with watchers = the submitter plus every account
  // holding administer_site and use_task_board. A review-task failure is logged and said in the editor's note; the
  // submit stands.
  void after_submit(const render_context&, entity_kind, long long id, long long submitter);
  // Coach only. Sets sent_back, send_back_review to the latest submission's submitter (a draft with no submission,
  // made before this shipped: the draft's saved_by, and the review task is made here), posts the note (if any) as a comment
  // by the coach. Refused (sentence) when there is no draft or no review task can be made.
  std::optional<std::string> send_back(const render_context&, entity_kind, long long id, const std::string& note);
  // Publish, Discard draft and Delete call this after their own write commits.
  void close(const render_context&, entity_kind, long long id, std::string_view reason);
  ```
  The frame: a `Send back…` button (`#send-back`, secondary) beside Publish… for `administer_site` while a draft exists and a non-coach has submitted it; its `ui::confirm_popup` (`send-back-confirm`, the note field `#send-back-note`); without JavaScript `ui::add_inline_confirmation` with the same ids. Banner `#sent-back-note`. Drafts list Status shows `Sent back`.
- [ ] **Step 1: Failing unit tests** — a student's submit makes one review task in Review and submission 1; a coach's submit makes submission 1 and no task; send back sets sent_back, moves the task, posts the note as a comment; a second student submit moves it back to Review and clears sent_back; publish archives it with `Published`; Review Focus 5: send back racing a publish (call `close` then `send_back`) leaves the task archived and `send_back` refused with `There is no draft to send back.`; a submit after the item was deleted makes no task.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** — PASS; `draft-review.spec.ts`: a student drafter edits a page and submits; the coach sees the task on the board in Review with the type; the coach opens the page editor, Send back… with a note; the student's bell says they were assigned; the banner says `Sent back by …`; the student submits again; the coach publishes; the task is archived. With and without JavaScript for Send back. a11y-states entries "send back question open" and "editor banner sent back". Run each file alone — PASS.
- [ ] **Step 5: Commit** `feat(drafts): review on the task board, and Send back`.

### Task 11: The board's side of a review task

**Files:**
- Modify: `src/tasks/board_view.cpp`, `resources/js/board_drag.js` (only if a lock attribute is needed), `src/tasks/task_editor.cpp`, `src/tasks/comment_thread.cpp`, `src/tasks/archive*.cpp` as found, the task page route (`tasks_routes.hpp`) for the prefill path
- Test: `tests/test_board_view.cpp`, `tests/test_task_editor.cpp`, `e2e/specs/draft-review.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 5 (`task_entry::review`, `review_locked`), Task 6 (`changes_path`, `change_anchor`), Task 3 change ids.
- Produces:
  - A review task's card carries `data-locked="review"`; a drop or a "⋯" move of it is answered by the board's existing refusal path with `This review moves with its draft.` (the server is the boundary: `move_task` refuses it); its "⋯" menu offers no moves.
  - The task page: Status select, Title, Description, assignees and Archive disabled or absent, with `This review moves with its draft.` beside Status; the description draws the link to the latest submission's view and `Only coaches and site drafters can open the changes.`; the comment box shows the team-wide note (Global Constraints).
  - Comment prefill: `/tasks/<id>/comment/<submission n>/<change id>` draws the task page with the comment box holding `> <quote>\n\n[See this change](<absolute changes url>#<anchor>)` and focused; a quote of a photo change names it by position only; anything else under `/comment/` is the 404, as is a task that is not a review. The changes view's comment hook (Task 6) links here.
- [ ] **Step 1: Failing tests** — a review card renders `data-locked`; a forged move is refused with the sentence and the card stays; the editor shows the lock sentence and no Archive; the prefill path fills the composer with the quote and link; a photo quote contains `Photo 6 of 12, replaced` and no caption text.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** — PASS; extend `draft-review.spec.ts` (drag a review card: refused, card in place; "Comment on this change" from the view lands on the task with the quote, posts it, and the comment's link opens the change's anchor in the submission's view); run `board-drag.spec.ts`, `tasks.spec.ts` and `draft-review.spec.ts` alone — PASS.
- [ ] **Step 5: Commit** `feat(tasks): a review task on the board, and commenting on a change`.

### Task 12: Docs

**Files:**
- Modify: `README.md` (the review workflow; parents' grants), `docs/known-issues.md` (anything the build learned; submissions are a record, not a use of images), `e2e` README if it lists specs.
- [ ] Steps: write, then run `ctest --test-dir build -j8` once (format gate) — PASS; commit `docs: draft changes and review`.
