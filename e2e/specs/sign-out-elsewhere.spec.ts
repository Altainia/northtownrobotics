import { test, expect, type Browser, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  serverDatabaseFile,
  signOutAdminClaimLinkFile,
  signOutAdminCredentials,
  signOutAdminStateFile,
} from '../playwright.config';
import { CLAIM_LINK, createAccount, deleteAccountIfPresent, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import { workingCopyOf } from '../draft-fixtures';
import { clickSettled, gotoSettled, reloadSettled, submitForm } from '../wt-helpers';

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
const THIRD_PASSWORD = 'northtown-third-secret';
const CHANGED = "Password changed. You've been signed out everywhere else; tabs in this browser stay signed in.";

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
    'main .button-primary',
  );
}

// Every account freshMember made, deleted once the file is done (afterAll).
const members = freshMembers({ prefix: PREFIX, adminStateFile: signOutAdminStateFile, password: FIRST_PASSWORD });
const adminPage = members.adminPage;
const freshMember = members.create;

// The admin mints a new claim link for the account, and a browser of its own
// redeems it with a new password: the account's every sign-in ends.
async function claimElsewhere(browser: Browser, username: string, password: string) {
  const admin = await adminPage(browser);
  let claim = '';
  try {
    const id = await openManagePage(admin.page, username);
    // The account is set up, so the new link asks first.
    await clickSettled(admin.page, `#new-claim-link-${id}`);
    await clickSettled(admin.page, '#account-claim-action');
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

// In a browser of its own: the old password no longer signs in, the new one
// does.
async function expectOnlyPasswordSignsIn(browser: Browser, username: string, old: string, current: string) {
  const c = await newContext(browser);
  try {
    const page = await c.newPage();
    await signIn(page, { username, password: old });
    await expect(page.locator('#signin-summary')).toBeVisible();
    await expect(page.locator('.account-panel')).toHaveCount(0);
    await signInHere(page, { username, password: current });
    await expect(page.locator('.account-panel')).toBeVisible();
  } finally {
    await c.close();
  }
}

test.describe('sign out elsewhere', () => {
  test.afterAll(async ({ browser }) => {
    // A few seconds per account through Manage's delete, and this file makes
    // over a dozen: the default hook timeout is not enough.
    test.setTimeout(30_000 + members.count() * 8_000);
    await members.deleteAll(browser);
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
    const stamp = Date.now().toString(36);
    const username = `${PREFIX}other-${stamp}`;
    members.track(username);
    // Its own sign-in: the claim below ends it (an explicit Sign out), and the
    // file's shared admin state must survive.
    const admin = { context: await newContext(browser), page: undefined as unknown as Page };
    admin.page = await admin.context.newPage();
    try {
      await signIn(admin.page, signOutAdminCredentials);
      await expect(admin.page.locator('.account-panel')).toBeVisible();
      const claim = await createAccount(admin.page, username, `Member other ${stamp}`, 'Student');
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

  // The mail icon is a header_panel like the bell: its press re-checks the
  // sign-in first and, ended, opens nothing (Review Focus 4). An Admin, so it
  // may open the inbox; the suite publishes /contact, so contact is in use.
  test('an in-place press signs the tab out: opening the mail icon', async ({ browser }) => {
    const member = await freshMember(browser, 'mail', 'Admin');
    const a = await newContext(browser);
    try {
      const page = await a.newPage();
      const scriptErrors: string[] = [];
      page.on('pageerror', (error) => scriptErrors.push(error.message));
      await signIn(page, member);
      await expect(page.locator('.account-panel')).toBeVisible();
      await gotoSettled(page, '/tasks');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(page.locator('#mail-toggle')).toBeVisible();

      await claimElsewhere(browser, member.username, SECOND_PASSWORD);

      await clickSettled(page, '#mail-toggle');
      await expectSignedOutNotice(page);
      // The icon went with the sign-in, its panel never opened.
      await expect(page.locator('#mail-toggle')).toHaveCount(0);
      await expect(page.locator('#mail-panel')).toHaveCount(0);

      await signInHere(page, { username: member.username, password: SECOND_PASSWORD });
      await expect(page).toHaveURL(/\/tasks$/);
      // A working mail icon again, for the new sign-in.
      await clickSettled(page, '#mail-toggle');
      await expect(page.locator('#mail-panel')).toBeVisible();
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
      const typed = `${before} (renamed by a signed-out tab)`;
      await name.fill(typed);
      // Stored as this member's working copy while still signed in (the
      // drafted editors save as you go), so it is kept whatever follows.
      await expect(page.locator('#discard-mine')).toBeVisible({ timeout: 15_000 });

      await claimElsewhere(browser, member.username, SECOND_PASSWORD);

      await clickSettled(page, '#save-draft');
      await expectSignedOutNotice(page);

      await signInHere(page, { username: member.username, password: SECOND_PASSWORD });
      await expect(page).toHaveURL(new RegExp(`${editor}$`));
      // The Submit did nothing: no draft. The typing is the member's own
      // working copy, stored before the sign-in ended.
      await expect(page.locator('#draft-banner')).toHaveCount(0);
      await expect(page.locator('#sponsor-name')).toHaveValue(typed);
      await clickSettled(page, '#discard-mine');
      await clickSettled(page, '#discard-mine-confirm');
      await expect(page.locator('#sponsor-name')).toHaveValue(before);
    } finally {
      await a.close();
    }
  });

  // The working-copy spec: every store re-checks the sign-in. Typing in a
  // drafted editor after the sign-in ended elsewhere is sent by the autosave
  // with nobody pressing anything; that store retires the tab and writes no
  // copy, under this account or anyone's.
  test('an autosave after the sign-in ended signs the tab out and stores nothing', async ({ browser }) => {
    const member = await freshMember(browser, 'autosave', 'Admin');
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

      await claimElsewhere(browser, member.username, SECOND_PASSWORD);

      // Typing only: the store is the script's, about two seconds later.
      await name.fill(`${before} (typed after the sign-in ended)`);
      await expectSignedOutNotice(page);
      expect(workingCopyOf(member.username, 'sponsor')).toBeNull();

      // Signed in again, the editor shows what is saved, not the typing.
      await signInHere(page, { username: member.username, password: SECOND_PASSWORD });
      await expect(page).toHaveURL(new RegExp(`${editor}$`));
      await expect(page.locator('#sponsor-name')).toHaveValue(before);
      await expect(page.locator('#discard-mine')).toBeHidden();
      expect(workingCopyOf(member.username, 'sponsor')).toBeNull();
    } finally {
      await a.close();
    }
  });

  // A password change in My account (the spec's goals 1-2): this browser's
  // tabs keep their sign-in, every other browser's ends.
  test("changing the password keeps this browser's tabs and signs out other browsers", async ({ browser }) => {
    const member = await freshMember(browser, 'change');
    const a = await newContext(browser);
    const b = await newContext(browser);
    try {
      const a1 = await a.newPage();
      const scriptErrors: string[] = [];
      a1.on('pageerror', (error) => scriptErrors.push(error.message));
      await signIn(a1, member);
      await expect(a1.locator('.account-panel')).toBeVisible();
      const a2 = await a.newPage();
      await gotoSettled(a2, '/tasks');
      await expect(archiveTab(a2)).toBeVisible();
      await a2.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const b1 = await b.newPage();
      await signIn(b1, member);
      await expect(b1.locator('.account-panel')).toBeVisible();
      await gotoSettled(b1, '/tasks');
      await b1.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

      // The popup, from the Signing in card (built on the Ajax upgrade).
      await gotoSettled(a1, '/members');
      await expect(a1.locator('#signin-card')).toContainText('Password: set');
      await clickSettled(a1, '#change-password-open');
      const dialog = a1.locator('dialog#change-password-dialog[open]');
      await expect(dialog).toBeVisible();
      await expect(a1.locator('#change-password-dialog-title')).toHaveText('Change password');
      await expect(a1.locator('#change-password-current')).toBeFocused();
      await a1.locator('#change-password-current').fill(member.password);
      await a1.locator('#change-password-new').fill(SECOND_PASSWORD);
      await a1.locator('#change-password-again').fill(SECOND_PASSWORD);
      await clickSettled(a1, '#change-password-submit');
      await expect(dialog).toHaveCount(0);
      await expect(a1.locator('#signin-card-status')).toHaveText(CHANGED);
      await expect(a1.locator('#change-password-open')).toBeFocused();
      // Nothing typed stays in the closed popup's markup.
      await expect(a1.locator('#change-password-current')).toHaveCount(0);

      // This browser's other tab is still signed in...
      await clickSettled(a2, archiveTab(a2));
      await expect(a2).toHaveURL(/\/tasks\/archive$/);
      await expect(archiveTab(a2)).toHaveAttribute('aria-current', 'page');
      // ...and the other browser is not.
      await clickSettled(b1, archiveTab(b1));
      await expectSignedOutNotice(b1);

      await expectOnlyPasswordSignsIn(browser, member.username, member.password, SECOND_PASSWORD);
      expect(scriptErrors).toEqual([]);
    } finally {
      await a.close();
      await b.close();
    }
  });

  test('without JavaScript, the change page works', async ({ browser }) => {
    const member = await freshMember(browser, 'change-nojs');
    const a = await newContext(browser, false);
    const b = await newContext(browser);
    try {
      const a1 = await a.newPage();
      await signIn(a1, member);
      await expect(a1.locator('.account-panel')).toBeVisible();
      const b1 = await b.newPage();
      await signIn(b1, member);
      await expect(b1.locator('.account-panel')).toBeVisible();
      await gotoSettled(b1, '/tasks');
      await b1.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

      // No popup without scripts: the card links to the page instead.
      await expect(a1.locator('#change-password-open')).toHaveCount(0);
      await a1.locator('#change-password-link').click();
      await expect(a1).toHaveURL(/\/account\/password$/);
      await expect(a1.locator('h1')).toHaveText('Change password');
      await expect(a1).toHaveTitle(/^Change password \| Northtown Robotics$/);

      // A refusal first: it names the field and changes nothing.
      await submitForm(
        a1,
        [
          ['#change-password-current', member.password],
          ['#change-password-new', SECOND_PASSWORD],
          ['#change-password-again', `${SECOND_PASSWORD}x`],
        ],
        '#change-password-submit',
      );
      await expect(a1.locator('#change-password-summary')).toHaveText("The new passwords don't match.");
      await expect(a1.locator('#change-password-again')).toHaveAttribute('aria-invalid', 'true');

      await submitForm(
        a1,
        [
          ['#change-password-current', member.password],
          ['#change-password-new', SECOND_PASSWORD],
          ['#change-password-again', SECOND_PASSWORD],
        ],
        '#change-password-submit',
      );
      await expect(a1.locator('.change-password-page [role="status"]')).toHaveText(CHANGED);
      await expect(a1.locator('#change-password-summary')).toBeHidden();
      const back = a1.locator('#change-password-done-back');
      await expect(back).toHaveText('Back to My account');
      await back.click();
      await expect(a1).toHaveURL(/\/members$/);
      await expect(a1.locator('.account-panel')).toBeVisible();

      await clickSettled(b1, archiveTab(b1));
      await expectSignedOutNotice(b1);

      await expectOnlyPasswordSignsIn(browser, member.username, member.password, SECOND_PASSWORD);
    } finally {
      await a.close();
      await b.close();
    }
  });

  test('a signed-out visitor to /account/password gets the 404', async ({ page }) => {
    const response = await gotoSettled(page, '/account/password');
    expect(response?.status()).toBe(404);
    await expect(page.locator('h1')).toHaveText('Page not found');
    await expect(page.locator('#change-password-current')).toHaveCount(0);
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

  // One sign-in per browser (the design's addendum): the signed-out notice
  // asks every open tab to sign in again, so after a claim one browser holds
  // two sign-ins, one per tab. The northtown_browser cookie groups them: a
  // password change in one tab keeps both, and Sign out in one ends both.
  test('two tabs that each signed in again after a claim are one browser to a change and to Sign out', async ({
    browser,
  }) => {
    const member = await freshMember(browser, 'browser');
    const a = await newContext(browser);
    const b = await newContext(browser);
    try {
      const tab1 = await a.newPage();
      await signIn(tab1, member);
      await expect(tab1.locator('.account-panel')).toBeVisible();
      const cookies = await a.cookies();
      const browserCookie = cookies.find((c) => c.name === 'northtown_browser');
      expect(browserCookie?.value).toMatch(/^[0-9a-f]{64}$/);
      expect(browserCookie?.httpOnly).toBe(true);
      expect(browserCookie?.sameSite).toBe('Lax');
      await gotoSettled(tab1, '/tasks');
      await tab1.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const tab2 = await a.newPage();
      await gotoSettled(tab2, '/tasks');
      await expect(archiveTab(tab2)).toBeVisible();
      await tab2.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

      await claimElsewhere(browser, member.username, SECOND_PASSWORD);

      // Each tab is told, and each signs in again: two sign-ins, tab 2's
      // last, so the browser's session cookie is tab 2's.
      await clickSettled(tab1, archiveTab(tab1));
      await expectSignedOutNotice(tab1);
      await signInHere(tab1, { username: member.username, password: SECOND_PASSWORD });
      await expect(tab1).toHaveURL(/\/tasks\/archive$/);
      await clickSettled(tab2, archiveTab(tab2));
      await expectSignedOutNotice(tab2);
      await signInHere(tab2, { username: member.username, password: SECOND_PASSWORD });
      await expect(tab2).toHaveURL(/\/tasks\/archive$/);
      // The browser's id is the one it started with.
      expect((await a.cookies()).find((c) => c.name === 'northtown_browser')?.value).toBe(browserCookie?.value);

      // Another browser, signed in as the same member.
      const other = await b.newPage();
      await signIn(other, { username: member.username, password: SECOND_PASSWORD });
      await expect(other.locator('.account-panel')).toBeVisible();
      await gotoSettled(other, '/tasks');
      await other.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

      // A password change in tab 1, reached by the main navigation's link
      // inside tab 1's own Wt session: a page load would restore the cookie's
      // sign-in, tab 2's, and the two tabs would hold one sign-in again.
      await clickSettled(tab1, tab1.locator('nav a', { hasText: /^My account$/ }).first());
      await expect(tab1).toHaveURL(/\/members$/);
      await clickSettled(tab1, '#change-password-open');
      const dialog = tab1.locator('dialog#change-password-dialog[open]');
      await expect(dialog).toBeVisible();
      await tab1.locator('#change-password-current').fill(SECOND_PASSWORD);
      await tab1.locator('#change-password-new').fill(THIRD_PASSWORD);
      await tab1.locator('#change-password-again').fill(THIRD_PASSWORD);
      await clickSettled(tab1, '#change-password-submit');
      await expect(dialog).toHaveCount(0);
      await expect(tab1.locator('#signin-card-status')).toHaveText(CHANGED);

      // ...leaves tab 2 signed in at its next navigation...
      await clickSettled(tab2, '#tasks-tab-board');
      await expect(tab2).toHaveURL(/\/tasks$/);
      await expect(tab2.locator('#tasks-tab-board')).toHaveAttribute('aria-current', 'page');
      // ...and a page load in this browser, which carries the cookie: tab 2's
      // sign-in, not tab 1's. A new tab rather than a reload of tab 1, so tab 1
      // keeps its own sign-in for the Sign out below: a reloaded tab 1 would
      // share tab 2's, and Sign out would end tab 2 even without the browser id.
      const tab3 = await a.newPage();
      await gotoSettled(tab3, '/members');
      await expect(tab3.locator('.account-panel')).toBeVisible();
      await tab3.close();
      // The other browser was signed out by the change; it signs in again.
      await clickSettled(other, archiveTab(other));
      await expectSignedOutNotice(other);
      await signInHere(other, { username: member.username, password: THIRD_PASSWORD });
      await expect(other).toHaveURL(/\/tasks\/archive$/);

      // Sign out in tab 1 signs tab 2 out at its next navigation...
      await clickSettled(tab1, '.account-sign-out');
      await expect(tab1.locator('#signin-username')).toBeVisible();
      // An explicit Sign out, not a sign-in found ended: no notice.
      await expect(tab1.locator('[role="status"]', { hasText: NOTICE })).toHaveCount(0);
      await clickSettled(tab2, archiveTab(tab2));
      await expectSignedOutNotice(tab2);
      // ...and leaves the other browser signed in.
      await clickSettled(other, '#tasks-tab-board');
      await expect(other).toHaveURL(/\/tasks$/);
      await expect(other.locator('#tasks-tab-board')).toHaveAttribute('aria-current', 'page');
      await reloadSettled(other);
      await expect(other).toHaveURL(/\/tasks$/);
      await expect(archiveTab(other)).toBeVisible();

      // Sign out gave the browser a new id, so a copy of the old one is no
      // longer this browser's...
      const renewed = (await a.cookies()).find((c) => c.name === 'northtown_browser')?.value ?? '';
      expect(renewed).toMatch(/^[0-9a-f]{64}$/);
      expect(renewed).not.toBe(browserCookie?.value);
      // ...and the next sign-in in the tab that signed out is recorded under it.
      await signInHere(tab1, { username: member.username, password: THIRD_PASSWORD });
      await expect(tab1.locator('.account-panel')).toBeVisible();
      const db = new (loadSqlite().DatabaseSync)(serverDatabaseFile, { readOnly: true });
      try {
        const ids = (
          db
            .prepare(
              'select t.browser_id from auth_session_token t join auth_user u on u.id = t.user_id where u.username = ?',
            )
            .all(member.username) as { browser_id: string }[]
        ).map((row) => row.browser_id);
        expect(ids).toContain(renewed);
        expect(ids).not.toContain(browserCookie?.value);
      } finally {
        db.close();
      }
    } finally {
      await a.close();
      await b.close();
    }
  });
});
