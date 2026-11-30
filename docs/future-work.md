# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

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

## Ask before removing a password or an email address

**From:** the button system's final review, which made both buttons destructive but left what they
do unchanged. My account's "Remove my address" (`email-remove`, `members_section.cpp`) removes the
address on the first press, with no confirmation and no undo; a member who had verified it has to
add it and confirm it by mail again. Deleting an account, a comment or a file each asks first. The
change: a confirmation (a popup with JavaScript, a page of its own without, like
`/account/password`) naming the address and saying that mail to it stops, with a destructive
"Remove address" and a secondary "Keep it". "Remove password" (`remove-credential`) needs the same
before it can ship, but today it never renders (`can_remove_credential` always says no, because a
password is the only way to sign in) and has no handler; build its confirmation with the second
sign-in method that would let it render. Each new state goes in `e2e/specs/a11y-states.spec.ts`.
