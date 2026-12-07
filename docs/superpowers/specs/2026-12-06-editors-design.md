# Editors (group 5 of the 2026-12-03 list)

Approved in conversation on 2026-12-06. This is the last of five groups from the partner's list; groups 1–4 are merged.

## Why

The partner asked for four things:

- **Event times:** "When editing events, the Starts and Ends can be proper date/time controls… an 'All Day' option… (the time control on Android Firefox does not let you erase a time once you begin editing it)."
- **An editor for formatted text:** "Places that support markup (like when editing a robot's description) should use an editor for it."
- **Name suggestions:** "Could typing @ to name someone get a popup of the possible names?"
- **Attachment types:** "Attaching a file does not allow certain image files that are allowed by the main site. I think the allowed file list for tasks should be a superset of those allowed by the public facing site."

The user decided these in conversation:

- **Times on the schedule.** The public schedule starts showing event times. Today it shows dates only.
- **Two sections.** Events in progress get a "Happening now" section. "Upcoming" never describes an event that has started.
- **Clearing optional parts.** Every optional part of an event is cleared by unticking a checkbox, never by emptying a picker.
- **The link popup.** The toolbar's Link opens a popup that takes both the text and the address.
- **One preview per field.** Every formatted field gets its own Write / Preview pair.
- **Where suggestions open.** They reopen wherever the cursor sits inside an "@" word.
- **Attachment sizes.** Non-image attachments may be up to 40 MB. The limit is a Board setting.

## Goals

1. **Event date, time and "All day" controls**, with times on the public schedule and a "Happening now" section.
2. **A Markdown formatting toolbar with a link popup and a per-field preview** on every Markdown field.
3. **@mention suggestions** in comments.
4. **Task attachments that accept everything the site's images accept**, handled the same way, plus a configurable size limit for non-image files.

## Non-goals

- A WYSIWYG editor. Fields stay Markdown text.
- An image button in the toolbar. Images go through the image picker, which handles alt text.
- Mentions in task descriptions. Mentions reach people only from comments and the archive reason; a comment edit now reaches names it adds.
- Time zones for events. Times are the wall-clock times the editor typed, as dates are today.
- Recurring events.

## Anti-goals

- **A control that loses what was typed.** The toolbar and suggestions never move the cursor unexpectedly, and every insertion can be undone.
- **A second Markdown renderer.** Previews are the server's rendering (`content::markdown_to_html` via `ui::render_markdown`), never one done in the browser.
- **Usernames reaching the browser.** The suggestion list holds display names only.
- **A hidden value saved without anyone seeing it.** An unticked part's field is cleared and ignored.
- **A feature that works only with JavaScript.** Without scripts, every form still works as a plain form.

## Constraints

- **Wt rules:**
  - Wt 4.15 cannot create `<dialog>`, `<details>`, `<del>` or `<bdi>` in an Ajax update. The link popup is built on every full render.
  - Never use a `Wt::JSlot`. Scripts reach the server through `JSignal`s.
- **Shared widgets:**
  - Buttons are built through `ui::add_button` and the families. The toolbar's buttons are icon or text buttons from `icons.hpp` / `button.hpp`.
  - Checkboxes are `ui::form_checkbox`, and Saves follow `dirty_form.hpp`.
  - Dates and times a person reads go through `display::`.
  - The admin Events list keeps showing exactly what the editor accepts (the CLAUDE.md exception).
- **Accessibility:**
  - Every new visible state goes in `a11y-states` and is scanned in both palettes.
  - The toolbar is an ARIA toolbar.
  - The suggestions follow the combobox pattern.
- **Migrations:**
  - `content` migration version 3 adds the event fields, guarded on `pragma_table_info`.
  - `tasks` migration version 7 adds the attachment size setting, guarded the same way.
- **Upload size:** the server's request limit is `max-request-size` in `wt_config.template.xml`, currently 51200 KB (50 MB). It is the ceiling for the attachment size setting.

## Approaches

**Chosen: our own browser scripts for the toolbar and suggestions,** with the server marking which fields get them. Typing stays instant, and the per-field preview asks the server through a `JSignal`.

