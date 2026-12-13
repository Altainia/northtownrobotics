# Switches, the centered strip, My account's rows, and Edit landing on the spot

Date: 2026-12-12. Status: approved in conversation (the mockups in `.superpowers/brainstorm/`, choices
recorded below).

## Why

The partner's test drive turned up places that look dated or make people hunt:

- On/off choices are a mix of checkboxes and "Yes / No" plus an Allow or Remove button. A switch shows
  the state and changes it in one control, takes less room, and is what people expect from today's
  interfaces.
- A Strip gallery shows its photos side by side with Previous and Next together underneath; nothing says
  which photo is "the" one, and the buttons' positions say nothing about direction.
- My account's Signing in card reads as a list of sentences with long buttons ("Change name…",
  "Change password…", "Unlink Google…") wherever they fall; Dates and times' two menus do not line up.
- A Needs attention list's Edit opens the editor at its top, and the person has to find the field;
  "Used in" already lands on the spot and highlights it.

## Goals

1. **A switch control** (`ui::form_switch`), used for every on/off choice in the site's forms and
   settings, in the look the partner chose (mockup B): a track with a knob that slides right when on,
   the knob carrying ✓ when on and ✕ when off, so the state never depends on color alone.
2. **The Strip gallery centered** (mockup B): the current photo in the middle; its neighbours whole but
   dimmed and a little smaller, brightening as they slide to the middle; Previous and Next as icon
   buttons over the strip's left and right edges.
3. **My account's Signing in card as a grid** of label, value and buttons, so every Change lines up;
   on a narrow screen the buttons wrap under the value, still lined up. **Dates and times** uses the same
   grid, each menu beside its label.
4. **Edit on a Needs attention list lands on the spot**, as Used in does: the editor opens scrolled to
   the field or place at fault, highlighted, a closed section opened.

## Non-goals and anti-goals

- **No "Create password" in My account.** A Google-only member still gains a password only through a
  coach's claim link (`docs/known-issues.md`, "A Google-only member gains a password only through a
  coach"; the partner confirmed again on 2026-12-12). Remove password is still offered only while Google
  is linked and on, so nobody removes their last way in.
- **Not a switch:** a choice inside a confirmation question ("Also delete their previous photo", "Also
  delete the photo you replaced before saving", "Also delete their photo") stays a checkbox. It is a
  choice about the action being confirmed, not a setting, and a switch there would read as acting on its
  own.
- No change to what any control means, saves or refuses; this is presentation and placement, plus the
  anchors for item 4.
- Never a switch that only works with JavaScript: without scripts every switch is still a form control
  posted with its form (or with a Save beside it where it saves on its own with scripts).

## The switch

**What it is.** `ui::form_switch` (`src/widgets/form_switch.{hpp,cpp}`, a new shared utility): a
`ui::form_checkbox` (so a post without JavaScript reads "nothing posted" as off; the hazard in
CLAUDE.md) whose `<input type="checkbox">` carries `role="switch"`, drawn as the switch by the
stylesheet (`_switch.scss`: `appearance: none` on the input, the track and knob from the input and a
`::before`, the ✓ / ✕ as the knob's content or a mask; colors from roles with contrast pairs in both
palettes, the knob's mark measured against the knob). A screen reader hears "<label>, switch, on/off".
The label is a `<label for>` beside it, as the place fields' Decorative box already is (never a
`WCheckBox` given text). Focus ring as every control. Disabled: dimmed, with its reason as text beside it
where there is one ("Included with drafting").

**Where it replaces a checkbox in a form** (saved with the form's Save or Submit, counted as a change
by `form_dirty.js` / `dialog.js` exactly as the box was):

- the event editor's All day, Has an end time, Ends on a later day (`part_toggle.js` keeps reading
  `:checked`; the CSS `:has(:checked)` rules keep working on the input);
- every place's "Decorative only" (`add_decorative_box`, the picker's placement step, the album photo
  popup and its no-JavaScript page);
- the documents form's "Who can open it" five roles and Everyone (`document_form.js` unchanged in what
  it does);
- Board settings' permission toggles (`settings_view.cpp`, saved by "Save permissions").

**Where it saves the moment it changes** (with scripts; without, the existing Save beside it posts it,
as today):

- My account's Task board notifications (`members_section.cpp`, the assigned and created boxes);
- `/notifications`' "Show read notifications".

