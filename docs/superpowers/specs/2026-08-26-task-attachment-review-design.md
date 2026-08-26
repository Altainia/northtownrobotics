# Task attachment review and takedown — design

**Date:** 2026-08-26
**Status:** approved. Implemented and merged 2026-08-26 — the query, the takedown, the screen, and the axe coverage.
**Sub-project:** 7 (standalone; depends on nothing in flight)

## The problem

Members attach photographs to task threads. Some of those photographs are of students, and this
team is mostly minors. When somebody asks for one to be taken down, there is currently **no way
to honour the request through the site at all**.

`task_db::delete_attachment` exists, is tested, and removes the row and unlinks the file — but
nothing calls it except two mid-upload rollback paths in `comment_thread.cpp`. A takedown today
means an operator running `DELETE FROM task_attachment WHERE id = ?` against `northtown.db` by
hand and then deleting a file by hand.

Worse, a coach asked to find a photo has nowhere to look. Attachments are visible only inside
the thread they were posted to, so answering "is there a picture of my child on this site?"
means opening every task on the board, including archived ones.

`/admin/media` and `/admin/media/people` already exist for exactly this job on the media
manifest. Task attachments have no equivalent.

## A framing error this design corrects

`docs/known-issues.md` currently frames the gap as *departed uploaders leaving files behind*,
and proposes purging a removed member's attachments the way `purge_assignments_on` purges their
assignments. **That is the wrong fix, and this spec supersedes it.**

An assignment *is* a relationship to a person: remove the person and it means nothing, so
purging is right. An attachment is a **work artifact that merely carries a person's id as
metadata**. A student who photographs the robot's intake, then graduates, should not have that
photograph deleted from a task other people are still working from.

**The uploader is not the subject.** A takedown request is about who is *in* a photograph, not
who pressed the button. Those coincide occasionally and not usually. `resolve_name`'s "a
removed member" fallback already handles the byline correctly; nothing else about account
removal needs to touch attachments.

The real gap was never departed uploaders. It is that **nobody can find or remove a specific
file when asked** — which is what this design addresses.

## Decisions

### A review page at `/admin/media/tasks`

A sibling of `/admin/media` and `/admin/media/people`. It is media review, it is coach work,
and `admin` is already in `paths::claimed_prefixes` and dispatched before page lookup — no new
reservation, no `seed_loader` change.

`/admin/*` is gated on `administer_site`; `/attachment/<id>.<kind>` is gated on
`use_task_board`. **`coach` and `admin` hold both** (`capabilities_for`, `role.hpp`), and they
are the only roles that do, so a page under `/admin` can embed attachment URLs directly without
any viewer meeting a broken image. No new resource, no new gate.

### Everything is listed, not only images

A PDF or a document carries a student's name in its filename or its alt text just as a
photograph does, and a reviewer who can only see images would never find those. Images get a
thumbnail; everything else gets its text and a file marker. `attachment_entry::is_image()`
already distinguishes them.

Each row shows: the thumbnail or marker, the **alt text**, the original filename, the uploader's
display name, the size, the date, and a **link to the task**.

**Archived tasks are included, deliberately.** That is where old photographs accumulate, and it
is precisely what a takedown request reaches for. A review page that hid them would be useless
for its own purpose.

Listed newest first, and **unpaged**. This is a club-sized board; the media gallery lists
everything too. If the board ever holds more than a few hundred attachments this needs paging,
and that is the number to watch.

> **Revised after implementation, and still an estimate.** "A few hundred" was a guess, and so is
> what replaces it. `all_attachments()` does one `task_record` lookup per attachment row, and
> reasoning from that query shape puts the point where those sequential lookups start to cost real
> time in the **low thousands — roughly 5,000 rows and up**, adding tens to low hundreds of
> milliseconds per load. **Nobody has benchmarked it**: nothing in the repository measures
> `all_attachments()` and no fixture puts more than a handful of rows on the board. The revision
> is a better order of magnitude, not a measurement — measure before relying on it.
> `docs/known-issues.md` carries the same caveat.

