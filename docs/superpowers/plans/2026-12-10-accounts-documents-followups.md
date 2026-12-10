# Accounts and documents follow-ups Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The eight follow-ups of the spec: the claim password twice, a Copy icon on claim links, Create
account's result as text, Manage's steady grid and Change role only for a change, and the documents
form's Add per heading, room, title from the file name and "Everyone".

**Architecture:** Each item lives in the screen that already owns it (`claim_page`, `account_manage`,
`documents_admin`), through the shared helpers `CLAUDE.md` lists (`ui::add_icon_button`, `ui::scripted_slot`,
`ui::add_scroll_region`, `ui::follow_dirty`, `ui::form_checkbox`, `paths`), with browser behaviour in
small scripts loaded by `site_shell`.

**Tech Stack:** C++23, Wt 4.15, Catch2, Playwright, SCSS, plain JS.

**Spec:** `docs/superpowers/specs/2026-12-10-accounts-documents-followups-design.md`

## Global Constraints

- Read `CLAUDE.md` first; its Shared utilities and hazards bind every task (no bare `WCheckBox`, no
  `JSlot`, buttons only through `ui::add_button` / icon helpers, `ui::set_plain_text`, `<dialog>` never
  built in an Ajax update, `ui::page_link` for page links, colours only as roles).
- Words, verbatim: "New password again"; "The new passwords don't match."; "Copy link"; "Copied.";
  "Couldn't copy. Select the link and copy it."; "Created <username> (<display name>), <Role>.";
  "Create another account"; "Manage this account"; "Add a heading, then add documents under it.";
  "Everyone".
- Ids, verbatim: `claim-password-again`, `account-created`, `account-create-another`,
  `account-created-manage`, `documents-add-<heading id>`, `documents-role-everyone`; the Copy button
  `claim-link-copy`, its status `claim-link-copy-status`.
- Icons copied verbatim from lucide-static 0.460.0 (`clipboard`, `clipboard-check`), XHTML not UnsafeXHTML;
  `tests/test_icons.cpp` must cover them.
- American spelling in UI copy. clang-format 21 on changed lines (`git clang-format`). Build with
  `cmake --build build -j8`, never bare `-j`. e2e one spec file at a time while developing.
- Every new control only reached by a click goes in `e2e/specs/a11y-states.spec.ts`'s `states`.

## Review Focus

- A claim with the two passwords different but a weak first password: one refusal per field, the name
  kept, the token unspent.
- Copy pressed in a browser that refuses the clipboard (an insecure origin, a denied permission): the
  refusal sentence, never a silent nothing.
- "Create another account" after a creation, then a second creation: the first account's link and QR are
  gone from the page (the token never lingers on screen).
- "Everyone" without JavaScript with Everyone ticked and some roles unticked: all five saved; with
  Everyone unticked and no role ticked: the existing "no role" refusal.
- `/admin/documents/new/<id>` for a heading that does not exist or a non-number: the ordinary 404.

---

### Task 1: Claim page asks for the password twice

**Files:** Modify `src/pages/claim_page.cpp` (and its header), `e2e/claim-flow.ts`, every spec filling
`#claim-password` (`grep -rln "claim-password'" e2e`). Test: a `claim_page` unit test if one exists
(`tests/test_claim_page.cpp`), else e2e `e2e/specs/claim*.spec.ts`.

- [ ] Write failing tests: a claim with matching passwords succeeds; a claim whose repeat differs shows
  "The new passwords don't match." on `#claim-password-again` (`aria-invalid="true"`), both password
  fields empty, `#claim-name-field` still holding what was typed, and the same link still claims
  afterwards (token unspent); the same without JavaScript.
- [ ] Run them; they fail.
- [ ] Add the field after `#claim-password` with `add_password_field(form, "claim-password-again",
  "New password again", "new-password", true)`; check equality before any other check of the press, using
  `change_password_form::mismatch_message`.
- [ ] Update `claimAccount` and every direct fill to fill both fields; run the claim specs and
  `accounts.spec.ts`; pass.
- [ ] Commit.

### Task 2: Copy icon on every claim link

**Files:** `src/widgets/icons.hpp` / `icons.cpp` (two icons), `tests/test_icons.cpp`,
`src/admin/account_manage.cpp` (`add_claim_link`), a new `resources/js/copy_link.js` required by
`site_shell`, `resources/scss/_admin.scss`, `e2e/specs/accounts.spec.ts`, `e2e/specs/a11y-states.spec.ts`.

**Interfaces:** Produces `ui::icon::clipboard`, `ui::icon::clipboard_check`; `add_claim_link(parent,
claim_url)` keeps its signature.

- [ ] Write failing tests: `test_icons.cpp` renders both new icons and their attributes survive; e2e: after
  minting a link, `#claim-link-copy` (name "Copy link") copies the claim URL (grant clipboard permissions in
  the context, read `navigator.clipboard.readText()`), `#claim-link-copy-status` says "Copied.", and the icon
  swaps back after about two seconds; with the clipboard refused (stub `navigator.clipboard.writeText` to
  reject) the status says "Couldn't copy. Select the link and copy it."; without JavaScript no
  `#claim-link-copy`; the link text sits in a named scroll region and the page does not scroll sideways at
  390 px.
