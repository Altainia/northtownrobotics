# Adding coaches and alumni Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** "+ Add coach" and "+ Add alumnus" on `/admin/media/people`, a popup with JavaScript and
`/admin/media/people/staff/new` / `/admin/media/people/alumni/new` without, each adding one unpublished
row in one manifest save.

**Architecture:** Everything stays in `src/admin/people_editor.cpp`. The row's fields are first factored
into two builders (`add_staff_fields`, `add_alumni_fields`) that both the rows and the new Add form call,
so there is one copy of the fields and their photo rules. The Add press reuses the screen's own `apply()`
(load, mutate, `manifest_writer::save`, announce, rebuild) and its `photo_words` check. The no-JavaScript
pages are the same screen constructed in an "add" view, routed from `admin_shell.cpp`'s dispatcher.

**Tech Stack:** C++23, Wt 4.15, Catch2 (`Wt::Test::WTestEnvironment`), Playwright.

**Spec:** `docs/superpowers/specs/2026-12-11-add-people-design.md`

## Global Constraints

- Read `CLAUDE.md` first; it overrides defaults. Do **not** edit `CLAUDE.md` (Task 6 gives text for the report).
- Build: `cmake --build build -j8` (never bare `-j`). Unit tests: `ctest --test-dir build -j8 ...`.
- e2e, one spec file at a time: `cd e2e && npx playwright test specs/<file> --project=main --workers=4 -g "<pattern>"`.
  `admin.spec.ts` tests that use `coachBrowser` need the coach state file, so their `-g` must also match
  `provisions a coach and a mentor`.
