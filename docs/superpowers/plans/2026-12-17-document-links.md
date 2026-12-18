# Links as Team Documents Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking. **Execution: subagent-driven.**

**Goal:** A team document can be a link to a page (an address, a Title, an optional Description, a Heading and "Who can open it") as well as an uploaded file. It sits among the files on `/documents` and on the Documents tab, and it moves, drags, edits, deletes and highlights exactly as a file does.

**Architecture:** A link is a `document` row with `kind = "link"`, a new `url` column (documents v3, `pragma_table_info`-guarded) and no stored file. The address rule is `links::website_from` (the sponsor website's rule), wrapped once in `documents::link_address_from` with the document's own limits and sentences. `document_db` gains `insert_link`, and `update_document` and `remove_document` learn the link case. `/document/<id>` refuses a link before any file step. `/documents` draws a link through `ui::mark_external` with its host where a file shows its type and size. `document_form` gains a File / Link choice (radios, CSS-switched parts with scripts, both parts without), and Edit never offers the choice. Highlights, the bell and the glow already work on rows, so they need tests and no code.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2/ctest (Wt::Test), SCSS, Playwright e2e with axe.

**Spec:** `docs/superpowers/specs/2026-12-17-document-links-design.md` (short; read it whole). Background: `2026-12-07-team-documents-design.md`, `2026-12-15-document-highlights-design.md`.

**Branch:** `feat/document-links` off `main` (worktree per superpowers:using-git-worktrees; another agent works on `feat/task-checklists` in the main tree, so never touch its git state).

## Global Constraints

- A document is **a file or a link**. A link has an address, a Title, an optional one-line Description, a Heading and "Who can open it". Edit… changes any of them. **A file never becomes a link, and a link never becomes a file**: `update_document` never writes `kind`.
- **The address** accepts `https://` and `http://` in any case. A bare host-and-path (`firstinspires.org/…`) is completed to `https://` by **`links::website_from`** (`src/links.hpp`), the sponsor website's rule: never a second copy. Anything else (`javascript:`, `file:`, `mailto:`, a relative path, no host) is refused **on the field**. It is stored as typed once completed (trimmed, case kept).
- **On `/documents`** a link sits among its heading's files in the same order (one `position` sequence). Its title is drawn by **`ui::mark_external`** (new tab, the external-link icon, "opens in a new tab"), never a hand-set `target`. Where a file says "PDF, 2 MB", a link says its host ("frc-manual.firstinspires.org").
- **"Who can open it" for a link only hides it.** A role not ticked never sees the link on `/documents` or in the Highlighted section. The form says so beside the address. **`/document/<id>` for a link is the ordinary 404, byte for byte**, for every viewer, coaches included.
- **Deleting a link removes only the row.** No file step runs for a link.
- Highlights, the bell's document row and the Documents link's glow count a link like a file (`documents::highlights_for` is kind-blind and stays so).
- Schema: `documents` goes from v2 to **v3**, adding `document.url` (`text not null default ''`) under a `pragma_table_info` guard. A link row has `kind = "link"`, `size_bytes = 0`, `display_name = ""` and no file in `media/documents/`. Rolling back past v3 means restoring the upgrade's backup (CLAUDE.md's migration paragraph).
- Ids follow the `documents-*` spelling. Every button goes through `ui::add_button` and every form row through `ui::add_form_actions` (Cancel first, the act last). Every question goes through `ui::confirm_popup` / `ui::add_inline_confirmation`. Text goes through `ui::set_plain_text` / `ui::add_paragraph`. No `<dialog>`, `<details>` or `<summary>` is created in an Ajax update. No `Wt::JSlot`. Copy is American English. No raw colours outside `_variables.scss` / `_contrast.scss`.
- Build with `cmake --build build -j8`, never a bare `-j`. Never two builds or ctests at once, or a build during an e2e run.
- **Never** `pgrep -f` / `pkill -f`, and never an `until ! pgrep` / `while pgrep` waiter loop. Wait on a PID or task id, and stop only processes you started.
- e2e: one file at a time, named with no `--project`, with `--no-deps`, and `-g` naming the file's fixture test (`documents-admin.spec.ts`: "claims the account"; `documents.spec.ts` sets up in `beforeAll`). For `a11y-states.spec.ts`, use no `--no-deps`. Never `--repeat-each`. **Never run `npm test`**: the controller runs it.
- TDD: see each test fail before writing the code that passes it. Every new C++ test case's name starts with `document links: `, so `ctest --test-dir build -R "document links"` runs them all. Run clang-format 21 on changed lines only (`git clang-format`; `scripts/format.sh FILE` for a file the branch adds). `ctest`'s `clang_format_check` must pass.
- Commit messages end with a blank line then `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. No push, no merge. **Never edit CLAUDE.md**: report suggested wording instead (Task 6).

## Review Focus

1. **A link to an address with a space or a control character pasted in** (`https://example.org/a b`, a trailing newline from a copy): the trailing whitespace is trimmed and accepted. An inner space or any control byte is refused on the field, because an href passes through Wt as written. Task 1 (`link_address_from` cases).
2. **A row that holds a bad `url`** (hand-edited database, or a value that predates the rule): `/documents` never draws it as an `href`; the title shows as plain text. The data layer refuses to write one (`bad_address`). Task 2 (`insert_link` / `update_document` refusals) and Task 3 (`"document links: a stored address that is not a web address is drawn unlinked"`).
3. **Without scripts, an address typed while "A file" is still chosen**: the chosen radio decides, so the refusal is the file's ("Choose a file to upload."). The typed address stays in its field, and nothing is added. Task 4 (`"document links: without scripts the chosen radio decides, and the other part's typing is kept"`).
4. **A coach opening `/document/<link id>`** (administer_site sees every document): still the ordinary 404, byte for byte the same as a missing id. A stray `media/documents/<id>.link` file is never served. Task 2 (resource test).
5. **Deleting a link whose id matches a file name left in `media/documents/`** (an orphan `<id>.pdf` from a delete whose file step failed): the link's delete touches no file. Task 2 (`"document links: deleting a link removes the row and touches no file"`).