Rejected:
- **Toolbar buttons handled on the server:** every press would make a round trip, and the server cannot see or move the text cursor.
- **An off-the-shelf editor library:** the user ruled it out, and it would bring a second Markdown renderer.

## Decided

### 1. Events

**Stored fields.** `event` gains `all_day` (bool), `has_end_time` (bool) and `has_end_date` (bool), in content migration version 3.

**Old rows and old JSON.** These are existing rows, and the event JSON in drafts, unsaved copies, History snapshots and old exports. The flags are worked out from the stored values, never defaulted to false (builder check; my call):
- `has_end_date` when `ends_at` is valid and falls on a later day than `starts_at`;
- `has_end_time` when `ends_at` is valid;
- `all_day` false.

One function does this, and the migration and every JSON reader use it.
- `starts_at` holds the start date, and also the start time unless all day.
- `ends_at` holds whichever end parts are set.
- `--export-content` and the seed loader carry the new fields. A missing key is worked out as above.

**The editor.** The event editor's Starts / Ends text fields are replaced by:

```
Date        [ date picker ]                      required
[x] All day                                      unticked shows the time fields
Starts at   [ time picker ]                      required unless all day
[ ] Has an end time                              ticked shows "Ends at"; unticked clears it
Ends at     [ time picker ]
[ ] Ends on a later day                          ticked shows "End date"; unticked clears it
End date    [ date picker ]                      must be after the start date
```

- The pickers are native `<input type="date">` and `<input type="time">`.
- With JavaScript, unticking a box hides its field and clears it.
- Without JavaScript, every field shows, and an unticked box means its field is ignored when saving.
- With JavaScript, "Starts at" is marked `aria-required` while All day is unticked (`part_toggle.js`, `data-part-requires`); without, it is never marked, since every field shows and the refusal names the field (editors leftovers).
- A refusal names its field. The checks are: an end date before or on the start date with "Ends on a later day" ticked; an end time before the start time on a single-day event; an unparseable value.
- The admin Events list shows the stored values in the editor's input formats, with "all day" where an all-day event has no time; a timed event's later end day with no end time is the date alone.

**The public schedule.** Upcoming Events and the season schedule show each event's date and time:

```
Sat, Mar 14 · 9:00 am – 3:00 pm
Sat, Mar 14 · from 6:00 pm
Sat, Mar 14                                         (all day)
Fri, Apr 3 – Sun, Apr 5                             (all day, several days)
Fri, Apr 3, 4:00 pm – Sun, Apr 5, 2:00 pm
```

- The format comes from `display::` in the visitor's date order and clock.
- A `<time datetime>` carries the ISO value.

**When an event ends:**
- at its end time if it has one;
- at the end of its last day if it is all day, or has an end date and no end time;
- at the end of its start day if it has only a start time.

**Where it shows, by the time the page is drawn:**
- an event not yet started is in "Upcoming";
- a started, not-ended event is in **"Happening now"**, a section above Upcoming that is omitted when empty;
- an ended event is in neither, and stays in the season schedule.

**Headings.** When "Happening now" shows, both lists get a visible heading: "Happening now", and "Coming up" above the rest. So no started event sits under an "upcoming" heading. With nothing happening now, the upcoming list keeps today's heading rule (none when it would repeat the page title). The page's own title ("Upcoming Events") is the team's content, editable in the admin. "Happening now" appears only where an `upcoming` section is, not on the season schedule (builder check; my call).

"Now" is the team's zone (`attendance::team_zone()`) wall-clock time, compared with the stored wall-clock times.

### 2. The formatting toolbar, link popup and per-field preview

**Which fields.**
- Robot description, specifications and awards.
- Page section bodies.
- Task descriptions.
- Comments, both posting and editing.
- The archive reason.

Each field is marked by the server, for example `data-md-editor`. It gets a toolbar and a Write / Preview pair, both built on the full render.

