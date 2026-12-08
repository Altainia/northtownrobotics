import { test, expect, type Browser, type BrowserContext, type Page, type Response } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  googleAdminClaimLinkFile,
  googleAdminCredentials,
  googleAdminStateFile,
  serverStderrLog,
} from '../playwright.config';
import { CLAIM_LINK, createAccount, deleteAccountIfPresent, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { useGoogleIdentity, type FakeGoogleIdentity } from '../fake-google';
import { newContext } from '../fresh-member';
import { clickSettled, gotoSettled, markUnscripted, submitForm } from '../wt-helpers';

// Signing in with Google, and setting up an account with Google on the claim
// page (spec 2026-12-08-google-sign-in), through the fake Google the suite
// runs beside the server. Each browser context is its own Google account
// (useGoogleIdentity), so nothing here races another worker's identity.
//
// A Google sign-in never signs the pressing Wt session in: the finish step
// (/oauth2callback/finish) takes it only with the press's nonce cookie, sets
// the sign-in cookie in its own response and lands in a new Wt session.

test.describe.configure({ mode: 'serial', retries: 0 });

const NOT_LINKED =
  "That Google account isn't linked to an account here. Sign in with your password and link it in My account, " +
  'or ask a coach for a claim link.';
const CANCELLED = 'Google sign-in was cancelled. Nothing was changed.';
const SET_UP = 'Your account is set up with Google, and you are signed in.';
// Each press's nonce cookie is named after its handle.
const NONCE_COOKIE = /^northtown_google_[0-9a-f]{16}$/;

const made: string[] = [];

function stamp() {
  return `${Date.now().toString(36)}${Math.random().toString(36).slice(2, 5)}`;
}

async function adminPage(browser: Browser, javaScriptEnabled = true) {
  const context = await browser.newContext({ storageState: googleAdminStateFile, javaScriptEnabled });
  if (!javaScriptEnabled) markUnscripted(context);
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
    return { username, displayName, claim: await createAccount(admin.page, username, displayName, 'Student') };
  } finally {
    await admin.context.close();
  }
}

function googleFor(username: string): FakeGoogleIdentity {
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
  account: { claim: string; displayName: string },
  google: FakeGoogleIdentity,
) {
  const setup = await newContext(browser);
  try {
    await useGoogleIdentity(setup, google);
    const page = await setup.newPage();
    await claimWithGoogle(page, account.claim, account.displayName);
    await expect(page.locator('#account-notice')).toContainText(SET_UP);
  } finally {
    await setup.close();
  }
}

// Every Wt session id this page is seen using, in order: each request's
// ?wtd=, and each id Wt hands the browser as its session cookie (a session
// without JavaScript that keeps cookies is tracked by that cookie, which Wt
// names with the empty string, and its requests carry no ?wtd=).
function watchSessionIds(page: Page): string[] {
  const ids: string[] = [];
  page.on('request', (request) => {
    const url = new URL(request.url());
    const id = url.port === '9120' ? url.searchParams.get('wtd') : null;
    if (id) ids.push(id);
  });
  page.on('response', async (response) => {
    if (new URL(response.url()).port !== '9120') return;
    for (const header of await response.headersArray()) {
      const cookie = header.name.toLowerCase() === 'set-cookie' ? /^=([^;]+)/.exec(header.value) : null;
      if (cookie) ids.push(cookie[1]);
    }
  });
  return ids;
}

// The browser loses the press's nonce cookie on its way to and back from
// Google, so the finish step's request comes without it, as one from another
// browser would. Cleared at every step of the way (the press's Set-Cookie
// lands in the cookie jar at a moment the test cannot see, so no one step
// is certain to come after it), the finish step's own request last.
async function dropNonceAtFinish(context: BrowserContext) {
  await context.route(
    (url) => url.pathname === '/authorize' || url.pathname === '/oauth2callback' || url.searchParams.has('wtd'),
    async (route) => {
      await context.clearCookies({ name: NONCE_COOKIE });
      await route.continue();
    },
  );
}

