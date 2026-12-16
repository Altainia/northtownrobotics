import { test, expect, type Browser, type BrowserContext, type Locator, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import {
  liveAdminClaimLinkFile,
  liveAdminCredentials,
  liveAdminStateFile,
  liveCoachCredentials,
  liveCoachStateFile,
} from '../playwright.config';
import {
  ACCOUNT_CONFIRM,
  ACCOUNT_DIALOG,
  CLAIM_LINK,
  accountRow,
  createAccount,
  deleteAccountIfPresent,
  manageStatus,
  openManagePage,
} from '../accounts';
import { claimAccount } from '../claim-flow';
import { pdfBytes, removeSeededDocument, seedDocument, type SeededDocument } from '../document-fixtures';
import { freshMembers, newContext } from '../fresh-member';
import { addAssignee, archiveTask, openNewTaskPopup } from '../task-board';
import { expectToast } from '../toasts';
import { clickSettled, gotoSettled, hurryLiveTicks, setForm, submitForm, waitForDomQuiet } from '../wt-helpers';

// Dynamic site updates (spec 2026-12-15-dynamic-updates-design.md): every
// signed-in tab ticks (resources/js/live_updates.js), and a tick draws what
// another browser changed since: a card on the board, a row on Accounts and an
// open Manage, the bell, the Documents link; a demotion is the 404, a sign-in
// ended elsewhere is the retired tab. Two browsers in every test: A, this
// file's own bootstrap admin, makes the change through the app (never straight
// into the database: the board's and the accounts' revisions are counters in
// the server's memory, which only the server's own writes raise), and B, a
// second coach, is watching.
//
// The shared server (CLAUDE.md, Testing): B watches only views its own
// accounts change: its own /tasks/mine (A assigns B to every task it makes
// here) and Accounts narrowed to this file's own stamp. The board and Accounts
// tick every 5 seconds as they do in production; the minute-long period of
// every other page is shortened for B's page alone (hurryLiveTicks), never for
// the server, so no other spec's page ticks sooner than it would.

const PERIOD = 5_000;
// A tick within the period, its round trip and the page holding still.
const WITHIN_A_TICK = { timeout: PERIOD * 2 + 5_000 };

const PASSWORD = 'northtown-live-updates-member';
const members = freshMembers({ prefix: 'e2e-live-', adminStateFile: liveAdminStateFile, password: PASSWORD });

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

function uniqueTitle(what: string): string {
  return `Live ${what} ${randomUUID().slice(0, 8)}`;
}

function card(page: Page, title: string): Locator {
  return page.locator('.board-card', { hasText: title });
}

function cardTitle(page: Page, title: string): Locator {
  return card(page, title).locator('a.card-title');
}

function column(page: Page, label: string): Locator {
  return page.locator('.board-column', { has: page.getByRole('heading', { name: new RegExp(`^${label} \\(`) }) });
}

// A's board: a task assigned to B (so it is on B's /tasks/mine), made in the
// New task popup. Returns its id.
async function createTaskForCoach(a: Page, title: string): Promise<string> {
  await gotoSettled(a, '/tasks');
  await openNewTaskPopup(a);
  await addAssignee(a, liveCoachCredentials.username, '#task-assignees');
  await submitForm(a, [['#task-title', title]], '#task-create');
  await expect(a.locator('#board-dialog')).toBeHidden();
  await expectToast(a, 'Created.');
  const href = await cardTitle(a, title).getAttribute('href');
  const id = new URL(href!, a.url()).pathname.match(/\/tasks\/(\d+)$/)?.[1];
  expect(id, `no task id in the ${title} card's href`).toBeTruthy();
  return id!;
}

// A moves the task from its own page's Status select, which moves at once.
async function moveTask(a: Page, id: string, label: string) {
  await gotoSettled(a, `/tasks/${id}`);
  await setForm(a, [['#task-status', { option: label }]]);
  await expect(a.locator('#toasts-live')).toContainText(`Moved to ${label}.`);
}

// Records, from now, the text of every element that carries `cls` at any
// moment: a tint lasts two seconds, which a poll of the class could miss.
async function recordTints(page: Page, cls: string) {
  await page.evaluate((name) => {
    const w = window as unknown as { __tints?: string[] };
    w.__tints = [];
    const look = () => {
      document.querySelectorAll(`.${name}`).forEach((el) => w.__tints!.push((el.textContent ?? '').trim()));
    };
    new MutationObserver(look).observe(document.body, {
      subtree: true,
      childList: true,
      attributes: true,
      attributeFilter: ['class'],
    });
  }, cls);
}

async function expectTinted(page: Page, text: string) {
  await expect
    .poll(
      () =>
        page.evaluate((t) => ((window as unknown as { __tints?: string[] }).__tints ?? []).some((s) => s.includes(t)), text),
      WITHIN_A_TICK,
    )
    .toBe(true);
}

// Counts this page's ticks from now: live_updates.js calls the app's
// window.ntrLiveTick through `window` each time.
async function countTicks(page: Page) {
  await page.waitForFunction(() => typeof (window as unknown as { ntrLiveTick?: unknown }).ntrLiveTick === 'function');
  await page.evaluate(() => {
    const w = window as unknown as { ntrLiveTick: () => void; __ticks?: number };
    const tick = w.ntrLiveTick;
    w.__ticks = 0;
    w.ntrLiveTick = function () {
      w.__ticks = (w.__ticks ?? 0) + 1;
      tick.apply(this);
    };
  });
}

function ticks(page: Page): Promise<number> {
  return page.evaluate(() => (window as unknown as { __ticks?: number }).__ticks ?? 0);
}

async function adminContext(browser: Browser): Promise<{ context: BrowserContext; page: Page }> {
  const context = await browser.newContext({ storageState: liveAdminStateFile });
  return { context, page: await context.newPage() };
}

async function coachContext(browser: Browser): Promise<{ context: BrowserContext; page: Page }> {
  const context = await browser.newContext({ storageState: liveCoachStateFile });
  return { context, page: await context.newPage() };
}

test.describe.configure({ mode: 'serial', retries: 0 });

test.afterAll(async ({ browser }) => {
  test.setTimeout(30_000 + members.count() * 8_000);
  await members.deleteAll(browser);
});

test('fixture: the admin claims and makes the coach it changes things for', async ({ page, browser }) => {
  test.setTimeout(120_000);
  const claim = readFileSync(liveAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
  expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
  await claimAccount(page, claim, liveAdminCredentials.password, { spentAfterPendingIsClaimed: true });
  await signIn(page, liveAdminCredentials);
  await page.context().storageState({ path: liveAdminStateFile });

  const coachClaim = await createAccount(page, liveCoachCredentials.username, liveCoachCredentials.username, 'Coach');
  const context = await newContext(browser);
  try {
    const coach = await context.newPage();
    await claimAccount(coach, coachClaim, liveCoachCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(coach, liveCoachCredentials);
    await context.storageState({ path: liveCoachStateFile });
  } finally {
    await context.close();
  }
});

test('a card added, moved and archived elsewhere is drawn in place, tinted, with the focus following it', async ({
  browser,
}) => {
  test.setTimeout(150_000);
  const title = uniqueTitle('card');
  const a = await adminContext(browser);
  const b = await coachContext(browser);
  try {
    await gotoSettled(b.page, '/tasks/mine');
    await recordTints(b.page, 'board-card-updated');

    // Added: in To do, tinted, and the tint gone again by itself.
    const id = await createTaskForCoach(a.page, title);
    await expect(column(b.page, 'To do').locator('.board-card', { hasText: title })).toBeVisible(WITHIN_A_TICK);
    await expectTinted(b.page, title);
    await expect(card(b.page, title)).not.toHaveClass(/board-card-updated/, { timeout: 5_000 });

    // Moved, with the focus on its title: the title in its new column keeps
    // the focus, and the move is said.
    await cardTitle(b.page, title).focus();
    await moveTask(a.page, id, 'In progress');
    await expect(column(b.page, 'In progress').locator('.board-card', { hasText: title })).toBeVisible(WITHIN_A_TICK);
    await expect(column(b.page, 'To do').locator('.board-card', { hasText: title })).toHaveCount(0);
    await expect(cardTitle(b.page, title)).toBeFocused();
    await expectToast(b.page, `${title} moved to In progress.`);
    expect(await b.page.evaluate(() => window.scrollY)).toBe(0);

    // Archived while focused: the focus goes to its column's heading.
    await archiveTask(a.page);
    await expect(card(b.page, title)).toHaveCount(0, WITHIN_A_TICK);
    await expect(column(b.page, 'In progress').getByRole('heading')).toBeFocused();
    await expectToast(b.page, `${title} was archived.`);
  } finally {
    await a.context.close();
    await b.context.close();
  }
});

test('a card held in a drag is left alone until it is let go', async ({ browser }) => {
  test.setTimeout(150_000);
  const held = uniqueTitle('held');
  const other = uniqueTitle('other');
  const a = await adminContext(browser);
  const b = await coachContext(browser);
  try {
    await createTaskForCoach(a.page, held);
    const otherId = await createTaskForCoach(a.page, other);
    await gotoSettled(b.page, '/tasks/mine');
    await expect(card(b.page, held)).toBeVisible();
    await expect(column(b.page, 'To do').locator('.board-card', { hasText: other })).toBeVisible();

    // Lifted with the mouse (past the 6px threshold), and held.
    const box = (await card(b.page, held).boundingBox())!;
    await b.page.mouse.move(box.x + 6, box.y + 6);
    await b.page.mouse.down();
    await b.page.mouse.move(box.x + 30, box.y + 30, { steps: 5 });
    await expect(b.page.locator('html')).toHaveClass(/board-drag-active/);
    await card(b.page, held).evaluate((el) => ((el as unknown as { __held?: boolean }).__held = true));
    await countTicks(b.page);

    // Moved elsewhere while B holds the drag, and well past a tick: nothing
    // is sent, and nothing under the drag is redrawn.
    await moveTask(a.page, otherId, 'Done');
    await b.page.waitForTimeout(PERIOD * 2);
    expect(await ticks(b.page)).toBe(0);
    await expect(b.page.locator('html')).toHaveClass(/board-drag-active/);
    await expect(column(b.page, 'To do').locator('.board-card', { hasText: other })).toBeVisible();
    expect(await card(b.page, held).evaluate((el) => (el as unknown as { __held?: boolean }).__held)).toBe(true);

    // Let go (Escape cancels the drag): the next tick draws the move.
    await b.page.keyboard.press('Escape');
    await b.page.mouse.up();
    await expect(b.page.locator('html')).not.toHaveClass(/board-drag-active/);
    await expect(column(b.page, 'Done').locator('.board-card', { hasText: other })).toBeVisible(WITHIN_A_TICK);
    await expect(column(b.page, 'To do').locator('.board-card', { hasText: held })).toBeVisible();
  } finally {
    await a.context.close();
    await b.context.close();
  }
});

test("an open quick look says its task changed, then that it was archived, keeping what was typed", async ({
  browser,
}) => {
  test.setTimeout(150_000);
  const title = uniqueTitle('quick look');
  const typed = `${title} typed by B`;
  const a = await adminContext(browser);
  const b = await coachContext(browser);
  try {
    const id = await createTaskForCoach(a.page, title);
    await gotoSettled(b.page, '/tasks/mine');
    await clickSettled(b.page, cardTitle(b.page, title));
    await expect(b.page.locator('#board-dialog .task-editor')).toBeVisible();
    await waitForDomQuiet(b.page);
    await setForm(b.page, [['#board-dialog #task-editor-title', typed]]);

    // A edits the description on the task's page.
    await gotoSettled(a.page, `/tasks/${id}`);
    await setForm(a.page, [['#task-editor-description', 'Changed by the other browser.']]);
    await clickSettled(a.page, '#save-task');
    await expect(a.page.locator('#toasts-live')).toContainText('Saved.');

    await expect(b.page.locator('#quick-look-changed')).toHaveText(
      'This task was changed since you opened it. Reload it to see the change.',
      WITHIN_A_TICK,
    );
    await expect(b.page.locator('#quick-look-reload')).toBeVisible();
    await expect(b.page.locator('#board-dialog')).toBeVisible();
    await expect(b.page.locator('#board-dialog #task-editor-title')).toHaveValue(typed);

    await archiveTask(a.page);
    await expect(b.page.locator('#quick-look-archived')).toHaveText(
      'This task was archived since you opened it.',
      WITHIN_A_TICK,
    );
    await expect(b.page.locator('#quick-look-archived-close')).toBeVisible();
    await expect(b.page.locator('#quick-look-reload')).toHaveCount(0);
    await expect(b.page.locator('#board-dialog #task-editor-title')).toHaveValue(typed);

    // Close asks first, because something was typed.
    await clickSettled(b.page, '#quick-look-archived-close');
    await expect(b.page.locator('#board-dialog-confirm')).toBeVisible();
    await clickSettled(b.page, '#board-dialog-discard');
    await expect(b.page.locator('#board-dialog')).toBeHidden();
  } finally {
    await a.context.close();
    await b.context.close();
  }
});

test('the bell is renamed with its panel open and focused, and shows the new row at its next open', async ({
  browser,
}) => {
  test.setTimeout(120_000);
  const title = uniqueTitle('bell');
  const a = await adminContext(browser);
  const b = await coachContext(browser);
  try {
    await gotoSettled(b.page, '/tasks/mine');
    await b.page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const toggle = b.page.locator('#notification-toggle');
    await clickSettled(b.page, toggle);
    await expect(b.page.locator('#notification-panel')).toBeVisible();
    await toggle.focus();
    // Its accessible name: the visually hidden words and the numeral.
    const name = async () => ((await toggle.textContent()) ?? '').trim();
    const shown = await name();

    // Assigning B is a notification for B.
    await createTaskForCoach(a.page, title);
    await expect.poll(name, WITHIN_A_TICK).not.toBe(shown);
    await expect(toggle).toHaveAccessibleName(/^Notifications: \d+ unread/);
    await expect(b.page.locator('#notification-panel')).toBeVisible();
    await expect(toggle).toHaveAttribute('aria-expanded', 'true');
    await expect(toggle).toBeFocused();
    // The open panel's rows are kept as drawn until it is opened again.
    await expect(b.page.locator('#notification-panel')).not.toContainText(title);

    await b.page.keyboard.press('Escape');
    await expect(b.page.locator('#notification-panel')).toBeHidden();
    await clickSettled(b.page, toggle);
    await expect(b.page.locator('#notification-panel')).toContainText(title);
  } finally {
    await a.context.close();
    await b.context.close();
  }
});

test("the Documents link's count moves at a tick", async ({ browser }) => {
  test.setTimeout(150_000);
  // A parent of this file's own, and a Parents document highlighted long
  // ago (the documents rule, document-fixtures.ts's seedDocument): it counts
  // for every parent's link but rings only a parent who never opened
  // /documents, which no other spec's parent asserts. Seeded in the database,
  // which the link reads afresh at every tick (no counter in memory).
  const parent = await members.create(browser, 'parent', 'Parent');
  const context = await newContext(browser);
  let doc: SeededDocument | undefined;
  try {
    const page = await context.newPage();
    await signIn(page, parent);
    await gotoSettled(page, '/');
    await hurryLiveTicks(page, 2_000);
    const link = page.locator('#member-documents');
    const name = () => link.evaluate((el) => el.getAttribute('aria-label') ?? (el as HTMLElement).innerText);
    const before = await name();

    doc = seedDocument({
      heading: `E2E live highlights ${randomUUID().slice(0, 8)}`,
      title: `E2E live highlighted ${randomUUID().slice(0, 8)}`,
      roles: ['parent'],
      bytes: pdfBytes('live updates'),
      highlight: { since: new Date('2020-01-06T12:00:00Z') },
    });
    await expect.poll(name, WITHIN_A_TICK).not.toBe(before);
    await expect(link).toHaveAccessibleName(/^Documents, \d+ highlighted$/);
    await expect(link).toHaveClass(/(^|\s)member-link-highlighted(\s|$)/);
  } finally {
    removeSeededDocument(doc);
    await context.close();
  }
});

test('a claim shows in an open Accounts and Manage; Manage catches up after a question; a deletion is said', async ({
  browser,
}) => {
  test.setTimeout(180_000);
  const stamp = `${Date.now().toString(36)}${Math.random().toString(36).slice(2, 5)}`;
  const username = `e2e-live-acct-${stamp}`;
  members.track(username);
  const a = await adminContext(browser);
  const b = await coachContext(browser);
  try {
    await gotoSettled(b.page, `/admin/accounts/find/${encodeURIComponent(username)}`);
    await b.page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await recordTints(b.page, 'account-row-updated');

    // Created elsewhere: the row appears in B's search, tinted.
    await createAccount(a.page, username, username, 'Student');
    const row = accountRow(b.page, username);
    await expect(row).toBeVisible(WITHIN_A_TICK);
    await expectTinted(b.page, username);
    const id = ((await row.getAttribute('id')) ?? '').replace('account-row-', '');
    expect(id).toMatch(/^\d+$/);

    // B opens Manage and makes the link (not set up: at once).
    await clickSettled(b.page, row.locator('.account-manage-button'));
    await expect(b.page.locator(ACCOUNT_DIALOG)).toBeVisible();
    await expect(b.page.locator(`#manage-signs-in-value-${id}`)).toHaveText('Not set up');
    await clickSettled(b.page, `#new-claim-link-${id}`);
    const claim = ((await b.page.locator('#claim-link').textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim).toMatch(CLAIM_LINK);

    // Claimed through the link, in a browser of its own: Manage says so in
    // place, keeps the link and says it has been used; the row behind it is
    // redrawn too.
    await recordTints(b.page, 'account-row-updated');
    const claimer = await newContext(browser);
    try {
      await claimAccount(await claimer.newPage(), claim, PASSWORD);
    } finally {
      await claimer.close();
    }
    await expect(b.page.locator(`#manage-signs-in-value-${id}`)).toHaveText('Password', WITHIN_A_TICK);
    await expect(b.page.locator('#claim-link-used')).toHaveText('This link has been used.');
    await expect(b.page.locator('#claim-link')).toBeVisible();
    await expect(b.page.locator(ACCOUNT_DIALOG)).toBeVisible();
    await expectTinted(b.page, username);

    // A question over Manage holds it; a role changed meanwhile is drawn once
    // the question is answered.
    await clickSettled(b.page, `#new-claim-link-${id}`);
    await expect(b.page.locator(ACCOUNT_CONFIRM)).toBeVisible();
    await openManagePage(a.page, username);
    await setForm(a.page, [[`#role-select-${id}`, { option: 'Mentor' }]]);
    await clickSettled(a.page, `#apply-role-${id}`);
    await expect(manageStatus(a.page)).toContainText('to Mentor.');
    await b.page.waitForTimeout(PERIOD + 2_000);
    await expect(b.page.locator(ACCOUNT_CONFIRM)).toBeVisible();
    const roleShown = () =>
      b.page.locator(`#role-select-${id}`).evaluate((el) => (el as HTMLSelectElement).selectedOptions[0]?.text ?? '');
    expect(await roleShown()).toBe('Student');
    await clickSettled(b.page, '#account-claim-safe');
    await expect(b.page.locator(ACCOUNT_CONFIRM)).toBeHidden();
    await expect.poll(roleShown, WITHIN_A_TICK).toBe('Mentor');

    // Deleted elsewhere: said in place of the sections, with Close.
    await deleteAccountIfPresent(a.page, username);
    await expect(b.page.locator('#account-manage-deleted')).toHaveText('This account was deleted.', WITHIN_A_TICK);
    await expect(b.page.locator('#account-manage-deleted-close')).toBeVisible();
    await expect(b.page.locator('#claim-link')).toHaveCount(0);
    await expect(accountRow(b.page, username)).toHaveCount(0);
    await clickSettled(b.page, '#account-manage-deleted-close');
    await expect(b.page.locator(ACCOUNT_DIALOG)).toHaveCount(0);
  } finally {
    await a.context.close();
    await b.context.close();
  }
});

test('a card is not lifted while a tick is in flight, and lifts at the next move once its answer is in', async ({
  browser,
}) => {
  test.setTimeout(150_000);
  const held = uniqueTitle('held-in-flight');
  const other = uniqueTitle('other-in-flight');
  const a = await adminContext(browser);
  const b = await coachContext(browser);
  try {
    await createTaskForCoach(a.page, held);
    const otherId = await createTaskForCoach(a.page, other);
    await gotoSettled(b.page, '/tasks/mine');
    await expect(card(b.page, held)).toBeVisible();
    await countTicks(b.page);

    // B's next tick reaches the server late: its answer is still to come
    // while B presses and moves.
    // B's page sends nothing else, so its next POST is that tick.
    let toDelay = 1;
    await b.page.route('**/*', async (route) => {
      if (toDelay > 0 && route.request().method() === 'POST') {
        toDelay -= 1;
        await new Promise((r) => setTimeout(r, 3_000));
      }
      await route.continue();
    });
    await moveTask(a.page, otherId, 'Done');
    await expect.poll(() => ticks(b.page), WITHIN_A_TICK).toBeGreaterThan(0);
    expect(await b.page.evaluate(() => (window as unknown as { ntrLive: { inFlight(): boolean } }).ntrLive.inFlight())).toBe(
      true,
    );

    const box = (await card(b.page, held).boundingBox())!;
    await b.page.mouse.move(box.x + 6, box.y + 6);
    await b.page.mouse.down();
    await b.page.mouse.move(box.x + 30, box.y + 30, { steps: 5 });
    // Not lifted: the tick's answer may redraw the board under it.
    await expect(b.page.locator('html')).not.toHaveClass(/board-drag-active/);

    // The answer draws the move; the next move lifts the card.
    await expect(column(b.page, 'Done').locator('.board-card', { hasText: other })).toBeVisible(WITHIN_A_TICK);
    await b.page.mouse.move(box.x + 36, box.y + 36, { steps: 2 });
    await expect(b.page.locator('html')).toHaveClass(/board-drag-active/);
    await expect(card(b.page, held)).toHaveClass(/is-drag-origin/);

    await b.page.keyboard.press('Escape');
    await b.page.mouse.up();
    await expect(b.page.locator('html')).not.toHaveClass(/board-drag-active/);
  } finally {
    await a.context.close();
    await b.context.close();
  }
});

// Pressed and moved past the lift's 6px while a tick's answer is still to
// come, then released before it: the card was never lifted, but the press
// was a drag, so the click it ends in must not open the quick look.
test('a title pressed and moved during a tick, released before its answer, opens no quick look', async ({
  browser,
}) => {
  test.setTimeout(150_000);
  const held = uniqueTitle('held-released');
  const other = uniqueTitle('other-released');
  const a = await adminContext(browser);
  const b = await coachContext(browser);
  try {
    await createTaskForCoach(a.page, held);
    const otherId = await createTaskForCoach(a.page, other);
    await gotoSettled(b.page, '/tasks/mine');
    await expect(card(b.page, held)).toBeVisible();
    await countTicks(b.page);

    // B's page sends nothing else, so its next POST is that tick.
    let toDelay = 1;
    await b.page.route('**/*', async (route) => {
      if (toDelay > 0 && route.request().method() === 'POST') {
        toDelay -= 1;
        await new Promise((r) => setTimeout(r, 3_000));
      }
      await route.continue();
    });
    await moveTask(a.page, otherId, 'Done');
    await expect.poll(() => ticks(b.page), WITHIN_A_TICK).toBeGreaterThan(0);
    expect(await b.page.evaluate(() => (window as unknown as { ntrLive: { inFlight(): boolean } }).ntrLive.inFlight())).toBe(
      true,
    );

    // On the title, so a plain click would open the quick look.
    // board_drag.js swallows a click in the window's capture phase, so one
    // that reaches the document is one the title's quick look would get.
    await b.page.evaluate(() => {
      const w = window as unknown as { titleClicks: number };
      w.titleClicks = 0;
      document.addEventListener('click', (e) => {
        if ((e.target as Element).closest('li.board-card')) w.titleClicks += 1;
      });
    });
    const box = (await cardTitle(b.page, held).boundingBox())!;
    await b.page.mouse.move(box.x + 4, box.y + box.height / 2);
    await b.page.mouse.down();
    await b.page.mouse.move(box.x + 16, box.y + box.height / 2, { steps: 4 });
    await expect(b.page.locator('html')).not.toHaveClass(/board-drag-active/);
    await b.page.mouse.up();
    expect(await b.page.evaluate(() => (window as unknown as { titleClicks: number }).titleClicks)).toBe(0);

    await expect(column(b.page, 'Done').locator('.board-card', { hasText: other })).toBeVisible(WITHIN_A_TICK);
    await waitForDomQuiet(b.page);
    await expect(b.page.locator('#board-dialog')).toBeHidden();
    await expect(b.page).toHaveURL(/\/tasks\/mine$/);
  } finally {
    await a.context.close();
    await b.context.close();
  }
});

test('a coach demoted elsewhere while on Accounts is drawn the ordinary 404 at the next tick', async ({ browser }) => {
  test.setTimeout(150_000);
  const coach = await members.create(browser, 'demoted', 'Coach');
  const context = await newContext(browser);
  const a = await adminContext(browser);
  try {
    const page = await context.newPage();
    await signIn(page, coach);
    await gotoSettled(page, '/admin/accounts');
    await expect(page.locator('#member-admin')).toBeVisible();

    const id = await openManagePage(a.page, coach.username);
    await setForm(a.page, [[`#role-select-${id}`, { option: 'Mentor' }]]);
    await clickSettled(a.page, `#apply-role-${id}`);
    await expect(manageStatus(a.page)).toContainText('to Mentor.');

    await expect(page.locator('main h1')).toHaveText('Page not found', WITHIN_A_TICK);
    await expect(page).toHaveURL(/\/admin\/accounts$/);
    await expect(page.locator('#member-admin')).toHaveCount(0);
    await expect(page.locator('tr.account-row')).toHaveCount(0);
  } finally {
    await a.context.close();
    await context.close();
  }
});

// A demotion that leaves the page's own route open (every signed-in role may
// open /documents) rebuilds only the member area at the tick: the bell stays,
// for the document notice, but its task half goes, "View all notifications"
// with it (/notifications is a parent's 404). Nobody presses anything.
test('a coach made a parent elsewhere keeps the bell without View all notifications, at the next tick', async ({
  browser,
}) => {
  test.setTimeout(150_000);
  const coach = await members.create(browser, 'to-parent', 'Coach');
  const context = await newContext(browser);
  const a = await adminContext(browser);
  try {
    const page = await context.newPage();
    await signIn(page, coach);
    await gotoSettled(page, '/documents');
    await expect(page.locator('#member-tasks')).toBeVisible();
    await clickSettled(page, '#notification-toggle');
    await expect(page.locator('#notifications-view-all')).toBeVisible();
    await clickSettled(page, '#notification-toggle');
    await expect(page.locator('#notification-panel')).toBeHidden();
    await page.evaluate(() => ((window as unknown as { __sentinel?: string }).__sentinel = 'live'));
    await hurryLiveTicks(page, 1_000);

    const id = await openManagePage(a.page, coach.username);
    await setForm(a.page, [[`#role-select-${id}`, { option: 'Parent' }]]);
    await clickSettled(a.page, `#apply-role-${id}`);
    await expect(manageStatus(a.page)).toContainText('to Parent.');

    await expect(page.locator('#member-tasks')).toHaveCount(0, WITHIN_A_TICK);
    await expect(page.locator('#documents-heading')).toBeVisible();
    expect(await page.evaluate(() => (window as unknown as { __sentinel?: string }).__sentinel)).toBe('live');
    await clickSettled(page, '#notification-toggle');
    await expect(page.locator('#notification-panel')).toBeVisible();
    await expect(page.locator('#notifications-view-all')).toHaveCount(0);
  } finally {
    await a.context.close();
    await context.close();
  }
});

test('a tab whose sign-in ended elsewhere is signed out at its next tick', async ({ browser }) => {
  test.setTimeout(150_000);
  const member = await members.create(browser, 'ended', 'Coach');
  const context = await newContext(browser);
  const a = await adminContext(browser);
  try {
    const page = await context.newPage();
    await signIn(page, member);
    await gotoSettled(page, '/tasks/mine');

    // A new claim link, redeemed elsewhere: every sign-in of the account ends.
    const id = await openManagePage(a.page, member.username);
    await clickSettled(a.page, `#new-claim-link-${id}`);
    await clickSettled(a.page, '#account-claim-action');
    await expect(manageStatus(a.page)).toContainText(`New claim link for '${member.username}'`);
    const claim = ((await a.page.locator('.claim-link').textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim).toMatch(CLAIM_LINK);
    const elsewhere = await newContext(browser);
    try {
      await claimAccount(await elsewhere.newPage(), claim, `${PASSWORD}-again`);
    } finally {
      await elsewhere.close();
    }

    // Nobody presses anything in the tab.
    await expect(page).toHaveURL(/\/members(\?.*)?$/, WITHIN_A_TICK);
    await expect(page.locator('#signin-username')).toBeVisible();
    await expect(
      page.locator('[role="status"][aria-live="polite"]', { hasText: "You've been signed out. Sign in again." }),
    ).toBeVisible();
  } finally {
    await a.context.close();
    await context.close();
  }
});

test('a hidden tab sends no tick, and one at once when it is shown again', async ({ browser }) => {
  test.setTimeout(90_000);
  const b = await coachContext(browser);
  try {
    await gotoSettled(b.page, '/tasks/mine');
    await countTicks(b.page);
    let posts = 0;
    b.page.on('request', (request) => {
      if (request.method() === 'POST') posts += 1;
    });

    // Headless Chromium reports every page visible, a page behind another
    // included, so the tab is hidden the way the browser tells a script it
    // is: visibilityState, and its event.
    const setVisibility = (state: 'hidden' | 'visible') =>
      b.page.evaluate((s) => {
        Object.defineProperty(document, 'visibilityState', { configurable: true, get: () => s });
        document.dispatchEvent(new Event('visibilitychange'));
      }, state);
    await setVisibility('hidden');
    posts = 0;
    await b.page.waitForTimeout(PERIOD * 2 + 2_000);
    expect(await ticks(b.page)).toBe(0);
    expect(posts).toBe(0);

    // Shown, past due: one tick at once, then the ordinary period.
    await setVisibility('visible');
    await expect.poll(() => ticks(b.page), { timeout: 2_000 }).toBe(1);
    await b.page.waitForTimeout(PERIOD - 1_500);
    expect(await ticks(b.page)).toBe(1);
  } finally {
    await b.context.close();
  }
});
