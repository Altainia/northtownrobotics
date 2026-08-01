# Accounts and Roles — Design

**Date:** 2026-08-01
**Status:** Approved
**Sub-project:** 2 of 4

## Context

Sub-project 1 recreated the public site. `/members` ships as a published page whose entire
body reads "Member accounts are coming soon." This sub-project makes it real: members sign
in, coaches administer accounts, and the roles the platform needs come into existence.

Nothing downstream can start without it. Sub-project 3 (admin CMS) has no one to authorize
and sub-project 4 (team ops) has no one to attribute attendance to until accounts exist.

### What the sub-project 1 spec said, and where this departs from it

`2026-07-30-public-site-recreation-design.md` describes sub-project 2 in one line as
"Wt::Auth for students, mentors, parents, admins", and parks two further items here:
outbound email for the contact form, and an authenticated admin view of contact
submissions.

Three departures, each deliberate and argued below:

- This project uses two pieces of Wt::Auth rather than its widget and session stack — see
  **Approach**.
- The contact-form follow-ons move out of scope — see **Non-Goals**.
- A fifth role, `coach`, is added, and it rather than `mentor` is the one that can
  administer accounts — see **Authority model**.

### Relationship to `altinf`

`/home/altainia/code/altinf` remains the reference architecture. Its `src/auth/` module
(~2,050 lines) is the closest existing thing to this work, and reading it first is worth
the time. It is important to be precise about what it does, because the sub-project 1 spec
is misleading on the point:

**altinf does not use the Wt::Auth stack.** It uses exactly two pieces of it —
`Wt::Auth::BCryptHashFunction` for password hashing and `Wt::Auth::GoogleService` for
OpenID Connect — and hand-rolls the rest: its own `user` table, permission bitflags,
SHA-256-hashed session tokens in an `HttpOnly; Secure; SameSite=Strict` cookie, API tokens,
and a `user_event` audit trail. There is no `Wt::Auth::Dbo::UserDatabase`, no `AuthWidget`,
and no `Wt::Auth::Login` anywhere in it.

This project takes altinf's *mechanics* and not its *code shape*. What carries over
verbatim is the cryptographic handling — bcrypt at cost 12, tokens generated from
`RAND_bytes` and stored only as SHA-256 hashes, the cookie flags. What does not carry over
is the stored-bitfield authority model, API tokens, soft deletion, and the Google linkage
(deferred, but designed for — see **Designing for multiple sign-in methods**).

Three specific inherited mistakes are called out where they arise, so they are not repeated:
altinf's early-return on unknown usernames (a timing oracle), its unconditional `Secure`
cookie flag (breaks the documented local dev loop), and its `google_identity` table
originally joining on `username` and needing migration to `user_id`.

## Goals

- Members sign in and out; sessions survive a page refresh and a new browser tab.
- Five roles exist and are assignable: student, parent, mentor, coach, admin.
- Coaches provision accounts without ever handling a member's password.
- `/members` becomes a real gate rather than a placeholder.
- Account removal is complete, so a takedown request is honoured the same way the media
  manifest already honours one for staff and alumni.
- Every new rendering path passes the same accessibility gates as the rest of the site.
- Adding a second sign-in method later is additive, not a restructuring.

## Non-Goals

Deferred, with the sub-project that owns them:

- **Outbound email, including contact-form notification and password-reset mail.** The
  sub-project 1 spec parked this here. It moves out: SMTP configuration, credential
  handling and deliverability are a self-contained piece of work with a long tail, and
  nothing in this sub-project needs them — provisioning is out-of-band by design. It is
  the strongest candidate for the next piece of work after this one.
- **An admin view of contact submissions.** Also parked here by sub-project 1, also moved
  out. It is a content-administration screen and belongs with sub-project 3's CMS, which
  will build the surrounding admin shell it should live in. Submissions remain readable
  only through the database until then, as recorded in `docs/known-issues.md`.
- **Google sign-in.** Designed for throughout, implemented later. See **Designing for
  multiple sign-in methods**.
- **API tokens.** altinf has them for its badge-device-style integrations. Sub-project 4's
  attendance API will need something of the kind; it is that sub-project's decision.
