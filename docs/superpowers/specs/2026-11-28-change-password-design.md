# Change your own password, and signing out everywhere else — design

**Date:** 2026-11-28. **From:** `docs/future-work.md`, "Change your own password" (the layout
overhaul's My account mockup showed "Password · Change…"; the partner kept it as future work).

## Intent

Today a password is only ever set through a claim link (`/claim/<token>`) or a self-service reset,
and a reset needs a verified email address. A signed-in member cannot change their own password; a
member with no verified address who wants a new one needs an admin to mint a fresh claim link. This
work lets a signed-in member change it themselves from My account.

The partner's second ask, made while discussing the first: **a credential change must actually
sign the account out elsewhere.** Today `redeem_claim` deletes every `session_token_record` for the
account (`user_db.cpp`, "Every live session for this account, gone"), but that ends only the
*saved* sign-ins. A tab or browser already open holds a live Wt session whose `session_data` never
looks at the token again: `refresh_session` re-reads authority on each navigation, not whether the
sign-in still exists. So a member who resets their password because someone else is in their
account leaves the intruder's open tab signed in until Wt's session times out. That is fixed here
for all three credential changes: a password change, a claim (including a re-issued claim link),
and a self-service reset (which is a claim underneath).

## Goals

1. **Change password** in My account's "Signing in" card: current password, new password, new
   password again. A popup (`ui::modal_dialog`) with JavaScript; a page of its own without.
2. **A change signs out every other browser and device, and keeps this browser signed in** — this
   tab and the browser's other tabs. Confirmation text: "Password changed. You've been signed out
   everywhere else; tabs in this browser stay signed in."
3. **A claim or reset signs out everything**, every browser including the one redeeming. The
   person redeeming a link may not be the person whose browsers are signed in, so nothing is kept.
   (This is today's token deletion, now also reaching open tabs.)
4. **An open tab whose sign-in has been ended is signed out** at its next navigation **and** at its
   next press of a control that needs permission and asks the server for something — a write, or
   data the server has to fetch or calculate — even when that press changes no page. A press that
   only reveals what the browser already holds (a `<details>` opening, a popup showing data loaded
   with the page) does not make a round trip for this. The partner's rule, to avoid extra round
   trips for data already in the browser.
5. **Where a signed-out tab goes:** to `/members`, the sign-in page, with "You've been signed out.
   Sign in again." Signing in there **returns the member to the page they were on** when the tab
   found out — the path that navigation was going to, or the path the pressed control was on. The
   admin and attendance screens, which today handle `signed_out` inline with `signed_out_message`
   and stay on the page, switch to this too, for both causes (sign-in ended, account gone); for an
   account that is gone the message says so instead, and there is nothing to return to.
6. **An emailed notice** — "Your Northtown Robotics password was changed" — when the member has a
   confirmed address and mail is configured. No address, or no mail: nothing is sent, the change
   still succeeds (mail is optional throughout; see `CLAUDE.md`).
7. **Future-work entries** for a confirmation before minting a new claim link for an account that
   has already been claimed, and for a signed-out visitor following a link to a members-only page
   (both below).

## Non-goals

- A "Sign out everywhere" button without a password change.
- A list of active sessions or devices.
- Pushing the sign-out to an idle tab the moment it happens (Wt server push). An idle tab keeps
  showing its page until its next click, which is refused and signs it out. Approach 3 below.
- Changing a password *for* someone else; that stays the claim link.
- Changing the password rules (`auth::check_password`'s three rules stay as they are).
- A visitor who is **not** signed in following a bookmarked or mailed link to `/tasks/12` (or any
  members-only path). That still gets the ordinary 404, a rule five earlier specs rely on; changing
  it is its own decision (a sign-in prompt tells a stranger the path exists) and goes to future
  work. Goal 5's return-to-page covers only a tab that was signed in and found out it no longer is.
- Re-checking a press that only reveals data already in the browser (goal 4).

## Anti-goals (would be a failure even if it works)

- The change form becomes a password-guessing oracle for someone holding a stolen tab: unlimited
  attempts, or a wrong current password answering faster than a right one.
- A refused change (wrong current password, rejected new password, rate-limited) signs anyone out.
  The same rule `redeem_claim` follows: anybody able to post a guess must not be able to end a
  member's sessions.
- A half-applied change: new password stored, other sessions still alive (or the reverse).
- A tab that has been signed out still completes the action it was pressing.
- Without JavaScript, the change silently does nothing or can't be reached.

## Constraints from the code

- **Tabs in one browser share one cookie, so one `session_token_record`.** Each signed-in Wt
  session already holds its raw token (`northtown_app::m_session_token`, set on restore from the
  cookie and in `on_signed_in`). A different browser or device has its own row. "Other devices"
  is therefore exactly "every row for this account except this browser's" — reliable, with the
  caveat that it is per *browser*: two browsers on one laptop, or a private window, count as two.
- **This browser's token must not be rotated by a change.** Sibling tabs hold the old raw token in
  memory and cannot read a new cookie (it is HttpOnly), so rotation would sign them out. The known
  cost, accepted by the partner: someone holding a copy of *this browser's* cookie is
  indistinguishable from a sibling tab and survives a change. They do not survive a claim or reset.
- **`admin::refresh_actor` (`src/admin/revocation.hpp`) is the one re-check helper.** It wraps
  `user_db::refresh_session` and, on `account_gone`, calls the screen's `on_signed_out` and clears
  the session. The navigation check (`northtown_app::handle_path`) and the admin and attendance
  screens' presses (event, sponsor, page, robot, people editors, inbox, media review, image picker,
  attachment review, terminals, student record, correct day) go through it. `refresh_session`
  takes only a `session_data`, which carries no token today.
- **The task board and My account do not re-check the account at a press.** `task_editor`,
  `task_details_panel`, `new_task_form`, `settings_view`, `archive_form`, `board_view` (and the
  comment thread, watching and notification controls) compute `permissions_for(m_viewer_capabilities,
  …)` from capabilities captured when the screen was built. My account's card saves use
  `m_session` without re-reading. Both must join the re-check for goal 4. A useful side effect: a
  coach demoted mid-session loses task-board rights at their next press rather than their next
  navigation.
- **Sign-in rate limits** are `contact::rate_limiter`s shared across sessions:
  `login_ip_limiter` and `login_username_limiter` in `render_context`; `allow(key, now)` counts
  every attempt. `pay_authentication_cost` exists so a refusal costs what a check costs.
- **`auth::hash_password`, `auth::check_password(password, username)` and
  `has_usable_credential_locked`** are the existing primitives; `redeem_claim` shows the pattern of
  hashing outside the write transaction and re-reading inside it (`db::begin_immediate`).
- **Wt 4.15 / project hazards apply** (see `CLAUDE.md`): the popup is the screen's one
  `ui::modal_dialog`; Close etc. are `data-dialog-action`; a control built only with scripts goes
  through `ui::scripted_slot`; links are `ui::page_link`; a new route that reaches the app ahead
  of page lookup needs its prefix in `paths::claimed_prefixes`; new popups and states go into
  `e2e/specs/a11y-states.spec.ts`; status text through `status_region`.

## Approaches

How open tabs learn they have been signed out — chosen by the partner: **1**.

1. **Check the token at each re-check (chosen).** `refresh_session` also confirms the session's
   token row still exists, and answers "signed out" when it does not; every caller of
   `refresh_actor` then signs the tab out. No schema change: the token rows are already the record
   of who is signed in. An idle tab is caught at its next click. Signing out in one tab also signs
   out the browser's other open tabs, which is correct (today they stay signed in).
2. **A credential version number on the account**, bumped on each change and compared by each tab.
   Catches the same moments, needs an `auth` migration, and duplicates what the token rows record.
   It also cannot keep "this browser" signed in without the token anyway.
3. **Approach 1 plus Wt server push** to every live session of the account, so an idle tab blanks
   at once. Needs a process-wide registry of live sessions and server push enabled; the only gain
   is the idle tab, which can do nothing without a click that approach 1 already refuses.

How a change treats this browser — chosen by the partner: **keep this browser, sign out every
other.** The alternative (rotate this browser's token too) is stronger against a stolen copy of
this browser's cookie but signs the member's own other tabs out; it remains what a claim or reset
does.

## The design, as decided

### Telling a live sign-in from an ended one

- **Return path.** The tab remembers the path it was on (or navigating to) when it found out, and a
  successful sign-in on `/members` in that same tab goes there; the path must be one of this site's
  own (`ui::is_in_session_path`'s rule), never one taken from the URL or a post. A plain visit to
  `/members` without that remembered path behaves as today.
- **The handler that finds out must stop cleanly.** A press handler that discovers the sign-out must
  not touch its own widgets after the navigation is requested (the navigation tears them down);
  `northtown_app.cpp` already warns about this for the Dates and times save. The builder defines one
  shape for "stop here" and uses it at every call site.
- **A tab that finds its sign-in ended does not remove the browser's cookie** (*builder check; my
  call*). `forget_session` calls `removeCookie`, but in this case the cookie may already be a newer,
  valid sign-in made in another tab of the same browser, and removing it would sign that one out
  too. A cookie that is really dead is cleared at the next page load by the constructor's existing
  restore path. An explicit Sign out and an account that is gone still remove it.
- `session_data` gains what identifies its sign-in — the token's stored hash (or row id), set by
  `verify_session_token` on restore and by whatever creates the token at sign-in — so
  `refresh_session` can check it without the raw cookie. An empty one (signed out) is untouched.
- `refresh_session` answers `account_gone` (or a new, distinct answer that `refresh_actor` treats
  the same way) when the row is gone or expired. `refresh_actor`'s sign-out path is unchanged
  otherwise.
- `northtown_app`'s `on_signed_out` path shows the sign-in page with "You've been signed out. Sign
  in again." The admin screens' existing `signed_out_message` ("…this account no longer exists…")
  is wrong for this cause; the message must not claim the account is gone when only the sign-in is.

### The task board and My account join the re-check

Every control on those screens whose server handler checks a permission and writes, or fetches or
calculates data for the member (goal 4's rule — the notification bell's panel included, since
opening it loads the list from the server), re-reads the actor first, through the same `refresh_actor` (or a thin wrapper of it), and stops
with the signed-out handling when it says so — using the fresh capabilities from that re-read, not
the captured ones, for its `permissions_for`.

### The change itself — `user_db::change_password`

A new write taking the actor's id, **this browser's token** (to keep), the current password and
the new one. Order — **everything that does not depend on the current password comes before it is
checked** (*builder check; my call*), so no reply ever says something only a right guess could
reach (with the reverse order, "new password too short" would mean "your guess was right", and a
right guess that changes nothing sends no notice):

1. In the widget: the two new fields match → otherwise refuse.
2. `check_password(new, username)` → refuse with `password_message`, nothing changes.
3. Rate limit: the shared `login_username_limiter` keyed on the member's username, and
   `login_ip_limiter` on the source address, so attempts here and at sign-in share one budget. A
   refusal still pays `pay_authentication_cost`.
4. Verify the current password at `authenticate()`'s cost (bcrypt `verify` against the stored hash,
   through `has_usable_credential_locked`). Wrong → refuse, nothing changes. A wrong current
   password is faster than a success (which also hashes and writes); that is not a leak, since a
   success is visible anyway. Every *refusal* at this step or the one before costs one verify.
   New password equal to the current one: the builder's call whether to refuse, but if refused it is
   refused only after this step.
5. Hash outside the write transaction (as `redeem_claim` does); then in one immediate transaction:
   re-read the account and re-verify nothing changed underneath, store the hash, delete every
   `session_token_record` for the account **except this browser's**, delete any outstanding claim
   token for the account (a pending reset link must not outlive a change), record an auth event
   (`"password_changed"`), commit.
6. After commit, enqueue the notice if the account has a verified address and mail is configured.

### `redeem_claim`

Unchanged in what it deletes (every token for the account). With the new check, that now reaches
open tabs too. The claim page's success text should say other devices were signed out.

**The redeeming tab signs out whoever is signed in there, at once on success** (*builder check; my
call*) — the claimed account or a different one (a coach testing a link, a shared family computer).
A tab that has just set a password for one account must not go on showing another as signed in.
A different account's *other* browsers are untouched: their tokens are not the claimed account's.
`claim_page` gets the app's sign-out callback for this.

### My account

- "Signing in" card's password row: "Password: set" and a **Change password…** button (with
  JavaScript, through `ui::scripted_slot`) opening the popup; without JavaScript, a
  `ui::page_link` to the change page. An account with no password (not yet claimed) cannot be
  signed in, so the button is not reachable without one; no special case beyond what
  `has_usable_credential` already answers.
- The popup / page: three password fields (`current-password`, `new-password` autocomplete),
  Cancel and **Change password**; errors through `status_region` against the right field; success
  closes the popup and announces the confirmation text in goal 2. Typed passwords make the dialog
  dirty, so the existing "Discard what you've entered?" applies.
- `members_section.cpp`'s comment "No 'Change password'…" is updated.

### The notice email

Plain text, to the verified address, kind `immediate` (`mail::service::send_now`): that the
password was changed, when, and that if it was not them they should use "Forgot your password?" or
contact a coach. No link to sign in, no password. Dates through `display::` with the member's saved
setting, as the task digest does.

### Documentation

- `docs/future-work.md`: remove "Change your own password"; add the two entries below.
- `docs/known-issues.md`: a section for this work — the per-browser caveat, the kept-cookie
  tradeoff, the idle tab, and the sign-out-in-one-tab-signs-out-siblings change.
- `README.md` / `CLAUDE.md`: the usual status line once merged.

### Future-work entries to add

**Confirm before re-issuing a claim link for an account that has already been claimed.** From this
design's discussion, 2026-11-28. Manage's "New claim link (with QR code)" mints at once
(`account_manage::mint_link`). Minting signs nobody out, but whoever redeems the link sets the
password and signs every one of that account's sessions out — so a link minted on the wrong row is
a takeover waiting for its holder. What it involves: when `has_usable_credential` is true, a
confirmation naming the account ("Anyone with this link can set a new password for <name> and sign
them out everywhere"), in the Manage popup with JavaScript and a page without; unclaimed accounts
mint as now.

**A signed-out visitor following a link to a members-only page.** From this design's discussion,
2026-11-28. A member who bookmarks `/tasks/12`, or mails it to themselves and opens it in another
browser, gets the site's ordinary 404 if that browser is not signed in — the deliberate rule for
`/tasks`, `/admin`, `/attendance` and `/attachment`, which never offer a sign-in prompt. The partner
would like such a visitor to be able to sign in and land on the page. What it involves: deciding
whether a signed-out visitor to a members-only path sees a sign-in page (which tells a stranger the
path exists) or something that does not; then reusing this design's return-to-page mechanism on
`/members`; and checking each earlier spec that relies on the 404.

## Testing

- Unit (`user_db`): each refusal (wrong current, rule failure, mismatch at the widget, rate
  limited) changes nothing and deletes no token; success keeps exactly the given token and deletes
  every other one and any claim token, in one transaction; `refresh_session` answers signed-out
  for a deleted or expired token and leaves a signed-out session alone. Delete-the-code-and-watch-
  it-fail per `CLAUDE.md`.
- Unit (widgets): with `Wt::Test::WTestEnvironment`, a task-board press after the token is deleted
  signs out instead of writing.
- e2e: two browser contexts signed in as one member plus a second tab in the first; change the
  password in the first; the first's second tab stays signed in, the other context is signed out
  at its next navigation *and* at an in-place press (a task save, an admin save, opening the bell),
  lands on `/members` with the notice, signs in and is back on the page it was on; the same after a
  reset and a claim, where every context is signed out. A stale tab's sign-out does not sign out a
  newer sign-in in the same browser. With and without JavaScript. Both palettes'
  axe scans of the popup, the page, and the error state (a11y-states entries).
- The notice: queued with a verified address and mail configured; absent otherwise.

## Left to the builder

- Whether `session_data` carries the token hash or the row id, and whether "signed out" is a new
  `refresh_result` value or folds into `account_gone` (if folded, the signed-out message must still
  be correct for both causes).
- The no-JavaScript change page's path and how it is routed (a new prefix goes in
  `paths::claimed_prefixes`, with `CLAUDE.md`'s count updated).
- Whether a new password identical to the current one is refused.
- The exact wording of errors and of the notice, within the meaning above (American spelling).
- How the task board's screens are given the re-check (an injected function in their context, as
  `on_signed_out` already is, is the expected shape).

## Addendum, 2026-11-28 — one sign-in per browser

**Why.** The final review found the design's premise false: "one cookie, one token row per
browser" holds only until two tabs of one browser each sign in through the form, which is exactly
what the signed-out notice asks every open tab to do after a claim or reset. A browser then holds
two token rows; a password change keeps only the changing tab's row (the other tab is signed out,
and the browser's cookie may be the deleted one, so a reload signs the member out), and Sign out
in one tab leaves the other signed in. The partner chose to fix it in this branch.

**Design (my calls, approved in principle by the partner).**
- **A browser id cookie**, `northtown_browser`: 32 random hex bytes, HttpOnly, SameSite=Lax,
  Secure when the connection is, a long lifetime (400 days, the browser maximum), path `/`. Set in
  the first response of any session whose initial request does not carry a well-formed one, signed
  in or not. It is not a credential and grants nothing; it only groups token rows.
- **Each Wt session reads it once**, from its initial request (`env.getCookie`), or keeps the one
  it just set. A tab opened before any tab had the cookie mints its own; the next page load in
  that browser converges on whichever the browser kept. Documented, not fixed.
- **Token rows carry it**: `auth_session_token.browser_id` (text, default empty), auth migration
  version 5, guarded on `pragma_table_info` like versions 3 and 4. `create_session_token` records
  the session's browser id; existing rows have an empty one.
- **`session_data` gains `browser_id`**, set wherever `token_hash` is set.
- **A password change keeps every row of the account whose `browser_id` equals this session's**
  (non-empty), plus this session's own row by hash, and deletes the rest. An empty id never
  matches another empty id.
- **Sign out deletes every row with this browser's id** (non-empty), whatever account they belong
  to — signing out signs this browser out — plus this session's own row by hash. Other tabs of the
  browser are then signed out at their next navigation or press, as designed.
- **A claim or reset is unchanged** (every row of the account goes).
- **The stale-tab rule is unchanged**: a tab that finds its sign-in ended keeps the cookie.

**Tests.** Unit: the migration on a version-4 database (column added, rows kept, re-run safe);
`change_password` keeps two same-browser rows and deletes a different-browser and an empty-id row;
sign-out deletes every same-browser row and leaves another browser's; the cookie is minted only
when absent or malformed. e2e: two tabs of one browser each sign in after a claim; a change in tab
1 leaves tab 2 signed in, and a reload stays signed in; Sign out in tab 1 signs tab 2 out at its
next navigation; a second browser context is unaffected by the first's Sign out.
