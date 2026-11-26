# Person photos — coach photos, and photos that leave with their person

Sub-project 12. Each decision below is the partner's own unless it is marked "my call".

## Intent

The original site shows a photo with each coach in its staff section. This one cannot, because
a staff entry has no photo field. Alumni do have one.

Today a person's photo also outlives the person. Removing a coach or alumnus is the takedown, the
"remove me" request: it deletes the entry and purges the backups, but leaves the photo in the
image list, still reachable at its public address, until someone clears it from the dashboard's
Unused list. Changing someone's photo leaves the old one behind in the same way.

The photo of someone who asked to be removed should go when they go. Replacing someone's photo
shouldn't leave the old picture of them online by accident.

## Goals

1. **A coach can have a photo.** It is set on `/admin/media/people` with "Choose image…" and the
   key preview, exactly like an alumni photo. It shows on the coach's card in the staff section.
2. **Removing a person can remove their photo too.** It applies to both coaches and alumni, and
   is controlled by an **"Also delete their photo"** checkbox, ticked by default.
3. **Changing a person's photo can remove the previous one.** An **"Also delete their previous
   photo"** checkbox is ticked by default (my call), for both coaches and alumni.

## Non-goals

- Deleting replaced robot, sponsor or page images. Those still go to the Unused list, as today.
- Cropping, or any requirement on photo shape.
- Changing what "published" means. An unpublished person, and their photo, never appear on a
  public page.
  - Like every listed image, the photo file itself stays reachable at its `/asset/img/` address.
    This is unchanged and out of scope (*my call, from the builder check*).

## Anti-goals

- **A takedown that leaves a copy behind.** Once a takedown with its photo ticked has completed,
  no manifest entry, file in `img/`, or file in `media/backups/` still holds that person or their
  photo.
- **Deleting a photo someone else still uses.** If the fresh check made at the moment of the
  action finds that any other person row, page section, robot, sponsor or gallery entry names the
  image, it is not deleted, whatever the checkbox says, and the screen says so.
  - *My call, from the builder check:* this check is best-effort, the same way
    `remove_unused_image`'s is. Page sections, robots and sponsors live in `content_db`, so the
    check can't be made atomic with the manifest save. That would need new locking across two
    stores.
- **A half-done removal that looks done.** If the photo's file can't be deleted after the save,
  the screen says exactly that. The person is gone, the file is listed under "Image files not in
  the image list", and the takedown is reported as incomplete, as an incomplete backup purge
  already is.

## Approaches

- **One manifest save removes the person and their photo's entry together (chosen).** Then the
  file is deleted, then the backups are purged. Every step leaves a valid manifest, and the order
  matches sub-project 9's delete rule: the manifest first, then the file.
- **Remove the person, then delete the photo as a separate media edit.** Rejected. Between the
  two writes the photo outlives the takedown, and a failure there leaves it behind for good.

## Design

### 1. A staff photo field

- **Data.** `staff_entry` and `staff_record` (`src/media/asset.hpp`) gain `std::string asset_key`
  (empty = no photo), like alumni.
  - The manifest's staff objects gain an optional `"asset_key"`, parsed and written by
    `manifest_document`.
  - `validate_manifest` adds no rule for it, the same as for alumni: a photo key may name an
    image that doesn't exist (*my call*). A dangling key renders the accessible placeholder and
    shows on the dashboard's Missing list. A validation rule would block every save on the screen
    instead.
- **The media domain's table** gets the new column through the media domain's first real
  migration, version 2. The domain is at baseline 1 today and passes no migrations to
  `open_domain`. Its rows are upserted and pruned on each scan, not rebuilt, so the column must be
  added in place.
  - This is a new column on an existing table, so its guard is a `pragma_table_info` check, as in
    tasks v3.
  - CLAUDE.md's migration paragraph is updated to match: four domains.
- **The people screen.** Each staff row gains a "Photo" field (the image key) with
  `add_choose_image_button`, exactly as alumni rows have it. The preview comes with it. Save
  writes it through the existing row save.
- **The staff section** (`src/widgets/staff_section.cpp`) renders `make_asset_image(media,
  person.asset_key)` on the card before the name, the way `alumni_section` does. With no key,
  the card is unchanged.
