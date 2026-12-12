# Help buttons, photo questions, and sections as an accordion

Date: 2026-12-11. Status: approved 2026-12-11.

Three changes the partner asked for after test-driving people as cards. The three leftover findings from the
people-cards review are fixed separately (branch `fix/people-review-minors`) and are not part of this design.

## Why

- **Photo questions.** Staff and Alumni rows carry two ticked boxes, "Also delete their previous photo if you
  change it" and "Also delete their photo", on every person's form whether or not they matter. They only matter
  at one moment each: a Save that changes the photo, and a Delete. Asking then is clearer and gets the boxes out
  of the form.
- **Help text.** The page editor's fields (Slug, Navigation order, Meta description, Alt text…) mean little to a
  new coach or a student drafter. Each needs a short explanation on demand. Alt text needs one most, and should
  say what alt text is *for*.
- **Accordion.** A long page's editor is one tall column of every section's fields. The partner wants each
  section as a bar named by its heading, opened to edit that section alone, and dragged to reorder.

## Goals

1. A circled "?" help button after a field's label, showing that field's help on hover, on keyboard focus and on
   a tap, usable on a phone. Every field in the page editor's Page details and Sections gets one. The Accounts
   table's "Set up" column header changes to the same button.
2. On `/admin/media/people`, a Save that changes a person's photo asks whether to delete the previous photo, and
   Delete asks whether to delete the person's photo, each only when the photo is used by nothing else. The two
   boxes leave the person's form.
3. In the page editor, each section is a collapsed bar showing its heading. Several may be open at once, and all
   start closed. Bars can be dragged to reorder, and an open section has First / Move earlier / Move later / Last.
   The Order field goes.

## Non-goals

- Help buttons on other editors' own fields (robots, sponsors, events, tasks). The place fields (Decorative only,
  Alt text, Credit) are one shared builder (`admin::add_place_fields`), so they get their help everywhere they
  appear. That is intended.
- Changing what a delete or a photo change removes. Only where and how the choice is asked changes.
- An accordion for robots', sponsors' or events' editors, which have no sections.

## Anti-goals

- **A help bubble that only a mouse can open.** The "Set up" header's current tooltip shows on hover and on
  keyboard focus, but a phone can neither hover nor focus a `span`. That is the reason it is replaced.
- **A changed default for the photo.** Sub-project 12 decided that a person's photo leaves with them unless
  someone chooses to keep it. The choice inside each question therefore starts ticked.
- **Section fields that stop counting as typing.** Closing a section must never drop or skip what was typed in
  it. The working copy stores every section, open or not.

## 1. The help button

**`ui::add_help_button(parent, field_id, field_name, help)`**, in `src/widgets/icons.hpp`, is the one helper.

What it builds:
- a `<button type="button">` (an icon button through `add_icon_button`'s rules, the new `ui::icon::help`: Lucide
  `circle-help`, pinned like the rest);
