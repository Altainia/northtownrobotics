import { expect, type Page } from '@playwright/test';

import { loadSqlite } from './mail-outbox';
import { serverDatabaseFile } from './playwright.config';
import { expectToast } from './toasts';
import { clickSettled, gotoSettled, setForm } from './wt-helpers';

// Lettering schedules (src/attendance/schedule_page.cpp, schedules_view.cpp):
// one wording of making a schedule, its meetings and its students, with
// JavaScript, for every spec that needs one; and the cleanup that removes one
// whatever a failed test left.

/**
 * "+ New schedule" from the list, through its popup; answers the new
 * schedule's id, read from the page it lands on.
 */
export async function newSchedule(page: Page, name: string): Promise<string> {
  await gotoSettled(page, '/attendance/schedules');
  await clickSettled(page, '#attendance-schedule-new-open');
  await expect(page.locator('dialog#attendance-schedule-dialog[open]')).toBeVisible();
  await expect(page.locator('#attendance-schedule-name')).toBeFocused();
  await expect(page.locator('#attendance-schedule-threshold')).toHaveValue('80');
  await page.locator('#attendance-schedule-name').fill(name);
  await clickSettled(page, '#attendance-schedule-create');
  await expect(page.locator('#attendance-schedule-heading')).toHaveText(name);
  const id = new URL(page.url()).pathname.match(/^\/attendance\/schedules\/(\d+)$/)?.[1] ?? '';
  expect(id).toMatch(/^\d+$/);
  return id;
}

/**
 * A schedule's Students or Dates tab, pressed unless it is the one showing.
 * The page is on the schedule.
 */
export async function scheduleTab(page: Page, which: 'students' | 'dates') {
  const tab = page.locator(`#attendance-schedule-tab-${which}`);
  if ((await tab.getAttribute('aria-current')) !== 'page') {
    await clickSettled(page, `#attendance-schedule-tab-${which}`);
  }
  await expect(tab).toHaveAttribute('aria-current', 'page');
}

// Opens one of a schedule page's folds (At risk, `attendance-at-risk-fold`, or
// a month, `attendance-meetings-<yyyy>-<mm>-fold`) by its summary, as a person
// does, when it is drawn closed. With or without scripts: a <details> opens in
// the browser.
export async function openScheduleFold(page: Page, foldId: string) {
  const details = page.locator(`#${foldId} > details`);
  if ((await details.getAttribute('open')) === null) {
    await page.locator(`#${foldId} > details > summary`).click();
  }
  await expect(details).toHaveAttribute('open', /.*/);
}

/** One meeting through the Dates tab's Add one meeting… popup. The page is on the schedule. */
export async function addMeeting(page: Page, day: string, start: string, end: string) {
  await scheduleTab(page, 'dates');
  const dialog = page.locator('dialog#attendance-schedule-dialog');
  await clickSettled(page, '#attendance-meeting-new-open');
  await expect(dialog).toBeVisible();
  await expect(page.locator('#attendance-meeting-date')).toBeFocused();
  await setForm(page, [
    ['#attendance-meeting-date', day],
    ['#attendance-meeting-start', start],
    ['#attendance-meeting-end', end],
  ]);
  await clickSettled(page, '#attendance-meeting-add');
  await expect(dialog).toBeHidden();
  await expectToast(page, 'Added the meeting.');
}

/**
 * One extra-credit window through the Dates tab's Add extra credit… popup;
 * answers the new window's id, the one row id the Dates tab did not have
 * before. The page is on the schedule.
 */
export async function addExtraCredit(page: Page, day: string, start: string, end: string): Promise<string> {
  await scheduleTab(page, 'dates');
  const rowIds = () =>
    page
      .locator('#attendance-meetings tr[id^="attendance-extra-"]')
      .evaluateAll((rows) => rows.map((row) => row.id.replace(/^attendance-extra-/, '')));
  const before = await rowIds();
  const dialog = page.locator('dialog#attendance-schedule-dialog');
  await clickSettled(page, '#attendance-extra-new-open');
  await expect(dialog).toBeVisible();
  await expect(page.locator('#attendance-extra-date')).toBeFocused();
  await setForm(page, [
    ['#attendance-extra-date', day],
    ['#attendance-extra-start', start],
    ['#attendance-extra-end', end],
  ]);
  await clickSettled(page, '#attendance-extra-save');
  await expect(dialog).toBeHidden();
  await expectToast(page, 'Added the extra-credit window.');
  const added = (await rowIds()).filter((id) => !before.includes(id));
  expect(added).toHaveLength(1);
  expect(added[0]).toMatch(/^\d+$/);
  return added[0];
}

/** Assigns one student from `from` through the Students tab's Assign students…. The page is on the schedule. */
export async function assignStudent(page: Page, studentId: string, from: string) {
  await scheduleTab(page, 'students');
  const dialog = page.locator('dialog#attendance-schedule-dialog');
  await clickSettled(page, '#attendance-assign-open');
  await expect(dialog).toBeVisible();
  await setForm(page, [
    [`#attendance-assign-student-${studentId}`, { checked: true }],
    ['#attendance-assign-from', from],
  ]);
  await clickSettled(page, '#attendance-assign-save');
  await expect(dialog).toBeHidden();
  await expectToast(page, 'Assigned 1 student.');
}

/**
 * Removes the schedule called `name`, its meetings, its extra-credit windows
 * and its assignments, when there is one. Straight from the server's
 * database: nothing on the server holds the schedules in memory, and the
 * screens do not update in place, so a page drawn after this reads the rows as
 * they are. (A schedule's own Delete
 * schedule… is what the tests themselves press; this cleans up whatever a
 * failed test left, whatever state its page was left in.)
 */
export async function deleteScheduleIfPresent(page: Page, name: string) {
  const db = new (loadSqlite().DatabaseSync)(serverDatabaseFile);
  try {
    db.exec('PRAGMA busy_timeout = 10000');
    const rows = db.prepare('select id from attendance_schedule where name = ?').all(name) as { id: number }[];
    for (const { id } of rows) {
      db.prepare('delete from attendance_meeting where schedule_id = ?').run(id);
      db.prepare('delete from attendance_extra_credit where schedule_id = ?').run(id);
      db.prepare('delete from attendance_schedule_student where schedule_id = ?').run(id);
      db.prepare('delete from attendance_schedule where id = ?').run(id);
    }
  } finally {
    db.close();
  }
  if (!page.isClosed()) {
    await gotoSettled(page, '/attendance/schedules');
    await expect(page.getByRole('link', { name, exact: true })).toHaveCount(0);
  }
}