**The buttons.** Bold, Italic, Link, Heading, Bulleted list, Numbered list, Quote and Code, in a `role="toolbar"`. Arrow keys move between buttons, Tab leaves the toolbar, and each button has a visible name or tooltip.
- Bold, Italic and Code wrap the selection, or insert the markers with the cursor between them. Italic's marker is `*`, never `_`, so it works inside a word (editors leftovers).
- Heading, the lists and Quote toggle their marker at the start of each selected line.
- Heading inserts `### `, a third-level heading, so it never outranks a page's own title or section headings. Pressing it again removes it. The renderer is unchanged (builder check; my call).
- Shortcuts: Ctrl+B, Ctrl+I and Ctrl+K.
- Every insertion goes through the browser's own editing (`execCommand('insertText')` or `setRangeText` with an input event), so Ctrl+Z undoes it and the form's dirty tracking sees it.

**The link popup.** `#link-dialog` is built once on every page by `site_shell`, like `#leave-dialog`, and opened by the script.
- **Fields:** Text, filled from the selection, and Address.
- **Focus:** on whichever field is empty.
- **Address check:** it must be `https://`, `http://`, `mailto:`, or a path on this site starting `/`. Otherwise the popup shows "Enter a web address (https://…), an email (mailto:…) or a page on this site (/…)." This helps the person; the server's renderer remains the security boundary.
- **Insert:** places `[text](address)` over the selection or at the cursor. Empty text uses the address. Focus returns to the field after the link.
- **Closing:** Cancel, Escape and outside clicks follow `dialog.js`, including "Discard what you've entered?" when typed in. Closed without inserting, the focus goes back to the field the popup was opened from (editors leftovers).

**The per-field preview.**
- **Write** is the text box. **Preview** shows that field's rendering by the server: the same `ui::render_markdown` with the site's link marking. It is fetched through one `JSignal` each time Preview is selected.
- An empty field previews as "Nothing to preview."
- Without JavaScript, a "Preview" button under the field renders it below on a press.
- The task page's existing Write / Preview tabs are replaced by this shared widget, not kept as a second copy.

### 3. @mention suggestions

**Where.** The comment box, comment editing and the archive reason. These are the places a mention reaches someone.

**Edits notify newly added names (the user's decision).** Today `task_db::edit_comment` resolves no mentions. It now parses the edited body against the same roster, `parse_mentions` with the editor (the actor) excluded, so a coach can mention the comment's author.
- Every account mentioned in the new body but not in the comment's stored mentions is added to its mentions (`task_mention` rows).
- Each such account is sent a "mentioned" notification, in the edit's own transaction.
- Names already mentioned are not notified again.
- A name removed by the edit keeps its notification and its mention row, so history is not rewritten.
- The "Mentioned:" line shows the comment's mentions after the edit.
- Each such account starts watching the task, as a post's mentions do (`engage_watch`, after the edit's commit, overturning a stored unwatch); a name the comment already had engages nothing (editors leftovers).

**The author is told of someone else's edit (the user's decision).** When a comment is edited by anyone but its author, the author gets a `comment_edited` notification, "edited your comment" (bell, `/notifications`, and the digest), in the edit's transaction, with the comment event's id as its `event_id` so each edit is its own row. Not when the author edits their own comment, and not when the author no longer holds `use_task_board`. At most one row per person per event, the most specific kind winning: for an edit, `comment_edited`, then `mentioned` (an edit writes no ordinary watcher row). The post and a later edit are separate events, so a watcher who was watching at the post and is newly named by an edit holds a "commented" row and a "mentioned" one. An edit that changes nothing writes no event and tells nobody.