- **Member-visible team content.** There is nothing behind the gate but the member's own
  account in this sub-project. Content behind the gate is sub-project 3; attendance and
  task tracking are sub-project 4.
- **Public self-registration.** Not planned for any sub-project. See **Provisioning**.

## Approach

Three shapes were considered.

**Port altinf's `src/auth/` wholesale, then subtract.** Fastest to running code, but it
arrives carrying API tokens, Google linkage, soft deletion and a two-table audit trail —
all descoped or decided against here — plus the stored-bitfield authority model this
design replaces. Subtracting from a working module is where subtle breakage hides.

**Write a fresh `src/auth/` using altinf's proven mechanics.** *Chosen.* Roughly a third
the size, with every file traceable to a decision in this document, and following this
project's conventions rather than importing altinf's: boot work front-loaded into `main()`,
`NEEDS-INPUT` honesty about what is not known, and tests verified by deleting the code they
cover.

**The full Wt::Auth stack** (`Auth::Dbo::UserDatabase`, `AuthService`, `AuthWidget`). This
is what the sub-project 1 spec's one-line mention implies, and it is the weakest option
here. `AuthWidget` renders markup the project does not control, and every route runs
axe-core with zero exclusions against a palette that only reaches AA because every pair is
derived through `emit-contrast-pairs`; Wt's default login markup has been through neither
gate. `UserDatabase` also fixes a schema with no role column, so the authority model would
have to live beside it in a second table.

**The residual risk of the chosen approach** is that a hand-rolled auth surface is exactly
where hand-rolling is dangerous. The mitigation is that the two primitives where a mistake
is unrecoverable — password hashing and token generation — remain Wt's and OpenSSL's. What
is hand-rolled is the bookkeeping around them, and that bookkeeping is what the test suite
below is aimed at.

## Design

### Module layout

New `src/auth/`, following the shape of `src/contact/` and `src/content/`.

| File | Responsibility |
|---|---|
| `role.hpp` | `enum class role`, string conversion, `capabilities_for(role)` — pure, no I/O |
| `capability.hpp` | Capability bits and the `can()` check |
| `user.hpp` | Dbo mapping: `username`, `display_name`, `password_hash`, `role`, `created_at` |
| `session_token.hpp` | `token_hash`, `user_id`, `expires_at` |
| `claim_token.hpp` | `token_hash`, `user_id`, `expires_at` |
| `auth_event.hpp` | `actor_id`, `subject_id`, `event_type`, `occurred_at` |
| `session_data.hpp` | Per-session view: logged-in flag, id, username, display name, role, capabilities |
| `user_db.{hpp,cpp}` | The only file that touches the auth tables |
| `widgets/members_section.{hpp,cpp}` | The gate: login form, account panel, admin user list |
| `pages/claim_page.{hpp,cpp}` | Redeem a claim link and establish a credential |

### Authority model

A user stores one `role`. Code never branches on the role; it asks whether the session
holds a capability, and `capabilities_for(role)` is the single pure function mapping one to
the other. A user therefore cannot be put into an incoherent authority state, and
sub-projects 3 and 4 add a capability by editing that one function rather than every call
site.

| Role | Capabilities in this sub-project |
|---|---|
| `student` | none |
| `parent` | none |
| `mentor` | none |
| `coach` | `manage_users` |
| `admin` | `manage_users` |

**`coach` is a fifth role beyond the four the sub-project 1 spec named**, and it exists
because provisioning is a real responsibility that should not be conflated with either
mentoring or site administration. FIRST already treats head coach as a role distinct from
mentor, so this matches how the team describes itself rather than inventing a category.

**Mentors hold nothing.** Being a mentor is not by itself grounds for creating accounts,
changing another member's role, or deleting one. Eleven mentors all able to administer forty
students' accounts is more authority distributed more widely than the job needs, and the
subset who should hold it are exactly the people who would be given `coach`.

**The capability set is honestly thin.** There is exactly one capability, and coach and
admin both hold it, so today the table has more rows than distinctions. That is recorded
rather than papered over: inventing sub-project 3's `edit_content` now to make the model
look busier would be guessing at requirements that sub-project has not established. Being
signed in at all is a session check, not a capability.

