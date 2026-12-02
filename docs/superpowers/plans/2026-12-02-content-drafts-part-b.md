# Drafts Part B (robots, sponsors, events) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Robots, sponsors and events get Part A's drafts: Live / Not on site, a draft per item edited
by drafters and coaches, preview, publish (with tray photos and alt text), unpublish and discard, and
a robot's gallery edited in its draft.

**Architecture:** First the page editor's bar, banner, "This …" block and confirmation host become a
shared frame (`src/admin/draft_editor_frame`), and `draft_publish.cpp`'s media and album steps become
shared steps (`src/admin/draft_publish_steps`). Then the content domain gains `published` (migration
version 2) and every public read filters on it. Then each editor is rebuilt on the frame with its own
content step, preview and placements.

**Tech Stack:** C++23, Wt 4.15 (Dbo/sqlite3), Catch2 (ctest), Playwright e2e.

**Spec:** `docs/superpowers/specs/2026-12-02-content-drafts-part-b-design.md` (Part B addendum, binding
on order) over `docs/superpowers/specs/2026-12-01-content-drafts-design.md` (the design).
**Facts map:** `docs/superpowers/plans/partb/recon.md`
(file:line references, as of the branch point, for every piece named below)

## Global Constraints

- Every hazard and shared utility in `CLAUDE.md` applies: `ui::add_button`, `ui::form_checkbox`,
  `ui::page_link` (Preview and any link opened in a new tab), `ui::modal_dialog`, status_region
  `report`/`announce`, `ui::set_plain_text`, `db::open_domain` with migrations, `db::begin_immediate`,
  `src/widgets/dirty_form.hpp` for every dirty-tracked form, `admin::refresh_actor` first in every press
  with nothing app-level after a signed-out return, `image_source` for every renderer (never
  `media_db` directly in a renderer), `admin::image_keys_of` as the one "keys a draft uses".
- No `<details>`, `<summary>`, `<del>` or `<dialog>` created in an Ajax update; no `Wt::JSlot`.
- Without JavaScript every action works: Save draft always enabled, confirmations in the inline
  `#editor-confirm` box, Preview a link.
- The publish order is Part A's, one sequence: re-check sign-in and `publish_refusal`; list the draft's
  tray photos (media); record History (failure undoes media); write content in one immediate
  transaction (failure undoes media, keeps History); apply album changes; delete the draft at the
  version published. `expect_no_draft` and `expected_version` behave as for pages.
- Existing rows stay live: migration sets `published = 1` for every existing robot, sponsor and event.
  A new robot, sponsor or event starts **Not on site** with a draft.
- Not on site: a robot's page is the ordinary 404 (and so is a legacy 301 target); a sponsor is not in
  the sponsors section; an event is not in the schedule or Upcoming Events. An administrator's preview
  still renders them.
- Copy is American English. Labels reuse Part A's ("Save draft", "Saved ✓", "Preview", "Publish draft…",
  "Save & publish…", "Published ✓", "Publish…", "Discard draft…", "Unpublish…") with "Delete robot…",
  "Delete sponsor…", "Delete event…"; the "This …" block heading is "This robot" / "This sponsor" /
  "This event".
- Every new control reachable only after a press goes into `e2e/specs/a11y-states.spec.ts`; every new
  signed-in route into `e2e/specs/no-sideways-scroll.spec.ts`; axe through `scanBothSchemes`.
- Build with `cmake --build build -j8` (never bare `-j`). Every new test fails with its code removed
  (mutate, confirm FAIL, restore, `touch`, rebuild).
- Commits end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

1. A database from before this branch (no `published` columns) must open, migrate once, and show every
   existing robot, sponsor and event exactly as before — Task 3's migration test on a pre-v2 fixture.
2. History "Revert" and `--export-content` → seed round trip of a robot/sponsor/event must keep
   `published` (a reverted or re-seeded Not-on-site robot must not come back live, and a snapshot
   written before this branch, with no `published` key, reads as live) — Task 3's tests.
3. A link on a page (the "Our robots" link list) to a Not-on-site robot must not be shown to a visitor
   — Task 3's renderer test.
4. A robot slug change in a draft whose new album name already has photos must be refused at publish
   with the draft kept, not half-applied — Task 5's publish test.