- **The image worklists.** `collect_image_references` counts each staff `asset_key`, published or
  not, as a use, labelled "Staff photo". The same rule already covers alumni.
  `repoint_references` (`media_repoint.cpp`) handles staff photos the way it already handles
  alumni photos.
- **"Used by nothing else."** One helper, used by §2 and §3: a person's photo is used by nothing
  else when the key has exactly one reference, the person's own row.
  - *My call:* references carry no person identity, so two rows naming the same key, even two
    rows for the same person, count as "used elsewhere".

### 2. Removing a person (coach or alumnus)

*My call, from the builder check:* there is no confirmation step to add to. Delete acts
immediately under a standing warning, deliberately, so that a takedown works without JavaScript.
So the choice sits on each person row, beside its Delete button, rendered server-side, and works
with scripts off. Which one shows depends on the person's photo when the screen is built:

- **A photo that nothing else uses** (a fresh check against `collect_image_references`, excluding
  this person): the checkbox **"Also delete their photo"**, ticked.
- **A photo that something else uses:** instead of a checkbox, the sentence "Their photo is also
  used elsewhere, so it will be kept."
- **No photo:** nothing extra.

On confirm with the box ticked:

1. **Re-check, then save once.** The check is repeated on a fresh load when Delete is pressed. If
   another use has appeared since the screen was built, the photo is kept and the report says
   so. In one manifest save, the person and the
   photo's asset entry are removed, along with any gallery entries naming it (there can be none,
   given the check).
2. **Delete the file.** It is deleted only if no remaining entry names it, using the existing
   delete-after-save logic (`delete_asset_and_file`'s rules, sharing its code, not a copy).
3. **Purge the backups**, as today.
4. **Report.**
   - Success: "Removed <name> and their photo."
   - A failed file delete: "Removed <name>, but their photo's file could not be deleted. It is
     listed on the dashboard under image files not in the image list; delete it there to finish the
     takedown."

With the box unticked, removal behaves as today, and the photo moves to the Unused list.

### 3. Changing a person's photo

- **When the checkbox appears.** *My call, from the builder check:* it must work without
  JavaScript, so it does not depend on `changed()`. Every person row whose saved photo is used by
  nothing else renders **"Also delete their previous photo if you change it"**, ticked, beside the
  row's Save.
  - It only acts at Save, and only when the saved key differs from the new one (or the new one is
    empty).
  - A Save that doesn't change the photo ignores it.
- **On Save with the box ticked.** The row's new key and the removal of the old asset entry go in
  one manifest save, then the old file is deleted, by the same rules and with the same re-check as
  §2. No backup purge: this is an edit, not a takedown, so the backups keep the old entry, as with
  any edit.
  - *My call:* this is noted in the checkbox's help text: "The previous photo stays in the image
    list's backups until a takedown purges them."
- **Report.** "Saved. Their previous photo was deleted." The failure wording mirrors §2.

### Accessibility and tests

- **a11y states:**
  - the removal confirmation with the checkbox;
  - the removal confirmation with the "used elsewhere" sentence;
  - a person row with both photo checkboxes showing;
  - the staff section with a photo.

  Every scan runs in both palettes.
- **Unit tests:**
  - **Data:** a staff `asset_key` round-trips through manifest parse and write.
  - **Migration:** run on an existing media database, with nothing lost, and idempotent.
  - **Staff card:** the image renders, and is absent with no key.
  - **Worklists:** a staff photo counts as used.
  - **Removal:**
    - with the box ticked, the photo's entry and file are gone and the backups purged;
    - with it unticked, the photo is kept;
    - a photo used elsewhere is never deleted, and that includes a use that appears between the
      confirmation opening and the confirm;
    - a failed file delete is reported.
  - **Change:** with the box ticked, the old entry and file are gone; with it unticked, they are
    kept. A Save that doesn't change the key leaves the photo alone, box or not. The checkbox is
    absent when the photo is used elsewhere.
- **E2e:**
  - set a coach's photo, which then shows in the staff section;
  - remove a coach with the box ticked, after which the photo's URL returns 404;
  - change an alumnus's photo with the box ticked, after which the old URL returns 404.

  Each test cleans up in `finally`.

## Left to the builder

- Element ids, following the people screen's existing style.
- Whether the "used by nothing else" check is a new helper in `media_worklist` that excludes one
  person, or a parameter on an existing one. Either way there is one implementation, used by both
  §2 and §3.
- The staff card's image size. Reuse the alumni card's.