`coach` and `admin` are nonetheless distinct from the start, and the distinction is the one
that will matter in sub-project 3: **a coach administers people, an admin administers the
site.** Editing published content is site authority, and it is not something a role should
acquire merely by being responsible for the roster. `mentor` likewise gains meaning in
sub-project 3, where editing the pages a mentor owns is a plausible capability that has
nothing to do with `manage_users`.

All five roles ship even though `student`, `parent` and `mentor` gate nothing yet.
Provisioning fifty people is the slow part of adoption; doing it once with correct roles
beats a re-tagging pass when sub-project 3 gives those roles meaning.

### Routing

`/members` stays a tier-1 `Page` row and gains a **`members_gate` section type**. This is
extension by renderer, which is what `render_section()` documents itself as being for, and
it keeps the `published` flag and nav ordering working unchanged. The renderer shows the
login form when logged out, the account panel when logged in, and the user list
additionally when the session holds `manage_users`.

There is no separate `/login` route. The gate *is* the page.

`/claim/<token>` is the one new code-owned route, dispatched in
`northtown_app::handle_path` alongside `try_robot_path`.

**`claim` must be added to `is_reserved_slug` in `src/content/seed_loader.cpp`.** That list
is hand-maintained, has already drifted once, and exists precisely so a page slug cannot be
shadowed by a path the application claims first.

### Session state and the render context

`northtown_app` gains a `user_db` and a `session_data` member. The session cookie is read
in the constructor, before the shell is built, so the first render already knows who the
viewer is — the same ordering altinf uses, and the one progressive bootstrap requires.

`render_section()` already takes six parameters; `user_db&` and `session_data&` would make
it eight. **They are folded into a `render_context` struct passed by reference.** Renderers
needing nothing new are untouched, and sub-project 3 adds a dependency without another
signature change. This is a small refactor confined to code this sub-project is editing
anyway.

### Schema

A new migrator domain `"auth"`, stamped at baseline 1 by `createTables()` from the four
structs above. It touches none of the `content`, `media` or `contact` domains, so the
tier-1 "seeds only once" hazard does not apply to accounts: adding a user is a runtime
write, not a fixture.

`role` is stored as text rather than an integer. The database is inspected by hand — it is
currently the only way to read a contact submission — and `'mentor'` is legible where `2`
is not. Unknown values are rejected at read, not silently coerced.

`auth_event.event_type` is likewise text, from a fixed vocabulary: `created`, `claimed`,
`password_changed`, `role_changed`, `deleted`. Failed sign-ins are logged to the server
log, not to this table, which is an audit trail of administrative acts and must not grow
with traffic.

### Sign-in

Username and password. There is no email column on `user` — nothing in this sub-project
sends mail, and an email address is person-identifying data with no current use.

On success: 32 bytes from `RAND_bytes`, hex-encoded as the raw token, its SHA-256 hash
stored in `session_token`, the raw value set as a cookie. The database never holds a usable
credential.

On failure: one generic message that does not distinguish a wrong password from an unknown
user, and **bcrypt is run against a fixed dummy hash when the username does not exist**, so
response timing does not disclose which usernames are real. altinf returns early in that
case; this is a deliberate departure.

**Cookie flags:** `HttpOnly`, `SameSite=Strict`, and `Secure` **derived from
`WEnvironment::urlScheme()`** rather than hardcoded. altinf sets `Secure` unconditionally,
which means the cookie is silently dropped over plain HTTP — and this project's documented
dev loop runs `--http-address 0.0.0.0 --http-port 9110` with no TLS, so login would not
work locally at all. Deriving the flag keeps development working without weakening
production.

`SameSite=Strict` is also what makes CSRF a non-issue for the form posts here.

**Lifetime: 14 days, absolute, with no sliding renewal** — deliberately shorter than
altinf's 30. These are high-school students, frequently on shared school computers.

**Sign-out deletes the `session_token` row**, not merely the cookie, so a copied cookie
stops working at logout rather than at expiry.