- clang-format 21, `.clang-format`; format only lines you change (`git clang-format`).
- **No revision history** anywhere on this screen: never call `revision_db::record` (people_editor.hpp rule).
  Tier-2: the new person goes only into `media/manifest.json` (and its `media_db` mirror via the save's rescan).
- Only `administer_site` reaches the screen; every press re-checks `refresh_actor` then
  `content_write_refusal(m_session, "added")` first, as `save_staff` does.
- A new person: `published = false`. A coach: `ordinal` = highest existing + 1 (1 when Staff is empty).
- Name is the only required field. Copy, exactly:
  - blank name: field error `A name is required.`, summary `Not added: a name is required.`
  - success announcement: `Added <name>. They are not on the site until you publish them.`
  - undescribed photo: the existing `undescribed_image` sentence (`Describe this image, or tick Decorative.`)
- Buttons only through `ui::add_button` / `ui::style_as_button`; checkboxes only `ui::form_checkbox`;
  popup is a `ui::modal_dialog` built in the screen's **constructor** (never in an Ajax update), its content
  cleared and refilled per open through one fresh holder `div`; Save follows the form via `ui::track_dirty` /
  `ui::follow_dirty`; page links via `ui::page_link`; text via `ui::set_plain_text` helpers.
- American spelling in copy.

## Rulings on what the spec leaves open

These are decided here; implement them as written.

1. **Duplicate identity is refused at Add.** A coach whose (name, role) or an alumnus whose
   (name, grad_year) already exists is refused on the Name field, nothing written:
   `Someone with this name and role is already listed under Staff.` /
   `Someone with this name and graduation year is already listed under Alumni.`
   (Staff duplicates would otherwise fail `validate_manifest` with a raw message; alumni duplicates would
   lock both rows, the known-issues hazard.) Checked before `apply()` against a fresh `m_manifest.load()`
   and again inside the mutation.
2. **Graduation year:** blank → `0` (the public card then prints no "Class of"). Anything else must parse
   as a whole number 1900–2100, else field error `Enter the graduation year as a number, like 2024.`
3. **Alumni order:** insert before the first existing alumnus whose `grad_year` is lower than the new
   one's; otherwise append (so year 0 goes last, and a descending list stays descending).
4. **Placement:** the Add control sits at the end of its section, after the last row (as Documents' "+ Add
   document" does). Hidden when the manifest failed to load (`build()` already returns early).
5. **Failures inside `apply()`** (manifest unreadable, changed on disk, refused by the writer, a duplicate
   that appeared concurrently): the popup closes, focus returns to the section's Add control, and the
   screen's own summary says why (apply already reports there). Field-level refusals (name, year, duplicate,
   photo words, permission) stay in the popup with the typing kept, said in the popup's own summary.
6. **No-JavaScript page after a successful Add** goes back to `/admin/media/people`
   (`setInternalPath(..., true)` with Ajax, else `redirect(makeAbsoluteUrl(ui::bookmark_url(...)))`, as
   `documents_admin.cpp`'s `go_to_list`); nothing is announced there (as Documents' pages).
7. **Email** is not validated (rows do not validate it either).
8. Popup and page titles: `Add a coach` / `Add an alumnus`. Save labels: `Add coach` / `Add alumnus`.
   Field labels: Name, Role, Email, Photo / Name, Graduation year, Team role, Note, Photo (the row's words
   without " for staff row N").

## Ids

| What | Staff | Alumni |
|---|---|---|
| Add control (button with JS, link without) | `staff-add` | `alumni-add` |
| Popup | `staff-add-dialog` | `alumni-add-dialog` |
| Form (`track_dirty` id) | `staff-add-form` | `alumni-add-form` |
| Popup summary | `staff-add-summary` | `alumni-add-summary` |
| Fields | `staff-add-name`, `-role`, `-email`, `-asset` | `alumni-add-name`, `-year`, `-role`, `-note`, `-asset` |
| Photo words prefix | `staff-add-photo` | `alumni-add-photo` |
| Save | `staff-add-save` | `alumni-add-save` |
| Cancel (popup; `data-dialog-action="request-close"`) | `staff-add-cancel` | `alumni-add-cancel` |
| Back link (page) | `people-add-back`, "Back to staff and alumni" | same |

## Review Focus

1. **The image picker opened from inside the Add popup.** `#picker-dialog` is a sibling `<dialog>`, opened
   over `#staff-add-dialog`; choosing must fill `#staff-add-asset`, close only the picker, and leave the Add
   popup open with its typing. Pinned by the e2e in Task 5 (pick `fixture.staff-photo`).
2. **A photo key chosen in the popup and its words.** The new form starts with no own key, so any key
   shows the blank words fields, and Add of a listed image with neither alt text nor Decorative is refused
   in the popup. Pinned by a unit test in Task 2.
3. **Duplicates.** Adding "Fixture Coach / Head coach" again, or an alumnus matching an existing
   (name, year), must refuse rather than write a row the screen can no longer edit. Unit tests in Tasks 2–3.
4. **Closing a typed-in popup** asks "Discard what you've entered?" (dialog.js does it for any dirty form
   inside a `modal_dialog`); a second open starts empty, not with the last typing. Unit test in Task 2
   (second open's name field empty).
5. **A drafter or uploader at `/admin/media/people/staff/new`** gets the ordinary 404, and so does any
   other path under `/admin/media/people/`. Unit test in Task 4, e2e list in Task 5.

---

### Task 1: One copy of a person's fields

Pure refactor: rows render byte-identically afterwards.

**Files:**
- Modify: `src/admin/people_editor.cpp` (`build_staff`, `build_alumni`, `photo_words`, their callers)

**Interfaces:**
- Produces (anonymous namespace / private members of `people_editor_screen`):
  ```cpp
  // How a form's ids and labels are spelled. A row: kind "staff", index "0", row_label "staff row 1"
  // -> id("name") == "staff-name-0", label("Name") == "Name for staff row 1",
  //    photo_prefix() == "staff-photo-0".
  // The Add form: index "" and row_label "" -> "staff-add-name", "Name", "staff-add-photo".
  struct person_naming
  {
      std::string kind;       // "staff" or "alumni"
      std::string index;      // row index as text, empty for the Add form
      std::string row_label;  // "staff row 1", empty for the Add form
      std::string id(std::string_view field) const;
      std::string label(std::string_view text) const;
      std::string photo_prefix() const;
  };
  struct staff_controls  { form_field name; Wt::WFormWidget* role; Wt::WFormWidget* email;
                           Wt::WFormWidget* ordinal /* null when not asked */; form_field asset; photo_place place; };
  struct alumni_controls { form_field name; Wt::WFormWidget* year; Wt::WFormWidget* role;
                           Wt::WFormWidget* note; form_field asset; photo_place place; };
  staff_controls  add_staff_fields(Wt::WContainerWidget* form, const person_naming& n, const staff_entry& person,
                                   const std::string& form_id, bool with_order);
  alumni_controls add_alumni_fields(Wt::WContainerWidget* form, const person_naming& n, const alumni_entry& person,
                                    const std::string& form_id);
  std::optional<media::place_words> photo_words(const photo_place& place, const std::string& asset_key,
                                                const std::function<void(const std::string&)>& say);
  ```
  The builders are members (they need `m_picker`, `m_ctx`, `announce`) and contain exactly what the rows
  build today from the Name field through `add_photo_place`, including `add_choose_image_button`'s
  `mark_changed(form_id)` and the key field's `recheck_dirty(form_id)` connection. Labels keep the row's
  words: "Name", "Role", "Email", "Order", "Photo"; "Name", "Graduation year", "Team role", "Note", "Photo".
  `photo_words` reports through `say` instead of `report()`; rows pass `[this](const std::string& s){ report(s); }`.

- [ ] **Step 1:** Build and run the existing suite to record the baseline.
  Run: `cmake --build build -j8 && ctest --test-dir build -j8 -R "people|staff|alumni|person"`
  Expected: all pass.
- [ ] **Step 2:** Add `person_naming`, the two builders and `photo_words`' `say` parameter; make
  `build_staff` / `build_alumni` call the builders (`with_order = true` for rows). Nothing else changes.
- [ ] **Step 3:** Run Step 1's command. Expected: all pass, none changed.
- [ ] **Step 4:** Commit: `refactor(people): one builder for a person's fields`.

### Task 2: "+ Add coach" in a popup

**Files:**
- Modify: `src/admin/people_editor.cpp`
- Test: `tests/test_people_editor.cpp`

**Interfaces:**
- Consumes: Task 1's `person_naming`, `add_staff_fields`, `photo_words(place, key, say)`.
- Produces (private members, reused by Tasks 3–4):
  ```cpp
  enum class person_kind { staff, alumni };
  ui::modal_dialog* m_staff_add_dialog;   // built in the constructor, beside m_picker
  ui::modal_dialog* m_alumni_add_dialog;  // (Task 3 fills it)
  // Draws the Add form for `kind` into `parent`: fields (no Order), Save, and Cancel when `in_popup`,
  // the back link otherwise; its own ui::status_region attached as "<kind>-add-summary" when in_popup.
  void build_add_form(Wt::WContainerWidget* parent, person_kind kind, bool in_popup);
  void open_add(person_kind kind);        // clears the dialog's content, one new holder div, build_add_form, open, focus name
  // The press: checks, then apply(). `say` reports a field-level refusal (the popup's summary or the
  // screen's). Returns the added person's row index in m_document after the rebuild, nullopt when nothing was added.
  std::optional<std::size_t> add_staff(const staff_controls& c, const std::function<void(const std::string&)>& say);
  // Pure, anonymous namespace: highest ordinal + 1, or 1 for an empty list.
  int next_staff_ordinal(const std::vector<staff_entry>& staff);
  ```
- With JS the section's Add control is a `ui::scripted_slot`: scripted, `ui::add_button(slot, "+ Add coach",
  secondary, "staff-add", small)` opening `open_add(staff)`; unscripted, a `ui::page_link` to
  `/admin/media/people/staff/new` styled with `ui::style_as_button`, id `staff-add` (Documents'
  `add_link_button` shape).
- After a successful popup Add: find `staff-publish-<i>` for the returned index, `return_focus_to` it,
  then `close()` the dialog. After a failure inside `apply()`: `return_focus_to` the rebuilt `staff-add`,
  close (ruling 5).

- [ ] **Step 1: Write the failing tests** (names start with `people add:` so `-R "people add"` selects them; seed `with_three_staff()`, admin signed in, Ajax environment):

```cpp
TEST_CASE("people add: a coach with only a name is added unpublished at the end of Staff", "[people_editor][add]")
// click "staff-add"; REQUIRE dialog "staff-add-dialog" is_open();
// type_into "staff-add-name" "Dana Coach"; click "staff-add-save";
// doc = fixture.manifest.load().document;
CHECK(doc.staff.size() == 4);
CHECK(doc.staff[3].name == "Dana Coach");
CHECK_FALSE(doc.staff[3].published);
CHECK(doc.staff[3].ordinal == 4);
CHECK(doc.staff[3].role.empty());
CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "staff-add-dialog")->is_open());
CHECK(text_of(*widget, "people-editor-live") == "Added Dana Coach. They are not on the site until you publish them.");
CHECK(find_by_id<Wt::WPushButton>(*widget, "staff-publish-3") != nullptr);
CHECK(std::ranges::none_of(fixture.media.load_staff(true), [](const auto& s){ return s.name == "Dana Coach"; }));
CHECK(std::ranges::any_of(fixture.media.load_staff(false), [](const auto& s){ return s.name == "Dana Coach"; }));
CHECK(fixture.revisions.recent(50).empty());

