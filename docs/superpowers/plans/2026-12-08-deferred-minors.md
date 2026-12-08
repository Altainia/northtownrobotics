# Deferred minors Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Pay the "Deferred technical debt" entries in `docs/known-issues.md` (round 3, team documents, alt
text per use), removing each entry as it is paid.

**Architecture:** Four independent tasks, one per area, each its own commit(s). No new features: every
change is a fix, a test, a comment or a docs correction for an entry already listed.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2/ctest, Playwright.

**Spec:** `docs/known-issues.md`, section "Deferred technical debt" — each entry states the defect and,
mostly, the fix. Where an entry's fix and the spec of its feature disagree, the feature's spec under
`docs/superpowers/specs/` wins (alt text: `2026-12-07-alt-text-per-use-design.md`; team documents:
`2026-12-07-team-documents-design.md`).

## Global Constraints

- Build `cmake --build build -j8` (never bare `-j`; JS/SCSS also `--target copy_resources`); one build at a
  time; full `ctest --test-dir build -j8` before committing. e2e one spec at a time on port 9120 in the
  background (check `ss -ltnp` first); never `pkill -f` / `pgrep -f`. The server allows 10 sign-ins per
  username an hour: a new test in a busy spec gets its own account.
- TDD for every behavior change: the test fails first. `touch` a restored source before rebuilding.
- CLAUDE.md's shared utilities and hazards bind every change (form_checkbox, dirty_form, confirm_popup,
  status_region, manifest_writer's save, image_source, `<details>`/`<dialog>` in Ajax, no JSlot).
- Each paid entry is removed from `docs/known-issues.md` in the same commit; an entry deliberately not
  paid stays, with a sentence saying why.
- American spelling in UI copy. Commit messages end with the Co-Authored-By line.

## Review Focus

- A People photo change: the new photo is never drawn with the old photo's words, and a Decorative coach
  can change photos and stay Decorative.
- No sentence changed here claims something untrue in another state (no image places, no draft, no JS).

---

### Task 1: Alt text — behavior

Entries in "Left after alt text per use": People photo change (blank the row's place fields on the
photo key's `changed()`, as `placed_image_field::key_changed` does, server-side too for no-JS: a changed
key with words equal to those drawn counts as blank; drop the "equal words refused forever" effect so
typing the same words again or ticking Decorative is accepted); People no-photo row (hide or disable the
fields while the key is empty, or say the words were not kept); tray preview Decorative; Publish messages
(`places_failed` names only places whose words changed; a `places_refusal` from Publish names the
section or image; `was_missing` built from `shown_now`); text-only page/robot delete false failure
(collect only image sections / keys); tray keys named only by live content (add every key live content
names to `tray_taken_keys`); album undo-removal (no words asked; no stray placement); an untouched old
draft looks unsaved (seed placements so an untouched form equals what is stored). Remove the "Leftover
places" sentence about deletes before this change (the feature was never released, so no such places
exist outside development).

- [ ] Failing tests per entry (unit; e2e only where the entry is browser behavior), then fix, then ctest,
  and the e2e specs touched (`admin.spec.ts`, `page-drafts.spec.ts`, `photo-tray.spec.ts` as relevant).

### Task 2: Alt text — guards, tests, hygiene

Entries: `manifest_writer::save` refuses an unmigrated candidate over a migrated file (+ the
`errors_not_in` comment); the "Tests" bullet (each named missing test written; `before_places` moved after
`ops.places()` with a new-section case; `chooseInPicker` no longer fills alt text, and one e2e assertion
pins that a fresh place's Alt text is empty when another place describes the image); the "Small hygiene"
bullet (each item).

- [ ] Each guard test fails first; the added tests must be shown to fail by a mutation of the code they
  cover. Then ctest and the specs touched.

### Task 3: Team documents

Entries in "Left after team documents": stale Heading select; accepted-types sentences and
`named_as_image` built from `media::file_kinds` / `image_file_kinds` / `type_label`;
`scripts/verify-deployment.sh` checks `/document/*` like `/attachment/*`; the two comments; the upload
preview after a scripts upgrade on `/admin/documents/new` (`ui::scripted_slot`); the e2e honesty bullet.
The orphan-file and lock-message entries stay (a Site admin listing is new UI; Wt gives no SQLite code):
move them to "By design" with their reason.

- [ ] Failing tests first, then fix; ctest, `documents.spec.ts`, `documents-admin.spec.ts`.

### Task 4: Round 3

Entries in "Left after the editors leftovers, round 3": a11y tray cleanup (track until each row is gone,
check `trayPhotosOf`); `storedUsesOfKey` exact match; `bellCount` reads the accessible name; the Photos
tab's "used by a draft" check moved inside the delete's write lock if the two domains share a
connection, else stays with a sentence saying why under "By design"; `delete_tray_photo`'s catch
distinguishes busy from other failures and its "nothing was removed" is true; `held_write.hpp`'s line.

- [ ] Failing tests first where behavior changes; ctest; `photo-tray.spec.ts`, `a11y-states.spec.ts`
  (tray states), `tasks.spec.ts` (the bell test).
