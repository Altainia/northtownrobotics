# Drafts, review and the photo tray — Part A (pages) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Students with a per-person grant draft page edits and upload photos to a shared tray; a coach previews and publishes; nothing a student made reaches a visitor before that.

**Architecture:** A draft is one `content_draft` row holding the page's full serialized state (`admin::to_json`'s format plus section ids), its album changes and its photo placements. Public renderers keep reading live tables; preview renders the parsed draft through an `image_source` overlay. Publish runs media → content → albums with an undo of the media step. Tray photos live in `media/tray/` with a `photo_tray` row each, served through the existing `/unlisted/` resource.

**Tech Stack:** C++23, Wt 4.15 (Dbo, sqlite3), libvips 8.15 (new), libxml2, Catch2, Playwright + axe-core.

**Spec:** `docs/superpowers/specs/2026-12-01-content-drafts-design.md` — Part A only (pages). Part B (robots, sponsors, events) is a later plan; build the shared parts (draft store, publish, picker, placements) kind-agnostic so Part B adds callers, not copies.

## Global Constraints

- Every hazard and shared utility in `CLAUDE.md` applies. In particular: `ui::add_button` for every button; `ui::form_checkbox` for every checkbox; `ui::page_link` for Preview and every link a person may open in a new tab; `ui::modal_dialog` for every popup; `ui::status_region` report/announce; `ui::set_plain_text` before text; `db::open_domain` and `db::begin_immediate` for the new tables; `media::resolve_within` for every tray path; colour roles only (`v.role(...)`), new fills as contrast pairs in both palettes.
- No `<details>`, `<summary>`, `<del>` or `<dialog>` created in an Ajax update; no `Wt::JSlot`; client behaviour by marked elements and a delegated listener in a required script.
- Without JavaScript every action works: Save draft always enabled, Publish / Unpublish / Discard / Delete section confirm on their own pages, Preview is a link.
- Received upload limit **40 MB** (raster), stored file limit **8 MB** (`max_upload_bytes`), SVG **1 MB**; shrink when the long side exceeds **2400 px**, JPEG quality **85**, refuse over **100 megapixels** before decoding; orientation applied; converted to sRGB.
- libvips: **8.15's API only** (Docker runtime is Ubuntu 24.04); the resize tests are run once in an `ubuntu:24.04` container before merge.
- Tray keys and file names: `photo.YYYY-MM-DD-N` / `YYYY-MM-DD-N.<ext>`, never from the uploaded name; the original name lives only on the `photo_tray` row.
- Copy is American English ("color", "center"). Button labels: "Save draft", "Saved ✓", "Preview", "Publish draft…", "Save & publish…", "Published ✓", "Publish…", "Discard draft…", "Unpublish…", "Delete page…".
- Mail stays optional; nothing here sends mail.
- Every new control reachable only after a press goes into `e2e/specs/a11y-states.spec.ts`; every new signed-in route into `e2e/specs/no-sideways-scroll.spec.ts`; every axe scan through `scanBothSchemes`.
- Build with `cmake --build build -j8` (never bare `-j`).

## Review Focus

1. **A visitor reaching draft-only content by URL or listing**: a tray file at `/asset/img/…` or `/unlisted/tray/…` before publish, an unpublished page's slug, a draft's new section — expected the ordinary 404 / nothing. Pinned in Task 4 (resource gate) and Task 13 (e2e visitor sweep).
2. **A drafter reaching a coach-only route or action by typing the path or forging a post**: `/admin/inbox`, `/admin/history`, `/admin/media`, `/admin/accounts`, the publish handler, `/unlisted/img/...` — expected the ordinary 404 / a refusal sentence, nothing written. Pinned in Task 3 (route table test) and Task 9 (publish handler re-check).
3. **Two people saving the same draft**: the second save is refused, says so, and the second person's typing stays in the form. Pinned in Task 6 (`draft_db` version test) and Task 8 (editor test).
4. **A camera photo with EXIF orientation 6 or a Display-P3 profile**: stored upright and in sRGB. Pinned in Task 1.
5. **Publish failing midway** (manifest unreadable; content write refused): nothing public changes, the tray photo is back in the tray, the draft is kept. Pinned in Task 9.

---

### Task 1: libvips and shrinking uploads

**Files:**
- Create: `src/media/image_shrink.hpp`, `src/media/image_shrink.cpp`
- Modify: `CMakeLists.txt` (pkg-config `vips`), `tests/CMakeLists.txt`, `Dockerfile` (build: `libvips-dev`; runtime: `libvips42t64` or the 24.04 runtime package name), `README.md` (dependency list), `src/media/upload_guard.hpp` (`max_received_bytes`), `src/admin/media_editor.cpp` (`accept_upload` calls shrink after strip), the upload size check wherever 8 MB is enforced on receipt (`upload_form.cpp`, `wt_config.template.xml` max-request-size)
- Test: `tests/test_image_shrink.cpp`

**Interfaces:**
- Produces:
  ```cpp
  namespace media {
    inline constexpr std::size_t max_received_bytes = 40u * 1024u * 1024u;
    inline constexpr int shrink_long_side = 2400;
    inline constexpr std::uint64_t max_pixels = 100'000'000;
    struct shrink_result { std::string bytes; std::string error; int width{0}; int height{0}; };
    // JPEG/PNG/WebP in (already strip_metadata'd), same format out. SVG and
    // anything unsniffable are refused with error set. Never throws.
    shrink_result shrink_image(std::string_view bytes);
  }
  ```

