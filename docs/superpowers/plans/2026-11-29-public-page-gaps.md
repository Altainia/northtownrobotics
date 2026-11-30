# Public Pages Show Only What Is There — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** No NEEDS-INPUT marker, missing-image frame, empty gallery or title-repeating heading reaches a public page.

**Architecture:** One content predicate (`content::is_shown_text`) and one section-heading helper (`ui::add_section_heading` / `ui::child_heading_tag`) are written once and used by every public renderer. `make_asset_image` returns `nullptr` for an unresolved key and every caller skips it. A section with nothing under its heading returns `nullptr` from `render_section`. The repeated headings are cleared in `content/pages.json`. The e2e placeholder gate becomes a server-log gate.

**Tech Stack:** C++23, Wt 4.15, Catch2 with `Wt::Test::WTestEnvironment`, Playwright.

**Spec:** `docs/superpowers/specs/2026-11-29-public-page-gaps-design.md`

## Global Constraints

- Build with `cmake --build build -j8`, never a bare `-j` (it has run the machine out of memory).
- Run unit tests with `ctest --test-dir build -R <pattern> --output-on-failure`, and run the whole suite before each commit.
- Each new test must fail with its code removed before it is trusted (CLAUDE.md). `touch` a source file after restoring it, before rebuilding.
- Text widgets use `ui::set_plain_text` / `ui::add_*` from `src/widgets/ui_text.hpp`, never `setText` followed by a format.
- Heading levels must never skip: axe runs with zero exclusions, in both palettes.
- Admin counting is untouched. `admin::find_needs_input`, `admin::count_needs_input` and the missing-key worklist must find exactly what they find today.
- Public renderers must not include anything under `src/admin/`.
- American spelling in any copy.
- Commit messages end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **A marker with leading whitespace or a newline** (`"\n  NEEDS-INPUT: …"`, which the admin editors keep verbatim) must be hidden like a bare one. Pinned in Task 1.
2. **A marker in the middle of real prose** must leave the prose visible. Only a body that *starts* with the marker after trimming is hidden. Pinned in Task 1.
3. **A staff row where every key is set but none resolves** must draw no frames at all, not a row of empty frames. Pinned in Task 3.
4. **A schedule season whose events are all hidden** must not leave a bare "2025 Season" heading. Pinned in Task 5.
5. **A spec-created missing key** (admin specs make `e2e-…` keys on purpose) must not trip the new log gate, but a seeded key must. Pinned in Task 7.

---

### Task 1: The marker predicate

**Files:**
- Create: `src/content/needs_input.hpp` (header-only)
- Modify: `src/admin/needs_input.hpp:15` (the constant becomes an alias)
- Test: `tests/test_needs_input.cpp`. Its target already exists; add `#include "content/needs_input.hpp"`, header-only, so `tests/CMakeLists.txt` is unchanged.

**Interfaces:**
- Produces:
  - `namespace content { inline constexpr std::string_view needs_input_marker = "NEEDS-INPUT"; bool is_needs_input(std::string_view text); bool is_shown_text(std::string_view text); }`
  - `is_needs_input`: true when `text::trim(text)` starts with the marker.
  - `is_shown_text`: `!text::is_blank(text) && !is_needs_input(text)`.
  - `admin::needs_input_marker` stays, defined as `content::needs_input_marker`.

- [ ] **Step 1: Write the failing tests** in `tests/test_needs_input.cpp`, as `TEST_CASE("is_shown_text hides a body that is a marker, and nothing else", "[needs_input]")`:
  - `CHECK_FALSE(content::is_shown_text(""))`
  - `CHECK_FALSE(content::is_shown_text("  \n"))`
  - `CHECK_FALSE(content::is_shown_text("NEEDS-INPUT: awards are not published"))`
  - `CHECK_FALSE(content::is_shown_text("\n  NEEDS-INPUT: x"))`
  - `CHECK(content::is_shown_text("Real prose. NEEDS-INPUT: a later gap"))`
  - `CHECK(content::is_shown_text("needs-input"))` (the marker is case-sensitive, as the admin count is)
  - `STATIC_CHECK(admin::needs_input_marker == content::needs_input_marker)`
