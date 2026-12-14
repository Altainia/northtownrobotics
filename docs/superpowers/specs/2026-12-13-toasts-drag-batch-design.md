# Toasts, the strip's last photo, Export for Admins, documents and pages by drag

Date: 2026-12-13. Status: approved in conversation (toasts approach A, All / None as one joined pair); this
document written for the builder.

## Why

The partner found, after the switches work:

- A confirmation that appears inside the widget that was just changed ("Saved." under My account's task board
  notifications) pushes the controls below it down, so someone correcting a mis-click finds the switch has moved
  under their pointer. Every confirmation of an action taken should leave the page where it is.
- A Strip gallery centers its first photo but never its last, which therefore stays dimmed.
- "Export the site's text" is a tool for the person running the site, not every coach.
- Documents can only be reordered with Move up / Move down, one step at a time and never to another heading, and
  the buttons take a lot of room.
- The documents form's "Everyone" switch reads as a sixth role rather than a shortcut.
- A page's place in the main navigation is a number typed in its editor, while the Pages list already shows the
  pages in that order.

Plus two deferred minors from the switches work worth fixing: the strip's first photo jumps into the centre a
moment after load, and a draft's Edit link to a new section can miss when the viewer's working copy numbers new
sections differently.

## Goals

1. **Toasts for confirmations.** Any message confirming an action was taken ("Saved.", "Added …", "Published …",
   "Copied.") appears as a toast and never in the widget. Any message carrying information the reader may need
   to consult (a refusal, which field is wrong, a summary of problems, instructions) stays where it is today.
2. **The strip's last photo centers** (and is not dimmed when current), and the first photo no longer jumps.
3. **Export the site's text** is shown and usable only by an account whose role is Admin.
4. **Documents by drag**: a grip handle on each document drags it within its heading or to another heading;
   Move up / Move down become two small icon buttons stacked vertically at the row's right; headings keep their
   own Move up / Move down, restyled the same way.
5. **All and None** replace the "Everyone" switch in the documents form: two buttons of equal width sharing one
   border, a joined pair.
6. **Pages by drag**: the Pages list (`/admin/pages`) can be reordered by drag and by Move up / Move down; a line
   above it says the order is the order of the main navigation; the Navigation order column goes.
7. **The deferred minors** above.

## Non-goals

- The diff view of a draft (a separate design, after this batch).
- Toasts for refusals or anything the reader must act on.
- A drafter moving a page that is on the site.
- Changing what Export writes.

## Anti-goals

- A toast that is the only place a failure is said.
- A toast that steals the focus or is not announced.
- A drag that is the only way to reorder (the buttons stay, with and without JavaScript).

## 1. Toasts