TEST_CASE("people add: a blank name is refused on the Name field and writes nothing", "[people_editor][add]")
// type "   " as name; click save
CHECK(text_of(*widget, "staff-add-name-error") == "A name is required.");
CHECK(text_of(*widget, "staff-add-summary") == "Not added: a name is required.");
CHECK(fixture.manifest.load().on_disk_text == before);
CHECK(find_by_id<ui::modal_dialog>(*widget, "staff-add-dialog")->is_open());

TEST_CASE("people add: a coach already listed by name and role is refused", "[people_editor][add]")
// name "Alice Coach", role "Head coach"
CHECK(text_of(*widget, "staff-add-name-error") == "Someone with this name and role is already listed under Staff.");
CHECK(fixture.manifest.load().on_disk_text == before);

TEST_CASE("people add: a listed photo with no words is refused, and added once described", "[people_editor][add]")
// seed with_photos(fixture); type name, type_into "staff-add-asset" "coach.photo" then emit its changed();
// click save:
CHECK(text_of(*widget, "staff-add-photo-alt-error") == "Describe this image, or tick Decorative.");
CHECK(text_of(*widget, "staff-add-summary") == "Describe this image, or tick Decorative.");
// type_into "staff-add-photo-alt" "A coach in the shop"; click save:
CHECK(doc.staff.back().asset_key == "coach.photo");
CHECK(doc.staff.back().words.alt_text == "A coach in the shop");