- [ ] **Step 2: Build, run `ctest --test-dir build -R needs_input`, and expect a compile failure** (the header does not exist yet).
- [ ] **Step 3: Implement both functions in `src/content/needs_input.hpp`, `inline`, using `text::trim` and `text::is_blank`.** Change `admin::needs_input_marker` to alias the content constant.
- [ ] **Step 4: Run `ctest --test-dir build -R needs_input` and expect PASS,** including the existing admin counting cases, unchanged.
- [ ] **Step 5: Commit** with the message `feat(content): one predicate for text a visitor may see`.

### Task 2: The section heading helper

**Files:**
- Create: `src/widgets/section_heading.hpp` (header-only)
- Test: `tests/test_section_heading.cpp`, a new target in `tests/CMakeLists.txt` modelled on `test_staff_section`, with no extra sources (Wt and Wt::Test only)

**Interfaces:**
- Consumes: `content::is_shown_text` (Task 1); `ui::add_heading` (`ui_text.hpp`).
- Produces:
  - `namespace ui { bool add_section_heading(Wt::WContainerWidget* container, const section_entry& section); std::string child_heading_tag(bool section_has_heading, int depth = 1); }`
  - `add_section_heading` adds an `h2` holding `section.heading` when `content::is_shown_text(section.heading)` is true, and returns whether it did.
  - `child_heading_tag(true, 1) == "h3"`, `(false, 1) == "h2"`, `(true, 2) == "h4"`, `(false, 2) == "h3"`.

- [ ] **Step 1: Write the failing tests:**
  - A heading "Coaches" adds one `h2` with that text and returns true.
  - An empty heading and a marker heading each add nothing and return false (`container->count() == 0`).
  - The four `child_heading_tag` values above.
- [ ] **Step 2: Build and run `ctest --test-dir build -R section_heading`; expect FAIL (no header).**
- [ ] **Step 3: Implement the two functions in `section_heading.hpp`.**
- [ ] **Step 4: Run it again and expect PASS.**
- [ ] **Step 5: Commit** with the message `feat(widgets): one rule for a section heading and the levels under it`.

### Task 3: An unresolved image renders nothing

**Files:**
- Modify: `src/widgets/asset_image.cpp:37-61`, `src/widgets/asset_image.hpp` (its doc comment)
- Modify the callers:
  - `src/widgets/section_renderers.cpp:71,87,109,139,162`
  - `src/pages/robot_page.cpp:84,107`
  - `src/widgets/staff_section.cpp:45-65`
  - `src/widgets/alumni_section.cpp:41`
  - `src/widgets/sponsors_section.cpp:60-69`
- Modify: `resources/scss/_sections.scss`. Delete the `.asset-placeholder` rule (around line 204) and remove `.asset-placeholder` from the `:is(img, .asset-placeholder)` selectors at lines 47 and 78.
- Test: `tests/test_asset_image.cpp`, `tests/test_staff_section.cpp`, `tests/test_alumni_section.cpp`, `tests/test_sponsors_section.cpp`

**Interfaces:**
- Produces: `std::unique_ptr<Wt::WWidget> make_asset_image(media_db&, const std::string& key)`, which returns `nullptr` when `resolve_image(...).resolved` is false. It still writes `media: unresolved asset key '<key>'` to `std::cerr`; Task 7's gate matches that prefix. `resolve_image` is unchanged.
- Rule for callers: never `addWidget(nullptr)`. A gallery `figure` whose image is null is not created, so no caption is left behind. `section_renderers.cpp`'s split check (`is_split`) also needs the image to resolve. Give that file a local `bool resolves(media_db&, const std::string& key)` (`resolve_image(media, key).resolved`); Task 4 uses it too.