## Spec gaps (rulings)

- **Length:** an address may be at most **2,000 bytes** after completion. Beyond that it is refused: "An address can be at most 2,000 characters."
- **Whitespace and control characters:** after the trim, any byte that `links::has_control_or_space` flags refuses the address, with the not-a-web-address sentence.
- **A bare word with no dot** (`localhost`) is refused, as `website_from` refuses it. `http://localhost:9000/x` typed in full is accepted.
- **The host shown** is the one a browser goes to (`links::detail::host_of`): userinfo and port dropped, lower-cased, `www.` kept. If no host can be read, it falls back to "Link".
- **A link to this site's own host** goes through `ui::mark_external` as the spec names it, so it opens in the same tab with no icon. The spec's "external link" describes the usual case.
- **On the Documents tab** the "Type and size" column header becomes **"Type"**. A file's cell is unchanged ("PDF, 820.0 KB"), and a link's says **"Link, <host>"**, so the coach can tell a link from a file.
- **The choice:** a `<fieldset id="documents-source">` with the legend "What to add" holds two radios in one `WButtonGroup`: `#documents-source-file` "A file" (checked by default) and `#documents-source-link` "A link". With scripts, CSS shows only the chosen part. Without scripts both parts are drawn, and only the chosen part's fields are read. The Title is never filled from an address (no fetch of the page; out of scope by the spec's non-goals).
- **The note beside the address** (`#documents-url-note`, visible, in the field's `aria-describedby` before its error) reads: **"Who can open it only hides this link on Documents. Anyone with the address can still open the page."**
- **The address's labels:** "Address" (`#documents-url`). Refusals: blank, "Enter the link's address."; not a web address, "Enter a web address, such as https://www.firstinspires.org."
- **The delete question for a link** keeps the `documents-delete-document` ids. Its explanation is "Members will no longer see this link. The page it points to is not changed." and its action is "Delete link". The toast is unchanged ("Deleted <title>.").
- **Changing a link's address** is an edit like any other. It notifies nobody and does not restart a highlight (as editing a file's title does not).
- **A link's row fields:** `uploaded_at` is when it was added and `uploaded_by` is who added it (the "uploaded" names are kept; no column rename).

---

### Task 1: The address rule and the host

**Files:**
- Create: `src/documents/link_address.hpp` (header-only, no Wt)
- Modify: `src/links.hpp` (one public function)
- Test: `tests/test_links.cpp`, `tests/test_document_link_address.cpp` (new), `tests/CMakeLists.txt` (target `test_document_link_address`, Catch2 only, as `test_links`)

**Interfaces:**
- Consumes: `links::website_from`, `links::has_control_or_space`, `links::detail::host_of`, `links::detail::scheme_of`, `text::to_lower`, `text::trim`.
- Produces, in `links.hpp`: `inline std::string host_for_display(std::string_view url);` returns the host a browser goes to for an http(s) address, lower-cased, or `""` when there is none.
- Produces, in `documents/link_address.hpp` (namespace `documents`):
  - `inline constexpr std::size_t link_address_max = 2000;`
  - `enum class address_refusal { blank, not_web, too_long };`
  - `inline std::expected<std::string, address_refusal> link_address_from(std::string_view typed);` calls `website_from`. `""` gives `blank` and `nullopt` gives `not_web`. A completed value with `has_control_or_space` gives `not_web`, and one over `link_address_max` bytes gives `too_long`.
  - `inline std::string_view address_sentence(address_refusal r);` returns the Spec gaps' three sentences.

