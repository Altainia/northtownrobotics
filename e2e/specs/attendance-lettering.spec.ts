import { test, expect, type Browser, type BrowserContext, type Locator, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';
import path from 'node:path';

import { letteringAdminClaimLinkFile, letteringAdminCredentials } from '../playwright.config';
import { CLAIM_LINK, accountId, allowAttendanceEditing, createAccount, deleteAccountIfPresent } from '../accounts';
import { claimAccount } from '../claim-flow';
import { clickSettled, gotoSettled, holdLiveTicks, markUnscripted, setForm, submitForm } from '../wt-helpers';
import { expectTabKeepsPlace } from '../scroll-watch';
import { expectToast, toast } from '../toasts';
import {
  addExtraCredit,
  addMeeting,
  assignStudent,
  deleteScheduleIfPresent,
  newSchedule,
  openScheduleFold,
  scheduleTab,
} from '../schedules';

// Lettering schedules (spec 2026-12-17-attendance-lettering-design.md), end to
// end: the Schedules tab beside the coach table and Team by day, a schedule
// made through New schedule. It has an admin of its own
// (letteringAdminCredentials), which allows itself attendance editing; every
// schedule it makes is named "E2E lettering …" and removed in `finally`.

test.describe.configure({ mode: 'serial', retries: 0 });

const letteringAdminStateFile = path.join(path.dirname(letteringAdminClaimLinkFile), 'lettering-admin-storage-state.json');

// The calendar date in the team's zone, YYYY-MM-DD.
function chicagoDay(at: Date): string {
  return new Intl.DateTimeFormat('en-CA', { timeZone: 'America/Chicago' }).format(at);
}

// A 3:00–6:00 pm meeting's when on the Dates tab for a YYYY-MM-DD day:
// "Mon, Dec 14 · 3:00 pm – 6:00 pm", the year after the date when it is not
// this year's.
function meetingWhen(day: string): RegExp {
  const [y, m, d] = day.split('-').map(Number);
  const date = new Date(Date.UTC(y, m - 1, d));
  const weekday = new Intl.DateTimeFormat('en-US', { weekday: 'short', timeZone: 'UTC' }).format(date);
  const month = new Intl.DateTimeFormat('en-US', { month: 'short', timeZone: 'UTC' }).format(date);
  return new RegExp(`${weekday}, ${month} ${d}(, ${y})? · 3:00 pm – 6:00 pm`);
}

// A YYYY-MM-DD `days` before another.
function daysBefore(day: string, days: number): string {
  const [y, m, d] = day.split('-').map(Number);
  return new Date(Date.UTC(y, m - 1, d - days)).toISOString().slice(0, 10);
}

// Runs every cleanup step, in order, even when an earlier one throws (a
// schedule left behind must not keep its student account, or the context,
// open), then throws what failed: one error as itself, more together.
async function cleanUp(...steps: Array<() => Promise<unknown>>): Promise<void> {
  const errors: unknown[] = [];
  for (const step of steps) {
    try {
      await step();
    } catch (error) {
      errors.push(error);
    }
  }
  if (errors.length === 1) {
    throw errors[0];
  }
  if (errors.length > 1) {
    throw new AggregateError(errors, `${errors.length} cleanup steps failed`);
  }
}

async function signIn(page: Page, who: { username: string; password: string }) {
  await gotoSettled(page, '/members');
  await submitForm(
    page,
    [
      ['#signin-username', who.username],
      ['#signin-password', who.password],
    ],
    'main .button-primary',
  );
  await expect(page.locator('.account-panel')).toBeVisible();
}

async function adminPage(browser: Browser) {
  const context = await browser.newContext({ storageState: letteringAdminStateFile });
  const page = await context.newPage();
  return { context, page };
}

test.describe('fixture', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('lettering fixture: the admin claims its link and allows itself attendance editing', async ({ browser }) => {
    test.setTimeout(120_000);
    const context = await browser.newContext();
    try {
      const page = await context.newPage();
      const claim = readFileSync(letteringAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
      expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
      // A rerun finds the link already spent, and only needs to sign in.
      try {
        await claimAccount(page, claim, letteringAdminCredentials.password, { spentAfterPendingIsClaimed: true });
      } catch (error) {
        console.log(`e2e: lettering admin not claimed here (${String(error).split('\n')[0]}); signing in`);
      }
      await signIn(page, letteringAdminCredentials);
      await allowAttendanceEditing(page, letteringAdminCredentials.username);
      await context.storageState({ path: letteringAdminStateFile });
    } finally {
      await context.close();
    }
  });
});

test('a coach creates a schedule from the Schedules tab', async ({ browser }) => {
  test.setTimeout(120_000);
  const name = `E2E lettering ${Date.now().toString(36)}`;
  const { context, page } = await adminPage(browser);
  try {
    await gotoSettled(page, '/attendance/');
    await clickSettled(page, '#attendance-tab-schedules');
    await expect(page.locator('#attendance-schedules-heading')).toHaveText('Schedules');
    await expect(page.locator('#attendance-tab-schedules')).toHaveAttribute('aria-current', 'page');

    await newSchedule(page, name);
    await expectToast(page, `Created “${name}”.`);
    await expect(page.locator('#attendance-schedule-heading')).toBeFocused();

    // The list names it, with no meetings or students yet.
    await gotoSettled(page, '/attendance/schedules');
    const row = page.getByRole('row', { name: new RegExp(name) });
    await expect(row).toContainText('None yet');
    await expect(row.getByRole('link', { name, exact: true })).toBeVisible();

    // A second with the same name is refused on its field, keeping the typing.
    await clickSettled(page, '#attendance-schedule-new-open');
    await page.locator('#attendance-schedule-name').fill(name.toUpperCase());
    await clickSettled(page, '#attendance-schedule-create');
    await expect(page.locator('#attendance-schedule-name-error')).toHaveText('Another schedule already has that name.');
    await expect(page.locator('#attendance-schedule-name')).toHaveAttribute('aria-invalid', 'true');
    await expect(page.locator('#attendance-schedule-name')).toHaveValue(name.toUpperCase());
  } finally {
    await cleanUp(
      () => deleteScheduleIfPresent(page, name),
      () => context.close(),
    );
  }
});

test('Delete schedule asks, then removes it', async ({ browser }) => {
  test.setTimeout(120_000);
  const name = `E2E lettering ${Date.now().toString(36)}`;
  const { context, page } = await adminPage(browser);
  try {
    await newSchedule(page, name);
    await expect(page.locator('#attendance-schedule-facts')).toHaveText('Needs 80% of scheduled time · No meetings yet');
    await expect(page.locator('#attendance-at-risk-empty')).toHaveText('No students are assigned yet.');

    // Asked first, in the spec's words; Cancel keeps it.
    const confirm = page.locator('dialog#attendance-schedule-confirm');
    await clickSettled(page, '#attendance-schedule-delete-open');
    await expect(confirm).toBeVisible();
    await expect(confirm.getByRole('heading', { name: `Delete ${name}?` })).toBeVisible();
    await expect(page.locator('#attendance-schedule-delete-explanation')).toHaveText(
      'Its meetings and assignments are removed. Attendance entries are not touched.',
    );
    await expect(page.locator('#attendance-schedule-delete-safe')).toBeFocused();
    await clickSettled(page, '#attendance-schedule-delete-safe');
    await expect(confirm).toBeHidden();
    await expect(page.locator('#attendance-schedule-heading')).toHaveText(name);

    // Delete schedule removes it and returns to the list.
    await clickSettled(page, '#attendance-schedule-delete-open');
    await expect(confirm).toBeVisible();
    await clickSettled(page, '#attendance-schedule-delete-action');
    await expect(page.locator('#attendance-schedules-heading')).toHaveText('Schedules');
    await expect(page).toHaveURL(/\/attendance\/schedules$/);
    await expectToast(page, `Deleted “${name}”.`);
    await expect(page.locator('#attendance-schedules-heading')).toBeFocused();
    await expect(page.getByRole('link', { name, exact: true })).toHaveCount(0);
  } finally {
    await cleanUp(
      () => deleteScheduleIfPresent(page, name),
      () => context.close(),
    );
  }
});

test('a pattern shows its count, then adds; one meeting overlapping is refused', async ({ browser }) => {
  test.setTimeout(120_000);
  const name = `E2E lettering ${Date.now().toString(36)}`;
  const { context, page } = await adminPage(browser);
  try {
    const id = await newSchedule(page, name);
    // Created on the Students tab; the meetings are the Dates tab's.
    await expect(page.locator('#attendance-schedule-tab-students')).toHaveAttribute('aria-current', 'page');
    await expect(page.locator('#attendance-meetings')).toHaveCount(0);
    await scheduleTab(page, 'dates');
    await expect(page).toHaveURL(new RegExp(`/attendance/schedules/${id}/dates$`));
    await expect(page.locator('#attendance-at-risk')).toHaveCount(0);
    await expect(page.locator('#attendance-meetings-empty')).toHaveText('There are no meetings yet.');

    // Mon, Wed and Sat, 3:00–6:00 pm, Jan 4 to Apr 20: the count first.
    const dialog = page.locator('dialog#attendance-schedule-dialog');
    await clickSettled(page, '#attendance-pattern-open');
    await expect(dialog).toBeVisible();
    await expect(page.locator('#attendance-pattern-day-mon')).toBeFocused();
    await expect(page.locator('#attendance-pattern-days legend')).toHaveText('Days');
    await setForm(page, [
      ['#attendance-pattern-day-mon', { checked: true }],
      ['#attendance-pattern-day-wed', { checked: true }],
      ['#attendance-pattern-day-sat', { checked: true }],
      ['#attendance-pattern-start', '15:00'],
      ['#attendance-pattern-end', '18:00'],
      ['#attendance-pattern-first', '2027-01-04'],
      ['#attendance-pattern-last', '2027-04-20'],
    ]);
    await clickSettled(page, '#attendance-pattern-next');
    await expect(page.locator('#attendance-pattern-count')).toHaveText(
      'This adds 46 meetings, from Jan 4, 2027 to Apr 19, 2027.',
    );
    await expect(page.locator('#attendance-pattern-add')).toHaveText('Add 46 meetings');
    await expect(page.locator('#attendance-pattern-add')).toBeFocused();
    await clickSettled(page, '#attendance-pattern-add');
    await expect(dialog).toBeHidden();
    await expectToast(page, 'Added 46 meetings.');
    await expect(page.locator('#attendance-pattern-open')).toBeFocused();
    await expect(page.locator('#attendance-meetings-2027-01')).toHaveText('January 2027');
    await expect(page.locator('#attendance-schedule-facts')).toContainText('46 meetings');

    // One meeting overlapping Jan 4's is refused on Starts at, naming it.
    await clickSettled(page, '#attendance-meeting-new-open');
    await expect(dialog).toBeVisible();
    await expect(page.locator('#attendance-meeting-date')).toBeFocused();
    await setForm(page, [
      ['#attendance-meeting-date', '2027-01-04'],
      ['#attendance-meeting-start', '17:00'],
      ['#attendance-meeting-end', '19:00'],
    ]);
    await clickSettled(page, '#attendance-meeting-add');
    await expect(page.locator('#attendance-meeting-start-error')).toHaveText(
      'This meeting overlaps another meeting on the same day. It runs 3:00 pm – 6:00 pm.',
    );
    await expect(page.locator('#attendance-meeting-start')).toHaveAttribute('aria-invalid', 'true');
    await expect(page.locator('#attendance-meeting-start')).toHaveValue('17:00');
    await expect(dialog).toBeVisible();
  } finally {
    await cleanUp(
      () => deleteScheduleIfPresent(page, name),
      () => context.close(),
    );
  }
});

test('without scripts a pattern is added in two steps', async ({ browser }) => {
  test.setTimeout(120_000);
  const name = `E2E lettering ${Date.now().toString(36)}`;
  const { context, page } = await adminPage(browser);
  const plainContext = await browser.newContext({ storageState: letteringAdminStateFile, javaScriptEnabled: false });
  markUnscripted(plainContext);
  try {
    const id = await newSchedule(page, name);
    const plain = await plainContext.newPage();
    await gotoSettled(plain, `/attendance/schedules/${id}/dates`);
    await plain.locator('#attendance-pattern-open').click();
    await expect(plain).toHaveURL(new RegExp(`/attendance/schedules/${id}/meetings/pattern$`));
    await submitForm(
      plain,
      [
        ['#attendance-pattern-day-tue', { checked: true }],
        ['#attendance-pattern-start', '18:00'],
        ['#attendance-pattern-end', '20:00'],
        ['#attendance-pattern-first', '2027-05-04'],
        ['#attendance-pattern-last', '2027-05-25'],
      ],
      '#attendance-pattern-next',
    );
    await expect(plain.locator('#attendance-pattern-count')).toHaveText(
      'This adds 4 meetings, from May 4, 2027 to May 25, 2027.',
    );
    await expect(plain.locator('#attendance-pattern-start')).toHaveAttribute('readonly', /.*/);
    await plain.locator('#attendance-pattern-add').click();
    // Answered with a 302 in this session (northtown_app::navigate_now): its id
    // rides along, as a redirect without cookies needs, as on the Documents tab.
    await expect(plain).toHaveURL(new RegExp(`/attendance/schedules/${id}/dates(\\?wtd=[^&]+)?$`));
    await expect(toast(plain, 'Added 4 meetings.')).toBeVisible();
    await expect(plain.locator('#attendance-pattern-open')).toHaveAttribute('autofocus', /.*/);
    await expect(plain.locator('#attendance-meetings-2027-05')).toHaveText('May 2027');
    await expect(plain.locator('#attendance-meetings table tbody tr')).toHaveCount(4);
  } finally {
    await cleanUp(
      () => plainContext.close(),
      () => deleteScheduleIfPresent(page, name),
      () => context.close(),
    );
  }
});

test('a coach assigns a student from a date, changes it and removes them', async ({ browser }) => {
  test.setTimeout(180_000);
  const stamp = Date.now().toString(36);
  const name = `E2E lettering ${stamp}`;
  const username = `e2elet${stamp}`;
  const student = `Lettering Student ${stamp}`;
  const { context, page } = await adminPage(browser);
  try {
    await createAccount(page, username, student, 'Student');
    const uid = await accountId(page, username);
    expect(uid).not.toBeNull();
    await newSchedule(page, name);
    await expect(page.locator('#attendance-students-heading')).toHaveText('Students');
    await expect(page.locator('#attendance-students-empty')).toHaveText('No students are assigned yet.');

    // Assign students…: the student ticked, from Feb 1, 2027.
    const dialog = page.locator('dialog#attendance-schedule-dialog');
    await clickSettled(page, '#attendance-assign-open');
    await expect(dialog).toBeVisible();
    await expect(page.locator('#attendance-assign-list legend')).toHaveText('Students not yet assigned');
    await expect(page.locator('#attendance-assign-from')).toHaveValue(chicagoDay(new Date()));
    await expect(page.locator('#attendance-assign-from-hint')).toHaveText(
      'Only meetings on or after this date count for the students ticked.',
    );
    await setForm(page, [
      [`#attendance-assign-student-${uid}`, { checked: true }],
      ['#attendance-assign-from', '2027-02-01'],
    ]);
    await clickSettled(page, '#attendance-assign-save');
    await expect(dialog).toBeHidden();
    await expectToast(page, 'Assigned 1 student.');
    await expect(page.locator('#attendance-assign-open')).toBeFocused();
    const row = page.locator(`#attendance-assigned-${uid}`);
    await expect(row).toContainText(student);
    await expect(row).toContainText('Feb 1, 2027');
    // At risk is drawn closed: nobody is Close (No meetings yet).
    await expect(page.locator('#attendance-at-risk-fold > details')).not.toHaveAttribute('open', /.*/);
    await expect(page.locator('#attendance-at-risk-counts')).toHaveText('1 No meetings');
    await openScheduleFold(page, 'attendance-at-risk-fold');
    await expect(page.locator(`#attendance-at-risk-${uid}`)).toBeVisible();

    // Change… moves the from date.
    await clickSettled(page, `#attendance-assigned-${uid}-change`);
    await expect(dialog).toBeVisible();
    await expect(page.locator('#attendance-assigned-from')).toBeFocused();
    await expect(page.locator('#attendance-assigned-from')).toHaveValue('2027-02-01');
    await setForm(page, [['#attendance-assigned-from', '2027-03-01']]);
    await clickSettled(page, '#attendance-assigned-save');
    await expect(dialog).toBeHidden();
    await expectToast(page, 'Saved.');
    await expect(row).toContainText('Mar 1, 2027');
    await expect(page.locator(`#attendance-assigned-${uid}-change`)).toBeFocused();

    // Remove asks first, safe first; then the student leaves the figures.
    const confirm = page.locator('dialog#attendance-schedule-confirm');
    await clickSettled(page, `#attendance-assigned-${uid}-remove`);
    await expect(confirm).toBeVisible();
    await expect(confirm.getByRole('heading', { name: `Remove ${student} from ${name}?` })).toBeVisible();
    await expect(page.locator('#attendance-assignment-remove-explanation')).toHaveText(
      'They are no longer measured against this schedule. Their attendance entries are not touched.',
    );
    await expect(page.locator('#attendance-assignment-remove-safe')).toBeFocused();
    await clickSettled(page, '#attendance-assignment-remove-action');
    await expect(confirm).toBeHidden();
    await expectToast(page, `Removed ${student} from ${name}.`);
    await expect(page.locator('#attendance-students-empty')).toHaveText('No students are assigned yet.');
    await expect(page.locator(`#attendance-at-risk-${uid}`)).toHaveCount(0);
    await expect(page.locator('#attendance-students-heading')).toBeFocused();
  } finally {
    await cleanUp(
      () => deleteScheduleIfPresent(page, name),
      () => deleteAccountIfPresent(page, username),
      () => context.close(),
    );
  }
});

// ---- The card, the student's fold, and the no-JavaScript paths ------------

const LETTERING_STUDENT_PASSWORD = 'northtown-lettering-student-secret';

// Adds an entry at `time` on one day of a student's record, through the day
// page (two steps there: what the day becomes, then Confirm).
async function addOnDayPage(page: Page, id: string, day: string, time: string) {
  await gotoSettled(page, `/attendance/student/${id}/day/${day}`);
  await submitForm(page, [['#correct-add-time', time]], '#correct-add');
  await clickSettled(page, '#correct-add-confirm');
  await expectToast(page, 'Added.');
}

type PlantedLettering = {
  name: string;
  username: string;
  scheduleId: string;
  studentId: string;
  studentClaim: string;
  days: { absent: string; forgotten: string; toCome: string };
};

// A Student, a schedule with meetings 3:00–6:00 pm three days ago, two days
// ago and in five days, the student assigned from three days ago, and two days
// ago a visit 2:50–4:00 then a sign-in at 4:30 never signed out. The caller
// removes it in `finally` through removeLettering (the schedule, then the
// account), whatever was made before a failure.
async function plantLettering(page: Page, tag: string, made: { name?: string; username?: string }) {
  const today = chicagoDay(new Date());
  const days = { absent: daysBefore(today, 3), forgotten: daysBefore(today, 2), toCome: daysBefore(today, -5) };
  const name = `E2E lettering ${tag}`;
  const username = `e2e-lettering-student-${tag}`;
  made.username = username;
  const studentClaim = await createAccount(page, username, `Lettering Student ${tag}`, 'Student');
  const studentId = (await accountId(page, username)) ?? '';
  expect(studentId).toMatch(/^\d+$/);

  made.name = name;
  const scheduleId = await newSchedule(page, name);
  for (const day of [days.absent, days.forgotten, days.toCome]) {
    await addMeeting(page, day, '15:00', '18:00');
  }

  await assignStudent(page, studentId, days.absent);

  for (const time of ['14:50', '16:00', '16:30']) {
    await addOnDayPage(page, studentId, days.forgotten, time);
  }
  const planted: PlantedLettering = { name, username, scheduleId, studentId, studentClaim, days };
  return planted;
}

async function removeLettering(page: Page, made: { name?: string; username?: string }) {
  await cleanUp(
    async () => {
      if (made.name !== undefined) {
        await deleteScheduleIfPresent(page, made.name);
      }
    },
    async () => {
      if (made.username !== undefined && !page.isClosed()) {
        await deleteAccountIfPresent(page, made.username);
      }
    },
  );
}

// A context of its own, signed in as a newly claimed account.
async function claimedContext(browser: Browser, claim: string, username: string) {
  const context = await browser.newContext();
  const page = await context.newPage();
  await claimAccount(page, claim, LETTERING_STUDENT_PASSWORD, { spentAfterPendingIsClaimed: true });
  await signIn(page, { username, password: LETTERING_STUDENT_PASSWORD });
  return { context, page };
}

test("the coach's card credits the paired visit and marks the forgotten sign-out", async ({ browser }) => {
  test.setTimeout(240_000);
  const tag = Date.now().toString(36);
  const made: { name?: string; username?: string } = {};
  const { context, page } = await adminPage(browser);
  try {
    const planted = await plantLettering(page, tag, made);
    const sid = planted.scheduleId;
    const card = page.locator(`#lettering-${sid}`);

    await gotoSettled(page, `/attendance/student/${planted.studentId}`);
    await expect(page.locator(`#lettering-${sid}-heading`)).toHaveText(`Lettering: ${planted.name}`);
    await expect(page.locator(`#lettering-${sid}-scheduled`)).toHaveText('6 h');
    await expect(page.locator(`#lettering-${sid}-credited`)).toHaveText('1 h');
    await expect(page.locator(`#lettering-${sid}-to-come`)).toHaveText('3 h');
    await expect(page.locator(`#lettering-${sid}-best`)).toHaveText('44%');
    await expect(page.locator(`#lettering-${sid}-standing`)).toHaveText("Can't reach");

    // A bar's tooltip sits over the bar, not at the chart's left edge.
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const bars = card.locator('.lettering-chart-block .tooltip-holder');
    const middle = bars.nth(Math.floor((await bars.count()) / 2));
    await middle.hover();
    const middleTip = middle.locator('.icon-tooltip');
    await expect(middleTip).toBeVisible();
    const middleBox = (await middle.boundingBox())!;
    const middleTipBox = (await middleTip.boundingBox())!;
    expect(Math.abs(middleTipBox.x + middleTipBox.width / 2 - (middleBox.x + middleBox.width / 2))).toBeLessThanOrEqual(4);

    // Recent meetings, newest first: the forgotten day keeps its paired
    // 3:00–4:00, and the day before is absent.
    const recent = card.locator('table').first();
    await expect(recent.locator('caption')).toHaveText('Recent meetings, newest first');
    const rows = recent.locator('tbody tr');
    await expect(rows).toHaveCount(2);
    await expect(rows.nth(0).locator('td').nth(1)).toHaveText('1 h · 33% · Needs a sign-out');
    await expect(rows.nth(1).locator('td').nth(1)).toHaveText('Absent · 0%');

    // Correct… on that row opens the record's popup on its day; a 5:30 pm
    // sign-out credits 3:00–4:00 and 4:30–5:30, with no reload.
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const correct = rows.nth(0).getByRole('button', { name: /^Correct…/ });
    await expect(correct).toBeVisible();
    await clickSettled(page, correct);
    await expect(page.locator('dialog#correct-dialog[open]')).toBeVisible();
    await setForm(page, [['#correct-add-time', '17:30']]);
    await clickSettled(page, '#correct-add');
    await expect(page.locator('dialog#correct-dialog')).not.toHaveAttribute('open', /.*/);
    await expectToast(page, 'Added.');
    await expect(rows.nth(0).locator('td').nth(1)).toHaveText('2 h · 66%');
    await expect(page.locator(`#lettering-${sid}-credited`)).toHaveText('2 h');
    // (2 + 3) of 9: still short of 80%.
    await expect(page.locator(`#lettering-${sid}-best`)).toHaveText('55%');
    await expect(page.locator(`#lettering-${sid}-standing`)).toHaveText("Can't reach");

    // The schedule's at-risk row says the same standing as the card.
    await gotoSettled(page, `/attendance/schedules/${sid}`);
    const risk = page.locator(`#attendance-at-risk-${planted.studentId}`);
    await expect(risk.locator('.lettering-standing')).toHaveText("Can't reach");
    await expect(risk.locator('td').nth(1)).toHaveText('55%');
  } finally {
    await cleanUp(
      () => removeLettering(page, made),
      () => context.close(),
    );
  }
});

test('the student finds their progress only by opening Lettering requirements', async ({ browser }) => {
  test.setTimeout(240_000);
  const tag = Date.now().toString(36);
  const made: { name?: string; username?: string } = {};
  const { context, page } = await adminPage(browser);
  let student: { context: BrowserContext; page: Page } | undefined;
  try {
    const planted = await plantLettering(page, tag, made);
    const sid = planted.scheduleId;
    student = await claimedContext(browser, planted.studentClaim, planted.username);
    const me = student.page;

    await gotoSettled(me, '/attendance/me');
    const fold = me.locator('#lettering details.record-lettering');
    await expect(fold).toBeVisible();
    await expect(fold).not.toHaveAttribute('open', /.*/);

    // Nothing outside the fold says a percentage, a standing or lettering.
    const outside = await me.evaluate(() => {
      const main = document.querySelector('main');
      if (main === null) return '';
      const copy = main.cloneNode(true) as HTMLElement;
      copy.querySelector('#lettering')?.remove();
      copy.querySelectorAll('dialog').forEach((d) => d.remove());
      return copy.textContent ?? '';
    });
    expect(outside).not.toContain('%');
    for (const word of ["Can't reach", 'On track']) {
      expect(outside).not.toContain(word);
    }
    expect(outside).not.toMatch(/\bClose\b/);
    // A word, not part of a username ("added by e2e-lettering-admin").
    expect(outside).not.toMatch(/(?<![-\w])lettering(?![-\w])/i);

    // The bell holds no lettering row.
    await clickSettled(me, '#notification-toggle');
    const panel = me.locator('#notification-panel');
    await expect(panel).toBeVisible();
    await expect(panel).not.toContainText(/lettering/i);
    await expect(panel).not.toContainText('%');
    await me.keyboard.press('Escape');
    await expect(panel).toBeHidden();

    // Opened: the card and the note, with no standing and no Correct….
    await fold.locator('> summary').click();
    await expect(fold).toHaveAttribute('open', /.*/);
    await expect(me.locator(`#lettering-${sid}`)).toBeVisible();
    await expect(me.locator(`#lettering-${sid}-heading`)).toHaveText(planted.name);
    await expect(me.locator(`#lettering-${sid}-credited`)).toHaveText('1 h');
    await expect(me.locator('#lettering-note')).toHaveText(
      'Time after a sign-in that was never signed out counts as 0 until a coach fixes it. Ask a coach if one is wrong.',
    );
    await expect(me.locator('#lettering .lettering-standing')).toHaveCount(0);
    await expect(me.locator('#lettering')).not.toContainText("Can't reach");
    await expect(me.getByRole('button', { name: /Correct…/ })).toHaveCount(0);
    await expect(me.getByRole('link', { name: /Correct…/ })).toHaveCount(0);

    // Drawn closed again on the next visit.
    await me.reload();
    await expect(me.locator('#lettering details.record-lettering')).toBeVisible();
    await expect(me.locator('#lettering details.record-lettering')).not.toHaveAttribute('open', /.*/);
  } finally {
    await cleanUp(
      async () => student?.context.close(),
      () => removeLettering(page, made),
      () => context.close(),
    );
  }
});

test('without scripts every schedule action is a post or a page', async ({ browser }) => {
  test.setTimeout(240_000);
  const tag = Date.now().toString(36);
  const name = `E2E lettering ${tag}`;
  const username = `e2e-lettering-plain-${tag}`;
  const student = `Lettering Plain ${tag}`;
  const { context, page } = await adminPage(browser);
  const plainContext = await browser.newContext({ storageState: letteringAdminStateFile, javaScriptEnabled: false });
  markUnscripted(plainContext);
  try {
    await createAccount(page, username, student, 'Student');
    const uid = (await accountId(page, username)) ?? '';
    expect(uid).toMatch(/^\d+$/);
    const plain = await plainContext.newPage();
    const landed = (id: string) => new RegExp(`/attendance/schedules/${id}(\\?wtd=[^&]+)?$`);
    const onDates = (id: string) => new RegExp(`/attendance/schedules/${id}/dates(\\?wtd=[^&]+)?$`);

    // New schedule is a page.
    await gotoSettled(plain, '/attendance/schedules');
    await plain.locator('#attendance-schedule-new-open').click();
    await expect(plain).toHaveURL(/\/attendance\/schedules\/new(\?wtd=[^&]+)?$/);
    await submitForm(plain, [['#attendance-schedule-name', name]], '#attendance-schedule-create');
    await expect(plain.locator('#attendance-schedule-heading')).toHaveText(name);
    const id = new URL(plain.url()).pathname.match(/^\/attendance\/schedules\/(\d+)$/)?.[1] ?? '';
    expect(id).toMatch(/^\d+$/);
    await expect(plain).toHaveURL(landed(id));
    await expect(toast(plain, `Created “${name}”.`)).toBeVisible();

    // The Dates tab, a page link.
    await plain.locator('#attendance-schedule-tab-dates').click();
    await expect(plain).toHaveURL(onDates(id));
    await expect(plain.locator('#attendance-schedule-tab-dates')).toHaveAttribute('aria-current', 'page');

    // A pattern in two steps.
    await plain.locator('#attendance-pattern-open').click();
    await expect(plain).toHaveURL(new RegExp(`/attendance/schedules/${id}/meetings/pattern(\\?wtd=[^&]+)?$`));
    await submitForm(
      plain,
      [
        ['#attendance-pattern-day-thu', { checked: true }],
        ['#attendance-pattern-start', '18:00'],
        ['#attendance-pattern-end', '20:00'],
        ['#attendance-pattern-first', '2027-06-03'],
        ['#attendance-pattern-last', '2027-06-10'],
      ],
      '#attendance-pattern-next',
    );
    await expect(plain.locator('#attendance-pattern-count')).toHaveText(
      'This adds 2 meetings, from Jun 3, 2027 to Jun 10, 2027.',
    );
    await plain.locator('#attendance-pattern-add').click();
    await expect(plain).toHaveURL(onDates(id));
    await expect(toast(plain, 'Added 2 meetings.')).toBeVisible();

    // One meeting, on its own page.
    await plain.locator('#attendance-meeting-new-open').click();
    await expect(plain).toHaveURL(new RegExp(`/attendance/schedules/${id}/meetings/new(\\?wtd=[^&]+)?$`));
    await submitForm(
      plain,
      [
        ['#attendance-meeting-date', '2027-06-12'],
        ['#attendance-meeting-start', '09:00'],
        ['#attendance-meeting-end', '12:00'],
      ],
      '#attendance-meeting-add',
    );
    await expect(plain).toHaveURL(onDates(id));
    await expect(toast(plain, 'Added the meeting.')).toBeVisible();
    await expect(plain.locator('#attendance-meetings table tbody tr')).toHaveCount(3);

    // Remove a meeting: asked in place, safe first, then removed.
    const firstMeeting = plain.locator('#attendance-meetings table tbody tr').first();
    const mid = ((await firstMeeting.getAttribute('id')) ?? '').match(/^attendance-meeting-(\d+)$/)?.[1] ?? '';
    expect(mid).toMatch(/^\d+$/);
    // June 2027 is not this month: drawn closed, opened by its summary.
    await openScheduleFold(plain, 'attendance-meetings-2027-06-fold');
    await plain.locator(`#attendance-meeting-${mid}-remove`).click();
    await expect(plain.locator('#attendance-meeting-remove-safe')).toHaveAttribute('autofocus', /.*/);
    await plain.locator('#attendance-meeting-remove-action').click();
    await expect(plain).toHaveURL(onDates(id));
    await expect(toast(plain, 'Removed the meeting.')).toBeVisible();
    await expect(plain.locator('#attendance-meetings table tbody tr')).toHaveCount(2);

    // Back to the Students tab.
    await plain.locator('#attendance-schedule-tab-students').click();
    await expect(plain).toHaveURL(landed(id));

    // Assign students… is a page.
    await plain.locator('#attendance-assign-open').click();
    await expect(plain).toHaveURL(new RegExp(`/attendance/schedules/${id}/students/assign(\\?wtd=[^&]+)?$`));
    await submitForm(
      plain,
      [
        [`#attendance-assign-student-${uid}`, { checked: true }],
        ['#attendance-assign-from', '2027-06-01'],
      ],
      '#attendance-assign-save',
    );
    await expect(plain).toHaveURL(landed(id));
    await expect(toast(plain, 'Assigned 1 student.')).toBeVisible();
    await expect(plain.locator(`#attendance-assigned-${uid}`)).toContainText('Jun 1, 2027');

    // Change… the from date is a page.
    await plain.locator(`#attendance-assigned-${uid}-change`).click();
    await expect(plain).toHaveURL(new RegExp(`/attendance/schedules/${id}/students/${uid}(\\?wtd=[^&]+)?$`));
    await submitForm(plain, [['#attendance-assigned-from', '2027-06-05']], '#attendance-assigned-save');
    await expect(plain).toHaveURL(landed(id));
    await expect(toast(plain, 'Saved.')).toBeVisible();
    await expect(plain.locator(`#attendance-assigned-${uid}`)).toContainText('Jun 5, 2027');

    // Remove a student: asked in place too.
    await plain.locator(`#attendance-assigned-${uid}-remove`).click();
    await expect(plain.locator('#attendance-assignment-remove-safe')).toHaveAttribute('autofocus', /.*/);
    await plain.locator('#attendance-assignment-remove-action').click();
    await expect(plain).toHaveURL(landed(id));
    await expect(toast(plain, `Removed ${student} from ${name}.`)).toBeVisible();
    await expect(plain.locator('#attendance-students-empty')).toHaveText('No students are assigned yet.');

    // Delete schedule: asked in place, then back to the list.
    await plain.locator('#attendance-schedule-delete-open').click();
    await expect(plain.locator('#attendance-schedule-delete-safe')).toHaveAttribute('autofocus', /.*/);
    await expect(plain.locator('#attendance-schedule-delete-explanation')).toHaveText(
      'Its meetings and assignments are removed. Attendance entries are not touched.',
    );
    await plain.locator('#attendance-schedule-delete-action').click();
    await expect(plain).toHaveURL(/\/attendance\/schedules(\?wtd=[^&]+)?$/);
    await expect(toast(plain, `Deleted “${name}”.`)).toBeVisible();
    await expect(plain.getByRole('link', { name, exact: true })).toHaveCount(0);
  } finally {
    await cleanUp(
      () => plainContext.close(),
      () => deleteScheduleIfPresent(page, name),
      () => deleteAccountIfPresent(page, username),
      () => context.close(),
    );
  }
});

test('a signed-out visitor, a student and a mentor get the 404 for every schedules path', async ({ browser }) => {
  test.setTimeout(300_000);
  const tag = Date.now().toString(36);
  const made: { name?: string; username?: string } = {};
  const mentorName = `e2e-lettering-mentor-${tag}`;
  const { context, page } = await adminPage(browser);
  const opened: BrowserContext[] = [];
  try {
    const planted = await plantLettering(page, tag, made);
    const sid = planted.scheduleId;
    await gotoSettled(page, `/attendance/schedules/${sid}/dates`);
    const mid =
      ((await page.locator('#attendance-meetings table tbody tr').first().getAttribute('id')) ?? '').match(
        /^attendance-meeting-(\d+)$/,
      )?.[1] ?? '';
    expect(mid).toMatch(/^\d+$/);
    const mentorClaim = await createAccount(page, mentorName, `Lettering Mentor ${tag}`, 'Mentor');

    const paths = [
      '/attendance/schedules',
      '/attendance/schedules/new',
      `/attendance/schedules/${sid}`,
      `/attendance/schedules/${sid}/dates`,
      `/attendance/schedules/${sid}/edit`,
      `/attendance/schedules/${sid}/meetings/new`,
      `/attendance/schedules/${sid}/meetings/pattern`,
      `/attendance/schedules/${sid}/meetings/${mid}`,
      `/attendance/schedules/${sid}/students/assign`,
      `/attendance/schedules/${sid}/students/${planted.studentId}`,
    ];
    // The admin reaches each, so a 404 below is the gate and not a bad path.
    for (const path of paths) {
      await gotoSettled(page, path);
      await expect(page.locator('h1'), path).not.toHaveText('Page not found');
    }

    const signedOut = await browser.newContext();
    opened.push(signedOut);
    const studentSide = await claimedContext(browser, planted.studentClaim, planted.username);
    opened.push(studentSide.context);
    const mentorSide = await claimedContext(browser, mentorClaim, mentorName);
    opened.push(mentorSide.context);
    const visitors: [string, Page][] = [
      ['signed out', await signedOut.newPage()],
      ['student', studentSide.page],
      ['mentor', mentorSide.page],
    ];
    for (const [who, visitor] of visitors) {
      for (const path of paths) {
        await gotoSettled(visitor, path);
        await expect(visitor.locator('h1'), `${who}: ${path}`).toHaveText('Page not found');
      }
    }
  } finally {
    await cleanUp(
      ...opened.map((c) => () => c.close()),
      () => removeLettering(page, made),
      () => deleteAccountIfPresent(page, mentorName),
      () => context.close(),
    );
  }
});

// ---- Tabs, folds, Met and the forms' Save (spec 2026-12-18-schedule-tabs) ----

test('a schedule tab keeps the page in place, and Back returns to Students', async ({ browser }) => {
  test.setTimeout(120_000);
  const name = `E2E lettering ${Date.now().toString(36)}`;
  const { context, page } = await adminPage(browser);
  try {
    const id = await newSchedule(page, name);
    // From a scrolled page, as the board's and the admin bar's tabs are tested.
    await page.setViewportSize({ width: 1024, height: 360 });
    await gotoSettled(page, `/attendance/schedules/${id}`);
    await expect(page.locator('#attendance-schedule-tab-students')).toHaveAttribute('aria-current', 'page');
    await expectTabKeepsPlace(page, '#attendance-schedule-tab-dates', new RegExp(`/attendance/schedules/${id}/dates$`));
    await expect(page.locator('#attendance-schedule-tab-students')).not.toHaveAttribute('aria-current', /.*/);
    await expect(page.locator('#attendance-meetings-empty')).toBeVisible();

    // Back is the Students tab again.
    await page.goBack();
    await expect(page).toHaveURL(new RegExp(`/attendance/schedules/${id}$`));
    await expect(page.locator('#attendance-schedule-tab-students')).toHaveAttribute('aria-current', 'page');
    await expect(page.locator('#attendance-at-risk-empty')).toBeVisible();
    await expect(page.locator('#attendance-meetings')).toHaveCount(0);
  } finally {
    await cleanUp(
      () => deleteScheduleIfPresent(page, name),
      () => context.close(),
    );
  }
});

test('At risk opens for a Close student, and Met is reached before the schedule ends', async ({ browser }) => {
  test.setTimeout(300_000);
  const stamp = Date.now().toString(36);
  const name = `E2E lettering ${stamp}`;
  const username = `e2e-lettering-met-${stamp}`;
  const { context, page } = await adminPage(browser);
  try {
    // 3:00–6:00 pm three and two days ago and in five days, the student
    // assigned from the first: 0 of 9 h so far, Can't reach.
    await createAccount(page, username, `Lettering Met ${stamp}`, 'Student');
    const uid = (await accountId(page, username)) ?? '';
    expect(uid).toMatch(/^\d+$/);
    const id = await newSchedule(page, name);
    const today = chicagoDay(new Date());
    const days = { first: daysBefore(today, 3), second: daysBefore(today, 2), toCome: daysBefore(today, -5) };
    for (const day of [days.first, days.second, days.toCome]) {
      await addMeeting(page, day, '15:00', '18:00');
    }
    await assignStudent(page, uid, days.first);
    await gotoSettled(page, `/attendance/schedules/${id}`);
    const fold = page.locator('#attendance-at-risk-fold > details');
    // Nobody is Close: drawn closed, the count in its summary.
    await expect(fold).not.toHaveAttribute('open', /.*/);
    await expect(page.locator('#attendance-at-risk-counts')).toHaveText("1 Can't reach");

    // 3 h on the first day and 1 h 20 min on the second: 4 h 20 min, with 3 h
    // to come of 80% of 9 h. Reachable only with more than 90% of what is
    // left: Close, so At risk is drawn open.
    for (const [day, time] of [
      [days.first, '14:50'],
      [days.first, '18:00'],
      [days.second, '15:00'],
      [days.second, '16:20'],
    ]) {
      await addOnDayPage(page, uid, day, time);
    }
    await gotoSettled(page, `/attendance/schedules/${id}`);
    await expect(fold).toHaveAttribute('open', /.*/);
    await expect(page.locator('#attendance-at-risk-counts')).toHaveText('1 Close');
    await expect(page.locator(`#attendance-at-risk-${uid} .lettering-standing`)).toHaveText(/^Close — needs \d+% of what's left$/);

    // The threshold is a number field with its new label; 40% of 9 h is
    // already banked, so the student has Met it with a meeting still to come.
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await clickSettled(page, '#attendance-schedule-edit-open');
    const dialog = page.locator('dialog#attendance-schedule-dialog');
    await expect(dialog).toBeVisible();
    const threshold = page.getByRole('spinbutton', { name: 'Attendance required (% of scheduled time)' });
    await expect(threshold).toHaveAttribute('id', 'attendance-schedule-threshold');
    await expect(threshold).toHaveAttribute('type', 'number');
    await expect(threshold).toHaveAttribute('min', '1');
    await expect(threshold).toHaveAttribute('max', '100');
    await expect(threshold).toHaveAttribute('step', '1');
    await expect(threshold).toHaveValue('80');
    await threshold.fill('40');
    await clickSettled(page, '#attendance-schedule-save');
    await expect(dialog).toBeHidden();
    await expect(page.locator('#attendance-schedule-facts')).toContainText('Needs 40% of scheduled time');

    // Nobody is Close again: closed, and Met in the summary.
    await expect(fold).not.toHaveAttribute('open', /.*/);
    await expect(page.locator('#attendance-at-risk-counts')).toHaveText(/^✓ 1 Met$/);
    await openScheduleFold(page, 'attendance-at-risk-fold');
    // A solid pill, "✓ Met": the check is decoration, hidden from the
    // accessibility tree, and the word carries the standing.
    const pill = page.locator(`#attendance-at-risk-${uid} .lettering-standing`);
    await expect(pill).toHaveClass(/\blettering-standing-met\b/);
    await expect(pill).toBeVisible();
    await expect(pill).toHaveText(/^✓ Met$/);
    const check = pill.locator('.lettering-standing-check');
    await expect(check).toHaveText('✓');
    await expect(check).toHaveAttribute('aria-hidden', 'true');
    await expect(pill.locator('xpath=..')).toHaveAccessibleName('Met');
  } finally {
    await cleanUp(
      () => deleteScheduleIfPresent(page, name),
      () => deleteAccountIfPresent(page, username),
      () => context.close(),
    );
  }
});

test('a fold opened or closed stays so while a meeting in it or another month is removed', async ({ browser }) => {
  test.setTimeout(180_000);
  const name = `E2E lettering ${Date.now().toString(36)}`;
  const { context, page } = await adminPage(browser);
  try {
    const id = await newSchedule(page, name);
    const today = chicagoDay(new Date());
    const past = daysBefore(today, 45);
    const later = daysBefore(today, -40);
    // A second meeting in the past month, the one the person opens: the day
    // before, unless that is in the month before.
    const pastOther = past.endsWith('-01') ? daysBefore(past, -1) : daysBefore(past, 1);
    for (const day of [past, pastOther, today, later]) {
      await addMeeting(page, day, '15:00', '18:00');
    }
    await gotoSettled(page, `/attendance/schedules/${id}/dates`);
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const foldOf = (day: string) => page.locator(`#attendance-meetings-${day.slice(0, 7)}-fold > details`);

    // Today's meeting: its row tinted and a visible "Today" before its date.
    const todayRow = page.locator('#attendance-meetings tr.attendance-meeting-today');
    await expect(todayRow).toHaveCount(1);
    await expect(todayRow.locator('.attendance-today-tag')).toBeVisible();
    await expect(todayRow.locator('.attendance-today-tag')).toHaveText('Today');

    // The past month drawn closed, the current open: the person opens the
    // one and closes the other.
    await expect(foldOf(past)).not.toHaveAttribute('open', /.*/);
    await expect(foldOf(today)).toHaveAttribute('open', /.*/);
    await openScheduleFold(page, `attendance-meetings-${past.slice(0, 7)}-fold`);
    await page.locator(`#attendance-meetings-${today.slice(0, 7)}-fold > details > summary`).click();
    await expect(foldOf(today)).not.toHaveAttribute('open', /.*/);

    // The meeting rows of a month's fold (never its "no meeting today" row).
    const meetingRows = (day: string) => foldOf(day).locator('tbody tr[id^="attendance-meeting-"]');
    const confirm = page.locator('dialog#attendance-schedule-confirm');
    // Removes the meeting in `row` through that row's own Remove; the tab is
    // drawn again on its own address.
    const removeMeetingIn = async (row: Locator) => {
      const mid = ((await row.getAttribute('id')) ?? '').match(/^attendance-meeting-(\d+)$/)?.[1] ?? '';
      expect(mid).toMatch(/^\d+$/);
      await clickSettled(page, `#attendance-meeting-${mid}-remove`);
      await expect(confirm).toBeVisible();
      await clickSettled(page, '#attendance-meeting-remove-action');
      await expect(confirm).toBeHidden();
      await expectToast(page, 'Removed the meeting.');
      await expect(page.locator(`#attendance-meeting-${mid}`)).toHaveCount(0);
      await expect(page).toHaveURL(new RegExp(`/attendance/schedules/${id}/dates$`));
    };

    // A meeting in a third month, removed: each fold the person set stays as
    // they left it.
    await openScheduleFold(page, `attendance-meetings-${later.slice(0, 7)}-fold`);
    await expect(meetingRows(later)).toHaveCount(1);
    await removeMeetingIn(meetingRows(later));
    await expect(foldOf(past)).toHaveAttribute('open', /.*/);
    await expect(foldOf(today)).not.toHaveAttribute('open', /.*/);

    // A meeting in the month the person opened, removed: that fold stays
    // open, its other meeting still listed.
    await expect(meetingRows(past)).toHaveCount(2);
    await removeMeetingIn(meetingRows(past).nth(pastOther < past ? 0 : 1));
    await expect(foldOf(past)).toHaveAttribute('open', /.*/);
    await expect(meetingRows(past)).toHaveCount(1);
    await expect(foldOf(today)).not.toHaveAttribute('open', /.*/);

    // Never stored: a new visit draws each as before.
    await gotoSettled(page, `/attendance/schedules/${id}/dates`);
    await expect(foldOf(past)).not.toHaveAttribute('open', /.*/);
    await expect(foldOf(today)).toHaveAttribute('open', /.*/);
  } finally {
    await cleanUp(
      () => deleteScheduleIfPresent(page, name),
      () => context.close(),
    );
  }
});

test("each schedule form's Save is disabled until a change, and again once it is undone", async ({ browser }) => {
  test.setTimeout(180_000);
  const stamp = Date.now().toString(36);
  const name = `E2E lettering ${stamp}`;
  const username = `e2e-lettering-save-${stamp}`;
  const { context, page } = await adminPage(browser);
  try {
    await createAccount(page, username, `Lettering Save ${stamp}`, 'Student');
    const uid = (await accountId(page, username)) ?? '';
    expect(uid).toMatch(/^\d+$/);
    const dialog = page.locator('dialog#attendance-schedule-dialog');
    const closeClean = async () => {
      await page.keyboard.press('Escape');
      await expect(dialog).toBeHidden();
    };

    // New schedule: Create schedule.
    await gotoSettled(page, '/attendance/schedules');
    await clickSettled(page, '#attendance-schedule-new-open');
    await expect(dialog).toBeVisible();
    const create = page.locator('#attendance-schedule-create');
    await expect(create).toBeDisabled();
    await page.locator('#attendance-schedule-name').fill(name);
    await expect(create).toBeEnabled();
    await page.locator('#attendance-schedule-name').fill('');
    await expect(create).toBeDisabled();
    await page.locator('#attendance-schedule-name').fill(name);
    await clickSettled(page, '#attendance-schedule-create');
    await expect(page.locator('#attendance-schedule-heading')).toHaveText(name);
    const id = new URL(page.url()).pathname.match(/^\/attendance\/schedules\/(\d+)$/)?.[1] ?? '';
    expect(id).toMatch(/^\d+$/);

    // Edit name and threshold: Save.
    await clickSettled(page, '#attendance-schedule-edit-open');
    await expect(dialog).toBeVisible();
    const save = page.locator('#attendance-schedule-save');
    await expect(save).toBeDisabled();
    await page.locator('#attendance-schedule-threshold').fill('75');
    await expect(save).toBeEnabled();
    await page.locator('#attendance-schedule-threshold').fill('80');
    await expect(save).toBeDisabled();
    await closeClean();

    // A meeting's Edit: Save.
    const today = chicagoDay(new Date());
    await addMeeting(page, today, '15:00', '18:00');
    const mid =
      ((await page.locator('#attendance-meetings table tbody tr[id^="attendance-meeting-"]').first().getAttribute('id')) ?? '').match(
        /^attendance-meeting-(\d+)$/,
      )?.[1] ?? '';
    expect(mid).toMatch(/^\d+$/);
    await clickSettled(page, `#attendance-meeting-${mid}-edit`);
    await expect(dialog).toBeVisible();
    const meetingSave = page.locator('#attendance-meeting-save');
    await expect(meetingSave).toBeDisabled();
    await page.locator('#attendance-meeting-start').fill('15:30');
    await expect(meetingSave).toBeEnabled();
    await page.locator('#attendance-meeting-start').fill('15:00');
    await expect(meetingSave).toBeDisabled();
    await closeClean();

    // A student's Change…: Save.
    await assignStudent(page, uid, '2027-02-01');
    await clickSettled(page, `#attendance-assigned-${uid}-change`);
    await expect(dialog).toBeVisible();
    const changeSave = page.locator('#attendance-assigned-save');
    await expect(changeSave).toBeDisabled();
    await page.locator('#attendance-assigned-from').fill('2027-03-01');
    await expect(changeSave).toBeEnabled();
    await page.locator('#attendance-assigned-from').fill('2027-02-01');
    await expect(changeSave).toBeDisabled();
    await closeClean();
  } finally {
    await cleanUp(
      () => deleteScheduleIfPresent(page, name),
      () => deleteAccountIfPresent(page, username),
      () => context.close(),
    );
  }
});

// ---- Extra credit (spec 2026-12-18-extra-credit) ----------------------------

test('a coach adds, edits and removes an extra-credit window, and the card counts it', async ({ browser }) => {
  test.setTimeout(300_000);
  const tag = Date.now().toString(36);
  const made: { name?: string; username?: string } = {};
  const { context, page } = await adminPage(browser);
  let student: { context: BrowserContext; page: Page } | undefined;
  try {
    const planted = await plantLettering(page, tag, made);
    const sid = planted.scheduleId;
    // Yesterday has no meeting: a window there, 10:00–11:00 am.
    const yesterday = daysBefore(chicagoDay(new Date()), 1);
    const monthFold = `attendance-meetings-${yesterday.slice(0, 7)}-fold`;

    // The premises the steps below lean on, checked before they are used:
    // the planted baseline of 1 h credited (the forgotten day's paired
    // hour), and a 3:00–6:00 pm meeting on the absent day.
    await gotoSettled(page, `/attendance/student/${planted.studentId}`);
    await expect(page.locator(`#lettering-${sid}-credited`)).toHaveText('1 h');
    await gotoSettled(page, `/attendance/schedules/${sid}/dates`);
    await openScheduleFold(page, `attendance-meetings-${planted.days.absent.slice(0, 7)}-fold`);
    await expect(
      page.locator('#attendance-meetings tr[id^="attendance-meeting-"]').filter({ hasText: meetingWhen(planted.days.absent) }),
    ).toHaveCount(1);

    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

    // A window wholly inside a meeting is refused on Starts at, the popup open.
    const dialog = page.locator('dialog#attendance-schedule-dialog');
    await clickSettled(page, '#attendance-extra-new-open');
    await expect(dialog).toBeVisible();
    await expect(dialog.getByRole('heading', { name: 'Add extra credit' })).toBeVisible();
    await expect(page.locator('#attendance-extra-date')).toBeFocused();
    await setForm(page, [
      ['#attendance-extra-date', planted.days.absent],
      ['#attendance-extra-start', '15:30'],
      ['#attendance-extra-end', '16:30'],
    ]);
    await clickSettled(page, '#attendance-extra-save');
    await expect(page.locator('#attendance-extra-start-error')).toHaveText(
      'This time is all inside meetings, so it adds no extra credit.',
    );
    await expect(page.locator('#attendance-extra-start')).toHaveAttribute('aria-invalid', 'true');
    await expect(dialog).toBeVisible();
    await page.keyboard.press('Escape');
    // The typing asks before it is discarded.
    await expect(page.locator('#attendance-schedule-dialog-discard')).toBeVisible();
    await clickSettled(page, '#attendance-schedule-dialog-discard');
    await expect(dialog).toBeHidden();

    // Added: its row, tagged, in its month.
    const eid = await addExtraCredit(page, yesterday, '10:00', '11:00');
    await openScheduleFold(page, monthFold);
    const row = page.locator(`#attendance-extra-${eid}`);
    await expect(row.locator('.attendance-extra-tag')).toHaveText('Extra credit');
    await expect(row).toContainText('10:00 am – 11:00 am');
    await expect(page.locator('#attendance-schedule-facts')).toContainText(', 1 extra-credit window');

    // Edit moves its end.
    await clickSettled(page, `#attendance-extra-${eid}-edit`);
    await expect(dialog).toBeVisible();
    await expect(dialog.getByRole('heading', { name: 'Edit extra credit' })).toBeVisible();
    await expect(page.locator('#attendance-extra-end')).toHaveValue('11:00');
    await setForm(page, [['#attendance-extra-end', '11:30']]);
    await clickSettled(page, '#attendance-extra-save');
    await expect(dialog).toBeHidden();
    await expectToast(page, 'Saved.');
    await expect(row).toContainText('10:00 am – 11:30 am');
    await expect(page.locator(`#attendance-extra-${eid}-edit`)).toBeFocused();

    // A visit 10:00–11:00 that day: an hour of extra credit, beside the
    // paired hour at the forgotten day's meeting.
    for (const time of ['10:00', '11:00']) {
      await addOnDayPage(page, planted.studentId, yesterday, time);
    }
    await gotoSettled(page, `/attendance/student/${planted.studentId}`);
    const card = page.locator(`#lettering-${sid}`);
    await expect(page.locator(`#lettering-${sid}-credited`)).toHaveText('2 h');
    await expect(page.locator(`#lettering-${sid}-extra`)).toHaveText('Includes 1 h of extra credit.');
    const windowRow = card.locator('tbody tr', { has: page.locator(`#lettering-${sid}-correct-extra-${eid}`) });
    await expect(windowRow.locator('td').first()).toHaveText('Extra credit');
    await expect(windowRow.locator('td').nth(1)).toHaveText('1 h');

    // The student reads the same line in their own fold.
    student = await claimedContext(browser, planted.studentClaim, planted.username);
    const me = student.page;
    await gotoSettled(me, '/attendance/me');
    const fold = me.locator('#lettering details.record-lettering');
    await fold.locator('> summary').click();
    await expect(fold).toHaveAttribute('open', /.*/);
    await expect(me.locator(`#lettering-${sid}-extra`)).toHaveText('Includes 1 h of extra credit.');
    await expect(me.locator(`#lettering-${sid}`)).toContainText('Extra credit');

    // Remove asks first, safe first; then the row is gone, and the card's line.
    await gotoSettled(page, `/attendance/schedules/${sid}/dates`);
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await openScheduleFold(page, monthFold);
    const confirm = page.locator('dialog#attendance-schedule-confirm');
    await clickSettled(page, `#attendance-extra-${eid}-remove`);
    await expect(confirm).toBeVisible();
    await expect(confirm.getByRole('heading', { name: 'Remove this extra-credit window?' })).toBeVisible();
    await expect(page.locator('#attendance-extra-remove-explanation')).toHaveText('Students lose the credit it gave them.');
    await expect(page.locator('#attendance-extra-remove-safe')).toHaveText('Keep it');
    await expect(page.locator('#attendance-extra-remove-safe')).toBeFocused();
    await clickSettled(page, '#attendance-extra-remove-action');
    await expect(confirm).toBeHidden();
    await expectToast(page, 'Removed the extra-credit window.');
    await expect(page.locator(`#attendance-extra-${eid}`)).toHaveCount(0);
    await expect(page.locator('#attendance-schedule-facts')).not.toContainText('extra-credit');

    await gotoSettled(page, `/attendance/student/${planted.studentId}`);
    await expect(page.locator(`#lettering-${sid}-credited`)).toHaveText('1 h');
    await expect(page.locator(`#lettering-${sid}-extra`)).toHaveCount(0);
    await expect(card).not.toContainText('Extra credit');
  } finally {
    await cleanUp(
      async () => student?.context.close(),
      () => removeLettering(page, made),
      () => context.close(),
    );
  }
});

test('a schedule of extra credit alone: the card lists the windows under No meetings from', async ({ browser }) => {
  test.setTimeout(240_000);
  const tag = Date.now().toString(36);
  const made: { name?: string; username?: string } = {};
  const { context, page } = await adminPage(browser);
  try {
    const today = chicagoDay(new Date());
    const yesterday = daysBefore(today, 1);
    const from = daysBefore(today, 3);
    made.name = `E2E lettering ${tag}`;
    made.username = `e2e-lettering-student-${tag}`;
    await createAccount(page, made.username, `Lettering Student ${tag}`, 'Student');
    const studentId = (await accountId(page, made.username)) ?? '';
    expect(studentId).toMatch(/^\d+$/);
    const sid = await newSchedule(page, made.name);
    const eid = await addExtraCredit(page, yesterday, '10:00', '11:00');
    await expect(page.locator('#attendance-meetings-empty')).toHaveText('There are no meetings yet.');
    await assignStudent(page, studentId, from);
    for (const time of ['10:00', '11:00']) {
      await addOnDayPage(page, studentId, yesterday, time);
    }

    await gotoSettled(page, `/attendance/student/${studentId}`);
    const card = page.locator(`#lettering-${sid}`);
    await expect(page.locator(`#lettering-${sid}-heading`)).toHaveText(`Lettering: ${made.name}`);
    await expect(page.locator(`#lettering-${sid}-none`)).toHaveText(/^No meetings from .+ on\.$/);
    const table = card.locator('table');
    await expect(table.locator('caption')).toHaveText('Extra credit, newest first');
    const windowRow = table.locator('tbody tr', { has: page.locator(`#lettering-${sid}-correct-extra-${eid}`) });
    await expect(windowRow.locator('td').first()).toHaveText('Extra credit');
    await expect(windowRow.locator('td').nth(1)).toHaveText('1 h');
    // No meeting to measure against: no figures and no chart.
    await expect(page.locator(`#lettering-${sid}-figures`)).toHaveCount(0);
    await expect(card.locator('.lettering-chart')).toHaveCount(0);
  } finally {
    await cleanUp(
      () => removeLettering(page, made),
      () => context.close(),
    );
  }
});

test('a window removed in one browser answers Edit in another', async ({ browser }) => {
  test.setTimeout(180_000);
  const name = `E2E lettering ${Date.now().toString(36)}`;
  const a = await adminPage(browser);
  const b = await adminPage(browser);
  try {
    const sid = await newSchedule(a.page, name);
    const yesterday = daysBefore(chicagoDay(new Date()), 1);
    const monthFold = `attendance-meetings-${yesterday.slice(0, 7)}-fold`;
    const eid = await addExtraCredit(a.page, yesterday, '10:00', '11:00');

    // B draws the window, and holds its ticks so nothing redraws it.
    await gotoSettled(b.page, `/attendance/schedules/${sid}/dates`);
    await b.page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await holdLiveTicks(b.page);
    await openScheduleFold(b.page, monthFold);
    await expect(b.page.locator(`#attendance-extra-${eid}-edit`)).toBeVisible();

    // A removes it.
    await gotoSettled(a.page, `/attendance/schedules/${sid}/dates`);
    await a.page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await openScheduleFold(a.page, monthFold);
    await clickSettled(a.page, `#attendance-extra-${eid}-remove`);
    await expect(a.page.locator('dialog#attendance-schedule-confirm')).toBeVisible();
    await clickSettled(a.page, '#attendance-extra-remove-action');
    await expectToast(a.page, 'Removed the extra-credit window.');

    // B's Edit opens nothing and says so; the row is gone.
    await clickSettled(b.page, `#attendance-extra-${eid}-edit`);
    await expect(b.page.locator('#attendance-schedule-summary')).toHaveText('That extra-credit window no longer exists.');
    await expect(b.page.locator('dialog#attendance-schedule-dialog')).toBeHidden();
    await expect(b.page.locator(`#attendance-extra-${eid}`)).toHaveCount(0);
  } finally {
    await cleanUp(
      () => b.context.close(),
      () => deleteScheduleIfPresent(a.page, name),
      () => a.context.close(),
    );
  }
});

test('without scripts extra credit is added, edited and removed through its pages', async ({ browser }) => {
  test.setTimeout(180_000);
  const name = `E2E lettering ${Date.now().toString(36)}`;
  const { context, page } = await adminPage(browser);
  const plainContext = await browser.newContext({ storageState: letteringAdminStateFile, javaScriptEnabled: false });
  markUnscripted(plainContext);
  try {
    const id = await newSchedule(page, name);
    await addMeeting(page, '2027-06-12', '09:00', '12:00');
    const plain = await plainContext.newPage();
    const onDates = new RegExp(`/attendance/schedules/${id}/dates(\\?wtd=[^&]+)?$`);
    const fold = 'attendance-meetings-2027-06-fold';
    await gotoSettled(plain, `/attendance/schedules/${id}/dates`);

    // Add extra credit… is a page; time inside the meeting is refused there.
    await plain.locator('#attendance-extra-new-open').click();
    await expect(plain).toHaveURL(new RegExp(`/attendance/schedules/${id}/extra/new(\\?wtd=[^&]+)?$`));
    await expect(plain.locator('#attendance-extra-form-heading')).toHaveText('Add extra credit');
    await submitForm(
      plain,
      [
        ['#attendance-extra-date', '2027-06-12'],
        ['#attendance-extra-start', '10:00'],
        ['#attendance-extra-end', '11:00'],
      ],
      '#attendance-extra-save',
    );
    await expect(plain.locator('#attendance-extra-start-error')).toHaveText(
      'This time is all inside meetings, so it adds no extra credit.',
    );
    await expect(plain.locator('#attendance-extra-start')).toHaveValue('10:00');
    await submitForm(
      plain,
      [
        ['#attendance-extra-date', '2027-06-12'],
        ['#attendance-extra-start', '13:00'],
        ['#attendance-extra-end', '14:00'],
      ],
      '#attendance-extra-save',
    );
    await expect(plain).toHaveURL(onDates);
    await expect(toast(plain, 'Added the extra-credit window.')).toBeVisible();
    await openScheduleFold(plain, fold);
    const row = plain.locator('#attendance-meetings tr[id^="attendance-extra-"]');
    await expect(row).toHaveCount(1);
    await expect(row.locator('.attendance-extra-tag')).toHaveText('Extra credit');
    const eid = ((await row.getAttribute('id')) ?? '').match(/^attendance-extra-(\d+)$/)?.[1] ?? '';
    expect(eid).toMatch(/^\d+$/);
    await expect(plain.locator(`#${fold} > details > summary`)).toContainText('(1 meeting, 1 extra credit)');

    // Edit is a page of its own.
    await plain.locator(`#attendance-extra-${eid}-edit`).click();
    await expect(plain).toHaveURL(new RegExp(`/attendance/schedules/${id}/extra/${eid}(\\?wtd=[^&]+)?$`));
    await expect(plain.locator('#attendance-extra-form-heading')).toHaveText('Edit extra credit');
    await expect(plain.locator('#attendance-extra-end')).toHaveValue('14:00');
    await submitForm(plain, [['#attendance-extra-end', '14:30']], '#attendance-extra-save');
    await expect(plain).toHaveURL(onDates);
    await expect(toast(plain, 'Saved.')).toBeVisible();
    await openScheduleFold(plain, fold);
    await expect(plain.locator(`#attendance-extra-${eid}`)).toContainText('1:00 pm – 2:30 pm');

    // Remove: asked in place, safe first, then removed.
    await plain.locator(`#attendance-extra-${eid}-remove`).click();
    await expect(plain.locator('#attendance-extra-remove-question')).toHaveText('Remove this extra-credit window?');
    await expect(plain.locator('#attendance-extra-remove-safe')).toHaveAttribute('autofocus', /.*/);
    await plain.locator('#attendance-extra-remove-action').click();
    await expect(plain).toHaveURL(onDates);
    await expect(toast(plain, 'Removed the extra-credit window.')).toBeVisible();
    await expect(plain.locator('#attendance-meetings tr[id^="attendance-extra-"]')).toHaveCount(0);
  } finally {
    await cleanUp(
      () => plainContext.close(),
      () => deleteScheduleIfPresent(page, name),
      () => context.close(),
    );
  }
});
