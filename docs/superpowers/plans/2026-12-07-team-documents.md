# Team Documents Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A members-only `/documents` page of files under headings, each document open to the roles a
coach chose, managed in a new Site admin Documents tab and downloaded through a checked `/document/<id>`.

**Architecture:** A new `documents` database domain and `src/documents/` module (rows, the visibility
rule, the file store), a download resource mounted at `/document/` like `/attachment/`, a read-only
page routed before page lookup like `/notifications`, and an admin screen in the Content row. One
file-type list moves to `src/media/file_types.hpp` and is shared with task attachments.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2 under ctest, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-07-team-documents-design.md`

## Global Constraints

- **Build and test:** `cmake --build build -j8` (never bare `-j`; JS/SCSS also `--target copy_resources`);
  run unit binaries directly; full ctest `ctest --test-dir build -j8`. e2e one spec at a time on port
  9120 in the background; a single a11y state needs its fixture: `-g "provisions a coach|<state>"`.
  Never `pgrep -f`/`pkill -f` on a pattern; a stray server: `ss -ltnp`, kill by pid.
- **TDD:** watch every behavior test fail first. `touch` a restored source before rebuilding.
- **Selected roles, not a hierarchy:** a document's set is any non-empty mix of student, parent,
  mentor, coach, admin. `administer_site` holders see every document.
- **Refusal is the ordinary 404:** signed out, a role not in the set, a missing id, a bad path — the
  same response, never 403 or a sign-in prompt.
- **Files byte for byte:** no `media::prepare_upload`, no `strip_metadata`, no shrink, no SVG clean.
  Stored as `media/documents/<id>.<kind>`, never the uploaded name. Paths from outside go through
  `media::resolve_within`.
- **Not site images:** nothing under `media/documents/` reaches the manifest, picker, tray, worklists,
  `/unlisted/`, History or `--export-content`.
- **Every download:** `Content-Disposition: attachment`, `X-Content-Type-Options: nosniff`,
  `Cache-Control: private, no-store`, and attachment_resource's CSP
  (`default-src 'none'; style-src 'unsafe-inline'; sandbox`).
- **Shared utilities only** (CLAUDE.md "Shared utilities"): `ui::add_button`, `ui::form_checkbox`,
  `ui::confirm_popup` / `add_inline_confirmation`, `ui::modal_dialog`, `dirty_form.hpp`,
  `status_region.hpp`, `ui::add_table` with a caption, `ui::page_link`, `ui::set_plain_text`,
  `ui::actor_check` / `admin::refresh_actor`, `db::open_domain`, `db::begin_immediate` /
  `db::read_then_write`, `media::server_refused_sentence`, `admin::add_upload_preview`. A second copy of
  any is the mistake they exist to prevent.
- **Docs in the same commit as the rule:** CLAUDE.md, the spec, `docs/known-issues.md`, README,
  `Caddyfile`. American spelling ("color", "center").
- **Commits** end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

**Exact copy** (used verbatim where named below):
- Role labels, in this order: "Students", "Parents", "Mentors", "Coaches", "Admins".
- `/documents` heading "Documents"; empty: "There are no documents for you yet."
- A coach's line under a document their own role is not ticked for: "Visible to: <labels joined by
  text::join_and>".
- Upload note: "Files are shared exactly as uploaded, including any location a camera saved in a photo."
- Refusals: "Give the document a title." · "Choose at least one role." · "Choose a heading." ·
  "Choose a file to upload." · "That file type is not accepted. Accepted: PDF, Word, Excel, PowerPoint,
  CSV, text, STEP, STL, F3D and images (JPEG, PNG, WebP, SVG)." · "That file is named as an image but
  is not one." · "Give the heading a title." · "Move or delete its documents first." · "That document no
  longer exists." · "That heading no longer exists." · "The document could not be saved just now, so
  nothing was added. Try again in a moment."
- Delete questions: "Delete <title>?" / explanation "Members will no longer be able to download it.";
  "Delete the heading <title>?".

## Review Focus

- **A role removed mid-session:** a student who could download a document loses the role's tick (or
  their role changes); the next request to the same `/document/<id>` is the 404, and `/documents`
  drops it at the next load. Pinned in Task 3 and Task 4.
- **Two coaches at once:** one deletes a heading or document while the other edits, moves or deletes
  it; the second gets "That document/heading no longer exists." and the screen redraws, never an
  exception ending the session. Pinned in Task 5.
- **Awkward file names:** "Permiso de excursión.pdf", `a"b.pdf`, a name with CR/LF, a 200-character
  name; the download offers a safe name and no header is injected. Pinned in Task 3.
