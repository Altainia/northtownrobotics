# Draft changes and review on the task board

Date: 2026-12-14. Status: design approved in conversation; written up for planning.

## Why

A student's draft (a page, robot, sponsor or event) reaches a coach as Preview (the whole page, nothing
marked) and Publish's one-line summary. A coach must re-read whole sections to find what moved, which
causes two failures:

- **Scope creep.** Reviewing a whole section invites a coach to ask for changes that had nothing to do with
  the student's proposal. The coach should see exactly what changed and approve *that*.
- **Rubber-stamping.** A coach pulled in several directions does not have time to study a section as a
  whole, and is tempted to "just approve". If the changes stand out on their own, a careful look takes
  seconds.

Albums are the worst case: a change is one thumbnail among many, and a detail that would change the
coach's go/no-go decision (who is in a photo, what its description says) goes unnoticed unless the coach
knows which picture to look at.

## Goals

1. **A changes view** for every drafted item, for coaches and authors, that leads with what changed and
   folds what did not.
2. **Text changes inline**, word by word: removed words struck through and red, added words underlined and
   green (never colour alone).
3. **Image and album changes shown large**, one card per changed photo, never as a thumbnail among many.
4. **Review as a task on the task board**: comments, @mentions, the bell and the digest come from the
   board; a coach can **send a draft back** to its author; publishing or discarding closes the review.
5. **Parents may no longer draft** (they cannot see the task board, where the review conversation lives).

## Non-goals

- Accepting or declining individual changes. Publish stays all or nothing; a coach who disagrees with one
  change sends the draft back with a comment on that change.
- A comment system of our own, or comment threads stored on a change. Comments are the task's.
- A diff of History revisions, or of anything a visitor sees.
- Comparing rendered pages.

## Anti-goals (a failure even if it works)

- **A change the view does not show.** Every field that differs between the draft and live must appear.
  A difference the view has no specific drawing for appears as a generic "<field> changed" row with the
  old and new values, never silently.
- **Noise.** Layout, whitespace-only and reflow differences must not read as content changes (a
  whitespace-only change to a field is one line, "Spacing changed").
- **A drafter seeing what they may not.** The view follows the preview's withholding rules exactly.
- **Tier-2 text leaking.** Photo descriptions and captions stay out of the task's title and description;
  the board is team-wide.

## Decided in conversation

### Text: inline, word by word (mockup A)

Each changed section is a box headed "Section N · <type> · “<heading>”" with a "Changed" tag; each changed
field inside it is labelled (Heading, Body, Caption, Alt text, Credit, Website…) and drawn **once**, with
removed words struck through on a red tint and added words underlined on a green tint. Unchanged sections
fold to one line ("2 sections unchanged — Show"), expandable to see them as they are. A section that was
added shows all its fields as added; one that was removed, as removed; one that moved, "Moved from
section 2 to 4" (with its field changes, if any, under it). Each change has **"Comment on this change"**.

Markdown fields (a section's body, a robot's description, specifications and awards) are compared and
shown **as text, not as Markdown source**: a formatting-only change is named in words ("made bold",
"made a link to …", "made a heading"), never as raw `**` marks, so a change of wording and a change of
formatting read differently.

### Albums and images: changes first (mockup A)

