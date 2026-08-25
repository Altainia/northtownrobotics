# Outbound email — design

**Date:** 2026-08-24
**Status:** Approved. Implemented and merged 2026-08-25 — Parts A, B, C and D, all six
milestones below.
**Sub-project:** 5

Sub-project 5. The site has never sent a message of any kind. This adds that, in the
smallest form that is actually useful, and does it without collecting an email address from
anyone who does not volunteer one.

## Why this exists

Three separate gaps point at the same missing capability:

- **There is no password reset without a coach.** A locked-out member needs someone with
  `manage_users` to mint a claim link and hand it over out-of-band. Workable at fifty people,
  and `docs/known-issues.md` already calls it "the clearest argument for prioritising outbound
  email as the next piece of work".
- **A contact submission is stored and nobody is told.** `/admin/inbox` lists every
  submission, but only for whoever thinks to look.
- **Task notifications live only in the app.** A member who does not open `/tasks` for a week
  does not know they were mentioned.

## What this is not

- **Not a mailing list, newsletter, or anything sent to non-members.**
- **Not a requirement.** Every feature here degrades to today's behaviour when mail is
  unconfigured or when a member has given no address. That is the design, not a fallback.
- **Not real-time.** Task and contact mail is a daily digest. The notification badge is the
  real-time channel and stays that way.

## The consent position, and why it shapes everything

Most members of this team are **minors**. `src/auth/user.hpp` carries a deliberate decision
that there is no email column at all, because "an email address is person-identifying data
with no current use", and `CLAUDE.md` keeps person-identifying text out of tier 1 for the same
instinct.

That decision is being changed, not overruled by accident. What replaces it:

- An account's email address is **optional**. Nothing prompts for one, nothing nags, and an
  account without one is fully functional forever.
- An address is **unusable until verified**. Present-but-unverified is treated identically to
  absent by every sender.
- Removing an address is one button and takes effect immediately.

The verified-only rule is not politeness. It is the security boundary — see Part C.

## Architecture

A new `src/mail/`, four pieces, each usable and testable on its own.

### `mail::message`

Plain data: recipient, subject, body, and a `kind` discriminator. No Wt types, so composing a
message needs no session and no server. Every "what does this mail say" test acts on this
struct alone.

### `mail::queue`

A `db::migrator` domain — `"email"`, version 1 — in `northtown.db`, alongside `tasks` and
`media`. One table, `email_message`.

`enqueue()` writes a row and returns. That is the entire cost borne by a request thread, which
matters because `Wt::Mail::Client::send()` blocks and a Wt session handles its events on one
thread: a dead SMTP server would otherwise freeze that member's page until the connect timeout.

### `mail::sender`

Owns a `Wt::Mail::Client` (Wt ships one — `Wt/Mail/Client.h`, with STARTTLS/TLS and
PLAIN/LOGIN auth, so this adds **no new dependency**). Drains the queue on a background thread,
retries with backoff, and:

- **deletes the row on success**, so a live reset link exists in the database only as long as
  delivery takes;
- **on permanent failure keeps the row with the body redacted** — recipient, subject and error
  only — so `/admin` can show what did not go out without retaining the link it would have
  carried. Swept after a short window.

The transport is injected, so the retry, backoff and redaction paths are tested against a fake
with no network.

### `mail::scheduler`

**Each member chooses their own digest time**, so this cannot be a once-a-day job. It ticks on
a coarse fixed interval — every 15 minutes — and on each tick sends to whoever is *due*: a
recipient whose chosen local time has passed since their last digest went out. Then it advances
that recipient's watermark.

The per-recipient watermark is what makes this restart-safe and late-safe. If the site is down
at 08:00, an 08:00 member's digest is not lost — it goes out on the first tick after the site
is back, because "due" is derived from the watermark rather than from a timer that fired.

Fifteen minutes is the granularity the preference offers, too: a member picks a time on the
quarter hour, not to the minute. A finer setting would imply a punctuality the tick cannot
honour, and a digest is not a thing anyone needs to the minute.

See "Two classes of message".

## Configuration