**Rate limiting** reuses `contact::rate_limiter`, already shared across sessions in
`northtown_app`. Login attempts are counted **per-IP and per-username**, so guessing one
account from many addresses is capped as well as many accounts from one address.

`docs/known-issues.md` records that `rate_limiter` never evicts empty deques, growing one
map entry per distinct IP forever. Adding a second consumer with a much higher call rate
makes that leak matter, so **fixing the eviction is in scope for this sub-project** rather
than left as debt.

### Provisioning

There is no public registration surface. A public school site does not need an
unauthenticated account-creation endpoint, and the contact form is already the only
untrusted input path in the system.

An account is created by a `manage_users` holder — a coach or an admin — or by
`--create-admin` for the first one. Creation stores a username, display name and role, and
**no password**. It mints a `claim_token`: 32 random bytes, SHA-256-hashed at rest, **7-day
expiry, single use**.

The claim URL is handed over out-of-band — in person, or over whatever channel the team
already uses. No password ever passes through a coach's hands, and nothing needs SMTP.

`--create-admin <username>` runs in `main()`, creates the account if absent, prints the
claim URL to stdout, and exits. It refuses with a non-zero status if the username exists,
minting no token. Running it in `main()` rather than in the application constructor follows
this project's existing convention that boot-time work fails at boot; altinf does this in
its app constructor, so its first-run failure surfaces on a user's first HTTP request.

Because `--create-admin` and the admin UI mint the same kind of token, there is one
provisioning mechanism in the system, not two.

### Claim redemption

`/claim/<token>` presents a set-password form. **The token is consumed only when a
credential is actually established** — opening the link and abandoning it does not burn it.

Unknown, expired and already-redeemed tokens all render one identical "This link is no
longer valid" page, so the URL cannot be used to probe which tokens ever existed.

**Password rules follow NIST SP 800-63B, which means fewer rules than expected:** minimum 8
characters; rejection of a small bundled common-password list and of anything containing
the username; **no composition requirements and no expiry**. This is stated explicitly
because "must contain a symbol" and "expires every 90 days" are what a school is likely to
ask for, and both are known to produce weaker passwords.

### Designing for multiple sign-in methods

Google sign-in is not implemented here, but the design is shaped so that adding it — or any
second method — is additive. The invariant to preserve is altinf's: **an account always
retains at least one way to sign in.** altinf enforces it with paired guards
(`unset_password` refuses without a Google link; `unlink_google` refuses without a
password). This design introduces the invariant now, with one term in it.

**1. "No password" is a valid account state.** It already must be — an account exists
between creation and claim with an empty hash. So rather than treating an empty hash as an
error, `user_db` exposes `has_usable_credential(user_id)`, today returning
`!password_hash.empty()` and later gaining `|| has_google_identity(user_id)`. Every "can
this person sign in?" question routes through it, so a new credential type is one edit
inside one function.

**2. The claim page's completion condition is `has_usable_credential()`, not "a password
was set".** The page's job is *finish setting up this account*. Today it offers one way to
do that; adding "Sign in with Google instead" later adds a button beside an existing one
without restructuring the flow or the token lifecycle.

**3. The account panel renders a "Sign-in methods" list**, today holding exactly one row:
*Password — set*. A list of one is deliberate. It is where "Remove password" and "Link
Google account" appear later, so that work adds a row rather than redesigning the panel.
Removal controls render only when removal would leave the credential count above zero,
which in this sub-project means "Remove password" is never rendered. **The guard is
written; the button is not.**

Deliberately not built now:

- **`unset_password()`.** With one credential type it can only ever refuse. It would be
  dead code, testable only negatively, and its real logic depends on how the second method
  stores its state.
- **An `email` column on `user`.** When Google sign-in lands, email arrives on the identity
  row for display only — altinf's shape, and the right one for a table holding minors'
  data.

**Every foreign key is `user_id` from the start.** altinf's `google_identity` originally
joined on `username` and had to be migrated; there is no reason to repeat that.

### Account removal

Hard delete, in one transaction: the `user` row, its session tokens, its claim tokens.

`auth_event` rows survive and reference **only ids**, never names, so a deleted user renders
as "(deleted user)". The audit trail records what happened and who did it without retaining
who they were.