**The author is told of someone else's deletion (leftovers, Task 1).** When a comment is deleted by anyone but its author, the author gets a `comment_deleted` notification, "deleted your comment" (bell, `/notifications` and the digest), in the delete's transaction with the deletion event's id as its `event_id`. It carries no part of the comment's text and links to the task. Not when the author deletes their own comment, and not when the author no longer holds `use_task_board` (the caller's fresh `board_roster`, passed to `task_db::delete_comment`). A delete writes no watcher row, so this is the event's only row for the author.

**When it opens.** The list opens whenever the cursor is inside an "@ word": an `@` at the start of the text or after whitespace or punctuation, but not after a letter or digit (so `sam@example.com` never counts). **The query runs from the `@` to the end of the word it starts, wherever the cursor is in it** (less punctuation at its end), not only up to the cursor, so an `@` typed before an existing "Alex Smith" asks for "Alex". This happens whether the person typed the `@`, inserted it before existing text, or moved the cursor back into the word.

**Matching.** Case-insensitive. A name matches when the query starts any word of it, or starts the name with its spaces removed (`@alexst` finds "Alex Steele"). Best first: a match at the name's start, then the shortest name, then alphabetical. At most 8 names are shown.

**Choosing.**
- Arrow keys, Enter, or a click or tap. **Tab chooses only when the query is not empty**; with nothing typed after the `@`, Tab closes the list and moves on.
- **A choice replaces only the matching span**: the `@` and the longest text after it that case-insensitively matches the start of the chosen name (its spaces skippable), cut back to a word boundary and never further. Trailing punctuation and other text stay: "@Al." becomes "@Alex Smith.", and "@Alex Smithers" chosen as "Alex Smith" becomes "@Alex Smith Smithers" (the longer word kept whole, never cut to "ers").
- **When the query found the name by a later word, the typed query word is replaced**: "@Smi" chosen as "Alex Smith" becomes "@Alex Smith ".
- The name is followed by a space unless whitespace or punctuation already follows; that boundary keeps a chosen "Alex Smith" from reading as "Alex Smithers" to `parse_mentions`, which stays the authority at write time.
- Escape, or a choice, closes the list until the cursor leaves that word.

**Who is listed.** Board members' display names, from the same source as the assignee picker (`list_users_with_capability(use_task_board)`), minus the viewer. The list is sent with the page, and no usernames are included.

**Accessibility.** The list is a `listbox`. **The field keeps its own textbox role**: it carries `aria-autocomplete="list"`, and `aria-controls` and `aria-activedescendant` while the list is open, and a polite live region says how many names are listed. It has no `role="combobox"` and no `aria-expanded`, because axe refuses both on a `<textarea>` (`aria-allowed-role`, `aria-allowed-attr`) and the zero-exclusion axe gate is binding; the polite count stands in for the expanded state.

**Without JavaScript.** There is no list; typing a name still mentions as today.

**Working with the toolbar.** The toolbar and the suggestions share the box without conflict. A suggestion's Enter is consumed only while its list is open.

### 4. Task attachments

**Images** are accepted and handled exactly as the site's image uploads are:
- JPEG, PNG, WebP and SVG;
- up to 40 MB received;
- rasters shrunk (`media::shrink_image`) and stored at no more than 8 MB;
- every camera detail stripped;
- SVGs rebuilt by `media::clean_svg`.

They go through the same functions, never copies. What an SVG lost to the cleaner is said in the upload's success message, as the site's uploads say it.

**Alt text** stays optional on attachments, as today. "Handled the same way" covers formats, size, shrinking and cleaning, not the site's alt-text rule (builder check; my call).

**Non-image files.** The allow-list is unchanged (`step`, `stl`, `f3d`, `pdf`, `csv`, `txt`). Files are stored as they are, up to the Board setting below.

**The Board setting.** "Largest task attachment (MB)" goes in Board settings: `task_settings.max_attachment_mb`, tasks migration version 7, default 40.
- It may be set from 1 to the server's ceiling: `max-request-size` less a margin for the request's other parts, computed once at startup and shown beside the field.
- It is checked again at each upload.
- A refusal says "This file is larger than the board's limit of N MB."
- A file over `max-request-size`, which Wt refuses before the board's limit is asked (its `fileTooLarge` carries a size and no name, so an image cannot be told from another file), says the server's limit instead: "That file is larger than the server accepts (N MB). Nothing was attached." (editors leftovers). The sentence is one, `media::server_refused_sentence` (`src/media/request_limit.hpp`), built from the running server's `max-request-size`: whole MB rounded down, or KB from 1 KB, or bytes below that ("1 byte", "512 bytes"). The three admin screens (`/admin/media`'s upload form, the picker's Add tab and the Photos tab) say "Nothing was uploaded." in place of "attached".
- The README says how to raise the ceiling (`max-request-size` and the Caddy body limit, if any).
- The attachment form's help text states the current limits.

## Left to the builder

- The scripts' file names and how they share the "is the dialog open" state with `dialog.js` and `form_dirty.js`.
- The toolbar's icons, adding them to `icons.hpp` from Lucide pinned as the others are.
- The exact margin subtracted from `max-request-size`.
- The ids, following the patterns in CLAUDE.md.
