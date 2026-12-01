# The system actor, and known-issues' debt list audited

**From:** `docs/known-issues.md`, "Deferred technical debt": the `actor_id == 0` entry, and an audit
of the whole section against one definition. A small change.

## Why

**Technical debt is work that has to be done at some point.** The section had grown to hold paid
debts, deliberate design rules, testing notes and future work beside the two real debts, so it no
longer answered "what do we still owe?".

**`actor_id == 0` is the worst of the real debts, and worse than its entry says.** Inside
`user_db`, an actor id of `0` means "the system" and skips every authority check
(`actor_is_permitted_locked`, `actor_holds_capability_locked`, the ceilings in `create_user` and
`change_role`, `mint_claim_token`'s self-claim refusal). A signed-out session's
`session_data::user_id` is also `0`. A handler that forgets to check the sign-in before passing that
id therefore acts with full authority: the design fails open. The entry only warned against a row
hand-inserted with id 0.

## Goals

1. An actor id of `0` can never mean the system again, and a caller cannot write the mistake.
2. "Deferred technical debt" lists only debt. Everything else moves where a reader looks for it.
3. The clang-format debt becomes a design note now and future work later.

## Non-goals

- Stored data. `auth_event.actor_id = 0` stays "the system" in the history; no migration.
- Actor ids in other domains (`task_db`, `attendance_db`, `revision_db`). They record who did
  something; they do not grant authority.
- Running clang-format, or choosing a column limit.

## Approaches (the actor)

1. **A distinct type (chosen).** `auth::actor` is `actor::system()` or `actor::user(id)`, with no
   conversion from an integer, at every `user_db` entry point that takes an actor. The compiler finds
   every caller.
2. Separate system-only entry points (`create_user_as_system`, ...), with every public function
   refusing id `0`. Smaller diff, a doubled API, and a raw integer a future caller can still pass.
3. A named constant `system_actor = 0`. Cosmetic: the fail-open stays.

The partner chose 1.

## The design

**`src/auth/actor.hpp`**: `auth::actor`, a small value type.
- `actor::system()` and `actor::user(long long id)` are the only ways to make one; no public
  constructor from an integer, no implicit conversion.
- `is_system()`, and `user_id()` returning `std::optional<long long>` (empty for the system).
- For storage only, `stored_id()` gives `0` for the system and the id otherwise; it is the single
  place the integer encoding exists, used by `record_event_locked`.

**`user_db`** takes `auth::actor` wherever it takes `long long actor_id` today: `create_user`,
`mint_claim_token`, `set_email`, `remove_email`, `mint_verification_token`, `list_users`,
`list_users_with_capability`, `change_role`, `remove_user`, `set_attendance_editor`, and the private
`record_event_locked`, `actor_is_permitted_locked`, `actor_holds_capability_locked`. Every
`actor_id == 0` / `!= 0` test becomes `is_system()`. `actor_capabilities_locked` keeps a plain id (it
reads a row), called only for a user actor.

**`actor::user(0)` and any non-positive id fail closed**: the authority checks refuse it as
`not_permitted` (or the function's own refusal), never treat it as the system. No exception, so a
signed-out session's stray id is an ordinary refusal. *(Builder's call: refusing at the check rather
than at construction, so an id read from a session needs no try/catch.)*

**`manager_tally_locked(long long excluding_user_id)`** becomes
`manager_tally_locked(std::optional<long long> excluding)`, so "exclude nothing" is `nullopt`, not 0.

**Callers.** `--create-admin` (`main.cpp`) and `begin_password_reset` pass `actor::system()`, the
latter keeping its comment on why that is safe there. Screens pass `actor::user(...)` from the
session. Tests that create fixtures as the system pass `actor::system()`.

**Tests.** `actor::user(0)` refused by each gated entry point that previously treated 0 as the
system (`create_user`, `mint_claim_token`, `change_role`, `remove_user`, `list_users`,
`set_attendance_editor`); `actor::system()` still permitted where it was. Each new test is
confirmed failing against today's code (by temporarily mapping `actor::user(0)` to the system)
before it is trusted.

## The known-issues audit

"Deferred technical debt" keeps **only** the `actor_id == 0` entry, and once that closes, one line
saying the section is empty (rather than the section disappearing, so the next debt has a home).
The clang-format entry leaves it as described under clang-format below.

Everything else moves:

| Entry | Becomes |
|---|---|
| Un-delete, `upsert_media_item`, sRGB breakpoints, `BUILD_VERSION`, contact admin view, `--create-admin` on host, Enter submits sign-in, `change_role` validation, password reset (all closed) | Deleted. A fact still true moves to its topic's section: a restore refused while the slug is taken; `link-surface` at exactly 4.5:1 with no margin; a member with no confirmed email still needs a coach to reset, on purpose |
| `change_role`/`remove_user` nested refusal; `transaction_scope` | New section "By design: `user_db`'s transaction rules", text unchanged |
| Sign-in rate limiting per process, in memory | Same "By design" area, as a single-process deployment rule |
| `can_remove_credential` always false | Folded into `future-work.md`'s "Ask before removing a password" |
| `has_usable_credential` single question | The accounts material, as a note on how it works |
| Robot slugs and `legacy_redirects` | README's "add a robot" (or kept there if already covered) |
| e2e sign-in cap override | "Testing traps" |
| WText ordering | Deleted; `ui::set_plain_text` and CLAUDE.md enforce it |
| "Enter … check with real keyboard users" | A new "Hand checks before release" list, with board drag's real-phone long press |

**Two stale facts are corrected in the move**: the contact entry's "no outbound email, deliberately"
(sub-project 5 shipped mail; the inbox still stores every message) and the `can_remove_credential`
entry's "`.remove-credential` carries no colour class" (the button system made it destructive).

## clang-format

- A comment at the top of `.clang-format`: it describes a style this repository has never followed,
  `ColumnLimit: 0` un-wraps hand-wrapped lines, and it must not be run on the tree; see
  `docs/known-issues.md`.
- The known-issues entry moves to "By design" with its measurements, as option (b) taken.
- A `future-work.md` entry: when the repository gets its own remote, choose a real `ColumnLimit`,
  reformat the tree in one commit, and format automatically from then on.

## Left to the builder

The exact headings and placement of moved material, the actor type's spelling beyond what is named
here, and the order of commits (the actor and the documentation are separate commits).
