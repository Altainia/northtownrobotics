import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import {
  notificationsAdminClaimLinkFile,
  notificationsAdminCredentials,
  notificationsAdminStateFile,
} from '../playwright.config';
import { accountId, allowAttendanceEditing, createAccount, deleteAccountIfPresent } from '../accounts';
import { claimAccount } from '../claim-flow';
import { addAssignee, openNewTaskPopup } from '../task-board';
import { clickSettled, gotoSettled, markUnscripted, reloadSettled, setForm, submitForm, waitForDomQuiet } from '../wt-helpers';
import { expectToast, expectToastContaining } from '../toasts';

// Notifications one at a time (spec 2026-11-29-notifications-design.md): a
// stored row per recipient, read or unread on its own, every row on a task
// read when its viewer looks at the task, and read rows shown on request.
//
// Every test makes its own student, so each bell starts from a count only that
// test's actions produced: the admin acts (never notified of its own action),
// the student reads. Each page is reached with a page load first, so the
// page-load hazards (CLAUDE.md, "No Wt::JSlot for client-only behaviour") are
// met by every press.
//
// No sleeps: rows are ordered by their own id, not by a second-resolution
// time, so nothing here waits for a clock to tick over.

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;
const STUDENT_PASSWORD = 'northtown-notifications-student';

type Credentials = { username: string; password: string };

async function signIn(page: Page, who: Credentials) {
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

function unique(what: string): string {
  return `${what} ${randomUUID().slice(0, 8)}`;
}

const bell = (page: Page) => page.locator('#notification-toggle');
const live = (page: Page) => page.locator('#toasts-live');
const row = (page: Page, id: string) => page.locator(`#notification-${id}`);
const mark = (page: Page, id: string) => page.locator(`#notification-mark-${id}`);

async function expectUnread(page: Page, count: number) {
  await expect(bell(page)).toHaveAccessibleName(count === 0 ? 'No unread notifications' : `Notifications: ${count} unread`);
}

// The id of the one row whose sentence says `phrase`.
async function rowId(page: Page, phrase: string): Promise<string> {
  const found = page.locator('li.notification-row', { hasText: phrase });
  await expect(found).toHaveCount(1);
  const id = ((await found.getAttribute('id')) ?? '').replace(/^notification-/, '');
  expect(id).toMatch(/^\d+$/);
  return id;
}

// ── Fixture ─────────────────────────────────────────────────────────────

test.describe('fixture', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('an admin to act on the board as', async ({ page, context }) => {
    const claim = readFileSync(notificationsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim, 'no claim link for the notifications admin').toBeTruthy();
    await claimAccount(page, claim!, notificationsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, notificationsAdminCredentials);
    await context.storageState({ path: notificationsAdminStateFile });
  });
});

// ── Helpers that act as the admin ───────────────────────────────────────

interface Student {
  username: string;
  context: BrowserContext;
  page: Page;
  stateFile: string;
}

// A student the admin creates, claimed and signed in in a context of its own.
async function newStudent(browser: Browser, admin: Page, what: string, role = 'Student'): Promise<Student> {
  const username = `e2e-notif-${what}-${randomUUID().slice(0, 8)}`;
  const claim = await createAccount(admin, username, username, role);
  const context = await browser.newContext();
  const page = await context.newPage();
  await claimAccount(page, claim, STUDENT_PASSWORD, { spentAfterPendingIsClaimed: true });
  await signIn(page, { username, password: STUDENT_PASSWORD });
  const stateFile = test.info().outputPath(`${username}-state.json`);
  await context.storageState({ path: stateFile });
  return { username, context, page, stateFile };
}

// The task page, upgraded and holding still, so a press reaches a bound
// handler (a full load renders plain HTML first).
async function readyTaskPage(page: Page, path: string) {
  await gotoSettled(page, path);
  await expect(page.locator('.task-editor')).toBeVisible();
  await expect(page.locator('#task-revert')).toBeAttached();
  await expect(page.locator('dialog[open]')).toHaveCount(0);
  await waitForDomQuiet(page);
}