- [ ] **Step 1: Write the failing tests.** In `test_links.cpp`, `"document links: host_for_display reads the host a browser goes to"`:
  ```cpp
  CHECK(links::host_for_display("https://frc-manual.firstinspires.org/2027/manual.pdf") == "frc-manual.firstinspires.org");
  CHECK(links::host_for_display("HTTPS://User:pw@WWW.Example.org:8443/x") == "www.example.org");
  CHECK(links::host_for_display("javascript:alert(1)").empty());
  CHECK(links::host_for_display("/documents").empty());
  ```
  In `test_document_link_address.cpp` (`[document_links]`), `"document links: an address is kept, completed or refused"`:
  ```cpp
  using documents::link_address_from; using R = documents::address_refusal;
  CHECK(link_address_from("https://frc-manual.firstinspires.org/2027/manual.pdf") == "https://frc-manual.firstinspires.org/2027/manual.pdf");
  CHECK(link_address_from("HTTPS://FRC.example.org/Manual.pdf") == "HTTPS://FRC.example.org/Manual.pdf");
  CHECK(link_address_from("  http://example.org/x\n") == "http://example.org/x");
  CHECK(link_address_from("firstinspires.org/resource-library") == "https://firstinspires.org/resource-library");
  CHECK(link_address_from("   ").error() == R::blank);
  for(const char* bad: {"javascript:alert(1)", "file:///etc/passwd", "mailto:coach@example.org", "/documents",
                        "documents/1", "https://", "localhost", "https://example.org/a b", "https://example.org/\x01"})
  { INFO(bad); CHECK(link_address_from(bad).error() == R::not_web); }
  // "https://example.org/" is 20 bytes: 2,000 in all is kept, 2,001 refused.
  CHECK(link_address_from("https://example.org/" + std::string(1980, 'a')).has_value());
  CHECK(link_address_from("https://example.org/" + std::string(1981, 'a')).error() == R::too_long);
  CHECK(documents::address_sentence(R::blank) == "Enter the link's address.");
  CHECK(documents::address_sentence(R::not_web) == "Enter a web address, such as https://www.firstinspires.org.");
  CHECK(documents::address_sentence(R::too_long) == "An address can be at most 2,000 characters.");
  ```
