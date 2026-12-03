# Confirmations as popups (group 2 of the 2026-12-03 list)

Approved 2026-12-03. The second of five groups from the partner's list; the first (quick fixes) is
merged. This group gathers every item about asking before acting, and about what counts as a change.

## Why

The partner wants every "are you sure?" to be a popup, so nobody has to scroll to find the question
and the next step (confirm or cancel) is always in front of them. Today about a dozen screens confirm
inline: a box appears somewhere on the page, sometimes below the fold, sometimes inside a popup that
then grows. Two destructive actions need more care than they get: deleting a person from Staff and
alumni does not ask at all, and deleting an account should be a deliberate act (type the username).
And the task page treats a change typed then erased as a change, with its Save button and its
"No unsaved changes" line disagreeing for a moment, and calls keep-editing-but-undo "Discard", a word
the rest of the app uses for "throw away and stop".

## Goals

- One confirmation popup, used everywhere a confirmation is asked with JavaScript.
- A confirmation can open on top of another popup.
- Staff and alumni deletion confirms.
- Account deletion asks for the username to be typed.
- A field changed back to what was loaded is not a change, in every editor, and Save and the status
  line agree as the person types.
- The task page's in-place undo is "Revert changes", answered by "Keep changes" / "Revert changes".
- The task attachments page opens a task in the quick look.

## Non-goals

- No change to what any confirmation does once confirmed, nor to who may do it.
- No change to the editors' Publish… and Discard draft… confirmations, which already ask in a popup
  (`draft_editor_frame`).
- No change to the attendance correction's "Add a missing sign-in or sign-out" preview step: it shows
  the entry about to be recorded, and is a review of content rather than an "are you sure?".
- No confirmation for actions that do not lose anything (Mark read, Watch, Unarchive).

## Anti-goals

- A confirmation that works only with JavaScript. Without it, a confirmation stays on the page, as
  today, with the same ids, words and buttons.
- Two ways of asking. A screen that confirms through anything but the shared popup (or, without
  JavaScript, its in-page form) is the copy that drifts.
- A confirmation where Enter or a stray double click performs the destructive action: the safe
  button is focused first.

## Constraints

- Wt 4.15 cannot create `<dialog>` in an Ajax update (CLAUDE.md): every popup is built on its
  screen's full render and refilled, never rebuilt. A popup that can open on top of another needs
  its own `<dialog>` built up front.
- `resources/js/dialog.js` already hands events to the innermost dialog (`mine()`), so Escape,
  typing and focus in a top popup are its own; closing it returns focus to the control that opened
  it, inside the popup below.
- No `Wt::JSlot`; buttons through `ui::add_button` (a destructive action and the button opening its
  question are `destructive`); text through `ui_text`; American spelling.
- Every new state in `e2e/specs/a11y-states.spec.ts`, scanned in both palettes.

## Approaches

- **One shared confirmation popup (chosen).** A `ui::confirm_popup` (name left to the builder) built
  on `ui::modal_dialog`: a heading (the question), a sentence or two, a safe button focused first and
  the action button, optionally an input that must match before the action is enabled. Each screen
  that confirms owns one, built with the screen. One place for the focus rule, the wording rule and
  the no-JavaScript fallback.
- **Each screen opens its own dialog.** Rejected: twelve copies of the focus and fallback rules, the
  drift CLAUDE.md's shared-utilities section exists to prevent.
- **The browser's `window.confirm`.** Rejected: unstyled, cannot say what is lost in the site's
  words, cannot hold the username field, and is suppressed by some browsers.

## Decided

### The confirmation popup

- A question as its heading ("Delete this account?"), what happens in one or two sentences ("This
  cannot be undone."), then the buttons: the safe one first and focused (Cancel, Keep, Keep changes,
  Keep editing), the action second, `destructive` when it loses something.
- Opens on top of whatever is open, including another popup. Closing it, by its safe button, Escape
  or its Close, returns focus to the control that opened it.
- Without JavaScript the same content is rendered in place on the page (or on its own page where a
  screen already has one, such as `/admin/accounts/<id>/delete`), with the same ids.

### Where it is used

| Screen | Confirmation | Today |
|---|---|---|
| `/admin/accounts` Manage | New claim link… for an account already set up | swaps the popup body |
| `/admin/accounts` Manage | Delete account… | swaps the popup body |
| `/admin/media` | an image's Delete… | inline in the row |
| `/admin/photos` | a photo's Delete | inline on the card |
| Dashboard worklists | delete, adopt and remove in the review popups | inline inside the popup |
| Dashboard | "use an existing image instead" (re-point) | inline |
| `/admin/media/people` | Delete on a staff or alumni row | **none** |
| `/admin/media/tasks` | Remove on an attachment | inline in the row |
| My account | Remove email | inline |
| Board settings | Delete type | inline (or its own page) |
| Task page and quick look | Delete on a comment | inline |
| Task page and quick look | Discard → **Revert changes** | inline |
| Every popup | "Discard what you've entered?" on close | a strip inside the popup |