- id `<field_id>-help-button`, accessible name "About <field_name>", `aria-expanded` false or true;
- an `aria-hidden` bubble (the existing `.icon-tooltip` look) holding the help text;
- a `.visually-hidden` copy of the text, id `<field_id>-help-text` (`<field_id>-help` is already the id of
  some fields' visible help paragraph). The caller adds that id to the field's
  `aria-describedby`, so a screen reader hears the help with the field and never needs the button.

How it behaves:
- **Hover and keyboard focus** show the bubble, as tooltips do now.
- **A press (a click or a tap)** pins it open (`aria-expanded="true"`), until the button is pressed again, Escape
  is pressed, something outside is pressed, or another help button opens.
- The pin, Escape and outside-press handling all live in `resources/js/tooltip.js`, keyed on
  `data-help-button`. **There is no server round trip:** the text is already in the page, so this is a
  client-only behaviour, delegated from a required script as CLAUDE.md requires (never a `JSlot`).
- **Inside a popup, the bubble closes first.** A pinned bubble is marked `data-closes-first`, the pattern the
  mention list already uses, so the first Escape closes only the bubble and the next closes the popup. A press
  elsewhere inside the popup closes only the bubble. A press on the backdrop follows `dialog.js`'s existing rule
  for a closes-first element. *(My call.)*
- **The bubble is never clipped by a scrolling box.** While it is shown, `tooltip.js` places it with
  `position: fixed` from the button's rectangle, kept inside the viewport. The Accounts table's scroll region,
  and any other, therefore neither clips the bubble nor scrolls because of it. *(My call.)*
- **Without JavaScript**, hover and keyboard focus still show the bubble through CSS, and the described-by text is
  still read.

Where it goes:
- **Page details:** after each label (Slug, Title, Navigation label, Meta description, Navigation order).
- **Sections:** after Type, Heading, Body, the image or album key (the registry's `asset_key_label`), Display,
  and the three place fields (through `add_place_fields`, so everywhere those appear).
- **Accounts:** the "Set up" header becomes the words "Set up" followed by the button. `ui::add_tooltip_text` then
  has no caller and is removed.

Where existing visible help paragraphs (`field-help`) stay:
- the registry's `asset_key_help` under the key field;
- "Describe what this image shows here." under Alt text;
- **Display's** visible paragraph goes: the button's text replaces it. *(My call.)*
- "Screen readers skip this image here." under Decorative only.

The button's text adds to them and does not repeat them.

**Help text** (builder's call on small wording; the substance is fixed):

| Field | Help |
|---|---|
| Slug | The last part of this page's address: northtownrobotics.com/<slug>. Lower-case letters, digits and hyphens. Changing it changes the address, and old links to the page stop working. |
| Title | The page's main heading, and the name shown in the browser tab and in search results. |
| Navigation label | The page's name in the site's menu. Leave it blank to use the title. |
| Meta description | One or two sentences that search engines may show under the page's name in their results. Visitors don't see it on the page. |
| Navigation order | Where the page sits in the site's menu: lower numbers come first. |
| Type | What kind of section this is. The type decides which fields it has and how it looks on the page. |
| Heading | The section's heading on the page. Leave it blank for a section that needs none. It also names the section in this list. |
| Body | The section's text. Use the toolbar for bold, links, lists and headings. |
| Asset key / Album | (the registry's existing help for that type, unchanged) |
| Display | How the gallery's photos are laid out: Automatic picks by how many there are, Grid shows them all, Strip shows one row to scroll through. |
| Decorative only | Tick this when the image is only decoration and tells a visitor nothing (a pattern, a divider). Screen readers then skip it. |
| Alt text | What a blind visitor's screen reader says in place of the image. Write what a sighted visitor gets from seeing it: who or what is in it and why it's here, in a sentence or two. Don't start with "Image of". |
| Credit | Who took or made the image, shown with it on the page. Optional. |

## 2. Photo questions on Staff and Alumni

Both are asked through the screen's existing `ui::confirm_popup` with JavaScript. Without JavaScript they are
asked through `ui::add_inline_confirmation` on the person's own page (`/admin/media/people/staff/<n>` or
`/alumni/<n>`). The choice is a `ui::form_checkbox` built by the question's `details` builder, ticked. A
confirm reads it, and so does a no-JS post: absent means unticked.

**Save, when the photo changes.** Pressing Save on a person whose photo key differs from the saved key asks
first, but only when the saved photo is listed and nothing but this person uses it. That test is today's,
whatever decides whether the "previous photo" box would act (`detach_previous_photo`'s use test). Otherwise Save
saves at once, as now.
- Question: "Save <name>'s changes?"
- Explanation: "Their previous photo, <key>, isn't used anywhere else on the site."
- Choice: "Also delete their previous photo", ticked, with the hint "The previous photo stays in the image list's
  backups until a takedown purges them."
- Buttons: Cancel (safe, first, focused), then Save (primary, not destructive: it saves either way).
- Cancel, Escape and Close save nothing and leave the typing in the form.
- The Save re-runs every check the press runs today, plus the identity check, at the confirm.
- **The whole chain of replaced photos is offered** (approved 2026-12-11).
  - The screen remembers every photo uploaded into the person's photo field since their popup or page was opened.
    A library photo picked or a key typed is never offered: the choice is ticked, and deleting an image someone
    merely tried would lose one that was already wanted. *(My call, 2026-12-11.)*
  - At Save, every such key that is neither the new key nor the saved key, is listed, and is used by nothing gets
    its own ticked choice. For one key: "Also delete the photo you replaced before saving (<key>)". For several,
    one choice: "Also delete the N photos you replaced before saving".
  - The question is asked whenever any choice applies, even when the saved photo stays.
  - Each delete is the existing photo takedown (`detach_person_photo`), in the same save.
  - Uploads abandoned by closing without saving are left to the Unused images list, as today.
- The key named in the question is the `offered_key` the confirm acts on. If someone else's save has changed
  the person's saved photo since, the delete acts on nothing, as it does today. *(My call.)*

**Delete.** The person's existing "are you sure?" question gains the choice "Also delete their photo", ticked,
but only when the person has a photo that is listed and used by nothing else. Otherwise the question is as
today. The rest of the takedown is unchanged: the photo's entry goes in the same save, then its file, then the
backups purge.

**The form loses both boxes**, along with their ids (`*-replace-photo-*`, `*-delete-photo-*`) and their
help paragraph. Unit and e2e tests that tick or untick them move to the question.

## 3. Sections as an accordion

**Each section is a `<details>`** built with `ui::add_disclosure`, because Wt cannot create one in an Ajax update.
- **Wrapper:** `section-<id>` / `section-new-<n>` (the `editor_anchors` spelling, unchanged), class `section-block`.
- **Summary text:**
  - the section's heading as typed, else the type's label followed by " (no heading)";
  - then, visually hidden, ", <type label>, section <n> of <m>".
  
  The summary is the button to open and close it, natively.
- **Contents:** the section's fields as today, minus the Order field and the h4 "Section N — Type".
- **Moves:** a row of First / Move earlier / Move later / Last buttons (`section-<id>-first` and so on), disabled at
  the ends, then Delete section….

**The summary follows the Heading field** as it is typed. A small script updates the summary text from the field
in the browser. With no JavaScript, it updates at the next rebuild.

**Open state.**
- Several may be open. All start closed, except:
  - (a) a section a Used in link lands on (`scroll_to_use.js` opens the `<details>` holding its target before
    scrolling);
  - (b) a newly added section;
  - (c) any section holding a field a refusal marks: Submit's or Publish's checks open it so the marked field can
    take the focus;
  - (d) after a rebuild (a move, an add or delete, a drop), the sections that were open.
- To keep (d), the server keeps the set of open section ids. The browser reports each `toggle` event through a
  `JSignal` (`window.ntrSectionToggle(id, open)`, defined in the editor's constructor and again in
  `enableAjax()`), and each rebuild draws those open.
- Without JavaScript, a press inside a section keeps that section open after the post.

**Reorder.**
- **Dragging a summary bar:** `resources/js/section_drag.js` uses the people and album gesture (mouse or pen after
  6 px; touch long press 450 ms; Escape cancels; an orange bar between bars where it will land). A press that
  became a drag never toggles the section.
- **Reporting a drop:** the script calls `window.ntrSectionDrop(from, to, build)`. The list carries
  `data-section-build`, and a drop from an older build is refused ("This list changed since it was shown. Nothing
  was moved."), the same rule just added to people.
- **The four move buttons** do the same move without dragging, keep the focus on the pressed button (or its
  neighbour at an end), and announce it: "Moved <heading or type> to position 3 of 6."
- **Every move is a store of the working copy.** Order is the list order: the payload's ordinals are written
  1…N from it, so no Order field is needed. Without JavaScript the buttons are posts that store the form first,
  as every press there does.

**Working copy and checks.**
- Nothing about what a draft holds changes. A closed section's fields are still in the form and still stored.
- Submit and Publish refusals that mark a field open its section first.

## Tests

- **Unit:**
  - `add_help_button`'s markup: name, `aria-expanded`, the described-by id, no `title`.
  - The people screen's two questions, each asked only when the photo is otherwise unused:
    - a confirm with the box ticked removes the photo;
    - a confirm with it unticked keeps it;
    - Cancel saves nothing;
    - the no-JS inline form posts with the box absent and keeps the photo.
  - The page editor:
    - summary text (heading, else type);
    - the four moves, with their ends disabled and their announcement;
    - a stale drop refused;
    - the open set kept across a rebuild;
    - a refusal opening its section;
    - the Order field gone, and order taken from the list.
- **e2e:**
  - a `help-button.spec.ts`: hover, focus and tap show the help; Escape and an outside press close it; it works at
    390 px.
  - People: both questions with and without JavaScript.
  - Page editor:
    - drag to reorder (mouse, and a touch long press in `webkit-iphone`);
    - the move buttons;
    - a Used in link opening its section;
    - opening, typing and closing, then reopening the editor, keeps the typing.
  - A helper `openSection(page, id)` for the many existing specs that type into section fields.
  - a11y-states entries: a pinned help bubble, each photo question, an open section, and a section mid-drag on a
    phone.

## Left to the builder

- Exact CSS: the bar's look, open and closed, and the "?" size beside a label.
- Whether `section_drag.js` shares code with `people_drag.js` through `window.ntrAlbumDrag`'s geometry (preferred)
  or adds a list variant there.
- Small wording of the help texts.
