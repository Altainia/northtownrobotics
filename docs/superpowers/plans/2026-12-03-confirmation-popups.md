# Confirmations as popups Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Every "are you sure?" is one shared popup (stacking over other popups), a change undone is
no change in every form and popup, and leaving a page with unsaved typing asks in the site's popup.

**Architecture:** A `ui::confirm_popup` widget on `ui::modal_dialog` renders a confirmation (question,
explanation, safe button focused first, action button, optional must-type field) and, without
JavaScript, the same content in place through `ui::add_inline_confirmation`. `modal_dialog`'s discard
strip becomes a nested `<dialog>`. `form_dirty.js` and `dialog.js` judge dirtiness by comparing field
values with a recorded baseline, OR-ed with the server's own marks. The leave guards open a page-level
`<dialog>` built once by the site shell.

**Tech Stack:** C++23, Wt 4.15, vanilla JS, SCSS, Catch2, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-03-confirmation-popups-design.md`

## Global Constraints

- Build `cmake --build build -j8`; JS/SCSS also `--target copy_resources`; `touch` a restored file before rebuilding.
- Each new test must fail when the code it covers is removed.
- Wt cannot create `<dialog>` in an Ajax update: every `<dialog>` is built on its screen's full render and refilled, never rebuilt.
- No `Wt::JSlot`; client behaviour by `data-*` attributes and a required script.
- Buttons through `ui::add_button` (`destructive` for an action that loses something and for the button opening its question); text through `ui_text`; American spelling.
- Without JavaScript every confirmation stays on the page (or its own page), with the same ids, words and buttons.
- The safe button is first and focused: "Cancel", "Keep", "Keep changes" or "Keep editing".
- The close question stays "Discard what you've entered?" with "Keep editing" / "Discard".
- The task page's in-place undo: button "Revert changes…", question "Revert your changes to <fields>?", buttons "Keep changes" / "Revert changes".
- Account deletion: "Type <username> to confirm."; match exact, case-sensitive, surrounding spaces ignored; the server re-checks.
- Server-made changes (`ui::mark_restored`, `mark_changed`) stay dirty until a save or a discard: dirty = server mark OR value differs.
- Every new state gets an `e2e/specs/a11y-states.spec.ts` entry, scanned in both palettes.

## Review Focus

1. A confirmation popup opened from inside another popup: Escape closes only the top one, focus returns to the opener inside the lower popup, and the lower popup stays open.
2. A double click or Enter on the button that opens a confirmation never performs the action (the safe button has focus).
3. A field typed and erased, then a second field changed and changed back, leaves Save disabled and the status "No unsaved changes" — and a restored unsaved copy stays dirty with nothing typed.
4. A same-tab link pressed while dirty, answered Keep editing, leaves the page, its scroll and its typing untouched; answered Discard, follows the link exactly once (Wt's own internal-path link included).
5. Account delete: a username differing only in case or with inner spaces is refused, by the browser and by the server (a forged post).

---

### Task 1: `ui::confirm_popup` and `ui::add_inline_confirmation`

**Files:**
- Create: `src/widgets/confirm_popup.hpp`, `src/widgets/confirm_popup.cpp`, `resources/js/confirm.js`
- Modify: `CMakeLists.txt` (source list), `resources/scss/_dialog.scss`
- Test: `tests/test_confirm_popup.cpp` (add to `tests/CMakeLists.txt`)

**Interfaces:**
- Produces:
```cpp
namespace ui {
struct confirmation {
	std::string question;                 // the popup's heading
	std::string explanation;              // one or two sentences
	std::string safe_label;               // "Cancel", "Keep", "Keep changes", "Keep editing"
	std::string action_label;             // "Delete account"
	button_kind action_kind{button_kind::destructive};
	std::string id;                       // DOM ids: <id>-safe, <id>-action, <id>-typed
	std::optional<std::string> must_type; // exact text the person types to enable the action
	std::function<void(const std::string& typed)> on_confirm;
	std::function<void()> on_cancel;      // optional
};
// A <dialog> built with its screen; ask() refills and opens it over whatever is open.
class confirm_popup: public Wt::WContainerWidget {
public:
	explicit confirm_popup(const std::string& dialog_id);
	void ask(confirmation c, const Wt::WWidget& opener);
	void close();
	bool is_open() const;
};
// The same content in place, for a page without JavaScript (same ids).
Wt::WContainerWidget* add_inline_confirmation(Wt::WContainerWidget* parent, confirmation c);
// Trimmed equality used by both forms' server-side check.
bool typed_matches(std::string_view typed, std::string_view expected);
}
```

- [ ] **Step 1: Write failing tests** in `tests/test_confirm_popup.cpp`: `"ask fills the question, explanation and both buttons, safe first"` (ids `<id>-safe` before `<id>-action` in child order; heading text = question); `"the safe button closes without calling on_confirm and calls on_cancel"`; `"the action calls on_confirm and closes"`; `"with must_type the action refuses a mismatch on the server"` (emit the action's click with the typed field "Alice" for expected "alice" → on_confirm not called, a sentence `"Type alice to confirm."` shown); `"typed_matches trims surrounding spaces only"` (`" alice "`→true, `"Alice"`→false, `"al ice"`→false); `"add_inline_confirmation renders the same ids"`.
- [ ] **Step 2: Run** `cmake --build build -j8 --target test_confirm_popup` — FAIL (missing header).
- [ ] **Step 3: Implement.** `confirm_popup` owns a `modal_dialog` (title = question); `ask` refills its content through a fresh `div`, sets `return_focus_to(opener)`, opens, and focuses `<id>-safe`. The must-type input carries `data-confirm-must="<text>"` and the action `data-confirm-action`; `resources/js/confirm.js` (required by the widget) disables the action until the trimmed value equals the attribute, on `input`. The server checks `typed_matches` on the press regardless.
- [ ] **Step 4: Run** the test binary — PASS.
- [ ] **Step 5: Commit** `feat(ui): one confirmation popup, stacking, with an in-place form without JavaScript`.

### Task 2: The close question as a popup over the popup

**Files:**
- Modify: `src/widgets/modal_dialog.cpp` (the strip ~:62-82), `resources/js/dialog.js` (strip show/hide ~:250-320), `resources/scss/_dialog.scss`
- Test: `tests/test_modal_dialog.cpp` (or the existing dialog test file), `e2e/specs/` the spec that covers the strip today (grep `-confirm-q`)

**Interfaces:**
- Produces: the question is a `<dialog id="<id>-confirm">` (was a `div`), still with `<id>-confirm-q`, `<id>-keep` (focused) and `<id>-discard`; `dialog.js` opens it with `showModal()` over the popup; Keep editing closes only it and refocuses where focus was; Discard closes both.

- [ ] **Step 1: Write failing tests**: unit `"the close question is its own dialog element"` (`<id>-confirm` html tag `dialog`); e2e "typing in New task then Escape opens the question as a second open dialog; Keep editing leaves New task open with the typing; Discard closes both" (assert two `dialog[open]` then one then zero).
- [ ] **Step 2: Run** them — FAIL.
- [ ] **Step 3: Implement** the nested `<dialog>` and the script changes; the innermost-dialog rule (`mine()`) already routes its Escape.
- [ ] **Step 4: Run** the unit test, the e2e, `task-quick-look.spec.ts`, `attendance*.spec.ts` — PASS.
- [ ] **Step 5: Update** the existing a11y states naming the strip; run `a11y-states.spec.ts` — PASS.
- [ ] **Step 6: Commit** `feat(dialog): "Discard what you've entered?" opens over the popup`.

### Task 3: A change undone is no change

**Files:**
- Modify: `resources/js/form_dirty.js`, `resources/js/dialog.js` (its `ntrDirty` marking ~:95-105), `src/widgets/dirty_form.hpp` (only if a helper must change), `src/tasks/task_editor.cpp` (`refresh_unsaved` ~:471-496, the status line)
- Test: `e2e/specs/` — task page (`tasks.spec.ts`), page editor (`page-drafts.spec.ts`), New task popup (`tasks.spec.ts`)

**Interfaces:**
- Produces: `form_dirty.js` records each control's baseline value (text value, checked, selected options) when a form is bound and on every `clean`/`settle`/`mark_saved`; a form is dirty when the server marked it (`mark`, `mark_changed`, `mark_restored`) or any control's value differs from its baseline. `dialog.js` records its baseline on open and judges `ntrDirty` the same way. The task page's status line follows `ui::follow_dirty_label` with "No unsaved changes." / "Unsaved changes." and the server may refine the dirty words ("Unsaved changes: Title and End.").

- [ ] **Step 1: Write failing e2e tests**: task page — type "x" in Title then erase it → `#task-save` disabled and the status reads "No unsaved changes."; typing makes both change together (assert both within one `expect.poll`); select Type then back → clean. Page editor — type then erase in a section body → Save draft disabled. New task popup — type a title, erase, Escape → closes without the question. Restored copy — Preview with a change, Back to editing → Save draft enabled with nothing typed (existing behaviour, pinned).
- [ ] **Step 2: Run** them — the typed-and-erased cases FAIL.
- [ ] **Step 3: Implement** the baseline comparison in both scripts (controls marked `data-dirty-ignore` are skipped, as today) and the status line wiring.
- [ ] **Step 4: Run** `tasks.spec.ts page-drafts.spec.ts robot-drafts.spec.ts preview-unsaved.spec.ts task-quick-look.spec.ts` — PASS.
- [ ] **Step 5: Commit** `feat(forms): a field changed back is not a change, in editors and popups`.