TEST_CASE("people add: a photo key the image list lacks needs no words", "[people_editor][add]")
// key "nothing.here" -> added, words empty

TEST_CASE("people add: each open starts empty", "[people_editor][add]")
// open, type name, close_dialog_in_browser(*widget, "staff-add-dialog"), open again:
CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-add-name")->valueText().empty());

TEST_CASE("people add: a demotion between the render and the press adds nobody", "[people_editor][add]")
// open, type name, demote the session as "a demotion between the render and the press removes nobody" does; save
CHECK(fixture.manifest.load().on_disk_text == before);

TEST_CASE("people add: the Add control sits after the last staff row", "[people_editor][add]")
// html = render(*widget): html.find("id=\"staff-add\"") > html.find("id=\"staff-form-2\"")
//                         and < html.find("id=\"people-alumni-heading\"")
```

- [ ] **Step 2:** Run: `cmake --build build -j8 && ctest --test-dir build -j8 -R "people add"`. Expected: FAIL (no `staff-add`).
- [ ] **Step 3:** Implement: dialogs in the constructor (`body()->addNew<ui::modal_dialog>("staff-add-dialog", "Add a coach")`, and `alumni-add-dialog` / "Add an alumnus"), the section's Add control, `build_add_form` (`track_dirty(form, "<kind>-add-form")`; Save `follow_dirty(save, form_id, label, summary_id)` plus `formnovalidate`), `open_add`, `next_staff_ordinal`, `add_staff`. In `add_staff`: re-check actor and `content_write_refusal(m_session, "added")`; clear and check name; duplicate against a fresh load (ruling 1); `photo_words(place, key, say)`; then `apply()` whose mutation re-checks the duplicate (calling `report` with the same sentence and returning false), pushes the entry (`published = false`, `ordinal = next_staff_ordinal(document.staff)`, `words = *words`), and whose confirm returns the announcement. Hold `m_manifest.hold_writes()` around it as `save_staff` does. Locate the new row by (name, role) in `m_document`.
- [ ] **Step 4:** Run Step 2's command, then `ctest --test-dir build -j8 -R "people|staff|alumni|person"`. Expected: PASS.
- [ ] **Step 5:** Commit: `feat(people): add a coach from /admin/media/people`.

### Task 3: "+ Add alumnus" in a popup

**Files:**
- Modify: `src/admin/people_editor.cpp`
- Test: `tests/test_people_editor.cpp`

**Interfaces:**
- Consumes: Task 2's `person_kind`, `m_alumni_add_dialog`, `build_add_form`, `open_add`; Task 1's `add_alumni_fields`.
- Produces:
  ```cpp
  std::optional<std::size_t> add_alumni(const alumni_controls& c, const std::function<void(const std::string&)>& say);
  // Pure: where an alumnus of `grad_year` goes (ruling 3).
  std::size_t alumni_insert_at(const std::vector<alumni_entry>& alumni, int grad_year);
  // Pure: blank -> 0; whole number 1900..2100 -> it; else nullopt.
  std::optional<int> parse_grad_year(std::string_view text);
  ```

- [ ] **Step 1: Write the failing tests** (seed a document with alumni 2020, 2019, 2018 in that order):

```cpp
TEST_CASE("people add: an alumnus lands in graduation-year order", "[people_editor][add]")
// name "Mid Grad", year "2019" -> doc.alumni names in order: 2020, existing 2019, "Mid Grad", 2018
// name "New Grad", year "2024" -> first
// name "No Year", year ""    -> last, grad_year == 0
CHECK_FALSE(added.published);
CHECK(text_of(*widget, "people-editor-live") == "Added Mid Grad. They are not on the site until you publish them.");
CHECK(find_by_id<Wt::WPushButton>(*widget, "alumni-publish-" + std::to_string(index)) != nullptr);

