import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import {
  notificationsAdminClaimLinkFile,
  notificationsAdminCredentials,
  notificationsAdminStateFile,
} from '../playwright.config';
import { createAccount, deleteAccountIfPresent } from '../accounts';
import { claimAccount } from '../claim-flow';
import { addAssignee, openNewTaskPopup } from '../task-board';
import { clickSettled, gotoSettled, markUnscripted, reloadSettled, submitForm, waitForDomQuiet } from '../wt-helpers';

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
const live = (page: Page) => page.locator('#notifications-live');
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
  await expect(page.locator('.task-page [role="status"]')).toContainText('Saved.');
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
    await expect(live(page)).toHaveText('Marked read.');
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
    await expect(live(page)).toHaveText('Marked read.');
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
    await expect(live(page)).toHaveText('Marked read.');
    await expectUnread(page, 0);
    // Shown read: the row stays, and so does the focus, on its new button.
    await expect(row(page, assigned)).toHaveClass(/notification-read/);
    await expect(mark(page, assigned)).toHaveText('Mark unread');
    await expect(mark(page, assigned)).toBeFocused();

    await clickSettled(page, mark(page, assigned));
    await expect(live(page)).toHaveText('Marked unread.');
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
    await expect(live(page)).toHaveText('Marked read.');
    await expect(page.locator('#notifications-show-read')).not.toBeChecked();
    await expect(row(page, newest)).toHaveCount(0);
    await expectUnread(page, 54);

    // The toggle's own Save: said once, and the read row shown.
    await page.locator('#notifications-show-read').check();
    await page.locator('#notifications-show-read-save').click();
    await expect(live(page)).toHaveText('Saved.');
    await expect(page.locator('#notifications-show-read')).toBeChecked();
    const said = (await page.locator('main').innerText()).match(/Saved\./g) ?? [];
    expect(said).toHaveLength(1);
    await expect(row(page, newest)).toHaveClass(/notification-read/);
    await expect(mark(page, newest)).toHaveText('Mark unread');
    // Still saved after a fresh load.
    await gotoSettled(page, '/notifications');
    await expect(page.locator('#notifications-show-read')).toBeChecked();

    // Mark unread: back to unread, and counted again.
    await mark(page, newest).click();
    await expect(live(page)).toHaveText('Marked unread.');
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

// Notifications moved out of the task board to /notifications (spec
// 2026-12-05-navigation-notifications-design.md). The old addresses lead to
// the new ones in the app's routing, never through a resource mounted under
// /tasks/ (which would stop Wt's httpd handing a bare /tasks to the app, the
// /attendance trap). Wt's own redirect status is 302, fixed in
// WebRenderer.C, so that is what a document request gets.
test.describe('notifications at /notifications', () => {
  let student: Student | undefined;

  test.afterEach(async ({ browser }) => {
    await removeStudent(browser, student);
    student = undefined;
  });

  test('the old addresses redirect without JavaScript, and an Ajax tab follows', async ({ browser }) => {
    test.setTimeout(90_000);
    const title = unique('Moved address fixture');
    await asAdmin(browser, async (admin) => {
      student = await newStudent(browser, admin, 'moved');
      await assignedTask(admin, title, student.username);
    });
    const page = student!.page;

    // A document request, as a bookmark or a browser without scripts makes.
    const bare = await page.request.get('/tasks/notifications', { maxRedirects: 0 });
    expect(bare.status()).toBe(302);
    expect(new URL(bare.headers()['location'] ?? '', 'http://x').pathname).toBe('/notifications');

    const older = await page.request.get('/tasks/notifications/before/42', { maxRedirects: 0 });
    expect(older.status()).toBe(302);
    expect(new URL(older.headers()['location'] ?? '', 'http://x').pathname).toBe('/notifications/before/42');

    // Followed, the page itself: its own h1 and no task board frame.
    await gotoSettled(page, '/tasks/notifications');
    await expect(page).toHaveURL(/^(?!.*\/tasks\/).*\/notifications$/);
    await expect(page.locator('main h1')).toHaveText('Notifications');
    await expect(page.locator('.tasks-nav')).toHaveCount(0);
    await rowId(page, 'assigned you to this task');

    // An Ajax tab whose internal path becomes the old one lands on the new.
    await gotoSettled(page, '/tasks');
    await expect(page.locator('#tasks-tab-board')).toHaveAttribute('aria-current', 'page');
    await page.evaluate(() =>
      (window as unknown as { ntrInSession: (p: string, f: string, b: string) => void }).ntrInSession(
        '/tasks/notifications',
        '',
        '',
      ),
    );
    await expect(page).toHaveURL(/^(?!.*\/tasks\/).*\/notifications$/);
    await expect(page.locator('main h1')).toHaveText('Notifications');
    await expect(page.locator('.tasks-nav')).toHaveCount(0);
    // Moved here from /tasks, not from the old address: the move was a push,
    // so Back returns to the board.
    await waitForDomQuiet(page);
    await page.goBack();
    await expect(page).toHaveURL(/\/tasks$/);
  });

  test('Back from /notifications, reached by the old internal path, leaves the page', async ({ browser }) => {
    test.setTimeout(90_000);
    await asAdmin(browser, async (admin) => {
      student = await newStudent(browser, admin, 'back');
    });
    const page = student!.page;

    // A tab whose history still holds the old address, as one open across the
    // move would: /tasks, then a stale /tasks/notifications entry, then /tasks
    // again. Pushed without telling Wt, which still thinks it is on /tasks.
    await gotoSettled(page, '/tasks');
    await expect(page.locator('#tasks-tab-board')).toHaveAttribute('aria-current', 'page');
    await page.evaluate(() => {
      window.history.pushState({ state: '/tasks/notifications' }, '', '/tasks/notifications');
      window.history.pushState({ state: '/tasks' }, '', '/tasks');
    });

    // Back to the stale entry: Wt sees the old internal path and moves on.
    await page.goBack();
    await expect(page).toHaveURL(/^(?!.*\/tasks\/).*\/notifications$/);
    await expect(page.locator('main h1')).toHaveText('Notifications');
    await waitForDomQuiet(page);

    // Back again leaves /notifications for the page before it, rather than
    // landing on the old address and being sent forward again.
    await page.goBack();
    await expect(page).toHaveURL(/\/tasks$/);
    await expect(page.locator('#tasks-tab-board')).toHaveAttribute('aria-current', 'page');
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