Environment only, for now:

    NORTHTOWN_SMTP_HOST, _PORT, _USER, _PASSWORD, _FROM
    NORTHTOWN_CONTACT_NOTIFY_TO       the team address for contact digests
    NORTHTOWN_CONTACT_DIGEST_AT       local time of day for the CONTACT digest, e.g. "07:30"
    NORTHTOWN_DIGEST_DEFAULT_AT       the time a member's preference starts at
    NORTHTOWN_DIGEST_TZ               IANA zone for all of the above, default America/Chicago

**Not `wt_config.xml`**, even though that file has a `<properties>` block that would be the
natural home, because the Dockerfile bakes it into the image — so a credential there would ship
inside the image, and any config change would need a rebuild. That is a defect in the
deployment rather than in this design; see Future work.

A time of day needs a zone, not just an hour: 07:30 during build season is not 07:30 UTC, and a
digest that drifts by an hour twice a year is a digest people stop trusting.

**One zone for the whole site, and a per-member time within it.** This is one team in one
place; a per-member timezone would be a column, a picker and a class of bug (a member who
sets a zone they are not in stops receiving mail when they expect it) bought for nobody who
currently exists. If someone ever needs it, it is an additive column and this design does not
stand in the way. The configured times above are the CONTACT digest's time — that one goes to a
team address, which has no preferences — and the default a new member's preference starts at.

**Unconfigured is a supported state**, and today's deployment is in it. With no SMTP host the
sender never starts, `enqueue()` is a logged no-op, and every feature below behaves exactly as
the site behaves now. No screen changes, no errors, no half-working buttons.

## Two classes of message

The distinction is central, not an optimisation.

| Class | Members | Timing |
|---|---|---|
| **Immediate** | Password reset, email verification | Enqueued and drained at once — somebody is waiting on the page |
| **Digested** | Task notifications, contact-form alerts | One message per recipient per day, at **that recipient's own chosen time**, covering everything since their last digest |

A digest carries its own **watermark per recipient**, deliberately NOT `task_read_mark`. "What
have we emailed you about" and "what have you read in the app" are different questions:
sharing one watermark would either re-send things already read, or silently drop things that
were emailed but never opened. They are allowed to disagree, and they will.

## Part A — the sending layer and the contact digest

Everything above, plus its first real caller: a daily digest to the team address listing new
contact submissions — how many, from whom, and a link to `/admin/inbox`.

**Never the message body.** A stored submission is person-identifying data the team chose to
keep in one place; copying it into mail spreads it to every inbox that address forwards to.
The digest is an alert, not a delivery.

This keeps the existing position rather than reversing it. `docs/known-issues.md` objected that
"a form that silently fails to deliver is worse than one that visibly stores" — storage is
still the source of truth, and the mail is an alert on top of it.

Part A uses **one team address and no member data at all**, which is why it goes first: it
proves the sender and the scheduler end to end before anything touches a member's details.

## Part B — optional verified account email

`user_record` gains a nullable `email` and `email_verified_at`, plus a verification-token
table with the same single-use, time-limited shape claim tokens already use.

**This is the first change to an existing `auth` table, and it needs a migration.**
`db::migrator::run(m_dbo, "auth", {})` passes an empty list today: a fresh database gets its
schema from `createTables()` and an existing one has never had to be upgraded. Part B changes
that, and the path that matters is the upgrade — `northtown.db` holds every account, the whole
task board and every contact submission, and `CLAUDE.md` is explicit that it must not be
deleted and re-seeded. The `tasks` domain's Part B migration (version 2) is the worked
precedent, including its schema-equality test comparing a migrated database against a freshly
created one. Part B repeats that test for `auth`.

A member adds an address on `/members` and receives a verification link (the first *immediate*
message). Until it is followed the address is stored but unverified, and no sender will use it.

`user.hpp`'s "there is deliberately no email column" comment is **rewritten, not deleted**: the
reasoning was correct for a sub-project that sent nothing, and the change is a decision rather
than a correction of an error.

## Part C — self-service password reset

`/members` gains "Forgot your password?".

The machinery already exists and is tested: `redeem_claim` sets the password hash
unconditionally, so it works on an account that has already been claimed, and
`mint_claim_token` does not require an unclaimed account. Part C is a self-service, unauthenticated
way to trigger minting — not a new token type, a new expiry, or a new page.