This is the account-side equivalent of the manifest reconciliation the README documents for
staff and alumni, and it is the same decision for the same reason. A graduating student
asking to be removed will make one request covering both; both paths must fully honour it.

The cost, accepted: usernames become reusable after deletion, and an audit trail referencing
a deleted user is partially opaque. At the scale of one team, neither outweighs honouring
the removal.

**Two acts the system refuses**, because both can leave the site with no way back in:

- **A user deleting their own account.** Removal is always performed by a `manage_users`
  holder, which also makes the path identical to the one a member already uses to request
  removal of their photo or alumni entry.
- **Demoting or deleting the last account holding `manage_users`.**

### Accessibility

The login, claim and user-management forms follow the pattern `contact_form_section.cpp`
already establishes: a real `<label>` bound with `setBuddy()`, errors carried in an element
the control names through `aria-describedby`, never signalled by colour alone, focus moved
to the error summary on failed submission, and confirmation announced through an ARIA live
region.

**Every form works with JavaScript disabled**, consistent with progressive bootstrap and
with the contact form.

### Error handling

| Condition | Behavior |
|---|---|
| Bad username or password | One generic message; dummy-hash path for unknown users; counted against both limiters |
| Rate limit tripped | Generic message that does not reveal which limiter fired; logged with the reason |
| Claim token unknown, expired, or spent | One identical "no longer valid" page for all three |
| Claim link opened and abandoned | Token not consumed; link still works until expiry |
| Session cookie invalid or expired | Treated as signed out; stale cookie cleared; no error shown |
| `/members` reached while signed out | Login form, not a 404 — the page is published |
| `--create-admin` for an existing username | Refuses, exits non-zero, prints why; no token minted |
| Any user attempts to delete their own account | Refused with an explanatory message |
| Last `manage_users` holder demoted or deleted | Refused with an explanatory message |
| Password fails the NIST checks | Field-level message naming the rule that failed; entered value not echoed back |
| Auth tables missing at boot | Migrator creates them; failure aborts boot, matching the front-loading in `main()` |

## Testing

**C++ unit tests** (Catch2, `:memory:` databases, following `tests/test_contact_db.cpp`):

- `capabilities_for()` as a table over all five roles, asserting that `mentor`, `student`
  and `parent` hold nothing.
- Password hash round-trip; wrong password rejected.
- Unknown username takes the dummy-hash path rather than returning early.
- Session token create, verify, expire, delete.
- Claim token: single use; expiry; **not** consumed on abandonment.
- Hard delete removes user, session tokens and claim tokens, leaving `auth_event` rows.
- Self-deletion refused for every role.
- Demoting or deleting the last `manage_users` holder refused.
- `has_usable_credential()` across the empty-password and set-password states.
- Password rules: length floor, common-password list, username containment.
- `rate_limiter` evicts empty deques.

**Widget tests** via `Wt::Test::WTestEnvironment`, following `tests/test_staff_section.cpp`:
`members_section` renders the login form when signed out, the account panel when signed in,
and the user list only when the session holds `manage_users`. This matters more than a
typical rendering test — here a rendering bug is an authorization bug.

**Per `CLAUDE.md`, every test above is verified by deleting the code it covers and
confirming the test fails.** That instruction exists because earlier rounds of this project
shipped tests that passed against broken code. Authentication is the worst place to repeat
that, and this is the one non-negotiable process requirement of the sub-project.

**Playwright e2e:**

- `/members` signed out shows the login form and no user list.
- Full cycle: claim → set password → sign in → sign out → prior session rejected.
- Invalid claim token renders the generic page.
- **The login form submitted with JavaScript disabled**, matching the existing contact-form
  spec.

**axe-core** across every new state: signed-out gate, account panel, admin user list, claim
page.

Worth noting explicitly: the tier-2 coverage hole recorded in `docs/known-issues.md` — that
alumni, staff and event renderers are only ever scanned in their empty state because real
people cannot exist in CI — **does not apply here.** Test accounts are not real people, so
they can be created freely in `global-setup.ts`. The auth UI gets genuine accessibility
coverage that the tier-2 renderers still lack.

