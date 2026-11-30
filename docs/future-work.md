# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

## Layout findings not in the approved mockups

**From:** the page-by-page review of 2026-11-26 (the "Site layout mockups" canvas covers the rest).

- One site-wide button system (primary, secondary, destructive) beyond the screens the overhaul
  touches.

## Retire the old control class names kept as hooks

**From:** the button system (`docs/superpowers/specs/2026-11-29-button-system-design.md`), whose
families (`filter-chip`, `menu-item`, `tab-button` and the rest) took over the look of older
per-screen classes while those classes stayed on their elements, so the e2e suite and component
layout rules that select by them kept working (`accounts-chip` alone has 36 e2e references;
`board-filter-chip`, `timeline-chip`, `card-move-choice`, `task-more-choice`, `picker-tab`,
`task-description-tab`, `tasks-settings-delete`, `task-editor-blocker-remove` and others likewise).
Each element now carries two names for one thing. The cleanup: move each e2e selector to an id, a
role or the family class, move each remaining layout rule to a class named for its layout job, and
delete the old name. Nothing renders differently.
