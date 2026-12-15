import { test, expect, type Browser, type Page } from '@playwright/test';
import { existsSync, readFileSync, rmSync } from 'node:fs';
import * as path from 'node:path';

import { scanBothSchemes } from '../axe-scan';

import { adminCredentials, claimLinkFile, serverDatabaseFile } from '../playwright.config';
import { loadSqlite } from '../mail-outbox';
import {
  clickSettled,
  gotoSettled,
  markUnscripted,
  reloadSettled,
  setForm,
  submitForm,
  waitForDomQuiet,
} from '../wt-helpers';
import { createAccount, deleteAccountIfPresent, manageStatus, openManagePage } from '../accounts';
import { openNewTaskPopup } from '../task-board';
import { claimAccount } from '../claim-flow';
import { expectToast } from '../toasts';

// Every navigation and every form submission here goes through the shared Wt
// settle helpers, and that is a fix rather than a tidy-up.
//
// This file predates the discovery of why Wt needs them. It was written as
// goto -> fill -> click with nothing in between, which is the exact shape that
// loses a value into a control the bootstrap upgrade is about to replace, and
// the claim test below was measured failing that way under CPU load — the same
// race, in the same claim form, that admin.spec.ts had to close. Nothing about
// what these tests ASSERT has changed; only when they are allowed to act.
// See ../wt-helpers.ts for the mechanism and for the three markers that do not
// work.

// The claim link is printed once, by --create-admin, before the server starts.
// The database holds only its hash, so this file is the only place the raw
// token exists — exactly the property the design is aiming for.
// The header's member landmark (site_shell's member area). Hidden while
// empty, so for a signed-out visitor this matches nothing at all.
function memberArea(page: Page) {
  return page.getByRole('navigation', { name: 'Member' });
}

// A student account of this file's own, created in "signing out and in as
// another member" and reused by the student test after it. Its own username,
// because spec files run in parallel workers against one shared server.
// The admin's sign-in, kept by the first test that signs in with scripts and
// reused by "changing your own name".
const membersAdminStateFile = path.join(path.dirname(claimLinkFile), 'members-admin-storage-state.json');

const memberStudentCredentials = { username: 'e2e-members-student', password: 'northtown-members-student' };

function readClaimPath(): string {
  const output = readFileSync(claimLinkFile, 'utf8');
  const match = output.match(/\/claim\/[0-9a-f]{64}/);
  if (!match) {
    throw new Error(`e2e: no claim link in --create-admin output:\n${output}`);
  }
  return match[0];
}

// Claiming is single-use, so it must happen exactly once for the whole run and
// every later test reuses the resulting password. serial mode is what
// guarantees that ordering rather than hoping for it.
//
// retries: 0 overrides the global retries: 1 deliberately. Serial mode retries
// the WHOLE group from the top on any failure, not just the failing test — so
// a flake anywhere at or after the claim spec would re-run the claim spec
// against an already-spent link, fail it on a cause that has nothing to do
// with claiming, and skip everything after it a second time. That masks the
// real failure behind a misleading one. A single-use fixture and automatic
// retries are fundamentally incompatible; a visible flake here is better than
// a masked one.
test.describe.configure({ mode: 'serial', retries: 0 });

// A sign-in kept by an earlier run is never used: it may name a session that
// run's server ended. The test that saves it runs again below.
test.beforeAll(() => {
  rmSync(membersAdminStateFile, { force: true });
});