// The finish step was reached, and refused: on to /members, the nonce
// cleared, no sign-in cookie.
async function expectRefusedAtFinish(finish: Response) {
  expect(finish.status()).toBe(302);
  expect(await finish.headerValue('location')).toBe('/members');
  const cookies = (await finish.headersArray()).filter((h) => h.name.toLowerCase() === 'set-cookie');
  expect(cookies.some((c) => c.value.startsWith('northtown_google_'))).toBe(true);
  expect(cookies.some((c) => c.value.startsWith('northtown_session='))).toBe(false);
}

// Holds this page's next trip to Google until `release` is called, and
// answers it then: on to the fake as usual, or, with `cancel`, straight back
// with error=access_denied as Google's own Cancel does.
async function holdGoogle(page: Page) {
  let release!: (cancel: boolean) => void;
  const released = new Promise<boolean>((resolve) => (release = resolve));
  let state = '';
  const reached = new Promise<void>((resolve) => {
    void page.route('**/authorize**', async (route) => {
      const url = new URL(route.request().url());
      state = url.searchParams.get('state') ?? '';
      resolve();
      if (await released) {
        const back = new URL(url.searchParams.get('redirect_uri') ?? '');
        back.searchParams.set('error', 'access_denied');
        back.searchParams.set('state', state);
        await route.fulfill({ status: 302, headers: { location: back.toString() } });
      } else {
        await route.continue();
      }
    });
  });
  return { reached, release, state: () => state };
}

