import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  serverDatabaseFile,
  signOutAdminClaimLinkFile,
  signOutAdminCredentials,
  signOutAdminStateFile,
} from '../playwright.config';
import { CLAIM_LINK, createAccount, deleteAccountIfPresent, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { clickSettled, gotoSettled, markUnscripted, reloadSettled, submitForm } from '../wt-helpers';

// A tab whose sign-in has been ended somewhere else (a claim link redeemed, a
// reset, a Sign out in another tab) is signed out at its next navigation:
// it lands on /members with "You've been signed out. Sign in again.", and
// signing in there takes it back to the page it was going to. The design is
// docs/superpowers/specs/2026-11-28-change-password-design.md, goals 4-5.
//
// Serial, retries 0: the first test spends this file's own single-use claim
// link, and a retry of the group would find it spent.
test.describe.configure({ mode: 'serial', retries: 0 });

const PREFIX = 'e2e-soe-';
const NOTICE = "You've been signed out. Sign in again.";
const GONE_NOTICE = "This account no longer exists, so you've been signed out.";
// Shares no substring with any username here (the claim form refuses one
// that contains the account's own username).
const FIRST_PASSWORD = 'northtown-first-secret';
const SECOND_PASSWORD = 'northtown-second-secret';

async function signIn(page: Page, who: { username: string; password: string }) {
  await gotoSettled(page, '/members');
  await signInHere(page, who);
}

// The sign-in form on the page the tab is already on.
async function signInHere(page: Page, who: { username: string; password: string }) {
  await submitForm(
    page,
    [
      ['#signin-username', who.username],
      ['#signin-password', who.password],
    ],
    '.button-primary',
  );
}

async function adminPage(browser: Browser) {
  const context = await browser.newContext({ storageState: signOutAdminStateFile });
  return { context, page: await context.newPage() };
}

async function newContext(browser: Browser, javaScriptEnabled = true): Promise<BrowserContext> {
  const context = await browser.newContext({ javaScriptEnabled });
  if (!javaScriptEnabled) markUnscripted(context);
  return context;
}

// Every account freshMember made, deleted once the file is done (afterAll).
const created: string[] = [];

// A student (who holds use_task_board), or an account of `role`, created and
// claimed for this test alone, by a context that is then closed.
async function freshMember(browser: Browser, name: string, role = 'Student') {
  const username = `${PREFIX}${name}-${Date.now().toString(36)}`;
  created.push(username);
  const admin = await adminPage(browser);
  try {
    const claim = await createAccount(admin.page, username, `Member ${name}`, role);
    const claimer = await newContext(browser);
    try {
      await claimAccount(await claimer.newPage(), claim, FIRST_PASSWORD);
    } finally {
      await claimer.close();
    }
  } finally {
    await admin.context.close();
  }
  return { username, password: FIRST_PASSWORD };
}

// The admin mints a new claim link for the account, and a browser of its own
// redeems it with a new password: the account's every sign-in ends.
async function claimElsewhere(browser: Browser, username: string, password: string) {
  const admin = await adminPage(browser);
  let claim = '';
  try {
    const id = await openManagePage(admin.page, username);
    await clickSettled(admin.page, `#new-claim-link-${id}`);
    await expect(manageStatus(admin.page)).toContainText(`New claim link for '${username}'`);
    claim = ((await admin.page.locator('.claim-link').textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim).toMatch(CLAIM_LINK);
  } finally {
    await admin.context.close();
  }
  const elsewhere = await newContext(browser);
  try {
    await claimAccount(await elsewhere.newPage(), claim, password);
  } finally {
    await elsewhere.close();
  }
}

// node:sqlite, loaded without its "SQLite is an experimental feature"
// warning: that is a note about this Node release, not about the suite, and
// it is the only noise the file's output would otherwise carry. Node emits it
// once, synchronously, as the module first loads.
type Sqlite = typeof import('node:sqlite');
let sqlite: Sqlite | undefined;
function loadSqlite(): Sqlite {
  if (sqlite === undefined) {
    const emitWarning = process.emitWarning;
    process.emitWarning = ((warning: string | Error, ...rest: unknown[]) => {
      const text = typeof warning === 'string' ? warning : warning.message;
      if (text.includes('SQLite is an experimental feature')) {
        return;
      }
      (emitWarning as (...args: unknown[]) => void).call(process, warning, ...rest);
    }) as typeof process.emitWarning;
    try {
      // eslint-disable-next-line @typescript-eslint/no-require-imports
      sqlite = require('node:sqlite') as Sqlite;
    } finally {
      process.emitWarning = emitWarning;
    }
  }
  return sqlite;
}

// The newest link of this shape mailed to `recipient`. The suite's SMTP host
// cannot resolve, so the message stays in the outbox, and the outbox is the
// only place the raw token exists.
async function mailedLink(recipient: string, shape: RegExp): Promise<string> {
  let found = '';
  await expect
    .poll(
      () => {
        const db = new (loadSqlite().DatabaseSync)(serverDatabaseFile, { readOnly: true });
        try {
          const rows = db
            .prepare('select body from email_message where recipient = ? order by id desc')
            .all(recipient) as { body: string }[];
          for (const row of rows) {
            const match = row.body.match(shape);
            if (match) {
              found = match[0];
              return found;
            }
          }
          return '';
        } finally {
          db.close();
        }
      },
      { message: `a mail to ${recipient} carrying ${shape}` },
    )
    .not.toBe('');
  return found;
}

// The task sub-nav's Archive tab: with JavaScript an in-session navigation
// (ui::in_session), the same Wt session moving to /tasks/archive. A plain page
// link would be a new session, which a dead cookie simply leaves signed out.
function archiveTab(page: Page) {
  return page.locator('#tasks-tab-archive');
}

async function expectSignedOutNotice(page: Page) {
  await expect(page).toHaveURL(/\/members(\?.*)?$/);
  await expect(page.locator('#signin-username')).toBeVisible();
  await expect(page.locator('[role="status"][aria-live="polite"]', { hasText: NOTICE })).toBeVisible();
}

test.describe('sign out elsewhere', () => {
  test.afterAll(async ({ browser }) => {
    if (created.length === 0) {
      return;
    }
    const admin = await adminPage(browser);
    try {
      for (const username of created) {
        await deleteAccountIfPresent(admin.page, username);
      }
    } finally {
      await admin.context.close();
    }
  });

  test('the sign-out admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(signOutAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, signOutAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, signOutAdminCredentials);
    await expect(page.locator('.account-panel')).toBeVisible();
    await page.context().storageState({ path: signOutAdminStateFile });
  });

  test('a claim elsewhere signs an open tab out at its next navigation and returns it after sign-in', async ({
    browser,
  }) => {
    const member = await freshMember(browser, 'claim');
    const a = await newContext(browser);
    try {
      const page = await a.newPage();
      // The screens these navigations replace are retired, not destroyed,
      // and the members section rebuilds itself off the page after the
      // sign-in that returns the tab: none of that may reach the browser as
      // a script error (Wt would end the session on one).
      const scriptErrors: string[] = [];
      page.on('pageerror', (error) => scriptErrors.push(error.message));
      page.on('console', (message) => {
        if (message.type() === 'error') scriptErrors.push(message.text());
      });
      await signIn(page, member);
      await expect(page.locator('.account-panel')).toBeVisible();
      await gotoSettled(page, '/tasks');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

      await claimElsewhere(browser, member.username, SECOND_PASSWORD);

      await clickSettled(page, archiveTab(page));
      await expectSignedOutNotice(page);
      // Signed out in the header too: no Tasks link.
      await expect(page.locator('a', { hasText: /^Tasks$/ })).toHaveCount(0);

      await signInHere(page, { username: member.username, password: SECOND_PASSWORD });
      await expect(page).toHaveURL(/\/tasks\/archive$/);
      await expect(archiveTab(page)).toHaveAttribute('aria-current', 'page');
      await expect(page).toHaveTitle(/^Task board \| Northtown Robotics$/);
      await expect(page.locator('[role="status"]', { hasText: NOTICE })).toHaveCount(0);
      // Still a working session: the board's own in-session navigation.
      await clickSettled(page, '#tasks-tab-board');
      await expect(page).toHaveURL(/\/tasks$/);
      await expect(page.locator('#tasks-tab-board')).toHaveAttribute('aria-current', 'page');
      expect(scriptErrors).toEqual([]);
    } finally {
      await a.close();
    }
  });

  test('redeeming a link in a browser signed in as someone else signs that tab out', async ({ browser }) => {
    const username = `${PREFIX}other-${Date.now().toString(36)}`;
    created.push(username);
    // Its own sign-in: the claim below ends it (an explicit Sign out), and the
    // file's shared admin state must survive.
    const admin = { context: await newContext(browser), page: undefined as unknown as Page };
    admin.page = await admin.context.newPage();
    try {
      await signIn(admin.page, signOutAdminCredentials);
      await expect(admin.page.locator('.account-panel')).toBeVisible();
      const claim = await createAccount(admin.page, username, 'Member other', 'Student');
      await gotoSettled(admin.page, '/members');
      await expect(admin.page.locator('.account-panel')).toBeVisible();

      await claimAccount(admin.page, claim, FIRST_PASSWORD);
      await expect(admin.page.locator('main')).toContainText(
        'Any other browser signed in to this account has been signed out.',
      );
      // Still on the done state, and signed out in the header.
      await expect(admin.page.locator('a', { hasText: /^My account$/ })).toHaveCount(0);
      await expect(admin.page.locator('a', { hasText: /^Admin$/ })).toHaveCount(0);
      await gotoSettled(admin.page, '/members');
      await expect(admin.page.locator('#signin-username')).toBeVisible();
    } finally {
      await admin.context.close();
    }
  });

  test('a reset elsewhere does the same', async ({ browser }) => {
    const member = await freshMember(browser, 'reset');
    const address = `${member.username}@example.invalid`;
    const a = await newContext(browser);
    try {
      const page = await a.newPage();
      await signIn(page, member);
      await expect(page.locator('.account-panel')).toBeVisible();

      // A confirmed address: a reset is offered for nothing less.
      await page.locator('#email-address').fill(address);
      await clickSettled(page, '#email-save');
      await expect(page.locator('#email-status')).toBeVisible();
      const verify = await mailedLink(address, /\/verify\/[0-9a-f]{64}/);
      const confirmer = await newContext(browser);
      try {
        await gotoSettled(await confirmer.newPage(), verify);
      } finally {
        await confirmer.close();
      }

      await gotoSettled(page, '/tasks');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

      // Elsewhere, signed out: "Forgot your password?", then the mailed link.
      const elsewhere = await newContext(browser);
      try {
        const other = await elsewhere.newPage();
        await gotoSettled(other, '/members');
        await submitForm(other, [['#reset-username', member.username]], '#reset-request');
        await expect(other.locator('#reset-summary')).toContainText('a link is on its way');
        const reset = await mailedLink(address, /\/claim\/[0-9a-f]{64}/);
        await claimAccount(other, reset, SECOND_PASSWORD);
      } finally {
        await elsewhere.close();
      }

      await clickSettled(page, archiveTab(page));
      await expectSignedOutNotice(page);
      await signInHere(page, { username: member.username, password: SECOND_PASSWORD });
      await expect(page).toHaveURL(/\/tasks\/archive$/);
    } finally {
      await a.close();
    }
  });

  test('a stale tab does not sign out a newer sign-in in the same browser', async ({ browser }) => {
    const member = await freshMember(browser, 'stale');
    const a = await newContext(browser);
    try {
      const tab1 = await a.newPage();
      await signIn(tab1, member);
      await expect(tab1.locator('.account-panel')).toBeVisible();
      await gotoSettled(tab1, '/tasks');
      const tab2 = await a.newPage();
      await gotoSettled(tab2, '/tasks');
      await expect(archiveTab(tab2)).toBeVisible();

      await claimElsewhere(browser, member.username, SECOND_PASSWORD);

      // Tab 1 finds out and signs in again: the browser's cookie is now a
      // new, valid sign-in.
      await clickSettled(tab1, archiveTab(tab1));
      await expectSignedOutNotice(tab1);
      await signInHere(tab1, { username: member.username, password: SECOND_PASSWORD });
      await expect(tab1).toHaveURL(/\/tasks\/archive$/);

      // Tab 2 still holds the old sign-in in memory, and finds out too...
      await clickSettled(tab2, archiveTab(tab2));
      await expectSignedOutNotice(tab2);

      // ...without taking tab 1's new sign-in with it: the cookie stays.
      await reloadSettled(tab1);
      await expect(tab1).toHaveURL(/\/tasks\/archive$/);
      await expect(archiveTab(tab1)).toBeVisible();
    } finally {
      await a.close();
    }
  });

  test('without JavaScript, a signed-out tab lands on /members and returns after sign-in', async ({ browser }) => {
    const member = await freshMember(browser, 'nojs');
    const a = await newContext(browser, false);
    try {
      const page = await a.newPage();
      await signIn(page, member);
      await expect(page.locator('.account-panel')).toBeVisible();

      await claimElsewhere(browser, member.username, SECOND_PASSWORD);

      // The header's Tasks link, an InternalPath link: without JavaScript a
      // request in this same Wt session (it carries the session), which is
      // the session that finds out.
      await page.locator('a', { hasText: /^Tasks$/ }).click();
      await expectSignedOutNotice(page);

      // The form post: its answer redirects the address bar to the page.
      await signInHere(page, { username: member.username, password: SECOND_PASSWORD });
      await expect(page).toHaveURL(/\/tasks(\?.*)?$/);
      await expect(page.locator('#tasks-tab-board')).toHaveAttribute('aria-current', 'page');
    } finally {
      await a.close();
    }
  });

  test("someone else signing in on a signed-out tab is not sent to the previous member's page", async ({ browser }) => {
    const first = await freshMember(browser, 'first');
    const second = await freshMember(browser, 'second');
    const a = await newContext(browser);
    try {
      const page = await a.newPage();
      await signIn(page, first);
      await expect(page.locator('.account-panel')).toBeVisible();
      await gotoSettled(page, '/tasks');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

      await claimElsewhere(browser, first.username, SECOND_PASSWORD);
      await clickSettled(page, archiveTab(page));
      await expectSignedOutNotice(page);

      // A different member at the same keyboard: My account, as a plain
      // sign-in, not the first member's archive.
      await signInHere(page, second);
      await expect(page.locator('.account-panel')).toBeVisible();
      await expect(page).toHaveURL(/\/members$/);
      await expect(page.locator('h1')).toHaveText('My account');
    } finally {
      await a.close();
    }
  });

  test('an account deleted while its tab is open: the tab lands on /members saying so, with nothing to return to', async ({
    browser,
  }) => {
    const member = await freshMember(browser, 'gone');
    const a = await newContext(browser);
    try {
      const page = await a.newPage();
      await signIn(page, member);
      await expect(page.locator('.account-panel')).toBeVisible();
      await gotoSettled(page, '/tasks');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

      const admin = await adminPage(browser);
      try {
        await deleteAccountIfPresent(admin.page, member.username);
      } finally {
        await admin.context.close();
      }

      await clickSettled(page, archiveTab(page));
      await expect(page).toHaveURL(/\/members$/);
      await expect(page.locator('[role="status"][aria-live="polite"]', { hasText: GONE_NOTICE })).toBeVisible();
      await expect(page.locator('[role="status"]', { hasText: NOTICE })).toHaveCount(0);
    } finally {
      await a.close();
    }
  });

  // A press that writes or loads from the server re-checks the sign-in too
  // (the spec's goal 4), not only a navigation: the tab never leaves the page
  // it is on before the press, and the press does nothing.
  test('an in-place press signs the tab out: a task Save', async ({ browser }) => {
    const member = await freshMember(browser, 'save');
    const title = `Sign-out save fixture ${Date.now().toString(36)}`;
    const admin = await adminPage(browser);
    let taskPath = '';
    try {
      await gotoSettled(admin.page, '/tasks/new');
      await submitForm(admin.page, [['#task-title', title]], '#task-create-open');
      await expect(admin.page).toHaveURL(/\/tasks\/\d+$/);
      taskPath = new URL(admin.page.url()).pathname;
    } finally {
      await admin.context.close();
    }

    const a = await newContext(browser);
    try {
      const page = await a.newPage();
      const scriptErrors: string[] = [];
      page.on('pageerror', (error) => scriptErrors.push(error.message));
      await signIn(page, member);
      await expect(page.locator('.account-panel')).toBeVisible();
      await gotoSettled(page, taskPath);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#task-editor-title').fill(`${title}, renamed`);

      await claimElsewhere(browser, member.username, SECOND_PASSWORD);

      await clickSettled(page, '#save-task');
      await expectSignedOutNotice(page);

      await signInHere(page, { username: member.username, password: SECOND_PASSWORD });
      await expect(page).toHaveURL(new RegExp(`${taskPath}$`));
      // The Save did nothing.
      await expect(page.locator('h1')).toHaveText(title);
      await expect(page.locator('#task-editor-title')).toHaveValue(title);
      expect(scriptErrors).toEqual([]);
    } finally {
      await a.close();
    }
  });

  test('an in-place press signs the tab out: opening the bell', async ({ browser }) => {
    const member = await freshMember(browser, 'bell');
    const a = await newContext(browser);
    try {
      const page = await a.newPage();
      const scriptErrors: string[] = [];
      page.on('pageerror', (error) => scriptErrors.push(error.message));
      await signIn(page, member);
      await expect(page.locator('.account-panel')).toBeVisible();
      await gotoSettled(page, '/tasks');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(page.locator('#notification-toggle')).toBeVisible();

      await claimElsewhere(browser, member.username, SECOND_PASSWORD);

      await clickSettled(page, '#notification-toggle');
      await expectSignedOutNotice(page);
      // The bell went with the sign-in, its panel never opened.
      await expect(page.locator('#notification-toggle')).toHaveCount(0);
      await expect(page.locator('#notification-panel')).toHaveCount(0);

      await signInHere(page, { username: member.username, password: SECOND_PASSWORD });
      await expect(page).toHaveURL(/\/tasks$/);
      // A working bell again, for the new sign-in.
      await clickSettled(page, '#notification-toggle');
      await expect(page.locator('#notification-panel')).toBeVisible();
      expect(scriptErrors).toEqual([]);
    } finally {
      await a.close();
    }
  });

  test("an in-place press signs the tab out: an admin screen's Register", async ({ browser }) => {
    const member = await freshMember(browser, 'admin', 'Admin');
    const terminal = `${PREFIX}terminal-${Date.now().toString(36)}`;
    const a = await newContext(browser);
    try {
      const page = await a.newPage();
      await signIn(page, member);
      await expect(page.locator('.account-panel')).toBeVisible();
      await gotoSettled(page, '/attendance/terminals');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#terminal-name').fill(terminal);

      await claimElsewhere(browser, member.username, SECOND_PASSWORD);

      await clickSettled(page, '#terminal-register');
      await expectSignedOutNotice(page);

      await signInHere(page, { username: member.username, password: SECOND_PASSWORD });
      await expect(page).toHaveURL(/\/attendance\/terminals$/);
      // Nothing was registered.
      await expect(page.locator('main')).not.toContainText(terminal);
    } finally {
      await a.close();
    }
  });

  test("an in-place press signs the tab out: an admin content editor's Save", async ({ browser }) => {
    const member = await freshMember(browser, 'sponsor', 'Admin');
    const a = await newContext(browser);
    try {
      const page = await a.newPage();
      await signIn(page, member);
      await expect(page.locator('.account-panel')).toBeVisible();
      await gotoSettled(page, '/admin/sponsors');
      const href = await page.locator('main a[href*="/admin/sponsors/"]').first().getAttribute('href');
      expect(href, 'no sponsor to edit').toBeTruthy();
      const editor = new URL(href!, page.url()).pathname;
      await gotoSettled(page, editor);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const name = page.locator('#sponsor-name');
      const before = await name.inputValue();
      await name.fill(`${before} (renamed by a signed-out tab)`);

      await claimElsewhere(browser, member.username, SECOND_PASSWORD);

      await clickSettled(page, '#save-sponsor');
      await expectSignedOutNotice(page);

      await signInHere(page, { username: member.username, password: SECOND_PASSWORD });
      await expect(page).toHaveURL(new RegExp(`${editor}$`));
      // The Save did nothing.
      await expect(page.locator('#sponsor-name')).toHaveValue(before);
    } finally {
      await a.close();
    }
  });

  test("signing out in one tab signs out the browser's other tabs at their next navigation", async ({ browser }) => {
    const member = await freshMember(browser, 'tabs');
    const a = await newContext(browser);
    try {
      const tab1 = await a.newPage();
      await signIn(tab1, member);
      await expect(tab1.locator('.account-panel')).toBeVisible();
      const tab2 = await a.newPage();
      await gotoSettled(tab2, '/tasks');
      await expect(archiveTab(tab2)).toBeVisible();

      await clickSettled(tab1, '.account-sign-out');
      await expect(tab1.locator('#signin-username')).toBeVisible();
      // An explicit Sign out says nothing about having been signed out.
      await expect(tab1.locator('[role="status"]', { hasText: NOTICE })).toHaveCount(0);

      await clickSettled(tab2, archiveTab(tab2));
      await expectSignedOutNotice(tab2);
    } finally {
      await a.close();
    }
  });
});
