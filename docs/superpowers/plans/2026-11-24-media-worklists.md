# Media Worklists and Image Picker Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Turn the admin dashboard's image lists into three actionable worklists resolved in popups, add an image picker to every image-key field, and make an image file publicly reachable only while it is in the image list.

**Architecture:** The media layer gains a `media/pending/` staging directory and a delete that removes files. A new `admin::media_worklist` module computes references, missing images, unlisted files and unused images. A native `<dialog>` widget (`ui::modal_dialog` plus `resources/js/dialog.js`) hosts the review popups and a two-tab picker (`admin::image_picker`). An admin-only `unlisted_resource` serves previews of unlisted files.

**Tech Stack:** C++23, Wt 4.15 (Wt::Dbo, SQLite), SCSS (roles), Catch2 with `Wt::Test`, Playwright with axe-core.

**Spec:** `docs/superpowers/specs/2026-11-24-media-worklists-design.md`

## Global Constraints

- Build with a job cap, never a bare `-j`: `cmake --build build -j8`. A bare `-j` ran this machine out of memory twice.
- Gates: `ctest --test-dir build` and `cd e2e && npm test`. Both must be green at every task's end.
- `touch` a restored source file before rebuilding (CLAUDE.md, "Testing traps"). Each new test must fail against deleted or mutated code before it is trusted.
- Every widget with text goes through `src/widgets/ui_text.hpp`. `add_table` needs a caption.
- Success and failure go through `status_region` (`announce` and `report`).
- Icons go through `src/widgets/icons.hpp`. No `title` attributes.
- Colours are `v.role(...)` only. A new colour on a new fill takes the four edits in CLAUDE.md (both role maps, `$contrast-pairs` in both palettes, `LIGHT_PAIRS`, the component). `scss_no_raw_colour` must stay green.
- Every new control that appears only after a click goes into `e2e/specs/a11y-states.spec.ts`'s `states`, with `present[]` selectors. Admin scans use `scanBothSchemes`.
- `media/` is never committed. Do not delete `northtown.db`. Do not touch the `northtown-testdrive` container.
- Image keys, alt text and file paths can name a person (tier 2). They never go into `northtown.db`, including `revision_db`, and never into a log line.
- Every manifest write goes through `media::manifest_writer`. No intermediate state may leave `validate_manifest` failing, because a manifest error disables all tier-2 reconciliation, takedowns included.
- A `gallery` section's `asset_key` is an album name, not an image reference.
- Uploads keep today's rules: JPEG/PNG, 8 MB (`media::max_upload_bytes`), alt text required, `media::strip_metadata`.
- The narrow breakpoint is 48rem. Below it the dialog fills the viewport.

## Review Focus

1. **Two admins working at once.** A row acted on after someone else already resolved it (the file is gone, or the key is now listed) is refused with a message saying so, and the row leaves the list. No crash, and nothing else is deleted. *Pinned in Task 4.*
2. **Adopting or uploading under a key that is already listed.** Adoption is refused, naming the existing key. An upload under an existing key replaces that image, as it does today. *Pinned in Tasks 1 and 4.*
3. **Odd files in `media/img/`** (`.DS_Store`, a name with spaces or non-ASCII, a non-image). They appear as unlisted, the preview encodes the path correctly, a non-image shows no picture, and Delete still works. *Pinned in Task 3.*
4. **A picker search with no matches, or an empty image list.** The picker says so in a sentence, not an empty grid. *Pinned in Task 5.*
5. **A popup closed mid-way and reopened** (Escape after a refused upload). It opens fresh, with no leftover error or half-filled field from last time. *Pinned in Task 5.*

---

### Task 1: Uploads stage in `pending/`; deleting an entry deletes its file

**Files:**
- Create: `src/media/media_store.hpp`, `src/media/media_store.cpp`
- Modify: `src/admin/media_editor.cpp` (`accept_upload`, `media_editor_screen::delete_asset` and its confirmation copy), `src/admin/media_editor.hpp`, `src/main.cpp` (startup), `tests/CMakeLists.txt`
- Test: `tests/test_media_store.cpp` (new), `tests/test_media_editor.cpp`

**Interfaces:**
- Produces (namespace `media`, `media_store.hpp`):
  - `inline constexpr std::string_view pending_dirname = "pending";`
  - `std::vector<std::string> finish_pending_uploads(manifest_writer& writer, const std::filesystem::path& media_dir);` finishes every entry whose `path` starts with `pending/` (copy to `img/`, flip `path`, delete the pending copy, each step skipped if already done). It returns key-free error messages.
  - `bool path_named_by_other_entry(const manifest_document& doc, const std::string& relative_path, const std::string& except_key);`
