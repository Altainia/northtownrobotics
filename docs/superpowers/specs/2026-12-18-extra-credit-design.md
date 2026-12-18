# Extra credit on a lettering schedule

Draft 2026-12-18. This follows the attendance-lettering spec (`2026-12-17-attendance-lettering-design.md`) and the
schedule-tabs spec (`2026-12-18-schedule-tabs-design.md`), and adds to them.

## Why

Sometimes a few students find they are free on a day with no practice and talk a coach into a last-minute one. Those
students should get credit for the time they come. Everyone else had no notice, so the practice must not count against
them. A coach should be able to record this without adding a meeting to the schedule, because a meeting raises everyone's
scheduled time.

## What the partner decided

- **An extra-credit window** is one date, a start time and an end time, on **one schedule**, the one the coach picks. It
  is added from that schedule's Dates tab, and counts only on that schedule.
- **It lists no students.** Every student assigned to the schedule on that date (their from date on or before it) gets
  credit for the time they were present during the window. A student assigned later gets nothing for it.
- **Presence is the same as for meetings**: the day's visits from the door terminal and from a coach's corrections (for
  example, when the group worked somewhere other than the lab).
- **Time inside one of the schedule's meetings is not extra.** The student was expected there anyway, so that part is
  left out (the meeting already credits it).
- **Overlapping windows count once.** Two windows covering the same minutes give those minutes once.
- **A window may fall outside the schedule's first and last meetings.**
- **Extra credit adds to credited time only, never to scheduled time.** So nobody who stayed home loses anything, and a
  student's percentage can go above 100%. Their standing is then simply Met.

## Calls I made (the partner did not object, or did not say)

- A forgotten sign-out counts 0 for extra credit until it is corrected, as for a meeting.
- A window is shown on the Dates tab in its month, labelled "Extra credit", with Edit and Remove like a meeting.
- The coach's card and the student's fold list extra-credit windows with the minutes earned.
- A window must be on one day, with the end after the start (as a meeting). It may not be wholly covered by the
  schedule's meetings when it is added or edited ("This time is all inside meetings, so it adds no extra credit."). A
  window partly inside a meeting is accepted. If meetings later cover it, it stays, and its row says so.
- Credit from a window counts once the window has ended. An open visit (still in the building) credits up to the
  window's end once it has ended, as for a meeting.
- Nothing about extra credit is mailed, put in the bell, or shown to parents. This is the same as for the rest of
  lettering.
- **The chart.** Its bars stay one per meeting. Its running line includes extra credit from that day on. A schedule with
  extra credit adds the legend line "Includes extra credit".

### Settled for the builder (my calls, after a builder's read)

- **Met before the end.** `standing_of` is unchanged. Met while meetings are still to come means credited ≥ threshold ×
  (scheduled so far + still to come), the whole schedule's goal, as today. Extra credit can bank that early. A student at
  120% so far who has not banked the whole goal stays On track or Close, as the existing rule decides.
- **Clock.** A window is stored and read exactly as a meeting: local wall-clock minutes on its date, made instants
  through `window_of`'s rule in the team's zone (`choose::earliest`; a time the spring change skips is the transition
  instant). One that the change makes zero seconds long is refused `bad_times`. With the zone unset, the screens show
  `add_no_zone` as now.
- **Correct… on a window's row** opens the same day popup (`#correct-dialog`) for that date; corrections are per day,
  never per window.
- **From date.** A student earns a window only when their from date is on or before the window's date (whole days, as for
  meetings).
- **Order within a day** for the per-window minutes is start, then id: the Dates tab's order.
- **Meetings added later** (one, or a pattern) are never refused or warned for covering a window; the row's note says so.
- **Limits.** At most 1,000 windows a schedule, apart from the 1,000 meetings, refused with a sentence of its own.
- **The chart's running line** has a point per meeting only. A window's credit joins the line at the first meeting on
  or after its day, or at the last meeting for a window after them all. "Includes extra credit" in the legend says so.

## Approaches

1. **A table of its own, and a separate pure function. (Chosen.)**
   - Storage: `attendance_extra_credit` (id, schedule_id, day, start, end), added as attendance v3 under a
     `sqlite_master` guard. The migrator backs the database up first.
   - Calculation: `extra_credit_for(windows, meetings, day_record, now, zone)` works out the windows' union, minus the
     meetings, intersected with the day's visits.
   - Its total is added to `figures::credited` and nowhere else.
   - Scheduled time cannot pick extra credit up by accident, because nothing that sums meetings ever sees a window.
