# Accounts and documents follow-ups — design

Two batches from `docs/future-work.md` ("The partner's findings of 2026-12-10"), found on the last look
before going live. Approved by the partner on 2026-12-10. Each item had one sensible approach, so this is
the short design; the calls marked *(our call)* are ours, the rest the partner's words.

## Intent

Small frictions a coach meets setting people up and adding documents: a mistyped claim password, a long
claim link copied by hand, a Create account popup that looks like a form waiting to be filled again, a
Manage grid that jumps, and a documents form that makes you choose and type what it could know.

## Accounts

1. **Claim page: the password twice.** "New password again" (`#claim-password-again`, `new-password`
   autocomplete, required) under New password. A mismatch is refused on that field with "The new
   passwords don't match." (`change_password_form::mismatch_message`, one spelling), nothing written, the
   token unspent, both password fields cleared and the typed name kept. The same without JavaScript (the
   claim page is a plain form). The repeat is checked before the claim runs, so a mismatch never spends
   the claim's rate limit or reaches `redeem_claim`. Every e2e claim fills both (`claimAccount` and the
   specs that fill `#claim-password` directly).
2. **A Copy button on every claim link.** A clipboard icon button (`ui::icon::clipboard`, Lucide
   `clipboard`, accessible name "Copy link", tooltip "Copy link") beside the link, in Manage's new link and
   Create account's; pressing it copies the link's address and the icon becomes `clipboard_check` with a
   polite status "Copied." for about two seconds *(our call: two seconds)*. Scripts only
   (`ui::scripted_slot`); without, the link stays selectable as now. The copying is done in the browser
   (`navigator.clipboard.writeText`), so the token never makes another round trip *(our call)*; a refused
   clipboard says "Couldn't copy. Select the link and copy it." The link itself is on its own line, in a
   box that scrolls sideways (`ui::add_scroll_region`) rather than wrapping across three lines. The two
   Lucide drawings are added to `ui::icon` verbatim from lucide-static 0.460.0.
3. **After Create account: what was created.** The form is replaced by plain text, "Created <username>
   (<display name>), <Role>." (`#account-created`), then the link, its QR and Copy, then "Create another
   account" (`#account-create-another`, back to an empty form) and "Manage this account"
   (`#account-created-manage`, the account's Manage: its popup with JavaScript, `/admin/accounts/<id>`
   without). No editable field is left behind.
4. **Manage: columns that hold still; Change role only for a change.** The grid's label and action columns
   get fixed widths *(our call: they are the widest the Permissions rows need, labels wrapping beyond it)*,
   so a role change that adds or removes Permissions rows no longer moves the columns. Change role follows
   `ui::follow_dirty` (disabled until another role is chosen), as every Save; without JavaScript it is
   enabled, as Saves are.

## Documents

5. **"+ Add document" under each heading** (`#documents-add-<heading id>`), opening `document_form` with that
   heading chosen; without JavaScript `/admin/documents/new/<heading id>` (anything else under `/new/` the
   ordinary 404). The one Add at the top goes, and with no heading yet the page says "Add a heading, then
   add documents under it." The form's Heading select stays, so a document can still be filed elsewhere.
6. **Room for the upload note and the file name.** "This file can't be previewed here; it's checked when
   you upload it." and the chosen file's name take the form's full width.
7. **The title from the file name.** Choosing a file fills an empty Title with its name less the last
   extension ("Permission slip.pdf" → "Permission slip"; a name with none is used whole), in the browser;
   a Title already typed is left alone. *(Our call: only the last extension; the field then counts as
   typed for the dirty-form rules, as any typing does.)*
8. **"Everyone" for "Who can open it".** A `ui::form_checkbox` "Everyone" (`#documents-role-everyone`)
   before the five role boxes. With JavaScript, ticking it ticks all five and unticking any role unticks it
   (and ticking the fifth ticks it). Without JavaScript, a ticked Everyone saves all five whatever the five
   say. What is saved is still the five roles.

## Non-goals

No change to who may create accounts or documents, to claim tokens, or to how a document is stored or
served. No Copy for anything but claim links.

## Approaches

Each item had one sensible way, said above. Copying on the server (a round trip that writes the clipboard
through `doJavaScript`) was rejected for item 2: the link is already on the page, and the copy must
happen inside the press for browsers to allow it.
