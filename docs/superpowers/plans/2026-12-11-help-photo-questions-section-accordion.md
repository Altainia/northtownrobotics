# Help buttons, photo questions and sections as an accordion — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add a circled "?" help button to every page-editor field (and Accounts' "Set up"), move the
people editor's two photo checkboxes into questions asked at Save and Delete (offering every replaced
photo), and turn the page editor's sections into a draggable accordion.

**Architecture:**
- **Help buttons:** one helper in `icons.hpp`; `tooltip.js` gains pinning and fixed placement; there is no
  server round trip.
- **Photo questions:** use the people screen's existing `ui::confirm_popup`, or `ui::add_inline_confirmation`
  without JavaScript, with a `ui::form_checkbox` in `details`.
- **Sections:** each is a `ui::add_disclosure` `<details>`. A new `section_list` bridge carries the drop and the
  toggle `JSignal`s. Moves are working-copy stores, following `add_section`'s pattern.

**Tech Stack:** C++23, Wt 4.15, Catch2/ctest, Playwright, plain JS in `resources/js/`.

**Spec:** `docs/superpowers/specs/2026-12-11-help-photo-questions-section-accordion-design.md`

**Precondition for Task 3:** branch `fix/people-review-minors` (the people-cards review fixes, which change
`people_editor.cpp`) is merged to main, and this branch has main merged into it, before Task 3 starts.

## Global Constraints

- Help button: id `<field_id>-help-button`, accessible name `About <field name>`, `aria-expanded`, an `aria-hidden`
  bubble, a `.visually-hidden` copy with id `<field_id>-help-text` added to the field's `aria-describedby` (keep
  `<id>-error` in it). The icon is Lucide `circle-help`, pinned to `lucide-static@0.460.0`. Never a `title` attribute.
- Help text is exactly the spec's table (section 1). Display's visible `-help` paragraph goes; the asset key's
  `asset_key_help` paragraph and the place fields' two hints stay.
- Photo Save question: heading `Save <name>'s changes?`, explanation `Their previous photo, <key>, isn't used
  anywhere else on the site.` (only when that choice applies), choices `Also delete their previous photo`
  (hint `The previous photo stays in the image list's backups until a takedown purges them.`), `Also delete the
  photo you replaced before saving (<key>)` or `Also delete the N photos you replaced before saving`, all ticked;
  buttons Cancel (safe) then Save (`button_kind::primary`).
- Photo Delete question: the existing question plus `Also delete their photo`, ticked, only when the photo is listed
  and used by nothing else.
- Section summary: the heading as typed (trimmed), else `<type label> (no heading)`; an unrecognized type's label is
  `Unrecognized section`; then visually hidden `, <type label>, section <n> of <m>`.
- Move buttons: `First`, `Move earlier`, `Move later`, `Last`, ids `section-<id>-first|earlier|later|last` (and
  `section-new-<n>-…`), disabled at the ends; announcement `Moved <summary text> to position <p> of <m>.`
- Stale drop refusal: `This list changed since it was shown. Nothing was moved.`
- Drag gesture: mouse or pen after 6 px, touch long press 450 ms, Escape cancels, the orange drop bar.
- Every new popup/question built in a constructor (no `<dialog>`/`<details>` created in an Ajax update), no `JSlot`,
  never a bare `WCheckBox`, buttons through `ui::add_button` / icon helpers, colors through `v.role()`.
- Format C++ with `git clang-format` (21); build `cmake --build build -j8`; e2e one spec file at a time, port 9120.

## Review Focus