2. **A flag on `attendance_meeting`.** This needs fewer tables. But every reader of meetings would then have to remember
   to skip flagged rows: the scheduled sums, `plan_pattern`'s overlap check, the at-risk table, the first and last dates,
   and the month counts. Missing one quietly penalises the whole team, which is the outcome the partner wants to
   prevent.
3. **A correction-style grant per student.** This was rejected by the partner's own rule: a window names no students.

## How it works

### Rules (pure, in `src/attendance/lettering.{hpp,cpp}`)

- `struct extra_credit { long long id; year_month_day day; minutes start, end; }`. It is a new type, not a `meeting`.
- `extra_credit_for(...)` answers, for one student and one day:
  - the seconds credited;
  - whether a forgotten sign-out took any of it;
  - for each window, the seconds earned, so the card can list each window. Where two windows share minutes, each
    window's row shows only the minutes not already counted by an earlier window that day, ordered by start then id, so
    the rows add up to the total.
- `results_for` gains the windows. The students' figures gain:
  - `extra_credited` (seconds);
  - `extra_windows` (the per-window results, from the student's from date on).
- `credited` includes `extra_credited`.
- `so_far_percent`, `best_possible_percent` and `needs_percent` keep their formulas. Because extra credit raises credited
  and never scheduled, so far can exceed 100, and the need falls.
- `standing_of` needs no new rule. Met is reached by credit alone, either banked while meetings are still to come or at
  the end.
- A schedule with no meetings stays **No meetings**, even when extra credit exists. The card still lists the windows.

### Storage (`attendance::schedule_db`)

- New functions: `extra_credit_of(schedule_id)` (ordered by day, start, id), `add_extra_credit`,
  `update_extra_credit` and `remove_extra_credit`.
- Each write is one immediate transaction. It re-reads the schedule's meetings under the lock for the "wholly covered"
  refusal.
- `remove(schedule)` deletes the schedule's windows in the same write.
- The refusals reuse `schedule_error` where they fit (`bad_times`, `not_found`), plus one new value, `all_in_meetings`.

### Screens

- **Dates tab.**
  - "Add extra credit…" goes beside "Add one meeting…". It opens a popup with Date, Starts and Ends, built in the
    screen's constructor. Without scripts it is the page `/attendance/schedules/<id>/extra/new`.
  - Each window is a row in its month among the meetings, ordered by time. It carries an "Extra credit" tag and Edit and
    Remove. Remove asks first through the screen's `confirm_popup`, or in place without scripts.
  - Without scripts, a window's page is `/attendance/schedules/<id>/extra/<eid>`.
  - Both new routes go in both of `make_schedules_view`'s switches. Every press returns to Dates.
  - A month summary's count names both kinds: " (8 meetings, 1 extra credit)".
  - A month holding only extra credit is still drawn, and opens by the same rule as any month.
  - A row whose time now lies wholly inside meetings adds "Inside a meeting: adds nothing".
- **Facts line.** It adds ", N extra-credit windows" when there are any. A window does not move the schedule's first and
  last dates.
- **Coach's card and student's fold.**
  - The figures include extra credit.
  - Recent meetings, and the "Show all" table, list each ended window that earned the student something. The row shows
    the date, the time, "Extra credit" and the minutes earned (for example "1 h 20 min"). No percentage is shown,
    because a window is not a share of anything.
  - A line under the figures reads "Includes 1 h 20 min of extra credit." when there is any.
  - The coach's Correct… is offered on these rows as on meetings.
- **At-risk table and schedules list.** These read standing through the same figures, so they change with no work of
  their own.

## Non-goals

- Naming students on a window.
- Extra credit that counts on more than one schedule.
- Extra credit that raises scheduled time.
- Mail, the bell, toasts for other people, or anything a parent sees.
- A History record. Schedules have none.

## Testing

- Unit tests for `extra_credit_for`:
  - a window outside every meeting;
  - a window partly inside a meeting;
  - a window wholly inside a meeting;
  - two overlapping windows;
  - a forgotten sign-out;
  - an open visit before and after the window ends;
  - a student assigned after the window's date;
  - a window across the spring and autumn clock changes.
- Unit tests for the figures above 100%, and for Met.
- Store tests for the add, edit and remove refusals under the lock, and for a schedule's delete taking its windows.
- A migration test from a v2 database.
- e2e:
  - adding, editing and removing a window, with and without scripts;
  - a student's card and fold showing the minutes;
  - a11y states for the popup, a Dates month with a window, and a card with extra credit;
  - the new routes in the sideways-scroll list.