## Documentation deliverables

- `README.md` — how to provision the first admin, how a member claims an account, and a
  correction: its "Where this is going" section currently describes sub-projects 2–4 as
  "deployment/cutover, content completion, and further features", contradicting both
  `CLAUDE.md` and the sub-project 1 spec.
- `docs/known-issues.md` — the `/members` placeholder entry retired; the rate-limiter
  eviction entry retired; anything this sub-project defers, added.
- `CLAUDE.md` — the reserved-slug list gains `claim`.

## Milestones

1. `src/auth/` entities, the `"auth"` migrator domain, and `user_db` with its unit tests.
2. Session tokens and cookie handling; `render_context` refactor; `northtown_app` restores
   a session before the first render.
3. `members_gate` renderer: login, sign-out, account panel.
4. Provisioning: claim tokens, `/claim/<token>`, `--create-admin`.
5. Admin user list: create, change role, delete, with the last-admin guards.
6. e2e and axe coverage across all new states; documentation.

Milestone 4 follows 3 so that claim redemption is built against a sign-in path already
proven to work. Milestone 5 is last of the functional work because it is the only place
where a bug escalates one user's authority over another's.

## Open Questions

- **Who runs `--create-admin`, and where.** It has to run on the host, which means rollout
  depends on the deployment that sub-project 1 deliberately stubbed. The Dockerfile is also
  recorded as never having been successfully built.
- **Password reset for a locked-out member** requires a coach to mint a fresh claim link.
  Workable at fifty people, and the clearest argument for prioritising outbound email as
  the next piece of work.
- **Whether parents need accounts at all.** The role ships; whether it is ever assigned may
  resolve itself once sub-project 3 gives it something to see.
- **How many coaches there are.** The role is deliberately narrow, so if it turns out that
  most mentors need to provision accounts in practice, the design is wrong about where the
  boundary sits rather than wrong about having one. That is visible from usage, not from
  this document.

## Decisions Made

| Decision | Choice | Rationale |
|---|---|---|
| Scope | Accounts and roles only | Contact inbox is CMS-shaped and belongs with sub-project 3; SMTP is a self-contained piece of work with a long tail |
| Auth implementation | Fresh `src/auth/`, altinf's mechanics | The dangerous primitives stay Wt's and OpenSSL's; the rest is sized to the decisions in this document |
| Not the Wt::Auth widget stack | Rejected | `AuthWidget` markup has been through neither accessibility gate, and `UserDatabase` has no role column |
| Behind the gate | The member's own account, nothing more | Honest about what exists; content behind the gate is sub-project 3 |
| Authority | Stored role, derived capabilities | Incoherent authority states are unrepresentable; later capabilities are one function edit |
| Roles shipped | All five: student, parent, mentor, coach, admin | Provisioning fifty people is the slow part; correct roles now beat re-tagging later |
| `coach` added beyond the spec's four | Provisioning is its own responsibility | FIRST already treats head coach as distinct from mentor; conflating it with mentoring or with site administration gets the authority boundary wrong in both directions |
| Mentors hold no capabilities | Deliberate | Being a mentor is not grounds for administering forty students' accounts; the subset who should are exactly who gets `coach` |
| Provisioning | Created by a `manage_users` holder, plus a single-use claim link | No password passes through a coach's hands; no public registration surface; no SMTP needed |
| Identity | Username and password | No external dependency; nothing breaks when a member leaves their school Google account |
| Second sign-in method | Designed for, not built | The invariant and the schema tolerance are cheap now; the guards are dead code until there is a second method |
| Removal | Hard delete, audit by id only | Matches the takedown guarantee the manifest path already makes for staff and alumni |
| Session lifetime | 14 days, absolute | Shared school computers; shorter than altinf's 30 on purpose |
| `Secure` cookie flag | Derived from URL scheme | Hardcoding it, as altinf does, silently breaks the documented local dev loop |
| Password policy | NIST SP 800-63B | Composition rules and forced expiry are known to produce weaker passwords |
| First admin | `--create-admin` in `main()` | Boot-time work fails at boot, not on a user's first request; reuses the claim path rather than adding a second mechanism |