For a gallery section (or a robot's gallery), a header line ("Gallery · “Build season” — 4 changes, 2
moved, 9 unchanged"), then one card per changed photo **in album order**, each with its kind:

- **Added** — the photo large, with its caption, alt text, credit (or "Decorative"), and "Photo 3 of 12".
- **Removed** — the photo large, hatched and dimmed, "was photo 10 of 12", with its caption.
- **Replaced** — on the site and draft side by side, and the words' changes inline under them.
- **Words changed** — "same picture", the photo large, and its caption / alt text / credit / Decorative
  changes inline.
- **Moved** — one line for all moves ("Photo 1 → 4 (“Kickoff”), photo 4 → 1 (“Robot reveal”)").

Then "The whole album as it will be", small tiles with the changed ones outlined (a different outline per
kind, plus a text label for each, not colour alone).

A section's own image, a robot's main photo and a sponsor's logo use the same Added / Removed / Replaced /
Words changed cards.

### On a phone

Each card is the screen's width, words under the photo. **Replaced keeps before and after side by side at
half width** (the comparison at a glance), and tapping either opens it full screen in the site's popup
with Before / After to move between. The whole-album strip scrolls sideways in its own region
(`ui::add_scroll_region`). Without JavaScript the photo is a link to the image.

### Approach: compare stored data, field by field

The view compares the draft's stored payload (the snapshot, placements and album states, exactly what
Publish would write) with live, field by field, and draws the result. **Rejected:** rendering both public
pages and comparing them (reflow reads as change, comments have nothing stable to point at). Words are
compared by **our own word diff** on the server (pure, no Wt, unit tested; no new library, in the spirit
of `src/qr/`), never in the browser.

### Review on the task board

- **One review task per draft**, created at the draft's first Submit for review: titled "Review: <draft
  label>" (`admin::subject_of`'s label, e.g. "Review: Draft of the FRC page"), of a "Site review" type, in
  **Review**, its description a link to the changes view. The submitter is its creator (the action is
  theirs).
- **The task follows the draft:** Submit → Review; **Send back** → In progress, assigned to the draft's
  author; Submit again → Review; **Publish**, **Discard draft** or deleting the item → Done, archived.
- **Comments are the task's.** "Comment on this change" opens the task's comment box holding a short quote
  of the change and a link back to that change in the view. The comment box on a review task says the
  board is team-wide, so names and photo descriptions stay out of comments.
- **Several coaches** may comment; the board's watching, @mentions and bell notify.
- **Each submission keeps its own address**, so an old comment's link still shows what it was about after
  later edits.

### Parents

"Allow drafting site content" is no longer offered to a parent. A parent who holds it loses it when this
ships; their drafts and working copies are kept for a coach. (Proposed in conversation and not objected
to: parents **keep** "Allow uploading photos": the tray needs no board.)

### Settled after the builder check

- **A review task is locked to its draft.** Its status, title, description and archiving change only
  through the draft (Submit, Send back, Publish, Discard, delete). On the board a drag, the "⋯" menu, the
  task page's Status select, its title and description fields and Archive refuse it, saying "This review
  moves with its draft." (comments, watching and attachments work as on any task). The task stores which
  draft it reviews (kind and item id), and `tasks::permissions_for` answers from that.
- **The changes view stays closed to anyone who may not open the item's Preview** (coaches and drafters).
  A review task's description says "Only coaches and site drafters can open the changes." Someone
  @mentioned who lacks access gets the ordinary 404 from the links, as everywhere else.
- **"Sent back" is a state of the draft.** It is stored on the draft (who sent it back, when). Drafts
  waiting for review lists it as "Sent back"; the editor's banner says "Sent back by <coach> — see the review
  task" (a link to the task); a coach may still Publish it; the next Submit clears it.

## Calls made for the builder (correct any)

These were not discussed; each is the designer's call, open to correction.

0. **A coach's own work makes no review task.** A Submit by someone holding `administer_site` writes a
   submission row (the record) but creates no task, and Publish… by a coach creates none either. A review
   task exists only once someone without `administer_site` has submitted; call 5's "Send back or Publish
   creates it" applies only to a draft submitted by such a person before this ships.
0. **Submissions are stripped like drafts.** A person-photo takedown and a Media delete strip the key from
   every stored submission too (`strip_deleted_key`); an old submission shows "This image was deleted" where
   the photo was, and the words written for it are removed with it. A photo and its description must not
   outlive a takedown in a review record. Submissions count as a use of their images nowhere (they are a
   record, not content): never in Unused, the tray's delete check or the worklists.
0. **A parent with drafting but not uploading is given uploading** in the same migration that clears their
   drafting, so the photo tray they had through drafting stays.

