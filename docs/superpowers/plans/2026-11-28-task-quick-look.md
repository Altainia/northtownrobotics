# Task quick look Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A plain click on a board card's title opens the whole task page, fully editable, in a popup on the board; closing it redraws the board with focus back on the card.

**Architecture:** `task_editor` gains a host mode (`page` | `popup`). The board's one `ui::modal_dialog` (now built for every viewer) holds a `task_editor` in popup mode, refilled per open. The browser marks the popup dirty on typing; the server marks it clean after an editor write when nothing is unsaved. `dialog.js` learns nested dialogs (the archive confirmation over the quick look).

**Tech Stack:** C++23, Wt 4.15, Catch2 with `Wt::Test::WTestEnvironment`, Playwright + axe-core, SCSS.

**Spec:** `docs/superpowers/specs/2026-11-28-task-quick-look-design.md`

## Global Constraints

- Without JavaScript nothing changes: the card title stays `ui::page_link(task_path(id))`.
- No history entry: no `setInternalPath`, no pushState for opening or closing the quick look.
- One `ui::modal_dialog` on the board, built in the constructor, never rebuilt; content refilled through a fresh container.
- Every press runs `m_check()` first and returns at once on nullopt, with nothing app-level after.
- Links to the site's own pages inside the quick look open in a new tab, marked exactly as off-site links are: `target="_blank"`, `rel="noopener noreferrer"`, `.external-link`, the `external-link` icon, hidden " (opens in a new tab)", tooltip "Opens in a new tab".
- New copy: announcement `"<title> was archived."`; vanished task `"<title> is no longer on the board."`; link text `"Open full page"`.
- American spelling in UI copy. `ui::set_plain_text` for every person-typed string. No bare `WCheckBox`, no `title` attribute, no JSlot.
- Build with `cmake --build build -j8` (never bare `-j`).
- Every new axe scan through `scanBothSchemes`; every state reached only by a click goes in `a11y-states.spec.ts`.

## Review Focus

1. **A task changed by someone else while the quick look is open** — the popup's Save shows the "What changed / Theirs / Yours" panel as the page does, and after close the board's Move is not stale. Test in Task 5.
2. **Typing then pressing Escape before the field blurs** — must ask "Discard what you've entered?" (the browser marked it dirty; nothing server-side cleaned it). Test in Task 6.
3. **The sign-in ending while the popup is open** — the next press inside it goes to `/members`; no crash from the board rebuilding a retired screen. Test in Task 5.
4. **A viewer who may view but not edit or create** — the quick look opens, read-only controls, no Save bar. Test in Task 5.
5. **Opening a second quick look after closing the first** (or a New task after a quick look) — the dialog title, wide class and content belong to the new use only. Test in Task 5.

---

### Task 0: Branch and commit the design

- [ ] **Step 1:** `git switch -c feat/task-quick-look`
- [ ] **Step 2:** Commit `docs/future-work.md` (the dropped sign-in entry) and the spec:

```bash
git add docs/future-work.md docs/superpowers/specs/2026-11-28-task-quick-look-design.md docs/superpowers/plans/2026-11-28-task-quick-look.md
git commit -m "docs: the task quick look design and plan; drop the members-only sign-in entry"
```

---

### Task 1: Own-site links that open in a new tab

**Files:**
- Modify: `src/links.hpp` (+ its `.cpp` if it has one), `src/widgets/external_links.{hpp,cpp}`
- Test: `tests/test_links.cpp` (or wherever `is_external` is tested), `tests/test_external_links.cpp`

**Interfaces:**
- Produces:
  - `bool links::is_own_page(std::string_view url, std::string_view site_url)` — true when not `is_external`, not empty, not fragment-only (`#…`), and either has no scheme or the scheme is `http`/`https` (any case). `mailto:`, `tel:`, `javascript:` → false.
  - `enum class ui::own_links { same_tab, new_tab };`
  - `std::string ui::render_markdown(std::string_view markdown, std::string_view site_url, own_links own = own_links::same_tab)` — with `new_tab`, every `<a>` whose href `is_own_page` is marked exactly as an external one.
  - `void ui::mark_new_tab(Wt::WAnchor* anchor, const std::string& text)` — sets text (plain) and marks unconditionally; shares the marking code with `mark_external` (one private helper, never a copy).