async function save(page: Page) {
  await clickSettled(page, '#save-task');
  await expectToastContaining(page, 'Saved.');
}

// The admin creates a task and assigns the student to it in a save of its
// own: the student's `assigned` row, and the auto-watch that makes them a
// watcher of what follows. Returns the task's path.
async function assignedTask(admin: Page, title: string, username: string): Promise<string> {
  await gotoSettled(admin, '/tasks');
  await openNewTaskPopup(admin);
  await submitForm(admin, [['#task-title', title]], '#task-create-open');
  await waitForDomQuiet(admin);
  await expect(admin.locator('.task-editor')).toBeVisible();
  const path = new URL(admin.url()).pathname;
  expect(path).toMatch(/^\/tasks\/\d+$/);
  await readyTaskPage(admin, path);
  await addAssignee(admin, username);
  await save(admin);
  return path;
}

// A second save, which the student (a watcher by now) is told of as `edited`.
async function editTask(admin: Page, path: string, date: string) {
  await readyTaskPage(admin, path);
  await admin.locator('#task-editor-start-date').fill(date);
  await save(admin);
}

async function asAdmin<T>(browser: Browser, work: (admin: Page) => Promise<T>): Promise<T> {
  const context = await browser.newContext({ storageState: notificationsAdminStateFile });
  try {
    return await work(await context.newPage());
  } finally {
    await context.close();
  }
}

async function removeStudent(browser: Browser, student: Student | undefined) {
  if (!student) return;
  await student.context.close();
  await asAdmin(browser, (admin) => deleteAccountIfPresent(admin, student.username));
}

// ── With JavaScript ─────────────────────────────────────────────────────

