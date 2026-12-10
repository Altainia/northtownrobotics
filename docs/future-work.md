# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

## Replying to a contact message from the site

Today (spec `2026-12-02-admin-polish-design.md`) "Reply by email" opens the coach's own mail app. The
next step, if the team wants a shared record of who answered and what they said: a reply box on the
message, sent through the outbox from `NORTHTOWN_SMTP_FROM` with a `Reply-To` of the team address
(the mail layer has no `Reply-To` yet), stored in a new contact table under the message (once the site
is live, a contact migration guarded on `sqlite_master`), shown to every inbox reader, and marking the message handled.
Offered only when mail is configured. Inbound mail threading was considered and rejected: new
infrastructure and spam handling for little over this.