The last row covers the attendance correction popup the partner named, and every other popup: the
question becomes a popup on top of the one being closed, still "Keep editing" / "Discard", because
closing does end the editing.

**The table is not the whole list.** The partner asked for every inline "are you sure?" to become a
popup, so the builder sweeps for any other (Terminals' "Revoke <name> now", `terminals_view.cpp`, is
one) and converts it the same way. A preview of content about to be recorded is not one (see
Non-goals).

### Leaving a page with unsaved typing (partner's ruling: A)

`resources/js/form_dirty.js` asks "Discard what you've entered?" through `window.confirm` today, for a
same-tab link and for the browser's Back. Both become the shared popup:

- **A same-tab link**: the click is held, the popup asks ("Keep editing" focused, "Discard"), and a
  confirmed Discard follows the link (or, for the preview of unsaved changes, calls
  `window.ntrUnsavedLeave(href)` as today). Keep editing leaves the person where they were.
- **Back**: the guard history entry still catches it; the popup asks; Keep editing restores the guard
  entry, Discard goes back the step it was asked for.
- **Closing the tab or reloading** stays the browser's own question (`beforeunload`): browsers do not
  let a page replace it.
- The exemptions and kinds `form_dirty.js` has today (`data-dirty-kept`, restored editors,
  `data-dirty-exempt`, forms inside a `<dialog>`) keep their meaning; only the way of asking changes.
  The popup is one built up front on every page that tracks a dirty form (Wt cannot create a
  `<dialog>` in an Ajax update), opened by the script.

### Staff and alumni deletion

Delete on a row asks: "Delete <name>?", saying it removes their name, role and note from the site at
once and cannot be undone, and that it also deletes their photo when "Also delete their photo" is
ticked. The static warning paragraph above the list may stay or shrink; the question is what
protects the action now.

### Account deletion

The popup names the account ("Delete <display name> (<username>)?"), says what is removed (today's
sentence), and asks: "Type <username> to confirm." Delete account is disabled until the field holds
the username exactly (case-sensitive, surrounding spaces ignored). The server checks the typed text
again before deleting and refuses with a sentence if it does not match. Without JavaScript the
`/admin/accounts/<id>/delete` page has the same field and the same server check.

### A change undone is no change

- `resources/js/form_dirty.js` decides "dirty" by comparing each field's current value with the value
  it had when the form was last loaded or saved, rather than by whether any `input` event happened. A
  field typed and erased, a select moved and moved back, a box ticked and unticked: clean.
- Save's enabled state and label, and the form's "No unsaved changes" / "Unsaved changes" line, both
  follow that comparison as the person types, so they never disagree.
- The server still works out which fields differ, for wording such as "Unsaved changes: Title and
  End", and still decides on a save; the browser's comparison only drives what is shown.
- This is every form `ui::track_dirty` marks: the task page, the page, robot, sponsor and event
  editors, People and Media rows, Board settings, comment edit, Manage's attendance number.
- **Popups follow the same rule** (`dialog.js`'s own dirty mark): New task, Change password, the
  attendance correction and every other popup ask "Discard what you've entered?" on close only when a
  field differs from what it held when the popup opened.
- **A change the server makes stays a change** (builder check; my call): an editor restored from an
  unsaved copy (`ui::mark_restored`), an image picked in the picker, a placement (`mark_changed`) are
  dirty until a save or a discard, whatever the fields' values. The server's mark and the browser's
  comparison are combined (dirty if either says so), never one replacing the other.

### Revert changes on the task page

The task page's Discard (also in the quick look) becomes "Revert changes…". Its question is "Revert
your changes to Title and End?" with "Keep changes" (focused) and "Revert changes". Elsewhere,
"Discard" keeps meaning "throw away and stop editing".

### The task attachments page

A live task's name in the list opens the task in the quick look over the page, as a card's title does
on the board (a plain click; a modified click, a new tab and no JavaScript reach the task page). An
**archived** task's name stays a plain link to its task page (builder check; my call): the quick look
refuses an archived task on the board and the timeline, and this screen exists mostly for archived
ones, so widening the shared quick look is not part of this work.

## Left to the builder

- The helper's name, interface and file, and whether a screen holds one popup or one per kind.
- How a field's loaded value is recorded for the comparison (an attribute, the element's default
  value, or the server's clean call), provided a save or a server refill resets it.
- The exact wording beyond the sentences above, in American spelling.
- How the quick look is hosted on the attachments page (`tasks::quick_look` with a host for it).
- Whether the people editor's static warning stays.
