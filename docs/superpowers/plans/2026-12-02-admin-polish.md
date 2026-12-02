# Admin Polish Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Handled inbox rows look handled and the inbox toggle keeps the scroll; the Manage popup's
buttons align; every remaining Save button knows when there is nothing to save; a contact message
has a "Reply by email" link.

**Architecture:** Four independent fixes. The Save buttons share one new helper header over the
existing `resources/js/form_dirty.js` (the page editor's mechanism), which the page editor is
migrated onto so there is one copy. The mailto builder is a pure function with unit tests.

**Tech Stack:** C++23, Wt 4.15, SCSS (roles + contrast gate), Catch2 (ctest), Playwright e2e.

**Spec:** `docs/superpowers/specs/2026-12-02-admin-polish-design.md`

## Global Constraints

- Build with `cmake --build build -j8` — never a bare `-j` (it OOMs the machine).
- Read `CLAUDE.md` first; its hazards and shared utilities bind every task (`ui::set_plain_text`,
  `ui::add_button`, `ui::in_session`, `ui::page_link`, status_region, no bare `WCheckBox`, no JSlot).
- Every colour is a role (`v.role(...)`); a colour on a fill is a contrast pair in both palettes plus
  `LIGHT_PAIRS` in `tests/js/test_contrast.mjs` (CLAUDE.md, `_variables.scss` entry).
- No class name of a button kind or family outside `button.cpp`; `ctest -R button_system` must pass.
- UI copy is American English (color, center).
- A control that appears only after a press or in a state goes into `e2e/specs/a11y-states.spec.ts`'s
  `states`; any scan in a spec uses `scanBothSchemes`.
- Every test added: delete the code it covers once and confirm it fails before trusting it.
- Exact copy: "Handled", "Unhandled", "Permissions", "Attendance editing", "Drafting content",
  "Uploading photos", "Yes", "No", "Included with drafting", "Allow", "Remove", "Saved ✓",
  "Reply by email", "Re: ", "Re: your message", "On <date>, <name> wrote:", "> […]".
- Commits end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

1. A sender's address or subject containing `?`, `&`, `#`, `%`, spaces, CR/LF or non-ASCII must not
   change the mailto's recipients or add headers — Task 2's injection tests.
2. A Save pressed with the form clean must not be possible with JavaScript, but must still work with
   JavaScript off (the server renders it enabled) — Task 4's no-JS test.
3. A failed save (version conflict, refusal) must leave the form dirty and the button enabled with
   its own label, never "Saved ✓" — Tasks 5 and 6 each test one refusal.
4. A form inside a popup (`<dialog>`) must not push a history guard or raise `beforeunload`
   (the quick look makes no history entry; the dialog asks its own question) — Task 4's test.
5. Typing a new comment on the task page must not enable the task's "Save changes" — Task 6's test.

---

### Task 1: Inbox — handled rows and an in-place view toggle

**Files:**
- Modify: `src/admin/inbox_view.cpp` (list screen, ~lines 98–160)
- Modify: `resources/scss/_admin.scss` (inbox section), `resources/scss/_variables.scss`,
  `resources/scss/_contrast.scss` if new pairs, `tests/js/test_contrast.mjs`
- Test: `e2e/specs/admin.spec.ts` (inbox describe), `e2e/specs/a11y-states.spec.ts`

**Interfaces:** Produces nothing other tasks use.

- [ ] **Step 1: Failing e2e tests** in the inbox describe of `admin.spec.ts`:
  - `handled rows are marked and muted`: with one handled and one unhandled `@example.invalid`
    message, on `/admin/inbox/all` the handled row's `tr` has class `inbox-row-handled`, its Status
    cell contains a `.inbox-status-handled` with text `Handled`; the unhandled row has no
    `inbox-row-handled` and its tag `.inbox-status-unhandled` reads `Unhandled`.
  - `the view toggle keeps the scroll`: at a viewport short enough to scroll, scroll to the toggle,
    click `#inbox-view-toggle`, and assert with `e2e/scroll-watch.ts` that no jump to the top
    happened and the URL is `/admin/inbox/all`; then back again to `/admin/inbox`.
- [ ] **Step 2: Run** `cd e2e && npx playwright test specs/admin.spec.ts -g "inbox"` — expect both FAIL.
- [ ] **Step 3: Implement.** Row: `row->addStyleClass("inbox-row-handled")` when handled. Status cell:
  a `ui::add_text` span with class `inbox-status inbox-status-handled|unhandled` holding the word.
  Toggle: keep `ui::page_link`, then `ui::in_session(toggle_view, path, "inbox-view-toggle")`.
  SCSS: handled row text `v.role(text-muted)`; the Unhandled tag a filled tag, the Handled tag a
  grey outlined/neutral tag; each fill/text combination a contrast pair in both palettes.
- [ ] **Step 4: a11y state** `inbox list with handled rows` (admin session, reach `/admin/inbox/all`
  with a handled message present, `present: ['.inbox-row-handled .inbox-status-handled']`).
- [ ] **Step 5: Run** the two tests, `npx playwright test specs/a11y-states.spec.ts -g inbox`,
  `ctest --test-dir build -R 'contrast|colour|button'` — all PASS.
- [ ] **Step 6: Commit** `feat(inbox): handled rows look handled, and the view toggle keeps the scroll`.

### Task 2: Reply by email

**Files:**
- Create: `src/contact/reply_mailto.hpp`, `src/contact/reply_mailto.cpp` (no Wt)
- Modify: `src/admin/inbox_view.cpp` (detail screen actions), `CMakeLists.txt` / test list
- Test: `tests/test_reply_mailto.cpp`, `e2e/specs/admin.spec.ts`

**Interfaces:**
- Produces: `std::string contact::reply_mailto(std::string_view email, std::string_view subject,
  std::string_view body, std::string_view received_text, std::string_view name)` — the full
  `mailto:` href; empty string when `email` is blank after trimming.
- Produces: `inline constexpr std::size_t contact::reply_quote_limit = 1500;` (characters of the
  original body quoted).

- [ ] **Step 1: Failing unit tests** `tests/test_reply_mailto.cpp`:
  - `plain address`: `reply_mailto("ana@example.org", "Hi", "Hello", "Dec 1, 2026", "Ana")` starts with
    `mailto:ana@example.org?subject=Re%3A%20Hi&body=` and the decoded body equals
    `"\r\nOn Dec 1, 2026, Ana wrote:\r\n> Hello\r\n"` (CRLF line breaks per RFC 6068, encoded `%0D%0A`).
  - `hostile address cannot add headers`: address `"a@b.org?bcc=x@evil.org"` and
    `"a@b.org&cc=x"` — the result contains exactly one `?`, and `%3F` / `%26` appear in the address
    part; no `bcc=` or `cc=` parameter name appears unencoded.
  - `address encoding`: everything outside RFC 3986 unreserved and `@` is percent-encoded
    (`"o'neil+tag@x.org"` → `o%27neil%2Btag@x.org`).
  - `empty subject`: subject `""` gives `subject=Re%3A%20your%20message`.
  - `subject with CR/LF`: `"a\r\nBcc: x"` is encoded (`%0D%0A`), never raw.
  - `multi-line quote`: body `"one\ntwo\r\nthree"` quotes as `> one`, `> two`, `> three`.
  - `truncation`: a 2000-character body quotes the first 1500 characters (counted as UTF-8 code
    points, never splitting one: test with a body of 1499 ASCII then `"é…"`) and ends `> […]`.
  - `blank email`: `"   "` returns `""`.
  - `non-ASCII`: name `"Zoë"` is UTF-8 percent-encoded (`Zo%C3%AB`).
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R reply_mailto` — FAIL (no target).
- [ ] **Step 3: Implement** `reply_mailto` (percent-encode every octet not in `A-Za-z0-9-._~` for
  subject/body; the same plus `@` kept for the address).
- [ ] **Step 4: Run** the unit tests — PASS.
- [ ] **Step 5: Failing e2e** `reply by email link`: on a message's page, a link named `Reply by email`
  (`#inbox-reply`) beside `#inbox-mark-handled`, href starting `mailto:` + the sender's encoded
  address and containing `subject=Re%3A%20`; pressing it does not change the Status (`#inbox-status`
  still `Unhandled`). The link is absent for a stored empty address (use a seeded/DB-inserted row if
  the form cannot produce one; skip that half with a comment if neither path exists).
- [ ] **Step 6: Implement** in `inbox_detail_screen::build()`: a `Wt::WAnchor` with
  `WLink(LinkType::Url, href)`, id `inbox-reply`, `ui::style_as_button(..., secondary)`, placed
  before the toggle in `actions`, text via `set_plain_text`; `received_text` is
  `display::long_date` of the received date in the team zone with the reader's formats. Not marked
  external, no `target`.
- [ ] **Step 7: Run** e2e + `ctest -R button_system` — PASS.
- [ ] **Step 8: Commit** `feat(inbox): Reply by email opens the coach's own mail app`.

### Task 3: The Manage popup on one grid

**Files:**
- Modify: `src/admin/account_manage.cpp` (`build_role`, `build_number`, `build_grant`,
  `build_content_grants`), `resources/scss/_admin.scss` (`.account-manage-*`)
- Modify: `src/widgets/button.hpp/.cpp` (one helper)
- Test: `e2e/specs/accounts.spec.ts`, `e2e/specs/a11y-states.spec.ts`, `tests/` button unit test if one exists

**Interfaces:**
- Produces: `void ui::set_button_label(Wt::WPushButton* button, std::string_view shown,
  std::string_view hidden_rest)` — visible `shown`, then a `.visually-hidden` span holding
  `" " + hidden_rest`, both HTML-encoded, XHTML text format; accessible name `shown + " " + hidden_rest`.

- [ ] **Step 1: Failing e2e** in `accounts.spec.ts`:
  - `Manage buttons share one column`: signed in as admin (who holds `edit_attendance` in the e2e
    setup, or grant it first), at 1280px, open Manage for a student (role, number, drafting, photos
    rows) and for a coach (role, attendance editing rows); in each, every `button` in
    `.account-manage-controls` has the same `boundingBox().x` (±1px).
  - `permission rows say Yes/No`: for a student with drafting granted, the drafting row's value
    `#content-drafter-state-<id>` is `Yes`, the photo row's is `Included with drafting` with no
    button; the drafting button's accessible name is `Remove drafting site content` and its visible
    text `Remove`. A heading `Permissions` (h3) precedes the permission rows.
  - Existing tests that look these buttons up by role and name keep passing unchanged.
- [ ] **Step 2: Run** them — FAIL.
- [ ] **Step 3: Implement.** Each control row: label element (a `WLabel` buddied for role/number,
  plain text for permission rows), value cell (`.account-manage-value`), action cell. The
  `.account-manage-controls` container is `display: grid; grid-template-columns: max-content 1fr auto`
  with rows `display: contents`; below 48rem one column, each row a stacked block. The `h3`
  "Permissions" spans all columns and is only drawn when at least one permission row is.
  Permission buttons use `ui::set_button_label(button, "Allow"|"Remove", "attendance editing"|
  "drafting site content"|"uploading photos")`. Ids unchanged (spec §2).
- [ ] **Step 4: a11y state** `Manage popup with every permission row` (admin, a student with no
  drafting: attendance number, drafting and photo rows visible).
- [ ] **Step 5: Run** accounts.spec, the new state, `no-sideways-scroll.spec.ts`, `ctest -R button_system` — PASS.
- [ ] **Step 6: Commit** `feat(accounts): the Manage popup on one grid, permissions as Yes/No`.

### Task 4: One helper for "nothing to save", and forms inside popups

**Files:**
- Create: `src/widgets/dirty_form.hpp` (header-only or with `.cpp`)
- Modify: `resources/js/form_dirty.js`, `src/admin/page_editor.cpp` (migrate onto the helper)
- Test: `e2e/specs/page-drafts.spec.ts` (existing tests must still pass), new tests in `admin.spec.ts`

**Interfaces:**
- Produces, in namespace `ui`:
  - `void track_dirty(Wt::WWebWidget* form, const std::string& form_id)` — sets the id and `data-dirty-form`.
  - `void follow_dirty(Wt::WPushButton* save, const std::string& form_id, std::string_view label,
    std::string_view focus_id, bool just_saved = false)` — `data-dirty-for`, `data-dirty-label=label`,
    `data-clean-label` = `"Saved ✓"` when `just_saved` else `label`, `data-clean-disabled="1"`,
    `data-dirty-focus=focus_id`.
  - `void mark_saved(Wt::WPushButton* save, const std::string& form_id)` — sets `data-clean-label`
    to `"Saved ✓"` and sends `window.ntrFormDirty&&window.ntrFormDirty.clean('<id>')`.
  - `void mark_changed(const std::string& form_id)` — sends `.mark('<id>')`.
  - `inline constexpr std::string_view saved_label = "Saved ✓";`
- form_dirty.js: a form inside a `<dialog>` follows labels and disabled state but never pushes the
  history guard, never triggers `beforeunload`, and never asks on a link (the dialog asks its own
  question). `anyDirty()` for those purposes skips such forms.

- [ ] **Step 1: Tests.** The page editor is this task's only user of the helper, so the existing
  dirty/"Saved ✓" tests in `page-drafts.spec.ts` are the regression net for the migration. Add `a form inside a popup pushes no history entry`:
  open the task quick look (board), type in the task's title, assert `history.length` unchanged and
  closing asks via the dialog, not the browser (this becomes true once Task 6 tracks the task form;
  mark it `test.fixme` here with a comment naming Task 6, and remove the fixme there).
- [ ] **Step 2: Implement** the header; replace page_editor's hand-written attributes and
  `doJavaScript` calls (`page_editor.cpp` ~1031–1097, 1241, 1249) with the helpers — the status
  element's `data-dirty-for`/`data-dirty-label` stays as is or gets a helper of its own if it repeats.
  Update form_dirty.js with the `<dialog>` rule (`form.closest('dialog')`).
- [ ] **Step 3: Run** `npx playwright test specs/page-drafts.spec.ts specs/task-quick-look.spec.ts` — PASS.
- [ ] **Step 4: Commit** `refactor(widgets): ui::track_dirty / follow_dirty / mark_saved over form_dirty.js`.

### Task 5: Admin editors' Save buttons

**Files:**
- Modify: `src/admin/robot_editor.cpp` (~332), `src/admin/sponsor_editor.cpp` (~336),
  `src/admin/event_editor.cpp` (~305), `src/admin/people_editor.cpp` (~559, ~652),
  `src/admin/media_editor.cpp` (~512, ~610)
- Test: `e2e/specs/admin.spec.ts`, `e2e/specs/sponsors.spec.ts`

**Interfaces:** Consumes Task 4's `ui::track_dirty`, `follow_dirty`, `mark_saved`, `mark_changed`.

Form ids: `robot-form`, `sponsor-form`, `event-form`, `staff-form-<index>`, `alumni-form-<index>`,
`asset-form-<key>` (the key passed through the same id-safe transform the existing `asset-save-<key>`
id uses), `item-form-<suffix>`. Focus target: the editor's status summary id.
A change made outside typing (an image picked in the picker, a checkbox Wt sets) calls `mark_changed`.

- [ ] **Step 1: Failing e2e** in `admin.spec.ts` (one per editor kind, robot shown; repeat the shape for
  sponsor, event, a staff row, a media row):
  - `robot Save is disabled until something changes`: open a robot's editor; `#save-robot` is
    disabled with text `Save`; type in a field → enabled; press → text `Saved ✓`, disabled; type → `Save`, enabled.
  - `a refused robot save stays dirty`: cause one refusal the editor already reports (e.g. empty
    required name) → button still enabled, text `Save`.
  - `with JavaScript off the robot Save is enabled` (`javaScriptEnabled: false` context): `#save-robot` enabled.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement** per editor: `track_dirty` on the form container, `follow_dirty` on Save,
  `mark_saved` only on the success path, `mark_changed` where the picker or a programmatic set changes a field.
- [ ] **Step 4: Run** `admin.spec.ts`, `sponsors.spec.ts`, `a11y.spec.ts`, `ctest -R button_system` — PASS.
- [ ] **Step 5: Commit** `feat(admin): Save in every editor knows when there is nothing to save`.

### Task 6: Task board and Manage's Save buttons

**Files:**
- Modify: `src/tasks/task_editor.cpp` (~410, the save bar), `src/tasks/settings_view.cpp` (~382, ~572),
  `src/tasks/comment_thread.cpp` (~473 "Save edit"; the new-comment composer gets `data-dirty-ignore`),
  `src/admin/account_manage.cpp` (~405 "Save number")
- Test: `e2e/specs/tasks.spec.ts`, `e2e/specs/task-quick-look.spec.ts`, `e2e/specs/accounts.spec.ts`

**Interfaces:** Consumes Task 4's helpers. Form ids: `task-form`, `tasks-settings-permissions`,
`type-form`, `comment-edit-<id>`, `attendance-number-form-<user id>`. The task page's Status select
(which moves at once) and the assignee picker's chips that save at once, if any, get `data-dirty-ignore`
only if they save immediately; assignees saved by "Save changes" stay inside the form.

- [ ] **Step 1: Failing e2e:**
  - `tasks.spec.ts` `Save changes is disabled until a field changes` (same shape as Task 5), plus
    `typing a comment does not enable Save changes`, plus `changing Status does not enable Save changes`.
  - `tasks.spec.ts` `Save permissions` and `Save type` follow the same shape; `Save edit` on a comment too.
  - `accounts.spec.ts` `Save number is disabled until the number changes`.
  - Remove Task 4's `test.fixme` on the popup history test and make it pass.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement** as Task 5. The task editor's `has_unsaved_work()` (quick look close) is
  unchanged; the browser's dialog dirty mark and form_dirty's are independent.
- [ ] **Step 4: Run** `tasks.spec.ts`, `task-quick-look.spec.ts`, `accounts.spec.ts`, `board-drag.spec.ts` — PASS.
- [ ] **Step 5: Commit** `feat(tasks): Save on the task page, board settings, comments and attendance numbers follows the form`.

### Task 7: Docs and the full gate

**Files:** `CLAUDE.md` (Shared utilities: add `src/widgets/dirty_form.hpp` as the thirtieth header,
replacing the "A new editor that keeps unsaved typing uses it" sentence's pointer; the inbox and
Manage notes in the sub-project paragraphs), `docs/known-issues.md` (the popup no-guard rule; mailto
length limit), `README.md` only if it lists editor behaviour.

- [ ] **Step 1:** Write the docs.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -j8` and `cd e2e && npm test` —
  ctest 100%, e2e exit 0 (report any flaky test by name).
- [ ] **Step 3: Commit** `docs: admin polish`.
