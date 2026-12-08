# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

## Format the tree, then format automatically

**From:** the audit of known-issues' debt list (2026-11-30), which took option (b) for
`clang-format`: the config describes a style this repository has never followed, and nothing runs it.
When the repository gets its own remote: choose a real `ColumnLimit`, reflow the whole tree in one
commit on a quiet branch (no other change in it), correct the alignment and brace options the
known-issues entry lists, and format automatically from then on (a hook or a CI check). Then remove
the warning at the top of `.clang-format` and the "By design" entry.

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