**Verified addresses only, and this is the load-bearing invariant.**
`docs/known-issues.md` already describes a fresh claim link as "a complete takeover of the
account it names". Mailing one to an unverified address would hand the account to whoever
typed that address in. Unverified and absent are the same case, and both mean: no mail, use a
coach.

**The screen says the same thing either way** — "if that account can receive mail, a link is on
its way" — so the form cannot be used to discover which usernames exist or which members have
an address on file.

Rate-limited per IP and per username through the existing `contact::rate_limiter`, exactly as
sign-in is.

`mint_claim_token` requires an actor holding `manage_users`; a self-service reset has no actor
and will use the `actor_id == 0` "the system" convention that `--create-admin` already uses.
`docs/known-issues.md` notes that `0` is overloaded inside `user_db`; this adds a second caller
to that convention rather than a third meaning.

## Part D — the task digest

Watchers with a verified address receive one daily message covering the comments, mentions and
assignments they have not yet been emailed about, governed by the preferences panel already on
`/members`.

**Amended at implementation, 2026-08-25.** What shipped lists what the member has not *read*,
and `email_digest_watermark` bounds how often a digest goes out rather than what is in one — so
an entry that is emailed and then ignored appears again the next morning, until the task is
opened. Per-item "not yet emailed" filtering was not built, deliberately: what was emailed and
what was read are different facts, and dropping an item because it was once emailed loses it
entirely for a member who never opened the mail. The mail's own first line says what it is.
`docs/known-issues.md`, under "The task digest (Part D)", carries the full note.

**Also added at implementation, and not anticipated here:** the digest is gated on
`use_task_board` as well as on a verified address, because `change_role` purges neither the
preference nor the watch rows.

**The digest time is one of those preferences.** A member picks the time of day their digest
arrives — 08:00 before school, 18:00 after practice — on the quarter hour, in the site's
timezone. It joins `task_user_prefs`, which already exists and already holds this member's
notification choices (`watch_on_assign`, `watch_on_create`), rather than becoming a second place
preferences live.

That is a column on an existing table, so Part D carries **the `tasks` domain's third
migration** — version 3, after Part B of the task board took it to 2. The precedent is the
domain's own, including the schema-equality test; this is the second time that pattern is
reused rather than the first time it is invented.

Every entry **links back rather than reproducing thread content**, for the reason the contact
digest omits bodies.

Part D touches the busiest surface on the site and is the one where a wrong decision annoys
everyone every morning. It is genuinely optional and should be treated that way.

## Testing

- `mail::message` composition, `mail::queue` round-trips, watermark advance: ordinary unit
  tests.
- `mail::sender` against an **injected fake transport**: retry, backoff, delete-on-success,
  redact-on-permanent-failure — all without a network.
- `mail::scheduler`: fired directly with a supplied "now" rather than waiting on a clock, so
  the time-of-day and timezone logic is testable in milliseconds.
- The unconfigured path gets its own tests: `enqueue()` is a no-op, no screen changes, nothing
  throws.

**What no test here can cover: that a real SMTP server accepts our mail.**
`scripts/verify-deployment.sh` gains a check that the queue drains against a throwaway SMTP
container. The Dockerfile and the Caddyfile were each broken the first time they were actually
run; mail has more failure modes than either, and the same discipline applies.

## Documentation deliverables

- `README.md` — a section on configuring mail, and what happens when it is not configured.
- `docs/known-issues.md` — close the password-reset debt item; record the digest's deliberate
  delay, the verified-only rule, and what the redacted failure rows retain.
- `src/auth/user.hpp` — rewrite the no-email-column comment.

## Milestones

All six are delivered. Nothing in this list was dropped or reduced.

1. **Done.** `mail::message`, `mail::queue`, the `"email"` migrator domain.
2. **Done.** `mail::sender` with an injected transport; retry, backoff, redaction.
3. **Done.** `mail::scheduler`, and the contact digest as its first caller. **End of Part A.**
4. **Done.** The `auth` domain's first migration, account email columns, verification tokens,
   the `/members` UI. **End of Part B.**
5. **Done.** Self-service password reset. **End of Part C.**
6. **Done.** The `tasks` domain's third migration for the per-member digest time, the task
   digest, and its preferences. **End of Part D.**

Two decisions taken during implementation that this document did not anticipate, both recorded
in `docs/known-issues.md` under "The task digest (Part D)":