- [ ] **Step 1: Install and wire the dependency.** `pkg_check_modules(VIPS REQUIRED IMPORTED_TARGET vips)`; link `PkgConfig::VIPS` into `northtown` and the test targets that reach `media_editor.cpp`. Call `VIPS_INIT` once in `main.cpp` (and in a Catch2 listener for tests). Dockerfile build stage installs `libvips-dev`; runtime stage installs the runtime library.
- [ ] **Step 2: Write failing tests** in `tests/test_image_shrink.cpp`. Fixtures are generated in-test with libvips (`vips_black` + `vips_jpegsave_buffer` with an EXIF orientation set; a 16-bit PNG; a WebP):
  - `"a 4000x3000 JPEG comes back 2400x1800"` → `width == 2400 && height == 1800`, output sniffs as JPEG.
  - `"a 1200x800 PNG is returned unscaled but re-encoded"` → `width == 1200`, sniffs as PNG.
  - `"orientation 6 is applied"` → a 3000x2000 input tagged orientation 6 comes back `1600x2400` (portrait).
  - `"output carries no EXIF"` → `strip_metadata(result.bytes).bytes == result.bytes` and no `Exif` APP1 segment.
  - `"over 100 megapixels is refused before decoding"` → a PNG header declaring 20000x20000 returns non-empty `error`, and no decode (time < 1 s).
  - `"an SVG is refused"`, `"garbage is refused"` → non-empty `error`.
  - `"a Display-P3 tagged JPEG comes back sRGB"` → output has no ICC profile and the decoded pixel for a known P3 red differs from the input's raw value (converted, not relabelled).
- [ ] **Step 3: Run** `cmake --build build -j8 --target test_image_shrink && ctest --test-dir build -R image_shrink` — expect failures.
- [ ] **Step 4: Implement `shrink_image`** with `vips_image_new_from_buffer` (access sequential), check `width*height <= max_pixels` from the header before any pixel op, `vips_autorot`, `vips_icc_transform` to sRGB when a profile is present (fall back silently when none), `vips_thumbnail_image` to `shrink_long_side` only when larger, save with the input's format (`Q=85` for JPEG, `strip=TRUE` everywhere). 8.15 functions only.
- [ ] **Step 5: Wire into `accept_upload`** after `strip_metadata` for raster kinds; a refusal from `shrink_image` is the upload's refusal sentence; the stored result must be ≤ `max_upload_bytes` or refused ("This photo is still over 8 MB after resizing"). Raise the received limit to `max_received_bytes` in the upload form and Wt's `max-request-size`; update `add_upload_rules` copy ("up to 40 MB; large photos are resized to 2400 pixels").
- [ ] **Step 6: Run** the new tests and `ctest --test-dir build -R "upload|media_editor|image_picker"` — all pass.
- [ ] **Step 7: Verify on 24.04.** `docker build` succeeds and, inside `ubuntu:24.04` with the build stage's packages, `test_image_shrink` passes.
- [ ] **Step 8: Commit** — `feat(media): shrink raster uploads with libvips`.

### Task 2: Two per-person grants

**Files:**
- Modify: `src/auth/capability.hpp`, `src/auth/user.hpp` (or wherever `user_entry` / `user_record` live), `src/auth/user_db.hpp`, `src/auth/user_db.cpp`, `src/auth/auth_migrations.cpp`, `src/admin/account_manage.cpp`
- Test: `tests/test_auth_migration.cpp`, `tests/test_user_db*.cpp` (the existing user_db test file), `tests/test_account_manage.cpp`

**Interfaces:**
- Produces:
  ```cpp
  // capability.hpp
  upload_photos = 1U << 6,   // per-person grant; no role holds it
  draft_content = 1U << 7,   // per-person grant; implies upload_photos in the session set
  // user_entry
  bool photo_uploader{false};
  bool content_drafter{false};
  // user_db
  bool set_photo_uploader(const actor& by, long long user_id, bool granted);
  bool set_content_drafter(const actor& by, long long user_id, bool granted);
  ```
  `auth_event` types: `photo_uploader_granted`, `photo_uploader_revoked`, `content_drafter_granted`, `content_drafter_revoked`.

- [ ] **Step 1: Failing tests.**
  - migration: `"auth version 6 adds photo_uploader and content_drafter, default 0, and is idempotent"` (run twice; `pragma_table_info` has each once).
  - `"a content_drafter session holds draft_content and upload_photos"`; `"a photo_uploader session holds upload_photos only"`; `"capabilities_for never returns upload_photos or draft_content for any role"`; `"list_users_with_capability(upload_photos) throws std::logic_error"` (same for `draft_content`).
  - `"a stored grant on a coach or admin reads false"` (they already hold `administer_site`); grant holders: student, mentor, parent.
  - `"set_content_drafter records content_drafter_granted"`; `"refused unless the actor holds manage_users"`.
  - `"changing a student to coach clears both grants and records the revocations"`.