- Produces (namespace `admin`, `media_editor.hpp`):
  - `std::string delete_asset_and_file(const render_context& ctx, const std::string& key);` returns `""` on success. It writes the manifest first and deletes the file second, and keeps the file if another entry names it.

- [ ] **Step 1: Write the failing tests.** In `test_media_store.cpp`:
  - `"an upload's file is never in img/ before its entry exists"`: subclass `manifest_writer`, override `after_write_before_rescan` to record whether `img/<file>` exists at the first write, and assert it does not.
  - `"a finished upload names img/ and leaves nothing in pending/"`.
  - `"an entry left naming pending/ is finished at startup"`: seed a manifest whose entry has `path` `pending/x.png` with the file present, call `finish_pending_uploads`, then assert `path == "img/x.png"`, the file is in `img/`, `pending/` is empty, and `validate_manifest` passes.
  - `"finishing is idempotent when img/ already has the file"`.

  In `test_media_editor.cpp`:
  - `"deleting an asset deletes its file"`.
  - `"a file another entry names is kept"`.
  - `"re-uploading an existing key replaces its image"`.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "media_store|media_editor"`. Expected: the new cases FAIL.
- [ ] **Step 3: Implement.**
  - `accept_upload` writes the stripped bytes to `pending/<file>`, saves the entry with `path = "pending/<file>"`, then calls the same finishing routine `finish_pending_uploads` uses for that one key. A failure before the entry is saved removes the pending file. The filename collision check now compares against both `img/<file>` and `pending/<file>`.
  - `delete_asset` calls `delete_asset_and_file`. Its confirmation no longer says the file remains; it says the image file was deleted, or that it was kept because another entry names it.
  - In `main.cpp`, call `finish_pending_uploads` after the startup scan and log only counts and errors.
- [ ] **Step 4: Run** both gates. Expected: PASS.
- [ ] **Step 5: Docs.** In `docs/known-issues.md`, describe `media/pending/` and the five-step order, and add that an entry naming `pending/` is an unfinished upload. In CLAUDE.md, add `media/pending/` to the hazard paragraph beside `media/tasks/`.
- [ ] **Step 6: Commit** `feat(media): uploads stage in pending/; deleting an entry deletes its file`.

### Task 2: References, the three worklists, and the dashboard lists (no popups yet)

**Files:**
- Create: `src/admin/media_worklist.hpp`, `src/admin/media_worklist.cpp`
- Modify: `src/admin/dashboard_view.cpp`, `resources/scss/` (a `_worklist.scss` partial, imported from `northtown.scss`), `tests/CMakeLists.txt`
- Test: `tests/test_media_worklist.cpp` (new), `tests/test_dashboard_view.cpp` (or the dashboard's existing test file), `e2e/specs/admin.spec.ts`

**Interfaces:**
- Produces (namespace `admin`):
  ```cpp
  enum class reference_kind { section, robot, sponsor, gallery_entry, alumni };
  struct image_reference {
      reference_kind kind;
      std::string    key;        // the asset key referred to
      std::string    label;      // "Robot: Unnamed Robot (2025)", "Page: FRC, section 2", "Gallery: 2024", "Alumni photo"
      std::string    view_path;  // public path if published, else the admin editor path; /admin/media for gallery entries
      long long      owner_id;   // section, robot or sponsor id; 0 for manifest-held kinds
  };
  std::vector<image_reference> collect_image_references(content_db& content, const media::manifest_document& doc);
  struct missing_image { std::string key; std::vector<image_reference> uses; };
  struct unlisted_file { std::string relative_path; std::uintmax_t size; std::filesystem::file_time_type modified; };
  std::vector<missing_image> find_missing_images(const std::vector<image_reference>& refs, const media::manifest_document& doc);
  std::vector<unlisted_file> find_unlisted_files(const media::manifest_document& doc, const std::filesystem::path& media_dir);
  std::vector<asset_entry>   find_unused_images(const std::vector<image_reference>& refs, const media::manifest_document& doc);
  ```
  - `collect_image_references` skips `gallery` sections and empty keys.
  - `find_unlisted_files` scans regular files in `img/` and `pending/`, sorted, and excludes any path an entry names.
  - Each list is sorted by key or path.

- [ ] **Step 1: Write the failing tests** in `test_media_worklist.cpp`:
  - `"a gallery section's album name is not an image reference"`: a gallery section with `asset_key` `"2025"` gives no reference, and `"2025"` is not missing.
  - `"one key used in two places is one missing row with both uses"`.
  - `"a dangling alumni photo or gallery entry is missing"`.
  - `"a pending file named by an entry is not unlisted; one no entry names is"`.
  - `"an image used only by a gallery entry or an alumni photo is not unused"`.
  - `"a section on an unpublished page links to its editor; a published one to its page"`.

  For the dashboard, add a `Wt::Test` case: `"the dashboard lists each missing key as a list item with a View link"`. It asserts `#dashboard-missing li` count equals the missing count, and that no `p#dashboard-unresolved` comma paragraph remains.