5. Two people editing the same robot/sponsor/event draft: a second Save draft over a newer version is
   refused and keeps the typing; publishing a draft someone saved again meanwhile keeps their newer draft
   — Tasks 5–7 (one stale test per kind).

---

### Task 1: The shared editor frame

**Files:**
- Create: `src/admin/draft_editor_frame.hpp`, `src/admin/draft_editor_frame.cpp`
- Modify: `src/admin/page_editor.cpp` (banner l.701-740, bar l.1005-1091, this-page l.1093-1143,
  `confirmation`/`ask`/`fill_confirmation` l.340-353, l.1145-1229), `CMakeLists.txt`
- Test: `tests/test_draft_editor_frame.cpp`; regression net `e2e/specs/page-drafts.spec.ts`,
  `e2e/specs/drafts-visitor.spec.ts`, `a11y-states.spec.ts` page editor/draft states

**Interfaces:**
- Produces (namespace `admin`):
  - `struct confirmation { std::string title, question, confirm_label, confirm_id; std::function<void()> action; ui::button_kind confirm_kind{ui::button_kind::destructive}; std::function<void(Wt::WContainerWidget*)> details{}; };` (moved from page_editor).
  - `struct frame_words { std::string kind_noun; /* "page", "robot", … */ std::string this_heading; /* "This page" */ std::string delete_label; /* "Delete page…" */ std::string publish_id; /* "publish-page" */ std::string this_id; /* "this-page" */ };`
  - `struct frame_state { bool live; std::optional<draft_entry> draft; bool draft_unreadable; bool draft_older; /* live changed since based_on_revision */ bool just_saved; bool just_published; bool publisher; bool may_delete; std::string preview_path; std::string live_title; };`
  - `class draft_editor_frame` constructed with `(Wt::WContainerWidget* form, std::string form_id, frame_words, ui::modal_dialog& confirm_dialog, const render_context& ctx)`; methods
    `void add_banner(Wt::WContainerWidget* parent, const frame_state&);`
    `Wt::WContainerWidget* add_confirm_host(Wt::WContainerWidget* parent);` (id `editor-confirm-host`)
    `void add_bar(Wt::WContainerWidget* parent, const frame_state&, std::function<void()> on_save, std::function<void()> on_publish, std::function<void(int version)> on_discard);`
    `void add_this_block(Wt::WContainerWidget* parent, const frame_state&, std::function<void()> on_unpublish, std::function<void()> on_delete, std::string unpublish_question, std::string delete_question);`
    `void ask(confirmation);` (popup with Ajax, inline `#editor-confirm` box without — decided at the press)
    `void set_focus_target(Wt::WWidget*);` (where focus returns after a confirmation)
    `void mark_clean(); void mark_dirty();` (`ui::mark_saved` when `just_saved`, else `ui::mark_clean`; `ui::mark_changed`)
    `Wt::WPushButton* save_button() const; Wt::WPushButton* publish_button() const;`
  - Every DOM id and label stays exactly what the page editor renders today (`#draft-banner`,
    `#draft-banner-text`, `#draft-banner-older`, `#draft-banner-preview`, `#editor-bar`,
    `#editor-bar-status`, `#discard-draft`, `#preview-draft`, `#save-draft`, `#editor-confirm`,
    `#editor-confirm-question`, `#confirm-keep`, the confirm ids). The Publish button's id and the
    "This …" block's id come from `frame_words` (`#publish-page` / `#this-page` on pages;
    `#publish-robot` / `#this-robot` etc. elsewhere). The banner's words use `kind_noun` ("The live
    page has not changed." becomes "The live robot has not changed." for a robot; pages read exactly
    as today).

- [ ] **Step 1: Run the regression net first** — `page-drafts.spec.ts`, `drafts-visitor.spec.ts` and
  `a11y-states.spec.ts -g "page editor|draft|publish|unpublish|discard"` — record the pass counts.
- [ ] **Step 2: Failing unit tests** `tests/test_draft_editor_frame.cpp` (WTestEnvironment, like
  `tests/test_staff_section.cpp`): `bar for a drafter has Save draft and Preview, no Publish`;
  `bar for a publisher with a draft labels Publish draft…`; `banner absent without a draft`;
  `banner for an unreadable draft says so`; `ask without Ajax fills #editor-confirm with the question,
  Keep editing and the confirm button`; `this block for a drafter has no Unpublish or Delete`.