### Removal is coach-only, and lives only on this page

The page is already coach-only by virtue of `/admin`. Removal stays there: a takedown is a
coach's judgement, and keeping it on a dedicated review screen makes it a deliberate act rather
than something done in passing.

**`comment_thread` is not changed.** It gains no Remove control. A student who attaches the
wrong file asks a coach, exactly as they already would for anything else on the board.

A confirm step names the file and says the removal cannot be undone — unlike a comment, which
soft-deletes, an attachment's file is unlinked and there is no way back.

### The archived-task refusal must be lifted for this path

`delete_attachment` refuses when the task is archived (`task_is_archived_locked`,
`task_db_collab.cpp:410`). That is correct for ordinary editing — archived tasks are read-only
by design — but **a takedown request does not care that a task was archived**, and archived
tasks are where the oldest photographs live.

This is the one blocker in the existing code. The refusal is relaxed for a caller holding
`manage_tasks`, and the check becomes real rather than nominal: `delete_attachment` currently
takes an `actor_id` and **ignores it** (`long long /*actor_id*/`). Every permission decision for
attachments today lives in the widget. Giving the store an admin-reachable entry point means the
check has to be enforced in the store.

### An optional reason, recorded on the task's own timeline

The coach may give a reason. If given, it is recorded as a **`task_event` of type
`attachment_removed`** against the task the attachment belonged to, with the filename and the
reason in the existing `task_field_change` table.

**This needs no schema change and no migration.** `task_field_change_record` already carries
`field_name`/`old_value`/`new_value` free text, `task_editor`'s `field_label()` falls through to
`return field_name` for names it does not know, and `event_type` renders as raw text — so the
entry appears in the existing task timeline with no change to the renderer. Archived tasks
already render their timeline read-only, so a takedown against an archived task is readable
exactly where someone would look for it.

This diverges from the archiving reason, which posts a **comment**. Archiving is a state change
the thread is about; a takedown is an audit fact about a file that is now gone, and the timeline
is where an audit fact belongs.

> **Corrected on review, after implementation.** The original rationale here went further and said
> a comment "would outlive the thing it describes in a more person-identifying form than the
> timeline entry does." **That is backwards on removability, and it was the wrong reason to pick
> the timeline.** A comment soft-deletes; a `task_field_change` row cannot be deleted at all —
> there is no delete path for `task_field_change` or `task_event` anywhere in the codebase, in any
> store method or any screen. And the timeline is not narrower in audience either:
> `task_editor::rebuild_history()` runs unconditionally in the editor's constructor, so **every
> holder of `use_task_board` reads the reason**, exactly as every one of them would read a comment.
> The timeline entry is therefore strictly *more* exposed and strictly *less* removable than the
> comment this paragraph rejected.
>
> The choice itself still stands — an audit fact about a file that no longer exists does belong on
> the timeline, and a comment on a thread whose attachment is gone reads worse — but it stands on
> the audit argument alone, not on a privacy argument that runs the other way. The practical
> consequence is that a coach honouring a request about a student, typing that student's name into
> the reason, publishes a **new permanent disclosure while removing one**. The shipped mitigation
> is the field's label, which now names the audience and the permanence; see `docs/known-issues.md`
> for what a real fix would require.

Adding `attachment_removed` and its two field names to `field_label()` is polish worth doing so
the timeline reads well, not a requirement for it to render.

## Security properties