- [ ] **Step 2: Run** the three test targets — fail.
- [ ] **Step 3: Implement.** Auth migration version 6 (two columns, each guarded on `pragma_table_info`, as version 3 is). Extend `refuse_per_person_capability` to both. `session_capabilities` ORs `draft_content | upload_photos` for `content_drafter`, `upload_photos` for `photo_uploader`, filtered by `may_hold_content_grant(role)` (student, mentor, parent). `change_role` clears grants the new role may not hold, as `keeps_grant` does for attendance.
- [ ] **Step 4: Manage popup.** Two rows in the account's Manage, built like the attendance-editing row (state text + one secondary toggle button: "Allow drafting site content" / "Remove drafting site content", "Allow uploading photos" / "Remove uploading photos"), shown only to a viewer holding `manage_users` and only on accounts whose role may hold them. The upload row reads "Included with drafting" (no button) while drafting is granted. Each press re-checks the actor (`refresh_actor`). Without JavaScript the existing `/admin/accounts/<id>` page posts the same.
- [ ] **Step 5: Run** the tests — pass. Run `ctest --test-dir build -R "auth|account"`.
- [ ] **Step 6: Commit** — `feat(auth): may-upload-photos and may-draft-content grants`.

### Task 3: Admin access for drafters and uploaders

**Files:**
- Modify: `src/admin/admin_routes.hpp` (new `screen::photos`, `"/admin/photos"`, label "Photos"; new `worklist::drafts`, `"/admin/worklists/drafts"`, "Drafts waiting for review"), `src/admin/revocation.hpp`, `src/northtown_app.cpp` (`try_admin_path`), `src/admin/admin_shell.cpp` (`set_viewer`, `render_admin_screen`), `src/admin/dashboard_view.cpp`
- Test: `tests/test_admin_routes.cpp`, `tests/test_admin_shell.cpp`

**Interfaces:**
- Produces:
  ```cpp
  namespace admin {
    enum class admin_access { none, uploader, drafter, full };
    admin_access access_of(const auth::session_data& s);
    // May this viewer open this /admin path at all? The one table.
    bool may_open(admin_access a, std::string_view path);
    std::string draft_write_refusal(const auth::session_data& s, const std::string& verb); // "" = ok
    std::string publish_refusal(const auth::session_data& s, const std::string& verb);     // needs administer_site
    std::string upload_refusal(const auth::session_data& s, const std::string& verb);
  }
  ```

- [ ] **Step 1: Failing table test** `"may_open"`: drafter → true for `/admin`, `/admin/pages`, `/admin/pages/frc`, `/admin/pages/frc/preview`, `/admin/photos`, `/admin/worklists/drafts`; false for `/admin/inbox`, `/admin/inbox/all`, `/admin/history`, `/admin/media`, `/admin/media/people`, `/admin/media/tasks`, `/admin/accounts`, `/admin/worklists/missing`, `/admin/pages/frc/publish`, `/admin/pages/frc/unpublish`, `/admin/pages/frc/delete`. Uploader → true only for `/admin/photos`. `full` → everything it opens today. Robots/sponsors/events paths are false for drafters in Part A.
- [ ] **Step 2: Failing shell test** `"a drafter's tab bar is Overview, Pages, Photos"`; `"an uploader's tab bar is Photos"`; `"a coach's tab bar gains Photos after Media"`; the Inbox count is never computed for a drafter (no `contact_store` read).
- [ ] **Step 3: Implement.** `try_admin_path`: replace the bare `administer_site` gate with `may_open(access_of(m_session), path)`; the ordinary 404 otherwise. `/admin` for a drafter renders an overview holding only the drafts tile (Task 12 fills it); for an uploader `/admin` redirects in place to `/admin/photos`. `set_viewer` hides tabs by the same table. The member nav's "Admin" link shows for any access other than `none`.
- [ ] **Step 4: Run** the tests — pass; `ctest --test-dir build -R admin`.
- [ ] **Step 5: Commit** — `feat(admin): route table for drafters and uploaders`.

### Task 4: The photo tray store and its resource

**Files:**
- Create: `src/media/tray_db.hpp`, `src/media/tray_db.cpp`, `src/media/tray_store.hpp`, `src/media/tray_store.cpp`
- Modify: `src/media/unlisted_resource.cpp` (serve `tray/<file>`), `src/media/media_store.hpp` (`tray_dirname = "tray"`), `src/widgets/render_context.hpp` (`media::tray_db& tray;`), `src/northtown_app.cpp` / `src/main.cpp` (construct it on the shared database)
- Test: `tests/test_tray_db.cpp`, `tests/test_tray_store.cpp`, `tests/test_unlisted_resource.cpp` (existing or new)

**Interfaces:**
- Produces:
  ```cpp
  namespace media {
    struct tray_photo { long long id{0}; std::string key; std::string file; std::string original_name;
                        long long uploaded_by{0}; Wt::WDateTime uploaded_at; int width{0}; int height{0}; };
    class tray_db {           // domain "tray", table photo_tray, db::open_domain
    public:
      explicit tray_db(const std::string& db_path);
      long long add(const tray_photo& p);
      std::vector<tray_photo> list();                     // newest first
      std::optional<tray_photo> find_by_key(const std::string& key);
      bool remove(long long id);
      std::vector<std::string> keys_on(std::string_view yyyy_mm_dd);
    };
    // Neutral key "photo.<date>-<n>", n the lowest positive integer unused by the
    // manifest, the tray and every draft's placements (`taken` is their union).
    std::string next_tray_key(std::string_view yyyy_mm_dd, const std::set<std::string>& taken);
    // sniff, strip_metadata, shrink_image, write media/tray/<date>-<n>.<ext>
    // via temp+rename, then the row. "" on success, else the refusal sentence.
    std::string accept_tray_upload(tray_db& tray, const std::filesystem::path& media_dir,
                                   const std::set<std::string>& taken_keys, const std::string& bytes,
                                   const std::string& original_name, long long uploader,
                                   tray_photo* out = nullptr);
    std::string delete_tray_photo(tray_db& tray, const std::filesystem::path& media_dir, long long id);
  }
  ```
