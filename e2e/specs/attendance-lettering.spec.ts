import { test, expect, type Browser, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';
import path from 'node:path';

import { letteringAdminClaimLinkFile, letteringAdminCredentials, serverDatabaseFile } from '../playwright.config';
import { CLAIM_LINK, accountId, allowAttendanceEditing, createAccount, deleteAccountIfPresent } from '../accounts';
import { claimAccount } from '../claim-flow';
import { clickSettled, gotoSettled, markUnscripted, setForm, submitForm } from '../wt-helpers';
import { expectToast, toast } from '../toasts';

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

// A YYYY-MM-DD `days` before another.
function daysBefore(day: string, days: number): string {
  const [y, m, d] = day.split('-').map(Number);
  return new Date(Date.UTC(y, m - 1, d - days)).toISOString().slice(0, 10);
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

// "+ New schedule" from the list, through its popup; answers the new
// schedule's id, read from the page it lands on.
async function newSchedule(page: Page, name: string): Promise<string> {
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

// node:sqlite, loaded without its "SQLite is an experimental feature" warning
// (document-fixtures.ts does the same).
type Sqlite = typeof import('node:sqlite');
function loadSqlite(): Sqlite {
  const emitWarning = process.emitWarning;
  process.emitWarning = ((warning: string | Error, ...rest: unknown[]) => {
    const text = typeof warning === 'string' ? warning : warning.message;
    if (!text.includes('SQLite is an experimental feature')) {
      (emitWarning as (...args: unknown[]) => void).call(process, warning, ...rest);
    }
  }) as typeof process.emitWarning;
  try {
    // eslint-disable-next-line @typescript-eslint/no-require-imports
    return require('node:sqlite') as Sqlite;
  } finally {
    process.emitWarning = emitWarning;
  }
}

// Removes the schedule called `name`, its meetings and its assignments, when
// there is one. Straight from the server's database: nothing on the server
// holds the schedules in memory, and the screens do not update in place, so a
// page drawn after this reads the rows as they are. (A schedule's own Delete
// schedule… is what the tests themselves press; this cleans up whatever a
// failed test left, whatever state its page was left in.)
async function deleteScheduleIfPresent(page: Page, name: string) {
  const db = new (loadSqlite().DatabaseSync)(serverDatabaseFile);
  try {
    db.exec('PRAGMA busy_timeout = 10000');
    const rows = db.prepare('select id from attendance_schedule where name = ?').all(name) as { id: number }[];
    for (const { id } of rows) {
      db.prepare('delete from attendance_meeting where schedule_id = ?').run(id);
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
    await deleteScheduleIfPresent(page, name);
    await context.close();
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
    await deleteScheduleIfPresent(page, name);
    await context.close();
  }
});

test('a pattern shows its count, then adds; one meeting overlapping is refused', async ({ browser }) => {
  test.setTimeout(120_000);
  const name = `E2E lettering ${Date.now().toString(36)}`;
  const { context, page } = await adminPage(browser);
  try {
    await newSchedule(page, name);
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
    await deleteScheduleIfPresent(page, name);
    await context.close();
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
    await gotoSettled(plain, `/attendance/schedules/${id}`);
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
    await expect(plain).toHaveURL(new RegExp(`/attendance/schedules/${id}(\\?wtd=[^&]+)?$`));
    await expect(toast(plain, 'Added 4 meetings.')).toBeVisible();
    await expect(plain.locator('#attendance-pattern-open')).toHaveAttribute('autofocus', /.*/);
    await expect(plain.locator('#attendance-meetings-2027-05')).toHaveText('May 2027');
    await expect(plain.locator('#attendance-meetings table tbody tr')).toHaveCount(4);
  } finally {
    await plainContext.close();
    await deleteScheduleIfPresent(page, name);
    await context.close();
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
    await deleteScheduleIfPresent(page, name);
    await deleteAccountIfPresent(page, username);
    await context.close();
  }
});
