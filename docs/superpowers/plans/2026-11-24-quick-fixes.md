# Quick Fixes Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ship project A's five fixes: JS-aware media upload screen, its label spacing, external links that open in a new tab and say so, the inline "Published" checkbox, and no sideways scroll on signed-in /members at 320px.

**Architecture:** One pure predicate decides "external"; one widget-layer helper renders Markdown with external links marked, and one marks a `WAnchor`; every caller goes through them. The media screen's upload form moves behind the same `enableAjax()` swap the password toggle uses.

**Tech Stack:** C++23, Wt 4.15, cmark, Catch2 + `Wt::Test::WTestEnvironment`, Dart Sass, Playwright + axe-core.

**Spec:** `docs/superpowers/specs/2026-11-24-quick-fixes-design.md`

## Global Constraints

- External = scheme `http`/`https` (case-insensitive) or protocol-relative `//host`, AND host ≠ the host of `NORTHTOWN_SITE_URL`. Not external: `mailto:`, `tel:`, `#fragment`, relative paths, the site's own host, and anything malformed.
- External links carry `target="_blank"` and `rel="noopener noreferrer"`, and contain the Lucide `external-link` icon (`lucide-static@0.460.0`, added to `src/widgets/icons.hpp` as `ui::icon::external_link`), a visually-hidden " (opens in a new tab)", and the CSS tooltip text "Opens in a new tab".
- Markup goes through `TextFormat::XHTML` (filtered), never `UnsafeXHTML`; Wt's filter keeps `target` and `rel`.
- Icons only through the icon helpers (CLAUDE.md "Shared utilities"); no `title` attributes.
- Every interaction-only state gets an `e2e/specs/a11y-states.spec.ts` entry; tooltips stay inside a 320px viewport.
- CLAUDE.md testing rule: see each new test fail against the unfixed code; `touch` restored files before rebuilding.
- e2e: wait for an action's own on-screen result before any navigation (docs/known-issues.md "Testing traps").

## Review Focus

1. **A link to the site's own host written as an absolute URL** (`https://northtownrobotics.com/frc`, or the test server's own origin) — opens in the same tab, no icon. Test in Task 1.
2. **Markdown link text that already contains markup** (`[**bold**](https://x.org)`) and links with a `title` — the icon lands inside the anchor, the anchor still has one accessible name, nothing is double-escaped. Test in Task 1.
3. **A session that starts in Ajax mode** (normal scripted visit) never flashes the no-JS instructions, and **a scripting-off visit** never shows an upload control that cannot work. Test in Task 3.
4. **An image link** (`[![alt](img)](https://x.org)`) — the icon and hidden text are added once, and the link's name still includes the image's alt. Test in Task 1.
5. **A checkbox whose label wraps** at 320px — still aligned with the first line of its label, not centred under it. Test in Task 4.

---

### Task 1: The external-link predicate and render helpers

**Files:**
- Create: `src/links.hpp` (pure, no Wt), `src/widgets/external_links.hpp/.cpp`, `tests/test_links.cpp`, `tests/test_external_links.cpp`
- Modify: `src/widgets/icons.hpp` (add `external_link`), `resources/scss/_icons.scss` (inline icon size inside text links), `tests/CMakeLists.txt`, `CLAUDE.md` ("Shared utilities": a short `external_links.hpp` / `links.hpp` paragraph)

**Interfaces:**
- Produces:
  - `bool links::is_external(std::string_view url, std::string_view site_url)` in `src/links.hpp`.
  - `std::string ui::render_markdown(std::string_view markdown, std::string_view site_url)` — `content::markdown_to_html`, then every `<a href>` that `is_external` gets `target`/`rel`, and the icon + hidden text + tooltip appended inside the anchor (before `</a>`).
  - `void ui::mark_external(Wt::WAnchor* anchor, const std::string& text, std::string_view site_url)` — sets the anchor's text (escaped) and, when its link is external, `target`/`rel` and the icon markup; plain text otherwise.

- [ ] **Step 1: Failing tests.** `test_links` ("[links]"): external for `https://www.firstinspires.org/`, `HTTP://X.ORG`, `//cdn.x.org/a`; not external for the site's own `https://northtownrobotics.com/frc` (site_url `https://northtownrobotics.com`), `/frc`, `#top`, `mailto:a@b.org`, `tel:+1`, `https://`, `not a url`. `test_external_links` ("[external]"): `render_markdown("[FIRST](https://www.firstinspires.org/)", site)` contains `target="_blank"`, `rel="noopener noreferrer"`, the icon's `d` values, `class="visually-hidden"> (opens in a new tab)<` and `aria-hidden="true">Opens in a new tab<`; an own-host link and `[x](/frc)` contain none of these; Review Focus 1, 2 and 4 cases; the output survives a `WText` set to `XHTML` with `target` and `rel` intact (render and assert). `mark_external` on a `WAnchor` to an external URL renders the same attributes; to `/sponsors` renders plain text.
- [ ] **Step 2:** build → FAIL (missing headers).
- [ ] **Step 3: Implement.** `is_external` uses `text::istarts_with` and extracts the host up to `/`, `?`, `#` or `:`; compare case-insensitively against `site_url`'s host. `render_markdown` rewrites cmark's output (its `<a href="…"` form is fixed: `href` first, optional `title`); never touch `href` values. Icon markup comes from the icon helpers, not hand-written.
- [ ] **Step 4:** run both → PASS; `ctest --test-dir build` → PASS. Mutation-check: make `is_external` return true for the own host → Review-Focus-1 test fails.
- [ ] **Step 5: Commit** — `feat(links): one rule for external links, and helpers that mark them`.