- [ ] **Step 1: Write the failing tests:**
  - `test_asset_image`: `make_asset_image(db, "logo.frc") == nullptr`, and a known key still returns a `WImage`.
  - `test_staff_section`: rewrite "a staff photo key naming nothing keeps the placeholder, in the same frame" as `"a staff photo key naming nothing is treated as no key"`, with two cases:
    - One coach resolves and one does not: the second card's `widget(0)` has `staff-photo-none` and `aria-hidden="true"`.
    - Both keys are set and neither resolves: neither card holds any `staff-photo` element (Review Focus 3).
  - `test_alumni_section`: an alumnus with an unresolved key has the `h3` name as the card's first widget.
  - `test_sponsors_section`: a sponsor with an unresolved logo has no `sponsor-logo-plaque` child and still has its `sponsor-name`.
- [ ] **Step 2: Build and run `ctest --test-dir build -R "asset_image|staff_section|alumni_section|sponsors_section"`; expect the new cases to FAIL.**
- [ ] **Step 3: Implement `make_asset_image`'s null return and update every caller listed in Files.** In staff, compute `any_photo` over keys that resolve, and treat an unresolved key as no key. Delete the placeholder CSS.
- [ ] **Step 4: Run the same tests and expect PASS.** Then `grep -rn asset-placeholder src resources/scss tests` must print nothing. `e2e/specs/assets.spec.ts` still names it; Task 7 removes that.
- [ ] **Step 5: Commit** with the message `feat(media): a missing image renders nothing on a public page`.

### Task 4: Content sections and robot pages drop what is not there

**Files:**
- Modify: `src/widgets/section_renderers.cpp`: `add_heading` becomes `ui::add_section_heading`; `add_body`; `is_split`; the four renderers; `render_section`
- Modify: `src/pages/robot_page.cpp`: `add_prose` and the season, hero and gallery parts
- Modify: `src/northtown_app.cpp`: the caller of `show_robot`
- Test: `tests/test_section_renderers.cpp` (new target; its sources are those `render_section` pulls in, which the builder copies from the main target's list for `section_renderers.cpp`) and `tests/test_robot_routing.cpp`

**Interfaces:**
- Consumes: `content::is_shown_text` (Task 1), `ui::add_section_heading` (Task 2), `make_asset_image` returning null (Task 3).
- Produces:
  - `render_section(section, ctx)` returns `nullptr` for a hero, text, cards or gallery section with no shown body, no image that resolves, and (gallery) no album item whose image resolves. A heading alone is not content.
  - `content_page.cpp:34` already skips a null.

Rules:
- A body is drawn only when `is_shown_text(body)`. `is_split` requires `is_shown_text(body)`, a key that resolves, and no images in the body.
- A cards section with a marker body has no `card-grid`.
- Gallery captions are drawn only when `is_shown_text`.
- Robot page:
  - About, Specifications and Awards are each drawn (heading and body) only when `is_shown_text`.
  - The season line is drawn only when `is_shown_text`.
  - The "Gallery" `h2` is drawn only if at least one album item resolves.
  - If `content::is_needs_input(robot.name)`, the app shows the ordinary 404 (`show_not_found()`), not `show_robot`.

- [ ] **Step 1: Write the failing tests:**
  - `test_section_renderers.cpp`, each through `render_section` with a `WTestEnvironment`, an in-memory `media_db` scanned from a temp manifest (as `test_asset_image.cpp:14` does), and a `render_context`:
    - A text section whose body is a marker and that has no image returns `nullptr`.
    - A text section with a marker body and a resolving image renders the image without `section-split`.
    - A text section with a shown body and an unresolved image renders the body without `section-split`.
    - A gallery whose album is empty returns `nullptr`.
    - A gallery whose only item does not resolve returns `nullptr`.
    - A gallery with one resolving item renders one `figure`.
    - A gallery item with a marker caption has no `figcaption`.
    - A cards section with a marker body and no image returns `nullptr`.
    - A section whose heading is a marker but whose body is real renders the body with no `h2`.
  - `test_robot_routing.cpp`:
    - A robot whose description, specs and awards are markers renders no `h2` named "About", "Specifications" or "Awards", and its text contains no `NEEDS-INPUT`.
    - A robot whose only album item does not resolve has no "Gallery" `h2`.
    - A season of `"NEEDS-INPUT: x"` renders no `.robot-season`.
- [ ] **Step 2: Build and run `ctest --test-dir build -R "section_renderers|robot_routing"`; expect FAIL.**
- [ ] **Step 3: Implement the rules above.** `render_section` decides emptiness per renderer, inside each `render_*` (each knows its own content), returning `nullptr` from there.
- [ ] **Step 4: Run the same tests and expect PASS,** then run the full `ctest --test-dir build`.
- [ ] **Step 5: Commit** with the message `feat(pages): sections and robot pages show only what is there`.

### Task 5: Events, sponsors, staff and alumni: the marker rule and heading levels

**Files:**
- Modify: `src/widgets/schedule_section.cpp`, `src/widgets/sponsors_section.cpp` (including `has_real_link` at line 16), `src/widgets/staff_section.cpp`, `src/widgets/alumni_section.cpp`
- Test: `tests/test_schedule_section.cpp`, `tests/test_sponsors_section.cpp`, `tests/test_staff_section.cpp`, `tests/test_alumni_section.cpp`

**Interfaces:**
- Consumes: `content::is_shown_text`, `content::is_needs_input` (Task 1); `ui::add_section_heading`, `ui::child_heading_tag` (Task 2).

Rules (spec, "The marker rule"):
- **An identifying field that is a marker hides the whole item:** an event's title, a sponsor's name, a staff or alumni person's name. Any other field that is not shown text hides only that field: an event's location and description, a sponsor's url (replacing `has_real_link`'s own `starts_with` check), a staff role or email, an alumni team role or note.
- **Empty lists keep their existing messages.**
  - Upcoming with no visible events shows "No upcoming events are scheduled right now. Check back soon."
  - A schedule season with no visible events is not drawn, heading included (Review Focus 4). With no visible season at all it shows "The season schedule has not been published yet."
  - A sponsor tier with no visible sponsor shows "No sponsors listed yet."
  - Staff or alumni with no visible person show their own empty-state sentence.
