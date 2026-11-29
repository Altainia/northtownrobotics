# Confirming a claim link for a claimed account

A short design, approved 2026-11-28. From `docs/future-work.md`'s entry of the same name, which the
change-password design (`2026-11-28-change-password-design.md`) recorded.

## Intent

Manage's "New claim link (with QR code)" (`account_manage::mint_link`) mints at once. Whoever
redeems a claim link sets the account's password and signs every one of its sessions out, so a
link minted on the wrong row of an account that already has a password is a takeover waiting for
its holder. A claim link exists for two things: a new account's first password, and a member who
cannot reset their own by email. Neither needs one-click minting on an account already claimed,
and neither is ever the viewer's own account.

## Goals

- An unclaimed account (`!has_usable_credential`) mints at once, as now.
- A claimed account asks first, naming the account and saying what the link can do.
- Nobody can mint a claim link for their own account, in the UI or through a forged post.

## Non-goals

- No change to the self-service password reset (`begin_password_reset`), which mints with actor
  `0` (the system) and is unaffected by the self rule.
- No change to account creation's first claim link.
- No change to what redeeming a link does.

## Approaches

1. **Mirror the delete confirmation** (chosen). `show_delete_confirm` already swaps the Manage
   popup's body for a confirmation, and without JavaScript is the page `/admin/accounts/<id>/delete`
   routed in `accounts_view.cpp`. The claim confirmation is the same shape beside it, so both
   confirmations in Manage ask and look alike.
2. A separate `ui::modal_dialog` for the confirmation: refused, because Manage is already a popup
   and the screen holds one dialog.
3. A "type the username to confirm" step: refused as heavier than the risk; the sentence naming
   the account is what prevents the wrong-row mistake.

## Design

- **The self rule, in the data layer.** `user_db::mint_claim_token` refuses when `user_id ==
  actor_id` (and `actor_id != 0`) with a new `admin_error::self_claim`, as `remove_user` refuses
  `self_removal`. Every switch over `admin_error` handles it.
- **Own row.** Manage shows no claim-link button on the viewer's own account; in its place, "To
  change your own password, use My account." with a `ui::page_link` to `/members`.
- **Claimed account, with JavaScript.** The button reads "New claim link…" and swaps the popup's
  body for a confirmation:
  "Anyone with this link can set a new password for <name> (<username>) and sign them out
  everywhere. Their current password keeps working until then."
  Cancel first and focused (back to Manage, focus on the button), then "Make a new link" in
  `button button-secondary` — not `.button-destructive`, since nothing is deleted.
- **Claimed account, without JavaScript.** "New claim link…" is a page link to
  `/admin/accounts/<id>/claim-link`, routed beside `/delete`, showing the same confirmation with a
  Cancel link back to `/admin/accounts/<id>`.
- **At the press.** "Make a new link" re-checks the actor (`refresh_actor`) and re-reads
  `has_usable_credential`; an account claimed since the screen was built gets the confirmation,
  never a silent mint. An unclaimed account's button mints directly and needs no re-check beyond
  the actor (claiming between build and press makes the link an ordinary re-issue, and the
  database still refuses self).
- **After minting**, the link and QR show in the Manage body exactly as today.
- **Amended after review, 2026-11-28:** the confirmation page for an account not yet set up shows
  Manage's sections and mints nothing (its button mints at once), rather than minting as it loads:
  a reload or a restored tab would otherwise replace the link just handed out. And a button built
  while the account was not set up asks first if it has been set up since.

## Tests

- `test_user_db.cpp`: `mint_claim_token(id, id)` is `self_claim`; actor `0` on any account still
  mints.
- `test_account_manage.cpp`: own row has no button and has the My account sentence; unclaimed mints
  at once; claimed shows the confirmation, Cancel returns, confirm mints; the page route shows the
  confirmation.
- e2e (`accounts.spec.ts`): the confirmation with JavaScript and with `javaScriptEnabled: false`.
- `a11y-states.spec.ts`: a state for the confirmation popup.
- Remove the entry from `docs/future-work.md`; update CLAUDE.md's Accounts description.

## Left to the builder

Ids and class names, following the delete confirmation's (`account-claim-confirm-text`,
`account-claim-cancel`, `account-claim-confirm`), and the exact refusal sentence for `self_claim`.