- **A failed file write:** the disk refuses `media/documents/<id>.<kind>`; no row is left without a
  file, and the coach sees the could-not-be-saved sentence. Pinned in Task 2.
- **A parent with nothing to see:** headings with nothing visible are hidden and the empty sentence
  shows; the member area still offers Documents. Pinned in Task 4.

---

### Task 1: One file-type list, shared with task attachments

**Files:**
- Create: `src/media/file_types.hpp` (header-only, no Wt)
- Modify: `src/tasks/attachment_guard.hpp/.cpp` (drop `allowed_extensions`, read the new list),
  `src/tasks/attachment_resource.hpp/.cpp` (drop its own `allowed_kinds` copy and `mime_for_kind`'s
  table, read the new list), the task attachment help text that lists types
- Test: `tests/test_file_types.cpp` (new, add to `tests/CMakeLists.txt`), existing
  `test_attachment_guard.cpp`, `test_attachment_resource.cpp`

**Interfaces — Produces:**
```cpp
namespace media {
  // Non-image kinds, lower-case extension without the dot.
  inline constexpr std::array<std::string_view, 9> file_kinds{
    "pdf", "docx", "xlsx", "pptx", "csv", "txt", "step", "stl", "f3d"};
  inline constexpr std::array<std::string_view, 4> image_file_kinds{"jpeg", "png", "webp", "svg"};
  bool is_file_kind(std::string_view kind);              // file_kinds only
  bool is_served_kind(std::string_view kind);            // file_kinds or image_file_kinds
  std::optional<std::string> file_kind_for_name(std::string_view client_filename); // ".PDF" → "pdf"; ".jpg" → nullopt (images are sniffed)
  std::string_view mime_for_kind(std::string_view kind); // docx: application/vnd.openxmlformats-officedocument.wordprocessingml.document,
                                                         // xlsx: ...spreadsheetml.sheet, pptx: ...presentationml.presentation,
                                                         // pdf application/pdf, csv text/csv, txt text/plain, images image/<x> (svg image/svg+xml),
                                                         // step/stl/f3d and anything else application/octet-stream
  std::string_view type_label(std::string_view kind);    // "PDF", "Word", "Excel", "PowerPoint", "CSV", "Text", "STEP", "STL", "F3D", "JPEG", "PNG", "WebP", "SVG"
}
```

- [ ] **Step 1: Write the failing tests** in `tests/test_file_types.cpp`: every kind in each array is
  `is_served_kind`; `file_kind_for_name("Slip.DOCX") == "docx"`, `("x.exe") == nullopt`,
  `("noext") == nullopt`, `("a.tar.pdf") == "pdf"`, `("photo.jpg") == nullopt`; each `mime_for_kind`
  above; each `type_label`. In `test_attachment_guard.cpp`: `accept_attachment("plan.docx", bytes, max)`
  is accepted with kind "docx" (it is refused today).
- [ ] **Step 2: Run** `build/tests/test_file_types` and `build/tests/test_attachment_guard`. Expected: build
  error / the docx case FAILS.
- [ ] **Step 3: Implement** `file_types.hpp`; make `accept_attachment` and `attachment_resource` read it
  (attachment_resource's `allowed_kinds` / `is_allowed_kind` become `media::is_served_kind`, its
  `mime_for_kind` forwards to `media::mime_for_kind`). The task help text names the new types.
- [ ] **Step 4: Run** both binaries and full ctest. Expected: all pass.
- [ ] **Step 5: Commit** — `feat(media): one file-type list; task attachments take Word, Excel and PowerPoint`.
  Update CLAUDE.md's task-attachment allow-list sentence ("STEP, STL, F3D, PDF, CSV, TXT") in the same
  commit, and add a Shared utilities entry for `file_types.hpp` (keep the `_variables.scss` entry last;
  bump the header count to forty-five).

---

### Task 2: The documents domain — rows, the visibility rule, the file store