TEST_CASE("people add: a graduation year that is not a number is refused", "[people_editor][add]")
// "twenty" and "20199" each:
CHECK(text_of(*widget, "alumni-add-year-error") == "Enter the graduation year as a number, like 2024.");
CHECK(fixture.manifest.load().on_disk_text == before);

TEST_CASE("people add: an alumnus already listed by name and year is refused", "[people_editor][add]")
CHECK(text_of(*widget, "alumni-add-name-error") == "Someone with this name and graduation year is already listed under Alumni.");

TEST_CASE("people add: every alumnus field is kept", "[people_editor][add]")
// name, year 2021, role "Driver", note "Studying engineering" -> all four on the entry, asset_key empty
```

- [ ] **Step 2:** Run: `cmake --build build -j8 && ctest --test-dir build -j8 -R "people add"`. Expected: new tests FAIL.
- [ ] **Step 3:** Implement `parse_grad_year`, `alumni_insert_at`, `add_alumni` (same shape as `add_staff`; year error on the year field via `set_field_error`, summary the same sentence), and the alumni section's Add control (`alumni-add`, "+ Add alumnus", link `/admin/media/people/alumni/new`). Locate the new row by (name, grad_year).
- [ ] **Step 4:** Run Step 2's command, then `ctest --test-dir build -j8 -R "people|staff|alumni|person"`. Expected: PASS.
- [ ] **Step 5:** Commit: `feat(people): add an alumnus from /admin/media/people`.

### Task 4: The no-JavaScript pages and their routes

**Files:**
- Modify: `src/admin/people_editor.hpp`, `src/admin/people_editor.cpp`, `src/admin/admin_shell.cpp` (dispatcher, beside the `/admin/media/tasks` compare)
- Test: `tests/test_people_editor.cpp`, `tests/test_admin_shell.cpp`, `tests/test_admin_routes.cpp`

**Interfaces:**
- Produces:
  ```cpp
  // people_editor.hpp
  enum class people_view { list, add_staff, add_alumni };
  std::unique_ptr<Wt::WWidget> make_people_editor(const render_context& ctx, people_view view = people_view::list);
  ```
  In an add view the shell's title is "Add a coach" / "Add an alumnus" (still `screen::people`, so People is
  the current tab) and `build()` draws, after the load-error check, only `build_add_form(m_host, kind, false)`
  (no intro, no warning, no rows); its refusals go to the screen's own summary (`people-editor-summary`); a
  success goes back to the list (ruling 6).
- Dispatcher: exact compares `path == "/admin/media/people/staff/new"` and `".../alumni/new"`, before
  `find_screen`; every other path under `/admin/media/people/` stays `nullptr`.

- [ ] **Step 1: Write the failing tests**

```cpp
// test_people_editor.cpp, environment.setAjax(false)
TEST_CASE("people add: without JavaScript the staff page adds the same way", "[people_editor][add]")
// widget = make_people_editor(ctx, admin::people_view::add_staff);
CHECK(find_by_id<Wt::WWidget>(*widget, "staff-form-0") == nullptr);           // no rows
CHECK(find_by_id<Wt::WWidget>(*widget, "people-add-back") != nullptr);
// blank name -> "people-editor-summary" == "Not added: a name is required."
// name "Page Coach" -> doc.staff.back(): name, published false, ordinal max+1
// alumni page: name "Page Grad", year "2010" -> added at alumni_insert_at's place