- [ ] **Step 1: Failing tests.**
  - `is_own_page`: `"/tasks/3"` true; `"tasks/3"` true; `"https://northtownrobotics.com/tasks/3"` (site URL `https://northtownrobotics.com`) true; `"HTTPS://northtownrobotics.com/"` true; `"https://evil.org/"` false; `"#x"` false; `"mailto:a@b.c"` false; `""` false; `"//evil.org/x"` false.
  - `render_markdown("[t](/tasks/3)", site, own_links::new_tab)` contains `target="_blank"`, `rel="noopener noreferrer"`, `class="external-link"` and `(opens in a new tab)`; the same with `same_tab` (default) contains none of them; `[m](mailto:a@b.c)` with `new_tab` contains no `target`.
  - `mark_new_tab(anchor, "Open full page")` on a `ui::page_link("/tasks/3")` anchor: rendered HTML has `target="_blank"`, the `external-link` class and the hidden text; text is escaped (`"<b>"` renders as `&lt;b&gt;`).
- [ ] **Step 2:** `cmake --build build -j8 && ctest --test-dir build -R "external|links" --output-on-failure` — FAIL (undefined).
- [ ] **Step 3:** Implement. `render_markdown`'s existing anchor walk takes a predicate: `is_external(href)` or, with `new_tab`, `is_external(href) || is_own_page(href)`.
- [ ] **Step 4:** Same command — PASS; run the whole `ctest` once (render_markdown has many callers).
- [ ] **Step 5:** Commit `feat(links): own-site links that open in a new tab`.

---

### Task 2: The wide dialog

**Files:**
- Modify: `src/widgets/modal_dialog.{hpp,cpp}`, `resources/scss/_dialog.scss`
- Test: `tests/test_modal_dialog.cpp`

**Interfaces:**
- Produces: `void ui::modal_dialog::set_wide(bool wide)` — toggles the class `modal-dialog-wide` on the `<dialog>`; a caller sets it per use (New task sets false, the quick look true).

- [ ] **Step 1: Failing test** `"set_wide adds and removes modal-dialog-wide"`: render after `set_wide(true)` contains `modal-dialog-wide`; after `set_wide(false)` does not.
- [ ] **Step 2:** `ctest --test-dir build -R modal_dialog` — FAIL.
- [ ] **Step 3:** Implement; in `_dialog.scss`, `.modal-dialog-wide { width: min(72rem, calc(100% - 2 * #{v.$space-md})); }` above the existing `max-width: v.$bp-mobile` block so a phone still fills the viewport. Inside it, the task page's two-column rule (`_tasks.scss:659-667`, `.task-page-columns`, `@media (min-width: 64rem)`) must key on the dialog's width, not the viewport: give `.modal-dialog-wide .modal-dialog-body` `container-type: inline-size`, and add `@container (min-width: 64rem)` for `.modal-dialog-wide .task-page-columns` with the same two-column rule, while the viewport `@media` rule is scoped to `:not(.modal-dialog-wide) >` page use (or the shared rule factored into a mixin used by both). The sticky save bar sticks within the dialog's scrolling body (`position: sticky; bottom: 0` already; check the scrolling ancestor is `.modal-dialog-body`).
- [ ] **Step 4:** PASS; `ctest` whole (contrast and raw-colour gates).
- [ ] **Step 5:** Commit `feat(dialog): a wide variant`.

---

### Task 3: The editor reports unsaved work and its writes

**Files:**
- Modify: `src/tasks/comment_thread.{hpp,cpp}`, `src/tasks/task_editor.{hpp,cpp}`, `src/tasks/task_details_panel.cpp`, `src/tasks/task_header.cpp`
- Test: `tests/test_task_comments.cpp`, `tests/test_task_editor.cpp`

**Interfaces:**
- Produces:
  - `bool comment_thread::has_draft() const` — the new-comment body is not blank (`text::is_blank`), or an edit is open (`m_editing_id`) whose text differs from the stored body, or a file has been chosen (`m_attachment_upload->changed()` sets `m_file_chosen`; cleared on upload finish, refusal and rebuild).
  - `Wt::Signal<>& comment_thread::settled()` — emitted at the end of `post`, `perform_edit`, the edit's Cancel, `perform_delete`, `handle_attachment_uploaded` (success or refusal), never after an `m_check()` nullopt return.
  - `bool task_editor::has_unsaved_work() const` — `!unsaved_fields().empty() || (m_feed && m_feed->has_draft())`.
  - `Wt::Signal<>& task_editor::settled()` — emitted at the end of `save`, `discard`, `change_status`, `perform_add_blocker`, `perform_remove_blocker`, `toggle_watch`, `toggle_archive`, and forwarded from `m_feed->settled()` (reconnected when `rebuild()` replaces the feed); never after a nullopt return.
  - Test seams: `void comment_thread::set_body_for_test(const std::string&)` if none exists.

