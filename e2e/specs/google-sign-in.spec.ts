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

// The browser loses the press's nonce cookie on its way to the finish step,
// once Google's answer has been carried on (the callback forwards a code
// only with the nonce): the finish step's request comes without it, as one
// from another browser would. The callback's own request is sent as is and
// the jar cleared before its answer reaches the browser; every later request
// clears it again, and the finish step's own also loses it from its Cookie
// header.
async function dropNonceAtFinish(context: BrowserContext) {
  await context.route(
    (url) => url.pathname === '/oauth2callback',
    async (route) => {
      const response = await route.fetch({ maxRedirects: 0 });
      await context.clearCookies({ name: NONCE_COOKIE });
      await route.fulfill({ response });
    },
  );
  await context.route(
    (url) => url.searchParams.has('wtd') || url.pathname === '/oauth2callback/finish',
    async (route) => {
      await context.clearCookies({ name: NONCE_COOKIE });
      const headers = await route.request().allHeaders();
      const cookie = (headers['cookie'] ?? '')
        .split(';')
        .map((part) => part.trim())
        .filter((part) => part !== '' && !/^northtown_google_[0-9a-f]{16}=/.test(part))
        .join('; ');
      await route.continue({ headers: { ...headers, cookie } });
    },
  );
}

// Takes this page's next trip to Google and keeps it: the authorize address
// (its state names this page's press), never followed here. The page is
// answered with a blank 200 so it stays where it is, its session suspended
// as Google's own sign-in page would leave it. With scripts the trip is a
// navigation of its own; without, it is the press's own 302, which the
// browser would follow before any route on Google's address saw it, so a
// navigation to this site is fetched here and a 302 to Google kept.
async function capturePress(page: Page): Promise<() => Promise<string>> {
  let address!: (url: string) => void;
  const captured = new Promise<string>((resolve) => (address = resolve));
  const held = { status: 200, contentType: 'text/html', body: '<html><body>held</body></html>' };
  await page.route('**/authorize**', async (route) => {
    address(route.request().url());
    await route.fulfill(held);
  });
  await page.route(
    (url) => url.port === '9120',
    async (route) => {
      if (!route.request().isNavigationRequest()) {
        await route.continue();
        return;
      }
      const response = await route.fetch({ maxRedirects: 0 });
      const location = response.headers()['location'] ?? '';
      if (response.status() === 302 && location.includes('/authorize')) {
        address(location);
        await route.fulfill({ ...held, headers: { 'set-cookie': response.headers()['set-cookie'] ?? '' } });
        return;
      }
      await route.fulfill({ response });
    },
  );
  return () => captured;
}

// This context's live press: the handle its nonce cookie is named after.
async function pressHandle(context: BrowserContext): Promise<string> {
  const nonce = (await context.cookies()).find((c) => NONCE_COOKIE.test(c.name));
  expect(nonce, 'the press set its nonce cookie').toBeTruthy();
  return nonce!.name.slice('northtown_google_'.length);
}

// Another browser follows the authorize address `address`, as Google's own
// would after the person chose `google`: back at /oauth2callback with that
// account's code and the presser's state. It must land on /members, signed
// in as nobody, the code carried nowhere.
async function followElsewhere(browser: Browser, address: string, google: FakeGoogleIdentity, javaScriptEnabled: boolean) {
  const victim = await newContext(browser, javaScriptEnabled);
  try {
    await useGoogleIdentity(victim, google);
    const page = await victim.newPage();
    const callback = page.waitForResponse((r) => new URL(r.url()).pathname === '/oauth2callback');
    await page.goto(address);
    const answer = await callback;
    expect(answer.status()).toBe(302);
    expect(await answer.headerValue('location')).toBe('/members');
    await expect(page).toHaveURL(/\/members$/);
    await expect(page.locator('#signin-username')).toBeVisible();
    await expect(page.locator('.account-panel')).toHaveCount(0);
  } finally {
    await victim.close();
  }
}

// The presser's browser asks for the finish step of its own press: nothing
// is waiting there, so it signs nobody in (no new sign-in cookie).
async function finishSignsNobodyIn(page: Page, context: BrowserContext) {
  const handle = await pressHandle(context);
  const sessionBefore = (await context.cookies()).find((c) => c.name === 'northtown_session')?.value;
  const finish = page.waitForResponse((r) => new URL(r.url()).pathname === '/oauth2callback/finish');
  await page.unrouteAll({ behavior: 'ignoreErrors' });
  await page.goto(`/oauth2callback/finish?press=${handle}`);
  const answer = await finish;
  expect(answer.status()).toBe(302);
  expect(await answer.headerValue('location')).toBe('/members');
  const cookies = (await answer.headersArray()).filter((h) => h.name.toLowerCase() === 'set-cookie');
  expect(cookies.some((c) => c.value.startsWith('northtown_session='))).toBe(false);
  // No sign-in cookie made here: none, or the presser's own (a Link press
  // is made signed in) unchanged.
  expect((await context.cookies()).find((c) => c.name === 'northtown_session')?.value).toBe(sessionBefore);
}