test.describe('member accounts', () => {
  test('an invalid claim token renders an explanation, not a 404', async ({ page }) => {
    const response = await gotoSettled(page, `/claim/${'0'.repeat(64)}`);

    // Deliberately not a 404: the person following the link did nothing wrong.
    expect(response?.status()).toBeLessThan(400);
    await expect(page.locator('main')).toContainText('no longer valid');

    // a11y.spec.ts iterates publishedRoutes and cannot reach /claim/<token>,
    // so until now no state of this page was ever scanned. The invalid state
    // is the one that lost its <h1> — a page-has-heading-one violation, at
    // the worst possible moment for a screen-reader user.
    await expect(page.locator('h1')).toHaveCount(1);
    await scanBothSchemes(page, 'an invalid claim token renders an explanation, not a 404');
  });

  test('the signed-out gate shows a sign-in form and no account panel', async ({ page }) => {
    await gotoSettled(page, '/members');
    await expect(page.locator('#signin-username')).toBeVisible();
    await expect(page.locator('#signin-password')).toHaveAttribute('type', 'password');
    await expect(page.locator('.account-panel')).toHaveCount(0);
    await expect(page.locator('table.accounts-table')).toHaveCount(0);
  });

  test('the password toggle is an eye named by its action, inside the field, and its tooltip fits at 320px', async ({ page }) => {
    await page.setViewportSize({ width: 320, height: 640 });
    await gotoSettled(page, '/members');
    const toggle = page.locator('#signin-password-toggle');
    await expect(toggle).toHaveAccessibleName('Show password');
    // Keyboard focus (Tab), not a script focus() or a click: the tooltip is
    // shown on :focus-visible, which only keyboard focus reliably sets.
    await page.locator('#signin-password').focus();
    await page.keyboard.press('Tab');
    await expect(toggle).toBeFocused();

    const tooltip = toggle.locator('.icon-tooltip');
    await expect(tooltip).toBeVisible();
    const tip = await tooltip.boundingBox();
    expect(tip).not.toBeNull();
    expect(tip!.x).toBeGreaterThanOrEqual(0);
    expect(tip!.x + tip!.width).toBeLessThanOrEqual(320);

    // Inside the input's box, and the input's text stops where the button starts.
    const input = (await page.locator('#signin-password').boundingBox())!;
    const eye = (await toggle.boundingBox())!;
    expect(eye.x).toBeGreaterThanOrEqual(input.x);
    expect(eye.x + eye.width).toBeLessThanOrEqual(input.x + input.width + 0.5);
    expect(eye.y).toBeGreaterThanOrEqual(input.y - 2);
    expect(eye.y + eye.height).toBeLessThanOrEqual(input.y + input.height + 2);
    const pad = await page.locator('#signin-password').evaluate((e) => parseFloat(getComputedStyle(e).paddingRight));
    expect(pad).toBeGreaterThanOrEqual(eye.width);

    await clickSettled(page, '#signin-password-toggle');
    await expect(toggle).toHaveAccessibleName('Hide password');
    await expect(page.locator('#signin-password')).toHaveAttribute('type', 'text');
  });

  test('every sign-in control has a real label', async ({ page }) => {
    await gotoSettled(page, '/members');
    for (const id of ['signin-username', 'signin-password']) {
      const label = page.locator(`label[for="${id}"]`);
      await expect(label).toHaveCount(1);
      await expect(label).not.toBeEmpty();
    }
  });

  test('a wrong password fails without saying which part was wrong', async ({ page }) => {
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', 'no-such-person'],
        ['#signin-password', 'not-the-password'],
      ],
      'main .button-primary',
    );

    const summary = page.locator('#signin-summary');
    await expect(summary).toBeVisible();
    // Focus moves to the summary so a screen-reader user learns it failed.
    await expect(page.locator(':focus')).toHaveAttribute('id', 'signin-summary');

    // The message must not distinguish "no such user" from "wrong password".
    const text = (await summary.textContent()) ?? '';
    expect(text).not.toMatch(/username.*(not found|does not exist|unknown)/i);
    await expect(page.locator('.account-panel')).toHaveCount(0);
  });

  test('a bogus session cookie is treated as signed out, and cleared', async ({ context, page }) => {
    // northtown_app reads this cookie at construction time, fails
    // verify_session_token() on it, and clears it rather than leaving the
    // browser to keep re-sending a dead token for the next fortnight. That
    // clearing path has no coverage anywhere else: every other spec either
    // has no cookie or a genuine one.
    await context.addCookies([
      {
        name: 'northtown_session',
        value: 'not-a-real-token-'.repeat(4),
        domain: 'localhost',
        path: '/',
      },
    ]);

    await gotoSettled(page, '/members');

    // Treated as signed out: the sign-in form renders, not the account panel.
    await expect(page.locator('#signin-username')).toBeVisible();
    await expect(page.locator('.account-panel')).toHaveCount(0);

    // And the bad cookie does not survive the request that rejected it.
    const cookies = await context.cookies();
    expect(cookies.find((c) => c.name === 'northtown_session')).toBeUndefined();
  });

  test('the claim form passes axe with no exclusions', async ({ page }) => {
    // Before the claiming test below, which spends the link. Opening a claim
    // link without finishing does not consume it (claim_token_user does not
    // redeem), so this scan is free to run first — but only first, which is
    // what this describe block's serial mode guarantees.
    await gotoSettled(page, readClaimPath());
    await expect(page.locator('#claim-password')).toBeVisible();

    await expect(page.locator('h1')).toHaveCount(1);
    await scanBothSchemes(page, 'the claim form passes axe with no exclusions');
  });

  test('claiming the account sets a password, and the link then stops working', async ({ page }) => {
    // Two form round trips, an axe scan and a bounded retry on a form that is
    // measurably racy under load. The suite's 30s default was budgeted for
    // "load a page, assert an h1" and does not cover a recovery attempt.
    test.setTimeout(60_000);
    const claimPath = readClaimPath();

    await gotoSettled(page, claimPath);
    await expect(page.locator('#claim-password')).toBeVisible();

    // A rejected password must not consume the link.
    //
    // Retried on the same terms as the valid submission below, and for the same
    // reason: a click lost to a tree swap announces nothing, and a short
    // password cannot consume the link however many times it is posted, so
    // re-posting it is free. What is asserted — that the refusal is announced
    // and the field is marked invalid — is asserted once, on the attempt that
    // actually reached the server.
    await expect(async () => {
      await submitForm(page, [
          ['#claim-password', 'short'],
          ['#claim-password-again', 'short'],
        ], '.claim-submit');
      await expect(page.locator('#claim-summary')).toBeVisible({ timeout: 5_000 });
    }).toPass({ timeout: 25_000 });
    await expect(page.locator('#claim-password')).toHaveAttribute('aria-invalid', 'true');

    // ...which claimAccount then proves for real, by opening the same link
    // again and claiming it. That is a stronger statement than the two
    // assertions above: they check what the page SAYS after a refusal, this
    // checks that the token behind it is genuinely still redeemable.
    //
    // It also carries the bounded retry. The rejection above REPORTS and then
    // REBUILDS in one response, and the browser applies that response in
    // pieces, so this second submission lands on a tree that is still being
    // replaced — which is exactly where this test was measured failing under
    // CPU load, posting an empty password and reporting "choose a password of
    // at least 8 characters" as though the fixture were wrong. See
    // ../claim-flow.ts for why retrying that is safe rather than hopeful.
    await claimAccount(page, claimPath, adminCredentials.password);
    await expect(page.locator('main')).toContainText('password is set');

    // The third and last state of this page. build_done() rebuilds after
    // clear(), so its heading is re-added by hand — scanned here so that
    // stays true.
    await expect(page.locator('h1')).toHaveCount(1);
    await scanBothSchemes(page, 'claiming the account sets a password, and the link then stops working — claimed');

    // Single use: the same link is now spent.
    await gotoSettled(page, claimPath);
    await expect(page.locator('main')).toContainText('no longer valid');
  });

  // My account (layout overhaul spec §5): one h1, a header card, three cards,
  // and "Site admin" (which reaches /admin/accounts) rather than the list
  // itself. The heading and the main nav's item follow the
  // sign-in without a reload.
  test('signing in shows My account, with Site admin for an admin and no account list', async ({ page }) => {
    await gotoSettled(page, '/members');
    const mainNav = page.getByRole('navigation', { name: 'Main' });
    // Signed out: the page's own title and label, as today.
    await expect(page.locator('h1')).toHaveText('Members');
    await expect(mainNav.getByRole('link', { name: 'Members', exact: true })).toBeVisible();
    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      'main .button-primary',
    );
    // Kept for "changing your own name" below: the per-username limiter
    // allows the admin 10 sign-ins an hour, and this file spends them all.
    await expect(page.locator('.account-panel')).toBeVisible();
    await page.context().storageState({ path: membersAdminStateFile });

    await expect(page.locator('.account-panel')).toBeVisible();
    await expect(page.locator('h1')).toHaveCount(1);
    await expect(page.locator('h1')).toHaveText('My account');
    await expect(page).toHaveTitle('My account | Northtown Robotics');
    await expect(mainNav.getByRole('link', { name: 'My account', exact: true })).toBeVisible();
    await expect(mainNav.getByRole('link', { name: 'Members', exact: true })).toHaveCount(0);

    const header = page.locator('.account-header');
    await expect(header.locator('.account-initials')).toHaveAttribute('aria-hidden', 'true');
    await expect(header.locator('.account-summary')).toHaveText(
      new RegExp(`^${adminCredentials.username.replace(/[.]/g, '\\.')} · Admin · password set · `),
    );
    await expect(header.getByRole('button', { name: 'Sign out' })).toBeVisible();
    // An administer_site holder gets Site admin, which reaches Accounts too,
    // and not a second link beside it.
    await expect(header.getByRole('link', { name: 'Site admin' })).toHaveAttribute('href', /\/admin$/);
    await expect(header.getByRole('link', { name: 'Manage accounts' })).toHaveCount(0);

    // Site admin is a link drawn as a button, and looks like the Sign out
    // button beside it: never underlined, at rest, hovered or focused, in
    // either palette; the same weight and height.
    const siteAdmin = header.getByRole('link', { name: 'Site admin' });
    const signOut = header.getByRole('button', { name: 'Sign out' });
    const look = (locator: typeof siteAdmin) =>
      locator.evaluate((el) => {
        const style = getComputedStyle(el);
        return {
          line: style.textDecorationLine,
          weight: style.fontWeight,
          height: Math.round(el.getBoundingClientRect().height),
        };
      });
    for (const scheme of ['light', 'dark'] as const) {
      await page.emulateMedia({ colorScheme: scheme });
      const button = await look(signOut);
      await page.mouse.move(0, 0);
      expect(await look(siteAdmin), `${scheme}, at rest`).toEqual({ ...button, line: 'none' });
      await siteAdmin.hover();
      expect((await look(siteAdmin)).line, `${scheme}, hovered`).toBe('none');
      await page.mouse.move(0, 0);
      await siteAdmin.focus();
      expect((await look(siteAdmin)).line, `${scheme}, focused`).toBe('none');
    }
    await page.emulateMedia({ colorScheme: null });

    await expect(page.locator('.account-card')).toHaveCount(3);
    await expect(page.locator('.account-card h2')).toHaveText(['Signing in', 'Dates and times', 'Task board notifications']);
    await expect(page.locator('.signin-grid')).toBeVisible();
    await expect(page.locator('#change-name-open')).toHaveAccessibleName('Change display name');
    await expect(page.locator('#change-password-open')).toHaveAccessibleName('Change password');
    // Every row's Change starts at the same left edge, on a laptop and a phone;
    // so do the two selects of Dates and times.
    for (const size of [
      { width: 1280, height: 800 },
      { width: 390, height: 844 },
    ]) {
      await page.setViewportSize(size);
      const left = async (selector: string) => (await page.locator(selector).boundingBox())!.x;
      expect(await left('#change-name-open'), `Change buttons at ${size.width}`).toBe(await left('#change-password-open'));
      expect(await left('#prefs-clock'), `selects at ${size.width}`).toBe(await left('#prefs-date-order'));
      const overflow = await page.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth);
      expect(overflow, `sideways scroll at ${size.width}`).toBeLessThanOrEqual(0);
    }
    // Inline: at 1280 the actions sit to the right of the value, in its row;
    // at 390 they sit under it, in the value's column.
    const box = async (selector: string) => (await page.locator(selector).boundingBox())!;
    await page.setViewportSize({ width: 1280, height: 800 });
    for (const [value, change] of [
      ['.signin-name-row .signin-value', '#change-name-open'],
      ['.signin-password-row .signin-value', '#change-password-open'],
    ]) {
      const v = await box(value);
      const c = await box(change);
      expect(c.x, `${change} right of its value at 1280`).toBeGreaterThanOrEqual(v.x + v.width - 1);
      expect(c.y + c.height / 2, `${change} in its value's line at 1280`).toBeLessThan(v.y + v.height + c.height);
    }
    await page.setViewportSize({ width: 390, height: 844 });
    for (const [value, change] of [
      ['.signin-name-row .signin-value', '#change-name-open'],
      ['.signin-password-row .signin-value', '#change-password-open'],
    ]) {
      expect((await box(change)).x, `${change} in the value's column at 390`).toBe((await box(value)).x);
    }
    for (const width of [768, 1024]) {
      await page.setViewportSize({ width, height: 800 });
      const overflow = await page.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth);
      expect(overflow, `sideways scroll at ${width}`).toBeLessThanOrEqual(0);
    }
    await page.setViewportSize({ width: 1280, height: 720 });
    // With JavaScript the cards save as they change: no Save of their own.
    await expect(page.locator('#prefs-save')).toHaveCount(0);
    await expect(page.locator('#task-prefs-save')).toHaveCount(0);
    await expect(page.locator('.card-saved-note')).toHaveCount(2);
    // The account list has left this page.
    await expect(page.locator('table.accounts-table')).toHaveCount(0);
    await expect(page.locator('#signin-username')).toHaveCount(0);
  });

  // The account list's own cases (the attendance-editing grant, attendance
  // numbers, Manage without JavaScript, the claim link's QR and its decoder
  // round-trip) moved with it to accounts.spec.ts.

  // Session fixation: a Wt session id obtained before sign-in must not carry
  // the member's identity after it. northtown_app's on_signed_in calls
  // changeSessionId(), and the only place the id is observable from outside
  // is the ?wtd= every scripted request carries. Unit tests cannot cover
  // this: WebSession::generateNewSessionId() is a no-op until the page has
  // rendered, which a WTestEnvironment never does.
  test('Sign out sits apart from Site admin: far right on a desktop, its own line on a phone', async ({ page }) => {
    await page.setViewportSize({ width: 1280, height: 900 });
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      'main .button-primary',
    );
    const site = page.locator('.account-site-admin');
    const signOut = page.locator('.account-sign-out');
    await expect(signOut).toBeVisible();
    const wideSite = (await site.boundingBox())!;
    const wideOut = (await signOut.boundingBox())!;
    // Same row, with a wide gap between them.
    expect(wideOut.x - (wideSite.x + wideSite.width)).toBeGreaterThanOrEqual(96);

    await page.setViewportSize({ width: 390, height: 844 });
    await expect(async () => {
      const narrowSite = (await site.boundingBox())!;
      const narrowOut = (await signOut.boundingBox())!;
      expect(narrowOut.y).toBeGreaterThanOrEqual(narrowSite.y + narrowSite.height);
    }).toPass();
    const sideways = await page.evaluate(() => document.documentElement.scrollWidth > document.documentElement.clientWidth);
    expect(sideways).toBe(false);
  });

  test('signing in issues a new Wt session id', async ({ page }) => {
    const ids: string[] = [];
    page.on('request', (request) => {
      const id = new URL(request.url()).searchParams.get('wtd');
      if (id) ids.push(id);
    });

    await gotoSettled(page, '/members');
    const before = ids.at(-1);
    expect(before, 'no ?wtd= request seen before sign-in').toBeTruthy();

    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();

    // Sign out through the rotated session: a request has to go out AFTER
    // the sign-in response for the new id to be observable at all, and this
    // one also proves the new id is the live one — a dead id would get a
    // fresh session, not a signed-out version of this one.
    await clickSettled(page, page.getByRole('button', { name: 'Sign out' }));
    await expect(page.locator('#signin-username')).toBeVisible();

    const after = ids.at(-1);
    expect(after, 'no ?wtd= request seen after sign-in').toBeTruthy();
    expect(after, 'the session id survived sign-in unchanged').not.toBe(before);
  });

  test('the signed-in states pass axe with no exclusions', async ({ page }) => {
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();

    // Unlike the tier-2 renderers in known-issues.md, this state can exist in
    // CI: test accounts are not real people. So it gets scanned for real.
    await scanBothSchemes(page, 'the signed-in states pass axe with no exclusions');

    // The admin is reached from My account; the accounts table under it is
    // scanned, with and without a claim link and its QR, in accounts.spec.ts.
    await clickSettled(page, page.getByRole('link', { name: 'Site admin' }));
    await expect(page).toHaveURL(/\/admin$/);
    await expect(page.locator('nav[aria-label="Admin sections"]')).toBeVisible();
  });

  test('the session survives a reload and ends at sign-out', async ({ page }) => {
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();

    // The cookie, not Wt's session, is what carries this across a reload.
    // A signed-in state that survives a reload is the observable proxy for
    // "the session row actually exists mid-flow" — a query against the wrong
    // database file would not reproduce this, only a real, persisted row
    // that verify_session_token() can find on the next request would.
    await reloadSettled(page);
    await expect(page.locator('.account-panel')).toBeVisible();

    // Every per-row control in the accounts panel is also .button-secondary
    // ("Change role", "New claim link"), and a second account adds another
    // set of them — target "Sign out" by its accessible name so none of that
    // can make this ambiguous.
    await clickSettled(page, page.getByRole('button', { name: 'Sign out' }));
    await expect(page.locator('#signin-username')).toBeVisible();

    await reloadSettled(page);
    await expect(page.locator('#signin-username')).toBeVisible();
    await expect(page.locator('.account-panel')).toHaveCount(0);
  });

  // admin holds use_task_board and administer_site (role.hpp's
  // capabilities_for), so its member area holds "Tasks", "Admin" and the bell.
  //
  // NO RELOAD, and that is the bug this pins. Signing in through this form is
  // an AJAX submit on the SAME WApplication that was constructed signed-out,
  // and the bell used to be built only in northtown_app's constructor — so it
  // appeared only after a reload re-ran it. northtown_app's on_signed_in now
  // calls populate_member_area(). Deleting that call turns this red: checked.
  //
  // The second half is the shared-machine bug: sign-out does not change the
  // internal path (the visitor stays on /members), so this is forget_session's
  // immediate rebuild, not the next-navigation refresh a reload would cover.
  test('signing in shows the bell and member links without a reload', async ({ page }) => {
    await gotoSettled(page, '/members');
    // Signed out: the member area is empty, and hidden, so no empty landmark
    // is announced (Review Focus 2's second half).
    await expect(memberArea(page)).toHaveCount(0);

    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();

    await expect(page.locator('#notification-toggle')).toBeVisible();
    await expect(memberArea(page).getByRole('link', { name: 'Tasks', exact: true })).toBeVisible();
    await expect(memberArea(page).getByRole('link', { name: 'Admin', exact: true })).toBeVisible();
    await expect(page.locator('#notification-toggle')).toHaveAccessibleName(
      /^(No unread notifications|Notifications: \d+ unread)$/,
    );
    // An admin may open the inbox, and the suite publishes /contact: the
    // mail icon is beside the bell.
    await expect(page.locator('#mail-toggle')).toBeVisible();

    await clickSettled(page, page.getByRole('button', { name: 'Sign out' }));
    await expect(page.locator('#signin-username')).toBeVisible();
    // Genuinely gone, on the SAME page, with no reload in between.
    await expect(page.locator('#notification-toggle')).toHaveCount(0);
    await expect(page.locator('#mail-toggle')).toHaveCount(0);
    await expect(memberArea(page)).toHaveCount(0);
    // The heading and the main nav's item are the page's own again.
    await expect(page.locator('h1')).toHaveText('Members');
    await expect(
      page.getByRole('navigation', { name: 'Main' }).getByRole('link', { name: 'Members', exact: true }),
    ).toBeVisible();
  });

  // Review Focus 1: one tab, two people. The admin signs out and a student
  // signs in without the page ever reloading; the header must be rebuilt for
  // the student — "Tasks" and their own bell, and no "Admin" carried over.
  //
  // The student is created here, through the accounts panel, under a username
  // no other spec uses: specs run in parallel workers against one server.
  test('signing out and in as another member shows that member\'s area', async ({ page, context }) => {
    // An account create, a claim in a second context, and two sign-ins.
    test.setTimeout(60_000);
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.getByRole('link', { name: 'Site admin' })).toBeVisible();
    const studentClaim = await createAccount(
      page,
      memberStudentCredentials.username,
      memberStudentCredentials.username,
      'Student',
    );

    const fresh = await context.browser()!.newContext();
    await claimAccount(await fresh.newPage(), studentClaim, memberStudentCredentials.password);
    await fresh.close();

    // Back in the admin's tab, on My account, which still shows the admin's
    // header. From here on the tab is never reloaded.
    await gotoSettled(page, '/members');
    await expect(memberArea(page).getByRole('link', { name: 'Admin', exact: true })).toBeVisible();
    await clickSettled(page, page.getByRole('button', { name: 'Sign out' }));
    await expect(page.locator('#signin-username')).toBeVisible();

    await submitForm(
      page,
      [
        ['#signin-username', memberStudentCredentials.username],
        ['#signin-password', memberStudentCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();
    await expect(page.locator('table.accounts-table')).toHaveCount(0);

    await expect(memberArea(page).getByRole('link', { name: 'Tasks', exact: true })).toBeVisible();
    await expect(memberArea(page).getByRole('link', { name: 'Admin', exact: true })).toHaveCount(0);
    // A brand-new student watches nothing, so this is the student's own
    // count, not whatever the admin's was.
    await expect(page.locator('#notification-toggle')).toHaveAccessibleName(
      'No unread notifications',
    );
    await expect(page.locator('#notification-toggle')).toHaveCount(1);
  });

  // Review Focus 2, in a tab that only ever held the student.
  test('a student sees Tasks but not Admin', async ({ page }) => {
    await gotoSettled(page, '/members');
    await expect(memberArea(page)).toHaveCount(0);
    await submitForm(
      page,
      [
        ['#signin-username', memberStudentCredentials.username],
        ['#signin-password', memberStudentCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();

    await expect(memberArea(page).getByRole('link', { name: 'Tasks', exact: true })).toBeVisible();
    await expect(memberArea(page).getByRole('link', { name: 'Admin', exact: true })).toHaveCount(0);
    await expect(page.locator('#notification-toggle')).toBeVisible();

    // No Manage accounts, and the screen it would open is the site's 404.
    await expect(page.getByRole('link', { name: 'Manage accounts' })).toHaveCount(0);
    await expect(page.getByRole('link', { name: 'Site admin' })).toHaveCount(0);
    await gotoSettled(page, '/admin/accounts');
    await expect(page).toHaveTitle('Page not found | Northtown Robotics');
    await expect(page.locator('table.accounts-table')).toHaveCount(0);
    await gotoSettled(page, '/members');

    // The link goes where it says, and the student is allowed there.
    await clickSettled(page, memberArea(page).getByRole('link', { name: 'Tasks', exact: true }));
    await expect(page).toHaveURL(/\/tasks$/);
    await expect(page).toHaveTitle('Task board | Northtown Robotics');
  });

  // The Dates and times setting: saved, held by the session at once, and still
  // there after a reload — with and without JavaScript. Nothing on /members
  // prints a date in the chosen format; the visible check (the bell's
  // forgotten sign-out notice read day first) is in attendance.spec.ts, whose
  // student has a forgotten sign-out to show.
  test('a member saves Dates and times, and it persists, with and without JavaScript', async ({ page, browser }) => {
    test.setTimeout(60_000);
    const clock = page.locator('#prefs-clock');
    const order = page.locator('#prefs-date-order');
    const selected = (select: ReturnType<Page['locator']>) => select.locator('option:checked');

    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', memberStudentCredentials.username],
        ['#signin-password', memberStudentCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.display-preferences')).toBeVisible();
    await expect(page.locator('.display-preferences h2')).toHaveText('Dates and times');
    // The defaults.
    await expect(selected(clock)).toHaveText('12-hour (5:57 pm)');
    await expect(selected(order)).toHaveText('Match my browser');

    // With JavaScript there is no Save: each select saves as it changes.
    await expect(page.locator('#prefs-save')).toHaveCount(0);
    await setForm(page, [
      ['#prefs-clock', { option: '24-hour (17:57)' }],
      ['#prefs-date-order', { option: 'Day first (19 November 2026)' }],
    ]);
    await expectToast(page, 'Saved.');
    await waitForDomQuiet(page);
    // The bell is still there, redrawn rather than dropped.
    await expect(page.locator('#notification-toggle')).toBeVisible();

    await reloadSettled(page);
    await expect(selected(clock)).toHaveText('24-hour (17:57)');
    await expect(selected(order)).toHaveText('Day first (19 November 2026)');

    // Without JavaScript: put it back to the defaults through a plain form post.
    const unscripted = await browser.newContext({ javaScriptEnabled: false });
    markUnscripted(unscripted);
    try {
      const plain = await unscripted.newPage();
      await gotoSettled(plain, '/members');
      await submitForm(
        plain,
        [
          ['#signin-username', memberStudentCredentials.username],
          ['#signin-password', memberStudentCredentials.password],
        ],
        'main .button-primary',
      );
      await expect(plain.locator('.display-preferences')).toBeVisible();
      await expect(selected(plain.locator('#prefs-clock'))).toHaveText('24-hour (17:57)');
      await submitForm(
        plain,
        [
          ['#prefs-clock', { option: '12-hour (5:57 pm)' }],
          ['#prefs-date-order', { option: 'Year first (2026 November 19)' }],
        ],
        '#prefs-save',
      );
      await expectToast(plain, 'Saved.');
      await expect(selected(plain.locator('#prefs-clock'))).toHaveText('12-hour (5:57 pm)');
      await expect(selected(plain.locator('#prefs-date-order'))).toHaveText('Year first (2026 November 19)');
    } finally {
      await unscripted.close();
    }

    // The scripted tab's next load reads what the plain post stored.
    await reloadSettled(page);
    await expect(selected(clock)).toHaveText('12-hour (5:57 pm)');
    await expect(selected(order)).toHaveText('Year first (2026 November 19)');
  });

  // A Task board notifications checkbox saves the moment it changes, with
  // JavaScript, and says so in its own card.
  test('a notification checkbox saves as it changes, and it persists', async ({ page }) => {
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', memberStudentCredentials.username],
        ['#signin-password', memberStudentCredentials.password],
      ],
      'main .button-primary',
    );
    const box = page.locator('#task-pref-watch-on-create');
    await expect(box).toBeChecked();
    // Measured in view: the press scrolls it there, and a box is measured
    // against the viewport.
    await box.scrollIntoViewIfNeeded();
    const before = await box.boundingBox();
    await clickSettled(page, box);
    // A toast, at the foot of the page: nothing in the card moves, so the
    // switch stays under the pointer that pressed it.
    await expectToast(page, 'Saved.');
    await expect(page.locator('.task-preferences')).not.toContainText('Saved.');
    expect(await box.boundingBox()).toEqual(before);
    await waitForDomQuiet(page);
    await reloadSettled(page);
    await expect(box).not.toBeChecked();

    // Put back, the same way.
    await clickSettled(page, box);
    await expectToast(page, 'Saved.');
    await waitForDomQuiet(page);
    await reloadSettled(page);
    await expect(box).toBeChecked();
  });

  // The Change password popup follows the dialog's dirty rule: with a
  // password typed, Escape, Close and Cancel each ask "Discard what you've
  // entered?" first, and Discard empties it. Nothing is changed.
  test('closing the Change password popup with a password typed asks before discarding it', async ({ page }) => {
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', memberStudentCredentials.username],
        ['#signin-password', memberStudentCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();
    const open = page.locator('#change-password-open');
    const dialog = page.locator('dialog#change-password-dialog');
    const strip = page.locator('#change-password-dialog-confirm');
    const current = page.locator('#change-password-current');

    await clickSettled(page, open);
    await expect(dialog).toBeVisible();
    const requests: [string, () => Promise<void>][] = [
      ['Escape', () => page.keyboard.press('Escape')],
      ['Close', () => page.locator('#change-password-dialog-close').click()],
      ['Cancel', () => page.locator('#change-password-cancel').click()],
    ];
    await current.fill('half a password');
    for (const [what, request] of requests) {
      await current.focus();
      await request();
      await expect(strip, what).toBeVisible();
      await expect(dialog, what).toBeVisible();
      await expect(page.locator('#change-password-dialog-confirm-q'), what).toHaveText("Discard what you've entered?");
      await page.locator('#change-password-dialog-keep').click();
      await expect(strip, what).toBeHidden();
      await expect(current, what).toHaveValue('half a password');
    }

    await page.keyboard.press('Escape');
    await expect(strip).toBeVisible();
    await page.locator('#change-password-dialog-discard').click();
    await expect(dialog).toBeHidden();
    await expect(open).toBeFocused();

    // Opened again, it is empty and clean: Escape closes it at once.
    await clickSettled(page, open);
    await expect(dialog).toBeVisible();
    await expect(current).toHaveValue('');
    await page.keyboard.press('Escape');
    await expect(dialog).toBeHidden();
    await expect(page.locator('#toasts-live')).toHaveText('');
  });

  // Without JavaScript the Task board notifications card has its own Save, and
  // it is the only way to untick a box there: Wt's own checkbox ignores an
  // un-tick in a plain form post, which ui::form_checkbox exists to fix, and
  // only a javaScriptEnabled: false test can see it.
  test('without JavaScript, a notification checkbox is unticked and ticked through its card\'s Save', async ({
    browser,
  }) => {
    test.setTimeout(60_000);
    const unscripted = await browser.newContext({ javaScriptEnabled: false });
    markUnscripted(unscripted);
    try {
      const plain = await unscripted.newPage();
      await gotoSettled(plain, '/members');
      await submitForm(
        plain,
        [
          ['#signin-username', memberStudentCredentials.username],
          ['#signin-password', memberStudentCredentials.password],
        ],
        'main .button-primary',
      );
      const box = plain.locator('#task-pref-watch-on-assign');
      await expect(plain.locator('#task-prefs-save')).toBeVisible();
      await expect(box).toBeChecked();

      await submitForm(plain, [['#task-pref-watch-on-assign', { checked: false }]], '#task-prefs-save');
      await expectToast(plain, 'Saved.');
      await reloadSettled(plain);
      await expect(box).not.toBeChecked();

      // And back.
      await submitForm(plain, [['#task-pref-watch-on-assign', { checked: true }]], '#task-prefs-save');
      await expectToast(plain, 'Saved.');
      await reloadSettled(plain);
      await expect(box).toBeChecked();
    } finally {
      await unscripted.close();
    }
  });

  // The task digest's time <select> was about 367px wide on its own, so signed-in
  // /members scrolled sideways on a phone. Review: measured on /members itself,
  // which the header test below deliberately is not.
  test('signed-in /members does not scroll sideways at 320px, and the digest and date order selects fit', async ({ page }) => {
    await page.setViewportSize({ width: 320, height: 640 });
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();
    const select = page.locator('#task-pref-digest-at');
    await expect(select).toBeVisible();
    const box = await select.boundingBox();
    expect(box).not.toBeNull();
    expect(box!.x).toBeGreaterThanOrEqual(0);
    expect(box!.x + box!.width).toBeLessThanOrEqual(320);
    // The Dates and times select carries the widest option text on the page.
    const order = await page.locator('#prefs-date-order').boundingBox();
    expect(order).not.toBeNull();
    expect(order!.x + order!.width).toBeLessThanOrEqual(320);
    expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(320);
  });

  // At 320px: the bell is the header's last control, at its right edge, and a
  // tooltip centred on it ran off the right of the screen. And with the Menu
  // open, the member area used to drop below the whole full-width menu rather
  // than stay up beside the Menu toggle. Both fixes are CSS; both were
  // mutation-checked by removing them.
  test('at 320px the bell\'s tooltip fits, and the open menu does not push the member area below it', async ({
    page,
  }) => {
    await page.setViewportSize({ width: 320, height: 640 });
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();
    // Measured on the home page, not /members: the account panel's digest-time
    // select is wider than 320px on its own, which is not this test's subject
    // and would fail the scroll-width checks below for a reason unrelated to
    // the header.
    await gotoSettled(page, '/');

    const bell = page.locator('#notification-toggle');
    await bell.focus();
    // focus() from script is not always :focus-visible; a key press makes it so.
    await page.keyboard.press('Shift');
    const tip = bell.locator('.icon-tooltip');
    await expect(tip).toBeVisible();
    const box = await tip.boundingBox();
    expect(box).not.toBeNull();
    expect(box!.x).toBeGreaterThanOrEqual(0);
    expect(box!.x + box!.width).toBeLessThanOrEqual(320);
    expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(320);

    const toggle = page.getByRole('button', { name: 'Menu' });
    await toggle.click();
    await expect(toggle).toHaveAttribute('aria-expanded', 'true');
    const menu = page.getByRole('navigation', { name: 'Main' });
    await expect(menu).toBeVisible();

    const area = await memberArea(page).boundingBox();
    const menuBox = await menu.boundingBox();
    const toggleBox = await toggle.boundingBox();
    expect(area).not.toBeNull();
    expect(menuBox).not.toBeNull();
    expect(toggleBox).not.toBeNull();
    // Above the open menu, not below it...
    expect(area!.y + area!.height).toBeLessThanOrEqual(menuBox!.y);
    // ...and on the Menu toggle's own row: their vertical extents overlap.
    expect(area!.y).toBeLessThan(toggleBox!.y + toggleBox!.height);
    expect(toggleBox!.y).toBeLessThan(area!.y + area!.height);
    expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(320);
  });

  // The bell's and the mail icon's tooltips are their words' own size, like
  // every icon button's. tooltip.js places a shown tooltip position: fixed
  // with only its left and top; the header's no-JavaScript rule once gave
  // these two `right: 0` and `width: auto` too, so with scripts the hovered
  // bell's "No unread notifications" stretched to the viewport's right edge.
  // Signed in through the saved admin state: e2e-admin signs in through this
  // file often enough to reach the per-username limit of 10 an hour.
  test("the bell's and the mail icon's tooltips, hovered, are their own size and on screen at 1280 and 390", async ({
    browser,
  }) => {
    if (!existsSync(membersAdminStateFile)) {
      throw new Error("run the whole file: needs the sign-in saved by 'signing in shows My account'");
    }
    const context = await browser.newContext({ storageState: membersAdminStateFile });
    try {
      const page = await context.newPage();
      await gotoSettled(page, '/');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(page.locator('#notification-toggle')).toBeVisible();
      const rem = await page.evaluate(() => parseFloat(getComputedStyle(document.documentElement).fontSize));
      for (const width of [1280, 390]) {
        await page.setViewportSize({ width, height: 800 });
        for (const id of ['#notification-toggle', '#mail-toggle']) {
          const control = page.locator(id);
          if (id === '#mail-toggle' && !(await control.isVisible())) continue;
          await control.hover();
          const tip = control.locator('.icon-tooltip');
          await expect(tip).toBeVisible();
          const box = (await tip.boundingBox())!;
          expect(box.width, `${id}'s tooltip is ${box.width}px wide at ${width}`).toBeLessThan(20 * rem);
          expect(box.x).toBeGreaterThanOrEqual(0);
          expect(box.x + box.width).toBeLessThanOrEqual(width);
          expect(box.y).toBeGreaterThanOrEqual(0);
          expect(box.y + box.height).toBeLessThanOrEqual(800);
          await page.mouse.move(1, 400);
          await expect(tip).toBeHidden();
        }
      }
    } finally {
      await context.close();
    }
  });

  // WHY THIS TEST NEEDS TWO OF THEM NOW, and why the second one is not a
  // duplicate: this one signs in with the password-reset form's username
  // field left EMPTY, and that empty field is on the same HTML form.
  //
  // Wt's progressive-bootstrap fallback wraps the entire page body in one
  // <form id="Wt-form">, so every control on the page belongs to a single
  // HTML form however many logical forms are rendered, and add_form_field()
  // puts a real `required` attribute on each required control. With scripting
  // ON that is invisible: Wt intercepts the click and never natively submits,
  // so constraint validation never runs. With scripting OFF the click IS a
  // native submit, and the browser refuses it while ANY required control in
  // the form is empty — including one belonging to a different logical form.
  //
  // Measured, not theorised: once the suite began running mail-configured,
  // this test failed, and the identical submission with the UNRELATED reset
  // username also filled succeeded. members_section.cpp now sets
  // `formnovalidate` on both submit buttons, which is what makes this pass.
  // Leaving the reset field empty here is therefore the regression pin: strip
  // either attribute and this goes red again.
  test('sign-in works with JavaScript disabled', async ({ browser }) => {
    // Progressive bootstrap means the first response is plain server-side
    // HTML. A gate that only works after the JS upgrade would lock out anyone
    // on a school-managed browser with scripting restricted.
    const context = await browser.newContext({ javaScriptEnabled: false });
    // The settle helpers wait for Wt's bootstrap upgrade to land. There is no
    // upgrade here, so without this they would wait for something that is never
    // going to happen and time out.
    markUnscripted(context);
    const page = await context.newPage();

    await gotoSettled(page, '/members');
    // #reset-username is deliberately NOT filled — see the comment above.
    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      'main .button-primary',
    );

    await expect(page.locator('.account-panel')).toBeVisible();

    // Review Focus 4: the member links are plain anchors, rendered into the
    // same no-script response, and following one is an ordinary page load.
    await expect(memberArea(page).getByRole('link', { name: 'Tasks', exact: true })).toBeVisible();
    await expect(memberArea(page).getByRole('link', { name: 'Admin', exact: true })).toBeVisible();
    await expect(page.locator('#notification-toggle')).toBeVisible();
    await Promise.all([
      // No cookies yet in a scriptless first visit, so Wt keeps the session in
      // the URL: /admin?wtd=...
      page.waitForURL(/\/admin(\?|$)/),
      memberArea(page).getByRole('link', { name: 'Admin', exact: true }).click(),
    ]);
    await expect(page).toHaveTitle('Site administration | Northtown Robotics');
    await context.close();
  });

  // The other half of the same pair, and the other direction of the same
  // defect: with scripting off, pressing "Email me a link" used to be refused
  // by the browser over the empty SIGN-IN fields, which have nothing to do
  // with requesting a reset. This pins the reset button's own
  // `formnovalidate`; the test above pins the sign-in button's, and neither
  // covers the other.
  //
  // It asserts the answer, not a redirect: request_reset() gives the same
  // sentence for every outcome by design, so a real account and a nonexistent
  // one are indistinguishable here — which is the anti-enumeration property,
  // asserted in test_members_section.cpp and merely relied on here. A
  // deliberately nonexistent username, so this spends no real account's
  // per-username budget.
  //
  // KEYBOARD, NOT MOUSE, IS STILL BROKEN HERE, and no assertion below covers
  // it: with scripting off, Enter inside #reset-username triggers implicit
  // submission through the form's DEFAULT button — the first submit in tree
  // order, which is "Sign in" — so it lands as a sign-in attempt with empty
  // credentials rather than as a reset request. Left as-is: reordering the
  // buttons to fix it would demote sign-in, the primary action. See
  // docs/known-issues.md.
  test('requesting a password reset works with JavaScript disabled', async ({ browser }) => {
    const context = await browser.newContext({ javaScriptEnabled: false });
    markUnscripted(context);
    const page = await context.newPage();

    await gotoSettled(page, '/members');
    // Only the reset form is filled; both sign-in fields stay empty, which is
    // exactly what the browser used to refuse to submit over.
    await submitForm(page, [['#reset-username', 'no-such-account-at-all']], '#reset-request');

    await expect(page.locator('#reset-summary')).toContainText('a link is on its way');
    // Still signed out: this submission is a reset request, not a sign-in
    // attempt that happened to reach the server with blank credentials.
    await expect(page.locator('.account-panel')).toHaveCount(0);
    await context.close();
  });
});

// Changing your own name (accounts-names spec, "Changing your own name" and
// "Mentions"). Each test makes its own member as the admin this file claimed,
// with a display name of its own: names are unique, and a rename here must not
// touch an account another test reads.
test.describe('changing your own name', () => {
  const NAME_PASSWORD = 'northtown-members-renamed';

  function stamp(): string {
    return `${Date.now().toString(36)}${Math.random().toString(36).slice(2, 5)}`;
  }

  async function signInAs(page: Page, username: string, password: string) {
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', username],
        ['#signin-password', password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();
  }

  // The admin, in a context of its own, on the sign-in "signing in shows My
  // account" kept: the per-username limiter allows 10 sign-ins an hour, and
  // the tests above spend all of the admin's.
  async function adminContext(browser: Browser) {
    if (!existsSync(membersAdminStateFile)) {
      throw new Error("run the whole file: needs the sign-in saved by 'signing in shows My account'");
    }
    return browser.newContext({ storageState: membersAdminStateFile });
  }

  async function asAdmin<T>(browser: Browser, work: (admin: Page) => Promise<T>): Promise<T> {
    const context = await adminContext(browser);
    try {
      return await work(await context.newPage());
    } finally {
      await context.close();
    }
  }

  // A student named `displayName`, claimed in a context of its own.
  async function newMember(browser: Browser, admin: Page, what: string, displayName: string) {
    const username = `e2e-name-${what}-${stamp()}`;
    const claim = await createAccount(admin, username, displayName, 'Student');
    const claimer = await browser.newContext();
    try {
      await claimAccount(await claimer.newPage(), claim, NAME_PASSWORD);
    } finally {
      await claimer.close();
    }
    return username;
  }

  async function removeMember(browser: Browser, username: string | undefined) {
    if (!username) return;
    await asAdmin(browser, (admin) => deleteAccountIfPresent(admin, username));
  }

  test('a member changes their name in the popup and sees it on My account', async ({ browser }) => {
    test.setTimeout(90_000);
    const tail = stamp();
    const before = `Sam ${tail}`;
    const after = `Samwise ${tail}`;
    let username: string | undefined;
    const context = await browser.newContext();
    try {
      username = await asAdmin(browser, (admin) => newMember(browser, admin, 'popup', before));
      const page = await context.newPage();
      await signInAs(page, username, NAME_PASSWORD);
      await expect(page.locator('.account-identity')).toHaveText(before);
      await expect(page.locator('#signin-name')).toHaveText(before);

      const open = page.locator('#change-name-open');
      const dialog = page.locator('dialog#change-name-dialog');
      await clickSettled(page, open);
      await expect(dialog).toBeVisible();
      await expect(page.locator('#change-name-dialog-title')).toHaveText('Change name');
      await expect(page.locator('#change-name-field')).toHaveValue(before);
      await expect(page.locator('#change-name-hint')).toHaveText('Up to 40 characters. No @.');

      // A refusal keeps the typing and says why.
      await page.locator('#change-name-field').fill(`${after}@example.org`);
      await clickSettled(page, '#change-name-save');
      await expect(page.locator('#change-name-summary')).toHaveText('A name cannot contain @.');
      await expect(page.locator('#change-name-field')).toHaveValue(`${after}@example.org`);
      await expect(dialog).toBeVisible();

      await page.locator('#change-name-field').fill(`  Samwise   ${tail} `);
      await clickSettled(page, '#change-name-save');
      await expect(dialog).toBeHidden();
      await expect(open).toBeFocused();
      await expectToast(page, 'Name changed.');
      await expect(page.locator('.account-identity')).toHaveText(after);
      await expect(page.locator('#signin-name')).toHaveText(after);
      await expect(page.locator('.account-initials')).toHaveText(/^S/);

      await reloadSettled(page);
      await expect(page.locator('.account-identity')).toHaveText(after);
    } finally {
      await context.close();
      await removeMember(browser, username);
    }
  });

  test('without JavaScript, /account/name changes the name, and a signed-out visitor gets the 404', async ({
    browser,
  }) => {
    test.setTimeout(90_000);
    const tail = stamp();
    const after = `Renamed ${tail}`;
    let username: string | undefined;
    const context = await browser.newContext({ javaScriptEnabled: false });
    markUnscripted(context);
    try {
      username = await asAdmin(browser, (admin) => newMember(browser, admin, 'plain', `Plain ${tail}`));
      const page = await context.newPage();

      const response = await gotoSettled(page, '/account/name');
      expect(response?.status()).toBe(404);
      await expect(page.locator('#change-name-field')).toHaveCount(0);

      await signInAs(page, username, NAME_PASSWORD);
      await expect(page.locator('#change-name-open')).toHaveCount(0);
      await Promise.all([page.waitForURL(/\/account\/name(\?|$)/), page.locator('#change-name-link').click()]);
      await expect(page.locator('h1')).toHaveText('Change name');
      await expect(page.locator('#change-name-field')).toHaveValue(`Plain ${tail}`);

      await submitForm(page, [['#change-name-field', 'not@allowed']], '#change-name-save');
      await expect(page.locator('#change-name-summary')).toHaveText('A name cannot contain @.');
      await expect(page.locator('#change-name-field')).toHaveValue('not@allowed');

      await submitForm(page, [['#change-name-field', after]], '#change-name-save');
      await expectToast(page, 'Name changed.');
      await Promise.all([page.waitForURL(/\/members(\?|$)/), page.locator('#change-name-done-back').click()]);
      await expect(page.locator('.account-identity')).toHaveText(after);
    } finally {
      await context.close();
      await removeMember(browser, username);
    }
  });

  // Choosing a name when claiming an account: the claim page's Display name,
  // pre-filled, applied with the password in one step. A taken name refuses
  // the whole claim and spends nothing, so the same link then claims with
  // another name, which My account's header card shows.
  test('claiming with a taken name is refused, and the same link then claims with a new name', async ({ browser }) => {
    test.setTimeout(120_000);
    const tail = stamp();
    const taken = `Taken ${tail}`;
    const chosen = `Chosen ${tail}`;
    const holder = `e2e-name-holder-${tail}`;
    const claimer = `e2e-name-claim-${tail}`;
    const claim = await asAdmin(browser, async (admin) => {
      await createAccount(admin, holder, taken, 'Student');
      return createAccount(admin, claimer, `Before ${tail}`, 'Student');
    });
    const context = await browser.newContext();
    try {
      const page = await context.newPage();
      await gotoSettled(page, claim);
      await expect(page.locator('#claim-name-field')).toHaveValue(`Before ${tail}`);
      await expect(page.locator('#claim-name-hint')).toHaveText('Up to 40 characters. No @.');

      // The holder's name in another case is the same key: refused, the
      // typed name kept and the password cleared. Retried as the weak
      // password above is: a refusal cannot spend the link.
      await expect(async () => {
        await submitForm(
          page,
          [
            ['#claim-password', NAME_PASSWORD],
            ['#claim-password-again', NAME_PASSWORD],
            ['#claim-name-field', taken.toLowerCase()],
          ],
          '.claim-submit',
        );
        await expect(page.locator('#claim-summary')).toHaveText('That name is already in use. Choose another.', {
          timeout: 5_000,
        });
      }).toPass({ timeout: 25_000 });
      await expect(page.locator('#claim-name-field')).toHaveValue(taken.toLowerCase());
      await expect(page.locator('#claim-name-field')).toHaveAttribute('aria-invalid', 'true');
      await expect(page.locator('#claim-password')).toHaveValue('');

      // The same link, another name.
      await claimAccount(page, claim, NAME_PASSWORD, { name: chosen });
      await expect(page.locator('main')).toContainText('password is set');

      await signInAs(page, claimer, NAME_PASSWORD);
      await expect(page.locator('.account-identity')).toHaveText(chosen);
      await expect(page.locator('#signin-name')).toHaveText(chosen);
    } finally {
      await context.close();
      await removeMember(browser, claimer);
      await removeMember(browser, holder);
    }
  });

  // The claim page asks for the new password twice. A repeat that differs is
  // refused alone: nothing is spent, the typed name stays, both password
  // fields are emptied, and the same link then claims. With and without scripts.
  for (const scripted of [true, false]) {
    test(`a claim whose repeated password differs is refused and the link still claims (${scripted ? 'scripts' : 'no scripts'})`, async ({
      browser,
    }) => {
      test.setTimeout(120_000);
      const tail = stamp();
      const claimer = `e2e-repeat-${scripted ? 's' : 'n'}-${tail}`;
      const typed = `Typed ${tail}`;
      const claim = await asAdmin(browser, (admin) => createAccount(admin, claimer, `Before ${tail}`, 'Student'));
      const context = await browser.newContext({ javaScriptEnabled: scripted });
      if (!scripted) {
        markUnscripted(context);
      }
      try {
        const page = await context.newPage();
        await gotoSettled(page, claim);
        await expect(page.locator('#claim-password-again')).toBeVisible();
        await expect(async () => {
          await submitForm(
            page,
            [
              ['#claim-password', NAME_PASSWORD],
              ['#claim-password-again', `${NAME_PASSWORD}x`],
              ['#claim-name-field', typed],
            ],
            '.claim-submit',
          );
          await expect(page.locator('#claim-summary')).toHaveText("The new passwords don't match.", {
            timeout: 5_000,
          });
        }).toPass({ timeout: 25_000 });
        await expect(page.locator('#claim-password-again')).toHaveAttribute('aria-invalid', 'true');
        await expect(page.locator('#claim-password')).toHaveValue('');
        await expect(page.locator('#claim-password-again')).toHaveValue('');
        await expect(page.locator('#claim-name-field')).toHaveValue(typed);

        // The link is unspent.
        await claimAccount(page, claim, NAME_PASSWORD, { name: typed });
        await expect(page.locator('main')).toContainText('password is set');
      } finally {
        await context.close();
        await removeMember(browser, claimer);
      }
    });
  }

  test('leaving /account/name right after the "changed since" redraw asks no question', async ({ browser }) => {
    test.setTimeout(90_000);
    const tail = stamp();
    const sam = `Sam ${tail}`;
    const samwise = `Samwise ${tail}`;
    let username: string | undefined;
    const context = await browser.newContext();
    try {
      username = await asAdmin(browser, (admin) => newMember(browser, admin, 'leave', sam));
      const page = await context.newPage();
      await signInAs(page, username, NAME_PASSWORD);
      await gotoSettled(page, '/account/name');
      await expect(page.locator('#change-name-field')).toHaveValue(sam);

      // Renamed meanwhile, in another tab.
      const other = await context.newPage();
      await gotoSettled(other, '/account/name');
      await submitForm(other, [['#change-name-field', samwise]], '#change-name-save');
      await expectToast(other, 'Name changed.');

      await page.locator('#change-name-field').press('Enter');
      await expect(page.locator('#change-name-summary')).toHaveText(
        `This name was changed to ${samwise} since you opened the form.`,
      );
      await expect(page.locator('#change-name-field')).toHaveValue(samwise);

      await page.locator('#change-name-cancel').click();
      await expect(page).toHaveURL(/\/members$/);
      await expect(page.locator('#leave-dialog[open]')).toHaveCount(0);
    } finally {
      await context.close();
      await removeMember(browser, username);
    }
  });

  // Review Focus 3: mentions are resolved when written and stored by id, so a
  // rename changes no past mention, the new name reaches the person, and the
  // old one no longer does.
  test('after Sam renames to Samwise, old mentions still reach them, "@Samwise" does, and "@Sam" does not', async ({
    browser,
  }) => {
    test.setTimeout(150_000);
    const tail = stamp();
    const sam = `Sam ${tail}`;
    const samwise = `Samwise ${tail}`;
    let username: string | undefined;
    const samContext = await browser.newContext();
    const adminTab = await adminContext(browser);
    try {
      const admin = await adminTab.newPage();
      username = await newMember(browser, admin, 'mention', sam);
      const samPage = await samContext.newPage();
      await signInAs(samPage, username, NAME_PASSWORD);

      // The admin's task, and a comment mentioning Sam by the old name.
      await gotoSettled(admin, '/tasks');
      await openNewTaskPopup(admin);
      await submitForm(admin, [['#task-title', `Rename and mentions ${tail}`]], '#task-create-open');
      await waitForDomQuiet(admin);
      await expect(admin.locator('.task-editor')).toBeVisible();
      const taskPath = new URL(admin.url()).pathname;
      expect(taskPath).toMatch(/^\/tasks\/\d+$/);

      const comment = (words: string) => admin.locator('.activity-comment', { hasText: words });
      const post = async (body: string, words: string) => {
        await gotoSettled(admin, taskPath);
        await expect(admin.locator('#comment-body')).toBeVisible();
        await waitForDomQuiet(admin);
        await submitForm(admin, [['#comment-body', body]], '#comment-post');
        await expect(comment(words)).toBeVisible();
      };
      const mentionRows = (page: Page) => page.locator('li.notification-row', { hasText: 'mentioned you on this task' });

      await post(`@${sam} before the rename`, 'before the rename');
      await expect(comment('before the rename').locator('.comment-mentions')).toHaveText(`Mentioned: ${sam}`);

      // Sam renames themselves.
      await gotoSettled(samPage, '/account/name');
      await submitForm(samPage, [['#change-name-field', samwise]], '#change-name-save');
      await expectToast(samPage, 'Name changed.');

      // The earlier comment still mentions the same person, under the name
      // they have now, and its notification is still theirs.
      await gotoSettled(admin, taskPath);
      await expect(comment('before the rename').locator('.comment-mentions')).toHaveText(`Mentioned: ${samwise}`);
      await gotoSettled(samPage, '/notifications');
      await expect(mentionRows(samPage)).toHaveCount(1);

      // The new name reaches them.
      await post(`@${samwise} after the rename`, 'after the rename');
      await expect(comment('after the rename').locator('.comment-mentions')).toHaveText(`Mentioned: ${samwise}`);
      await gotoSettled(samPage, '/notifications');
      await expect(mentionRows(samPage)).toHaveCount(2);

      // The old name reaches nobody: no Mentioned line, no new mention row.
      await post(`@${sam} with the old name`, 'with the old name');
      await expect(comment('with the old name').locator('.comment-mentions')).toHaveCount(0);
      await gotoSettled(samPage, '/notifications');
      await expect(mentionRows(samPage)).toHaveCount(2);
    } finally {
      await samContext.close();
      await adminTab.close();
      await removeMember(browser, username);
    }
  });
});

// Students have no email address (spec 2026-12-09-students-no-email): My
// account offers a Student no address and no daily summary and says who to
// ask, the Forgot form says the same to every student, and a digest time
// chosen before the account became a Student is left as stored (no mail can
// reach it: verified_email answers nothing for a Student).
test.describe('a Student has no email address', () => {
  const PASSWORD = 'northtown-members-no-email';
  const STUDENT_NOTE = 'Ask a coach if you need a new link to sign in.';

  function stamp(): string {
    return `${Date.now().toString(36)}${Math.random().toString(36).slice(2, 5)}`;
  }

  async function asAdmin<T>(browser: Browser, work: (admin: Page) => Promise<T>): Promise<T> {
    if (!existsSync(membersAdminStateFile)) {
      throw new Error("run the whole file: needs the sign-in saved by 'signing in shows My account'");
    }
    const context = await browser.newContext({ storageState: membersAdminStateFile });
    try {
      return await work(await context.newPage());
    } finally {
      await context.close();
    }
  }

  async function newMember(browser: Browser, what: string, roleLabel: string): Promise<string> {
    const username = `e2e-noemail-${what}-${stamp()}`;
    const claim = await asAdmin(browser, (admin) => createAccount(admin, username, username, roleLabel));
    const claimer = await browser.newContext();
    try {
      await claimAccount(await claimer.newPage(), claim, PASSWORD);
    } finally {
      await claimer.close();
    }
    return username;
  }

  async function signInAs(page: Page, username: string) {
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', username],
        ['#signin-password', PASSWORD],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();
  }

  function storedDigestAt(username: string): number | null {
    const db = new (loadSqlite().DatabaseSync)(serverDatabaseFile, { readOnly: true });
    try {
      const row = db
        .prepare(
          'select p.digest_at_minutes as at from task_user_prefs p join auth_user u on u.id = p.user_id where u.username = ?',
        )
        .get(username) as { at: number } | undefined;
      return row === undefined ? null : row.at;
    } finally {
      db.close();
    }
  }

  async function expectNoEmail(page: Page) {
    await expect(page.locator('#signin-student-note')).toHaveText(STUDENT_NOTE);
    await expect(page.locator('#signin-card #signin-student-note')).toBeVisible();
    await expect(page.locator('#email-address')).toHaveCount(0);
    await expect(page.locator('.account-email')).toHaveCount(0);
    await expect(page.locator('#task-pref-digest-at')).toHaveCount(0);
    await expect(page.locator('#task-pref-digest-note')).toHaveCount(0);
    // The bell's own settings stay.
    await expect(page.locator('#task-pref-watch-on-assign')).toBeVisible();
    await expect(page.locator('.account-summary')).not.toContainText('email address');
  }

  test("a Student's My account offers no email address or daily summary, with and without JavaScript", async ({
    browser,
  }) => {
    test.setTimeout(90_000);
    let username: string | undefined;
    try {
      username = await newMember(browser, 'student', 'Student');
      const scripted = await browser.newContext();
      try {
        const page = await scripted.newPage();
        await signInAs(page, username);
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await expectNoEmail(page);
      } finally {
        await scripted.close();
      }
      const unscripted = await browser.newContext({ javaScriptEnabled: false });
      markUnscripted(unscripted);
      try {
        const plain = await unscripted.newPage();
        await signInAs(plain, username);
        await expectNoEmail(plain);
      } finally {
        await unscripted.close();
      }
    } finally {
      const gone = username;
      if (gone) await asAdmin(browser, (admin) => deleteAccountIfPresent(admin, gone));
    }
  });

  test("a mentor's My account still offers an email address and a daily summary", async ({ browser }) => {
    test.setTimeout(60_000);
    let username: string | undefined;
    const context = await browser.newContext();
    try {
      username = await newMember(browser, 'mentor', 'Mentor');
      const page = await context.newPage();
      await signInAs(page, username);
      await expect(page.locator('#email-address')).toBeVisible();
      await expect(page.locator('#task-pref-digest-at')).toBeVisible();
      await expect(page.locator('#signin-student-note')).toHaveCount(0);
      await expect(page.locator('.account-summary')).toContainText('no email address');
    } finally {
      await context.close();
      const gone = username;
      if (gone) await asAdmin(browser, (admin) => deleteAccountIfPresent(admin, gone));
    }
  });

  test('signed out, Forgot your password tells students to ask a coach', async ({ page }) => {
    await gotoSettled(page, '/members');
    const form = page.locator('.reset-form');
    await expect(form.locator('h2')).toHaveText('Forgot your password?');
    await expect(form.locator('#reset-student-note')).toHaveText('Students: ask a coach for a new link.');
    await expect(form.locator('#reset-student-note')).toHaveClass(/field-help/);
    // Under the explanation, above the field.
    const note = await form.locator('#reset-student-note').boundingBox();
    const field = await form.locator('#reset-username').boundingBox();
    expect(note!.y).toBeLessThan(field!.y);
  });

  test("a digest time chosen as a mentor is kept, and no longer offered, once a coach makes them a Student", async ({
    browser,
  }) => {
    test.setTimeout(90_000);
    let username: string | undefined;
    const context = await browser.newContext();
    try {
      username = await newMember(browser, 'digest', 'Mentor');
      const page = await context.newPage();
      await signInAs(page, username);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await setForm(page, [['#task-pref-digest-at', { option: '7:00 am' }]]);
      await expectToast(page, 'Saved.');
      expect(storedDigestAt(username)).toBe(7 * 60);

      const who = username;
      await asAdmin(browser, async (admin) => {
        const id = await openManagePage(admin, who);
        await setForm(admin, [[`#role-select-${id}`, { option: 'Student' }]]);
        await clickSettled(admin, `#apply-role-${id}`);
        await expect(manageStatus(admin)).toContainText('to Student.');
      });

      await reloadSettled(page);
      await expect(page.locator('.task-preferences .card-saved-note')).toBeVisible();
      await expectNoEmail(page);
      const box = page.locator('#task-pref-watch-on-create');
      const before = await box.isChecked();
      await clickSettled(page, box);
      await expect(box).toBeChecked({ checked: !before });
      await expectToast(page, 'Saved.');
      expect(storedDigestAt(username)).toBe(7 * 60);
    } finally {
      await context.close();
      const gone = username;
      if (gone) await asAdmin(browser, (admin) => deleteAccountIfPresent(admin, gone));
    }
  });
});
