# Dates and times on the rest of the site — design

Closes the "Dates and times on the rest of the site" entry in `docs/future-work.md`.

## Intent

A member's "Dates and times" setting (date order and 12/24-hour clock, or the browser's) already
governs attendance, the task board's cards and page, board settings, My account, `/admin/accounts`
and the admin overview. Everywhere else still prints its own hand-written format, so the same
member reads "Nov 19, 7:02 pm" on one screen and "2026-11-20 01:02" on the next. Every date and
time a person reads should go through `src/display/date_format.hpp`.

## Goals

- Every remaining human-readable date and time goes through `display::`, in the reader's format.
- Times on those screens are shown in the team's zone, not raw UTC (see "The zone fix").
- The task digest email uses its recipient's saved setting.

## Non-goals

- Machine-readable values stay as they are: `datetime` attributes on `<time>`, date `<input>`
  values (`yyyy-MM-dd`), `task_db`'s stored strings, `team_clock`'s ISO day, and
  `manifest_writer`'s backup file names.
- Month and weekday names stay English (as `date_format.hpp` already says).
- No new setting, no change to how the setting is chosen or saved.

## Anti-goals

- A second formatter or a hand-written month/weekday name anywhere in a screen.
- A widget reaching into `WApplication::instance()` for the format: `src/display/` stays pure and
  widgets stay unit-testable with an injected format.

## Approaches

1. **Inject the format and zone, as the task page does (chosen).** Each screen gets
   `render_context::formats` and the team zone through its constructor; the two digest composers
   take a `display::date_format` parameter; the mail thread resolves each task-digest
   recipient's saved setting. This is the established pattern, and the partner picked it.
2. A session accessor each widget calls itself. Rejected: breaks `src/display/`'s purity and makes
   widget tests need a live application.
3. Storing a formatted string with each date. Rejected: stale the moment a member changes the
   setting.

## Decided

**Email.** The task digest goes to one member's verified address, so it uses that member's saved
setting; a member who never chose one gets the site default, `display::date_format{}` (month
first, 12-hour) — an email has no `Accept-Language` to fall back on. The contact digest goes to
`NORTHTOWN_CONTACT_NOTIFY_TO`, a team address that is not one account, so it always uses the
default; matching it to an account with the same address would let one coach's choice decide the
format for everyone reading the team inbox.

**The zone fix.** History, the inbox (list and message page), the bell's contact messages and the
notifications page print the stored UTC `WDateTime` with no conversion, so an evening message
reads as the next morning. They move to the team zone (`team_zone()`, what the task page and
admin overview already use) in the same change.

**Per site** (with the `display::` call each gets):

| Where | Today | Becomes |
|---|---|---|
| `admin/history_view.cpp` revision "When" | `yyyy-MM-dd HH:mm`, UTC | `short_date_time` |
| `admin/inbox_view.cpp` list "Received" | `yyyy-MM-dd HH:mm`, UTC | `short_date_time` |
| `admin/inbox_view.cpp` message "Received" | `yyyy-MM-dd HH:mm`, UTC | `date_time` (full date: it is the record) |
| `admin/attachment_review.cpp` caption | `d MMM yyyy, HH:mm` | `short_date_time` |
| `admin/media_worklist.cpp` `format_modified` | `%Y-%m-%d %H:%M UTC` | `short_date_time` in the team zone |
| `tasks/notification_badge.cpp` contact time | `yyyy-MM-dd HH:mm`, UTC | `short_date_time` |
| `tasks/notifications_view.cpp` entry | `d MMM yyyy, HH:mm` | `short_date_time` |
| `tasks/timeline_view.cpp` caption | `d MMMM yyyy` to `d MMMM yyyy` | `date_range` |
| `tasks/timeline_view.cpp` day headers | `ddd d` | new helper, below |
| `widgets/schedule_section.cpp` event date | `dddd, MMMM d, yyyy` | `long_date` |
| `mail/task_digest.cpp` item time | `HH:mm` | `clock` |
| `mail/contact_digest.cpp` item | `yyyy-MM-dd HH:mm` | `short_date_time` |

`comment_thread.cpp`'s visible time already goes through `activity_time`; only its `datetime`
attribute uses `toString`, which stays.

**One new helper.** `display::short_weekday_name(std::chrono::weekday)` ("Mon"), beside
`weekday_name`, for the timeline's "Mon 30" headers. The day number carries no order, so the
header is the same in every setting; the helper exists so no screen writes a weekday name.

**Signed-out readers.** The public schedule is read signed out; `render_context::formats` is
already the browser's order there, so nothing extra.

## Left to the builder

- Whether `schedule_section` converts `starts_at` by zone: check how the event editor stores it
  (a local wall time or UTC) and keep the date the editor entered.
- The mail thread's lookup of a recipient's setting (`auth::display_prefs` by user id), and how
  the task digest's recipient row carries the id.
- Unit tests per site: inject a day-first, 24-hour format and assert the text; for the zone fix,
  a UTC instant late in the evening that lands on the previous day in the team zone. Update any
  e2e assertion that pins an old format.
- On merge: remove the `docs/future-work.md` entry, and update `CLAUDE.md`'s `date_format`
  paragraph ("the mail digests, the public schedule … still print their own").