1. Typing in a section, then closing it before the 2 s store fires: the typing is still stored, and leaving asks
   nothing once stored (Task 4's test "a closed section's typing is stored").
2. A heading holding markup or a very long word: the summary shows it as text, on one line, truncated by CSS, and
   never widens the page at 390 px (Task 4 unit test with `<b>x</b>`; Task 6 adds the editor at 390 to
   no-sideways-scroll).
3. A Used in link to a section inside a closed `<details>`: the section opens, scrolls into view, and is
   highlighted (Task 5 e2e).
4. The photo chain where a key is picked, then the saved key picked back, or the same key twice, or a key another
   person uses: none of them is offered (Task 3 pure test of `photo_save_choices`).
5. A help bubble pinned next to the right edge at 390 px, or inside a popup: kept in the viewport; the first Escape
   closes only the bubble (Task 1 e2e).

---

### Task 1: The help button, and "Set up"

**Files:**
- Modify: `src/widgets/icons.hpp` (new `icon::help`, `add_help_button`, `add_field_help`; remove `add_tooltip_text`)
- Modify: `src/widgets/icons.cpp` or wherever `icon_svg` holds the drawings (Lucide `circle-help`, verbatim)
- Modify: `resources/js/tooltip.js`, `resources/scss/_icons.scss`
- Modify: `src/admin/accounts_view.cpp:318` (Set up)
- Test: `tests/test_icons.cpp`, new `e2e/specs/help-button.spec.ts`, `e2e/specs/accounts.spec.ts` if it targets
  `.tooltip-text`

**Interfaces:**
- Produces:
  - `Wt::WPushButton* ui::add_help_button(Wt::WContainerWidget* parent, const std::string& field_id, const std::string& field_name, const std::string& help)`
  - `Wt::WPushButton* ui::add_field_help(const form_field& field, const std::string& field_name, const std::string& help)`:
    inserts the button right after the field's `<label>` in its `.field` group (`field.control->parent()`), uses
    `field.control->id()` as `field_id`, and appends `<field_id>-help-text` to the control's `aria-describedby`.

- [ ] **Step 1: Write the failing tests** in `tests/test_icons.cpp`: TEST_CASE("a help button names its field and
  describes it"):
  - The button's id is `slug-help-button`, `aria-expanded="false"`, `type="button"`, and there is no `title`.
  - Its accessible name text is `About Slug`.
  - The element `slug-help-text` is `.visually-hidden` and holds the help.
  - The bubble is `aria-hidden="true"`.
  - After `add_field_help`, the control's `aria-describedby` == `"slug-error slug-help-text"`.
  - The icon drawing survives Wt's XHTML filter (the existing all-icons check covers `icon::help` once it is in
    the catalogue).
- [ ] **Step 2: Run** `ctest --test-dir build -R "help button"`. Expected: FAIL (no such function).
- [ ] **Step 3: Implement.**
  - The button is `add_icon_button`'s button, marked `data-help-button`, with the bubble as its tooltip span.
  - `tooltip.js`:
    - A press on `[data-help-button]` toggles `aria-expanded` and a pinned class; opening one closes any other.
    - Escape closes a pinned bubble before anything else: it is `data-closes-first` while pinned, the way
      `mention_suggest.js` marks its list, so `dialog.js` leaves the popup open.
    - A `pointerdown` outside closes it.
    - While shown (hover, focus or pinned), the bubble is placed `position: fixed` from the button's
      `getBoundingClientRect()`, clamped to 8 px inside the viewport.
  - CSS: shown on `:hover`/`:focus-visible` without JavaScript.
  - Set up: the words "Set up" in the header cell, then `add_help_button(cell, "accounts-set-up", "Set up", <existing sentence>)`.
  - Delete `add_tooltip_text` and its CSS/JS selector.
- [ ] **Step 4: Run** `ctest --test-dir build -R "help button|icons"`. Expected: PASS.
- [ ] **Step 5: e2e** `help-button.spec.ts` on `/admin/accounts` as an admin, at 1280 and 390:
  - hover shows the bubble;
  - a keyboard Tab to the button shows it;
  - a click pins it (`aria-expanded="true"`), and it stays after the mouse leaves;
  - Escape closes it;
  - a press elsewhere closes it;
  - at 390 the bubble's bounding box is inside the viewport.
  
  Inside a popup (Manage, which shows no help button yet): defer the popup case to Task 2's place fields, which
  appear in `#album-photo-dialog`.
  
  Run: `cd e2e && npx playwright test specs/help-button.spec.ts --project=main` → PASS.
- [ ] **Step 6: Commit** `feat(ui): a circled "?" help button, and Set up uses it`.

### Task 2: Help on the page editor's fields and the place fields

**Files:**
- Modify: `src/admin/page_editor.cpp` (`build_page_fields`, `build_sections`), `src/admin/placed_image_field.cpp`
  (`add_place_fields`, `add_decorative_box`)
- Modify: `src/content/section_types.hpp` only if Display's help moves there (keep the existing asset key help)
- Test: `tests/test_page_editor.cpp`, `tests/test_placed_image_field.cpp` (or the test file covering
  `add_place_fields`), `e2e/specs/help-button.spec.ts`

**Interfaces:** Consumes `ui::add_field_help` (Task 1).

- [ ] **Step 1: Failing tests.**
  - TEST_CASE("every page detail and section field has its help"): build the editor over a page with a text
    section and a gallery section. For each of `page-slug`, `page-title`, `page-nav-label`,
    `page-meta-description`, `page-nav-order`, and the sections' `-type`, `-heading`, `-body`, the key field and
    `-display`, assert that `<id>-help-button` exists and `<id>-help-text` holds the spec's text verbatim (Slug's
    text, and Alt text's, checked in full).
  - Display's old `<display_id>-help` paragraph is gone.
  - TEST_CASE("place fields carry help everywhere"): `add_place_fields(parent, "p")` gives `p-decorative`,
    `p-alt` and `p-credit` buttons, and `p-alt-help-text` == the Alt text sentence.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement** with `add_field_help` after each `add_form_field`. Decorative only's label is a
  `<label for>` beside the box (see `add_decorative_box`), so put its button after that label.
- [ ] **Step 4: Run** `ctest --test-dir build -j8`. Expected: all PASS.
- [ ] **Step 5: e2e.**
  - In `help-button.spec.ts`: open a page editor and pin Slug's help.
  - Open a gallery photo in `#album-photo-dialog`, pin Alt text's help, and press Escape: the bubble closes and
    the popup stays open. Escape again closes the popup.
  - Run it, and run `a11y-states.spec.ts` with `-g "page editor"`. Expected: PASS.
- [ ] **Step 6: Commit** `feat(admin): help for every page editor field and the place fields`.

### Task 3: Photo questions on Staff and Alumni

**Files:**
- Modify: `src/admin/people_editor.cpp` (remove the two boxes from `add_photo_choice`'s caller rows; Save and
  Delete handlers; the chain record)
- Create: `src/admin/photo_choices.hpp` (pure, no Wt)
- Test: `tests/test_photo_choices.cpp` (new, add to `tests/CMakeLists.txt`), `tests/test_people_editor.cpp`,
  `e2e/specs/admin.spec.ts` (people tests ticking `*-replace-photo-*` / `*-delete-photo-*`),
  `e2e/specs/a11y-states.spec.ts` ("person row with Also delete their photo" becomes the Delete question)

**Interfaces:**
- Produces:
  ```cpp
  namespace admin {
  struct photo_save_choices {
      std::optional<std::string> previous;   // the saved key, when it changes and nothing else uses it
      std::vector<std::string>   replaced;   // chain keys: not saved, not new, used by nothing, in pick order, unique
      bool any() const;
  };
  // `uses(key)` counts every use of `key` in the image list, content, drafts and copies, this person's saved
  // row included (as detach_person_photo's check counts them); `listed(key)` whether the image list has it.
  photo_save_choices choices_for_save(const std::string& saved_key, const std::string& new_key,
                                      const std::vector<std::string>& chain,
                                      const std::function<int(const std::string&)>& uses,
                                      const std::function<bool(const std::string&)>& listed);
  }
  ```
  `previous` is set when `saved_key` is non-empty, differs from `new_key`, is listed, and `uses(saved_key) == 1`.
  A `replaced` key is listed and has `uses == 0`.

- [ ] **Step 1: Failing pure tests** (`test_photo_choices.cpp`):
  - A→C with A used once: `previous == "A"`, `replaced` empty.
  - A→B→C, A once and B never: `previous == "A"`, `replaced == {"B"}`.
  - A→B→A (key put back): nothing (`any() == false`).
  - A→B→B→C: `replaced == {"B"}` once.
  - B used by another person (`uses == 1` for a chain key): not offered.
  - A used twice: `previous` unset.
  - An unlisted chain key: not offered.
  - `saved_key` empty with chain {B} → C: `replaced == {"B"}`.
- [ ] **Step 2: Run.** Expected: FAIL (no header).
- [ ] **Step 3: Implement** `photo_choices.hpp`.
- [ ] **Step 4: Failing screen tests** (`test_people_editor.cpp`, using its fixtures):
  - "a Save that changes the photo asks, and a ticked confirm deletes the previous photo";
  - "unticked keeps it";
  - "Cancel saves nothing and keeps the typing";
  - "a photo replaced before saving is offered and deleted" (pick B, then C, Save, confirm: B's entry is gone,
    and so are A's entry and file);
  - "Delete asks about the photo; unticked keeps it";
  - "the form has no replace or delete box" (no id matching `-replace-photo-` or `-delete-photo-`);
  - "without JavaScript, the person's page asks in place and an absent box keeps the photo".
- [ ] **Step 5: Implement.**
  - The chain: a `std::vector<std::string>` on the screen, reset when a person's popup or page opens. Every key
    the photo field takes is appended: picked (`on_picked`), uploaded, or typed (the field's `changed()`, and,
    without JavaScript, the value each post carries).
  - At Save, when `choices_for_save(...).any()`, ask through `m_confirm` (or the inline form without JS), with
    one `ui::form_checkbox` per choice in `details`. Ids:
    - `person-save-photo-previous`, `person-save-photo-replaced` (one box for all replaced keys);
    - `person-delete-photo` in the Delete question.
  - The confirm re-runs Save's checks and the identity check. It deletes `previous` through
    `detach_previous_photo` with `offered_key = previous`, and each `replaced` key through a new
    `detach_unused_photo(document, key)`. That is `detach_person_photo`'s check expecting zero uses, in the same
    save.
  - Delete: the existing question, plus the box when `uses(saved) == 1` and the photo is listed.
- [ ] **Step 6: Run** `ctest --test-dir build -j8`. Expected: all PASS.
- [ ] **Step 7: e2e.** Update the people tests in `admin.spec.ts` and the a11y-states entry, and add an entry each
  for the Save question and the Delete question (scripted, and the Save question `scripted: false`).
  Run `admin.spec.ts -g "people|person|photo"` and `a11y-states.spec.ts -g "person|photo"`. Expected: PASS.
- [ ] **Step 8: Commit** `feat(people): ask about photos at Save and Delete, every replaced photo included`.

### Task 4: Sections as an accordion (server)

**Files:**
- Modify: `src/widgets/disclosure.hpp` (optional `hidden_suffix`: plain text, encoded, inside the summary as
  `<span class="visually-hidden">`)
- Create: `src/admin/section_list.hpp`, `src/admin/section_list.cpp` (the summary text, and the bridge)
- Modify: `src/admin/page_editor.cpp` (`build_sections`, `form_state`, the Order field's removal, moves, open set)
- Test: `tests/test_page_editor.cpp`, `tests/test_disclosure.cpp`; e2e specs typing into sections:
  `admin.spec.ts`, `page-drafts.spec.ts`, `drafts-visitor.spec.ts`, `a11y-states.spec.ts`,
  `no-sideways-scroll.spec.ts` (find them with `grep -rn "section-" e2e/specs`)
- Create: `e2e/sections.ts` (`openSection(page, id)`: clicks the summary of `#<id> details` unless it is open)

**Interfaces:**
- Produces:
  ```cpp
  namespace admin {
  std::string section_summary(const content::section_entry& s);        // heading, else "<label> (no heading)"
  class section_list_bridge : public Wt::WContainerWidget {            // id "section-list-bridge"
  public:
      Wt::JSignal<int, int, int>&      dropped();   // from, to, build: window.ntrSectionDrop(from, to, build)
      Wt::JSignal<std::string, int>&   toggled();   // wrapper id, 1 open / 0 closed: window.ntrSectionToggle
  };
  }
  ```
  - Both functions are defined in the constructor (when `environment().ajax()`) and again in `enableAjax()`.
  - The sections' container carries `data-section-list` and `data-section-build="<serial>"`.
  - Each wrapper (`section-<id>`) carries `data-section-index="<position>"` and `data-drag="on"` when the list has
    two or more sections and scripts are running.
  - `page_editor_screen::move_section(long long id, std::size_t to)` is the one move, used by the buttons and the
    drop.

- [ ] **Step 1: Failing tests.**
  - "a section is a closed disclosure named by its heading": the wrapper `section-<id>` holds `details`, not
    open; the summary text starts with the heading; the hidden suffix is `, Text, section 1 of 2`.
  - A blank heading gives `Gallery (no heading)`.
  - A heading `<b>x</b>` is text.
  - "the Order field is gone": no `-ordinal` id.
  - "moves reorder through the working copy":
    - Move later on section 1 of 3 stores it at position 2 and announces `Moved Intro to position 2 of 3.`;
    - First and Move earlier are disabled on the first section, and Later and Last on the last.
  - "the open sections stay open across a rebuild": emit `toggled("section-<id>", 1)`, add a section, and the
    rebuilt section is drawn open; the new section is open too.
  - "a stale drop is refused": `dropped(0, 2, old_build)` after a move stores nothing and says the stale sentence.
  - "a refusal opens its section": Submit with an image section lacking a description. The app's JavaScript (the
    test reads `app.javaScript()` or the pending `doJavaScript` text) opens `section-<id>`, and the section is in
    the open set.
  - "a closed section's typing is stored": the section stays closed, `form_state()` reads its heading typed into
    the field, and a store holds it.
- [ ] **Step 2: Run.** Expected: FAIL.
- [ ] **Step 3: Implement.**
  - Each section's block is the content container `ui::add_disclosure` returns (wrapper id = `prefix`), drawn
    open when its id is in `m_open_sections` (a `std::set<long long>`).
  - Drop the h4 and the Order field. `form_state()` orders sections by the drawn order and writes ordinals 1…N.
  - `move_section` follows `add_section`'s pattern: it stores `form_state()` with the section moved, then
    `rebuilt()`, then announces, then `ui::focus_in_place` on the pressed button's id (or its neighbour when that
    one is now disabled).
  - `add_section` inserts the new id into `m_open_sections`.
  - A refusal that marks a field inside `section-<x>-…` inserts `x` and runs
    `doJavaScript("…document.querySelector('#section-<x> details').open=true")` before focusing the field.
  - Without JavaScript, a press inside a section adds it to the open set.
- [ ] **Step 4: Run** `ctest --test-dir build -j8`. Expected: all PASS.
- [ ] **Step 5: e2e.**
  - Add `e2e/sections.ts`.
  - Update every spec that types into a section field to `openSection` first, and replace Order-field typing
    with the move buttons.
  - Run each changed spec file on its own. Expected: PASS.
- [ ] **Step 6: Commit** `feat(admin): page sections as an accordion with move buttons`.

### Task 5: Dragging sections, the live summary, and Used in landing inside a closed section

**Files:**
- Create: `resources/js/section_drag.js` (required by `site_shell` after `album_drag.js`, like `people_drag.js`)
- Modify: `resources/js/scroll_to_use.js` (open the `<details>` holding the target before scrolling)
- Modify: `src/widgets/site_shell.cpp`, `src/admin/page_editor.cpp` (connect `dropped()` to
  `move_section` with the build check), `resources/scss/_admin.scss`
- Test: `tests/test_page_editor.cpp`, new `e2e/specs/section-drag.spec.ts` (main and `webkit-iphone`, which runs
  the files its project lists: add it there as `board-drag` and `people-drag` are)

**Interfaces:** Consumes `section_list_bridge` and `move_section` (Task 4).

- [ ] **Step 1: Failing unit test.** "a drop moves the section and refocuses its summary":
  `dropped(0, 2, current_build)` stores the order with that section third and announces it.
- [ ] **Step 2: Implement `section_drag.js`.**
  - It uses `people_drag.js`'s gesture over `[data-section-list] > [data-section-index]` wrappers, with the
    summary as the handle and the geometry from `window.ntrAlbumDrag` (a one-column list).
  - It swallows the click that ends a lift, so a drag never toggles the section.
  - It reports `window.ntrSectionDrop(from, to, build)` and `window.ntrSectionToggle(id, open)` on every
    `toggle` event.
  - It keeps the summary text in step with the heading field (`#<prefix>-heading`) on `input`, leaving the hidden
    suffix as it is.
- [ ] **Step 3: `scroll_to_use.js`:** when the target or one of its ancestors is inside a closed `<details>`,
  set `open = true` first, which fires `toggle` and so reaches the server.
- [ ] **Step 4: Run** the unit tests. Expected: PASS.
- [ ] **Step 5: e2e `section-drag.spec.ts`:**
  - Mouse drag section 1 below section 3: the order is stored, and reloading shows it.
  - A touch long press (the `finger` helper from `board-drag.spec.ts`) in `webkit-iphone`.
  - Escape cancels.
  - A click on a summary still toggles it.
  - Typing a heading updates the summary.
  - A Used in link from `/admin/media`'s image popup to a section lands with the section open and highlighted.
  - Run main and `webkit-iphone`. Expected: PASS.
- [ ] **Step 6: Commit** `feat(admin): drag page sections to reorder`.

### Task 6: a11y states, the sideways sweep, and documentation

**Files:**
- Modify: `e2e/specs/a11y-states.spec.ts` (entries: a pinned help bubble on `/admin/accounts`, a page editor with
  one section open, a section mid-drag at 390 in WebKit if the registry supports engines (else Chromium touch
  emulation), and each photo question if Task 3 did not already add them)
- Modify: `e2e/specs/no-sideways-scroll.spec.ts` (a page editor whose section has a 60-character unbroken heading)
- Modify: `README.md` (page editor and people sections), `docs/known-issues.md` (a touch long press on a real
  phone is a hand check, as for the board and people)
- Do not edit `CLAUDE.md` (the controller does).

- [ ] **Step 1:** Add the entries. Run `a11y-states.spec.ts -g "help|section|photo"` and
  `no-sideways-scroll.spec.ts`. Expected: PASS.
- [ ] **Step 2:** Docs.
- [ ] **Step 3:** Run the full `ctest --test-dir build -j8`. Expected: all PASS.
- [ ] **Step 4: Commit** `test(a11y): help, sections and photo questions; docs`.
