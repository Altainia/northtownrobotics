# Quick fixes (project A) — design (short)

The first of three projects from the partner's 2026-11-24 findings (A: these fixes; B: a dark
theme; C: media worklists and an asset picker). A small change set: no data, no migrations,
no new routes.

## The changes

1. **Admin media screen: no-JavaScript instructions only without JavaScript.**
   `src/admin/media_editor.cpp` always shows "Adding an image needs JavaScript…" today. It
   becomes the same pattern as the password toggle (`password_toggle_slot` in
   `src/widgets/form_field.cpp`): the instructions render on the first, script-free
   response, and Wt's `enableAjax()` upgrade replaces them with the upload controls. A
   visitor whose session starts in Ajax mode never sees the instructions. No hand-written
   script.

2. **Spacing after "Image file".** The upload control's label and its bordered box get the
   same gap the other `.field` labels have.

3. **External links open in a new tab, and say so.** One rule in one place: a link is
   external when it is `http://` or `https://` (or protocol-relative) and its host is not
   the site's own host (from `NORTHTOWN_SITE_URL`). External links get
   `target="_blank"`, `rel="noopener noreferrer"`, and the new **external-link icon**
   (Lucide `external-link`, added to the icon catalogue) inside the link, with a
   visually-hidden "(opens in a new tab)" and a CSS tooltip "Opens in a new tab" — so the
   accessible name is e.g. "FIRST Robotics (opens in a new tab)".
   - Applies to everything rendered by `content::markdown_to_html` (public pages, robot
     pages, task descriptions and comments) and to sponsor links
     (`src/widgets/sponsors_section.cpp`).
   - `mailto:`, `tel:`, fragment links and the site's own paths are unchanged.
   - Wt's XHTML filter keeps `target` and `rel` (checked in `XSSUtils.C`); the link must
     still go through the filtered format, never `UnsafeXHTML`.

4. **"Published" checkbox inline with its label** on the page editor
   (`page_editor.cpp:330`), and on any other checkbox built through `add_form_field` that
   shows the same stacked layout.

5. **Signed-in /members no longer scrolls sideways at 320px.** The task-digest time select
   (`#task-pref-digest-at`, ~367px) gets `max-width: 100%`; recorded in
   `docs/known-issues.md`, whose entry is updated to FIXED.

## Approaches considered (item 3's signal)

- **A. Visible icon + spoken text.** Chosen by the partner, with the icon's tooltip.
- B. Spoken text only — sighted users get no warning.
- C. No signal — a new tab surprises everyone; fails WCAG's advice (G201).

## Constraints and calls left to the builder

- How `markdown_to_html` learns the site's host (a parameter, or a small shared predicate
  `paths::is_external(url, site_url)` used by both callers) is the builder's call; the
  predicate itself is unit-tested on: other host, own host, `HTTPS://` case, protocol-
  relative, `mailto:`, relative path, fragment, and a malformed URL (treated as not
  external, so it does not gain a target it cannot use).
- New interaction-only states (the external-link tooltip shown; the media screen with and
  without JavaScript) get `e2e/specs/a11y-states.spec.ts` entries; the no-JS media screen is
  checked in a scripting-off e2e test.
- The icon's tooltip must stay inside a 320px viewport, as the other icons' do.

## Non-goals

Not the media worklists or asset picker (project C), not the dark theme (project B), and
not the desktop header wrap (a design question still open with the partner).