- [ ] **Step 2: Run** `ctest --test-dir build -R "worklist|dashboard"`. Expected: FAIL.
- [ ] **Step 3: Implement** the module, then rebuild the dashboard's image section.
  - The count rows are renamed to "Images referenced but missing", "Image files not in the image list" and "Unused images".
  - Three `h2` sections follow: ids `dashboard-missing`, `dashboard-unlisted` and `dashboard-unused`. Each has a one-sentence explanation and a `<ul>`. An empty list gets a sentence instead, with ids `dashboard-missing-empty` and so on.
  - The unlisted explanation says the files are reachable by anyone who knows the address until they are deleted or added to the list. It replaces the false "They are not served".
  - Missing rows show the key, every use's label, and a `View` link per use.
  - Unused rows show a 44px thumbnail from `/asset/<path>` with empty alt (the key and alt text are beside it), plus the key and its alt text.
  - Unlisted rows show path, size and date. Their thumbnail arrives in Task 3.
  - Before computing the lists, the dashboard calls `media::finish_pending_uploads` (Task 1). If it returns errors, they are `report()`ed, saying that an upload is unfinished.
  - Find every other caller of `content_db::referenced_asset_keys()` and either move it to `collect_image_references` or document why the gallery album names are harmless there.
- [ ] **Step 4: e2e.** In `admin.spec.ts`, add `"the dashboard's three image lists are lists, and a gallery album is not reported missing"` (seeded content has gallery sections `"2025"` and so on). Add a route-sweep-independent `a11y-states` entry, `"/admin with all three image lists populated"`, which plants one unlisted file and one unused entry in the fixture media and removes them in `cleanup`.
- [ ] **Step 5: Run** both gates. Expected: PASS.
- [ ] **Step 6: Commit** `feat(admin): the dashboard's image problems are three worklists`.

### Task 3: The admin-only preview of unlisted files

**Files:**
- Create: `src/media/unlisted_resource.hpp`, `src/media/unlisted_resource.cpp`
- Modify: `src/paths.hpp` (`unlisted_prefix = "/unlisted/"`, added to `claimed_prefixes`, which then has 13 entries), `src/main.cpp`, `src/admin/dashboard_view.cpp` (unlisted thumbnails), `Caddyfile` (a warning comment that `/unlisted/*` must reach the app), `CLAUDE.md` (prefix list and count), `docs/known-issues.md` (cutover note), `tests/CMakeLists.txt`
- Test: `tests/test_unlisted_resource.cpp` (new), the seed-loader reserved-slug test, `e2e/specs/assets.spec.ts`

**Interfaces:**
- Consumes: `admin::find_unlisted_files` (Task 2).
  - Move it to `media` if a linking dependency on `admin` from `media` is wrong. If moved, keep the `admin` name as a forwarder, or update Task 2's callers in this task.
- Produces:
  - `class unlisted_resource : public Wt::WResource { public: unlisted_resource(std::filesystem::path media_dir, std::string db_path); static bool authorized(const auth::session_data&); static std::vector<std::pair<std::string,std::string>> hardened_headers(); };`
  - It is modelled on `attachment_resource`: session from the cookie via `auth::read_only_session_lookup`, and `administer_site` is required.
  - `std::string admin::unlisted_preview_url(const std::string& relative_path);` builds `/unlisted/` plus the percent-encoded relative path, one segment per path component.

- [ ] **Step 1: Write the failing tests:**
  - `"signed out, or without administer_site, is the ordinary 404"`.
  - `"a listed image is refused"`.
  - `"a path escaping img/ and pending/ is refused"` (`../manifest.json`, `img/../manifest.json`, absolute, `%2e%2e`).
  - `"every response, 404 included, carries no-store, private, nosniff and the CSP"`.
  - `"a file named with spaces and non-ASCII is served by its encoded URL"`.
  - `"unlisted is reserved as a page slug"`, extending the existing reserved-slug test.