- [ ] **Step 3: Implement** the frame by moving code, not rewriting it; banner wording change as above
  (update the one page-drafts assertion that reads "The live page has not changed." if it exists).
- [ ] **Step 4: Rebuild the page editor on it**; delete the moved code from `page_editor.cpp`.
- [ ] **Step 5: Run** the unit tests and the Step 1 net — same pass counts.
- [ ] **Step 6: Commit** `refactor(admin): the draft editor frame, shared before Part B`.

### Task 2: The publish steps, shared

**Files:**
- Create: `src/admin/draft_publish_steps.hpp`, `src/admin/draft_publish_steps.cpp`
- Modify: `src/admin/draft_publish.{hpp,cpp}`
- Test: `tests/test_draft_publish.cpp` (existing must pass unchanged), new cases in `tests/test_draft_publish_steps.cpp`

**Interfaces:**
- Produces (namespace `admin`):
  - `struct tray_listing`, `struct alt_rewrite`, `struct media_plan` (moved, unchanged).
  - `media_plan plan_media(const render_context&, const draft_payload&, const std::set<std::string>& used_keys, const media::manifest_document&);` — `used_keys` is what the kind's snapshot uses (a page passes its section image keys; a robot its hero; a sponsor its logo; an event nothing); album adds and placements are read from the payload as today.
  - `std::string rewrite_alt_texts(...)`, `std::string apply_album_changes(...)` (moved, unchanged signatures).
  - `class media_step { public: static std::optional<media_step> apply(const render_context&, const media_plan&, std::string& why); void undo(); void commit(); /* removes tray rows after content succeeds */ };` — the list → rewrite → (undo) lambda of `publish_page_draft` as a type.
  - `template` or callback form of the sequence: `publish_result run_publish(const render_context&, entity_kind, long long id, std::optional<int> expected_version, const publish_hooks&, const publish_kind_ops&);` where
    `struct publish_kind_ops { std::function<std::optional<std::string>(std::string& why)> read_draft; /* snapshot json or refusal */ std::function<std::string()> field_refusal; std::function<std::set<std::string>()> used_keys; std::function<std::string(/*before*/)> summary; std::function<std::string()> before_json; std::function<void()> write_content; /* throws */ std::function<void()> after_content; /* e.g. robot album move; returns nothing, may set a note */ bool from_live; };`
    The implementer may shape `publish_kind_ops` differently if a cleaner form appears; the constraint is one sequence function that every kind calls, in the order in Global Constraints.
- `publish_page_draft` becomes a thin caller of `run_publish`; its public signature, outcomes and messages are unchanged.

- [ ] **Step 1: Run** `ctest -R draft_publish` — record (regression net).
- [ ] **Step 2: Failing unit tests** in `test_draft_publish_steps.cpp`: `plan_media lists a tray photo
  used only by used_keys`; `media_step undo unlists the tray photo and restores the alt text`;
  `run_publish records History before writing content`; `run_publish undoes media when write_content throws`.
- [ ] **Step 3: Implement** by moving code out of `draft_publish.cpp`'s anonymous namespace.
- [ ] **Step 4: Run** all `draft_publish*` tests and `e2e/specs/page-drafts.spec.ts` — PASS.
- [ ] **Step 5: Commit** `refactor(admin): one publish sequence for every kind`.

### Task 3: `published` for robots, sponsors and events

**Files:**
- Modify: `src/content/robot.hpp`, `sponsor.hpp`, `event.hpp` (entry + record field `published`),
  `src/content/content_db.{hpp,cpp}` (open_domain migrations; `restore_robot/sponsor/event` column
  lists; filters), `src/admin/entity_snapshot.cpp` (to/from json, missing key → true),
  `src/admin/content_export.cpp`, `src/content/seed_loader.cpp`, `src/admin/history_view.cpp` (revert keeps
  it), `src/pages/...`/`northtown_app.cpp:889-905` (robot 404), `src/widgets/sponsors_section.cpp`,
  `src/widgets/schedule_section.cpp`, `src/widgets/section_renderers.cpp` (link list), the three
  `create_*` flows (start Not on site; their report text)