**Where it replaces "Yes / No" plus Allow / Remove** (with scripts it saves when flipped; **without
scripts the row keeps today's Yes / No and Allow / Remove button**, posting as now, so no new post path is
added: the switch is built for a scripted visitor and the pair for one without, as `ui::scripted_slot`
does, never both on the page; *my call*):

- Manage's Permissions block: attendance editing, drafting site content, uploading photos (on and
  disabled with "Included with drafting" while drafting is on), changing their own name, creating,
  assigning and archiving tasks. The row's label is the switch's name ("Uploading photos"); the button
  pair without scripts keeps its full names ("Allow uploading photos"). Uploading photos while drafting is
  on shows the switch **on and disabled**, with "Included with drafting" beside it; flipping drafting
  redraws the Permissions block (as a new container, the Wt constraint), so the uploading row follows.
- A person on `/admin/media/people`: "On the site" in place of the Publish / Unpublish button, where that
  button is today (the person's popup and their no-JavaScript page, `people_editor.cpp`). The card itself
  keeps its "Not on site" label and gets no switch: the card is a button or link and a drag handle, and a
  control inside it would be nested-interactive. *(My call.)*

**Behaviour of a switch that saves on its own.** Flipping it re-checks the sign-in and the permission
at the press, as the buttons did (`ui::actor_check`, `admin::refresh_actor`); a refusal puts the switch
back where it was and says why in the screen's status region (`status_region::report`), focus staying
on the switch. A success says what it said before: Manage's permissions and On the site announce as their
buttons did; My account's notification switches and "Show read notifications" stay silent, as their boxes
are today. The `auth_event` and History rows written are unchanged. The input keeps every attribute the
box had (`data-part-clears`, `data-part-requires`, `aria-describedby`), so `part_toggle.js`,
`document_form.js` and the `:has(:checked)` rules work unchanged; a box that today is a `form_checkbox`
given its text (the event editor's three, the documents' roles) gets a `<label for>` beside it instead.

**Kept a checkbox** (not settings): the photo questions' boxes (above); the assignee picker's
no-JavaScript list of people (a list to pick several from, where checkboxes are the expected control).
*(The assignee list is my call: the partner said "all", but it is a pick-list, not an on/off setting.)*

## The centered Strip gallery

- The track keeps scroll snap, now `scroll-snap-align: center`, with padding at each end so the first
  and last photo can reach the middle.
- `gallery_strip.js` marks the photo nearest the middle with `.is-current` (an `IntersectionObserver`,
  or the scroll position, as it already reads for the buttons' ends). The stylesheet draws the others at
  reduced opacity and a slightly smaller scale (`opacity` about 0.4, `scale` about 0.9), with a short
  transition; under `prefers-reduced-motion` the change has no transition. A dimmed photo is still a
  photo: same alt text, same caption, reachable and announced.
- Previous and Next become round icon buttons over the strip's left and right edges, vertically
  centered (`ui::add_icon_button` in place of today's small secondary `ui::add_button`; new `chevron_left` /
  `chevron_right` entries in `ui::icon` copied from Lucide 0.460.0, with `tests/test_icons.cpp`'s check).
  Their accessible names stay what they are today (`gallery.cpp`: "Previous" / "Next" and the hidden
  " photo in <section name>"), so two strips on a page stay told apart; the tooltip says "Previous photo"
  / "Next photo". `aria-disabled` at an end, as now. They move one photo and center it.
- Without scripts: no arrows (as now), no dimming (nothing marks a current photo), the strip scrolls and
  snaps.
- The track's region name, its tab stop and the rule that drops them when nothing scrolls are unchanged.
- Grid and Automatic displays are unchanged.

## My account

**Signing in** is one grid, three columns (a restructure, not a restyle: today `sign_in_methods.cpp`
writes each way in as one sentence, "Password: set"): the label (Display name, Password, Google), the value, the
buttons. Below 48rem (or when the card is narrow) the buttons move to a row of their own under the
value, in the value's column, so they still line up with each other. Buttons in a row have a gap
between them.

- Display name: the name; **"Change"** (was "Change name…"; `#change-name-open` keeps its id), or the
  existing "Your name can be changed by a coach." in the value's place without `change_own_name`.
- Password: "Set" or, Google-only, the existing note that a coach can send a new link; **"Change"** (was
  "Change password…") while a password is set, and **"Remove"** (was "Remove password") only while
  `offer.remove_password()`.
- Google (shown as today, `offer.google_row()`): "Linked to <address>" or "Not linked"; **"Link"** (was
  "Link Google account"), or **"Remove"** (was "Unlink Google").
- The short words keep their full names for a screen reader through `ui::set_button_label` ("Change"
  + hidden " display name", "Change" + " password", "Remove" + " password", "Remove" + " Google sign-in"),
  so two "Change" buttons are never ambiguous. The popups' titles and questions are unchanged ("Unlink
  Google?" may become "Remove Google sign-in?" to match; the builder's call, recorded).
- The no-JavaScript links (`/account/name`, `/account/password`, `/account/google/link`,
  `/account/google/unlink`, `/account/password/remove`) are drawn as the same short words in the same
  places.

**Dates and times**: the same two-column grid (label, control): Clock and Date order, each `<select>` beside
its label, the two selects the same width on a wide screen; on a phone the select takes the value
column's width.

## Edit lands on the spot

Every Edit link on a Needs attention page that opens an editor (Needs input, Missing descriptions, and
any other worklist row whose Edit names a place in an editor) links to `<editor>#<anchor>`, and
`scroll_to_use.js` scrolls there, opens a closed section, and highlights it as Used in does
(`editor_anchors.hpp`'s spellings; `.use-highlight`). This retires the rule "worklist Edit links stay
anchorless" (CLAUDE.md's people-cards paragraph); update it.

- **Missing descriptions** and the image worklists: the place's anchor, which already exists
  (`section_anchor`, `robot_hero_anchor`, `sponsor_logo_anchor`, `person_card_anchor`, an album photo's
  gallery).
- **Needs input**: lands on the **place**, not the field (the partner asked for "the section needing
  editing"; *my call* to stop there): `needs_input_hit` gains an anchor, the section's
  (`section_anchor`, which opens it) for a marker in a page section, a new `page_details_anchor` for a
  marker in a page's details, and the editor's top (no anchor) for a robot, sponsor or event, whose editor
  is one short form. A marker in a draft names the draft's section the same way (a draft-only section is
  `section-new-<n>`). Both list builders in `worklist_pages.cpp` (the Edit links at about lines 71 and 119)
  use the anchor.
- An anchor that is not on the page (the field went since the list was read) lands at the editor's top,
  as today.

## Constraints

- Wt 4.15: no `<dialog>`, `<details>` or `<del>` created in an Ajax update; a rebuilt container that
  holds switches is drawn as a new container.
- Every switch goes through `ui::form_switch`; `tests/js/test_button_system.mjs`'s idea extended: a
  bare `form_checkbox` outside `form_switch` and the photo questions / assignee list is a test failure
  (the builder decides the gate's shape and records it).
- Colors are roles with contrast pairs in both palettes (`_variables.scss`, `$contrast-pairs`,
  `test_contrast.mjs`); the knob's ✓ / ✕ and the track's edge in both states are measured (3:1 for a UI
  part).
- The axe sweeps: every changed screen is already swept; add `a11y-states` entries for a state only a
  press reaches (a switch refused and put back, the strip after Next).
- American spelling in copy.

## Approaches considered

1. **A native checkbox drawn as a switch** (chosen). Keeps one form-posting path (the `form_checkbox` fix
   for unticking without scripts), keyboard and screen-reader behaviour for free, and every existing
   dirty-form and part-toggle rule.
2. A `<button role="switch" aria-checked>` that flips itself. Needs a second way to post its state in a
   form without scripts, which is how the "cannot untick without JavaScript" bug happened before.
3. Switches only where a change saves at once, checkboxes kept in forms (the platform guidelines'
   advice). Proposed, and the partner chose switches in forms too.

For the strip: a fade over the edges (mockup A) and arrows outside the strip (C) were shown; the partner
chose dimmed, smaller neighbours with the arrows over the edges (B).

## Left to the builder

The exact sizes, opacity and transition length; the no-JavaScript shape of the Permissions and On the
site switches (above); the gate's form; the Google popup's wording; which worklists beyond Needs input
and Missing descriptions have an Edit that names a place. Record each choice in the plan or ledger.