- **Each section heading comes from `ui::add_section_heading`.** Child levels come from `child_heading_tag(has_heading, depth)`:
  - sponsors: tiers at depth 1
  - upcoming: event titles at depth 1
  - schedule: seasons at depth 1, event titles at depth 2
  - staff and alumni: names at depth 1

- [ ] **Step 1: Write the failing tests:**
  - Heading levels with no section heading:
    - sponsors gives tiers `h2`
    - upcoming gives titles `h2`
    - schedule gives a season `h2` and titles `h3`
    - alumni and staff give names `h2`
  - With a heading, the existing level assertions still hold. Update `test_alumni_section.cpp:58,75` and `test_sponsors_section.cpp:96,129` only where a new case needs it; the existing "Our Sponsors" / "Team Alumni" fixtures may stay as test data.
  - Marker cases:
    - An event titled with a marker is absent.
    - A schedule whose only event in 2025 is a marker has no "2025 Season" heading.
    - An event with a marker location has no `.event-location`.
    - A sponsor named with a marker is absent, and an all-marker tier shows "No sponsors listed yet."
    - A sponsor with a marker url renders its name as text, not a link (the existing test may already cover this; keep it).
    - A staff person with a marker role has no `.staff-role`.
    - An alumnus with a marker note has no note text.
- [ ] **Step 2: Build and run `ctest --test-dir build -R "schedule_section|sponsors_section|staff_section|alumni_section"`; expect FAIL.**
- [ ] **Step 3: Implement the rules.**
- [ ] **Step 4: Run the same tests and expect PASS,** then run the full `ctest --test-dir build`.
- [ ] **Step 5: Commit** with the message `feat(sections): lists hide marker items and keep heading levels without a heading`.

### Task 6: Clear the repeated headings

