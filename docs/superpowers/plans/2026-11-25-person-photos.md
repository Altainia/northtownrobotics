# Person photos Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Coaches get photos in the staff section. Removing or re-photographing a coach or alumnus
can delete their photo in the same save.

**Architecture:** Staff gain an `asset_key` like alumni, with the media domain's v2 migration. One
helper decides "used by nothing else". Removal and change remove the person's photo entry in the
same manifest save as the person edit, then delete the file through the existing
delete-after-save code, then purge the backups (removal only).

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2 + `Wt::Test`, Playwright + axe.

**Spec:** `docs/superpowers/specs/2026-11-25-person-photos-design.md`. Read it before each task;
it is the authority.

## Global Constraints

- **Branch.** Work on `feat/person-photos`, made from `main` after this plan is committed. Build
  with `cmake --build build -j8`, never a bare `-j`. Never rebuild while an e2e server runs.
- **Never** use `pkill -f` / `pgrep -f` with a pattern that is in your own command line. Never
  touch `media/`, `northtown.db` or any Docker container. Never delete `northtown.db`.
- **Exact copy:**
  - "Photo" (the staff field label)
  - "Also delete their photo"
  - "Their photo is also used elsewhere, so it will be kept."
  - "Removed <name> and their photo."
  - "Removed <name>, but their photo's file could not be deleted. It is listed on the dashboard
    under image files not in the image list; delete it there to finish the takedown."
  - "Also delete their previous photo if you change it"
  - "The previous photo stays in the image list's backups until a takedown purges them."
  - "Saved. Their previous photo was deleted."
  - "Staff photo" (the worklist label)
- **Defaults.** Both checkboxes are ticked by default, rendered server-side, and work with
  JavaScript off.
- **Order** for a removal with its photo: one manifest save (person + asset entry), then the file
  deleted, then `purge_backups()`. A photo change does no purge.
- **Migration.** Media domain v2 adds `staff.asset_key` with a `pragma_table_info` guard, through
  `db::open_domain`.
- **Text and status.** All text goes through the `ui::` helpers; status goes through
  `status_region`. Every new state gets an `a11y-states` entry, scanned in both palettes.
- **Hygiene.** Every image an e2e test lists, and every person it creates, is removed in a
  `finally`.
- **Mutation-check every new test.** `touch` a file after restoring it.

## Review Focus

1. **Two person rows naming the same photo.** Removing one keeps the photo, and its row shows the
   "used elsewhere" sentence, not a checkbox. Task 2.
2. **A photo that becomes used elsewhere between building the screen and pressing Delete**, e.g. a
   robot set to it in another tab. It is kept, and the report says so. Task 2.
3. **Save on a row that changes the name only.** The photo stays, ticked box or not. Task 3.
4. **Clearing a person's photo field (the new key is empty) with the box ticked.** The old photo is
   deleted, and the person has no photo. Task 3.
5. **An existing media database with staff rows.** After the upgrade, staff keep their rows, and a
   second run does nothing. Task 1.

---

### Task 1: Coaches have photos

**Files:**
- Modify: `src/media/asset.hpp` (`staff_entry`, `staff_record`), `src/media/manifest_document.cpp`
  (parse and write staff `asset_key`), `src/media/media_db.{hpp,cpp}` (mapping, migration v2,
  scan upsert)
- Modify: `src/widgets/staff_section.cpp`, `src/admin/people_editor.cpp` (the staff row's Photo
  field and picker), `src/admin/media_worklist.cpp` (`collect_image_references`, "Staff photo"),
  `src/admin/media_repoint.cpp`
- Modify: CLAUDE.md (the migrations paragraph: four domains, media v2)
- Test: `tests/test_manifest_document.cpp`, `tests/test_media_db.cpp` (create it if absent and
  register it), `tests/test_staff_section.cpp`, `tests/test_media_worklist.cpp`,
  `tests/test_image_picker.cpp` (the people-screen staff row), `e2e/specs/admin.spec.ts`,
  `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Produces: `staff_entry::asset_key` and `staff_record::asset_key` (`std::string`, empty means no
  photo), and the reference kind for staff photos in `media_worklist.hpp`, named like the alumni
  one (`reference_kind::staff_photo`).

- [ ] **Step 1: Write the failing tests.**
  - "a staff asset_key round-trips through parse and write"; and an entry without the key parses
    as empty.
  - "the media domain migrates 1 → 2 in place".
    - Build a real version-1 media database holding two staff rows, with the schema as committed
      on `main`.
    - Open it with the new code. The version is 2, both rows survive, and `asset_key` is empty.
    - Reopening does nothing.
  - "a staff card shows the coach's photo before the name"; and "without a key, the card is
    unchanged". Model these on `test_staff_section.cpp`.
  - "a staff photo counts as a use labelled Staff photo, published or not".
  - "re-pointing a missing key re-points a staff photo".
  - "a staff row on /admin/media/people has a Photo field with Choose image… and a preview".
  - **E2e:** set a coach's photo through the picker and save. The staff section shows the image
    with its alt text. Clean up in `finally`.
  - **A11y state:** "staff section with a photo".
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement**, following each alumni counterpart line for line.
- [ ] **Step 4: Run all of `ctest`, then all of `cd e2e && npm test`.** Everything passes.
- [ ] **Step 5: Commit.** `feat(media): coaches have photos in the staff section`

### Task 2: Removing a person can remove their photo

**Files:**
- Modify: `src/admin/media_worklist.{hpp,cpp}` (the helper), `src/admin/media_editor.{hpp,cpp}`
  (split the delete), `src/admin/people_editor.cpp` (the row control and both delete handlers)
- Test: `tests/test_media_editor.cpp`, `tests/test_image_picker.cpp` or the people-editor test
  site, `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 1's staff `asset_key`.