- [ ] **Step 1: Failing tests** (test_task_editor.cpp):
  - `"a fresh editor has no unsaved work"`.
  - `"a typed title is unsaved work until it is saved"`: `set_title_for_test("New")` → true; `save_for_test()` → false; `settled()` fired once.
  - `"a half-typed comment is unsaved work across a title save"`: type a comment body, set a title, `save_for_test()` → `has_unsaved_work()` still true.
  - `"a status change alone settles clean"`: `set_status_for_test(status::doing)` → settled fired, `has_unsaved_work()` false.
  - `"settled does not fire when the sign-in has ended"`: actor check returning nullopt (`actor_check_fixture.hpp`), `save_for_test()` → no emission.
  - test_task_comments.cpp: `"has_draft follows the new-comment box"`: blank → false; `"  "` → false; `"hi"` → true; after posting → false and settled fired.
- [ ] **Step 2:** `ctest --test-dir build -R "task_editor|task_comments" --output-on-failure` — FAIL.
- [ ] **Step 3:** Implement as the Interfaces say. Delete each emission in turn and confirm its test fails (CLAUDE.md: a test must be seen to fail).
- [ ] **Step 4:** PASS.
- [ ] **Step 5:** Commit `feat(tasks): the editor reports unsaved work and settles after each write`.

---

### Task 4: The editor's popup mode

**Files:**
- Modify: `src/tasks/task_editor.{hpp,cpp}`, `src/tasks/task_header.cpp`, `src/tasks/task_details_panel.cpp`, `src/tasks/comment_thread.{hpp,cpp}`
- Test: `tests/test_task_editor.cpp`