- [ ] **Step 2: Run** `cmake --build build -j8 --target test_links test_document_link_address`. Expect a compile failure (no header, no function).
- [ ] **Step 3: Implement** both functions. Then run `cmake --build build -j8 && ctest --test-dir build -R "document links"`. Expect PASS.
- [ ] **Step 4: Commit**
  ```
  git add src/links.hpp src/documents/link_address.hpp tests/test_links.cpp tests/test_document_link_address.cpp tests/CMakeLists.txt
  git commit -m "feat(documents): a link's address rule over website_from, and the host it names

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 2: Links in the data (documents v3), the store's delete and the download's 404

**Files:**
- Modify: `src/documents/document.hpp` (`link_kind`, `document_entry::url`, `is_link()`, `document_fields::url`, `document_error::bad_address`, `meta_line`), `src/documents/document.cpp` (`sentence_for(bad_address)`, `meta_line`), `src/documents/document_db.hpp` / `.cpp` (record field, v3 migration, `insert_link`, `update_document`, entry mapping), `src/documents/document_store.cpp` (`remove_document`), `src/documents/document_resource.cpp` (refuse a link first), `e2e/document-fixtures.ts` (`url` column, `url?` option)
- Test: `tests/test_document_db.cpp`, `tests/test_document_store.cpp`, `tests/test_document_resource.cpp`

**Interfaces:**
- Consumes: Task 1's `documents::link_address_from`, `links::host_for_display`.
- Produces (namespace `documents`):
  - `inline constexpr std::string_view link_kind = "link";`. This name is not on `media::file_kinds` or `image_file_kinds`, so `media::is_served_kind(link_kind)` is false.
  - `document_entry`: `std::string url;` (empty for a file) and `bool is_link() const { return kind == link_kind; }`.
  - `document_fields`: `std::string url;`. It holds a link's address in its stored form and is ignored for a file.
  - `document_error::bad_address`. `sentence_for(bad_address) == address_sentence(address_refusal::not_web)`.
  - `std::string meta_line(const document_entry& d);` returns `type_and_size(d)` for a file. For a link it returns `links::host_for_display(d.url)`, or `"Link"` when that is empty.
  - `document_record`: `std::string url;` persisted **last** (after `highlight_until`) as `"url"`.
  - `std::expected<long long, document_error> document_db::insert_link(const document_fields& f, long long added_by);` checks `empty_title`, `no_roles` and `heading_not_found` as `insert_document` does. It answers `bad_address` unless `link_address_from(f.url) == f.url`. It writes `kind = link_kind`, `size_bytes = 0`, `display_name = ""` and `url = f.url`, placed last under its heading, `uploaded_at` now and `uploaded_by = added_by`. It runs in the same `write_under_lock` (busy / failed, never throws).
  - `update_document` (signature unchanged): for a link row, `f.url` is checked as `insert_link` checks it (`bad_address`, nothing written) and then written. For a file row, `f.url` is ignored and `url` stays `""`. `kind` is never written.
  - `remove_document`: once `remove_row` answers an entry with `is_link()`, it returns success with no file step.
  - Migration: `documents_migrations()` gains `{.version = 3, .description = "document links: document.url", .apply = add_link_url}`. `add_link_url` runs `alter table "document" add column "url" text not null default ''` only when `!column_exists(session, "document", "url")`.
  - `document_resource::answer`: `row->is_link()` returns `refusal()` before `is_served_kind` and before any path is built.
  - e2e `seedDocument` gains `url?: string`. When it is given, `kind` is `'link'`, `size_bytes` is 0, `display_name` is `''` and **no file is written** (`file: ''`). The insert **always names `url`** (`opts.url ?? ''`), because a fresh database's `url` column has no default. `removeSeededDocument`'s `rmSync(..., {force: true})` already tolerates the absent file.

- [ ] **Step 1: Write the failing tests** (`test_document_db.cpp`, `[documents][document_links]`):
  - Update `"document_db: a version 1 documents database is migrated to 2, backed up first"`. Rename it "… migrated to 3 …", add `alter table "document" drop column url` to the v1 statements, expect `documents_version == 3` (fresh and migrated) and expect the backup name `"-before-documents-v1-to-v3.db"`. `columns(old, "document") == columns(fresh, "document")` must now include `"url text 1"` on both.
  - Update the "version 2 finds … only stamps" twin to stamp down to 2 and expect 3.
  - `"document links: a version 2 documents database is migrated to 3, backed up first"`: a v3 file made v2 by `alter table "document" drop column url` and `update schema_version set version = 2 …`, with one file document inserted. Opened: version 3, the `document` columns equal the fresh file's, the file's `find(id)->url == ""` and `kind == "pdf"`, and one backup containing `"-before-documents-v2-to-v3.db"` at version 2.
  - `"document links: insert_link stores a link among the files, last under its heading"`: a file, then `insert_link({h, "Game manual", "The 2027 rules.", parents, "https://frc-manual.firstinspires.org/2027/manual.pdf"}, 7)`. `documents()` order is file then link. The link has `kind == "link"`, `is_link()`, `size_bytes == 0`, `display_name.empty()`, `url == "https://frc-manual.firstinspires.org/2027/manual.pdf"` and `uploaded_by == 7`. `meta_line(link) == "frc-manual.firstinspires.org"`.
  - `"document links: insert_link refuses a blank title, no roles, a missing heading and an address not in its stored form"`: `empty_title`, `no_roles`, `heading_not_found`, and `bad_address` for each of `"javascript:alert(1)"`, `"firstinspires.org"` (not yet completed) and `""`, with `documents().size()` unchanged.
  - `"document links: update_document edits a link's address and never changes a kind"`: a link updated with `url = "https://www.firstinspires.org/robotics/frc"` is stored as such. `url = "file:///x"` is `bad_address` and keeps the old address. A file updated with `url = "https://example.org"` keeps `kind == "pdf"` and `url == ""`. A link updated is still `kind == "link"`.
  - `"document links: a link moves, crosses headings and highlights like a file"`: `move_document(link, move::up)` past a file, `move_document(link, h2, 0, stamps)`, then `set_highlight(link, nullopt, 7, now)` writes one role row per ticked role.
  - `test_document_store.cpp`, `"document links: deleting a link removes the row and touches no file"`: plant `media/documents/<link id>.link` and `<link id>.pdf`. `remove_document(db, media, link)` succeeds, `find(link)` is empty, and both planted files still exist.
  - `test_document_resource.cpp`, `"document links: /document/<id> for a link is the ordinary 404, byte for byte, even for a coach"`: a Parents link, with `media/documents/<id>.link` planted. For a parent and for a coach (`administer_site`), `answer(...)` has `status == 404`, and `body`, `mime` and `headers` equal those of `answer(...)` for an id that does not exist. `file` is empty.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "document links|migrated to|only stamps"`. Expect FAIL (compile errors first).