// A coach's new claim link for an account already set up, without scripts.
async function newClaimLink(browser: Browser, username: string): Promise<string> {
  const admin = await adminPage(browser, false);
  try {
    const id = await openManagePage(admin.page, username);
    await gotoSettled(admin.page, `/admin/accounts/${id}/claim-link`);
    await clickSettled(admin.page, '#account-claim-action');
    const link = ((await admin.page.locator('#claim-link').textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
    expect(link).toMatch(CLAIM_LINK);
    return link;
  } finally {
    await admin.context.close();
  }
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
    await claimAccount(page, claim, googleAdminCredentials.password, { spentAfterPendingIsClaimed: true });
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
        await expect(page).toHaveURL(/\/members$/);
        await expect(page.locator('#account-notice')).toContainText(SET_UP);
        await expect(page.locator('#signin-name')).toContainText(chosen);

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

    test(`a Google sign-in issues a new Wt session id, and the old one stays signed out, ${how}`, async ({
      browser,
    }) => {
      const account = await unclaimed(browser, javaScriptEnabled ? 'idjs' : 'idnojs');
      await setUpWithGoogle(browser, account, googleFor(account.username));

      const context = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(context, googleFor(account.username));
        const page = await context.newPage();
        const ids = watchSessionIds(page);
        await gotoSettled(page, '/members');
        const before = ids.at(-1);
        expect(before, 'no session id seen before the press').toBeTruthy();
        await clickSettled(page, '#signin-google');
        await expect(page.locator('.account-panel')).toBeVisible();
        // A press in the signed-in page, so the id it runs in is seen.
        await clickSettled(page, page.getByRole('button', { name: 'Sign out' }));
        await expect(page.locator('#signin-username')).toBeVisible();
        const after = ids.at(-1);
        expect(after, 'no session id seen after the sign-in').toBeTruthy();
        expect(after, 'the session id survived the Google sign-in').not.toBe(before);

        // Another browser, same user agent, at the pressing session's own
        // address: never signed in.
        const other = await newContext(browser, false);
        try {
          const intruder = await other.newPage();
          await intruder.goto(`/members?wtd=${before}`);
          await expect(intruder.locator('.account-panel')).toHaveCount(0);
        } finally {
          await other.close();
        }
      } finally {
        await context.close();
      }
    });

    test(`the finish step without the press's nonce signs nobody in, ${how}`, async ({ browser }) => {
      const account = await unclaimed(browser, javaScriptEnabled ? 'nnjs' : 'nnnojs');
      await setUpWithGoogle(browser, account, googleFor(account.username));

      const context = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(context, googleFor(account.username));
        await dropNonceAtFinish(context);
        const page = await context.newPage();
        await gotoSettled(page, '/members');
        const finish = page.waitForResponse((r) => r.url().includes('/oauth2callback/finish'));
        await clickSettled(page, '#signin-google');
        await expectRefusedAtFinish(await finish);
        await expect(page).toHaveURL(/\/members$/);
        await expect(page.locator('#signin-username')).toBeVisible();
        await expect(page.locator('.account-panel')).toHaveCount(0);
      } finally {
        await context.close();
      }
    });

    test(`a claim's finish step without the nonce spends the link but signs nobody in, ${how}`, async ({
      browser,
    }) => {
      const account = await unclaimed(browser, javaScriptEnabled ? 'cnnjs' : 'cnnnojs');
      const context = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(context, googleFor(account.username));
        await dropNonceAtFinish(context);
        const page = await context.newPage();
        const finish = page.waitForResponse((r) => r.url().includes('/oauth2callback/finish'));
        await claimWithGoogle(page, account.claim, account.displayName);
        await expectRefusedAtFinish(await finish);
        await expect(page).toHaveURL(/\/members$/);
        await expect(page.locator('#signin-username')).toBeVisible();
        await expect(page.locator('.account-panel')).toHaveCount(0);
        // Set up all the same: Google signs it in from here, nonce and all.
        await context.unrouteAll();
        await clickSettled(page, '#signin-google');
        await expect(page.locator('.account-panel')).toBeVisible();
      } finally {
        await context.close();
      }
    });

    test(`an unlinked Google account is refused, ${how}`, async ({ browser }) => {
      const context = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(context, { sub: `sub-nobody-${stamp()}`, email: 'nobody@school.example' });
        const page = await context.newPage();
        await gotoSettled(page, '/members');
        await clickSettled(page, '#signin-google');
        await expect(page.locator('#signin-summary')).toHaveText(NOT_LINKED);
        await expect(page.locator('.account-panel')).toHaveCount(0);
      } finally {
        await context.close();
      }
    });

    test(`Cancel at Google comes back to the sign-in page and says so, ${how}`, async ({ browser }) => {
      const context = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(context, { sub: `sub-cancel-${stamp()}`, email: 'cancel@school.example', refuse: true });
        const page = await context.newPage();
        await gotoSettled(page, '/members');
        await clickSettled(page, '#signin-google');
        await expect(page.locator('#signin-summary')).toHaveText(CANCELLED);
        await expect(page).toHaveURL(/\/members(\?|$)/);
      } finally {
        await context.close();
      }
    });

    test(`Cancel at Google on the claim page spends nothing and keeps the name, ${how}`, async ({ browser }) => {
      const account = await unclaimed(browser, javaScriptEnabled ? 'xjs' : 'xnojs');
      const context = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(context, { ...googleFor(account.username), refuse: true });
        const page = await context.newPage();
        const typed = `Kept ${account.displayName.slice(-12)}`;
        await claimWithGoogle(page, account.claim, typed);
        await expect(page.locator('#claim-summary')).toHaveText(CANCELLED);
        await expect(page.locator('#claim-name-field')).toHaveValue(typed);
        // The link still works.
        await gotoSettled(page, account.claim);
        await expect(page.locator('#claim-google')).toBeVisible();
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

      // The finish step was reached, and refused: on to /members, the nonce
// cleared, no sign-in cookie.
async function expectRefusedAtFinish(finish: Response) {
  expect(finish.status()).toBe(302);
  expect(await finish.headerValue('location')).toBe('/members');
  const cookies = (await finish.headersArray()).filter((h) => h.name.toLowerCase() === 'set-cookie');
  expect(cookies.some((c) => c.value.startsWith('northtown_google_'))).toBe(true);
  expect(cookies.some((c) => c.value.startsWith('northtown_session='))).toBe(false);
}

// Holds this page's next trip to Google until `release` is called, and
// answers it then: on to the fake as usual, or, with `cancel`, straight back
// with error=access_denied as Google's own Cancel does.
async function holdGoogle(page: Page) {
  let release!: (cancel: boolean) => void;
  const released = new Promise<boolean>((resolve) => (release = resolve));
  let state = '';
  const reached = new Promise<void>((resolve) => {
    void page.route('**/authorize**', async (route) => {
      const url = new URL(route.request().url());
      state = url.searchParams.get('state') ?? '';
      resolve();
      if (await released) {
        const back = new URL(url.searchParams.get('redirect_uri') ?? '');
        back.searchParams.set('error', 'access_denied');
        back.searchParams.set('state', state);
        await route.fulfill({ status: 302, headers: { location: back.toString() } });
      } else {
        await route.continue();
      }
    });
  });
  return { reached, release, state: () => state };
}

// A coach's new claim link, set up with Google in another browser,
      // ends every sign-in of the account, this tab's among them.
      await setUpWithGoogle(browser, { ...account, claim: await newClaimLink(browser, account.username) }, google);

      // The tab's next press finds out, and is sent to sign in.
      await clickSettled(page, '#tasks-tab-timeline');
      await expect(page.locator('#signin-google')).toBeVisible();
      await expect(page).toHaveURL(/\/members$/);
      // Signing in with Google takes it back there.
      await clickSettled(page, '#signin-google');
      await expect(page).toHaveURL(/\/tasks\/timeline/);
      await expect(page.locator('#signin-google')).toHaveCount(0);
    } finally {
      await context.close();
    }
  });

  test('a Google sign-in returns to the page the tab was on, without JavaScript', async ({ browser }) => {
    const account = await unclaimed(browser, 'backnojs');
    const google = googleFor(account.username);
    await setUpWithGoogle(browser, account, google);

    const context = await newContext(browser, false);
    try {
      await useGoogleIdentity(context, google);
      const page = await context.newPage();
      await gotoSettled(page, '/members');
      await clickSettled(page, '#signin-google');
      await expect(page.locator('.account-panel')).toBeVisible();
      await gotoSettled(page, '/notifications');
      await expect(page.locator('#notifications-show-read-save')).toBeVisible();

      await setUpWithGoogle(browser, { ...account, claim: await newClaimLink(browser, account.username) }, google);

      // A press on the page (a plain form post) finds the sign-in ended.
      await clickSettled(page, '#notifications-show-read-save');
      await expect(page.locator('#signin-google')).toBeVisible();
      await clickSettled(page, '#signin-google');
      await expect(page).toHaveURL(/\/notifications$/);
      await expect(page.locator('#notifications-heading')).toBeVisible();
    } finally {
      await context.close();
    }
  });

  test('two tabs pressing at once keep their own presses', async ({ browser }) => {
    const account = await unclaimed(browser, 'tabs');
    const google = googleFor(account.username);
    await setUpWithGoogle(browser, account, google);

    const context = await newContext(browser);
    try {
      await useGoogleIdentity(context, google);
      const tabA = await context.newPage();
      const tabB = await context.newPage();
      await gotoSettled(tabA, '/members');
      await gotoSettled(tabB, '/members');

      // A presses and is held at Google; B presses and goes all the way.
      const heldA = await holdGoogle(tabA);
      await tabA.locator('#signin-google').click();
      await heldA.reached;
      await clickSettled(tabB, '#signin-google');
      await expect(tabB.locator('.account-panel')).toBeVisible();

      // A comes back with Cancel: A says so, and B's sign-in stands.
      heldA.release(true);
      await expect(tabA.locator('#signin-summary')).toHaveText(CANCELLED);
      await gotoSettled(tabB, '/members');
      await expect(tabB.locator('.account-panel')).toBeVisible();
    } finally {
      await context.close();
    }
  });

  test('a press finishes in its own tab while another tab of the browser presses too', async ({ browser }) => {
    const account = await unclaimed(browser, 'tabs2');
    const google = googleFor(account.username);
    await setUpWithGoogle(browser, account, google);

    const context = await newContext(browser);
    try {
      await useGoogleIdentity(context, google);
      const tabA = await context.newPage();
      const tabB = await context.newPage();
      await gotoSettled(tabA, '/members');
      await gotoSettled(tabB, '/members');
      const heldA = await holdGoogle(tabA);
      await tabA.locator('#signin-google').click();
      await heldA.reached;
      // B presses after A (its nonce cookie set after A's), and is held too.
      const heldB = await holdGoogle(tabB);
      await tabB.locator('#signin-google').click();
      await heldB.reached;
      // A finishes first, with its own nonce.
      heldA.release(false);
      await expect(tabA.locator('.account-panel')).toBeVisible();
      heldB.release(false);
      await expect(tabB.locator('.account-panel')).toBeVisible();
    } finally {
      await context.close();
    }
  });

  test("a cross-site link carrying another press's state cancels nothing", async ({ browser }) => {
    const account = await unclaimed(browser, 'forge');
    const google = googleFor(account.username);
    await setUpWithGoogle(browser, account, google);

    // The attacker presses in a browser of their own and keeps the state.
    const attacker = await newContext(browser);
    let attackerState = '';
    try {
      await useGoogleIdentity(attacker, { sub: `sub-attacker-${stamp()}`, email: 'attacker@school.example' });
      const page = await attacker.newPage();
      await gotoSettled(page, '/members');
      const held = await holdGoogle(page);
      await page.locator('#signin-google').click();
      await held.reached;
      attackerState = held.state();
      expect(attackerState).not.toBe('');

      const victim = await newContext(browser);
      try {
        await useGoogleIdentity(victim, google);
        const tab = await victim.newPage();
        await gotoSettled(tab, '/members');
        const heldVictim = await holdGoogle(tab);
        await tab.locator('#signin-google').click();
        await heldVictim.reached;

        // The forged cancel, opened in the victim's browser: to the sign-in
        // page, never into the attacker's session.
        const forged = await victim.newPage();
        const answer = await forged.request.get(
          `/oauth2callback?state=${encodeURIComponent(attackerState)}&error=access_denied`,
          { maxRedirects: 0 },
        );
        expect(answer.status()).toBe(302);
        expect(answer.headers()['location']).toBe('/members');

        // The victim's own press is untouched and signs in.
        heldVictim.release(false);
        await expect(tab.locator('.account-panel')).toBeVisible();
      } finally {
        await victim.close();
      }
    } finally {
      await attacker.close();
    }
  });

  test("Google's answer never reaches the server's log", async ({ browser }) => {
    // No ID token, so Wt reads the identity from /userinfo, whose body it
    // would log at INFO: the server's log-config leaves that category out.
    const account = await unclaimed(browser, 'log');
    const google = { ...googleFor(account.username), noIdToken: true };
    await setUpWithGoogle(browser, account, google);
    const context = await newContext(browser);
    try {
      await useGoogleIdentity(context, google);
      const page = await context.newPage();
      await gotoSettled(page, '/members');
      await clickSettled(page, '#signin-google');
      await expect(page.locator('.account-panel')).toBeVisible();
    } finally {
      await context.close();
    }
    const log = readFileSync(serverStderrLog, 'utf8');
    expect(log).not.toContain(google.email);
    expect(log).not.toContain(google.sub);
  });
});
