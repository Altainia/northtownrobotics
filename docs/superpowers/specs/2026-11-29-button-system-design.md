# One button system — design

**Date:** 2026-11-29
**From:** `docs/future-work.md`, "Layout findings not in the approved mockups", second bullet.

## Intent

CSS cleanliness. **A deliberate change to a button class must reach every button of that kind**,
and nothing else. Today it would not:

- Plain `.button` and `.button-secondary` are two quiet looks for the same job (Cancel, Edit,
  Revert…). `.button` lives in `_forms.scss`, `.button-secondary` oddly in `_members.scss`.
- ~110 `WPushButton`s are constructed by hand across `src/`, each setting its class string by hand
  (`"button button-primary"` 29 times, `"button button-secondary"` 17, `"button"` 12, plus a stray
  `"button "`). Some set no button class at all.
- Component classes restyle buttons locally: `.activity-action` and `.tasks-settings-edit` each
  hand-roll the same "small button" (2px padding, 0.875rem); `terminal-revoke` revokes but is
  `button-secondary`, against the project rule that every destructive action is
  `.button-destructive`.
- About fifteen one-off control classes (chips, "⋯" menu items, tabs, toggles, icon buttons, text
  buttons) each define their own font, padding, radius, border and focus treatment.

## Goals

- Three button kinds: **primary**, **secondary**, **destructive**, and one size modifier,
  **small**. Each defined once, in one stylesheet.
- Every button and every link drawn as a button gets its kind through one C++ helper.
- The one-off controls are named families, each defined once; two classes that draw the same look
  become one.
- Properties shared by every button-like control (font, cursor, border width, radius, hit target,
  focus ring, disabled state) come from one place.
- Build gates make the system hold: the next button cannot skip it without failing `ctest`.

## Non-goals

- Re-deciding which action on each screen is the main one beyond correcting misclassifications
  (below). The layout overhaul's screens were approved as mockups; their primaries stay.
- Changing any button's label, behavior, focus handling or id.
- A new palette. Colors stay roles; any new text-on-fill combination is a contrast pair (CLAUDE.md,
  `_variables.scss`).

## Anti-goals

- A bare `button { … }` element rule that every chip, toggle and icon button then has to undo —
  the cascade-fighting this work exists to remove.
- A component stylesheet changing a button's color, fill, border, padding or font. Layout
  (margin, alignment, `display`, grid placement) only.

## Approaches (decided in conversation)

- **A. Helper plus build gates — chosen.** One C++ function sets every button's classes; a
  `ctest` check fails the build when a button class is set any other way; all button CSS in one
  file. Holds the goal by construction, and is the project's established pattern
  (`scss_no_raw_colour`, the shared-utilities headers).
- B. Style the bare `button` element site-wide. Nothing to forget, but every other control has to
  undo it. Rejected for the anti-goal above.
- C. Sass mixins only, no C++ helper. Clean CSS, but nothing stops the next hand-written class
  string; that is how the current drift happened. Rejected.

**Plain `.button` merges into secondary** (agreed): Cancel, Revert, Edit and the rest take
today's `.button-secondary` look — raised fill, link-colored words, brand outline.

## Design

### The helper: `src/widgets/button.hpp`

```cpp
namespace ui {
  enum class button_kind { primary, secondary, destructive };
  enum class button_size { normal, small };

  Wt::WPushButton* add_button(Wt::WContainerWidget* parent, const std::string& label,
                              button_kind kind, button_size size = button_size::normal);
  std::unique_ptr<Wt::WPushButton> make_button(const std::string& label, button_kind kind,
                                               button_size size = button_size::normal);
  // A link drawn as a button (Site admin, a no-JavaScript "+ New task", a confirming page's Delete).
  void style_as_button(Wt::WAnchor* anchor, button_kind kind, button_size size = button_size::normal);
  // A button whose kind changes after it is built, if any caller needs it.
  void set_button_kind(Wt::WInteractWidget* widget, button_kind kind);
}
```

It emits `button button-<kind>` (+ `button-small`) with `addStyleClass`, so a caller's own layout
class is never dropped by order. A label is plain text (`WPushButton` HTML-encodes it; the helper
does not take XHTML). Exact signatures are the builder's call; the rule is that **these class names
are written in exactly one `.cpp`**.

Kinds, applied to every existing button:

- **primary** — the one main action of a form, popup or card. At most one per group.
- **destructive** — deletes, removes or revokes, and the button that opens its confirmation
  (`terminal-revoke` included).
- **secondary** — everything else.