**Files:**
- Create: `src/documents/document.hpp` (role set, visibility, entries), `src/documents/document_db.hpp/.cpp`,
  `src/documents/document_store.hpp/.cpp` (row and file together), and their CMake wiring
- Modify: `src/paths.hpp` (`documents_path = "/documents"`, `documents_prefix = "/documents/"`,
  `document_prefix = "/document/"`, both prefixes in `claimed_prefixes`, now eighteen)
- Test: `tests/test_document_db.cpp`, `tests/test_document_store.cpp`, `tests/test_paths.cpp` (reserved
  slugs gain `documents` and `document`)

**Interfaces — Consumes:** Task 1's `media::is_served_kind`, `file_kind_for_name`. **Produces:**
```cpp
namespace documents {
  using role_set = std::uint8_t;                         // bit (1 << int(auth::role))
  constexpr role_set role_bit(auth::role r);
  bool may_open(const auth::session_data& s, role_set roles); // logged_in && (administer_site || roles has s.user_role)
  std::string visible_to_line(role_set roles);           // "Visible to: Students and Parents"
  struct heading_entry  { long long id; std::string title; int position; };
  struct document_entry { long long id; long long heading_id; std::string title, description, display_name, kind;
                          std::int64_t size_bytes; role_set roles; int position; Wt::WDateTime uploaded_at; long long uploaded_by; };
  enum class document_error { not_found, heading_not_found, heading_not_empty, empty_title, no_roles, busy, file_failed };
  std::string sentence_for(document_error);              // the plan's exact copy
  struct document_fields { long long heading_id; std::string title, description; role_set roles; };
  struct new_document    { document_fields fields; std::string client_filename; long long uploaded_by; };
  enum class move { up, down };

  class document_db {                                    // domain "documents", db::open_domain, own session + connection
  public:
    explicit document_db(const std::string& db_path);
    std::vector<heading_entry>  headings();              // by position
    std::vector<document_entry> documents();             // by heading position, then position
    std::optional<document_entry> find(long long id);
    std::expected<long long, document_error> add_heading(std::string_view title);   // appended last
    std::expected<void, document_error> rename_heading(long long id, std::string_view title);
    std::expected<void, document_error> move_heading(long long id, move m);         // at an end: no change, no error
    std::expected<void, document_error> delete_heading(long long id);               // heading_not_empty while documents remain
    std::expected<void, document_error> update_document(long long id, const document_fields& f); // a new heading appends it last there
    std::expected<void, document_error> move_document(long long id, move m);        // within its heading
  };
  struct accepted_document { std::string kind; std::string bytes; std::string display_name; };
  // Sniff first (media::sniff): an image of any name is its image kind; a name claiming jpg/jpeg/png/webp/svg
  // that does not sniff as one is refused ("named as an image but is not one"); else file_kind_for_name.
  std::expected<accepted_document, std::string> accept_document(std::string_view client_filename, std::string_view bytes);
  // Row and file. add: insert the row (write lock), write media/documents/<id>.<kind> (created on first use),
  // and on a write failure delete the row and answer file_failed. remove: under the write lock find the row,
  // remove the file (missing file is fine), delete the row; a Wt::Dbo::Exception answers busy, never throws.
  std::expected<long long, document_error> add_document(document_db&, const std::filesystem::path& media_dir,
                                                        const new_document&, const accepted_document&);
  std::expected<void, document_error> remove_document(document_db&, const std::filesystem::path& media_dir, long long id);
  std::filesystem::path stored_path(const std::filesystem::path& media_dir, long long id, std::string_view kind);
}
```
Titles are trimmed (`text::trim_copy`); an empty one is `empty_title`; `roles == 0` is `no_roles`; a
missing heading is `heading_not_found`. Every read-then-write takes the write lock first.

