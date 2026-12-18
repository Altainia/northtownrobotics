# Attendance schedules and lettering — design

Approved in conversation 2026-12-17; written up for review.

## Intent

To letter, a student must be present at least 80% of the scheduled time. The coaches want the site to work that out:
a **master schedule** of the meetings students are expected at, each student's **trend** meeting by meeting, and a
list of the students **at risk** of missing the threshold as the schedule's end draws nearer, early enough to talk to
them. Today the site records door entries and derives visits, days and hours (`src/attendance/visits.hpp`) over the
school year (1 August to 31 July); nothing knows when a student was expected.

Students may see their own standing, but **never in their face**: some are motivated by it, others give up when
reminded they are behind. It is there only for a student who goes looking.

## Goals

1. Coaches create **schedules**. A schedule is a name, a threshold (80% to start), its **meetings** (a date, a start
   time and an end time, in the team's zone) and its **assigned students**, each with the date they were assigned
   from.
2. Meetings are added by **pattern** as often as wanted ("Mon, Wed, Sat, 3:00–6:00 pm, Jan 4–Apr 20"; then
   "Tuesdays, 6:00–8:00 pm, May 4–Dec 14" for off-season in the same schedule), and one at a time. A pattern only adds
   meetings; it is not kept. Any meeting can be edited or removed.
3. **Credit is time**: for each meeting, the minutes a student's visits overlap the meeting's window. Time outside a
   meeting earns nothing toward lettering.
4. Each student's **progress** per schedule: the percentage so far, the figures behind it, a bar per meeting, and the
   meetings listed.
5. Per schedule, the **at-risk list**: every assigned student, worst first, with what they still need.
6. A student sees their own progress only by opening a folded section on their own record.

## Non-goals

- Mail, bell notices or any alert about standing.
- A history log of schedule edits (the corrections log stays as it is).
- Export, printing, or a report for the school.
- Excused absences: a coach corrects entries as today; excusing a meeting for one student is future work if the
  school asks.
- Parents seeing anything new (they see no attendance today).

## Anti-goals

- A student's percentage or an at-risk warning anywhere a student lands without asking for it: their record's top,
  the bell, My account, a toast.
- A stored number that can disagree with the entries. Credit is derived on every read, as visits are.

## The rules

**Meetings.** A meeting is one local date with a start and an end on that date (end after start; no overnight
meeting). Within one schedule two meetings may share a date but may not overlap in time; a pattern skips any date
and time that would overlap an existing meeting and says how many it skipped. Times are wall times in
`attendance::team_zone()` (UTC when unset), so a daylight-saving change moves nothing a coach typed.

**Who is measured.** Only students (the Student role) can be assigned. An assignment has a **from** date, today by
default, any date the coach picks. A student is measured against the schedule's meetings on or after their from
date only. Removing an assignment removes the student from the schedule's figures entirely (nothing is kept). A
student removed from the site, or changed to any other role, has every assignment **deleted** in the same
write (as a role change clears a per-person grant); changing them back to Student restores nothing.

**Credit.** For a student and a meeting: the sum, over the student's visits on that date (from `derive_day`, so
voided entries, double presses and corrections count exactly as on the record), of each visit's overlap with the
meeting's window. A visit with no departure (a **forgotten sign-out**) credits **nothing** until a coach corrects the
day, while the day's paired visits keep their overlap (2:50–4:00 in, then 4:30 with no sign-out, credits 3:00–4:00
of a 3–6 meeting); the meeting is marked "Needs a sign-out" beside its credited time. A forgotten arrival that
begins after a meeting has ended does not touch that meeting. A visit still open after a meeting has ended (the student is still in the building, the day
`open` rather than forgotten) credits its overlap up to the meeting's end, since they were there throughout. A meeting still under way is **in progress**:
not counted in "so far" until its end time passes, and its open visit credits nothing until it is paired.

**Figures**, per student per schedule, over the meetings in their window:
- *Scheduled so far*: the length of every meeting that has ended.
- *Credited*: the student's credit on those meetings.
- *So far*: credited ÷ scheduled so far (no figure before the first meeting ends: "No meetings yet").
- *Still to come*: the length of every meeting not yet ended (in progress included).
- *Best possible*: (credited + still to come) ÷ (scheduled so far + still to come).
- *Needs of what's left*: (threshold × total − credited) ÷ still to come, where total is so far + still to come.