### Task 4: Leaving with unsaved typing asks in the site's popup

**Files:**
- Modify: `src/widgets/site_shell.cpp` (build `#leave-dialog` once per page), `resources/js/form_dirty.js` (~:200-300: replace both `window.confirm` calls)
- Test: `e2e/specs/page-drafts.spec.ts`, `e2e/specs/preview-unsaved.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 1's popup look (the leave dialog is a `modal_dialog` with id `leave-dialog`, question "Discard what you've entered?", buttons `leave-keep` (focused, "Keep editing") and `leave-discard` ("Discard")).
- Produces: `form_dirty.js` holds a same-tab link click, opens `#leave-dialog`; Discard re-dispatches the original link (a flag lets the capture listener pass it, so `in_session.js` and Wt's own handlers run as before) or calls the form's `data-dirty-discard` function; Back on the guard entry opens it; Keep editing re-pushes the guard; Discard steps back. `beforeunload` unchanged.

- [ ] **Step 1: Write failing e2e tests**: in the page editor, type, press a same-tab admin tab link → `#leave-dialog[open]` and no `page.on('dialog')` event; Keep editing → same URL and the typed text intact; again, Discard → the target URL, reached once. Back → `#leave-dialog[open]`; Keep editing → same URL; Back again, Discard → the previous page. Preview of unsaved changes: a link, Discard → the copy discarded (existing assertion) and the target reached.
- [ ] **Step 2: Run** — FAIL (a native dialog appears).
- [ ] **Step 3: Implement.** The site shell builds the dialog for every page (it is cheap and hidden); nothing else changes about which forms ask.
- [ ] **Step 4: Run** `page-drafts.spec.ts preview-unsaved.spec.ts robot-drafts.spec.ts admin.spec.ts` — PASS; add the a11y state "leave question open over a dirty editor" and run it.
- [ ] **Step 5: Commit** `feat(forms): leaving with unsaved typing asks in the site's popup`.