- [ ] **Step 2: Run** `ctest --test-dir build -R "unlisted|seed"`. Expected: FAIL.
- [ ] **Step 3: Implement.**
  - It re-checks on every request that the file is currently unlisted, using a fresh `manifest_writer::load()` or `media_db`, never a cache.
  - The MIME type comes from the file's sniffed content (`media::sniff`). A non-image is answered 404, so no picture is shown for it and nothing non-image is ever served.
  - Dashboard unlisted rows get a 44px thumbnail via `unlisted_preview_url`. A non-image row shows a "Not an image" text badge instead.
- [ ] **Step 4: e2e.** In `assets.spec.ts`, add `"an unlisted file's preview is 404 signed out and for a coach without administer_site, 200 for an admin"`, using the existing credential fixtures. Add `"a .DS_Store and a spaced filename appear as unlisted rows"`.
- [ ] **Step 5: Run** both gates. Expected: PASS.
- [ ] **Step 6: Commit** `feat(media): an admin-only preview for files not in the image list`.

### Task 4: The dialog widget and the two review popups

**Files:**
- Create: `src/widgets/modal_dialog.hpp`, `src/widgets/modal_dialog.cpp`, `resources/js/dialog.js`, `resources/scss/_dialog.scss`, `src/admin/media_review.hpp`, `src/admin/media_review.cpp`
- Modify: `src/admin/media_editor.hpp` and `.cpp` (new free functions), `src/admin/dashboard_view.cpp`, `src/widgets/site_shell.cpp` (`require("/js/dialog.js?v=" BUILD_VERSION)`), `resources/scss/_variables.scss` and `tests/js/test_contrast.mjs` if a new fill is introduced, `tests/CMakeLists.txt`
- Test: `tests/test_modal_dialog.cpp`, `tests/test_media_editor.cpp`, `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Produces (namespace `ui`):
  ```cpp
  class modal_dialog : public Wt::WContainerWidget {   // renders <dialog aria-labelledby="<id>-title">
  public:
      modal_dialog(const std::string& id, const std::string& title);
      Wt::WContainerWidget* content();
      void open();                 // dialog.js: showModal()
      void close();                // dialog.js: close(); fires closed()
      Wt::Signal<>& closed();      // fires for close(), Escape, and the visible Close button alike
  };
  ```
  - `dialog.js` listens for the native `close` event and reports it to the server through a `JSignal` named `dialog-closed`, so an Escape is heard.
  - The visible Close button is built with `ui::add_icon_button`.
- Produces (namespace `admin`, `media_editor.hpp`; each returns `""` on success, `accept_upload`-style):
  - `std::string delete_unlisted_file(const render_context& ctx, const std::string& relative_path);` re-checks that the file is still unlisted and contained, and refuses otherwise.
  - `std::string adopt_unlisted_file(const render_context& ctx, const std::string& relative_path, const std::string& key, const std::string& alt_text, const std::string& credit);` applies the upload rules to the file's bytes and rewrites them stripped. A file in `img/` keeps its name. A file in `pending/` goes through Task 1's finishing routine. A key that is already listed is refused, naming it.
- Produces (`media_review.hpp`):
  - `void open_unlisted_review(ui::modal_dialog&, const render_context&, const unlisted_file&, std::function<void(bool resolved)> done);`
  - `void open_unused_review(ui::modal_dialog&, const render_context&, const asset_entry&, std::function<void(bool resolved)> done);`

- [ ] **Step 1: Write the failing tests.**
  - `Wt::Test` cases:
    - `"a modal_dialog renders a dialog element labelled by its heading"`.
    - `"closed() fires when the dialog-closed signal arrives"`.
  - `test_media_editor.cpp` cases:
    - `"deleting an unlisted file removes it"`.
    - `"deleting a file that became listed meanwhile is refused and deletes nothing"` (Review Focus 1).
    - `"adopting strips metadata and lists the file under its key"`.
    - `"adopting under an existing key is refused, naming it"` (Review Focus 2).
    - `"adopting an SVG or a file over 8 MB is refused with the rule it broke"`.
    - `"removing an unused image deletes entry and file"`.
- [ ] **Step 2: Run** `ctest --test-dir build -R "modal_dialog|media_editor"`. Expected: FAIL.
- [ ] **Step 3: Implement the widget, the script and the styles.**
  - Below 48rem, the dialog is `inset: 0; width: 100%; height: 100%; max-width: none; max-height: none`.
  - `::backdrop` uses a role.
  - Focus return is left to the browser, except where Step 4 says otherwise.
- [ ] **Step 4: Wire the dashboard.**
  - Unlisted and unused rows get a **Review** button that opens one shared `modal_dialog`.
  - Delete, Remove and Add to image list each ask for confirmation inside the dialog.
  - On success the dialog closes, the row is removed, the counts update, and focus moves to the next row's Review button, else the previous row's, else the section heading (`tabindex="-1"`, set by script only).
  - On Cancel or Escape, focus returns to the opening button.
  - A refusal stays in the dialog through its own `status_region`. If the refusal says the item is already gone, the row is removed when the dialog closes.
  - Without JavaScript, each Review button is replaced by a sentence saying review needs JavaScript and naming the file's path. Use the progressive-enhancement pattern `media_editor.cpp` adopted in the quick-fixes project.
- [ ] **Step 5: e2e.** In `admin.spec.ts`:
  - `"reviewing and deleting an unlisted file removes the row and focuses the next one"`.
  - `"Escape closes the review and returns focus to its button"`.
  - `"adopting an unlisted file lists it and it is served at /asset/"`.
  - `"removing an unused image makes its /asset/ address 404"`.
  - `"a deleted image's address answers 404"`.

  In `a11y-states.spec.ts`, add states for:
  - each review dialog open;
  - each confirmation;
  - the adopt form;
  - a refusal;
  - the dialog at 320px wide (the full-screen variant).

  Use `present` selectors such as `dialog[open][aria-labelledby]`. All of them are scanned in both schemes.
- [ ] **Step 6: Run** both gates. Expected: PASS.
- [ ] **Step 7: Commit** `feat(admin): review popups for unlisted and unused images`.

### Task 5: The image picker in four editors, and Add image on the dashboard

**Files:**
- Create: `src/admin/image_picker.hpp`, `src/admin/image_picker.cpp`, `resources/scss/_picker.scss`
- Modify: `src/admin/robot_editor.cpp` (beside `robot-hero-asset-key`), `src/admin/sponsor_editor.cpp` (beside `sponsor-logo-asset-key`), `src/admin/page_editor.cpp` (beside each section's asset-key field when `uses_field(asset_key)` and the type is not `gallery`), `src/admin/people_editor.cpp` (the alumni photo field), `src/admin/dashboard_view.cpp`, `tests/CMakeLists.txt`
- Test: `tests/test_image_picker.cpp` (new), `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: `ui::modal_dialog` (Task 4), `accept_upload` (Task 1).
- Produces (namespace `admin`):
  ```cpp
  enum class picker_tab { choose, add };
  struct picker_options {
      std::string title;                 // "Hero image for Unnamed Robot (2025)"
      std::string prefill_key;           // Add tab's key field
      picker_tab  initial_tab{picker_tab::choose};
      bool        show_choose_tab{true};
  };
  // Opens the picker in `dialog`. `chosen(key)` fires on Use <key> or after a successful upload.
  void open_image_picker(ui::modal_dialog& dialog, const render_context& ctx, const picker_options& options,
                         std::function<void(const std::string& key)> chosen);
  // Adds a "Choose image…" button after `field.control` that opens the picker and, on chosen(),
  // only sets the field's value. Nothing is saved.
  Wt::WPushButton* add_choose_image_button(Wt::WContainerWidget* parent, ui::modal_dialog& dialog,
                                           const render_context& ctx, const form_field& field, std::string title);
  ```
  - Every open rebuilds the dialog's content from scratch (Review Focus 5).

