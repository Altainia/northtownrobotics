# Students have no email address (design, short)

## Why

District policy forbids communicating with students except through a district-controlled email, and
the team's mail is not one. The site must therefore never send mail to a student: not a password
reset, and not any other mail. Mentors are all adults (a district student is always a Student on the
site), so the rule follows the role.

## Approaches

1. **Coaches do every password reset.** Simple, but leaves every other mail to students in place (the
   verification mail, the task digest, the password-changed and sign-in-change notices), and takes the
   expected email reset away from parents and mentors, who are rarely at practice.
2. **A Student account cannot hold an email address (chosen).** Every mail path already skips an
   account without a verified address (mail is optional by design), so this one rule stops all mail to
   students, keeps email reset for everyone else, and adds no new reset path: the coach's existing new
   claim link and QR (Manage) is a student's reset.
3. A per-account "No email" flag set by a coach. Not needed: the policy follows the Student role.

## The design

- **Who:** the Student role, and only it. Mentors, parents and coaches are unchanged.
- **Write-time rule:** `user_db`'s email write refuses a Student account (a forged post included), with
  a sentence such as "Student accounts don't have an email address. Ask a coach if you need a new link
  to sign in." No mail is composed or queued for a Student under any path (checked where mail is
  queued, so a new mail kind cannot slip past).
- **Role change to Student:** clears the address and its verified state, spends any pending
  verification token, and drops that account's unsent outbox rows, in the role change's own write
  (the same place the drafting and task grants are cleared). A change away from Student adds nothing:
  the person may add an address afterwards.
- **My account:** for a Student, no email card or form; the Signing in card says "Ask a coach if you
  need a new link to sign in." Task board notifications: the digest settings are not offered to a
  Student (the bell and `/notifications` are unchanged).
- **"Forgot your password?":** unchanged behavior (a Student has no address, so it refuses as for any
  account without one, never saying whether the account exists); the page adds one line: "Students:
  ask a coach for a new link."
- **Manage:** unchanged; a coach's "New claim link" is the Student's reset. Manage shows no email row
  for a Student if it shows one for others.
- **Google sign-in:** unchanged. `google_email` is displayed only and never mailed.
- **No data migration:** the site has never been deployed; a development database is recreated.

## Non-goals

No new reset flow, no per-account flag, no change to what coaches, mentors or parents receive.

## Left to the builder

Exact copy placement, ids, and which existing tests change; e2e and a11y-states coverage of the
Student's My account and the Forgot page line; screenshots at 390 and 1280.