### Task 5: Accounts — claim link and typed-username delete

**Files:**
- Modify: `src/admin/account_manage.cpp` (`show_claim_confirm` ~:773-794, `show_delete_confirm` ~:895-955, `perform_delete`), `src/admin/account_manage.hpp`, the accounts screen that owns the Manage popup (`accounts_view.cpp`) to own a `ui::confirm_popup`
- Test: `tests/test_account_manage.cpp`, `e2e/specs/accounts.spec.ts`

**Interfaces:**
- Consumes: Task 1 (`confirm_popup`, `add_inline_confirmation`, `typed_matches`).

- [ ] **Step 1: Write failing tests**: unit — delete with typed `"bob"` for username `bob` deletes; `"Bob"`, `"b ob"`, empty → refused with "Type bob to confirm." and the account remains; the no-JavaScript page has `#delete-account-typed`. E2e — Manage → Delete account… opens a second `dialog[open]` over Manage; the action is disabled until the username is typed; confirming deletes; Cancel returns focus to "Delete account…". New claim link… opens over Manage and mints only on confirm.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement** both through the popup (JS) and `add_inline_confirmation` (page mode), keeping today's question text and ids where they exist; `perform_delete` takes the typed text and checks `typed_matches` before `remove_user`.
- [ ] **Step 4: Run** unit and `accounts.spec.ts`; update the two Manage a11y states; run them — PASS.
- [ ] **Step 5: Commit** `feat(accounts): confirmations over Manage; deleting asks for the username`.

### Task 6: Media, photos, dashboard and people

**Files:**
- Modify: `src/admin/media_editor.cpp` (~:579), `src/admin/photo_tray_view.cpp` (~:311, :350), `src/admin/media_review.cpp` (`show_delete_confirmation` :285, `show_adopt_confirmation` :360, `show_remove_confirmation` :456), `src/admin/dashboard_view.cpp` (`repoint-confirmation` ~:971), `src/admin/people_editor.cpp` (staff ~:612, alumni ~:709, `delete_staff`/`delete_alumni` ~:850)
- Test: `tests/test_people_editor.cpp`, `tests/test_media_editor*.cpp`, `tests/test_photo_tray_view.cpp`, `e2e/specs/admin.spec.ts`, `photo-tray.spec.ts`, `e2e/specs/` dashboard worklist spec (grep `review-confirmation`)