- [ ] **Step 1: Write the failing tests** (`Wt::Test`):
  - `"choosing a tile and Use fills the field and saves nothing"`: assert the field's value and an unchanged `content_db` row.
  - `"the search filters by key and by alt text"`.
  - `"a search with no matches, and an empty image list, each say so in a sentence"` (Review Focus 4).
  - `"reopening after a refused upload shows no error and empty fields"` (Review Focus 5).
  - `"a successful upload in the picker fires chosen with the new key"`.
- [ ] **Step 2: Run** `ctest --test-dir build -R image_picker`. Expected: FAIL.
- [ ] **Step 3: Implement the picker.**
  - Tabs follow the WAI-ARIA tab pattern: `role="tablist"`, arrow keys moving between tabs, `aria-selected`, and `aria-controls` panels. Arrow-key handling goes in `dialog.js` or a sibling script, never inline.
  - Tiles are buttons with `aria-pressed`, each containing an `<img>` with the asset's alt text, plus the key as text.
  - The Add tab reuses `accept_upload`, with the same fields and copy as `/admin/media`.
- [ ] **Step 4: Wire it in.**
  - Each of the four editors gets one shared `modal_dialog` and a `Choose image…` button per image-key field.
  - The dashboard's missing rows get **Add image**, which opens with `initial_tab = add`, `prefill_key = key` and `show_choose_tab = false`. Task 6 turns Choose on there.
  - On success the row leaves the list and focus moves as in Task 4.
  - Without JavaScript, each button is replaced by a sentence, as in Task 4.
