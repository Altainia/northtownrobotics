# Signing in with Google, and removing a password — design

**Date:** 2026-12-08. **From:** `docs/future-work.md`, "Ask before removing a password", which says to
build My account's "Remove password" together with a second way to sign in. The partner chose that
second way: Google.

## Intent

Students and faculty all have school Google (Gmail) accounts. Signing in with Google is easier than
remembering a password, and safer than one a teenager picked. Coaches, mentors and parents who are not
faculty may have no Google account, so the password stays as an option for everyone. An account may
have either way to sign in or both, never neither.

## Goals

1. **Sign in with Google** on `/members` (signed out), above the username and password form, for an
   account whose owner has linked a Google account. Any Google account may be linked: **not limited to
   the school's domain** (the partner's choice).
2. **Linking is deliberate, two ways** (the partner's choice; matching by email address was rejected
   because a mistyped address in Accounts would be a way into someone else's account):
   - **In My account**, signed in: "Link Google account".
   - **On the claim page**: "Set up with a password" first and "or set up with Google" below it. The
     partner first asked for Google at the top as the preferred way, then put the password on top until
     the school's Google Workspace admin is asked (below); swapping the two back is meant to be a small
     change, so build the order as one place to change. An account set up with Google has no password.
3. **Remove password** in My account (the future-work entry), shown only while Google is linked; and
   **Unlink Google**, shown only while a password is set. Each asks first, in place, the way "Remove my
   email" does (spec `2026-11-30-confirm-remove-email-design.md`): the question names what stops
   working, "Keep it" first and taking the focus, a confirming press within a second of the question
   ignored.
4. **A Google-only account gains a password** only through a coach's claim link; "Forgot your password?"
   replaces an existing password and never adds one, and My account offers no "Set a password" (revised
   2026-12-08, below; the reset path removed from this goal after the final review's I1).
5. **Nothing about Google appears** on a site with no Google settings, exactly as mail is optional.

## The rule for changing how someone signs in

**A change to an account's sign-in methods is proved with the current password; Google is never a
proof** (revised 2026-12-08, the partner's choice). The first design proved two changes with "Google
again", forcing a fresh Google sign-in; the Task 2 review found Google does not support re-authentication
requests (`prompt=login` is not among its values, and the only signal, a sign-in time, needs app
verification and a console setting and proves only that the browser signed in to Google at some point),
so on a lab computer it could not tell the owner from a passer-by.

| Change | Proved by |
|---|---|
| Change password | the current password (as today) |
| Remove password | the current password |
| Link Google | the current password (the link needs a password-holding account, or a claim) |
| Unlink Google | the current password |
| A password for a Google-only account | a coach's claim link only (setting up with a password there replaces Google sign-in; the member links Google again afterwards in My account) |
| Replace a forgotten password | the "Forgot your password?" email to a verified address (keeps a Google link); refused for an account with no password |

Someone at a browser left signed in does not know the password, so none of these can be done from an
unattended browser. **A reset never adds a password** (the partner's decision, 2026-12-08, after the
final review's I1): My account changes the email address with no proof, so a passer-by at a signed-in
lab computer could set their own address, confirm it, and reset to add a lasting password beside the
owner's Google link. `begin_password_reset` answers an account with no password as any other refusal
(nothing mailed, the same page), and a reset link redeemed on an account with no password is refused
and left unspent.

So a browser left signed in on a shared lab computer cannot be used to add a password, link another
Google account, or remove anything. Removing and unlinking also ask "are you sure?" (Goal 3).

## Decisions

- **How (the partner chose approach A).** `Wt::Auth::GoogleService` and its `OAuthProcess`, used alone
  as the sibling `altinf` project does (`altinf/src/main.cpp`, its login and account pages) — never
  Wt's `AuthWidget`, `Login` or `UserDatabase` (see the accounts design for why). Our own buttons
  (`ui::add_button`) start the process; Wt runs the exchange (a popup with JavaScript, a redirect
  without), checks Google's answer, and hands back an `Identity` (Google's account id, email, name).
  Rejected: our own OAuth/ID-token code (security-critical code Wt already has and tests), and a
  general `OidcService` set up for Google (more configuration for nothing while Google is the only
  provider).
- **Configuration.** `google-oauth2-client-id`, `google-oauth2-client-secret` and
  `google-oauth2-redirect-endpoint` in `wt_config.xml`, read by `GoogleService::configured()`. Unset,
  or a redirect path that is empty or `/` (altinf's startup guard, which keeps Wt from crashing every
  session), means Google is off and said so once at startup. The redirect path (`/oauth2callback`
  suggested) joins `paths::claimed_prefixes`; the `Caddyfile` sends it to the app; README documents the
  three settings and the Google Cloud console steps.
- **What links an account.** Google's permanent account id (`sub`), unique across the site: one Google
  account links to one site account, and linking one already linked elsewhere is refused without naming
  the other account. The Google email is stored only to show ("Linked to alex@school.org"), refreshed at
  each Google sign-in; it is never used to find an account. It is tier 2 like the account email.
- **Google never creates an account.** An unlinked Google account at sign-in is refused with "That
  Google account isn't linked to an account here. Sign in with your password and link it in My
  account, or ask a coach for a claim link." Accounts are still made by a coach in `/admin/accounts`.
- **The claim page.** "Set up with Google" spends the claim token, links the Google account, applies the
  display name field (shared by both ways, the claim's existing name rules and history), sets no
  password, and signs the person in, as a password claim does (every other session ended). A refused
  claim (taken Google account, refused name) spends nothing.
- **A claim resets the ways in to the one chosen** (my call, from the builder check): a claim link is a
  coach's remedy for a lost or compromised account, so setting up with Google removes any password, and
  setting up with a password removes any Google link. Each removal is recorded.
- **Signing out elsewhere.** Removing the password or unlinking Google ends every other sign-in and
  keeps this browser's, as Change password does (`user_db::change_password`'s rule and the tab
  retirement that follows it). Linking Google and setting a password end nothing (they add a way in).
- **Never no way in.** `user_db::can_remove_credential()` (already tested, always false today) becomes
  "the account has more than one credential"; `has_usable_credential_locked()` counts a Google link.
  Every remove and unlink re-checks it inside its write transaction.
- **Password reset by email** replaces an existing password only (revised 2026-12-08, the final review's
  I1): for a Google-only account it sends nothing, as any refusal, and a reset link on an account whose
  password was removed since is refused. The claim link is the one way to add a password.
- **Manage** (`/admin/accounts`) shows a coach how an account signs in ("Password", "Google", "Password,
  Google"; "Not set up" as today). A coach cannot link or unlink; their remedy is the claim link, which
  for an account already set up asks first (as today).
- **Google turned off later** (my call): a stored link still counts as a credential, so nothing is
  deleted and turning Google back on restores it; but a Google-only account then has no visible way in.
  The server warns at startup with the number of such accounts, Manage shows "Google (off)", and the
  remedy is a claim link. "Remove password" is not offered while Google is off (it
  would leave a way in that cannot be used).
- **Notice mail** (my call): linking, unlinking and removing a password each send a short notice, and
  so does a claim that removes a way in (a Google link or a password) with no link to a verified address, as Change password does (`mail::compose_password_changed`),
  written in the change's own transaction. Mail stays optional.
- **The school's Google Workspace** (from the builder check; the partner is finding out): Workspace for
  Education blocks under-18 users from outside apps until the school's admin marks the app trusted, and
  the OAuth consent screen must be published. README documents both steps.
- **History.** `auth_event` rows: `google_linked`, `google_unlinked`, `password_removed`, and a Google
  sign-in recorded like a password sign-in. (No `password_set`: a password is added only by a claim,
  recorded as `claimed`, and replaced by a reset or a change, `password_changed` or `claimed`; the final
  review's M3.)
- **Rate limiting.** A Google sign-in does not spend the password limiters (Google is the one throttling
  guesses); a refused Google sign-in (unlinked account) is logged.

## Non-goals

- Signing up with Google, or matching accounts by email.
- Any provider but Google.
- Restricting to a domain.
- A coach linking or unlinking someone else's Google account.
- Google profile photos or names on the site (the display name keeps its own rules).

## Anti-goals

- An account left with no way to sign in.
- A signed-in but unattended browser able to add, swap or remove a sign-in method.
- A Google email or account id in `content/*.json`, History, exports, logs or URLs.

## Testing

- Unit: the credential rules (`can_remove_credential`, the never-none check inside each write), the
  unique Google id, each change's proof, sessions ended by remove and unlink, claim with Google, the
  refused unlinked sign-in, Manage's "signs in with", and every control hidden with Google unconfigured.
- e2e: Google cannot be reached from the suite, so the e2e server runs a **fake Google** (a small local
  OAuth server the suite starts) and points `GoogleService`'s endpoints at it only when a test-only
  environment variable says so (like `NORTHTOWN_SIGNIN_MAX_PER_HOUR`, never set in production; the
  server logs that it is on). Through it: sign in with Google, link and unlink, claim with Google,
  remove the password, set a password, a wrong Google account refused at a proof, with and without
  JavaScript. New controls and states join `a11y-states.spec.ts`.
- `scripts/verify-deployment.sh`: the redirect path reaches the app over Caddy.

## Left to the builder

The table and column names, the popup versus in-place layout of the proof steps (within the confirm and
popup rules above), how the claim token survives the no-JavaScript redirect, the fake Google's shape,
and the fake Google's shape.
