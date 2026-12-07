# Team documents — design

**Status:** design, 2026-12-07. From `docs/future-work.md`, "Team documents" (the partner, 2026-12-03).

## Why

The team hands round files that are not for the public: team guidelines, logos and other image
assets, what each role is responsible for, permission slip forms. Today there is nowhere on the site
to put them. A page of documents for signed-in members, each document open only to the roles a coach
chose, gives them one place, behind the sign-in the members already have.

## Goals

- **`/documents`**, a page for any signed-in member: the documents their role may open, grouped under
  headings, each with its title, a line of description, its file type and size, and a download link.
- **Per-document roles.** Each document carries a set of roles (any mix of student, parent, mentor,
  coach, admin): **selected roles, not a hierarchy**. "Students and parents" is a valid set that
  leaves mentors out. At least one role is ticked.
- **Managed in Site admin.** A new **Documents** tab in the Content row (beside Pages, Robots,
  Sponsors, Events, Photos, Media, People) for `administer_site`: headings (create, rename, order,
  delete when empty), documents (upload, title, description, heading, roles, order, move between
  headings, delete).
- **Downloads checked on every request**, the way `/attachment/` is: the sign-in and the document's
  roles, against a fresh read, never file-served.

## Non-goals

- **Replacing a document's file.** A new version is a new document and the old one is deleted (the
  partner's choice). A document's file never changes after upload, so a link to it always gives the
  same bytes.
- **Editing on `/documents` itself.** The page is read-only for everyone, coaches included; editing is
  in Site admin (the partner's choice, option 1).
- **Viewing in the page.** Every document is a download (`Content-Disposition: attachment`), never
  shown inline, including images and PDFs.
- **Drafts, review or History.** A document list does not need the drafts system; changes are
  immediate.
- **Notifying anyone of a new document**, per-person grants to manage documents, search, and folders
  deeper than one heading.

## Anti-goals

- A document reaching anyone outside its roles: by a guessed or shared address, a cached response, a
  stale page, or a role change.
- A document's file served by the web server directly, skipping the check.
- A logo or form altered on the way in (shrunk, re-encoded, an SVG rebuilt).

## Decisions

**Who sees what.**
- A member sees a document when their role is in its set. **`administer_site` holders (coach, admin)
  see every document** whatever its set, on `/documents` and in Site admin, so a coach cannot hide a
  file from those who manage it; the page marks a document their own role is not ticked for (for
  example "Visible to: Students, Parents"), so a coach can see what members see.
- A document a person may not open is **left off their list**, and its download address answers the
  site's ordinary 404, never a 403 or a sign-in prompt, so an address reveals nothing.
- A heading with nothing a person may open is not shown to them. `/documents` with nothing at all says
  so in a sentence ("There are no documents for you yet.").
- A role change takes effect at the person's next press or request (the session re-check the site
  already does, `ui::actor_check` / `admin::refresh_actor`); nothing is sent to them about documents
  they lost.
- Signed out, `/documents` and `/document/...` are the ordinary 404, as `/tasks` is.

**Where it lives.**
- Tables in `northtown.db` under a new domain `documents` (`document_heading`, `document`, and the
  document's roles, either a join table or a bit set; the builder's call), from `createTables()` at
  its baseline through `db::open_domain`. Every read-then-write takes the write lock first
  (`db::begin_immediate` / `db::read_then_write`).