- Consumes: `media::shrink_image` (Task 1), `media::strip_metadata`, `media::resolve_within`.

- [ ] **Step 1: Failing tests.**
  - `"next_tray_key skips taken keys"`: taken `{photo.2026-12-01-1, photo.2026-12-01-2}` → `photo.2026-12-01-3`.
  - `"a tray upload never uses the uploaded name"`: original `ava-quill-headshot.jpg` → `key` and `file` contain no `ava`, `original_name == "ava-quill-headshot.jpg"`.
  - `"a tray upload is stripped and shrunk"`: a 4000px JPEG with GPS EXIF → stored file 2400px, no EXIF.
  - `"no alt text is asked for"`: `accept_tray_upload` has no alt parameter and succeeds.
  - `"a refused upload leaves no file and no row"`.
  - resource: `"/unlisted/tray/<file> is 404 for a visitor and a student without a grant, 200 for an uploader, a drafter and a coach"`; `"a .. path or a symlink out of tray/ is 404"`; `"/unlisted/img/<file> is still 404 for a drafter"`.
- [ ] **Step 2: Run** — fail.
- [ ] **Step 3: Implement** the store and the resource change (gate: `tray/` needs `upload_photos | draft_content | administer_site`; `img/` and `pending/` keep `administer_site`; every request re-reads the session, contains by `resolve_within(media_dir, "tray", …)`, sniffs before sending). `/unlisted/` is already reverse-proxied, so no new claimed prefix and no `Caddyfile` change; update `docs/known-issues.md`'s `/unlisted/` entry to mention `tray/`.
- [ ] **Step 4: Run** — pass.
- [ ] **Step 5: Commit** — `feat(media): photo tray store, served through /unlisted/tray`.

### Task 5: The Photos tab

**Files:**
- Create: `src/admin/photo_tray_view.hpp`, `src/admin/photo_tray_view.cpp`, `resources/scss/_photo_tray.scss`
- Modify: `src/admin/admin_shell.cpp` (dispatch `/admin/photos`), `resources/scss/` index
- Test: `tests/test_photo_tray_view.cpp`, `e2e/specs/photo-tray.spec.ts`

**Interfaces:**
- Consumes: Task 3's `upload_refusal`, Task 4's store.
- Produces: `std::unique_ptr<Wt::WWidget> make_photo_tray_view(const render_context& ctx);`
- Note: the "used in a draft" column needs Task 6's `draft_db::tray_keys_in_use()`. Build this task after Task 6, or show the column from Task 6 onwards.