- [ ] **Step 1: Write the failing tests.** `may_open`: each of the five roles against a set holding only
  it (true) and a set without it (false); a coach (holding `administer_site`) and an admin against a set
  of only `parent` (true); signed out (false). `visible_to_line(bit(student)|bit(parent)) == "Visible to:
  Students and Parents"`. db: headings and documents order; `move_heading` up from first is a no-op;
  `delete_heading` with a document is `heading_not_empty`; `update_document` to another heading lands
  last; `rename_heading("  ")` is `empty_title`; a document's roles round-trip every subset. Store: an
  added document's file is `<id>.<kind>` with the exact bytes (a JPEG with EXIF keeps its EXIF);
  `accept_document("logo.png", <not a png>)` refused with the exact sentence; `("setup.exe", …)` refused
  with the type sentence; `("plan.docx", …)` accepted; a read-only `media/documents/` (permissions
  0500) makes `add_document` answer `file_failed` and leaves no row; `remove_document` under a write held
  longer than `db::busy_timeout_ms` answers `busy`, keeps row and file, and does not throw (use
  `tests/held_write.hpp`'s `run_under_held_write` with its `hold` argument); `move_document` under a
  short held write succeeds. Paths: `reserved_slugs()` contains "documents" and "document". Not site images: a file written to `media/documents/` is not listed by the dashboard's unlisted-file scan (whatever function `/admin/worklists/unlisted` lists from) nor offered by the picker's Choose tab source (pin both with one test each in their existing test files).
- [ ] **Step 2: Run** the three binaries. Expected: build errors, then FAIL.
- [ ] **Step 3: Implement.** Storage of `role_set` is one integer column (the spec leaves it to the
  builder; a bit set keeps a document one row).
- [ ] **Step 4: Run** them and full ctest. Expected: pass.
- [ ] **Step 5: Commit** — `feat(documents): rows, roles and the file store`. CLAUDE.md: the domain list
  (an eighth domain, `documents`, from `createTables()` at its baseline, no migration yet; the first
  column added needs the `pragma_table_info` guard), the `media/documents/` hazard (outside git, never
  file-served, neutral names, do not hand-copy files), the do-not-delete-`northtown.db` list, and
  `claimed_prefixes`' count and list.

---

### Task 3: The download, `/document/<id>`

**Files:**
- Create: `src/documents/document_resource.hpp/.cpp`
- Modify: `src/main.cpp` (mount beside `attachment_resource`), `Caddyfile` (a CUTOVER BLOCKER comment
  for `/document/*` as for `/attachment/*`; no `file_server`), `README.md`, `docs/known-issues.md`
- Test: `tests/test_document_resource.cpp`

**Interfaces — Consumes:** Task 2's `document_db::find`, `may_open`, `stored_path`; Task 1's
`media::mime_for_kind`. **Produces:** `class document_resource : public Wt::WResource {
document_resource(std::filesystem::path media_dir, std::string db_path); static std::optional<long long>
parse_document_id(const std::string& request_path); static std::string disposition_for(std::string_view
display_name, std::string_view kind); }`.

The session is read as `attachment_resource` reads it (`auth::read_only_session_lookup` over the
session cookie), on every request, with the row read fresh. The id path is digits only (`"/12"`,
`"12"`); anything else, a missing row, a missing file, or `!may_open` is the same 404 with the hardened
headers. The disposition is `attachment; filename="<ASCII fallback>"; filename*=UTF-8''<percent-encoded>`:
reuse attachment_resource's filename sanitizer for the fallback (move it to a shared function both call,
never a copy), an empty fallback becomes `document.<kind>`, and the encoded form keeps the real name.

- [ ] **Step 1: Write the failing tests:** `parse_document_id` accepts "/12" and "12", refuses "", "/0",
  "/-1", "/12/x", "/12.pdf", "/1e3", "/12%00"; a request signed out → 404; a parent for a parent-only
  document → 200 with the exact bytes, `Content-Type` from `mime_for_kind`, the disposition, `nosniff`,
  `Cache-Control: private, no-store` and the CSP; a student for it → 404, byte-identical to the
  missing-id 404; the same student after the set gains `student` → 200; a coach → 200 though the set
  lacks coach; a row whose file was deleted → 404; `disposition_for("Permiso de excursión.pdf", "pdf")`
  has `filename*=UTF-8''Permiso%20de%20excursi%C3%B3n.pdf`; a name with `"`, `\`, CR and LF yields a
  header with none of them in the fallback; a 200-character name stays one header line.
- [ ] **Step 2: Run** `build/tests/test_document_resource`. Expected: FAIL.
- [ ] **Step 3: Implement and mount.**
- [ ] **Step 4: Run** it and full ctest. Expected: pass.
- [ ] **Step 5: Commit** — `feat(documents): /document/<id>, checked on every request`, with the Caddyfile,
  README (reverse-proxy note) and known-issues (`/document/` must never be file-served) entries, and
  CLAUDE.md's `claimed_prefixes` paragraph describing `document` and `documents`.

---

### Task 4: `/documents` and the member area's link

**Files:**
- Create: `src/documents/documents_view.hpp/.cpp`
- Modify: `src/northtown_app.hpp/.cpp` (`bool try_documents_path(const std::string& path)`, dispatched
  before page lookup beside `try_notifications_path`; the member area's `add_link(paths::documents_path,
  "Documents", "member-documents")` for every signed-in role), `src/widgets/member_area_focus.hpp`
  (`member-documents` among the controls a rebuild refocuses), `resources/scss` as needed
- Test: `tests/test_documents_view.cpp` (`Wt::Test::WTestEnvironment`), `tests/test_member_area_focus.cpp`,
  `e2e/specs/documents.spec.ts` (new), `e2e/specs/no-sideways-scroll.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces — Consumes:** Task 2's `document_db`, `may_open`, `visible_to_line`; Task 1's `type_label`.