- Produces:
  - `bool admin::photo_used_only_by_its_person(const std::vector<image_reference>& refs, const
    std::string& key);`: true when exactly one reference names `key`.
  - `std::optional<std::string> admin::detach_asset(media::manifest_document& doc, const
    std::string& key);`: removes the asset entry, and any gallery entries naming it, from `doc`.
    It returns the removed entry's relative path, or nullopt if absent.
  - The existing `remove_unnamed_file(ctx, doc, relative_path, key)` stays the one file-delete
    step. Make it callable here: move it out of the anonymous namespace into `media_editor.hpp`
    if needed, unchanged.
  - Refactor `delete_asset_entry` onto `detach_asset` so the code isn't duplicated.

- [ ] **Step 1: Write the failing tests.**
  - The helper: one reference → true; two (two person rows) → false; a person plus a robot →
    false; zero → false.
  - For both a staff and an alumni row:
    - "a row whose photo nothing else uses shows Also delete their photo, ticked";
    - "a shared photo shows Their photo is also used elsewhere, so it will be kept. and no
      checkbox";
    - "no photo, nothing extra".
  - "Delete with the box ticked removes the person and the asset entry in one save, deletes the
    file, and purges the backups". Check:
    - the manifest has neither;
    - the file is gone;
    - `media/backups/` holds no file containing the person's name or the photo key.

    Report "Removed <name> and their photo."
  - "Delete with it unticked keeps the photo (now unused)".
  - "a use that appears after the screen was built keeps the photo" (Review Focus 2). Set a robot's
    hero to the key between build and click. The person goes, the photo stays, and the report says
    the photo was kept.
  - "a failed file delete reports the exact incomplete-takedown sentence". Make the file
    undeletable, e.g. `chmod` its directory, restoring it in teardown.
  - **E2e:** remove a coach with the box ticked. The photo's `/asset/img/…` URL returns 404.
  - **A11y states:** "person row with Also delete their photo" and "person row with the used
    elsewhere sentence".
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement.** The fresh re-check runs inside the delete handler's mutation, on a
  fresh manifest load plus `collect_image_references`.
- [ ] **Step 4: Run all of `ctest`, then all of `cd e2e && npm test`.** Everything passes.
- [ ] **Step 5: Commit.** `feat(admin): removing a person can remove their photo`

### Task 3: Changing a person's photo can remove the previous one

**Files:**
- Modify: `src/admin/people_editor.cpp` (both row saves)
- Test: the same people-editor test site, `e2e/specs/admin.spec.ts`,
  `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 2's `photo_used_only_by_its_person`, `detach_asset` and `remove_unnamed_file`.

- [ ] **Step 1: Write the failing tests**, for both a staff and an alumni row.
  - "a row whose saved photo nothing else uses shows Also delete their previous photo if you
    change it, ticked, with the backups help sentence".
  - "Save that changes the key, with the box ticked, saves the new key and removes the old entry
    in one save, then deletes the old file. Report: Saved. Their previous photo was deleted. No
    backup purge."
  - "Save that clears the key, with the box ticked, deletes the old photo" (Review Focus 4).
  - "Save that changes only the name leaves the photo, box or not" (Review Focus 3).
  - "unticked keeps the old photo".
  - "a shared saved photo: no checkbox, and a change keeps the old photo".
  - **E2e:** change an alumnus's photo with the box ticked. The old URL returns 404.
  - **A11y state:** "person row with both photo checkboxes".
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement** it on the existing row save mutation, with the same fresh re-check as
  Task 2.
- [ ] **Step 4: Run all of `ctest`, then all of `cd e2e && npm test`.** Everything passes.
- [ ] **Step 5: Docs.**
  - CLAUDE.md gains a sub-project 12 status sentence, and its spec in "Read before changing
    anything".
  - `docs/known-issues.md`:
    - a takedown now takes the photo by default;
    - a photo change keeps backups until the next takedown purge.

  Keep lines at 100 columns or less.
- [ ] **Step 6: Commit.** `feat(admin): changing a person's photo can remove the previous one`