- [ ] **Step 1: Failing widget tests.** `"lists tray photos newest first with uploader name and date"` (date through `display::short_date_time`); `"Delete is offered on one's own unused photo"`; `"not on someone else's, for an uploader"`; `"on anyone's, for a coach"`; `"not on a photo a draft uses, which says 'Used in a draft: FRC'"`; `"the upload control accepts several files"` (`multiple` attribute).
- [ ] **Step 2: Run** — fail.
- [ ] **Step 3: Implement.** Heading "Photos"; one paragraph ("Photos uploaded here wait until a page that uses them is published. Large photos are resized."); an upload control (`WFileUpload` with `setMultiple(true)`, inside `ui::scripted_slot`; without JavaScript a plain multipart form posting to the same screen); then a grid of thumbnails (`/unlisted/tray/<file>`, alt text "Uploaded photo <n>" — the tray has no alt text by design), uploader, date, uses, and Delete (destructive, small, confirmed in the screen's `modal_dialog`; refused at the press if a draft now uses it).
- [ ] **Step 4: e2e** `photo-tray.spec.ts`: an uploader uploads two JPEGs; both listed; a visitor's GET of the tray URL is 404; the uploader deletes one; a page load without JavaScript uploads one. a11y state entries: "photo tray with photos", "photo tray delete confirmation".
- [ ] **Step 5: Run** unit + `cd e2e && npx playwright test photo-tray` — pass.
- [ ] **Step 6: Commit** — `feat(admin): Photos tab for the tray`.

### Task 6: The draft store and payload

**Files:**
- Create: `src/admin/draft_db.hpp`, `src/admin/draft_db.cpp`, `src/admin/draft_payload.hpp`, `src/admin/draft_payload.cpp`
- Modify: `src/admin/entity_snapshot.cpp` (page JSON: optional section `id`; `page_from_json` reads it, revert ignores it), `src/widgets/render_context.hpp` (`admin::draft_db& drafts;`), app wiring
- Test: `tests/test_draft_db.cpp`, `tests/test_draft_payload.cpp`, `tests/test_entity_snapshot.cpp`

**Interfaces:**
- Produces:
  ```cpp
  namespace admin {
    struct placement {            // one placed image, alt text kept with its use (spec option-B note)
      std::string where;          // "section:<id>" or "section:new-<n>", later "robot-hero", "sponsor-logo", "album:<name>"
      std::string key;
      std::string alt_text;
      std::string credit;
      std::string caption;        // album placements only
      bool from_tray{false};
    };
    struct album_change { std::string album; std::string key; bool add{true}; std::string caption; };
    struct draft_payload { std::string snapshot_json; std::vector<placement> placements;
                           std::vector<album_change> album_changes; };
    std::string placements_to_json(const std::vector<placement>&);
    std::vector<placement> placements_from_json(const std::string&);
    std::string album_changes_to_json(const std::vector<album_change>&);
    std::vector<album_change> album_changes_from_json(const std::string&);

    struct draft_entry { long long id{0}; entity_kind kind; long long entity_id{0}; draft_payload payload;
                         long long based_on_revision{0}; long long created_by{0}; Wt::WDateTime created_at;
                         long long saved_by{0}; Wt::WDateTime saved_at; int version{0}; };
    enum class draft_save { saved, stale, failed };
    class draft_db {              // domain "draft", table content_draft, unique (entity_kind, entity_id)
    public:
      explicit draft_db(const std::string& db_path);
      std::optional<draft_entry> find(entity_kind kind, long long entity_id);
      // expected_version: the version the editor loaded, or nullopt when it loaded no draft.
      draft_save save(entity_kind kind, long long entity_id, const draft_payload& payload,
                      std::optional<int> expected_version, long long actor, long long based_on_revision);
      bool discard(entity_kind kind, long long entity_id);
      std::vector<draft_entry> all();                  // for the worklist, newest saved first
      std::set<std::string> tray_keys_in_use();        // over every draft's placements
      std::set<std::string> keys_in_use();             // every placement key and album_change key
    };
  }
  ```
  `revision_db` gains `std::optional<long long> latest_revision_id(entity_kind, long long)`.

- [ ] **Step 1: Failing tests.**
  - payload round-trips: `placements_from_json(placements_to_json(v)) == v` (with `operator==` defaulted), likewise album changes; malformed JSON → empty vector, never throws.
  - snapshot: `"page_from_json reads section ids when present and 0 when absent"`; `"a revision written before ids existed still reverts"`.
  - draft_db: `"save with no expected version creates; find returns it at version 1"`; `"save with the loaded version updates and bumps it"`; `"save with a stale version returns stale and changes nothing"`; `"save with nullopt when a draft now exists returns stale"`; `"discard removes it"`; `"tray_keys_in_use is the union over drafts of from_tray placements"`.
- [ ] **Step 2: Run** — fail.
- [ ] **Step 3: Implement.** Version check inside `db::begin_immediate`. Migrations: baseline only (`createTables()` at version 1).
- [ ] **Step 4: Run** — pass.
- [ ] **Step 5: Commit** — `feat(admin): draft store and payload`.

### Task 7: Rendering through an image source, and Preview

**Files:**
- Create: `src/media/image_source.hpp` (+ `.cpp`), `src/admin/draft_preview.hpp`, `src/admin/draft_preview.cpp`
- Modify: `src/widgets/asset_image.{hpp,cpp}`, `src/widgets/section_renderers.{hpp,cpp}` and the section widgets taking `media_db&` (`staff_section`, `alumni_section`, `sponsors_section`), `src/pages/content_page.{hpp,cpp}`, `src/admin/admin_shell.cpp` (route `/admin/pages/<slug>/preview`)
- Test: `tests/test_image_source.cpp`, `tests/test_draft_preview.cpp`; existing section-renderer tests must stay green unchanged

**Interfaces:**
- Produces:
  ```cpp
  class image_source {
  public:
    virtual ~image_source() = default;
    virtual std::optional<asset_entry> find_asset(const std::string& key) = 0;
    virtual std::vector<media_item_entry> load_album(const std::string& album) = 0;
    virtual std::string url_for(const asset_entry& a) = 0;     // live: paths::media_prefix + path
  };
  class live_images final: public image_source { public: explicit live_images(media_db&); /* … */ };
  // Overlay: draft placements (alt/credit/caption), tray photos (url /unlisted/tray/<file>),
  // album changes applied to load_album. Falls through to `base` for everything else.
  class draft_images final: public image_source {
  public: draft_images(image_source& base, media::tray_db& tray, const admin::draft_payload& payload);
  };
  resolved_image resolve_image(image_source& images, const std::string& key);
  std::unique_ptr<Wt::WWidget> make_asset_image(image_source& images, const std::string& key);
  std::unique_ptr<Wt::WWidget> render_section(const section_entry&, const render_context&, image_source&);
  content_page(const page_entry&, const std::vector<section_entry>&, const render_context&,
               image_source&, std::string_view admin_notice = {});
  std::unique_ptr<Wt::WWidget> make_page_preview(const std::string& slug, const render_context& ctx);
  ```
  The existing `media_db&` overloads stay as one-line wrappers constructing `live_images`, so public callers do not change.

- [ ] **Step 1: Failing tests.** `"draft_images resolves a tray key to /unlisted/tray/<file> with the placement's alt text"`; `"a listed key with a placement uses the placement's alt text"`; `"a key with no placement falls through"`; `"load_album applies adds and removes"`; preview widget: `"renders the draft's title, sections and a tray photo inside the 'Preview of a draft — not on the site' frame"`; `"with no draft renders the live page with 'There is no draft; this is the live page'"`; `"is not built for a viewer without draft_content or administer_site"`.
- [ ] **Step 2: Run** — fail.
- [ ] **Step 3: Implement.** Preview frame: a `role="note"` banner above the page with the frame's own heading, and a "Back to the editor" `ui::page_link`. The public `h1` stays the page title.
- [ ] **Step 4: Run** — pass; full `ctest --test-dir build` green (renderers unchanged for visitors).
- [ ] **Step 5: Commit** — `feat(admin): preview a page draft through an image overlay`.

### Task 8: The page editor on drafts

**Files:**
- Modify: `src/admin/page_editor.cpp` (substantially), `src/admin/page_editor.hpp`
- Create: `resources/js/form_dirty.js`, `resources/scss/_editor_bar.scss`; register the script where `dialog.js` is required
- Test: `tests/test_page_editor.cpp`, `e2e/specs/page-drafts.spec.ts`

**Interfaces:**
- Consumes: `draft_db` (Task 6), `draft_write_refusal` / `publish_refusal` (Task 3), `make_page_preview` path.
- Produces (used by Task 9): `page_snapshot page_editor_screen::form_state() const;` (live state overlaid with the form's values and the draft's structure) and the bar's `Wt::WPushButton* m_publish` hook; `std::string preview_path(const std::string& slug)` and `std::string editor_path(...)` in `page_editor.hpp`.

- [ ] **Step 1: Failing widget tests.**
  - `"opening a page with a draft shows the draft's values and the banner naming who saved it"`.
  - `"Save draft writes the draft, not the page"`: after save, `content.find_page` unchanged, `drafts.find` holds the typed title.
  - `"Save draft with a stale version reports 'Someone else saved this draft' and keeps the typed values"`.
  - `"Add section keeps typed text"`: type in section 1's body, press Add section → section 1's body still holds it, the draft has two sections, the live page still has one.
  - `"Delete section removes it from the draft only"`.
  - `"the Published checkbox is gone"`; `"the bar holds Discard draft…, Preview, Save draft, Publish… in that order"`; `"a drafter's bar has no Publish…"`; `"Unpublish… and Delete page… sit under 'This page' after Sections, for a coach only"`.
  - `"Preview is a page_link to /admin/pages/<slug>/preview"` (no `wtd=`).
  - `"Discard draft… removes the draft after its confirmation"`.
- [ ] **Step 2: Run** — fail.
- [ ] **Step 3: Implement the editor.** "New page" (allowed to drafters; `draft_write_refusal`) creates the page Not on site and opens it with an empty draft. Load: draft if present (sections by id from the snapshot; new sections carry negative ids until publish), else live. Save draft: `draft_write_refusal` at the press, build `form_state()`, `drafts.save(..., expected_version, ...)`, announce "Saved." and set Save draft to disabled "Saved ✓". Add/Delete section: write `form_state()` into the draft first, then change the draft, then rebuild from the draft. Layout per spec §7: banner (`role="status"` text + Preview link), "Page details" and "Sections" as separate groups with a visible separator, a sticky bottom bar (`.editor-bar`, modelled on `.task-save-bar`: status left, actions right; wraps below 48rem with Publish on its own row), then "This page" (state pill, Unpublish…, Delete page…). Pills "Live" / "Not on site" / "Draft" are text with a fill: three new contrast pairs in both palettes.
- [ ] **Step 4: Dirty tracking.** `form_dirty.js`: elements under `[data-dirty-form]` mark it `data-dirty="1"` on `input`/`change`; the bar's Save draft and Publish read the mark (Save draft enabled only when dirty; Publish's label "Save & publish…" when dirty, else "Publish draft…" with a draft, else disabled "Publish…"); `beforeunload` prompts while dirty; an `[data-in-session]` click while dirty asks `confirm("Discard what you've entered?")` and stops when declined. The server clears the mark after a successful save (`doJavaScript` setting `data-dirty="0"` on the form id). Without JavaScript Save draft is always enabled and Publish reads "Publish…".
- [ ] **Step 5: e2e** `page-drafts.spec.ts`: coach opens FRC, Save draft is disabled, typing enables it, saving shows "Saved ✓" disabled, the public `/frc` is unchanged, Preview shows the edit; Add section keeps typed body; a drafter account (granted through the Manage popup in setup) sees no Publish; leaving with unsaved changes triggers `beforeunload` (`page.on('dialog')`); the same flow with `javaScriptEnabled: false` saves a draft. a11y states: "page editor with a draft banner", "page editor dirty bar", "page editor saved bar", "discard draft confirmation". `no-sideways-scroll` gets the editor at 390 with the bar.
- [ ] **Step 6: Run** unit + `npx playwright test page-drafts` — pass.
- [ ] **Step 7: Commit** — `feat(admin): page editor saves drafts`.

