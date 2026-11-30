# Ask before removing your email

**From:** `docs/future-work.md`, "Ask before removing a password or an email address" (the email
half). A small change.

## Why

My account's email card removes the address on the first press of its button, with no undo. A
member who had confirmed the address has to add it again and confirm it by mail, and until then gets
no password reset link and no task summary emails. Deleting an account, a comment or a file already
asks first.

## What changes

- The button **"Remove my address" is renamed "Remove my email"** (`email-remove`, unchanged id,
  still destructive). It appears whenever the account has an address, confirmed or not.
- **Pressing it asks in place**, inside the card, the way deleting a comment does
  (`comment_thread.cpp`): the button is replaced by a question and two buttons, **Keep it**
  (secondary, first) and **Remove email** (destructive). Only Remove email calls
  `user_db::remove_email`; Keep it puts "Remove my email" back.
- **The question names the address and says what stops** (copy is the builder's, within this):
  - confirmed: "Remove ada@example.org from your account? Password reset links and task summary
    emails stop. To use it again you would add it and confirm it by mail again."
  - not confirmed: "Remove ada@example.org from your account? The confirmation link we sent will
    stop working."
- **After Remove email**, the card rebuilds with no address and announces "Email removed." through
  the card's status region; focus goes to the Email address field. **After Keep it**, focus returns
  to "Remove my email".
- The same server-side buttons work with and without JavaScript (Wt posts the press in plain HTML
  mode), so there is no popup, no new route and no page.

## Guarding against an accidental confirm

The partner's requirement: someone clicking "Remove my email" repeatedly, or pressing Enter or
Space repeatedly on it, must never confirm.

1. **Focus never lands on Remove email.** When the question appears, focus goes to **Keep it**
   (via `ui::focus_in_place`, since the focused button is removed under it). Repeated Enter or
   Space therefore presses Keep it, which brings back "Remove my email" with focus on it, which
   asks again: the keys cycle between asking and keeping and never reach Remove email, which comes
   after Keep it in the tab order.
2. **Remove email never sits where "Remove my email" was.** The question text takes the button's
   place in the card's flow, and the two buttons follow it, Keep it first. A second click at the
   same point lands on the question or on empty space, never on Remove email. An e2e test checks
   this geometrically at 390 and 1280: after the press, `document.elementFromPoint` at the centre
   of where "Remove my email" was is not Remove email, and the two boxes do not overlap.
3. **A press of Remove email within one second of the question appearing is ignored** (the
   question stays; nothing is announced). This covers what geometry cannot: a layout that shifts
   under a long address or a zoom level, and a double click whose second half arrives after the
   reflow. The time is measured on the server from when the question was built. One second is
   long enough for a double or triple click and short enough that a person who reads the question
   and decides is never refused; a refused press is simply pressed again.

## Approaches

1. **Ask in place (chosen).** One implementation for both modes, one accessibility state, the
   address in view beside the question, and the precedent of deleting a comment.
2. **Popup with JavaScript, a page of its own without** (`/account/email/remove`), as the
   future-work entry first described after `/account/password`. Rejected: a route, a page, two
   paths to test and two accessibility states for the same question.

## Constraints

- Every press re-checks the sign-in first (`ui::actor_check`'s call-site rule: return at once,
  nothing app-level after), Remove my email and Keep it included, as the existing button does.
- `ui::add_button` for every button; `ui::set_plain_text` for the question (the address is typed by
  the member); the question is a `role="group"` labelled by its paragraph, as the comment's is.
- The card exists only when mail is configured; nothing changes when it is not.
- New state in `e2e/specs/a11y-states.spec.ts`: My account with the removal question open, both
  palettes.

## Tests

- Unit (`tests/test_members_section.cpp`): the first press leaves the address in place and shows the
  question naming it; Keep it restores the button and the address; Remove email (pressed after the
  guard) removes it; a Remove email pressed inside the guard is ignored; the confirmed and
  unconfirmed questions say the two different things. The existing "email-remove" test changes to
  press both.
- E2e: the in-place flow with JavaScript (focus on Keep it after the press; Enter repeated three
  times on "Remove my email" leaves the address in place); the geometry check at 390 and 1280; the
  flow without JavaScript; the a11y state.

## Non-goals

- "Remove password": it never renders today and has no handler; it gets its confirmation with the
  second sign-in method that would let it render, and stays in `docs/future-work.md`.
- Undo after removal.

## Left to the builder

The exact copy within the lines above; how the guard's clock is injected for the unit test; where
the status announcement sits in the card.
