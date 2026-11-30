# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

## Ask before removing a password

**From:** the button system's final review, which made My account's "Remove password"
(`remove-credential`, `members_section.cpp`) destructive but left what it does unchanged. Today it
never renders (`can_remove_credential` always says no, because a password is the only way to sign
in) and has no handler. Build it with the second sign-in method that would let it render, and have
it ask first the way "Remove my email" does: in place, naming what stops, Keep it first and taking
the focus, and a confirming press within a second of the question ignored (spec
`2026-11-30-confirm-remove-email-design.md`). Its state goes in `e2e/specs/a11y-states.spec.ts`.