1. **Addresses.** The view mirrors Preview: `/admin/<pages/<slug>|robots/<id>|sponsors/<id>|events/<id>>/changes`
   shows the viewer's own working copy if they have one, else the draft; `…/changes/draft` the shared draft
   (404 with none); `…/changes/submission/<n>` the n-th submission as it was (404 for an n that does not
   exist). Same access as Preview (`admin::may_open`).
2. **Submissions are stored.** Each Submit for review writes one row: item kind and id, submission number
   (1, 2, …), the payload submitted, the live snapshot it was compared with at that moment, who submitted
   and when. A submission's view compares those two stored payloads, so it never changes. This is a new
   table in the `draft` domain, so a migration (the domain's first: `sqlite_master` guard; the migrator's
   automatic backup applies). Rows go when the item is deleted; otherwise they are kept (they are the
   review's record).
3. **"Comment on this change" prefill.** A page link to the task page with the change named in the path
   (for instance `/tasks/<id>/comment/<submission>/<change id>`), which draws the task page with its comment
   box pre-filled ("> <short quote>" and a link to the change's anchor in the submission's view) and focused.
   A quote of a photo change names the photo by position ("Photo 6 of 12, replaced"), **never by caption or
   description**.
4. **Change ids and anchors** are stable within one submission's view: derived from the section id and the
   field (or the album and photo key), spelled through `editor_anchors.hpp`'s helpers.
5. **Send back** is a new control in the drafted editors' frame for a coach, beside Publish…: a
   `ui::confirm_popup` ("Send this draft back to <author>?") with an optional note, posted as the task's
   comment. Without JavaScript, `ui::add_inline_confirmation`. It needs a review task; with none (an old
   draft submitted before this ships), the first Send back or Publish creates it.
6. **The author** is the person whose Submit made the current submission. Send back assigns the task to them
   (the board's `assigned` notification reaches them).
7. **The "Site review" type** is created the first time a review task is needed, found again by a stored
   setting (its id), never by name: coaches may rename or recolour it in Board settings, and a type deleted
   there is made again at the next need.
8. **Watchers.** The author watches the task; so does every account holding both `administer_site` and
   `use_task_board`, at creation (each may unwatch as for any task).
9. **Archiving** a review task on Publish / Discard / delete uses the board's own archive with the reason
   "Published", "Draft discarded" or "Deleted"; a failure to archive is logged and never blocks the publish.
10. **Entry points.** The editor's draft banner gets "See changes"; the drafts list (`/admin/worklists/drafts`)
    a "Changes" column beside Preview; Publish's confirmation a "See all changes" link (new tab); the review
    task's description the link to the submission's view.
11. **Accessibility.** `<s>` (not `<del>`, which Wt cannot create in an Ajax update) and `<u>` / `<mark>` with
    visually hidden "removed:" / "added:" around each run; each change a list item; new colour roles for the
    two tints in both palettes, with contrast pairs. Every new state goes in `a11y-states.spec.ts`.
12. **Who the view is for.** Anyone who may open the item's Preview. A drafter sees withheld images as the
    preview's stand-in, in both columns of a Replaced card.

## Left to the builder

The word-diff algorithm (any LCS / Myers variant over word tokens, whitespace kept as its own token), how
Markdown is reduced to styled text runs for comparison, the exact component structure, and how the view
and Publish's `describe_*` share code.

## Constraints

- Server-rendered in Wt; nothing drawn in the browser (as Preview and the Markdown preview).
- The view reads the same payload Publish writes (`draft_db`, `album_state`, placements, `image_source`
  for the pictures) and never reads `media_db` directly for words: `draft_images` / `withholding_images`.
- `<dialog>`, `<details>` and `<del>` never created in an Ajax update.
- Button system, `status_region`, toasts, `confirm_popup`, `page_link`, `scroll_region`, colour roles and
  contrast pairs as CLAUDE.md requires.
- American spelling in UI copy.