- Files in **`media/documents/`**, outside git like the rest of `media/`, created on first upload,
  under a **neutral stored name** (the document's id and its extension), never the uploaded file's
  name, which only the row keeps (as `display_name`, the download's suggested file name). Every path
  from outside goes through `media::resolve_within`.
- **`/documents`** is the page, dispatched by `northtown_app` before page lookup (like
  `/notifications`); **`/document/<id>`** is the download, a mounted resource (like `/attachment/`).
  The two are different first segments on purpose: a resource mounted under `/documents/` would stop
  Wt's httpd handing a bare `/documents` to the app (the `/attendance` trap). Both `documents` and
  `document` go in `paths::claimed_prefixes`, and `/document/` gets the same reverse-proxy rule and
  "never file-served" warning as `/attachment/` (`Caddyfile`, README, `docs/known-issues.md`).
- The response carries `Content-Disposition: attachment` with the display name (RFC 6266 encoded),
  `X-Content-Type-Options: nosniff`, `Cache-Control: private, no-store`, and the media CSP.

**File types and size.**
- One allow-list, shared with task attachments (moved out of `tasks::allowed_extensions` to one place
  both read): today's STEP, STL, F3D, PDF, CSV, TXT, **plus .docx, .xlsx and .pptx**, which task
  attachments therefore gain too. Documents also take images (JPEG, PNG, WebP, SVG), recognized by
  their bytes as uploads already are.
- **Every file is stored exactly as uploaded, byte for byte** (the partner's choice): no shrinking, no
  re-encoding, no SVG rebuild, and **no metadata stripping**, because a logo kit needs the original and
  the site's only stripper (`media::strip_metadata`) also drops the color profile and the orientation.
  Only `administer_site` uploads, and documents are members-only. The upload form says so: "Files are
  shared exactly as uploaded, including any location a camera saved in a photo." Serving every document
  as a download is what keeps an uncleaned SVG safe. An image is still recognized by its bytes (so a
  file claiming an image extension that is not one is refused, as `accept_attachment` refuses it), but
  `media::prepare_upload` is not called.
- **Document images are not site images** (the partner's choice). They never enter the image list
  (`media/manifest.json`), the picker, the photo tray, the dashboard's worklists (Missing, Unlisted,
  Unused), `/unlisted/`, History or `--export-content`, and nothing public can show one.
  `media/documents/` is a directory no image scan reads; a test pins that the worklists and the
  picker never list a file placed there.
- **The type check is by extension** (my call, from the builder check): a non-image is accepted by its
  extension on the allow-list, as task attachments are today, and stored byte for byte. `setup.exe` is
  refused; a program renamed `setup.pdf` is not detected. That is acceptable because only
  `administer_site` uploads and every document is a download with `nosniff`, never opened in the page.
- The largest document is the server's request limit less the margin, as task attachments
  (`tasks::attachment_ceiling_mb()` or the same rule from `media::max_request_bytes()`); a file over
  `max-request-size` gets `media::server_refused_sentence("uploaded")`.

**The Site admin tab.**
- Path `/admin/documents` (and no-JavaScript sub-paths as the builder needs), in `admin_screens` with
  `tab_group::content`, `may_open` for `administer_site` only (drafters and uploaders do not see it).
- Built from the shared utilities: `ui::add_button`, `ui::form_checkbox` for the role ticks,
  `ui::confirm_popup` for Delete (a document: "Delete <title>? Members will no longer be able to
  download it."; a heading only when empty), `ui::modal_dialog` for the add/edit forms,
  `dirty_form.hpp` for Save, `status_region.hpp`, `ui::add_table` with a caption. Upload uses the
  upload form's preview (`add_upload_preview`) and the `fileTooLarge` sentence.
- Ordering: Move up / Move down buttons on headings and on documents within a heading (keyboard and
  no-JavaScript friendly), not drag.
- Every write re-checks the sign-in and `administer_site` at the press.
- A document must have a title, a heading and at least one role; the description is optional (one
  line, plain text). Upload and the first save are one step: a document never exists without its file.
- Deleting a document removes its row and then its file, under the write lock, with no undo. A
  heading cannot be deleted while documents are under it ("Move or delete its documents first.").

**The member area.**
- A **Documents** link in the member area for every signed-in role, beside My account (and, for those
  who have them, the task board and Site admin). For a parent it is their first link there.
- `/documents` is one `h1`, "Documents", an `h2` per heading, and a list per heading.

## Testing

- Unit: the allow-list (each type, the Office types, `setup.exe` refused by its extension, a file named `.png` that is not a PNG refused, an image stored byte for byte with its metadata), the visibility rule
  (each role against each set, `administer_site` sees all, an empty set refused), the database
  (ordering, moving, deleting a heading with documents refused, read-then-write under a held write),
  the resource (404 signed out, 404 for a role not in the set, 404 for a missing id, the headers),
  the stored name never the uploaded name.
- e2e: a coach uploads a document for parents only; a parent downloads it; a student gets the 404 at
  its address and does not see it listed; a coach changes the roles and the student now sees it. Without
  JavaScript too. New signed-in routes join `no-sideways-scroll.spec.ts`; the admin tab's popups and
  confirmations, and `/documents` empty and full, join `a11y-states.spec.ts`.

## Left to the builder

The table shapes, the role set's storage, the exact no-JavaScript paths under `/admin/documents`, the
size and type column's wording, and how the member area orders its links.