### Task 2: Every Markdown and sponsor link goes through the helpers

**Files:** Modify `src/widgets/section_renderers.cpp:39,87`, `src/pages/robot_page.cpp:23`, `src/tasks/task_editor.cpp:1188`, `src/tasks/comment_thread.cpp:256`, `src/widgets/sponsors_section.cpp:65`; Test `e2e/specs/routes.spec.ts` (or a new `e2e/specs/links.spec.ts`), `e2e/specs/a11y-states.spec.ts`
**Interfaces:** Consumes `ui::render_markdown`, `ui::mark_external`. Each caller obtains `site_url` from what it already holds (`render_context::site_url` where present); where a caller has no access, thread it through the narrowest constructor parameter and say so in the report.

- [ ] **Step 1: Failing e2e tests:** on `/resources`, the FIRST Robotics link has `target="_blank"`, `rel="noopener noreferrer"`, accessible name matching `/opens in a new tab/`; on `/sponsors`, every sponsor link with an external URL does too; the seeded robot page's Wikipedia link does too; `/` "Join the Team" (`/frc`) does not. At 320×640 a focused external link's tooltip is visible and inside `0..320`.
- [ ] **Step 2:** run → FAIL.
- [ ] **Step 3:** replace each `content::markdown_to_html(…)` call above with `ui::render_markdown(…, site_url)`; sponsors use `ui::mark_external`. `grep -rn markdown_to_html src` afterwards shows only `content/markdown.cpp` and `ui::render_markdown`.
- [ ] **Step 4:** run → PASS; full e2e → green. a11y-states entry: "/resources with an external link's tooltip showing".
- [ ] **Step 5: Commit** — `fix(links): links that leave the site open in a new tab, and say so`.

### Task 3: The media screen's upload form appears only with JavaScript; label spacing

**Files:** Modify `src/admin/media_editor.cpp:~205-330` (the `#upload-nojs` paragraph and the upload form), `resources/scss/_admin.scss` or `_forms.scss` (the "Image file" label gap); Test `tests/test_media_editor.cpp`, `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`
**Interfaces:** Consumes the pattern of `password_toggle_slot` in `src/widgets/form_field.cpp` (build immediately when `environment().ajax()`, else build on `enableAjax()`).

- [ ] **Step 1: Failing tests:** unit — with `WTestEnvironment` Ajax on, the screen has the upload form (`#upload-key`, `#upload-file`) and no `#upload-nojs`; with `env.setAjax(false)`, it has `#upload-nojs` and no upload form. e2e — scripting off (`markUnscripted`, as `members.spec.ts` does), `/admin/media` shows `#upload-nojs` and no `#upload-file`; scripting on, the reverse (Review Focus 3); the "Image file" label's bottom edge is ≥ 4px above the file box's top edge.
- [ ] **Step 2:** run → FAIL.
- [ ] **Step 3:** wrap the instructions and the form in one slot widget: no Ajax → instructions; Ajax (now or on upgrade) → clear and build the form. Reword the instructions' first sentence to suit being shown only without JavaScript ("Adding an image needs JavaScript, which is off in this browser. …"). Existing upload e2e tests keep passing (they run scripted).
- [ ] **Step 4:** run → PASS; full e2e green; a11y-states entry for the scripted media screen with the upload form (`present: ['#upload-file']`) if the route sweep does not already render it in Ajax mode — check and say which.
- [ ] **Step 5: Commit** — `fix(admin): the media screen shows upload controls with JavaScript and instructions without`.

### Task 4: Inline checkboxes and the 320px digest select

**Files:** Modify `resources/scss/_forms.scss` (`.field` with a checkbox), `src/widgets/form_field.cpp` only if a class hook is needed, `resources/scss/_members.scss` (digest select), `docs/known-issues.md` (the 320px entry → FIXED); Test `tests/test_form_field.cpp` (if a class hook is added), `e2e/specs/admin.spec.ts`, `e2e/specs/members.spec.ts`

- [ ] **Step 1: Failing e2e tests:** on the page editor, `#page-published`'s vertical centre lies within its label's first line box and its left edge is beside (not below) the label; same at 320px with a wrapping label (Review Focus 5); every other `add_form_field` checkbox found by `grep -rn "WCheckBox>()" src` is checked the same way. Signed-in `/members` at 320px: `document.documentElement.scrollWidth <= 320` and `#task-pref-digest-at`'s box within `0..320`.
- [ ] **Step 2:** run → FAIL.
- [ ] **Step 3:** CSS: a `.field` whose control is a checkbox lays out label and control on one row (checkbox first or after, matching the site's other inline checkboxes — check `_members.scss`/`_tasks.scss` for an existing pattern and reuse it); `#task-pref-digest-at` gets `max-width: 100%`. Update the known-issues entry to FIXED with one line on what fixed it.
- [ ] **Step 4:** run → PASS; `ctest` (contrast gate) → PASS; full e2e → green.
- [ ] **Step 5: Commit** — `fix(forms): checkboxes sit beside their labels; the digest select fits a phone`.

### Task 5: Full gates

- [ ] **Step 1:** `ctest --test-dir build` → all pass; `cd e2e && npm test` → all pass, twice.
- [ ] **Step 2:** commit any test-only fallout with its own message; nothing else changes here.
