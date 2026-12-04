# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

## Ask before removing a password

**From:** the button system's final review, which made My account's "Remove password"
(`remove-credential`, `members_section.cpp`) destructive but left what it does unchanged. Today it
never renders (`can_remove_credential` always says no, because a password is the only way to sign
in) and has no handler. Build it with the second sign-in method that would let it render, and have
it ask first the way "Remove my email" does: in place, naming what stops, Keep it first and taking
the focus, and a confirming press within a second of the question ignored (spec
`2026-11-30-confirm-remove-email-design.md`). Its state goes in `e2e/specs/a11y-states.spec.ts`.

What is ready for it: `user_db::can_remove_credential()` is a real, tested function that always says
no today, so the second method is additive. Change that one body to "more than one credential is
present", implement `unset_password` behind it, and the control renders without `members_section`
changing. `has_usable_credential_locked()` is the one term a second method extends (see "Changing a
password, and signing out elsewhere" in `docs/known-issues.md`).

## Format the tree, then format automatically

**From:** the audit of known-issues' debt list (2026-11-30), which took option (b) for
`clang-format`: the config describes a style this repository has never followed, and nothing runs it.
When the repository gets its own remote: choose a real `ColumnLimit`, reflow the whole tree in one
commit on a quiet branch (no other change in it), correct the alignment and brace options the
known-issues entry lists, and format automatically from then on (a hook or a CI check). Then remove
the warning at the top of `.clang-format` and the "By design" entry.

## Alt text per use

**From:** the drafts design (spec `2026-12-01-content-drafts-design.md`, option B), which kept alt
text on the image (option A) to hold scope. Alt text depends on what an image is meant to convey
where it is used, so one photo may need different descriptions on two pages. Move alt text (and
credit) from the image list's entry onto each use: a section's image, a robot's hero, a sponsor's
logo, an album photo. That changes every image renderer, the manifest format and the startup
alt-text gate (which would check each use instead of each image), and needs a migration that copies
each image's current alt text onto every place it is used.

What is ready for it: drafts already store each placed photo's alt text with its placement
(`placements_json`), and publishing copies it onto the image entry. Under per-use alt text,
publishing keeps it on the placement instead, so the draft side does not change.

## Replying to a contact message from the site

Today (spec `2026-12-02-admin-polish-design.md`) "Reply by email" opens the coach's own mail app. The
next step, if the team wants a shared record of who answered and what they said: a reply box on the
message, sent through the outbox from `NORTHTOWN_SMTP_FROM` with a `Reply-To` of the team address
(the mail layer has no `Reply-To` yet), stored in a new contact table under the message (a contact
migration, guarded on `sqlite_master`), shown to every inbox reader, and marking the message handled.
Offered only when mail is configured. Inbound mail threading was considered and rejected: new
infrastructure and spam handling for little over this.

## A working copy in place of unsaved changes

**From:** the partner's question after previewing unsaved changes shipped (2026-12-03): whether
drafts, layered onto editors that wrote the live tables, had made each later step harder. They had.
An item's content can now be in four places: live, the shared draft, a person's unsaved copy
(`unsaved_copy`), and typing the server has not seen. Each layer carries its own "changed since"
check (the draft's version, the copy's `base_draft_version`, then `base_revision` against live),
and `resources/js/form_dirty.js` grew its kept, restored, discard and exempt modes because part of
the state lives only in the browser.

What it involves: each person's editor saves continuously into their own stored working copy (the
`unsaved_copy` row, autosaved on every change rather than on Preview), so nothing typed lives only
in the browser. Save draft hands the copy over for review, Publish makes it live, Preview renders
the copy. That retires the leave guard (`data-dirty-form`, the history guard entry, the
`ntrUnsavedLeave` discard) for the four drafted editors, and the copy's two base checks can become
one revision per item covering live and draft. It changes behaviour, since everything typed is
stored, and the preview spec's "Not included" ruled autosave out, so it needs its own design. Build
it only if the drafted editors keep costing rounds; today they work and are tested.

## Team documents

**From:** the partner, 2026-12-03, during the confirmations-as-popups work. A page of documents for
signed-in members only: team guidelines, image assets (logos and the like), role responsibilities,
permission slip forms, and whatever else the team wants to hand round. Generic on purpose: a list of
files with a title and a line each, perhaps grouped under headings, not a screen per kind of document.

What it involves: somewhere members find it (the member area, beside the task board); a way for a
coach or admin to add, rename, re-order and remove documents; and serving the files through the app
with a sign-in check on every request, the way `/attachment/` is, never file-served, because a
permission slip or a guidelines document is not for the public. Its own directory under `media/`
(outside git like the rest), a new entry in `paths::claimed_prefixes` for its path, and file types
beyond images (PDF, Word, spreadsheets), which overlaps the task-attachment types work in group 5 of
the 2026-12-03 list and should share its type rules rather than grow a second list.