- [ ] **Step 5: e2e.** In `admin.spec.ts`:
  - `"the picker fills the robot hero field; an edit typed elsewhere survives; nothing saves until Save"`.
  - One shorter case each for the sponsor, page-section and alumni fields.
  - `"Add image on a missing key uploads under that key and removes the row"`.

  In `a11y-states.spec.ts`, add states for:
  - the picker on Choose;
  - the picker on Add;
  - Choose with a search that matches nothing;
  - the picker at 320px.
- [ ] **Step 6: Run** both gates. Expected: PASS.
- [ ] **Step 7: Commit** `feat(admin): an image picker beside every image-key field`.

### Task 6: "Use an existing image instead" for a missing key

**Files:**
- Modify: `src/admin/media_worklist.hpp` and `.cpp`, `src/admin/dashboard_view.cpp`, `src/admin/image_picker.cpp`
- Test: `tests/test_media_worklist.cpp`, `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: `image_reference` (Task 2), `open_image_picker` (Task 5).
- Produces:
  ```cpp
  struct repoint_outcome {
      std::vector<image_reference> changed;
      std::vector<image_reference> skipped;      // already changed by someone else; left alone
      std::vector<image_reference> not_editable; // gallery entries: changed on /admin/media
      std::string                  error;        // a manifest or database failure; empty otherwise
  };
  repoint_outcome repoint_references(const render_context& ctx, const std::string& missing_key,
                                     const std::string& chosen_key, long long actor_user_id);
  ```
  - Per reference, it re-reads the row fresh and changes `asset_key` only if it still equals `missing_key`. That compare-and-set is the concurrency check, since content edits have no version column.
  - Section, robot and sponsor changes go through `update_section`, `update_robot` and `update_sponsor`. Each records one `revision_db` entry using the editor's own snapshot (`to_json(page_snapshot)` for a section's page) and a summary such as `"Changed the image from <missing> to <chosen>"`.
  - The summary carries keys, which the robot and sponsor editors already record for hero and logo changes. Do not record more than those editors do.
  - Alumni changes are one `manifest_writer` save with no revision.
  - Gallery entries go into `not_editable`.

- [ ] **Step 1: Write the failing tests:**
  - `"re-pointing changes every editable reference and records one revision each"`.
  - `"a reference changed meanwhile is skipped, not overwritten"`.
  - `"gallery entries are reported, not changed"`.
  - `"re-pointing to the missing key itself or to a key not in the image list is refused"`.
- [ ] **Step 2: Run** `ctest --test-dir build -R worklist`. Expected: FAIL.
- [ ] **Step 3: Implement.**
  - The dashboard's Add image opens with `show_choose_tab = true`.
  - Choosing shows an in-dialog summary before anything changes: how many references and where, and any gallery entries that will not change. A **Use <key> for all of these** button then calls `repoint_references`.
  - The result is announced, listing what changed, was skipped, or was not editable.
  - The row leaves the list only if nothing still refers to the missing key.
- [ ] **Step 4: e2e.** In `admin.spec.ts`, add `"choosing an existing image for a missing key re-points the robot and the page section and records history"`. In `a11y-states.spec.ts`, add the re-point summary state.
- [ ] **Step 5: Run** both gates. Then update `docs/known-issues.md`:
  - what the popups do not do (no bulk delete, no undo, gallery entries not re-pointed);
  - that already-unlisted files are public until deleted.

  Update CLAUDE.md with one sub-project line and a pointer to this spec under "Read before changing anything".
- [ ] **Step 6: Commit** `feat(admin): use an existing image for a missing key`.