- [ ] **Step 3: Implement** the Interfaces above, plus the fixture change in `e2e/document-fixtures.ts`. Run Step 2's command and expect PASS. Then `ctest --test-dir build -j8` must PASS, and `cd e2e && npx playwright test specs/documents.spec.ts --no-deps -g "downloads it"` must PASS (the fixture insert still works against the v3 schema).
- [ ] **Step 4: Commit**
  ```
  git add src/documents/document.hpp src/documents/document.cpp src/documents/document_db.hpp src/documents/document_db.cpp src/documents/document_store.cpp src/documents/document_resource.cpp e2e/document-fixtures.ts tests/test_document_db.cpp tests/test_document_store.cpp tests/test_document_resource.cpp
  git commit -m "feat(documents): a document may be a link (documents v3: document.url); its delete has no file, its download is the 404

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 3: A link on `/documents`, in the Highlighted section and in the counts

**Files:**
- Modify: `src/documents/documents_view.cpp` (`add_document` draws a link), `src/documents/documents_view.hpp` (its comment)
- Test: `tests/test_documents_view.cpp`, `tests/test_document_highlight.cpp`, `e2e/specs/documents.spec.ts`

**Interfaces:**
- Consumes: Task 2's `is_link()`, `url`, `meta_line`. `ui::mark_external(anchor, text, site_url)` and `links::is_web_address`. `render_context::site_url`.
- Produces: `add_document(list, d, session, site_url, prefix, unseen, under)` gains a `std::string_view site_url` parameter, passed from `ctx.site_url`. Its behaviour by case:
  - **A link whose `url` passes `links::is_web_address`** gets `WAnchor(WLink(LinkType::Url, d.url))`, `ui::mark_external(link, d.title, site_url)`, **no `download` attribute**, and the same id, `document-title` class and unseen `aria-describedby`. Its meta paragraph (`<prefix>-meta-<id>`) is `meta_line(d)`.
  - **A link whose `url` fails `is_web_address`** draws its title as `ui::add_text(line, d.title, "document-title")` with the same id and no `href`.
  - **A file** is unchanged, apart from its meta paragraph now coming from `meta_line(d)`.

- [ ] **Step 1: Write the failing tests** (`test_documents_view.cpp`, `[documents][document_links]`, `site_url` `https://northtownrobotics.com`):
  - `"document links: a parent sees a link among the files, opening in a new tab, with its host"`: heading H holds file A, link L (Parents) and file B, in that order. The rendered HTML has `#document-link-<L>` with `href="https://frc-manual.firstinspires.org/2027/manual.pdf"`, `target="_blank"`, `rel="noopener noreferrer"`, class `external-link` and the text `(opens in a new tab)`, and no `download` attribute. `#document-meta-<L>` reads `frc-manual.firstinspires.org`. The items' order under H is A, L, B. `#documents-group-count-<H>` reads ` (3 documents)`.
  - `"document links: a role not ticked never sees the link"`: a student's page has no `#document-link-<L>` and no group for a heading holding only L.
  - `"document links: a link to this site opens in the same tab, unmarked"`: `url = "https://northtownrobotics.com/robots"` has no `target` and no `external-link`.
  - `"document links: a stored address that is not a web address is drawn unlinked"`: a row written with raw SQL `url = 'javascript:alert(1)'` has no `<a` with that id and no `javascript:` anywhere in the HTML. The title text is present.
  - `"document links: a highlighted link is listed in Highlighted with its dot, and counts for the link and the bell"`: a Parents link highlighted since after the parent's `seen_at`. `#highlighted-document-link-<L>` is external-marked, `#highlighted-document-unseen-<L>` exists and `#documents-highlighted-count` reads ` (1 document)`.
  - `test_document_highlight.cpp`, `"document links: a link is counted, listed and unseen exactly as a file"`: `highlights_for` over two entries identical but for `kind`/`url`/`size_bytes` (one `"pdf"`, one `"link"`) answers both ids in `listed`, `counted == 2` and both in `unseen`.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "document links"`. Expect FAIL on the view cases. The highlight case may pass at once, because `highlights_for` reads no kind. That is its job: it guards against a later kind filter, so keep it.
- [ ] **Step 3: Implement.** Run Step 2's command and expect PASS. Then the full `ctest --test-dir build -j8` must PASS.
- [ ] **Step 4: Write the e2e tests** in `documents.spec.ts`. `seedDocument` gains an optional `headingId?: number` (that heading is used instead of making one, and `heading` is then ignored). In `beforeAll`, after `parentDoc`, seed `parentLink = seedDocument({ heading: '', headingId: parentDoc.headingId, title: \`E2E game manual ${stamp}\`, roles: ['parent'], bytes: Buffer.alloc(0), url: 'https://frc-manual.firstinspires.org/2027/manual.pdf' })`. The tests run inside the `${how}` loop:
  - `'a parent sees the link among the files, opening in a new tab, with its host'`: `#document-link-<id>` has `href` equal to the address and `target` equal to `_blank`, and `#document-meta-<id>` has the text `frc-manual.firstinspires.org`.
  - `'/document/<link id> is the ordinary 404 for a parent and a coach'`: `page.request.get` gives 404 for both, and the body equals that of `/document/999999999`.
  - `'a student does not see the parents’ link'`: `#document-link-<id>` has count 0.
  Then run `cd e2e && npx playwright test specs/documents.spec.ts --no-deps -g "link"`. Expect PASS.
- [ ] **Step 5: Commit**
  ```
  git add src/documents/documents_view.cpp src/documents/documents_view.hpp tests/test_documents_view.cpp tests/test_document_highlight.cpp e2e/specs/documents.spec.ts e2e/document-fixtures.ts
  git commit -m "feat(documents): a link on /documents opens in a new tab and names its host; highlighted and counted like a file

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 4: The Documents tab: File / Link, the address, edit, delete and the row

**Files:**
- Modify: `src/admin/documents_admin.hpp` / `.cpp` (`document_form`, `delete_document_question`, `add_document_row`'s Type cell, the header label), `resources/scss/_documents.scss` (the choice and the parts)
- Test: `tests/test_documents_admin.cpp`, `e2e/specs/documents-admin.spec.ts`

**Interfaces:**
- Consumes: Task 1's `link_address_from` / `address_sentence`, and Task 2's `insert_link`, `update_document`, `is_link()`, `meta_line` and `document_fields::url`.
- Produces, in `document_form` (private members only; the public interface is unchanged):
  - When adding: a `fieldset#documents-source.field.documents-source` (legend "What to add") with radios `#documents-source-file` "A file" (checked) and `#documents-source-link` "A link" in one `std::shared_ptr<Wt::WButtonGroup> m_source`. Then `#documents-file-part`, which holds today's file field, upload note, file error and preview slot unchanged, and then `#documents-link-part`. When editing a file, neither the choice nor the link part is drawn. When editing a link, the link part is drawn (prefilled with `url`), with no choice and no file part.
  - `#documents-link-part`: `add_form_field(part, "documents-url", "Address", a `WLineEdit` with `autocomplete="off"` and `inputmode="url"` and no `type="url"` (the browser's own check would pre-empt the server's sentence), true)` and `ui::add_paragraph(part, <the note>, "field-help")` with id `documents-url-note`. The field's `aria-describedby` is `"documents-url-note documents-url-error"`.
  - `bool document_form::adding_link() const;` is true when adding and `m_source`'s checked button is the link radio.
  - `press_save()`: when `adding_link()`, call `deliver({}, {})` with no upload (a file chosen in the hidden part is never sent).
  - `deliver()`: for a link (adding or editing one), it reads the address through `link_address_from`. A refusal is set on `m_url` with `address_sentence` and added to the summary beside the other fields' refusals, and the typing is kept. It then runs `insert_link(fields, user_id)` or `update_document(id, fields, …)` with `fields.url` the completed address, and puts the completed address back into the field. When adding a link, no file checks run. A file is unchanged.
  - `delete_document_question(d)`: when `d.is_link()`, the explanation is "Members will no longer see this link. The page it points to is not changed." and the action is "Delete link". The no-JS delete page asks the same.
  - Row: the header label is `"Type"`. The cell is `type_and_size(d)` for a file and `"Link, " + meta_line(d)` for a link.
  - SCSS: `html[data-scripted] .documents-form:has(#documents-source-link:checked) #documents-file-part` and `…:has(#documents-source-file:checked) #documents-link-part` get `display: none`. The radios are laid out like `.documents-highlight-option` (reuse its rule by adding the selector, not a copy).

- [ ] **Step 1: Write the failing tests** (`test_documents_admin.cpp`, `[documents_admin][document_links]`, Ajax on unless said):
  - `"document links: the add popup offers A file or A link, A file chosen, with the address and its note"`: ids `documents-source`, `documents-source-file` (checked), `documents-source-link`, `documents-file`, `documents-url`, `documents-url-note`. The note's text is the ruling's exactly, and `documents-url`'s `aria-describedby == "documents-url-note documents-url-error"`.
  - `"document links: a link is added with a bare host completed, and Edit shows its address and no choice"`: choose link, title "Game manual", address `frc-manual.firstinspires.org/2027/manual.pdf`, Parents, Save. The row has `kind == "link"` and `url == "https://frc-manual.firstinspires.org/2027/manual.pdf"`, nothing exists in `media/documents/`, the toast reads `Added Game manual.` and the Type cell reads `Link, frc-manual.firstinspires.org`. Opening Edit on it shows `documents-url` holding the address, and `documents-source` and `documents-file` are absent.
  - `"document links: a refused address is said on its field, the rest kept, nothing added"`: `javascript:alert(1)` with no roles. `documents-url-error` reads `Enter a web address, such as https://www.firstinspires.org.`, the roles error is shown, the summary holds both sentences, the address field still holds `javascript:alert(1)` and `documents().size()` is unchanged. A blank address gives `Enter the link's address.`.
  - `"document links: Edit on a file never offers an address, and a link's edit never offers a file"`.
  - `"document links: a link's edit changes its address; a bad one is refused and keeps the old"`.
  - `"document links: a link's delete asks about the link, removes the row and no file"`: the question's explanation and action are as ruled. After confirming, `find(id)` is empty and a planted `<id>.pdf` still exists.
  - `"document links: a link row has a grip and moves like a file"`: `#documents-grip-<id>` exists, and Move up and a drop across headings both reorder the row.
  - `"document links: without scripts the chosen radio decides, and the other part's typing is kept"` (`env.setAjax(false)`, `/admin/documents/new/<h>`): both parts are drawn. With "A file" checked, no file and an address typed, the save is refused with `Choose a file to upload.`, `documents-url` still holds the address and nothing is added. Then with "A link" checked, the save adds the link.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "document links"`. Expect FAIL.
- [ ] **Step 3: Implement.** Run Step 2's command and expect PASS, then the full `ctest --test-dir build -j8` must PASS. Existing cases that read the header "Type and size" are updated to "Type".
- [ ] **Step 4: Write the e2e tests** in `documents-admin.spec.ts`, in a `for (const javaScriptEnabled of [true, false])` loop like the upload test: `` `${how}, a coach adds a link for parents, edits its address, and deletes it` `` (a heading of its own; the link's part shows only after "A link" is chosen with scripts, and both parts show without; save `firstinspires.org/robotics/frc`; the row's Type cell reads `Link, firstinspires.org`; Edit gives the stored `https://firstinspires.org/robotics/frc`; change it to `https://www.firstinspires.org`; Delete link; the row is gone). And `'with scripts, a link is dragged to another heading like a file'` (a seeded link and file, mouse drag on `#documents-grip-<link>` into the second heading, then reload and check the order). Run `cd e2e && npx playwright test specs/documents-admin.spec.ts --no-deps -g "claims the account|adds a link|link is dragged"`. Expect PASS.
- [ ] **Step 5: Commit**
  ```
  git add src/admin/documents_admin.hpp src/admin/documents_admin.cpp resources/scss/_documents.scss tests/test_documents_admin.cpp e2e/specs/documents-admin.spec.ts
  git commit -m "feat(admin): add a link as a document, edit its address, delete only its row

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 5: The accessibility states

**Files:**
- Modify: `e2e/specs/a11y-states.spec.ts`
- Test: the same

**Interfaces:**
- Consumes: `seedAdminDocument` / `removeAdminDocument` (extended with an optional `url`, passed to `seedDocument`), `seedDocument({url})`, `gotoSettled`, `clickSettled`, `submitForm`, lane `'site'`.
- Produces these states, all in lane `'site'` with their own seed and `cleanup`:
  - `'documents admin, add dialog with A link chosen'` (`coach`): open the add popup and click `#documents-source-link`. `present: ['#documents-source-link:checked', 'fieldset#documents-source legend', 'label[for="documents-url"]', '#documents-url', '#documents-url-note']`.
  - `'documents admin, a refused link address'` (`coach`): link chosen, title typed, address `javascript:alert(1)`, Save. `present: ['#documents-dialog-summary', '#documents-url-error', '#documents-url[aria-describedby="documents-url-note documents-url-error"]']`.
  - `'documents admin, editing a link'` (`coach`, seeded with a `url`): `#documents-edit-<id>` opened. `present: ['dialog#documents-dialog[open] #documents-url', '#documents-url-note']`.
  - `'documents admin, a link's delete question'` (`coach`): `present: ['dialog#documents-confirm[open]', '#documents-delete-document-action']`.
  - The existing `'documents admin, the add page without JavaScript'` adds `'#documents-source-file'`, `'#documents-source-link'` and `'#documents-url'` to its `present`.
  - `'documents page, with a link'` (`parent`, a Parents link of its own under its own heading, fold opened as `'documents page, with documents'` does): `present: ['.documents-list a.document-title.external-link', '.document-meta']`.

- [ ] **Step 1: Add the states** (the edit button is `#documents-edit-<id>`), then run `cd e2e && npx playwright test specs/a11y-states.spec.ts -g "documents"`, with no `--no-deps` (the `@setup` group provisions the sessions). The scans must run in both schemes. Fix any violation in the widget, never in the registry, and re-run until PASS.
- [ ] **Step 2: Run** `npx playwright test specs/no-sideways-scroll.spec.ts --no-deps`. Expect PASS (`/admin/documents` and `/documents` are already in its list; a long host in the Type cell must not push the page sideways).
- [ ] **Step 3: Commit**
  ```
  git add e2e/specs/a11y-states.spec.ts
  git commit -m "test(a11y): document link states, scripted and not, in both palettes

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 6: Docs

**Files:**
- Modify: `docs/known-issues.md` (a "Team documents" entry, or under the existing documents heading if there is one)
- Test: none (documentation). Run `ctest --test-dir build -j8` once more and expect PASS.

- [ ] **Step 1: Write the known-issues entry.** It says: "A link's Who can open it only hides it". The site does not serve the page, so anyone given the address opens it, and the form says so (`#documents-url-note`). Nothing checks that a link still works (the spec's non-goal). `/document/<id>` for a link is the ordinary 404. Rolling back past documents v3 means restoring `backups/northtown-…-before-documents-v2-to-v3.db`.
- [ ] **Step 2: Commit**
  ```
  git add docs/known-issues.md
  git commit -m "docs: a document link only hides itself from roles not ticked

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```
- [ ] **Step 3: Report the suggested CLAUDE.md wording** in the final message, and do not edit the file:
  - After the document highlights paragraph: "Links as team documents (spec `2026-12-17-document-links-design.md`) are complete: a document is a file or a link (`kind` `link`, `document.url`, documents v3, no file in `media/documents/`); the address is `documents::link_address_from` (`src/documents/link_address.hpp`) over `links::website_from`, the sponsor website's rule, at most 2,000 bytes, refused on `#documents-url`; the add form's choice is `#documents-source` (A file / A link, CSS-switched with scripts, both parts without, the chosen one read) and Edit never switches kind; `/documents` draws a link through `ui::mark_external` with `links::host_for_display` where a file shows `type_and_size` (`documents::meta_line`), an address that is not `links::is_web_address` drawn unlinked; `/document/<id>` for a link is the ordinary 404 byte for byte; `remove_document` touches no file for a link; highlights, the bell and the glow count links like files. "Who can open it" only hides a link (`#documents-url-note`)."
  - In the migration paragraph: "`media`, `draft`, `tasks` and `auth` are at version 2, `documents` at version 3" (adjust for `tasks` v3 if checklists merged first), and "`documents`' v3 adds `document.url` (`text not null default ''`) under a `pragma_table_info` guard; a fresh database's `url` has no default, so a raw insert (`e2e/document-fixtures.ts`) always names it".
  - In the `media/documents/` hazard: "A link row has no file there."
  - In `links.hpp`'s Shared utilities paragraph: "`links::host_for_display` is the host a browser goes to, for showing; `website_from` is also the documents' address rule."

---

## Self-review notes (for the reviewer)

- **Spec coverage:**
  - File or link and its fields, including Edit: Tasks 2 and 4.
  - The address rule, including the bare host and refusal on the field: Tasks 1 and 4.
  - `/documents` order, `mark_external` and the host: Task 3.
  - The Documents tab's move, drag, edit, delete and highlight, and delete removing only the row: Tasks 2 and 4.
  - "Only hides it", the form's note and `/document/<id>` 404: Tasks 2, 3 and 4.
  - Highlights, bell and glow: Tasks 2 and 3 (`highlights_for` is kind-blind; the bell and link read it).
  - The v3 migration with guards: Task 2.
  - Axe: Task 5.
  - Non-goals (link checks, previews, links elsewhere): nothing.
- **Reuse:**
  - `links::website_from` is the only completion rule. `link_address_from` adds limits and sentences only.
  - `ui::mark_external` is the only marking.
  - The highlight form's radio pattern and its option style are reused, not copied.
- **Watch:**
  - The fresh-database `url` column has no default, so every raw `insert into "document"` must name it. Only `e2e/document-fixtures.ts` has one today (grep before merging).
  - `document_record::url` must be persisted last, or the migrated column order differs from the fresh one and the migration test's column compare fails.
