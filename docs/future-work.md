# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

## Ask before removing a password or an email address

**From:** the button system's final review, which made both buttons destructive but left what they
do unchanged. My account's "Remove my address" (`email-remove`, `members_section.cpp`) removes the
address on the first press, with no confirmation and no undo; a member who had verified it has to
add it and confirm it by mail again. Deleting an account, a comment or a file each asks first. The
change: a confirmation (a popup with JavaScript, a page of its own without, like
`/account/password`) naming the address and saying that mail to it stops, with a destructive
"Remove address" and a secondary "Keep it". "Remove password" (`remove-credential`) needs the same
before it can ship, but today it never renders (`can_remove_credential` always says no, because a
password is the only way to sign in) and has no handler; build its confirmation with the second
sign-in method that would let it render. Each new state goes in `e2e/specs/a11y-states.spec.ts`.