**Files:**
- Modify: `content/pages.json`. Set `"heading": ""` on these five sections:
  - resources (cards, line 117)
  - sponsors (line 131)
  - upcoming-events (line 144)
  - schedule (line 158)
  - alumni (line 186, "Team Alumni")
- Modify: any e2e spec that asserts one of the cleared headings. Look with `grep -rn "Our Sponsors\|Team Alumni" e2e/` and check the `h2` assertions on those five routes. `e2e/routes.ts` holds the `h1`s, which do not change.

- [ ] **Step 1: Make the edit.** Run `ctest --test-dir build -R seed_loader` and expect PASS (the seed still loads).
- [ ] **Step 2: Rebuild the binary,** then run `cd e2e && npx playwright test specs/a11y.spec.ts specs/pages.spec.ts` (or whichever specs cover those routes; find them with `grep -ln "'/sponsors'\|'/alumni'" e2e/specs`). Expect PASS, which includes axe's heading-order check on all five pages in both palettes.
- [ ] **Step 3: Commit** with the message `content: no section heading repeats its page title`.

### Task 7: The e2e gates

**Files:**
- Modify: `e2e/playwright.config.ts:290`. Redirect the server's stderr by appending `2>> ${TEST_DIR}/server-stderr.log` to the final `BINARY …` command, and export `serverStderrLog = path.join(TEST_DIR, 'server-stderr.log')`. Comment it: the server's stderr now goes to that file, not the console.
- Modify: `e2e/specs/assets.spec.ts`. Delete the first test (`no page references an unresolved asset`).
- Create: `e2e/specs/no-needs-input.spec.ts`
- Create: `e2e/serial-after-all/unresolved-assets.spec.ts`

**Interfaces:**
- Consumes: the stderr prefix `media: unresolved asset key` from Task 3, and the startup line `media: unresolved asset key referenced by content: <key>` (`src/main.cpp:424`).

- [ ] **Step 1: Write `no-needs-input.spec.ts`.** For every route in `publishedRoutes` (`e2e/routes.ts`), `page.goto`, then collect any route whose `main` `innerText` contains `NEEDS-INPUT`. Finish with `expect(offenders, …).toEqual([])`.
- [ ] **Step 2: Write `unresolved-assets.spec.ts`.**
  - First visit every route in `publishedRoutes`.
  - Then read `serverStderrLog`, take every line containing `media: unresolved asset key`, and extract each key (the text between quotes, or after `content: `).
  - Drop keys starting with `e2e-`, which admin specs create deliberately (Review Focus 5). Say so in a comment.
  - `expect(keys).toEqual([])`, with a message naming the keys.
- [ ] **Step 3: Prove both gates fail.**
  - Temporarily change `e2e/global-setup.ts` so the fixture media omits one seeded key, for example a robot hero. Run `cd e2e && npx playwright test serial-after-all/unresolved-assets.spec.ts --project serial-after-all --no-deps` and expect FAIL naming that key.
  - Temporarily make `robot_page.cpp`'s `add_prose` draw a marker body, rebuild, and run `npx playwright test specs/no-needs-input.spec.ts`. Expect FAIL.
  - Restore both, `touch` `robot_page.cpp`, and rebuild.
- [ ] **Step 4: Run the full e2e suite (`cd e2e && npm test`) and expect PASS,** both projects included.
- [ ] **Step 5: Update the docs:**
  - Remove the first bullet of `docs/future-work.md`'s "Layout findings" list.
  - In CLAUDE.md's `media/` hazard paragraph, add one sentence: a key that resolves to nothing renders nothing on a public page and is logged to stderr, the e2e suite fails on such a log line, and the admin "Missing" worklist is where a gap shows.
  - In CLAUDE.md, add `src/content/needs_input.hpp` and `src/widgets/section_heading.hpp` to the shared-utilities list, one short paragraph each, updating the header count.
- [ ] **Step 6: Commit** with the message `test(e2e): no marker on a public page, and no unresolved key in the server log`.