**Produces:** `class documents_view : public Wt::WContainerWidget { documents_view(const render_context&,
documents::document_db&); }` — one `h1` "Documents" (`#documents-heading`), an `h2` per heading with
anything visible, a `ul` of documents: the title as a `ui::page_link` to `/document/<id>` (a download,
not marked new-tab), the description, "<type label>, <size>" (size as "820 KB" / "1.2 MB"), and, for an
`administer_site` holder when their own role is not in the set, `visible_to_line`. Nothing visible:
`#documents-empty` "There are no documents for you yet." `/documents` and `/documents/` signed out,
and any `/documents/<anything>`, are the ordinary 404.

- [ ] **Step 1: Write the failing tests.** Widget: a parent sees only parent documents, under their
  headings, in order; a heading with nothing for them is absent; nothing at all shows the empty
  sentence; a coach sees all and the Visible-to line only where coach is unticked. Focus:
  `control_holding("member-documents", …)` keeps it. e2e `documents.spec.ts` (seed rows and files
  through a fixture writing to the e2e database and `media/documents/`, as other specs seed): a parent
  sees the parent document and downloads it (the response body equals the bytes); a student does not
  see it and gets the 404 at its address; signed out `/documents` is the 404; the member area shows
  Documents for a parent, a student and a coach; the same flows with `javaScriptEnabled: false`.
  `no-sideways-scroll.spec.ts`: `/documents` in its list. `a11y-states.spec.ts`: "documents page, empty"
  and "documents page, with documents" for a parent.
- [ ] **Step 2: Run** the unit binaries and `documents.spec.ts`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** them, full ctest, and `no-sideways-scroll.spec.ts`. Expected: pass.
- [ ] **Step 5: Commit** — `feat(documents): the members' Documents page`. CLAUDE.md: `/documents`
  routing (with the `/attendance` trap note: nothing may be mounted under `/documents/`).

---

### Task 5: The Site admin Documents tab — headings and the list

**Files:**
- Create: `src/admin/documents_admin.hpp/.cpp`
- Modify: `src/admin/admin_routes.hpp/.cpp` (`screen::documents`, path `/admin/documents`, label
  "Documents", `tab_group::content`, last in the Content row; `may_open` for `administer_site` only),
  the admin shell's screen factory
- Test: `tests/test_documents_admin.cpp`, `tests/test_admin_routes.cpp`, `e2e/specs/documents-admin.spec.ts` (new)

**Interfaces — Consumes:** Task 2's `document_db` and `remove_document`. **Produces:**
`class documents_admin : public Wt::WContainerWidget` with `void reload();` and the ids below, which
Task 6 adds the forms to.