test.describe('notifications, one at a time', () => {
  let student: Student | undefined;

  test.afterEach(async ({ browser }) => {
    await removeStudent(browser, student);
    student = undefined;
  });

  test('Student A acknowledges the assignment and leaves the edit', async ({ browser }) => {
    test.setTimeout(90_000);
    const title = unique('Chassis mount');
    const path = await asAdmin(browser, async (admin) => {
      student = await newStudent(browser, admin, 'a');
      const made = await assignedTask(admin, title, student.username);
      await editTask(admin, made, '2026-05-01');
      return made;
    });
    const page = student!.page;

    await gotoSettled(page, '/notifications');
    await expectUnread(page, 2);
    const assigned = await rowId(page, 'assigned you to this task');
    const edited = await rowId(page, 'edited this task');
    await expect(row(page, assigned)).toHaveClass(/notification-unread/);
    await expect(row(page, edited)).toHaveClass(/notification-unread/);
    // The button names its row: verb, actor, what happened to which task, when.
    await expect(mark(page, assigned)).toHaveText('Mark read');
    await expect(mark(page, assigned)).toHaveAccessibleName(
      new RegExp(`^Mark read: ${notificationsAdminCredentials.username} assigned you to ${title}, .+`),
    );

    await clickSettled(page, mark(page, assigned));
    await expectToast(page, 'Marked read.');
    await expectUnread(page, 1);
    // Read rows are hidden by default: the assignment went, the edit stayed.
    await expect(row(page, assigned)).toHaveCount(0);
    await expect(row(page, edited)).toHaveClass(/notification-unread/);
    // Real focus, in the browser: the pressed button went with its row, and
    // the nearest row left (the edit, above it) has it now, not <body>.
    await expect(mark(page, edited)).toBeFocused();

    // Opening the task reads the rest. A page link, so a page load: the bell
    // is built before the task page marks its rows, and must follow anyway.
    const group = page.locator('li.notification-group', { has: row(page, edited) });
    await clickSettled(page, group.locator('a.notification-task-link'));
    await expect(page).toHaveURL(new RegExp(`${path}$`));
    await expect(page.locator('.task-editor')).toBeVisible();
    await expectUnread(page, 0);

    await gotoSettled(page, '/notifications');
    await expect(page.locator('#notifications-empty')).toHaveText('You have no unread notifications.');
    await expectUnread(page, 0);
  });

  test('the toggle persists across a reload and a new sign-in', async ({ browser }) => {
    test.setTimeout(90_000);
    const title = unique('Toggle fixture');
    await asAdmin(browser, async (admin) => {
      student = await newStudent(browser, admin, 'toggle');
      const made = await assignedTask(admin, title, student.username);
      await editTask(admin, made, '2026-05-02');
    });
    const page = student!.page;

    await gotoSettled(page, '/notifications');
    const assigned = await rowId(page, 'assigned you to this task');
    const edited = await rowId(page, 'edited this task');
    await clickSettled(page, mark(page, assigned));
    await expectToast(page, 'Marked read.');
    await expect(row(page, assigned)).toHaveCount(0);

    const toggle = page.locator('#notifications-show-read');
    await expect(toggle).not.toBeChecked();
    await toggle.check();
    await expect(row(page, assigned)).toHaveClass(/notification-read/);
    // The box shows the setting; nothing is said beside it.
    await expect(live(page)).not.toContainText('Saved.');
    await expect(mark(page, assigned)).toHaveText('Mark unread');
    await expect(row(page, edited)).toHaveClass(/notification-unread/);

    await reloadSettled(page);
    await expect(page.locator('#notifications-show-read')).toBeChecked();
    await expect(row(page, assigned)).toHaveClass(/notification-read/);
    await expect(row(page, edited)).toHaveClass(/notification-unread/);

    // Signed out (from My account) and in again: a new session, the same
    // stored choice.
    await gotoSettled(page, '/members');
    await clickSettled(page, page.getByRole('button', { name: 'Sign out' }));
    await expect(page.locator('#signin-username')).toBeVisible();
    await signIn(page, { username: student!.username, password: STUDENT_PASSWORD });
    await gotoSettled(page, '/notifications');
    await expect(page.locator('#notifications-show-read')).toBeChecked();
    await expect(row(page, assigned)).toHaveClass(/notification-read/);
  });

  test('Mark unread brings a row back', async ({ browser }) => {
    test.setTimeout(90_000);
    const title = unique('Unread fixture');
    await asAdmin(browser, async (admin) => {
      student = await newStudent(browser, admin, 'unread');
      await assignedTask(admin, title, student.username);
    });
    const page = student!.page;

    await gotoSettled(page, '/notifications');
    const assigned = await rowId(page, 'assigned you to this task');
    // Nothing on the page changes when an unread-only list starts showing
    // read rows too, so the save's own round trip is the sync point.
    await Promise.all([
      page.waitForResponse((r) => r.request().method() === 'POST'),
      page.locator('#notifications-show-read').check(),
    ]);
    await clickSettled(page, mark(page, assigned));
    await expectToast(page, 'Marked read.');
    await expectUnread(page, 0);
    // Shown read: the row stays, and so does the focus, on its new button.
    await expect(row(page, assigned)).toHaveClass(/notification-read/);
    await expect(mark(page, assigned)).toHaveText('Mark unread');
    await expect(mark(page, assigned)).toBeFocused();

    await clickSettled(page, mark(page, assigned));
    await expectToast(page, 'Marked unread.');
    await expect(row(page, assigned)).toHaveClass(/notification-unread/);
    await expect(mark(page, assigned)).toHaveText('Mark read');
    await expect(mark(page, assigned)).toBeFocused();
    await expectUnread(page, 1);
  });

  test('the quick look marks its task read', async ({ browser }) => {
    test.setTimeout(90_000);
    const title = unique('Quick look fixture');
    await asAdmin(browser, async (admin) => {
      student = await newStudent(browser, admin, 'quick');
      await assignedTask(admin, title, student.username);
    });
    const page = student!.page;

    await gotoSettled(page, '/tasks');
    await expectUnread(page, 1);
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    await expect(page.locator('#board-dialog')).toBeVisible();
    await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
    // Opening it was the look: the bell follows at once.
    await expectUnread(page, 0);

    await waitForDomQuiet(page);
    await clickSettled(page, '#board-dialog-close');
    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(page).toHaveURL(/\/tasks$/);
    await expectUnread(page, 0);

    await gotoSettled(page, '/notifications');
    await expect(page.locator('#notifications-empty')).toHaveText('You have no unread notifications.');
  });
});

