# Image previews — short design

A follow-up to sub-project 10 (`2026-11-25-popups-picker-formats-design.md`), built on the same
branch, `feat/popups-picker-formats`. It comes from the partner's test drive.

## Intent

An admin choosing or naming an image should see it at the moment of choosing. Two places don't
show it today:

- **The upload form.** You can't see the file you just picked before you upload it and write its
  alt text.
- **The editors' image-key fields.** You can't see which picture a key names without leaving the
  editor.

## Goals

1. **Preview a chosen file before uploading it.** Every upload form shows the chosen file as a
   picture as soon as it is chosen. That covers `/admin/media`'s "Add an image", the picker's Add
   tab and the dashboard's Add image, all built by `admin/upload_form`.
2. **Preview the image a key names.** Every image-key field shows the image its current key
   names, with that image's alt text. The fields are the robot hero, the sponsor logo, a page
   section's image and an alumni photo, all built by `add_choose_image_button`.

## Non-goals

- Cropping, resizing or rotating.
- Previews in the gallery photo list. It already shows thumbnails.
- A staff photo preview. Staff entries have no photo field yet (that is the next sub-project but
  one).

## Constraints

- **The chosen file stays in the browser.** The preview is drawn by the browser from the local
  file (`URL.createObjectURL` into an `<img>`, revoked when the file changes or the popup closes).
  Nothing is sent before Upload, and the camera-detail stripping still happens on upload.
- **SVGs are safe to preview this way.** An SVG previewed through `<img>` runs no script, even
  though it has not been cleaned yet.
- **Accessibility.**
  - The upload preview is decorative (`alt=""`), because the file name and the alt-text field
    beside it carry the meaning.
  - The key preview uses the image's own alt text.
  - Both previews' state changes are announced politely, never as alerts.
- **No colour of its own beyond existing roles.** Each new popup or field state gets an
  `a11y-states` entry, and every scan runs in both palettes.
- **One implementation per place.** The upload preview lives in `upload_form`, and the key preview
  in `add_choose_image_button` or a helper it calls. No editor builds its own.

## Design

**Upload preview** (`upload_form`, `resources/js/`, about 20 lines).

- A `change` listener on the file input draws the preview under it. Scripted pages only; without
  JavaScript there is no preview and no sentence about it, because the upload works the same.
- The preview is capped at about 16rem wide and keeps the picture's shape. A small file name
  caption sits beside it.
- If the browser fails to decode the file (`error` on the `<img>`, e.g. HEIC), the preview is
  replaced by: "This file can't be previewed here; it's checked when you upload it."
- Choosing no file, or clearing the choice, removes the preview.
- A refused upload keeps the preview, so the person can see what was refused.

**Key preview** (beside every image-key field).

- It sits after the field and its "Choose image…" button. It is rendered server-side from a fresh
  `resolve_image` for the field's current value, and re-rendered on the field's `changed()`
  (typing a key, then leaving the field) and when the picker fills the field.
- **States:**
  - empty field: nothing shown;
  - the key resolves: a thumbnail (worklist thumbnail size) plus its alt text as a caption;
  - the key is in the image list but its upload is unfinished (`pending/`): "This image's upload
    hasn't finished yet.";
  - otherwise: "No image has this key yet."
- An image-key field in a gallery section names an album, not an image, and gets no key preview.
  That section already has its photo list.

## Approaches considered

- **Upload preview drawn by the server, after a round trip.** Rejected: it would mean uploading
  before the person decides, which is the opposite of the point, and it would send an unstripped
  file to the server early.
- **Key preview updated on every keystroke.** Rejected: a lookup per character, and a key typed
  halfway names nothing. Updating on `changed()` (blur) and after a pick is enough.

## Left to the builder

- Element ids. They follow the existing `<field-id>-preview` style.
- Whether the key preview is a small widget class or a function. One implementation either way.
- The exact thumbnail CSS, reusing `_worklist.scss`'s thumbnail sizing.
