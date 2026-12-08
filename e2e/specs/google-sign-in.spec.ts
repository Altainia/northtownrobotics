import { test, expect, type Browser, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import { googleAdminClaimLinkFile, googleAdminCredentials, googleAdminStateFile } from '../playwright.config';
import { CLAIM_LINK, createAccount, deleteAccountIfPresent, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { useGoogleIdentity } from '../fake-google';
import { newContext } from '../fresh-member';
import { clickSettled, gotoSettled, markUnscripted, submitForm } from '../wt-helpers';

// Signing in with Google, and setting up an account with Google on the claim
// page (spec 2026-12-08-google-sign-in), through the fake Google the suite
// runs beside the server. Each browser context is its own Google account
// (useGoogleIdentity), so nothing here races another worker's identity.

test.describe.configure({ mode: 'serial', retries: 0 });

const NOT_LINKED =
  "That Google account isn't linked to an account here. Sign in with your password and link it in My account, " +
  'or ask a coach for a claim link.';

const made: string[] = [];

function stamp() {
  return `${Date.now().toString(36)}${Math.random().toString(36).slice(2, 5)}`;
}

async function adminPage(browser: Browser) {
  const context = await browser.newContext({
    storageState: googleAdminStateFile,
  });
  return { context, page: await context.newPage() };
}

// A new account, unclaimed: its username, display name and claim path.
async function unclaimed(browser: Browser, name: string) {
  const tail = stamp();
  const username = `e2e-ggl-${name}-${tail}`;
  const displayName = `Google ${name} ${tail}`;
  made.push(username);
  const admin = await adminPage(browser);
  try {
    return {
      username,
      displayName,
      claim: await createAccount(admin.page, username, displayName, 'Student'),
    };
  } finally {
    await admin.context.close();
  }
}

function googleFor(username: string) {
  return { sub: `sub-${username}`, email: `${username}@school.example` };
}

// Opens the claim page, types `name` and presses "or set up with Google".
async function claimWithGoogle(page: Page, claim: string, name: string) {
  await gotoSettled(page, claim);
  await expect(page.locator('#claim-google')).toHaveText('or set up with Google');
  await submitForm(page, [['#claim-name-field', name]], '#claim-google');
}

// An account set up with Google in a browser of its own, finished before the
// browser closes.
async function setUpWithGoogle(
  browser: Browser,
  account: { username: string; claim: string; displayName: string },
  google: { sub: string; email: string },
) {
  const setup = await newContext(browser);
  try {
    await useGoogleIdentity(setup, google);
    const page = await setup.newPage();
    await claimWithGoogle(page, account.claim, account.displayName);
    await expect(page.locator('main')).toContainText('Your account is set up with Google');
  } finally {
    await setup.close();
  }
}

async function expectSignedInAs(page: Page, displayName: string) {
  await gotoSettled(page, '/members');
  await expect(page.locator('.account-panel')).toBeVisible();
  await expect(page.locator('#signin-name')).toContainText(displayName);
}

test.describe('Google', () => {
  test.afterAll(async ({ browser }) => {
    test.setTimeout(30_000 + made.length * 8_000);
    if (made.length === 0) return;
    const admin = await adminPage(browser);
    try {
      for (const username of made) await deleteAccountIfPresent(admin.page, username);
    } finally {
      await admin.context.close();
    }
  });

  test('the Google admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(googleAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, googleAdminCredentials.password, {
      spentAfterPendingIsClaimed: true,
    });
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', googleAdminCredentials.username],
        ['#signin-password', googleAdminCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();
    await page.context().storageState({ path: googleAdminStateFile });
  });

  test('the sign-in page offers Google above the username and password', async ({ page }) => {
    await gotoSettled(page, '/members');
    const google = page.locator('#signin-google');
    await expect(google).toHaveText('Sign in with Google');
    const googleBox = await google.boundingBox();
    const usernameBox = await page.locator('#signin-username').boundingBox();
    expect(googleBox && usernameBox && googleBox.y < usernameBox.y).toBeTruthy();
  });

  for (const javaScriptEnabled of [true, false]) {
    const how = javaScriptEnabled ? 'with JavaScript' : 'without JavaScript';

    test(`a claim is set up with Google and signs in, ${how}`, async ({ browser }) => {
      const account = await unclaimed(browser, javaScriptEnabled ? 'cjs' : 'cnojs');
      const context = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(context, googleFor(account.username));
        const page = await context.newPage();
        // The password way first, then Google.
        await gotoSettled(page, account.claim);
        const heading = await page.locator('#claim-password-heading').boundingBox();
        const button = await page.locator('#claim-google').boundingBox();
        expect(heading && button && heading.y < button.y).toBeTruthy();

        const chosen = `Chosen ${account.displayName.slice(-12)}`;
        await claimWithGoogle(page, account.claim, chosen);
        await expect(page.locator('main')).toContainText('Your account is set up with Google, and you are signed in.');
        await expectSignedInAs(page, chosen);

        // The link is spent.
        await gotoSettled(page, account.claim);
        await expect(page.locator('main')).toContainText('no longer valid');
      } finally {
        await context.close();
      }
    });

    test(`a linked Google account signs in, ${how}`, async ({ browser }) => {
      const account = await unclaimed(browser, javaScriptEnabled ? 'sjs' : 'snojs');
      await setUpWithGoogle(browser, account, googleFor(account.username));

      const context = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(context, googleFor(account.username));
        const page = await context.newPage();
        await gotoSettled(page, '/members');
        await clickSettled(page, '#signin-google');
        await expect(page.locator('.account-panel')).toBeVisible();
        await expect(page.locator('#signin-name')).toContainText(account.displayName);
      } finally {
        await context.close();
      }
    });

    test(`an unlinked Google account is refused, ${how}`, async ({ browser }) => {
      const context = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(context, {
          sub: `sub-nobody-${stamp()}`,
          email: 'nobody@school.example',
        });
        const page = await context.newPage();
        await gotoSettled(page, '/members');
        await clickSettled(page, '#signin-google');
        await expect(page.locator('#signin-summary')).toHaveText(NOT_LINKED);
        await expect(page.locator('.account-panel')).toHaveCount(0);
      } finally {
        await context.close();
      }
    });
  }

  test('a Google account linked elsewhere refuses the claim, spends nothing and keeps the name', async ({
    browser,
  }) => {
    const first = await unclaimed(browser, 'taken');
    await setUpWithGoogle(browser, first, googleFor(first.username));

    const second = await unclaimed(browser, 'second');
    const context = await newContext(browser);
    try {
      // The same Google account as the first.
      await useGoogleIdentity(context, googleFor(first.username));
      const page = await context.newPage();
      const typed = `Typed ${second.displayName.slice(-12)}`;
      await claimWithGoogle(page, second.claim, typed);
      await expect(page.locator('#claim-summary')).toBeVisible();
      await expect(page.locator('#claim-summary')).not.toContainText(first.displayName);
      await expect(page.locator('#claim-name-field')).toHaveValue(typed);
      await expect(page.locator('.account-panel')).toHaveCount(0);

      // Nothing was spent: the link still sets up with a password.
      const other = await newContext(browser);
      try {
        await claimAccount(await other.newPage(), second.claim, 'northtown-google-fallback');
      } finally {
        await other.close();
      }
    } finally {
      await context.close();
    }
  });

  test('a Google sign-in returns to the page the tab was on when its sign-in ended', async ({ browser }) => {
    const account = await unclaimed(browser, 'back');
    const google = googleFor(account.username);
    await setUpWithGoogle(browser, account, google);

    const context = await newContext(browser);
    try {
      await useGoogleIdentity(context, google);
      const page = await context.newPage();
      await gotoSettled(page, '/members');
      await clickSettled(page, '#signin-google');
      await expect(page.locator('.account-panel')).toBeVisible();
      await gotoSettled(page, '/tasks');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

      // A coach's new claim link, set up with Google in another browser,
      // ends every sign-in of the account, this tab's among them.
      const admin = await browser.newContext({ storageState: googleAdminStateFile, javaScriptEnabled: false });
      markUnscripted(admin);
      let again = '';
      try {
        const adminTab = await admin.newPage();
        const id = await openManagePage(adminTab, account.username);
        await gotoSettled(adminTab, `/admin/accounts/${id}/claim-link`);
        await clickSettled(adminTab, '#account-claim-action');
        again = ((await adminTab.locator('#claim-link').textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
        expect(again).toMatch(CLAIM_LINK);
      } finally {
        await admin.close();
      }
      await setUpWithGoogle(browser, { ...account, claim: again }, google);

      // The tab's next press finds out, and is sent to sign in.
      await clickSettled(page, '#tasks-tab-timeline');
      await expect(page.locator('#signin-google')).toBeVisible();
      await expect(page).toHaveURL(/\/members$/);
      // Signing in with Google takes it back there.
      await clickSettled(page, '#signin-google');
      await expect(page).toHaveURL(/\/tasks\/timeline/);
    } finally {
      await context.close();
    }
  });
});