### Task 9: Publish, unpublish and the nav

**Files:**
- Create: `src/admin/draft_publish.hpp`, `src/admin/draft_publish.cpp`, `src/media/tray_listing.hpp`, `src/media/tray_listing.cpp`
- Modify: `src/admin/page_editor.cpp` (Publish…, Save & publish…, Unpublish…; their confirmations; no-JS pages `/admin/pages/<slug>/publish`, `/unpublish`), `src/widgets/site_shell.{hpp,cpp}` (`void set_items(std::vector<nav_item>)`), `src/widgets/render_context.hpp` (`std::function<void()> on_nav_changed;`), `src/northtown_app.cpp` (supply it: rebuild from `nav::build(m_content->load_pages(false))`)
- Test: `tests/test_draft_publish.cpp`, `tests/test_tray_listing.cpp`, `tests/test_page_editor.cpp`, `e2e/specs/page-drafts.spec.ts`

**Interfaces:**
- Produces:
  ```cpp
  namespace media {
    // Moves tray/<file> into the image list as `key` (pending → img → flip, as uploads do),
    // with alt text and credit. "" on success.
    std::string list_tray_photo(manifest_writer&, const std::filesystem::path& media_dir, tray_db&,
                                const tray_photo&, const std::string& alt_text, const std::string& credit);
    // Exact inverse for step-2 failure: entry removed, file back to tray/, row kept.
    std::string unlist_tray_photo(manifest_writer&, const std::filesystem::path& media_dir,
                                  const tray_photo&);
  }
  namespace admin {
    enum class publish_outcome { published, refused, media_failed, content_failed, albums_failed };
    struct publish_result { publish_outcome outcome; std::string message; std::string summary; };
    // Spec §3's three steps for a page draft. Re-checks publish_refusal itself.
    publish_result publish_page_draft(const render_context& ctx, long long page_id);
    bool unpublish_page(const render_context& ctx, long long page_id);   // records "Unpublished the page '<slug>'"
    // For the confirmation: the summary, every NEEDS-INPUT field ("Section 2 body: hidden from visitors";
    // "Title: the page will not be found"), every other live page showing a changed album.
    struct publish_preview { std::string summary; std::vector<std::string> needs_input;
                             std::vector<std::string> other_pages_with_album; std::vector<std::string> tray_photos; };
    publish_preview describe_publish(const render_context& ctx, long long page_id);
  }
  ```