*(Builder-check call:)* the migration keeps each button's current kind (plain → secondary) and
re-kinds only a button whose action plainly deletes, removes or revokes and is not yet destructive
(`terminal-revoke` is the one known). It is not an audit of which action is primary on each screen:
a primary that looks questionable (the inbox's "Mark as handled" beside Delete) is listed in the PR,
not changed. The screens that choose primary at runtime (`dashboard_view.cpp`, `media_review.cpp`,
`image_picker.cpp`: `primary ? … : "button"`) pass a `button_kind` instead, with the same choice.

### The families

The one-off controls are not button kinds — a chip is not a small secondary button. The builder
inventories them (starting from: `board-filter-chip`, `accounts-chip`, `timeline-chip`,
`settings-type-chip`, `assignee-chip`; `card-move-choice`, `task-more-choice`; `picker-tab`,
`task-description-tab`; `nav-toggle`, `task-details-toggle`, `tasks-settings-toggle`,
`notifications-toggle`, `inbox-view-toggle`, `password-toggle`; `icon-button`; text buttons such as
`tasks-settings-delete` and `task-editor-blocker-remove`) and:

- merges classes that draw the same look into one family class (the five chip classes are the
  likely first merge; a chip that differs only in layout keeps its layout class beside the family
  class);
- defines each family once, in the button stylesheet;
- constructs each family's controls through a helper alongside `add_button` (icon buttons already
  have `ui::add_icon_button` in `icons.hpp`, which stays the only way to build one).

Where a family genuinely needs one screen's variation, that is a modifier class in the button
stylesheet, not a component-file override.

### The stylesheet: `resources/scss/_buttons.scss`

All of `.button`, its kinds, `.button-small`, `a.button`, and every family. Moved out of
`_forms.scss`, `_members.scss`, `_tasks.scss`, `_picker.scss` and the rest. The shared base is one
Sass mixin (`button-base`) that `.button` and each family `@include`. It holds what every
button-like control truly shares today and must keep sharing: font, cursor, focus ring and offset,
disabled treatment, wrapping, and a 24px minimum hit target (WCAG 2.5.8) — set there and nowhere
else. *(Builder-check call:)* **shape is per family**: border width and color, radius and padding
differ today (a 2px/4px button, 1px pill chips, borderless tabs, menu items and text buttons, the
header's `nav-toggle` outline) and stay as they are, each set once in its family's rule in
`_buttons.scss`. Unifying shapes would be a redesign of every chip, tab and menu, which this work is
not. `.button` and its kinds share one shape, so changing `.button`'s border or radius changes every
button. `.button-small` keeps today's look (the `activity-action` / `tasks-settings-edit` sizing it
replaces) and meets the 24px minimum, not 44px.

The colors are the existing roles and pairs. The merged secondary already exists as a look; the
builder confirms its pair holds on every fill it now sits on (the dialog's raised fill included),
in both palettes, via the existing `contrast_css` gate.

### The gates (`ctest`)

1. **Classes in C++:** the strings `button`, `button-primary`, `button-secondary`,
   `button-destructive` and `button-small`, and each family class, appear as class names only in the
   helpers' `.cpp`. A hand-set one fails.
2. **Construction:** `WPushButton` is constructed only inside the helpers (`button.cpp`,
   `icons.hpp`/its `.cpp`, the family helpers). A bare `addNew<Wt::WPushButton>` elsewhere fails.
3. **Stylesheet:** a selector naming a button or family class appears only in `_buttons.scss`; any
   other partial that targets one fails.

Each is a script in the style of `scss_no_raw_colour`, with a short allow-list if one is truly
needed, each entry commented. Per CLAUDE.md, each gate is confirmed to fail on a planted violation
before it is trusted.

## Tests

- Unit: `add_button` / `style_as_button` emit the right classes per kind and size, and keep a
  caller's own class added before or after.
- The three gates above.
- `contrast_css` and both axe sweeps, both palettes, unchanged and green — they are what show the
  merged secondary and the moved families still meet contrast and focus rules.
- e2e selectors that key on `.button` or a removed class are updated; ids and roles are preferred
  where a test can switch.
- The `no-sideways-scroll` spec still passes (long labels wrap: `max-width: 100%; white-space:
  normal` stays in the base).

## Docs

CLAUDE.md: replace the `.button-destructive` shared-utilities entry with one for `button.hpp` and
`_buttons.scss` (the kinds, the families, the gates; "a new button goes through `ui::add_button`").
Remove the second bullet from `docs/future-work.md`. Update `docs/style-guide.md`'s Buttons
section if it names classes.

## Left to the builder

Exact helper signatures; the family inventory and which classes merge (by the rule "same look,
one class"); the gates' implementation; whether `set_button_kind` is needed at all; the order of
migration (by directory is fine). Visual changes beyond the plain→secondary merge are not
expected; any that turn up are listed in the PR.