- The task digest's watermark row is keyed `"task:" + address` rather than the bare address,
  because the contact digest already owns the bare-address row and a coach may hold both.
- The digest is gated on `use_task_board`, not only on a verified address: `change_role` purges
  neither the digest preference nor the watch rows, so a demoted member would otherwise keep
  being mailed about a board that 404s them.

Milestone 6 also carries the deployment check the "Verification" section promised: an end-to-end
task digest through a real SMTP server in `scripts/verify-deployment.sh`.

## Open questions

None blocking. One deliberately left to implementation: how many entries a digest lists before
it says "and 14 more" and links out. The right number is whatever looks right against a real
build-season week.

## Future work

- **Mount `wt_config.xml` instead of baking it into the image.** A config file that requires an
  image rebuild to change is not doing its job. Once it is mounted like `/app/data` and
  `/app/media` already are, SMTP credentials belong in it and the environment variables become
  an override rather than the only route.
- **A QR code for a coach-minted claim link**, so a student can scan it from the coach's screen
  instead of receiving it out-of-band. Independent of mail — and most valuable precisely for
  members who never give an address. `libqrencode` is packaged (4.1.1) and would be a new
  dependency in `CMakeLists.txt` and both Dockerfile stages; rendering as inline SVG avoids the
  media CSP path entirely. Gets its own spec.
- **Phone notifications**, someday. The digest exists so that not having them is survivable.

## Decisions Made

| Decision | Rationale |
|---|---|
| An account email is optional and never prompted for | Most members are minors; an address should be a choice, and the site must be fully usable without one |
| Unverified is treated exactly as absent | A claim link is a complete account takeover, so mailing one to an address nobody proved they own hands over the account |
| Queue in the database, drain from a worker | `Wt::Mail::Client::send()` blocks and a Wt session has one thread; a dead SMTP server must not freeze a member's page, and a restart must not lose a reset |
| Delete on success, redact the body on permanent failure | A live takeover link should exist no longer than delivery takes, while a coach still needs to see that mail is broken |
| Task and contact mail is a daily digest, not per event | Per-event mail on the busiest surface is what makes people filter a sender to trash; the badge already covers real-time |
| The digest watermark is separate from `task_read_mark` | "Emailed" and "read" are different facts; one watermark would either repeat or silently drop |
| A digest time carries an IANA zone | 07:30 is not 07:30 UTC, and an hour of drift twice a year is a digest people stop trusting |
| Each member chooses their own digest time | 08:00 before school and 18:00 after practice are both right answers; a single site-wide time is wrong for half the team |
| One site timezone, not one per member | One team in one place — a per-member zone buys nobody who currently exists a picker, a column, and a way to silently stop receiving mail. Additive later if it is ever needed |
| The scheduler ticks every 15 minutes; the preference is on the quarter hour | Per-member times mean it cannot be a daily job. Offering finer settings than the tick can honour would promise a punctuality it does not have |
| "Due" is derived from the watermark, not from a timer firing | A digest missed because the site was down goes out on the next tick instead of being lost |
| The digest time lives in `task_user_prefs` | It is a notification preference and that table already holds this member's notification preferences |
| Contact and task mail carry no bodies, only links | Mail spreads person-identifying data to every inbox the address forwards to; storage stays the single place it lives |
| Reuse claim tokens for password reset | `redeem_claim` already works on a claimed account and `mint_claim_token` does not require an unclaimed one — the token, its expiry, its single use and its page are built and tested |
| The reset screen says the same thing whatever happens | Otherwise it enumerates which usernames exist and which members have an address on file |
| Configuration is environment-only, for now | `wt_config.xml` is baked into the image, so a credential there ships inside it |
| Unconfigured mail is a supported state | Today's deployment is in it, every dev machine is in it, and no screen may depend on a mail server existing |
| Wt's own `Wt::Mail::Client` | Ships with the framework, does STARTTLS and auth, adds no dependency |
| Part A carries no member data | It proves the sender and the scheduler against one team address before anything touches a member's details |
| Part B migrates `auth` rather than relying on `createTables()` | `northtown.db` must never be deleted to re-seed, so the upgrade path is the only one that matters for a live database — the `tasks` domain's version 2 is the worked precedent |