// ── Without JavaScript ──────────────────────────────────────────────────

test.describe('notifications without JavaScript', () => {
  let student: Student | undefined;

  test.afterEach(async ({ browser }) => {
    await removeStudent(browser, student);
    student = undefined;
  });

  test('Save the toggle, Mark read, Mark unread, the older page, and the task page', async ({ browser }) => {
    test.setTimeout(240_000);
    const title = unique('Older pages fixture');
    // 55 rows: the assignment, then 54 comments by the admin.
    const path = await asAdmin(browser, async (admin) => {
      student = await newStudent(browser, admin, 'plain');
      const made = await assignedTask(admin, title, student.username);
      await readyTaskPage(admin, made);
      for (let i = 1; i <= 54; i++) {
        const body = `Older pages comment ${i} of 54.`;
        await submitForm(admin, [['#comment-body', body]], '#comment-post');
        await expect(admin.locator('.comment-body', { hasText: body })).toBeVisible();
      }
      return made;
    });
    // The student's session, in a browser that runs no scripts.
    await student!.context.close();
    const context = await browser.newContext({ javaScriptEnabled: false, storageState: student!.stateFile });
    markUnscripted(context);
    student!.context = context;
    const page = await context.newPage();
    student!.page = page;

    await gotoSettled(page, '/notifications');
    await expectUnread(page, 55);
    await expect(page.locator('li.notification-row')).toHaveCount(50);
    await expect(page.locator('li.notification-unread')).toHaveCount(50);
    await expect(page.locator('#notifications-older')).toHaveAttribute('href', /^(?!.*tasks\/)(.*\/)?notifications\/before\/\d+$/);

    const newest = ((await page.locator('li.notification-row').first().getAttribute('id')) ?? '').replace(
      /^notification-/,
      '',
    );
    expect(newest).toMatch(/^\d+$/);
    const toggle = page.locator('#notifications-show-read');
    await expect(toggle).not.toBeChecked();

    // Ticked and NOT saved, then a row's Mark read: every press posts the
    // whole form, and the box's change is no press of its own without
    // scripts, so nothing saved it. The row is marked, the box comes back
    // unticked, and the read row is hidden. This is also why the Save below
    // can only save once: the box's changed() never fires in a plain post.
    await toggle.check();
    await mark(page, newest).click();
    await expectToast(page, 'Marked read.');
    await expect(page.locator('#notifications-show-read')).not.toBeChecked();
    await expect(row(page, newest)).toHaveCount(0);
    await expectUnread(page, 54);

    // The toggle's own Save: said once, and the read row shown.
    await page.locator('#notifications-show-read').check();
    await page.locator('#notifications-show-read-save').click();
    await expectToast(page, 'Saved.');
    await expect(page.locator('#notifications-show-read')).toBeChecked();
    // Said once, in a toast (beside the Mark read one, which stays until the
    // page changes without scripts), and never also on the page.
    await expect(page.locator('#toast-list .toast', { hasText: 'Saved.' })).toHaveCount(1);
    expect((await page.locator('main').innerText()).match(/Saved\./g) ?? []).toHaveLength(0);
    await expect(row(page, newest)).toHaveClass(/notification-read/);
    await expect(mark(page, newest)).toHaveText('Mark unread');
    // Still saved after a fresh load.
    await gotoSettled(page, '/notifications');
    await expect(page.locator('#notifications-show-read')).toBeChecked();

    // Mark unread: back to unread, and counted again.
    await mark(page, newest).click();
    await expectToast(page, 'Marked unread.');
    await expect(row(page, newest)).toHaveClass(/notification-unread/);
    await expect(mark(page, newest)).toHaveText('Mark read');
    await expectUnread(page, 55);
    await expect(page.locator('li.notification-row')).toHaveCount(50);

    // The older page: the five rows below the first fifty, the assignment
    // the oldest of them, and a way back to the top.
    await page.locator('#notifications-older').click();
    await expect(page).toHaveURL(/^(?!.*\/tasks\/).*\/notifications\/before\/\d+$/);
    await expect(page.locator('li.notification-row')).toHaveCount(5);
    await expect(page.locator('li.notification-row').last()).toContainText('assigned you to this task');
    await expect(page.locator('#notifications-newest')).toHaveAttribute('href', /^(?!.*tasks\/)(.*\/)?notifications$/);
    await expect(page.locator('#notifications-older')).toHaveCount(0);

    // The task page reads every row on it.
    await page.locator('.notification-task-link').first().click();
    await expect(page).toHaveURL(new RegExp(`${path}$`));
    await expect(page.locator('.task-editor')).toBeVisible();
    await expectUnread(page, 0);

    await gotoSettled(page, '/notifications');
    await expect(page.locator('li.notification-read')).toHaveCount(50);
    await expect(page.locator('li.notification-unread')).toHaveCount(0);
    await expect(page.locator('#notifications-mark-all')).toHaveCount(0);
  });
});

