# Admin polish: the inbox, the Manage popup, Save buttons, replying by email

The rest of the partner's request from 2026-12-01 that drafts (sub-project 14 Part A) did not cover.
A small change set: four independent fixes on one branch. Approved in conversation on 2026-12-02.

## Why

Each fix is something the partner saw while using the admin area:

- In the inbox, handled messages look exactly like unhandled ones when shown.
- Switching between "unhandled only" and "handled too" jumps to the top of the page, which the
  admin tabs no longer do.
- The Manage popup's buttons land in different places depending on what the account holds.
- Only the page editor knows when there is nothing to save.
- A coach answering a contact message has to copy the address by hand.

## Approaches

- **Replying.** We considered four options:
  - copying the address by hand, which is what exists today;
  - a mailto link that opens the coach's own mail app (chosen);
  - replying from the site through the outbox, with a stored reply;
  - two-way threads through inbound mail.

  The mailto link needs no mail setup, and the conversation lives where coaches already answer
  mail. Replying from the site is recorded in `docs/future-work.md` as the next step if the team
  wants a shared record of who answered. Two-way threads are rejected: they need new
  infrastructure and spam handling for little gain.
- **Save buttons.** We considered a server-side "has changed" comparison per editor, but chose
  `resources/js/form_dirty.js`, which the page editor already uses. Its markup (`data-dirty-form`,
  `data-dirty-for`) carries into Part B's draft bar unchanged.
- **The Manage popup.** We considered fixed button widths, but chose a three-column grid
  (label, value, action), because only the grid aligns the field rows and the permission rows
  alike.

## Decided

### 1. Inbox list (`src/admin/inbox_view.cpp`)

- **Status tags.** A handled row carries `.inbox-row-handled`: its text is `text-muted` and its
  Status is a grey "Handled" tag. An unhandled row has normal text and a filled "Unhandled" tag.
  - The word stays in both, so color never carries the meaning alone.
  - Each new color on a fill is a contrast pair, in both palettes (CLAUDE.md, `_variables.scss`).
- **No jump to the top.** The view toggle ("Show handled messages too" / "Show only unhandled
  messages") goes through `ui::in_session(anchor, path, "inbox-view-toggle")`, so switching keeps
  the scroll. Without JavaScript it is still a page link.

### 2. The Manage popup (`src/admin/account_manage.cpp`, `_admin.scss`)

- **Layout.** Every control row sits on one grid with three columns:
  - a label;
  - the current value, or the field;
  - a single action button.

  The rows are role, attendance number, attendance editing, drafting content and uploading photos.
  With `display: contents` on each row, every button sits in the same column.
- **The permission rows** sit under an `h3` "Permissions". Each has:
  - a label (Attendance editing / Drafting content / Uploading photos);
  - a value (Yes / No, or "Included with drafting" with no button);
  - the button "Allow" or "Remove".
- **Accessible names.** Each button keeps its full name ("Allow attendance editing", etc.) as the
  accessible name. The short word is visible and the rest is a `.visually-hidden` span, built
  through `ui::add_button`. Tests that find these buttons by role and name keep passing.
- **What is unchanged.** Rows the viewer cannot change are still left out. The ids stay the same:
  `content-drafter-<id>`, `photo-uploader-<id>`, `attendance-editor-<id>`, `apply-role-<id>`,
  `attendance-number-save-<id>`, and the `-state-` ids on the values.
- **Narrow screens.** Below 48rem each row stacks: label, value, button.

### 3. Save buttons that know there is nothing to save

Each form below gets `data-dirty-form` and an id. Its Save button gets:

- `data-dirty-for`;
- `data-clean-disabled="1"`;
- `data-dirty-label` (its own label);
- `data-clean-label`, which is "Saved ✓" straight after a successful save and its own label
  otherwise.

A successful save calls `window.ntrFormDirty.clean(id)`. A change the browser does not type, such
as an image picked in a popup, calls `.mark(id)`. These forms:

- **Admin editors:** robots, sponsors, events, each staff and alumni row on People, and each image
  and album-item row on Media.
- **Tasks:** the task page's save bar (`task_editor`), Board settings' "Save permissions" and the
  type form, and a comment's "Save edit".
- **Accounts:** the Manage popup's attendance number.

They also get `form_dirty.js`'s leave-page question. That is new behavior on those screens, and
intended. Without JavaScript nothing changes: the button is enabled with its plain label.

Not in scope:

- **Controls that save as they change** (My account's cards, the notification checkbox). These
  have no Save to disable.
- **The Status select on the task page**, which moves at once.

### 4. Reply by email (`inbox_view.cpp` detail screen)

**The link.** A "Reply by email" link, styled as a secondary button, sits in the message's
actions beside "Mark as handled". Its href is built by a pure function in `src/contact/`,
`contact::reply_mailto(email, subject, body)`. It encodes RFC 6068 percent-encoding, with every
octet outside unreserved and `@` encoded in the address, so a hostile address cannot add `?cc=`
or `&bcc=`. The link fills in:

- `to` = the sender's address;
- `subject` = "Re: " + the subject, or "Re: your message" when the subject is empty;
- `body` = an empty line, then "On <received, display date>, <name> wrote:", then the message
  quoted line by line with "> ".

**The quote's length.** The quoted message is cut to 1,500 characters on a UTF-8 boundary, with
"> […]" closing it. Some mail apps refuse very long mailto URLs.

**What it is not:**

- It is not marked as an external link: `mailto:` is not external under `links::is_external`.
- It does not mark the message handled, because the site cannot know whether anything was sent.
- It is not offered when the stored address is empty.

## Left to the builder

- The exact grid CSS and tag styling, within the roles and contrast gate.
- How a multi-row editor (People, Media) names its per-row form ids.
- Tests:
  - unit tests for `reply_mailto` (encoding, injection, empty subject, truncation);
  - e2e for each item;
  - an `a11y-states` entry for a handled row and for the Manage grid with each permission row
    shown.
