# A schedule in two tabs, Met and Not met, and the lettering follow-ups

Approved 2026-12-18. This follows the attendance-lettering spec (`2026-12-17-attendance-lettering-design.md`) and changes
it where it says so.

## Why

The partner looked through the seeded test site before demoing lettering to the coaches. A schedule's page is one long
column: the at-risk table, every month of meetings and the students all at once. Most of it needs no action on most days.
Two words also claim more than attendance can know: lettering weighs more than attendance, so the site must never say a
student "lettered" or "did not letter". Smaller findings ride along.

## Goals

1. **Two standings renamed.** Attendance can only say whether a student met the attendance requirement.
   - "Lettered" is gone. A schedule that has ended says **Met** for a student whose credit reached the threshold. That
     is the same word as during the schedule, when Met means the student has already banked enough to reach it.
   - "Did not letter" becomes **Not met**.
   - The standings are now No meetings, Can't reach, Close, On track, Met and Not met.
   - The slugs follow: `met` covers both cases, and `not-met` replaces `did-not-letter`.
   - The schedules list's "Behind" column counts Close, Can't reach and Not met.
2. **Met looks different from On track.**
   - On track keeps its pale green tint.
   - Met is a solid green pill with white words and a check (✓, `aria-hidden`; the word carries the meaning).
   - New colour roles and contrast pairs are added in both palettes, by the usual procedure.
   - Close (amber tint), Can't reach and Not met (red outline) and No meetings (grey) are unchanged.
3. **A schedule's page has two tabs, Students and Dates.**
   - The heading, the facts line, Edit and Delete schedule… stay above the tabs.
   - **Students** is `/attendance/schedules/<id>`, the default. **Dates** is `/attendance/schedules/<id>/dates`.
   - The tabs are page links (`ui::page_link` with `ui::in_session`), the current one `aria-current="page"`, drawn like
     the attendance frame's tabs.
   - Every existing sub-route is unchanged.
   - Where a press goes afterwards:
     - A meeting's add, edit or remove, and the pattern, return to Dates.
     - Assign, Change… and Remove return to Students.
     - Edit name and threshold returns to the tab it was opened from (Students without scripts).
   - `/dates` goes in both of `make_schedules_view`'s switches, so the no-zone screen and the 404 rules cover it. It is
     added to the a11y states and the sideways-scroll routes.
4. **Students tab: the at-risk table folds.**
   - "At risk" is a `ui::add_disclosure` (`#attendance-at-risk-fold`). Its summary holds the `h3` "At risk", then a count
     per standing present, each a small pill in that standing's colours: "2 Close", "1 Can't reach", "9 On track",
     "3 Met".
   - The counts come in the order Close, Can't reach, Not met, On track, Met, No meetings, and a count of 0 is left out.
   - The counts are visible text, so a screen reader hears them with the summary.
   - It is drawn **open when any student is Close**, and closed otherwise. When everyone is On track, Met or Can't
     reach, there is nothing a coach needs to do, or can do.
   - With no students assigned, the section reads "No students are assigned yet." and is not a disclosure.
   - The students table and Assign follow it, not folded, last on the tab.
5. **Dates tab: each month folds.**
   - Each month is a `ui::add_disclosure` (`#attendance-meetings-<yyyy>-<mm>-fold`). Its summary is the `h4` month name
     and its count, " (8 meetings)".
   - Months before the current month are drawn closed, and the current month open.
   - The month after is open too, when the seven days from today (today and the six after it) reach into it. Any later
     month is closed.
   - "Current" and "today" are in the team's zone.
6. **Today is marked on the Dates tab.**
   - A meeting today has its row tinted with the `timeline-today` role, and a visible "Today" tag before its date.
   - With no meeting today, a row "Today — no meeting" sits in today's place among the current month's rows, when that
     month is drawn. With no month drawn for today, nothing is added.
7. **A fold the person opens or closes is kept while they stay on the page.**
   - This covers the at-risk fold and every month. It is kept until they navigate away, and never stored.
   - It uses `section_drag.js`'s one toggle listener (its `FOLDS` table), as `/admin/documents`' headings do.
   - Wt cannot create a `<details>` in an Ajax update, so a redraw builds the tab in a new container.
8. **The threshold is a number field.**
   - It is `type="number"`, `min="1"`, `max="100"`, `step="1"`, still read on the server by the same rule.
   - Its label is "Attendance required (% of scheduled time)", because "needed to letter" claims more than attendance
     decides.
9. **Notifications page: attendance and documents.**
   - `/notifications` starts with the notices the bell holds that are not task notifications. "Attendance" comes
     first: each forgotten sign-out, worded and linked as in the bell. Then "Documents": the documents-highlighted
     notice, as in the bell.
   - Each group is an `h2` group like a task's, drawn only when it has a row, and the page's empty state counts them.
   - They are not read or unread rows. "Mark all as read" and "Show read notifications" do not touch them. They go
     as they do from the bell: the day is viewed or corrected, or `/documents` is opened.
   - The page's access is unchanged (`use_task_board`).
10. **The lettering leftovers.**
    - **A pattern whose every date falls when the clocks go forward** is refused with its own sentence: "No meetings
      to add: every date falls in the hour the clocks skip." The overlap sentence is kept for overlaps. When both
      happen, the sentence names both counts.
    - **The schedule forms' Save follows the form** (`ui::track_dirty` and `ui::follow_dirty`): New schedule, Edit name
      and threshold, a meeting's edit, and Change… the from date. Save is disabled while nothing has changed, and a
      change undone is no change.
    - **A chart bar's tooltip sits over its bar** with scripts, placed by `tooltip.js` as icon tooltips are. This
      applies to both the lettering chart and Team by day's chart, which share the rule. Without scripts the
      stylesheet's placement stands.
11. **The document form's "A file" / "A link" choice is one row**, side by side at every width.

## Non-goals

- No lettering verdict anywhere, and no "excused" standing.
- No new mail, bell or toast about standing.
- No live updates on the schedules screens.
- Fold state is not stored across visits.

## Left to the builder

- How the tab bar is drawn: reuse the attendance frame's tab helper if it fits, and never make a second copy of it.
- The exact roles' colours, as long as they pass the contrast gate in both palettes.
- Test names.