TEST_CASE("people add: the Add control is a link to its page without JavaScript", "[people_editor][add]")
// list view, Ajax off: render has id="staff-add" with href ending "admin/media/people/staff/new",
// and id="alumni-add" ending "admin/media/people/alumni/new"

// test_admin_shell.cpp, beside the "/admin/media/people/anything" check:
CHECK(admin::render_admin_screen("/admin/media/people/staff/new", ctx) != nullptr);
CHECK(admin::render_admin_screen("/admin/media/people/alumni/new", ctx) != nullptr);
CHECK(admin::render_admin_screen("/admin/media/people/staff", ctx) == nullptr);
CHECK(admin::render_admin_screen("/admin/media/people/staff/new/x", ctx) == nullptr);
CHECK(admin::render_admin_screen("/admin/media/people/coaches/new", ctx) == nullptr);

// test_admin_routes.cpp, in the drafter/uploader table:
CHECK_FALSE(admin::may_open(admin::admin_access::drafter, "/admin/media/people/staff/new"));
CHECK_FALSE(admin::may_open(admin::admin_access::uploader, "/admin/media/people/alumni/new"));
```

- [ ] **Step 2:** Run: `cmake --build build -j8 && ctest --test-dir build -j8 -R "people add|admin_bar|people screen|may_open"` (widen `-R` to the edited `TEST_CASE` names). Expected: new checks FAIL.
- [ ] **Step 3:** Implement `people_view`, the add-view `build()`, and the two dispatcher compares; update the dispatcher's comment above the people `case` (it says nothing exists under the path).
- [ ] **Step 4:** Run Step 2's command, then the full `ctest --test-dir build -j8`. Expected: PASS (including `clang_format_check` and `button_system`).
- [ ] **Step 5:** Commit: `feat(people): the Add pages without JavaScript`.

### Task 5: e2e and the accessibility gates

**Files:**
- Modify: `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`, `e2e/specs/no-sideways-scroll.spec.ts`, `e2e/specs/drafts-visitor.spec.ts`

Names used: coach `E2E Added Coach` / role `E2E role`; alumnus `E2E Added Alumnus`, year `2010` (below every
fixture year, so it lands last and no index-based test elsewhere shifts). Both tests delete their row in a
`finally` through the row's Delete and the question's Delete (`#<kind>-delete-<i>`, then
`dialog#people-confirm` → `#people-confirm-action`, or in place without JS), finding the index with
`peopleRowIndex`.

- [ ] **Step 1: Write the tests** in `admin.spec.ts`, in a new `test.describe('adding people', ...)` (`mode: 'default'`, `retries: 0`):
  - `a coach added through the popup is on the Staff page once published` — `coachBrowser`; `/admin/media/people`;
    wait for `data-scripted`; `#staff-add` → `dialog#staff-add-dialog[open]`, `#staff-add-name` focused
    (`toBeFocused()` before typing); fill name and role; `#staff-add-asset-choose` → `chooseInPicker(page,
    STAFF_PHOTO_KEY)` (move `chooseInPicker` out of its describe to file scope if needed); expect
    `dialog#staff-add-dialog[open]` still visible and `#staff-add-asset` to have the key; fill
    `#staff-add-photo-alt`; `#staff-add-save`; expect the dialog closed, `#people-editor-live` to have
    `Added E2E Added Coach. They are not on the site until you publish them.`, and the new row's
    `#staff-publish-<i>` to be focused; anonymous `/frc` has no heading `E2E Added Coach`; press Publish;
    `/frc` now has a `.staff-card` with that heading.
  - `an alumnus added without JavaScript is listed in its place` — `coachBrowser(browser, { javaScriptEnabled:
    false })`; `/admin/media/people` → click the `#alumni-add` link; expect URL
    `/admin/media/people/alumni/new` and `main h1` `Add an alumnus`; submit with a blank name → 
    `#people-editor-summary` `Not added: a name is required.`; fill name and year `2010`; `#alumni-add-save`;
    expect URL `/admin/media/people` and the new row's name input to be the last `input[id^="alumni-name-"]`.