| Property | Why |
|---|---|
| The page is reachable only by `coach` and `admin` | It is `/admin`-gated, and those are the only roles holding `administer_site`. A signed-out or unprivileged visitor gets the site's ordinary 404, never a 403. |
| Removal deletes the row **and** unlinks the file | A takedown that leaves the bytes served at `/attachment/<id>.<kind>` is not a takedown. **Corrected on review:** a best-effort unlink is not enough here. `attachment_resource` never reads the row, so a swallowed unlink error leaves the file served while the screen claims success — and removes the only row that could find it again. `remove_attachment` returns a `takedown_result` and the screen reports the partial failure with the path. `delete_attachment`, the mid-upload rollback, deliberately keeps the best-effort behaviour. |
| The actor check is enforced in the store, not only the widget | The store gains its first admin-reachable caller; a widget-only check would be one refactor from being bypassed. |
| Account removal does **not** delete attachments | Corrects the framing error above. The byline degrades; the artifact stays. |
| Nothing new is served | The page embeds existing `/attachment/*` URLs. No new resource, no new route, no `data:` URI. |

**One tradeoff stated rather than buried: this page is a concentration of minors' photographs on
a single screen.** That is exactly what makes it useful for review, and it also makes it the
highest-value screen on the site for anyone who compromises a coach account. The alternative —
no review page — does not reduce the exposure, it just means nobody can find a photo when asked
to remove it. Worth knowing, not a reason to skip it.

## Accessibility

**Alt text is optional on task attachments**, unlike the media manifest, whose startup gate
refuses an empty one. So this page will render images with no alt text, and must stay axe-clean
while doing it. `comment_thread` already solves this: `alt=""` plus a filename `<figcaption>`,
which satisfies `image-alt` without inventing a description. Follow that exactly.

**This page is at risk of the blind spot that has now caught three other controls** — the
reset form, the digest time select, and the claim-link QR — each rendering on a route the axe
sweep visits, in a state the sweep never creates. An empty attachment list is that state. **The
e2e fixture must upload an attachment and rescan with rows on screen**, or this page's markup is
unscanned exactly like the other three, and this becomes the fourth entry in the same
`docs/known-issues.md` section.

## Testing

- `all_attachments()` — the new query — gets its own tests: ordering, that archived tasks are
  included, that an empty board returns empty, and that the task title comes back joined.
- The store's actor check: a caller without `manage_tasks` is refused; one with it succeeds on
  an archived task's attachment.
- The reason path: a removal with a reason writes the event and the field-change rows; one
  without writes the event and no reason row. Both readable through the existing timeline query.
- Widget tests for the page: rows render, the confirm step gates the removal, a removal takes the
  row out of the list, and the alt-text-absent case renders the `figcaption` form.
- **e2e with an attachment on screen**, under axe with zero exclusions — see above.
- **What no test here covers:** that the file is really gone from disk in a deployed container.
  `delete_attachment`'s unlink is unit-tested against a temporary directory;
  `scripts/verify-deployment.sh` is where a real bind-mounted media directory exists, and it is
  worth a check there that a removal leaves nothing behind under `media/tasks/`.

## Documentation deliverables

- `README.md` — the review page in the administering section: what it lists, who reaches it, and
  that removal is permanent.
- `docs/known-issues.md` — **rewrite the departed-uploader entry**, which currently points the
  next reader at the wrong fix; record the archived-task relaxation and why; record that the page
  is unpaged and the number to watch; record the concentration tradeoff.
- `CLAUDE.md` — the new admin route in the module description.

## Open questions

None blocking. One left to implementation: the thumbnail size on the review page. Large enough
to recognise a face, small enough that a few hundred rows are scannable — decided against a real
render rather than in advance.

## Risks

| Risk | Mitigation |
|---|---|
| Relaxing the archived-task refusal weakens the read-only guarantee | The relaxation is scoped to `manage_tasks` and to this one method, not to editing generally. Tested in both directions. |
| The page becomes unusable at scale | Unpaged is a stated decision with a stated threshold, not an oversight. |
| The e2e fixture forgets to create an attachment, and the page goes unscanned | Called out above as the known failure shape; the fixture requirement is a spec-level requirement, not a nicety. |
| A coach removes the wrong file | Confirm step names the file; there is no undo, and the spec says so where the operator will read it. |