**Interfaces:**
- Consumes: Task 1.
- Produces: people Delete asks "Delete <name>?" with "This removes their name, role and note from the site at once and cannot be undone." plus, when "Also delete their photo" is ticked, "Their photo is deleted too."; buttons "Cancel" / "Delete".

- [ ] **Step 1: Write failing tests**: unit — pressing a staff row's Delete deletes nothing until the confirmation's action; the same for alumni; the photo sentence appears only when the box is ticked. E2e — each listed confirmation opens as a `dialog[open]` (two when over a review popup) and its action still does what it did; Cancel returns focus to its opener.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement** each through the popup with JavaScript and `add_inline_confirmation` without, keeping ids and words.
- [ ] **Step 4: Run** unit binaries and the e2e specs above; update the affected a11y states and add "/admin/media/people, deleting a person asks"; run them — PASS.
- [ ] **Step 5: Commit** `feat(admin): media, photos, worklists and people confirm in a popup`.

### Task 7: Tasks — Revert changes, comment delete, Delete type, attachments page

**Files:**
- Modify: `src/tasks/task_editor.cpp` (~:376-420 Discard), `src/tasks/comment_thread.cpp` (`build_delete_confirm` :387, :419), `src/tasks/settings_view.cpp` (~:220-232), `src/admin/attachment_review.cpp` (`build_confirm` :509-584, the task link :446)
- Test: `tests/test_task_editor.cpp`, `tests/test_comment_thread.cpp`, `tests/test_settings_view.cpp` (or its file), `tests/test_attachment_review.cpp`, `e2e/specs/tasks.spec.ts`, `task-quick-look.spec.ts`, the attachments spec (grep `/admin/media/tasks`)

**Interfaces:**
- Consumes: Task 1; `tasks::quick_look(dialog, deps, host)` (`src/tasks/quick_look.hpp`).
- Produces: task page button `#task-revert` "Revert changes…" (was `task-discard`), question "Revert your changes to Title and End?", buttons `task-revert-keep` "Keep changes" and `task-revert-yes` "Revert changes". On `/admin/media/tasks` a live task's name opens the quick look on a plain click (href still `ui::page_link`); an archived task's name is a plain page link.

- [ ] **Step 1: Write failing tests** for each: the revert question's words and buttons; the comment delete and Delete type opening as popups (stacked over the quick look when inside it); the attachments page's Remove as a popup; a live task's name opening `#attachments-task-dialog` (or the host's dialog id) with the editor, an archived one navigating to `/tasks/<id>`.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement**; the attachments page hosts `tasks::quick_look` with its own dialog built on the full render.
- [ ] **Step 4: Run** the unit binaries and the e2e specs; update affected a11y states and add the attachments quick look; run them — PASS.
- [ ] **Step 5: Commit** `feat(tasks): Revert changes, popup confirmations, and the quick look on the attachments page`.

### Task 8: My account, Terminals and the sweep

**Files:**
- Modify: `src/widgets/members_section.cpp` (Remove email ~:1391), `src/admin/terminals_view.cpp` (`m_confirming` revoke), and any other inline "are you sure?" a sweep finds
- Test: `tests/test_members_section.cpp`, `tests/test_terminals_view.cpp` (or its file), `e2e/specs/members.spec.ts`, the terminals spec

- [ ] **Step 1: Sweep** `grep -rn 'confirm' src --include=*.cpp` and list every remaining in-page confirmation in the ledger, each converted here or ruled out (a preview of content, like `correct_day.cpp`'s, is ruled out by the spec).
- [ ] **Step 2: Write failing tests** for each converted one (popup with JS, in place without; the action unchanged).
- [ ] **Step 3: Run** — FAIL; **implement**; **run** — PASS, with a11y states updated.
- [ ] **Step 4: Commit** `feat: the remaining confirmations ask in a popup`.

### Task 9: Gate and docs

**Files:**
- Modify: `CLAUDE.md` (a shared-utility entry for `confirm_popup`; the `modal_dialog`, `form_dirty.js` and `dirty_form.hpp` entries for the nested question, the value baseline and the leave popup), `docs/known-issues.md` where a limit remains

- [ ] **Step 1: Run** `cmake --build build -j8 && ctest --test-dir build -j8` — all pass.
- [ ] **Step 2: Run** `cd e2e && npm test` — all projects pass.
- [ ] **Step 3: Update** the docs and commit `docs: confirmation popups, value-based dirty state, the leave popup`.