**Interfaces:**
- Consumes: `ui::mark_new_tab`, `ui::render_markdown(…, own_links)` (Task 1).
- Produces:
  - `enum class tasks::editor_host { page, popup };`
  - `struct tasks::popup_host { std::function<void(const std::string&)> title_changed; std::function<void()> archived; };`
  - The `task_editor` constructor gains two trailing defaulted parameters: `editor_host host = editor_host::page, popup_host hooks = {}`. Every existing call site compiles unchanged.
  - `Wt::WFormWidget* task_editor::first_control() const` — Title when editable, else the first enabled control (for the host's initial focus).

Popup mode differs from page mode in exactly these ways:
1. `build_header` draws no breadcrumb and no `h1` (`m_heading`, `m_crumb_title` stay null; every use null-checks); it adds an "Open full page" anchor, `ui::page_link(task_path(id))` + `ui::mark_new_tab`, id `task-open-full-page`, in the head beside the meta line.
2. The "Activity" and "What changed" headings are `h3` (under the dialog's `h2`).
3. Every own-site anchor the editor or its comment thread builds (blocker rows, any other `page_link` inside) gets `ui::mark_new_tab`; the description preview and comment bodies render with `own_links::new_tab`. `comment_thread` takes the mode through its constructor (trailing default `ui::own_links::same_tab`).
4. A successful title save calls `hooks.title_changed(new_title)` instead of setting the heading.
5. `toggle_archive`'s archive-success branch closes its own archive dialog, then calls `hooks.archived()` and returns, instead of `rebuild()`. (The no-JS `archive_task_page` in `archive_form.cpp` is untouched.)

- [ ] **Step 1: Failing tests:**
  - `"popup mode draws no h1 and no breadcrumb"`: rendered HTML has no `<h1` and no `task-breadcrumb`; page mode (unchanged test) still has both.
  - `"popup mode offers Open full page in a new tab"`: an anchor with id `task-open-full-page`, href ending `/tasks/<id>`, `target="_blank"`, no `wtd=`.
  - `"popup mode's blocker links open in a new tab"`: with one blocker, its row's anchor has `target="_blank"`; page mode's does not.
  - `"popup mode's Activity heading is h3"`.
  - `"a title save in popup mode tells the host"`: hooks.title_changed receives `"Renamed"`.
  - `"archiving in popup mode tells the host and does not rebuild"`: `open_archive_for_test(); press_archive_for_test();` → `archived` called once, the task is archived in the db.
- [ ] **Step 2:** `ctest --test-dir build -R task_editor` — FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** PASS; whole `ctest`.
- [ ] **Step 5:** Commit `feat(tasks): the task editor's popup mode`.

---

### Task 5: The board opens the quick look

**Files:**
- Modify: `src/tasks/board_view.{hpp,cpp}`, `src/tasks/board_view.hpp`'s `board_options`, `src/tasks/tasks_shell.cpp`
- Test: `tests/test_board_view.cpp`

**Interfaces:**
- Consumes: `task_editor(…, editor_host::popup, popup_host{…})`, `task_editor::settled()`, `has_unsaved_work()`, `first_control()` (Tasks 3–4); `modal_dialog::set_wide` (Task 2).
- Produces:
  - `board_options` gains `std::filesystem::path media_dir; std::string site_url;` — `tasks_shell.cpp` fills them from `ctx` as it does for the task page; the zone and formats are already there.
  - `void board_view::open_quick_look(long long task_id)` (private) and test seams `void open_quick_look_for_test(long long)`, `task_editor* quick_look_for_test() const`, `std::string dialog_title_for_test() const`, `void close_dialog_for_test()`.

Behaviour:
- The dialog is built for every viewer and renamed `board-dialog` (it is no longer only New task's): update `src/tasks/board_view.cpp`, `e2e/task-board.ts`, `e2e/specs/a11y-states.spec.ts` and `e2e/specs/tasks.spec.ts`, which name `new-task-dialog`.
- `build_card`: after the title anchor, `ui::in_place(title)` and `title->clicked().connect(...)`, ignoring a click whose `modifiers()` is non-empty, calling `open_quick_look(task.id)`. Only when the session runs scripts (inside the existing scripted path; without JS the anchor is untouched).
- `open_quick_look`: `m_check()` (nullopt → return); adopt capabilities; derive permissions fresh; `find_task` — missing or archived → `rebuild()` and `m_status.announce("<title> is no longer on the board.")`, return. Else `set_title(title)`, `set_wide(true)`, clear content, a fresh holder, `task_editor` in popup mode with hooks `{title_changed: set_title, archived: [..]{ m_archived_title = title; m_dialog->close(); }}`, connect `settled()` → `if(!editor->has_unsaved_work()) m_dialog->mark_clean();`, `on_next_close(...)`, `open()`, `first_control()->setFocus()`.
- `on_next_close` for a quick look: **retire** the editor (move the holder out of the dialog's content into a `std::unique_ptr<Wt::WWidget> m_retired_editor`, released at the start of the next `open_quick_look` / `open_new_task` or in a zero-delay `Wt::WTimer::singleShot`) — never destroy it while its handler may be on the stack; `rebuild()`; if `m_archived_title` is set, `announce("<title> was archived.")` and `return_focus_to(*m_new_task_button)` when there is one, else the status region's summary; otherwise `return_focus_to` the card's title anchor in its new place (keep a `std::map<long long, Wt::WAnchor*> m_card_titles`, rebuilt with the cards).
- `open_new_task` sets `set_wide(false)` and `set_title("New task")` as it does now.

- [ ] **Step 1: Failing tests:**
  - `"a viewer who may not create tasks can open a quick look"`: board for a member without `create_tasks`; `open_quick_look_for_test(id)` → `dialog_open_for_test()` true, `quick_look_for_test()` non-null and has no Save control for a viewer who cannot edit (Review Focus 4).
  - `"the quick look's title is the task's"`: `dialog_title_for_test() == "Fix the intake"`.
  - `"a status change in the quick look then a board Move is not stale"`: change status in the editor to `doing`, `close_dialog_for_test()`, `move_for_test(id, status::done)` → `live_message()` is `"<title> moved to Done."` (Review Focus 1, second half).
  - `"a save after someone else's edit shows What changed in the quick look"`: open, change title through `task_db` directly, `set_title_for_test`, `save_for_test` → `has_conflict_detail()` (Review Focus 1).
  - `"archiving from the quick look closes it and the card leaves the board"`: → dialog closed, no card for id, `live_message()` `"<title> was archived."`.
  - `"a task archived before the click does not open"`: archive through `task_db`, then `open_quick_look_for_test` → dialog closed, `live_message()` `"<title> is no longer on the board."`.
  - `"a quick look after the sign-in ended opens nothing"`: actor check nullopt → dialog closed, no crash (Review Focus 3).
  - `"New task after a quick look is not wide and titled New task"` (Review Focus 5), and `"a second quick look shows only the second task"`.
- [ ] **Step 2:** `ctest --test-dir build -R board_view` — FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** PASS; whole `ctest`.
- [ ] **Step 5:** Commit `feat(tasks): open a task in a quick look from the board`.

---

### Task 6: Nested dialogs in the browser, and the e2e and axe gates

**Files:**
- Modify: `resources/js/dialog.js`
- Create: `e2e/specs/task-quick-look.spec.ts`
- Modify: `e2e/specs/a11y-states.spec.ts`, `e2e/specs/no-sideways-scroll.spec.ts`

`dialog.js` changes (in `bind`): every listener ignores an event whose `event.target.closest('dialog') !== dialog` — `noteWork`, `focusin`, the capture-phase Escape `keydown`, `cancel`. For the capture-phase Escape this means the outer dialog lets the inner one's Escape through untouched. The pointer listeners already require `event.target === dialog`.

- [ ] **Step 1: Failing e2e tests** (every one after a `page.goto('/tasks')`, as a coach, on a task the test creates):
  - `"a plain click on a card title opens its quick look"`: the dialog is visible with heading = the title; URL still ends `/tasks`.
  - `"changing the status and closing moves the card, focus on its title"`: choose Doing in the popup, press Close (no discard question), the card is in Doing, `document.activeElement` is its title link.
  - `"a saved title renames the popup and the card"`.
  - `"Escape straight after typing asks to discard"` (Review Focus 2): type in the description, press Escape without leaving the field → `#board-dialog-confirm` visible.
  - `"Escape after only a status change closes"`.
  - `"a half-typed comment survives a title save"`: type a comment, save a title, Escape → confirm visible.
  - `"the archive confirmation opens over the quick look and Escape closes only it"`: open "⋯" → "Archive this task…", type a reason, Escape → archive dialog shows its own confirm or closes per its own state; the quick look stays open.
  - `"Open full page opens a new tab and leaves the popup"`: `context.waitForEvent('page')`, the new page's URL ends `/tasks/<id>`, the original's dialog still open.
  - `"Ctrl-click on a card title opens the task in a new tab"`.
  - `"without JavaScript the title goes to the task page"` (`javaScriptEnabled: false`).
- [ ] **Step 2:** `cd e2e && npx playwright test specs/task-quick-look.spec.ts` — FAIL on the nested-dialog tests (the others may already pass from Task 5; that is fine).
- [ ] **Step 3:** Implement the `dialog.js` change. Add `a11y-states.spec.ts` entries `"task quick look open"` (`present: ['#board-dialog', '#board-dialog-title']`) and `"task quick look with the archive confirmation"` (`present: ['#archive-dialog']`), and the quick look open at 390 and 1280 in `no-sideways-scroll.spec.ts`.
- [ ] **Step 4:** `cd e2e && npm test` — the whole suite PASS (other popups' behaviour unchanged).
- [ ] **Step 5:** Commit `feat(dialog): a popup inside a popup; e2e and axe for the quick look`.

---

### Task 7: Documentation

**Files:** `docs/future-work.md`, `CLAUDE.md`, `README.md`, `docs/known-issues.md`

- [ ] **Step 1:** Remove "A task's quick look from the board" from `docs/future-work.md`.
- [ ] **Step 2:** CLAUDE.md: add the spec to "Read before changing anything"; one sentence in the layout overhaul paragraph (a card title's plain click opens the task in a popup, `task_editor`'s popup mode; links inside open in a new tab; no history entry); add `ui::mark_new_tab` / `own_links` to the `external_links.hpp` utility paragraph and `set_wide` / nested dialogs to the `modal_dialog` paragraph.
- [ ] **Step 3:** README's task board section: the quick look.
- [ ] **Step 4:** `docs/known-issues.md`, under the layout overhaul: the browser-dirties / server-cleans split (and that a field typed back to its saved value is clean only at the next write); nested dialogs in `dialog.js`; the deliberate absence of a history entry.
- [ ] **Step 5:** Commit `docs: the task quick look`.