// A Google account linked to nothing here: signing in with it says so.
async function expectNotLinkedAnywhere(browser: Browser, google: FakeGoogleIdentity) {
  const context = await newContext(browser);
  try {
    await useGoogleIdentity(context, google);
    const page = await context.newPage();
    await gotoSettled(page, '/members');
    await clickSettled(page, '#signin-google');
    await expect(page.locator('#signin-summary')).toHaveText(NOT_LINKED);
    await expect(page.locator('.account-panel')).toHaveCount(0);
  } finally {
    await context.close();
  }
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

// Login CSRF (docs/known-issues.md, fixed 2026-12-09): the attacker's own
// page, without scripts, holds a press (Link with their password typed, or a
// claim's "or set up with Google") in the attacker's own Wt session. Read
// here as a form another site could serve: its address (with the session's
// ?wtd=), its fields, and the press's own name and value.
type ForgedForm = { action: string; enctype: string; fields: [string, string][] };

async function forgeFrom(page: Page, button: string, typed: [string, string][] = []): Promise<ForgedForm> {
  return page.evaluate(
    ({ button, typed }) => {
      for (const [selector, value] of typed) (document.querySelector(selector) as HTMLInputElement).value = value;
      const press = document.querySelector(button) as HTMLButtonElement;
      const form = press.form!;
      const fields: [string, string][] = [];
      for (const [name, value] of new FormData(form)) if (typeof value === 'string') fields.push([name, value]);
      if (press.name) fields.push([press.name, press.value]);
      return { action: form.action, enctype: form.enctype, fields };
    },
    { button, typed },
  );
}

// The forged form names the attacker's own Wt session: its ?wtd= in the
// address, or the hidden wtd field Wt writes into a scriptless page's form.
function expectNamesSession(forged: ForgedForm) {
  const named = forged.action.includes('wtd=') || forged.fields.some(([name]) => name === 'wtd');
  expect(named, `the form names a session: ${forged.action}`).toBe(true);
}

function escapeHtml(text: string): string {
  return text.replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
}

// The victim's browser, without scripts and with a browser id of its own
// from an earlier visit, submits the forged form from another site's page:
// the press runs in the attacker's session, sets its nonce in the victim's
// browser and sends it to Google, signed in there as `google`.
async function postForged(browser: Browser, forged: ForgedForm, google: FakeGoogleIdentity) {
  const victim = await newContext(browser, false);
  await useGoogleIdentity(victim, google);
  const page = await victim.newPage();
  await gotoSettled(page, '/');
  expect((await victim.cookies()).some((c) => c.name === 'northtown_browser')).toBe(true);
  const inputs = forged.fields
    .map(([name, value]) => `<input type="hidden" name="${escapeHtml(name)}" value="${escapeHtml(value)}">`)
    .join('');
  await page.setContent(
    `<form method="post" action="${escapeHtml(forged.action)}" enctype="${escapeHtml(forged.enctype)}">` +
      `${inputs}<button type="submit" id="forged">Win a prize</button></form>`,
  );
  const callback = page.waitForResponse((r) => new URL(r.url()).pathname === '/oauth2callback');
  await page.locator('#forged').click();
  return { victim, page, callback: await callback };
}

const OTHER_BROWSER = 'This page was opened in another browser, so nothing was changed. Open it again here to continue.';

// ── My account's ways in (Task 4) ──

// Shares no substring with any username here (the claim form refuses one that
// contains the account's own username).
const WAYS_PASSWORD = 'northtown-linking-secret';
const LINKED = 'Google account linked.';
const UNLINKED = "Google unlinked. You've been signed out everywhere else; tabs in this browser stay signed in.";
const REMOVED = "Password removed. You've been signed out everywhere else; tabs in this browser stay signed in.";
const WRONG = "That isn't your current password.";
const TAKEN = 'That Google account is already linked to another account here. Nothing was changed.';
const SIGNED_OUT = "You've been signed out. Sign in again.";
const ADD_PASSWORD =
  'To add a password, ask a coach for a new link. Setting up with a password there replaces Google sign-in; ' +
  'you can link Google again afterwards in My account.';

// A new account set up with WAYS_PASSWORD, in a browser of its own.
async function withPassword(browser: Browser, name: string) {
  const account = await unclaimed(browser, name);
  const claimer = await newContext(browser);
  try {
    await claimAccount(await claimer.newPage(), account.claim, WAYS_PASSWORD);
  } finally {
    await claimer.close();
  }
  return account;
}

async function signInWithPassword(page: Page, username: string, expectSignedIn = true) {
  await gotoSettled(page, '/members');
  await submitForm(
    page,
    [
      ['#signin-username', username],
      ['#signin-password', WAYS_PASSWORD],
    ],
    'main .button-primary',
  );
  if (expectSignedIn) await expect(page.locator('.account-panel')).toBeVisible();
}

// Link Google sign-in in My account: the popup with scripts, the page
// without. `password` typed first; on the right one the browser goes to
// Google and back.
async function linkInMyAccount(page: Page, javaScriptEnabled: boolean, password = WAYS_PASSWORD) {
  if (javaScriptEnabled) {
    await gotoSettled(page, '/members');
    await clickSettled(page, '#google-link-open');
    await expect(page.locator('dialog#signin-method-dialog[open]')).toBeVisible();
    await expect(page.locator('#google-link-current')).toBeFocused();
    await page.locator('#google-link-current').fill(password);
    await clickSettled(page, '#google-link-submit');
  } else {
    await gotoSettled(page, '/account/google/link');
    await expect(page.locator('h1')).toHaveText('Link Google sign-in');
    await submitForm(page, [['#google-link-current', password]], '#google-link-submit');
  }
}

async function expectLinked(page: Page, javaScriptEnabled: boolean, email: string) {
  if (javaScriptEnabled) {
    await expect(page.locator('#signin-card-status')).toHaveText(LINKED);
  } else {
    await expect(page.locator('#method-change-done')).toHaveText(LINKED);
    await gotoSettled(page, '/members');
  }
  await expect(page.locator('#signin-google-status')).toHaveText(`Linked to ${email}`);
}

// A browser of its own signed in to the account with its password, on the
// task board with scripts running: its next in-session press finds out
// whether its sign-in has ended.
async function otherBrowser(browser: Browser, username: string) {
  const context = await newContext(browser);
  const page = await context.newPage();
  await signInWithPassword(page, username);
  await expect(page.locator('.account-panel')).toBeVisible();
  await gotoSettled(page, '/tasks');
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  return { context, page };
}

async function expectRetiredAtNextPress(page: Page) {
  await clickSettled(page, '#tasks-tab-archive');
  await expect(page).toHaveURL(/\/members(\?.*)?$/);
  await expect(page.locator('#signin-username')).toBeVisible();
  await expect(page.locator('[role="status"][aria-live="polite"]', { hasText: SIGNED_OUT })).toBeVisible();
}

// A second tab of the acting browser on the task board: it stays signed in
// after an unlink or a removal (this browser's sign-ins are kept).
async function siblingTab(context: BrowserContext, javaScriptEnabled: boolean) {
  const tab = await context.newPage();
  await gotoSettled(tab, '/tasks');
  if (javaScriptEnabled) await tab.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await expect(tab.locator('#tasks-tab-archive')).toBeVisible();
  return tab;
}

async function expectStillSignedIn(tab: Page, javaScriptEnabled: boolean) {
  if (javaScriptEnabled) {
    await clickSettled(tab, '#tasks-tab-archive');
  } else {
    await gotoSettled(tab, '/tasks/archive');
  }
  await expect(tab).toHaveURL(/\/tasks\/archive$/);
  await expect(tab.locator('#tasks-tab-archive')).toHaveAttribute('aria-current', 'page');
  await expect(tab.locator('#signin-username')).toHaveCount(0);
}

// Remove Google sign-in or Remove password: the password, then the question, a
// hasty press ignored, then the change. Leaves the page on the sentence.
async function removeWay(
  page: Page,
  javaScriptEnabled: boolean,
  prefix: 'google-unlink' | 'password-remove',
  explanation: string,
) {
  if (javaScriptEnabled) {
    await gotoSettled(page, '/members');
    await clickSettled(page, `#${prefix}-open`);
    await expect(page.locator('dialog#signin-method-dialog[open]')).toBeVisible();
    // A wrong password first: refused on its field, nothing asked.
    await page.locator(`#${prefix}-current`).fill('not-the-right-one');
    await clickSettled(page, `#${prefix}-submit`);
    await expect(page.locator(`#${prefix}-current-error`)).toHaveText(WRONG);
    await expect(page.locator('dialog#account-page-confirm[open]')).toHaveCount(0);
    await page.locator(`#${prefix}-current`).fill(WAYS_PASSWORD);
    await clickSettled(page, `#${prefix}-submit`);
    const question = page.locator('dialog#account-page-confirm[open]');
    // At once (well within the second the server allows): ignored, and the
    // question stays.
    await page.locator(`#${prefix}-action`).click();
    await page.waitForTimeout(300);
    await expect(question).toContainText(explanation);
    await expect(page.locator(`#${prefix}-safe`)).toBeFocused();
    await expect(page.locator(`#${prefix}-safe`)).toHaveText('Keep it');
    await page.waitForTimeout(1_100);
    await clickSettled(page, `#${prefix}-action`);
    await expect(page.locator('dialog#signin-method-dialog[open]')).toHaveCount(0);
  } else {
    await gotoSettled(page, prefix === 'google-unlink' ? '/account/google/unlink' : '/account/password/remove');
    await submitForm(page, [[`#${prefix}-current`, 'not-the-right-one']], `#${prefix}-submit`);
    await expect(page.locator(`#${prefix}-current-error`)).toHaveText(WRONG);
    await expect(page.locator(`#${prefix}-question`)).toHaveCount(0);
    await submitForm(page, [[`#${prefix}-current`, WAYS_PASSWORD]], `#${prefix}-submit`);
    // Keep it comes first (a page without scripts has no focus to place).
    const ask = page.locator(`#${prefix}-ask button`);
    await expect(ask.first()).toHaveAttribute('id', `${prefix}-safe`);
    // At once (well within the second the server allows): ignored, and the
    // question stays.
    await clickSettled(page, `#${prefix}-action`);
    await expect(page.locator(`#${prefix}-ask`)).toContainText(explanation);
    await expect(page.locator(`#${prefix}-safe`)).toHaveText('Keep it');
    await expect(page.locator(`#${prefix}-question`)).toBeVisible();
    await expect(page.locator('#method-change-done')).toHaveCount(0);
    await page.waitForTimeout(1_100);
    await clickSettled(page, `#${prefix}-action`);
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
        await context.unrouteAll({ behavior: 'wait' });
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

  test('a Google sign-in refused at the finish step keeps the page the tab was on', async ({ browser }) => {
    const account = await unclaimed(browser, 'backfail');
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

      // Another browser ends this tab's sign-in; its next press sends it to
      // sign in, remembering the page.
      await setUpWithGoogle(browser, { ...account, claim: await newClaimLink(browser, account.username) }, google);
      await clickSettled(page, '#tasks-tab-timeline');
      await expect(page.locator('#signin-google')).toBeVisible();

      // Signing in with Google, the account changes after Google answered
      // and before the finish step (a coach's new claim link): the finish
      // refuses, and the browser lands in a new Wt session at /members.
      let reached!: () => void;
      const atFinish = new Promise<void>((resolve) => (reached = resolve));
      let release!: () => void;
      const released = new Promise<void>((resolve) => (release = resolve));
      await context.route(
        (url) => url.pathname === '/oauth2callback/finish',
        async (route) => {
          reached();
          await released;
          await route.continue();
        },
      );
      await page.locator('#signin-google').click();
      await atFinish;
      await newClaimLink(browser, account.username);
      release();
      await expect(page.locator('main')).toContainText('Google did not confirm who you are, so nothing changed.');
      await expect(page).toHaveURL(/\/members$/);
      await expect(page.locator('#signin-google')).toBeVisible();
      await context.unrouteAll({ behavior: 'ignoreErrors' });

      // The new session kept the page: signing in again goes back there.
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

  test("a press handle carrying a line break can set no cookie", async ({ browser }) => {
    // Wt decodes %0D%0A into a real line break: a handle is checked before
    // anything uses it, a cookie's name above all.
    const context = await newContext(browser);
    try {
      const page = await context.newPage();
      const answer = await page.request.get('/oauth2callback/finish?press=x%0D%0ASet-Cookie:%20evil=1', {
        maxRedirects: 0,
      });
      expect(answer.status()).toBe(302);
      expect(answer.headers()['location']).toBe('/members');
      const set = answer.headersArray().filter((h) => h.name.toLowerCase() === 'set-cookie');
      expect(set).toEqual([]);
      // And followed in the browser itself.
      await page.goto('/oauth2callback/finish?press=x%0D%0ASet-Cookie:%20evil=1');
      await expect(page).toHaveURL(/\/members$/);
      expect((await context.cookies()).some((c) => c.name.includes('evil'))).toBe(false);
    } finally {
      await context.close();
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

  for (const javaScriptEnabled of [true, false]) {
    const how = javaScriptEnabled ? 'with JavaScript' : 'without JavaScript';

    test(`Link Google sign-in asks the password, links this press's Google account, and it then signs in, ${how}`, async ({
      browser,
    }) => {
      const account = await withPassword(browser, javaScriptEnabled ? 'ljs' : 'lnojs');
      const google = googleFor(account.username);
      const context = await newContext(browser, javaScriptEnabled);
      const other = await otherBrowser(browser, account.username);
      try {
        await useGoogleIdentity(context, google);
        const page = await context.newPage();
        await signInWithPassword(page, account.username);
        await expect(page.locator('#signin-google-status')).toHaveText('Not linked');

        // A wrong password never leaves for Google.
        await linkInMyAccount(page, javaScriptEnabled, 'not-the-right-one');
        await expect(page.locator('#google-link-current-error')).toHaveText(WRONG);
        await expect(page).toHaveURL(javaScriptEnabled ? /\/members$/ : /\/account\/google\/link$/);

        await linkInMyAccount(page, javaScriptEnabled);
        await expectLinked(page, javaScriptEnabled, google.email);
        if (javaScriptEnabled) {
          // Change and Remove sit side by side, at the laptop and the phone width.
          for (const width of [1280, 390]) {
            await page.setViewportSize({ width, height: 900 });
            const change = (await page.locator('#change-password-open').boundingBox())!;
            const remove = (await page.locator('#password-remove-open').boundingBox())!;
            expect(remove.y, `Remove level with Change at ${width}`).toBe(change.y);
            expect(remove.x, `Remove after Change at ${width}`).toBeGreaterThan(change.x + change.width - 1);
          }
          await page.setViewportSize({ width: 1280, height: 720 });
        }
        await expect(page.locator(javaScriptEnabled ? '#google-unlink-open' : '#google-unlink-page')).toBeVisible();
        await expect(page.locator(javaScriptEnabled ? '#password-remove-open' : '#password-remove-page')).toBeVisible();
        await expect(page.locator('#google-link-open, #google-link-page')).toHaveCount(0);

        // Linking ends no sign-in elsewhere.
        await clickSettled(other.page, '#tasks-tab-archive');
        await expect(other.page).toHaveURL(/\/tasks\/archive$/);

        // And the Google account now signs in.
        const signer = await newContext(browser);
        try {
          await useGoogleIdentity(signer, google);
          const p = await signer.newPage();
          await gotoSettled(p, '/members');
          await clickSettled(p, '#signin-google');
          await expect(p.locator('.account-panel')).toBeVisible();
          await expect(p.locator('#signin-name')).toContainText(account.displayName);
        } finally {
          await signer.close();
        }
      } finally {
        await context.close();
        await other.context.close();
      }
    });

    test(`Remove Google sign-in asks the password, then asks, and signs every other browser out, ${how}`, async ({
      browser,
    }) => {
      const account = await withPassword(browser, javaScriptEnabled ? 'ujs' : 'unojs');
      const google = googleFor(account.username);
      const context = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(context, google);
        const page = await context.newPage();
        await signInWithPassword(page, account.username);
        await linkInMyAccount(page, javaScriptEnabled);
        await expectLinked(page, javaScriptEnabled, google.email);
        const other = await otherBrowser(browser, account.username);
        // Without scripts Wt tracks a tab's session by a cookie the browser's
        // tabs share, so a second tab opened mid-change would take over the
        // first's Wt session: it is opened after the change instead.
        const before = javaScriptEnabled ? await siblingTab(context, true) : undefined;
        try {
          await removeWay(page, javaScriptEnabled, 'google-unlink', "You won't be able to sign in with Google.");
          // This browser's other tab stays signed in.
          if (javaScriptEnabled) {
            await expect(page.locator('#signin-card-status')).toHaveText(UNLINKED);
            await expect(page.locator('#signin-card-heading')).toBeFocused();
          } else {
            await expect(page.locator('#method-change-done')).toHaveText(UNLINKED);
            await clickSettled(page, '#method-change-back');
          }
          await expect(page.locator('#signin-google-status')).toHaveText('Not linked');
          await expect(page.locator('.account-panel')).toBeVisible();
          await expectStillSignedIn(before ?? (await siblingTab(context, false)), javaScriptEnabled);

          // The other browser's tab finds out at its next press.
          await expectRetiredAtNextPress(other.page);
        } finally {
          await other.context.close();
        }

        // Google no longer signs in to it.
        const signer = await newContext(browser);
        try {
          await useGoogleIdentity(signer, google);
          const p = await signer.newPage();
          await gotoSettled(p, '/members');
          await clickSettled(p, '#signin-google');
          await expect(p.locator('#signin-summary')).toHaveText(NOT_LINKED);
        } finally {
          await signer.close();
        }
      } finally {
        await context.close();
      }
    });

    test(`Remove password asks the password, then asks, and leaves Google the only way in, ${how}`, async ({
      browser,
    }) => {
      const account = await withPassword(browser, javaScriptEnabled ? 'rjs' : 'rnojs');
      const google = googleFor(account.username);
      const context = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(context, google);
        const page = await context.newPage();
        await signInWithPassword(page, account.username);
        await linkInMyAccount(page, javaScriptEnabled);
        await expectLinked(page, javaScriptEnabled, google.email);
        const other = await otherBrowser(browser, account.username);
        // Without scripts Wt tracks a tab's session by a cookie the browser's
        // tabs share, so a second tab opened mid-change would take over the
        // first's Wt session: it is opened after the change instead.
        const before = javaScriptEnabled ? await siblingTab(context, true) : undefined;
        try {
          await removeWay(page, javaScriptEnabled, 'password-remove', "You'll sign in with Google only.");
          // This browser's other tab stays signed in.
          if (javaScriptEnabled) {
            await expect(page.locator('#signin-card-status')).toHaveText(REMOVED);
          } else {
            await expect(page.locator('#method-change-done')).toHaveText(REMOVED);
            await clickSettled(page, '#method-change-back');
          }
          const card = page.locator('#signin-card');
          await expect(card.locator('.signin-password-row .signin-value')).toHaveText('Not set');
          await expect(page.locator('#signin-add-password-note')).toHaveText(ADD_PASSWORD);
          await expect(page.locator('#change-password-open, #change-password-link')).toHaveCount(0);
          await expect(page.locator('#google-unlink-open, #google-unlink-page')).toHaveCount(0);
          await expect(page.locator('.account-summary')).toContainText('password not set');
          await expectStillSignedIn(before ?? (await siblingTab(context, false)), javaScriptEnabled);

          await expectRetiredAtNextPress(other.page);
        } finally {
          await other.context.close();
        }

        // The password no longer signs in; Google does.
        const signer = await newContext(browser);
        try {
          const p = await signer.newPage();
          await signInWithPassword(p, account.username, false);
          await expect(p.locator('#signin-summary')).toBeVisible();
          await expect(p.locator('.account-panel')).toHaveCount(0);
          await useGoogleIdentity(signer, google);
          await clickSettled(p, '#signin-google');
          await expect(p.locator('.account-panel')).toBeVisible();
        } finally {
          await signer.close();
        }
      } finally {
        await context.close();
      }
    });
  }

  test('Manage says how each account signs in: Google, and Password, Google', async ({ browser }) => {
    const googleOnly = await unclaimed(browser, 'mgo');
    await setUpWithGoogle(browser, googleOnly, googleFor(googleOnly.username));
    const both = await withPassword(browser, 'mgb');
    const google = googleFor(both.username);
    const context = await newContext(browser);
    try {
      await useGoogleIdentity(context, google);
      const page = await context.newPage();
      await signInWithPassword(page, both.username);
      await linkInMyAccount(page, true);
      await expectLinked(page, true, google.email);
    } finally {
      await context.close();
    }
    const admin = await adminPage(browser);
    try {
      const onlyId = await openManagePage(admin.page, googleOnly.username);
      await expect(admin.page.locator(`#manage-signs-in-value-${onlyId}`)).toHaveText('Google');
      const bothId = await openManagePage(admin.page, both.username);
      await expect(admin.page.locator(`#manage-signs-in-value-${bothId}`)).toHaveText('Password, Google');
      // Never the Google address: Manage says how, not which account.
      await expect(admin.page.locator('main')).not.toContainText(google.email);
    } finally {
      await admin.context.close();
    }
  });

  test('linking a Google account already linked to another account is refused, naming nobody', async ({
    browser,
  }) => {
    const first = await unclaimed(browser, 'takenfirst');
    await setUpWithGoogle(browser, first, googleFor(first.username));
    const second = await withPassword(browser, 'takensecond');
    const context = await newContext(browser);
    try {
      await useGoogleIdentity(context, googleFor(first.username));
      const page = await context.newPage();
      await signInWithPassword(page, second.username);
      await linkInMyAccount(page, true);
      await expect(page.locator('#signin-card-summary')).toHaveText(TAKEN);
      await expect(page.locator('#signin-card-summary')).not.toContainText(first.displayName);
      await expect(page.locator('#signin-google-status')).toHaveText('Not linked');
    } finally {
      await context.close();
    }
  });

  test('Keep it changes nothing, and Cancel at Google links nothing', async ({ browser }) => {
    const account = await withPassword(browser, 'keep');
    const google = googleFor(account.username);
    const context = await newContext(browser);
    try {
      await useGoogleIdentity(context, { ...google, refuse: true });
      const page = await context.newPage();
      await signInWithPassword(page, account.username);
      await linkInMyAccount(page, true);
      await expect(page.locator('#signin-card-summary')).toHaveText(CANCELLED);
      await expect(page.locator('#signin-google-status')).toHaveText('Not linked');

      await useGoogleIdentity(context, google);
      await linkInMyAccount(page, true);
      await expectLinked(page, true, google.email);
      await clickSettled(page, '#google-unlink-open');
      await page.locator('#google-unlink-current').fill(WAYS_PASSWORD);
      await clickSettled(page, '#google-unlink-submit');
      await expect(page.locator('#google-unlink-safe')).toBeFocused();
      await clickSettled(page, '#google-unlink-safe');
      await expect(page.locator('dialog#account-page-confirm[open]')).toHaveCount(0);
      await expect(page.locator('#google-unlink-submit')).toBeFocused();
      // Continue emptied the password field, so nothing typed is left and
      // closing asks nothing.
      await expect(page.locator('#google-unlink-current')).toHaveValue('');
      await page.keyboard.press('Escape');
      await expect(page.locator('dialog#signin-method-dialog[open]')).toHaveCount(0);
      await gotoSettled(page, '/members');
      await expect(page.locator('#signin-google-status')).toHaveText(`Linked to ${google.email}`);
    } finally {
      await context.close();
    }
  });

  // The takeover the final review found (C1): one browser presses and sends
  // its authorize address to another, whose Google answer must reach
  // nobody's session. With and without JavaScript in both browsers.
  for (const javaScriptEnabled of [true, false]) {
    const how = javaScriptEnabled ? 'with JavaScript' : 'without JavaScript';

    test(`another browser following a sign-in press's Google address signs nobody in, ${how}`, async ({
      browser,
    }) => {
      const victim = await unclaimed(browser, javaScriptEnabled ? 'tvjs' : 'tvnojs');
      const victimGoogle = googleFor(victim.username);
      await setUpWithGoogle(browser, victim, victimGoogle);

      const attacker = await newContext(browser, javaScriptEnabled);
      try {
        await useGoogleIdentity(attacker, { sub: `sub-attacker-${stamp()}`, email: 'attacker@school.example' });
        const page = await attacker.newPage();
        await gotoSettled(page, '/members');
        const address = await capturePress(page);
        await page.locator('#signin-google').click();
        await followElsewhere(browser, await address(), victimGoogle, javaScriptEnabled);
        await finishSignsNobodyIn(page, attacker);
        await gotoSettled(page, '/members');
        await expect(page.locator('#signin-username')).toBeVisible();
        await expect(page.locator('.account-panel')).toHaveCount(0);
      } finally {
        await attacker.close();
      }
    });

    test(`another browser following a Link press's Google address links nothing, ${how}`, async ({ browser }) => {
      const account = await withPassword(browser, javaScriptEnabled ? 'tljs' : 'tlnojs');
      const victimGoogle = { sub: `sub-victim-${stamp()}`, email: 'victim@school.example' };

      const attacker = await newContext(browser, javaScriptEnabled);
      try {
        const page = await attacker.newPage();
        await signInWithPassword(page, account.username);
        const address = await capturePress(page);
        await linkInMyAccount(page, javaScriptEnabled);
        await followElsewhere(browser, await address(), victimGoogle, javaScriptEnabled);
        await finishSignsNobodyIn(page, attacker);
      } finally {
        await attacker.close();
      }
      // Linked to nothing, and the account still has no Google.
      await expectNotLinkedAnywhere(browser, victimGoogle);
      const check = await newContext(browser);
      try {
        const page = await check.newPage();
        await signInWithPassword(page, account.username);
        await expect(page.locator('#signin-google-status')).toHaveText('Not linked');
      } finally {
        await check.close();
      }
    });

    test(`another browser following a claim press's Google address claims nothing, ${how}`, async ({ browser }) => {
      const account = await unclaimed(browser, javaScriptEnabled ? 'tcjs' : 'tcnojs');
      const victimGoogle = { sub: `sub-victim-${stamp()}`, email: 'victim@school.example' };

      const attacker = await newContext(browser, javaScriptEnabled);
      try {
        const page = await attacker.newPage();
        const address = await capturePress(page);
        await gotoSettled(page, account.claim);
        await expect(page.locator('#claim-google')).toBeVisible();
        await page.locator('#claim-google').click();
        await followElsewhere(browser, await address(), victimGoogle, javaScriptEnabled);
        await finishSignsNobodyIn(page, attacker);
      } finally {
        await attacker.close();
      }
      await expectNotLinkedAnywhere(browser, victimGoogle);
      // The link is unspent: it still offers both ways.
      const check = await newContext(browser);
      try {
        const page = await check.newPage();
        await gotoSettled(page, account.claim);
        await expect(page.locator('#claim-google')).toBeVisible();
        await expect(page.locator('main')).not.toContainText('no longer valid');
      } finally {
        await check.close();
      }
    });
  }

  test('a forged post from another browser into Link Google sign-in links nothing', async ({ browser }) => {
    const account = await withPassword(browser, 'csrfl');
    const victimGoogle = { sub: `sub-csrf-victim-${stamp()}`, email: 'csrf-victim@school.example' };

    const attacker = await newContext(browser, false);
    try {
      const page = await attacker.newPage();
      await signInWithPassword(page, account.username);
      await gotoSettled(page, '/account/google/link');
      const forged = await forgeFrom(page, '#google-link-submit', [['#google-link-current', WAYS_PASSWORD]]);
      expectNamesSession(forged);

      const { victim, page: victimPage, callback } = await postForged(browser, forged, victimGoogle);
      try {
        // Refused where the browser comes back: nothing reaches the
        // attacker's session, and the victim is told in plain words.
        expect(callback.status()).toBe(302);
        expect(await callback.headerValue('location')).toBe('/members');
        await expect(victimPage).toHaveURL(/\/members$/);
        await expect(victimPage.locator('main')).toContainText(OTHER_BROWSER);
      } finally {
        await victim.close();
      }

      // The attacker's account is still unlinked.
      await gotoSettled(page, '/members');
      await expect(page.locator('#signin-google-status')).toHaveText('Not linked');
    } finally {
      await attacker.close();
    }
    await expectNotLinkedAnywhere(browser, victimGoogle);
  });

  test("a forged post from another browser into a claim's \"Set up with Google\" claims nothing", async ({
    browser,
  }) => {
    const account = await unclaimed(browser, 'csrfc');
    const victimGoogle = { sub: `sub-csrf-claim-${stamp()}`, email: 'csrf-claim@school.example' };

    const attacker = await newContext(browser, false);
    try {
      const page = await attacker.newPage();
      await gotoSettled(page, account.claim);
      const forged = await forgeFrom(page, '#claim-google');
      expectNamesSession(forged);

      const { victim, page: victimPage, callback } = await postForged(browser, forged, victimGoogle);
      try {
        expect(callback.status()).toBe(302);
        expect(await callback.headerValue('location')).toBe('/members');
        await expect(victimPage).toHaveURL(/\/members$/);
        await expect(victimPage.locator('main')).toContainText(OTHER_BROWSER);
      } finally {
        await victim.close();
      }
    } finally {
      await attacker.close();
    }
    await expectNotLinkedAnywhere(browser, victimGoogle);
    // The link is unspent: it still offers both ways.
    const check = await newContext(browser);
    try {
      const page = await check.newPage();
      await gotoSettled(page, account.claim);
      await expect(page.locator('#claim-google')).toBeVisible();
      await expect(page.locator('main')).not.toContainText('no longer valid');
    } finally {
      await check.close();
    }
  });

  test("Wt's own callback beneath the path forwards nothing: 404", async ({ browser }) => {
    // The final review's M1: Wt deploys its redirect resource at
    // /oauth2callback/wt, an ungated forwarder. Its entry point is removed,
    // so even a state that names a live press, with the presser's own
    // nonce, gets a 404 there.
    const context = await newContext(browser);
    try {
      await useGoogleIdentity(context, { sub: `sub-wt-${stamp()}`, email: 'wt@school.example' });
      const page = await context.newPage();
      await gotoSettled(page, '/members');
      const address = await capturePress(page);
      await page.locator('#signin-google').click();
      const state = new URL(await address()).searchParams.get('state') ?? '';
      expect(state).not.toBe('');
      for (const path of ['/oauth2callback/wt', '/oauth2callback/anything']) {
        const answer = await page.request.get(`${path}?state=${encodeURIComponent(state)}&code=forged`, {
          maxRedirects: 0,
        });
        expect(answer.status(), path).toBe(404);
        expect(answer.headers()['location'], path).toBeUndefined();
        expect(answer.headers()['referrer-policy'], path).toBe('no-referrer');
      }
    } finally {
      await context.close();
    }
  });

  test('the ways-in pages answer a signed-out visitor with the 404', async ({ page }) => {
    for (const path of ['/account/google/link', '/account/google/unlink', '/account/password/remove']) {
      const response = await gotoSettled(page, path);
      expect(response?.status()).toBe(404);
      await expect(page.locator('h1')).toHaveText('Page not found');
    }
  });
});