The screen: `h2`-level sections per heading (title, Rename…, Move up, Move down, Delete…), each with a
captioned table of its documents (title, type and size, roles as labels, Move up, Move down, Edit…,
Delete…), then "+ Add heading" and "+ Add document" (`#documents-add-heading`, `#documents-add`;
the latter Task 6 wires). Ids: `documents-heading-<id>`, `documents-heading-up-<id>` / `-down-<id>` /
`-rename-<id>` / `-delete-<id>`, `documents-row-<id>`, `documents-up-<id>` / `-down-<id>` /
`-edit-<id>` / `-delete-<id>`. Add and Rename heading are a `ui::modal_dialog` form (field
`#documents-heading-title`) or `/admin/documents/headings/new` and `/admin/documents/headings/<id>`
without JavaScript; deletes are `ui::confirm_popup` (in place without JavaScript, or
`/admin/documents/<id>/delete` and `/admin/documents/headings/<id>/delete`). Every press re-checks with
`admin::refresh_actor` and `administer_site`, returns at once on sign-out, and answers a
`document_error` through the status region with `sentence_for`, then reloads. Move buttons refocus with
`ui::focus_in_place` on the same control (or its neighbor at an end).

- [ ] **Step 1: Write the failing tests.** Routes: `may_open(screen::documents)` true for
  `administer_site`, false for a drafter, an uploader and a student; the Content row lists Documents
  last. Widget: headings and rows in order with the ids; Move down then Move up restores order; deleting
  a heading with documents reports "Move or delete its documents first."; a document deleted by another
  session before Delete is confirmed reports "That document no longer exists." and the row is gone; the
  same for a heading renamed after another session deleted it. e2e `documents-admin.spec.ts`: a coach
  adds two headings, reorders them, renames one, deletes the empty one; the tab is a 404 for a drafter.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** them, full ctest, `admin.spec.ts`. Expected: pass.
- [ ] **Step 5: Commit** — `feat(admin): the Documents tab's headings and list`. CLAUDE.md: the admin bar's
  Content row now ends "· People · Documents", and the `access_of` table.

---

### Task 6: Adding and editing a document

**Files:**
- Modify: `src/admin/documents_admin.hpp/.cpp`; `docs/future-work.md` (remove "Team documents");
  CLAUDE.md (a "Team documents" paragraph among the completed sub-projects naming the spec)
- Test: `tests/test_documents_admin.cpp`, `e2e/specs/documents-admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`,
  `e2e/specs/no-sideways-scroll.spec.ts`

**Interfaces — Consumes:** Task 2's `accept_document`, `add_document`, `update_document`; Task 5's screen.

One form, in a `ui::modal_dialog` (`#documents-dialog`) or `/admin/documents/new` and
`/admin/documents/<id>` without JavaScript: File (`#documents-file`, a `WFileUpload` with
`admin::add_upload_preview`; adding only, never on edit), Title (`#documents-title`), Description
(`#documents-description`, one line, optional), Heading (`#documents-heading-select`, defaulting to the
heading whose "+ Add" was pressed or the first), "Who can open it" as a `fieldset` of five
`ui::form_checkbox` (`#documents-role-<student|parent|mentor|coach|admin>`, the plan's labels), the
upload note (`#documents-upload-note`) when adding, and Save tracked by `dirty_form.hpp`. Upload and the
first save are one press: the file is accepted (`accept_document`), then `add_document`. The largest
file is `tasks::attachment_ceiling_mb()` MB ("This file is larger than the limit of N MB."); a request
over `max-request-size` is `fileTooLarge` → `media::server_refused_sentence("uploaded")`. Refusals mark
their field and say the plan's sentence; the typing is kept. "+ Add document" with no heading yet says
"Add a heading first." and opens nothing.

- [ ] **Step 1: Write the failing tests.** Widget: Save with no title, no role, or no file reports each
  exact sentence on its field and keeps the rest; a valid add creates the row and the file; edit changes
  title, description, heading and roles and never offers a file field; `fileTooLarge` reports the server
  sentence at a set `request_limit_guard` size. e2e: a coach uploads a PDF for Parents only; a parent
  downloads it from `/documents`; a student does not see it; the coach edits it to add Students and the
  student now downloads it; the coach deletes it and the parent's link is now the 404; all again without
  JavaScript. a11y-states: "documents admin, add dialog open", "… with a refusal", "… delete question
  open", "… heading rename dialog open", and the no-JavaScript add page. no-sideways-scroll:
  `/admin/documents` and `/admin/documents/new`.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** them, full ctest, `documents.spec.ts`, `documents-admin.spec.ts`, `a11y-states.spec.ts`.
  Expected: pass.
- [ ] **Step 5: Commit** — `feat(admin): adding and editing a document`, with the future-work removal and
  the CLAUDE.md paragraph.