- Test: `tests/test_content_db.cpp` (or the file holding content_db tests), `tests/test_entity_snapshot.cpp`,
  `tests/test_seed_loader.cpp`, `tests/test_sponsors_section.cpp`, `tests/test_schedule_section.cpp`,
  section renderer tests, `e2e/specs/public.spec.ts`

**Interfaces:**
- Produces: `bool published{true}` on `robot_entry`, `sponsor_entry`, `event_entry`.
- Produces: `content_db::find_robot(slug)` unchanged signature but returns only a published robot;
  `find_robot_any(slug)` for admin/preview callers that need unpublished ones (or a `bool published_only`
  parameter following `load_pages(bool)` — pick one and use it everywhere);
  `load_sponsors_by_tier(tier, bool published_only = true)`; `load_upcoming_events(now, bool published_only = true)`;
  `load_events_by_season(bool published_only = true)`. Admin `load_*_all` unchanged (all rows).
- Migration: content domain `version 2`, "Robots, sponsors and events: published", three
  `pragma_table_info` guards, `alter table "<t>" add column "published" boolean not null default 1`.
- Link lists: a link whose href is `/robots/<slug>` for a robot that is not published (or does not
  exist) is dropped from a visitor's render (the line, not the whole list); an administrator's preview
  keeps it. The renderer asks through a callback in its render context, not `content_db` directly, if
  that keeps `section_renderers` free of a new dependency — implementer's call.
- Create flows: `create_robot/sponsor/event` insert `published = false` and say "Created a robot. It is
  not on the site until it is published." (sponsor/event likewise). The draft itself is created by
  Tasks 5–7's editors on first Save draft; until then the row is Not on site with no draft.

- [ ] **Step 1: Failing tests:**
  - `content_db: a database without published columns migrates to version 2 with every row published`
    (build a fixture DB at the pre-v2 schema with one robot, sponsor and event; open; assert version 2 and
    `published == true` for each; open again — no second alter).
  - `find_robot does not return an unpublished robot`; `load_sponsors_by_tier skips unpublished`;
    `load_upcoming_events and load_events_by_season skip unpublished`.
  - `restore_robot keeps published=false` (and sponsor, event).
  - `entity_snapshot: robot json without "published" reads as published; with false reads false` (×3 kinds).
  - `seed_loader reads published and export writes it` (round trip, ×3).
  - `link list drops a link to a Not-on-site robot for a visitor` and `keeps it in an administrator's preview`.
  - e2e `public.spec.ts`: `a newly created robot's page is the ordinary 404` (create a robot as admin —
    it now starts Not on site — and assert its `/robots/<slug>` is the 404; delete it afterwards in a `finally`).
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the unit tests, `public.spec.ts`, `sponsors.spec.ts`, `no-needs-input.spec.ts`,
  `serial-after-all/unresolved-assets.spec.ts` (via full `main` + serial) — PASS.
- [ ] **Step 5: Commit** `feat(content): robots, sponsors and events are live or not on site`.

### Task 4: Previews and placements for robots and sponsors