// ── The page's own address ──────────────────────────────────────────────

// Notifications are a page of their own at /notifications (spec
// 2026-12-05-navigation-notifications-design.md), outside the task board:
// nothing under /tasks/ answers for them.
test.describe('notifications at /notifications', () => {
  let student: Student | undefined;

  test.afterEach(async ({ browser }) => {
    await removeStudent(browser, student);
    student = undefined;
  });

  test('the /tasks/notifications addresses are the ordinary 404', async ({ browser }) => {
    test.setTimeout(90_000);
    await asAdmin(browser, async (admin) => {
      student = await newStudent(browser, admin, 'oldpath');
    });
    const page = student!.page;

    for (const path of ['/tasks/notifications', '/tasks/notifications/before/42']) {
      const response = await page.goto(path);
      expect(response?.status()).toBe(404);
      await expect(page).toHaveURL(new RegExp(`${path}$`));
      await expect(page.locator('main h1')).toHaveText('Page not found');
    }
  });

  test("the bell's View all notifications goes to /notifications", async ({ browser }) => {
    test.setTimeout(90_000);
    const title = unique('View all fixture');
    await asAdmin(browser, async (admin) => {
      student = await newStudent(browser, admin, 'viewall');
      await assignedTask(admin, title, student.username);
    });
    const page = student!.page;

    await gotoSettled(page, '/');
    await expectUnread(page, 1);
    const all = page.locator('#notifications-view-all');
    await clickSettled(page, bell(page));
    await expect(all).toBeVisible();
    await expect(all).toHaveAttribute('href', /^(?!.*tasks\/)(.*\/)?notifications$/);
    await clickSettled(page, all);
    await expect(page).toHaveURL(/^(?!.*\/tasks\/).*\/notifications$/);
    await expect(page.locator('main h1')).toHaveText('Notifications');
    await rowId(page, 'assigned you to this task');
  });

  test('a parent signed in gets the ordinary 404 at /notifications', async ({ browser }) => {
    test.setTimeout(90_000);
    await asAdmin(browser, async (admin) => {
      student = await newStudent(browser, admin, 'parent', 'Parent');
    });
    const page = student!.page;

    const response = await page.goto('/notifications');
    expect(response?.status()).toBe(404);
    await expect(page.locator('main h1')).toHaveText('Page not found');
    const older = await page.goto('/notifications/before/42');
    expect(older?.status()).toBe(404);
    await expect(page.locator('main h1')).toHaveText('Page not found');
  });
});

// ── The notices that are not task rows ─────────────────────────────────

// The team's day, as the server reads it (the e2e server's zone).
function chicagoDay(at: Date): string {
  return new Intl.DateTimeFormat('en-CA', { timeZone: 'America/Chicago' }).format(at);
}