- [ ] **Step 1: Failing tests.**
  - `"publish lists the tray photo before the content names it"`: with a hook on the content write observing `media.find_asset(key)` already present.
  - `"a content failure unlists the tray photo, keeps the draft, changes nothing public"` (inject `update_page` failure via a test seam).
  - `"a manifest that cannot be read publishes nothing"`.
  - `"an album step failure leaves the content live and the draft holding only album changes"`.
  - `"history records 'Published Ava Quill's draft: changed title' when the author is not the publisher, and 'Changed title' when they are"`.
  - `"a drafter's forged publish is refused with the access sentence and writes nothing"`.
  - `"publishing deletes the draft and sets published"`; `"unpublish keeps the draft"`.
  - `"describe_publish lists NEEDS-INPUT fields and other pages showing a changed album"`.
  - shell: `"set_items replaces the nav links and keeps the active marker"`.
- [ ] **Step 2: Run** — fail.
- [ ] **Step 3: Implement** `draft_publish.cpp` per spec §3 steps 1–3 and the interfaces above. Album step uses the manifest writer's hold and `media_item` add/remove; a robot-gallery slug move is Part B.
- [ ] **Step 4: Editor wiring.** Publish… opens the screen's `modal_dialog`: summary, "These fields still say NEEDS-INPUT:" list when any, "This also changes the gallery on:" list when any, "New photos going on the site:" with thumbnails when any, then "Publish" (primary) and "Keep editing". Save & publish… saves the draft first, then the same dialog. Unpublish… confirms ("Take FRC off the site? It stays here and can be published again."). Delete page… also discards the page's draft (test: `"deleting a page removes its draft"`). After Publish/Unpublish/Delete: `ctx.on_nav_changed()`, Publish shows disabled "Published ✓", the pill changes, and the announcement says what happened. Without JavaScript each is its own confirm page.
- [ ] **Step 5: e2e.** Coach publishes a drafter's draft with a tray photo: the public page shows the edit and the photo, the photo is in the image list with the drafter's alt text, the nav shows a newly published page without reload, Unpublish removes it from the nav; a NEEDS-INPUT field appears in the confirmation. a11y states: "publish confirmation with NEEDS-INPUT and new photos", "unpublish confirmation".
- [ ] **Step 6: Run** — pass.
- [ ] **Step 7: Commit** — `feat(admin): publish and unpublish page drafts`.

### Task 10: The picker for drafters, and placements

**Files:**
- Modify: `src/admin/image_picker.{hpp,cpp}`, `src/admin/page_editor.cpp` (section asset-key fields record placements)
- Create: `src/admin/placement_form.hpp`, `src/admin/placement_form.cpp`
- Test: `tests/test_image_picker.cpp`, `tests/test_placement_form.cpp`

**Interfaces:**
- Consumes: `draft_db::keys_in_use`, `tray_db::list`, `collect_image_references` (to know what published content shows and where).
- Produces:
  ```cpp
  struct picker_scope { bool drafter_only{false}; };   // passed in picker_options
  // Keys a drafter may see: those published content shows, plus the tray, plus other drafts' placements.
  std::set<std::string> drafter_visible_keys(const render_context& ctx);
  // The alt / credit / caption step after choosing; "Also shown on: …" for a listed image.
  void add_placement_form(Wt::WContainerWidget* parent, const placement& initial, bool album,
                          const std::vector<std::string>& also_shown_on, std::function<void(placement)> done);
  ```

- [ ] **Step 1: Failing tests.** `"a drafter's Choose tab lists published-shown images and tray photos, and not a staff photo or an unused image"`; `"tray photos are marked 'Not yet on the site'"`; `"a drafter's picker has no Add tab; it has 'Upload to the tray'"`; `"choosing a tray photo requires alt text before Save draft"`; `"choosing a listed image prefills its alt text and names where else it is shown"`; `"caption is asked only for an album placement"`; `"a coach's picker is unchanged"`.
- [ ] **Step 2: Run** — fail.
- [ ] **Step 3: Implement.** Placement stored in the draft's `placements` keyed by `where`; the section's asset-key field shows the chosen key and the placement's alt text beneath. The tray upload in the picker uses `accept_tray_upload`.
- [ ] **Step 4: Run** — pass. e2e addition in `page-drafts.spec.ts`: a drafter picks a tray photo, writes alt text, previews it. a11y state: "picker placement step".
- [ ] **Step 5: Commit** — `feat(admin): drafters' picker and in-context alt text`.

