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