function dayBefore(day: string): string {
  const [y, m, d] = day.split('-').map(Number);
  return new Date(Date.UTC(y, m - 1, d - 1)).toISOString().slice(0, 10);
}

// The school year a day falls in, by its first year (1 August to 31 July).
function schoolYearOf(day: string): number {
  const [y, m] = day.split('-').map(Number);
  return m >= 8 ? y : y - 1;
}

test.describe('the Attendance notice on /notifications', () => {
  let student: Student | undefined;
  let coach: Student | undefined;

  test.afterEach(async ({ browser }) => {
    await removeStudent(browser, student);
    await removeStudent(browser, coach);
    student = undefined;
    coach = undefined;
  });

  test('a forgotten sign-out heads the page until a coach corrects the day', async ({ browser }) => {
    test.setTimeout(180_000);
    const today = chicagoDay(new Date());
    const day = dayBefore(today);
    test.skip(schoolYearOf(day) !== schoolYearOf(today), 'yesterday was last school year');

    let studentId = '';
    await asAdmin(browser, async (admin) => {
      // A coach who may correct attendance, granted before signing in so the
      // session holds it, and a student whose record they correct.
      const coachName = `e2e-notif-coach-${randomUUID().slice(0, 8)}`;
      const claim = await createAccount(admin, coachName, coachName, 'Coach');
      await allowAttendanceEditing(admin, coachName);
      const context = await browser.newContext();
      const page = await context.newPage();
      coach = { username: coachName, context, page, stateFile: '' };
      await claimAccount(page, claim, STUDENT_PASSWORD, { spentAfterPendingIsClaimed: true });
      await signIn(page, { username: coachName, password: STUDENT_PASSWORD });

      student = await newStudent(browser, admin, 'attendance');
      studentId = (await accountId(admin, student.username)) ?? '';
    });
    expect(studentId).toMatch(/^\d+$/);

    // Yesterday: an arrival the coach adds, with no departure.
    const corrector = coach!.page;
    const dialog = corrector.locator('dialog#correct-dialog');
    await gotoSettled(corrector, `/attendance/student/${studentId}`);
    await clickSettled(corrector, '#add-missing-day');
    await expect(dialog).toHaveAttribute('open', /.*/);
    await setForm(corrector, [['#correct-date', day]]);
    await expect(corrector.locator('#correct-add-time')).toBeVisible();
    await submitForm(corrector, [['#correct-add-time', '15:00']], '#correct-add');
    await expect(dialog).not.toHaveAttribute('open', /.*/);
    await expect(corrector.locator(`#day-hours-${day}`)).toHaveText('Unknown');

    // The student's /notifications starts with it, worded and linked as in
    // the bell, and reading the page marks nothing.
    const page = student!.page;
    await gotoSettled(page, '/notifications');
    await expect(page.locator('#notifications-attendance-heading')).toHaveText('Attendance');
    const link = page.locator(`#notifications-attendance-${day}`);
    await expect(link).toHaveText(/^You didn't sign out on \w+day, \w+ \d+\. Ask a coach to add your departure time\.$/);
    await expect(link).toHaveAttribute('href', `/attendance/student/${studentId}/days#day-${day}`);
    await expect(page.locator('#notifications-empty')).toHaveCount(0);
    await reloadSettled(page);
    await expect(link).toBeVisible();

    // The coach adds the departure: the day is resolved, and the notice goes.
    await clickSettled(corrector, `#correct-${day}`);
    await expect(dialog).toHaveAttribute('open', /.*/);
    await submitForm(corrector, [['#correct-add-time', '18:00']], '#correct-add');
    await expect(dialog).not.toHaveAttribute('open', /.*/);
    await expect(corrector.locator(`#day-hours-${day}`)).toHaveText('3 h');

    await gotoSettled(page, '/notifications');
    await expect(page.locator('main h1')).toHaveText('Notifications');
    await expect(link).toHaveCount(0);
    await expect(page.locator('#notifications-attendance-heading')).toHaveCount(0);
  });
});
