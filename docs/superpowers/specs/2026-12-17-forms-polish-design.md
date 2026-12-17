# Forms polish: action buttons, help buttons, the claim link and terminals

The partner's list of 2026-12-17, with the two sweeps' choices they approved ("Yes and yes").

## Why

Forms on the site place their buttons nine different ways, help text is sometimes a "?" and sometimes a
paragraph for the same kind of thing, and a few screens look broken (the claim link running past its box).
The site should feel like one product: the same kind of action in the same place everywhere.

## 1. One rule for action buttons

Approved scheme: **the act is last, the row is aligned right**, matching the "are you sure?" popups, whose
safe button already comes first.

```
Form or popup:   [Delete…]                    [Cancel] [Save]
Question:                          [Keep it] [Delete account]
After a result:  [Create another account]  [Manage this account]
```

- **Saving a form** (popup or page): one actions row at the form's end, aligned right; Cancel / Back
  (secondary) first, the act (primary) last. A lone Save is also aligned right.
- **A question** (`ui::confirm_popup`, `add_inline_confirmation`, the dialog's discard question,
  `add_scripted_question`, the drafted editors' confirm panel): order unchanged (safe first and focused,
  action second); the row aligned right.
- **A destructive button that is not a question's answer**, in a form's row (People's Delete…, the album photo
  popup's Remove from album, the media review popups' Delete file / Remove image, the media library image
  popup's Delete…): at the far left of the same row, apart from the rest.
- **What-next links after a result** ("Create another account", "Manage this account"): aligned left, with a
  gap between them.
- **Per-row buttons in tables and in Manage's rows**: placement unchanged; one size per row (no small next to
  regular in the same row).
- **The two sticky bars** (drafted editors' `.editor-bar`, the task page's `.task-save-bar`): status left,
  buttons right, and inside the button group the destructive ones (Discard my changes…, Discard draft…) at its
  left end, the act last. The task bar already puts Save last; it gets its status on the left.
- **Archive task**'s question: its action ("Archive task") becomes primary, Cancel first.
- **Phones**: the row stays right-aligned and wraps; nothing special per form (the editor bar's own phone
  layout may stay as long as its order follows the rule).
- Filters and toolbars (Show, Apply, Search, "+ New task", "+ Add an image") are not form actions and are out of
  scope.

One shared container is the rule, not a dozen identical wrappers: `ui::add_form_actions(parent)` (a new
Shared utility) returns the row (class `form-actions`, right-aligned flex, wrap, gap), with a `start` slot for
the far-left destructive button. The existing wrappers (`.name-form-actions`, `.change-password-actions`,
`.archive-form-actions`, `.documents-form-actions`, `.type-form-actions`, `.confirm-actions`,
`.review-actions`, `.correct-void-actions`, `.correct-add-actions`, `.new-task-actions`, `.settings-card-foot`,
the action rows using `.admin-actions`, `.person-actions`) move onto it, keeping an id or hook class only where a
test or a layout rule needs one. Forms with no wrapper (Create account, Register terminal, Upload, Set password,
Sign in, Send message, Email me a link, Add attachment, Post comment) get it. The md_editor link popup stops
borrowing `.confirm-actions`. A test (like `test_button_system.mjs`) fails when a primary button that ends a
form is drawn before a secondary one in the same `form-actions` row, so the rule cannot drift back.

## 2. Help text into "?" buttons

Moved to `ui::add_help_button` / `ui::add_field_help` (the words stay in the field's `aria-describedby`
through `<field_id>-help-text`):

- Manage: "The student's 6-digit school ID." (Attendance number).
- Task page Description: the Markdown line.
- Board settings type color: "Like #5b7fd6."
- Documents form File: the types and size limit.
- Album editor Image key: "Type the key of an image…" (both variants).
- Image placement popup (`placement_form.cpp`): Alt text and Credit, as every other place's fields have.
- Page editor image key: the duplicate paragraph is removed (the "?" already says it), and the stale
  `aria-describedby` entry with it.
- Robot editor Slug: the address and gallery explanation move into the "?"; "Lowercase letters, digits and
  hyphens only." stays visible.

Kept visible, unchanged: the display name rule, "At least 8 characters", "Posted as a comment on the task.",
the server's attachment limit, "Files are shared exactly as uploaded…", the review-comment privacy note, the
backups note, "through the end of that day", every "ask a coach" line, "Screen readers skip this image here."
and Board settings' permission switch descriptions.

## 3. Accounts

- **Enter in the Create account form creates the account** (Username and Display name; the same press as
  Create account, so a refusal behaves the same). Without JavaScript the form posts as today.
- **The claim link's box is the scroll box**: the border and fill belong to the scrolling region, so the link
  text scrolls inside a box that fits the column, and Copy sits to its right on the same line (the status
  still wraps below). In Manage and after Create account alike (`add_claim_link`), at 1280 and 390 px.
- **The QR code and its caption are centered.**
- **"Create another account" and "Manage this account"** are spaced (§1's what-next row).
- **Manage's Attendance number**: the hint becomes a "?" beside the label (§2), and the label, the field and
  Save number line up on one row (centered vertically) on a wide screen.

## 4. Registering a terminal is a popup

On `/attendance/terminals`, "Register terminal" (`#terminal-register-open`) opens `#terminal-dialog`, a
`ui::modal_dialog` built in the screen's constructor: the Name field and Cancel / Register (§1). A refusal
stays in the popup with the typing kept. On success the popup's contents become the key: "The key for
<name>", the words about it being shown once, the key (`#terminal-key`) with a Copy button
(`resources/js/copy_link.js`, as the claim link), and Done. The key is never in the page outside that popup,
and closing the popup (Done, Close, Escape, outside click) empties it, so nothing holds the key afterwards; the
new row is in the table behind it at once. Closing while the key is shown asks nothing (it has been shown; the
words say so). Without JavaScript the current in-page form and key panel stay as they are.

## Out of scope

Checklists on tasks (being discussed separately). Toolbars and filters. Table row actions beyond sizes.