- [ ] **Step 2:** Run: `cd e2e && npx playwright test specs/admin.spec.ts --project=main --workers=4 -g "provisions a coach and a mentor|adding people"`. Expected: PASS (after Tasks 2–4).
- [ ] **Step 3: Gates.**
  - `a11y-states.spec.ts`: a state `person Add popup, open`, session `coach`, `reach` opens `#staff-add` and
    waits for the dialog; `present: ['dialog#staff-add-dialog[open] #staff-add-name', 'dialog#staff-add-dialog[open] #staff-add-save']`.
    Nothing is written.
  - `admin.spec.ts`'s `adminRoutes`: add `/admin/media/people/staff/new` and `/admin/media/people/alumni/new`,
    with a branch before the `table.admin-table` expectation:
    `else if (route.startsWith('/admin/media/people/')) await expect(page.locator('#staff-add-form, #alumni-add-form')).toBeVisible();`
  - `no-sideways-scroll.spec.ts`: both paths after `/admin/media/people`.
  - `drafts-visitor.spec.ts`'s `COACH_ONLY`: both paths.
- [ ] **Step 4:** Run each file alone:
  `cd e2e && npx playwright test specs/a11y-states.spec.ts --project=main --workers=4 -g "person Add popup"`;
  `npx playwright test specs/admin.spec.ts --project=main --workers=4 -g "provisions a coach and a mentor|accessibility across the admin surface"`;
  `npx playwright test specs/no-sideways-scroll.spec.ts --project=main --workers=4`;
  `npx playwright test specs/drafts-visitor.spec.ts --project=main --workers=4`. Expected: PASS.
- [ ] **Step 5:** Commit: `test(e2e): adding coaches and alumni`.

### Task 6: Documentation

**Files:**
- Modify: `src/admin/people_editor.hpp` and the class comment at the top of `people_editor.cpp` (both say
  there is no "Add alumni" control and a hand-copied row is the normal way to add one); `tests/test_people_editor.cpp`'s
  `with_duplicate_alumni_identity` comment (same claim); `docs/known-issues.md`'s "A duplicate alumni identity
  is uneditable…" paragraph: the Add control now refuses a duplicate, so the remaining ways in are a row edit
  to another's (name, year) and a hand edit of the manifest.

- [ ] **Step 1:** Make those edits (comments and docs only).
- [ ] **Step 2:** `cmake --build build -j8 && ctest --test-dir build -j8 -R "clang_format_check"`. Expected: PASS.
- [ ] **Step 3:** Commit: `docs(people): adding people, and the duplicate rule`.
- [ ] **Step 4:** Put this text in your report for the CLAUDE.md maintainer (do not edit `CLAUDE.md`). Under
  "Read before changing anything", after the accounts/documents follow-ups entry:

  ```
  - `docs/superpowers/specs/2026-12-11-add-people-design.md` — adding a coach or an alumnus on
    `/admin/media/people`: one popup per kind, its page without JavaScript, and a new person unpublished
  ```

  And after the accounts-and-documents follow-ups paragraph:

  ```
  **Adding people** (spec `2026-12-11-add-people-design.md`) is complete. `/admin/media/people` has "+ Add
  coach" (`#staff-add`) after the last Staff row and "+ Add alumnus" (`#alumni-add`) after the last Alumni
  row, each opening `#staff-add-dialog` / `#alumni-add-dialog` (built in the screen's constructor), or
  `/admin/media/people/staff/new` / `/alumni/new` without JavaScript (exact compares in `admin_shell.cpp`'s
  dispatcher, `make_people_editor(ctx, people_view)`; everything else under `/admin/media/people/` the
  404). The rows and the Add form share one field builder (`add_staff_fields` / `add_alumni_fields` over
  `person_naming`), so the fields and the photo's words rules are one copy. Name is the only required field;
  a duplicate (name, role) or (name, grad_year) is refused at Add; a graduation year is blank (0) or a whole
  number 1900–2100. One `manifest_writer::save` per Add through `apply()`, no History; a new person starts
  unpublished, a coach at the highest ordinal + 1, an alumnus before the first lower graduation year. After
  Add the popup closes, "Added <name>. They are not on the site until you publish them." is announced and
  the focus is on the new row's Publish; the page without JavaScript returns to the list.
  ```