### Task 11: Albums in drafts

**Files:**
- Modify: `src/admin/page_editor.cpp` (the gallery section's album step, ~lines 640–860), `src/admin/draft_publish.cpp` (step 3 already consumes `album_changes`)
- Test: `tests/test_page_editor.cpp`, `e2e/specs/page-drafts.spec.ts`

- [ ] **Step 1: Failing tests.** `"Add image to this album records an album_change and does not write the manifest"`; `"removing a photo from the album records a remove"`; `"the album list shows the draft's album with pending changes marked 'Added in this draft' / 'Removed in this draft'"`; `"a drafter does not see captions of album photos outside drafter_visible_keys"`; the announcement no longer says "It's on the site now".
- [ ] **Step 2: Run** — fail.
- [ ] **Step 3: Implement**; caption for an album add comes from the placement form (Task 10).
- [ ] **Step 4: Run** — pass; e2e: a published album change shows on the public gallery only after Publish.
- [ ] **Step 5: Commit** — `feat(admin): album changes wait for publish`.

### Task 12: History, worklists, takedowns and the drafts tile

**Files:**
- Modify: `src/admin/history_view.cpp` (no change to revert; editor banner reads `latest_revision_id`), `src/admin/page_editor.cpp` (older-version note), `src/admin/media_worklist.{hpp,cpp}`, `src/admin/needs_input.{hpp,cpp}`, `src/admin/worklist_pages.cpp`, `src/admin/dashboard_view.cpp`, `src/admin/people_editor.cpp` (takedown checks drafts), `src/admin/media_editor.cpp` (`delete_asset_and_file`, `delete_unlisted_file` refuse a key/file a draft uses)
- Test: `tests/test_media_worklist.cpp`, `tests/test_needs_input.cpp`, `tests/test_dashboard_view.cpp`, `tests/test_people_editor.cpp`, `tests/test_page_editor.cpp`

**Interfaces:**
- Consumes: `draft_db::all`, `keys_in_use`, `tray_keys_in_use`.
- Produces: `reference_kind::draft` on `image_reference` (label "Draft of the FRC page"); `needs_input_hit` gains `bool in_draft`.

- [ ] **Step 1: Failing tests.** `"a key only a draft uses is not Unused"`; `"a key a draft names that nothing holds is Missing, labelled as the draft's"`; `"a tray photo a draft uses is not offered for deletion"`; `"NEEDS-INPUT in a draft is listed as the draft's"`; `"deleting a person whose photo a draft places keeps the photo and says why"`; `"the drafts tile appears with any draft and links to /admin/worklists/drafts"`; `"the drafts list shows item, Live/Not on site, last saved by and when, tray photo count, NEEDS-INPUT count, each linking to its editor"`; `"a drafter's overview shows only the drafts tile"`; `"after a History revert the editor's banner says the draft was started from an older version"`.
- [ ] **Step 2: Run** — fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** — pass; e2e: tile appears after a draft is saved, disappears after publish. a11y state: "drafts worklist".
- [ ] **Step 5: Commit** — `feat(admin): drafts in worklists, takedowns and the overview`.

### Task 13: Gates, docs and the release check

**Files:**
- Modify: `e2e/specs/a11y-states.spec.ts` (verify every state named above is present), `e2e/specs/no-sideways-scroll.spec.ts` (`/admin/photos`, `/admin/worklists/drafts`, `/admin/pages/<slug>/preview`), `CLAUDE.md` (sub-project 14 Part A status; the new grants; the tray under `media/`; `/unlisted/tray/`; the `draft` and `tray` domains and auth version 6; libvips 8.15 hazard), `docs/known-issues.md`, `README.md` (dependencies, granting a student), `docs/future-work.md` (Part B's robot/sponsor/event drafts until shipped)
- Create: `e2e/specs/drafts-visitor.spec.ts`

- [ ] **Step 1: Visitor sweep** `drafts-visitor.spec.ts`: with a saved draft holding a new section, a tray photo and an album add, and a Not-on-site page: a visitor's `/frc`, the gallery page, the nav, the tray photo's `/unlisted/tray/…` and its future `/asset/img/…` path all show none of it (404 or absent); then a coach publishes and the visitor sees all of it.
- [ ] **Step 2: Drafter route sweep** in the same spec: every path in Task 3's false list is the ordinary 404 for a drafter, and `/unlisted/img/<listed file>` is 404.
- [ ] **Step 3: Run** `ctest --test-dir build` and `cd e2e && npm test` — all green, including `button_system`, `scss_no_raw_colour`, contrast and both axe sweeps.
- [ ] **Step 4: Run** `test_image_shrink` in an `ubuntu:24.04` container (Task 1 Step 7) once more against the final branch.
- [ ] **Step 5: Docs.** Update the files listed; remove nothing from `future-work.md` except what shipped.
- [ ] **Step 6: Commit** — `docs: sub-project 14 Part A`.
