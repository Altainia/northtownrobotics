# Retire the old class names beside the button families

**From:** `docs/future-work.md`, "Retire the old control class names kept as hooks". A small change:
nothing renders differently.

## Why

The button system (`2026-11-29-button-system-design.md`) gave every family control a family class
(`filter-chip`, `menu-item`, `tab-button`, `icon-button`, …) but left each screen's older class on
the same element, so the e2e suite and the layout rules that selected by it kept working. Each of
those elements now carries two names for one thing, and a reader cannot tell which one paints it.

## Scope

The seventeen old names that sit beside a family class (icon buttons count as a family):

| Family | Old names |
|---|---|
| filter chip | `accounts-chip`, `board-filter-chip`, `timeline-chip` |
| menu item | `card-move-choice`, `task-more-choice` |
| tab | `picker-tab`, `task-description-tab` |
| tile | `picker-tile` |
| text button | `tasks-settings-delete` |
| option | `assignee-match` |
| add link | `board-add` |
| toggle | `task-details-toggle`, `nav-toggle` |
| icon button | `card-move`, `assignee-chip-remove`, `password-toggle`, `notification-toggle` |

**Non-goals.** The roughly 26 other hook classes on buttons of a plain kind (`claim-submit`,
`apply-role`, `task-editor-blocker-remove`, …) stay: each is that button's only name beyond its
kind, so it is not a duplicate. `task-editor-blocker-remove` is listed in the future-work entry,
but it is one of these, so it stays. Ids are not touched: an element whose id
matches an old class name (`notification-toggle`, `task-details-toggle`) keeps the id.

**Anti-goals.** A visible change of any kind; a new third naming scheme (`data-test`, `data-hook`);
renaming an old class to another class on the same element, which keeps two names.

## Approaches

1. **Name each control for what it is (chosen).** E2e selects by id where the control has one, by
   role and accessible name where it is one of a labelled set, and by the family class scoped to
   its container where it is one of a list. Layout rules move to the control's id or to the
   container's class with a structural selector.
   The button gate is extended so the duplicates cannot come back.
2. **Rename each old class after its layout job** (`accounts-chip` → `role-filter-item`).
   Mechanical, but every element keeps two names; rejected.
3. **A test-only attribute** (`data-test="card-move"`). Stable, but a third naming scheme the
   project does not use; rejected.

## Design

- **C++.** Delete each `addStyleClass` / `setStyleClass` of an old name in `src/`. Where the
  removed `setStyleClass` was the only thing setting a class on a no-JavaScript variant
  (`board-add`'s link, `tasks-settings-delete`'s form button), the family helper call beside it
  already sets the family class; check it still does once the line is gone.
- **E2e.** Each class selector naming an old name (about 47: `picker-tile` 16, `card-move` 14,
  `board-filter-chip` 7, `card-move-choice` 4, `board-add` 3, `nav-toggle` 2, `assignee-match` 1;
  the other names appear in e2e only as ids, which stay) becomes, in this order of preference: the element's id or a prefix of its
  per-row id (`[id^="…"]`); `getByRole(…, { name })` for a member of a labelled set (the "Mine"
  chip, "Move <title>"); the family class inside its container (`#board-filters .filter-chip`).
  A selector must still pick out exactly what it picked before. Where an assertion checked the old
  class itself (for example that a chip carries its hook), it checks the family class instead.
- **SCSS.** Each rule selecting an old name (`_admin.scss`'s `.accounts-chip`, `_tasks.scss`'s
  `.board-add`, `.card-move`, `.assignee-match`, `.task-details-toggle` and its `::after`,
  `.notification-badge .notification-toggle`, `.assignee-chip:not(:has(.assignee-chip-remove))`,
  `_picker.scss`'s `.picker-tile`, `_forms.scss`'s `.password-toggle .icon-tooltip`,
  `_layout.scss`'s `.nav-toggle`) is rewritten against the control's id where it has a unique one
  (`#task-details-toggle`, `#notification-toggle`, `#nav-toggle`; `_members.scss` already selects
  `#task-pref-digest-at`), or else the container's class with a child combinator and an element
  (`.picker-grid > li > button`, `.accounts-chips a`). **A family class may not appear in these
  selectors**: the button gate's part 3 already fails any stylesheet but `_buttons.scss` that names
  one. No new class is added to a family element. Comments naming an old class are updated. Every
  affected element's computed style must be the same before and after; the contrast gate and the
  button gate stay green.
- **JS.** `resources/js/nav.js` finds the menu button by an id given in `site_shell.cpp`
  (`nav-toggle`), not by class.
- **The gate.** `tests/js/test_button_system.mjs` gains a rule: an element built by a family
  helper (`add_family_button`, `style_as_family`, `style_as_filter_chip`, `add_menu_item`,
  `add_container_button`, `add_icon_button`, `mute_icon_button`) receives no further
  `addStyleClass` / `setStyleClass`. It fails on each old name today, which is how the change is
  shown to be complete. The gate's `hooks.size >= 20` floor stays: about 26 hooks remain.
- **Docs.** Remove the entry from `docs/future-work.md`; update CLAUDE.md's button paragraph,
  which says "A caller's own class (`accounts-chip`, an e2e hook) survives", to say a family
  control carries no class of its own and is found by id, role or container.

## Verification

`ctest --test-dir build` (button gate, contrast gate) and the full `cd e2e && npm test`, both
palettes. A computed-style snapshot of every element that carried an old name, on the affected
screens (accounts, board, timeline, task page, picker, settings, a password field, the bell, the
phone menu) at 390 and 1280, taken before and after, shows no difference.

## Left to the builder

Which of the three e2e selector forms each reference uses, within the order above; the exact
id or structural selectors in SCSS; whether a family helper call needs an id it lacks today to make a
selector possible (adding an id is allowed).