- [ ] Run them; they fail.
- [ ] Add the two drawings verbatim; in `add_claim_link` put the URL text in a `ui::add_scroll_region` and a
  `ui::scripted_slot` holding `ui::add_icon_button(…, icon::clipboard, "Copy link", …)` with
  `data-copy-text` set to the URL and the polite status beside it; `copy_link.js` delegates from the
  document on `[data-copy-text]` clicks, calls `navigator.clipboard.writeText` inside the press, swaps the
  icon markup it finds in a `data-copied-icon` attribute and back after 2000 ms, and writes the status.
- [ ] Add an a11y-states entry "Accounts: claim link with Copy" (`present: ['#claim-link-copy']`).
- [ ] Run `test_icons`, `accounts.spec.ts`, `a11y-states.spec.ts -g "Copy"`, `no-sideways-scroll.spec.ts`; pass.
- [ ] Commit.

### Task 3: Create account shows what was created; Manage holds still

**Files:** `src/admin/account_manage.{hpp,cpp}` (`account_create::build`, `submit`, `build_role`),
`src/admin/accounts_view.cpp` (opening Manage from the create popup), `resources/scss/_admin.scss`,
`e2e/specs/accounts.spec.ts`, `e2e/specs/a11y-states.spec.ts`.

**Interfaces:** Consumes Task 2's `add_claim_link`.

- [ ] Write failing tests: after Create account, `#account-created` reads "Created sam (Sam Rivera),
  Student." and no `#new-user-username` / `#new-user-display-name` / `#new-user-role` is on the page; the
  claim link and QR show; "Create another account" brings back an empty form with no `#claim-link`;
  "Manage this account" opens that account's Manage (popup with JavaScript, `/admin/accounts/<id>` without);
  in Manage, `#apply-role-<id>` is disabled until another role is chosen and disabled again when the first
  is chosen back; the x-position of the Role value column is the same for a Student and a Coach (measure
  `#role-select-<id>`'s box before and after a role change).
- [ ] Run them; they fail.
- [ ] Implement: `account_create` keeps the created account (id, username, display name, role) and builds
  the result view in place of the form; Manage's role row wrapped in a form tracked by `ui::track_dirty` with
  `ui::follow_dirty` on Change role (cleaned with `mark_saved` after a change); fixed widths for
  `.account-manage-controls`' first and third columns, labels wrapping.
- [ ] Add an a11y-states entry "Accounts: created account result" (`present: ['#account-created']`).
- [ ] Run `accounts.spec.ts` and the a11y-states entry; pass.
- [ ] Commit.

### Task 4: Add document under each heading, with room in the form

**Files:** `src/admin/documents_admin.cpp`, `src/admin/admin_routes.hpp` (or wherever `/admin/documents/new`
is routed), `resources/scss/_admin.scss`, `e2e/specs/documents-admin.spec.ts`, `a11y-states.spec.ts`.

- [ ] Write failing tests: each heading section has `#documents-add-<id>` "+ Add document"; pressing it opens
  `#documents-dialog` with that heading selected; no `#documents-add` remains; with no heading the page says
  "Add a heading, then add documents under it."; without JavaScript `/admin/documents/new/<id>` shows the
  form with that heading selected, and `/admin/documents/new/99999` and `/admin/documents/new/x` are the
  ordinary 404; the upload note and the chosen file's name each span the form's width (box width within a
  few px of the form's).
- [ ] Run them; they fail.
- [ ] Implement, keeping the form's Heading select.
- [ ] Run `documents-admin.spec.ts`; pass.
- [ ] Commit.

### Task 5: The title from the file name, and "Everyone"

**Files:** `src/admin/documents_admin.cpp`, a new `resources/js/document_form.js` required by `site_shell`
(or a `data-` hook in an existing script if one fits), `e2e/specs/documents-admin.spec.ts`.

- [ ] Write failing tests: choosing `Permission slip.pdf` with Title empty fills "Permission slip"; with a
  Title typed, choosing a file leaves it; `archive.tar.gz` gives "archive.tar"; ticking
  `#documents-role-everyone` ticks all five, unticking one unticks Everyone, ticking the last of the five
  ticks Everyone; without JavaScript, Everyone ticked with only Parent ticked saves all five (the
  `/documents` view's "Visible to" line, or the row read back) and Everyone unticked with none ticked gives
  the existing refusal.
- [ ] Run them; they fail.
- [ ] Implement: the file control and Title marked with `data-fills-title` naming the title's id; the
  script fills on `change` through the same insertion `form_dirty.js` counts as typing (set the value and
  dispatch `input`); Everyone a `ui::form_checkbox` before the five, the server reading it as all five.
- [ ] Run `documents-admin.spec.ts` and `documents.spec.ts`; pass.
- [ ] Commit.