**Files:**
- Modify: `src/pages/robot_page.{hpp,cpp}` (take `media::image_source&`), `northtown_app.cpp:1164`
  (pass `live_images`), `src/media/image_source.{hpp,cpp}` (`draft_images` matches `robot-hero` and
  `sponsor-logo` placements), `src/admin/draft_db.cpp` (`image_keys_of` reads a robot's
  `hero_asset_key` and a sponsor's `logo_asset_key` from the snapshot), `src/widgets/sponsors_section.{hpp,cpp}`
  and `src/widgets/schedule_section.{hpp,cpp}` (an optional override entry for preview), `src/admin/draft_preview.{hpp,cpp}`
- Test: `tests/test_image_source.cpp`, `tests/test_draft_db.cpp`, `tests/test_robot_page.cpp` (create if absent),
  `tests/test_sponsors_section.cpp`, `tests/test_schedule_section.cpp`

**Interfaces:**
- Produces: `void draft_images::begin_item(std::string where);` — sets the current placement `where`
  for a non-section use (`"robot-hero"`, `"sponsor-logo"`); `placement_for` matches it like a section.
  Renderers call `images.begin_item("robot-hero")` before the hero and `"sponsor-logo"` before a sponsor's
  logo (a no-op on `image_source`'s base: add `virtual void begin_item(const std::string&) {}`).
- Produces: `robot_page(const robot_entry&, media::image_source&, const std::string& site_url)`.
- Produces: `make_sponsors_section(section, content_db&, image_source&, site_url, std::optional<sponsor_entry> override = {})` —
  `override` replaces the row with its id (or is added, for a sponsor not yet published) for a preview;
  `make_schedule_section(..., std::optional<event_entry> override = {})` likewise.
- Produces (draft_preview.hpp): `std::unique_ptr<Wt::WWidget> make_robot_preview(long long id, const render_context&);`
  `make_sponsor_preview(long long id, …)`, `make_event_preview(long long id, …)` — each renders the
  public renderer with the draft (or the live row with no draft) through `draft_images`, wrapped in
  `withholding_images` for a drafter, with Part A's note (`note_draft` / `note_live` /
  `note_unreadable`) linking back to the editor. Sponsor preview renders the sponsors section of the
  sponsor's tier; event preview renders the schedule for the event's season with an "Upcoming" list
  when the event is upcoming.

- [ ] **Step 1: Failing tests:** `draft_images gives a robot-hero placement's alt text`; `…sponsor-logo…`;
  `image_keys_of counts a robot draft's hero and a sponsor draft's logo`; `robot_page renders the hero
  through the image_source`; `sponsors section with an override shows the draft's name and logo`;
  `schedule with an override shows the draft's title`.
- [ ] **Step 2–4:** run (FAIL), implement, run (PASS) plus `public.spec.ts`, `sponsors.spec.ts`.
- [ ] **Step 5: Commit** `feat(drafts): previews and image placements for robots, sponsors and events`.

### Task 5: The robot editor on drafts, with its gallery

**Files:**
- Modify: `src/admin/robot_editor.{hpp,cpp}` (rebuilt on the frame), `src/admin/draft_publish.{hpp,cpp}`
  (`publish_robot_draft`, `unpublish_robot`, `describe_robot_publish`), `src/admin/admin_shell.cpp`
  (`/admin/robots/<id>/preview` → `make_robot_preview`), the page editor's album list UI moved into a
  shared widget `src/admin/album_draft_editor.{hpp,cpp}` (from `page_editor.cpp`'s
  `open_album_picker`/`add_to_album`/remove flow) and used by both
- Test: `tests/test_draft_publish.cpp` (robot cases), `e2e/specs/robot-drafts.spec.ts` (new),
  `a11y-states.spec.ts`, `no-sideways-scroll.spec.ts`, existing `admin.spec.ts` robot tests updated

**Interfaces:**
- Consumes: Task 1 frame, Task 2 `run_publish`, Task 3 `published`, Task 4 preview and `begin_item`.
- Produces: `publish_result publish_robot_draft(const render_context&, long long robot_id, const publish_hooks& = {}, std::optional<int> expected_version = std::nullopt);`
  `bool unpublish_robot(const render_context&, long long robot_id);`
  `publish_preview describe_robot_publish(const render_context&, long long robot_id);`
- Behaviour: fields as today; hero through `add_choose_image_button(..., placement_hook{.where = "robot-hero", …})`
  with the tray shown (`show_tray`) and alt text asked; gallery = the album named by the draft's slug,
  edited as `album_changes` in the draft through the shared album widget; on publish a slug change is
  checked with `robot_album_move_refusal` in `field_refusal` (refused → `publish_outcome::refused`,
  draft kept) and applied with `move_robot_album` in `after_content` (its sentence added to the
  message); History summary from `describe_robot_change`; delete through the frame's confirmation
  ("Delete the robot '<name>'? It leaves the site at once, with its draft."), discarding the draft.
  The admin-polish `follow_dirty("robot-form", …)` Save wiring is replaced by the frame's bar.
  Form id `robot-editor-form`; ids `#publish-robot`, `#this-robot`, `#delete-robot`.

- [ ] **Step 1: Failing tests:** unit `publish_robot_draft writes the robot and records History`;
  `…refuses a slug whose album already has photos and keeps the draft`; `…moves the album on a slug change`;
  `…stale expected_version is refused`; `unpublish_robot takes it off`.
  e2e `robot-drafts.spec.ts`: `a drafter drafts a robot with a tray hero photo and alt text; the visitor
  sees nothing; a coach publishes; the visitor sees it`; `a new robot is Not on site until published`;
  `a gallery photo added in the draft appears only after publish`; `a second Save draft over a newer one
  is refused and keeps the typing`; `without JavaScript the drafter's Save draft and the coach's publish work`.
  a11y states: `robot editor with a draft banner`, `robot publish confirmation`, `robot delete confirmation`.
- [ ] **Step 2–4:** run (FAIL), implement, run (PASS) with `admin.spec.ts`, `page-drafts.spec.ts` (album
  widget shared), `no-sideways-scroll.spec.ts`.
- [ ] **Step 5: Commit** `feat(admin): robots are drafted, previewed and published`.

### Task 6: The sponsor editor on drafts

As Task 5, for sponsors: `publish_sponsor_draft`, `unpublish_sponsor`, `describe_sponsor_publish`;
`/admin/sponsors/<id>/preview`; logo through `placement_hook{.where = "sponsor-logo"}`; tier and order in
the draft; History summary from the sponsor editor's existing change description; form id
`sponsor-editor-form`; ids `#publish-sponsor`, `#this-sponsor`, `#delete-sponsor`. Tests: unit publish /
stale / unpublish; e2e `sponsor-drafts.spec.ts`: drafter drafts a logo from the tray, coach publishes,
the sponsors page shows it only then; a new sponsor is Not on site; a stale save refused; no-JS path;
a11y states for its banner and confirmations. Commit `feat(admin): sponsors are drafted, previewed and published`.

### Task 7: The event editor on drafts

As Task 5, for events (no images): `publish_event_draft`, `unpublish_event`, `describe_event_publish`;
`/admin/events/<id>/preview`; form id `event-editor-form`; ids `#publish-event`, `#this-event`,
`#delete-event`; the list's Starts/Ends exception stays. e2e `event-drafts.spec.ts`: drafter drafts an
upcoming event, it is absent from Upcoming Events and the schedule until a coach publishes; a stale save
refused; no-JS path; a11y states. Commit `feat(admin): events are drafted, previewed and published`.

### Task 8: Drafters' routes, worklists, the drafts list, and docs

**Files:** `src/admin/admin_routes.hpp` (`may_open`: `/admin/robots`, `/admin/sponsors`, `/admin/events`,
`/<kind>/<id>`, `/<kind>/<id>/preview` for a drafter), `src/admin/draft_worklists.{hpp,cpp}` (no kind is
skipped; `draft_label` per kind: "Draft of the <title> page", "Draft of the robot <name>", "Draft of the
sponsor <name>", "Draft of the event <title>"; `draft_row` carries the kind and the editor path), the
dashboard tile count, `src/admin/media_worklist.cpp` references, `e2e/specs/drafts-visitor.spec.ts`
(the coach-only 404 list loses the three tabs and gains what stays coach-only), `CLAUDE.md` (Part B
complete paragraph; `draft_editor_frame`, `draft_publish_steps` as shared utilities), `docs/future-work.md`
(remove the two Part B entries), `docs/known-issues.md`, `README.md` if it lists editor behaviour.

- [ ] **Step 1: Failing tests:** `may_open lets a drafter open robots, sponsors, events and their
  previews, and nothing else new`; `collect_draft_references names a robot draft "Draft of the robot …"`;
  e2e `the drafts list shows a robot, a sponsor and an event draft with links to their editors`;
  `a drafter's tab bar shows Pages, Robots, Sponsors, Events and Photos`.
- [ ] **Step 2–4:** run (FAIL), implement, run (PASS); then the full gate:
  `cmake --build build -j8 && ctest --test-dir build -j8` and `cd e2e && npm test` (all projects) — 100%
  and exit 0, flaky tests named.
- [ ] **Step 5: Commit** `feat(admin): drafters open robots, sponsors and events` and `docs: drafts Part B`.