**Standing** (coaches only): **Can't reach** when best possible is below the threshold; **Close** when needs of
what's left is above 90%; **Met** when credited already reaches threshold × total (nothing left can lose it);
otherwise **On track**. After the last meeting ends the standing is final: **Lettered** or **Did not letter**.

## The screens

All server-built, working without JavaScript; dates and times through `display::` and the member's Dates and times
setting.

**Schedules** — `/attendance/schedules`, for `view_attendance` (coach, admin), linked beside the coach table and Team
by day. A list of schedules (name, first and last meeting, number of students, number Close or Can't reach) and
"+ New schedule". Each schedule's page, `/attendance/schedules/<id>`:
- its name and threshold (editable), its first and last meeting;
- **Delete schedule…**, asked first (`ui::confirm_popup`, or in place without JavaScript: "Delete <name>? Its
  meetings and assignments are removed. Attendance entries are not touched."), removing the schedule, its meetings and
  its assignments in one write;
- **At risk**: a table of every assigned student, worst first (Can't reach, then Close by need, then On track,
  then Met), columns Student (a link to their record), So far, Best possible, Needs of what's left, Standing;
- **Meetings**: by month, each date, time and length, with Edit and Remove; "Add meetings from a pattern…"
  (days of the week, start and end time, first and last date, a count of what it will add before it adds) and
  "Add one meeting…";
- **Students**: each assigned student with their from date, Change… and Remove; "Assign students…" (a list of
  Students not yet assigned, ticked, one from date for those ticked).
Every change re-checks the sign-in and `view_attendance` at the press; popups with JavaScript, pages without, as
the rest of the site.

**A student's progress** — on the coach's view of a record (`/attendance/student/<id>`), below what is there today,
one card per schedule the student is assigned to (the approved mockup): the headline percentage and "needs N% by
<last meeting>", the standing pill, the four figures (scheduled so far, credited, still to come, best possible), a
chart with a bar per meeting in the student's window (height the share attended; a dashed orange outline for "Needs
a sign-out"; a stub for absent; faint outlines for meetings to come; a dashed line at the threshold; a running
percentage line), and a table of recent meetings (date, scheduled time, credited time and share, or "Needs a
sign-out" / "Absent"), with "Correct…" leading to that day's correction for an `edit_attendance` holder, and
"Show all N meetings". The chart is built on the server like `day_chart.cpp`, with the table as its text.

**The student's own view** — on their own record (`/attendance/me`), after what is there today, a closed
`ui::add_disclosure`, "Lettering requirements", drawn closed on every visit and never remembered. Opened, it holds
the same card for each schedule they are assigned to, **without** the standing pill, the Close / Can't reach words
and the Correct… links, and with "Time after a sign-in that was never signed out counts as 0 until a coach fixes it. Ask a
coach if one is wrong." A student with no assignment sees no section at all.

## Approaches

1. **Schedules store their meetings; credit is derived on every read** (chosen). Corrections, edits and
   assignment dates show at once everywhere and nothing stored can drift. The work per view is small at the team's
   size (dozens of students, about a hundred meetings).
2. Store each student's credit per meeting and update it on every change: faster reads, but every correction,
   edit and late sign-out must remember to update it, and one missed path leaves a wrong percentage nobody sees.
3. Keep each pattern as a standing rule: ruled out by the coaches, who want patterns only to fill in dates.

## Constraints

- New tables in the `attendance` domain (schedule, meeting, assignment): the domain's first migration, with
  `sqlite_master` guards and the migrator's backup (CLAUDE.md, the database paragraph).
- Nothing mounted under `/attendance/schedules/` (the `/attendance` trap); the routes are `northtown_app`'s, the
  ordinary 404 for anyone without `view_attendance`.
- The calculation is a pure function over meetings, an assignment and `derive_day` results, unit-tested with no Wt.
- `docs/attendance-terminal-protocol.md` is unaffected (no endpoint change).

## Calls made for the coaches (theirs to correct)

- Schedules live at `/attendance/schedules`; whoever can see the coach table manages them.
- Each schedule's threshold is its own, starting at 80%.
- "Close" means needing more than 90% of the remaining time.
- A meeting in progress is not yet counted; overlapping meetings in one schedule are refused.

## Left to the builder

Table and column names; the forms' ids (following `attendance-*` spelling); how the chart scales with many
meetings (a scrolling region is fine); the at-risk table's sort among equals; the axe states for the new popups.