**Approach (chosen, A): one toast area on every page, fed by the one success helper.** `site_shell` builds a
toast area once per page (`#toasts`, a container at the bottom center of the viewport, `position: fixed`, above
the content and below a modal `<dialog>`'s top layer only where unavoidable; a toast raised while a popup is open
is shown inside that popup's top layer, see below). `status_region::announce(message)` stops writing to the
screen's visible live region and instead calls `ui::toast(message)`, so every screen's confirmations move at once.
Rejected: B, each screen calling a toast itself (more than a hundred call sites, and any missed keeps jumping).

**A toast**: the message in plain text and an "X" icon button (`ui::add_icon_button`, `icon::x`, named "Dismiss
notification", tooltip "Dismiss"). With JavaScript it fades out after about 5 seconds; the timer pauses while the
pointer is over it or the focus is inside it, and restarts on leaving. Escape with the focus inside dismisses it
(and only it; a popup holding the focus keeps its own Escape). Reduced motion: no fade animation, just removal.
A toast never takes the focus. When its X is pressed, the focus goes back to where it was before it reached the
toast, else the page's `h1` (`ui::focus_heading_in_place`), never `<body>`.

**At most three at a time.** A fourth arriving removes the oldest at once; while more than one is shown, older
ones run on a shorter timer (about 2 seconds) so a burst clears quickly. The same text arriving again while it is
still shown restarts that toast rather than adding a second. Newest at the bottom, nearest the reader's eye.

**Screen readers**: one persistent polite live region inside `#toasts` (`role="status"`, built with the page,
never in an Ajax update, so it is announced reliably) carries each message as it arrives, keeping
`status_region`'s rule that the same words twice are still a change (the repeat mark). The toast elements
themselves are `aria-hidden` copies for sight, so nothing is read twice.

**Without JavaScript** the page re-renders after every post: the toast is drawn with the page, stays until the
next navigation, and its X is a button whose post clears it (the server forgets it and the page redraws without
it). Nothing fades.

**Popups**: a toast raised while a modal `<dialog>` is open must be visible above it. The toast area is moved
into the open dialog (the innermost one, as `dialog.js` already knows) while it is open and back to the body when
it closes, or an equivalent that puts it in the top layer; the builder picks, keeping one live region.

**Scope** *(my calls)*: every `status_region::announce` becomes a toast, on every screen and in every popup;
`status_region` keeps its live region element only where a screen relies on it for something other than a
confirmation (the builder lists them in the plan; none is expected). A toast raised in the same event as a
navigation (`navigate_now`, a retired screen) is dropped, never carried to the next page, except the existing
`admin::notice_carrier` notices, which become toasts on the page they land on. Only the documents and pages drags
gain the keyboard lift (an opt-in flag in `drag_gesture.js`); the album, people and section drags are unchanged.
The documents drop's build stamp covers every heading's list (heading ids and each list's document ids in order);
an empty heading shows a drop zone while a drag is under way. Toasts reach an open popup by being a
`popover="manual"` element shown with `showPopover()` (which sits in the top layer above a modal `<dialog>`), with
the one live region outside it; the builder may choose another top-layer route that keeps one live region.

**What becomes a toast**: `status_region::announce` (every screen), the `ui::name_form` / `dirty_form`
"Saved ✓" stays on its button (it is a state, not a message) but any accompanying announce becomes a toast;
`#claim-link-copy-status` "Copied." becomes a toast while "Couldn't copy. Select the link and copy it." stays
in place; working-copy save status ("Saving…", "All changes saved") stays in the bottom bar (it is a state).
`status_region::report`, `alert` and every field error stay exactly as they are. A screen whose announce today
also moves the focus somewhere keeps that focus move.

**Test hooks**: the toast area's id `#toasts`, each toast `.toast` with its text in `.toast-text` and its button
`.toast-dismiss`; specs that asserted a confirmation in a screen's live region assert it in `#toasts` (a helper
in `e2e/` so the wording lives in one place).

## 2. The strip's last photo

The first photo gets room before it through `margin-inline-start: calc(50% - var(--w) / 2)` and the last photo
the same as `margin-inline-end`; browsers do not extend a scroll container's scrollable area for a trailing
margin of its last flex item, so the last photo cannot reach the middle and never becomes current. Fix with
something that does extend it (inline padding on the list sized to half the track less half the last photo, or a
trailing spacer element) so the last photo centers and becomes `.is-current`. An e2e: at the end of
`/e2e-galleries`' strip the last photo is current and centered within 2px; Next is `aria-disabled` there.

**The first photo's jump**: the server already knows a Strip gallery is a strip; the track should start in its
centred layout (the same rules, keyed on a server-drawn attribute with scripts, `html[data-scripted]`), so that
the script's first run changes nothing visible. The no-JavaScript strip stays plain.

## 3. Export for Admins

The overview's "Export the site's text" section is drawn only for an account whose role is `auth::role::admin`,
and its action re-checks the role at the press (a coach who forges the press is refused like any other unknown
press). A coach's overview loses the section; nothing else changes.

## 4. Documents by drag

On `/admin/documents`, each document row gets a grip handle (`icon::grip_vertical`, Lucide `grip-vertical`, a
`ui::add_icon_button` named "Move <title>", drawn only with scripts) at its left; dragging it uses the shared
gesture (`resources/js/drag_gesture.js`) and may drop the document anywhere in its own heading or in another
heading, the drop bar showing where. The drop is reported to the server (a `JSignal`, defined in the constructor
and again on the Ajax upgrade, as `people_drop_bridge` does) as (document id, target heading id, index), checked
against a build stamp so a drop on a list changed since is refused ("This list changed since it was shown.
Nothing was moved.") and re-checks the sign-in and `administer_site`; the move is one `document_db` write under
`write_under_lock` (busy / failed as the other writes say). Keyboard: the handle is focusable; Space or Enter
lifts, arrow keys move the bar (Up / Down within and across headings), Enter drops, Escape cancels; announced
politely. The gesture module gains multi-list support (a drop slot in any of several lists), used here; the
three existing configurations keep working unchanged.

**Move up / Move down** become two icon buttons (`icon::chevron_up` / `chevron_down`, names "Move <title> up" /
"Move <title> down", tooltips "Move up" / "Move down") stacked vertically at the row's right, with the row's
other actions (Edit…, Delete…) to their left. A document at the top of its heading moves up into the end of the
heading above; at the bottom of its heading, down into the start of the heading below (so the buttons can do what
the drag does); disabled only at the very top and bottom. Headings keep Move up / Move down in the same icon
style. Without JavaScript the buttons post as today.

## 5. All and None

The documents form's "Who can open it" loses the "Everyone" switch and gains, before the five role switches, a
joined pair: "All" and "None", two secondary buttons of equal width sharing one border (the shared edge drawn
once, the outer corners rounded, the inner square), grouped (`role="group"`, labelled "Select roles"). This is a
new button family in the button system (`ui::add_button_pair` or a `button_family` value, its look only in
`_buttons.scss`, gated by `test_button_system.mjs`). All ticks the five switches and None unticks them in the browser
(counting as a change for `dialog.js`'s discard question). The pair is drawn only with scripts
(`ui::scripted_slot`, no sentence in its place): without JavaScript a post would lose a file already chosen on
Add, so a visitor without scripts ticks the five switches *(my call)*.
`resources/js/document_form.js`'s Everyone logic goes.

## 6. Pages by drag

`/admin/pages`: above the table, "Pages on the site appear in the main navigation in this order." The list
shows every page, as today; a page that is not in the navigation (Not on site, or a title or navigation label
still a NEEDS-INPUT marker, as `nav::build` decides) keeps its place in the order and says "Not in the menu" in its
State cell *(my call)*. The table loses
its Navigation order column and gains, for a coach, a grip handle (drag within the list, the shared gesture, one
list) and Move up / Move down icon buttons stacked at the row's right, as documents. A move writes every page's
`nav_order` as 1…N in list order **live, at once**, in one content transaction with a History entry ("Reordered
the pages"), re-checking the sign-in and `administer_site`, refusing a stale list as documents do; it does **not** raise any page's item revision, because a page's draft and
working copy no longer carry its order (below), so a reorder never makes anyone's copy "changed since"
*(my call)*. The main navigation is rebuilt at once. **My call**: the page
editor's Navigation order field goes, and a page's draft and working copy no longer carry `nav_order` (a draft's
publish keeps the live order; an old draft holding a different `nav_order` has it ignored), so the list is the one
place order is set. Concretely *(my calls)*: `nav_order` is dropped from what the editor serialises into a
working copy or draft and from the base it compares against (an old payload that still holds it is read and the
value ignored); Publish writes every field but `nav_order`; a History revert of a page restores its content and
keeps its current `nav_order`, as it already keeps `published`; `--export-content` and the seed loader keep
`nav_order` (the export writes the live order, the seed reads it). **A drafter** (holding `draft_content` without `administer_site`) gets the handle and the Move buttons only on
rows of pages that are **Not on site**; live pages' rows have none. A drafter's move places that one page and
leaves every other page's relative order unchanged (the write renumbers 1…N in the new list order, which for the
others is the old order), so the menu visitors see never changes; it is checked at the press (sign-in, the grant,
and that the moved page is still Not on site, else "That page is on the site now; only a coach can move it." and
the list redrawn), recorded in History like a coach's. The position matters only at Publish: the page's Publish
confirmation says where it will appear ("It will appear in the menu after <previous menu label>", or "first in the
menu"), so the coach approves the position with the content. Anyone else (an uploader, a parent) sees no handles
and a forged move is refused. Tests pin: a drafter's live rows have no handle or buttons, a forged move of a live
page is refused, a drafter cannot delete a page (unchanged: `content_delete_refusal`) and may still create one
(unchanged: Not on site with a draft). Without JavaScript the buttons
post. A new page is added at the end, as today.

## 7. The draft Edit link's anchor

`needs_input_anchor_in_draft` uses the viewer's own working copy when they have one for that page (the editor
draws that copy), else the draft, so `section-new-<n>` matches what their editor draws. The worklist's count and
which rows it lists stay as today (from the draft); only the anchor of the link reads the viewer's copy, and when
the copy no longer holds a marked section the anchor falls back to `page-details` or the editor's top *(my call)*.

## Constraints (project rules that bind this work)

- Wt cannot create `<dialog>`, `<details>` or a `<button>` inside a new container in an Ajax update in some
  cases; build the toast area and its live region on a full render (in `site_shell`), and toasts inside it as
  plain elements (a `ui::add_icon_button` in an existing container is fine, as the bell does).
- No `JSlot`; delegate from a required script (`resources/js/toast.js`, loaded by `site_shell`).
- Colours only through roles with contrast pairs in both palettes (a toast's fill, text, border and X).
- Every new control reachable only after an action gets an `a11y-states` entry (a toast shown; two toasts; the
  documents drag bar; the pages drag bar; All / None pressed).
- `ui::focus_in_place` rather than `setFocus` for a control rebuilt under the focus.
- One spelling per test hook; `no-sideways-scroll.spec.ts` stays green at 390 with three toasts shown.

## What's left to the builder

Exact sizes, timings within "about", the toast's look (a raised card with a border, matching the site), the
grip's exact placement, the pair's corner radii, and how the toast area reaches a popup's top layer.
