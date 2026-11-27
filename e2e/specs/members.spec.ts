import { test, expect, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import { scanBothSchemes } from '../axe-scan';
import jsQR from 'jsqr';
import { PNG } from 'pngjs';

import { adminCredentials, claimLinkFile, membersAdminStateFile } from '../playwright.config';
import {
  clickSettled,
  gotoSettled,
  markUnscripted,
  reloadSettled,
  setForm,
  submitForm,
  waitForDomQuiet,
} from '../wt-helpers';
import { claimAccount } from '../claim-flow';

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
const memberStudentCredentials = { username: 'e2e-members-student', password: 'northtown-members-student' };

function readClaimPath(): string {
  const output = readFileSync(claimLinkFile, 'utf8');
  const match = output.match(/\/claim\/[0-9a-f]{64}/);
  if (!match) {
    throw new Error(`e2e: no claim link in --create-admin output:\n${output}`);
  }
  return match[0];
}

// Decodes a PNG buffer with jsQR and returns the text, or null when it finds
// no code. jsQR wants raw RGBA plus dimensions; pngjs is here only to get
// from Chrome's PNG bytes to that array. Both are e2e devDependencies and
// neither ships to the site: the encoder on the server stays ours, and the
// page's CSP is untouched, because no decoding happens in the page.
function decodeQrPng(png: Buffer): string | null {
  const image = PNG.sync.read(png);
  const found = jsQR(new Uint8ClampedArray(image.data), image.width, image.height);
  return found === null ? null : found.data;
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
    await expect(page.locator('.user-admin')).toHaveCount(0);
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
      '.button-primary',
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
      await submitForm(page, [['#claim-password', 'short']], '.claim-submit');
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
  // and "Manage accounts" rather than the list itself, which is
  // /admin/accounts now. The heading and the main nav's item follow the
  // sign-in without a reload.
  test('signing in shows My account, with Manage accounts for an admin and no account list', async ({ page }) => {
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
      '.button-primary',
    );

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
    await expect(header.getByRole('link', { name: 'Manage accounts' })).toHaveAttribute('href', /\/admin\/accounts$/);

    await expect(page.locator('.account-card')).toHaveCount(3);
    await expect(page.locator('.account-card h2')).toHaveText(['Signing in', 'Dates and times', 'Task board notifications']);
    await expect(page.locator('.signin-methods')).toBeVisible();
    // With JavaScript the cards save as they change: no Save of their own.
    await expect(page.locator('#prefs-save')).toHaveCount(0);
    await expect(page.locator('#task-prefs-save')).toHaveCount(0);
    await expect(page.locator('.card-saved-note')).toHaveCount(2);
    // The account list has left this page.
    await expect(page.locator('.user-admin')).toHaveCount(0);
    await expect(page.locator('#signin-username')).toHaveCount(0);

    // For the attendance-editor test below, which needs an admin and must not
    // spend an eleventh sign-in of this account: see membersAdminStateFile.
    await page.context().storageState({ path: membersAdminStateFile });
  });

  // The edit_attendance grant (attendance spec §1): admin-only, on coach and
  // admin rows only, and pressed here with JavaScript OFF, because a coach's
  // school laptop may have it off and the control must still work.
  test('an admin grants a coach attendance editing, and a coach sees no grant control', async ({ browser }) => {
    test.setTimeout(90_000);
    const coach = { username: 'e2e-members-coach', password: 'northtown-members-coach' };
    const coachRow = (page: Page) => page.locator('.user-row', { hasText: coach.username });

    const adminContext = await browser.newContext({ storageState: membersAdminStateFile });
    const admin = await adminContext.newPage();
    try {
      await gotoSettled(admin, '/admin/accounts');
      await expect(admin.locator('.user-admin')).toBeVisible();
      await submitForm(
        admin,
        [
          ['#new-user-username', coach.username],
          ['#new-user-display-name', coach.username],
          ['#new-user-role', { option: 'Coach' }],
        ],
        '.create-user-submit',
      );
      await expect(admin.locator('#user-admin-summary')).toContainText(`Account created for '${coach.username}'`);
      const claim = ((await admin.locator('.claim-link').textContent()) ?? '').match(/\/claim\/[0-9a-f]{64}/)?.[0] ?? '';
      expect(claim, 'no claim link shown for the coach').toMatch(/\/claim\/[0-9a-f]{64}/);

      // Not yet granted, and the control is on the coach's row.
      await expect(coachRow(admin).locator('.user-row-attendance')).toHaveText('Does not edit attendance');
      await expect(
        coachRow(admin).getByRole('button', { name: `Allow attendance editing for ${coach.username}` }),
      ).toBeVisible();

      // Granted from a browser with scripting off: a plain form post.
      const unscripted = await browser.newContext({ javaScriptEnabled: false, storageState: membersAdminStateFile });
      markUnscripted(unscripted);
      try {
        const page = await unscripted.newPage();
        await gotoSettled(page, '/admin/accounts');
        await expect(page.locator('.user-admin')).toBeVisible();
        await clickSettled(
          page,
          coachRow(page).getByRole('button', { name: `Allow attendance editing for ${coach.username}` }),
        );
        await expect(page.locator('#user-admin-summary')).toContainText(`'${coach.username}' can now edit attendance.`);
        await expect(coachRow(page).locator('.user-row-attendance')).toHaveText('Edits attendance');
      } finally {
        await unscripted.close();
      }

      // It stuck: a fresh load of the admin's own tab shows it too.
      await gotoSettled(admin, '/admin/accounts');
      await expect(coachRow(admin).locator('.user-row-attendance')).toHaveText('Edits attendance');
      await expect(
        coachRow(admin).getByRole('button', { name: `Remove attendance editing for ${coach.username}` }),
      ).toBeVisible();

      // The coach holds manage_users and sees the accounts list, but not the
      // grant control on any row — not even their own, granted, one.
      const coachContext = await browser.newContext();
      try {
        const coachPage = await coachContext.newPage();
        await claimAccount(coachPage, claim, coach.password);
        await gotoSettled(coachPage, '/members');
        await submitForm(
          coachPage,
          [
            ['#signin-username', coach.username],
            ['#signin-password', coach.password],
          ],
          '.button-primary',
        );
        await expect(coachPage.getByRole('link', { name: 'Manage accounts' })).toBeVisible();
        await gotoSettled(coachPage, '/admin/accounts');
        await expect(coachPage.locator('.user-admin')).toBeVisible();
        await expect(coachRow(coachPage)).toBeVisible();
        await expect(coachPage.locator('.attendance-editor')).toHaveCount(0);
        await expect(coachPage.locator('.user-row-attendance')).toHaveCount(0);
      } finally {
        await coachContext.close();
      }
    } finally {
      // The account goes, whatever happened above.
      await gotoSettled(admin, '/admin/accounts');
      if ((await coachRow(admin).count()) > 0) {
        await clickSettled(admin, coachRow(admin).getByRole('button', { name: `Delete ${coach.username}` }));
        await expect(admin.locator('#user-admin-summary')).toContainText(`Deleted the account '${coach.username}'`);
      }
      await adminContext.close();
    }
  });

  // The attendance number (attendance spec §1-2): a coach holding
  // edit_attendance sets one on a student's row — with JavaScript off, as a
  // school laptop may have it — and the admin, who has not granted it to
  // themselves, sees no number field at all.
  test('an attendance editor assigns a number to a student, and someone without the grant sees no number field', async ({
    browser,
  }) => {
    test.setTimeout(90_000);
    const coach = { username: 'e2e-members-number-coach', password: 'northtown-number-coach' };
    const student = 'e2e-members-numbered';
    const number = '40417';
    const row = (page: Page, who: string) => page.locator('.user-row', { hasText: who });

    const adminContext = await browser.newContext({ storageState: membersAdminStateFile });
    const admin = await adminContext.newPage();
    try {
      await gotoSettled(admin, '/admin/accounts');
      for (const [username, role] of [
        [coach.username, 'Coach'],
        [student, 'Student'],
      ] as const) {
        await submitForm(
          admin,
          [
            ['#new-user-username', username],
            ['#new-user-display-name', username],
            ['#new-user-role', { option: role }],
          ],
          '.create-user-submit',
        );
        await expect(admin.locator('#user-admin-summary')).toContainText(`Account created for '${username}'`);
      }
      const claim = ((await admin.locator('.claim-link').textContent()) ?? '').match(/\/claim\/[0-9a-f]{64}/)?.[0] ?? '';
      // The link on screen is the student's, minted last; the coach needs one.
      await clickSettled(admin, row(admin, coach.username).getByRole('button', { name: `New claim link for ${coach.username}` }));
      await expect(admin.locator('#user-admin-summary')).toContainText(`New claim link for '${coach.username}'`);
      const coachClaim =
        ((await admin.locator('.claim-link').textContent()) ?? '').match(/\/claim\/[0-9a-f]{64}/)?.[0] ?? '';
      expect(coachClaim, 'no claim link shown for the coach').toMatch(/\/claim\/[0-9a-f]{64}/);
      expect(coachClaim).not.toBe(claim);
      await clickSettled(
        admin,
        row(admin, coach.username).getByRole('button', { name: `Allow attendance editing for ${coach.username}` }),
      );
      await expect(admin.locator('#user-admin-summary')).toContainText(`'${coach.username}' can now edit attendance.`);

      // The admin holds no grant of their own: no number field on any row.
      await expect(row(admin, student)).toBeVisible();
      await expect(admin.locator('.attendance-number')).toHaveCount(0);

      const coachContext = await browser.newContext();
      try {
        const coachPage = await coachContext.newPage();
        await claimAccount(coachPage, coachClaim, coach.password);
        await gotoSettled(coachPage, '/members');
        await submitForm(
          coachPage,
          [
            ['#signin-username', coach.username],
            ['#signin-password', coach.password],
          ],
          '.button-primary',
        );
        await expect(coachPage.getByRole('link', { name: 'Manage accounts' })).toBeVisible();
        await gotoSettled(coachPage, '/admin/accounts');
        await expect(coachPage.locator('.user-admin')).toBeVisible();
        // On the student's row, and on no other kind of row.
        await expect(row(coachPage, student).locator('input.attendance-number')).toHaveValue('');
        await expect(row(coachPage, coach.username).locator('.attendance-number')).toHaveCount(0);

        const unscripted = await browser.newContext({
          javaScriptEnabled: false,
          storageState: await coachContext.storageState(),
        });
        markUnscripted(unscripted);
        try {
          const page = await unscripted.newPage();
          await gotoSettled(page, '/admin/accounts');
          const fieldId = await row(page, student).locator('input.attendance-number').getAttribute('id');
          expect(fieldId).toMatch(/^attendance-number-\d+$/);
          await setForm(page, [[`#${fieldId}`, number]]);
          await clickSettled(
            page,
            row(page, student).getByRole('button', { name: `Save attendance number for ${student}` }),
          );
          await expect(page.locator('#user-admin-summary')).toContainText(
            `'${student}' now has attendance number ${number}.`,
          );
          await expect(row(page, student).locator('input.attendance-number')).toHaveValue(number);
        } finally {
          await unscripted.close();
        }

        // It stuck: the coach's own scripted tab, reloaded, shows it.
        await gotoSettled(coachPage, '/admin/accounts');
        await expect(row(coachPage, student).locator('input.attendance-number')).toHaveValue(number);
      } finally {
        await coachContext.close();
      }
    } finally {
      // Both accounts go, whatever happened above; the student's number and
      // roster rows go with the student (attendance_db::purge_user).
      await gotoSettled(admin, '/admin/accounts');
      for (const username of [student, coach.username]) {
        if ((await row(admin, username).count()) > 0) {
          await clickSettled(admin, row(admin, username).getByRole('button', { name: `Delete ${username}` }));
          await expect(admin.locator('#user-admin-summary')).toContainText(`Deleted the account '${username}'`);
        }
      }
      await adminContext.close();
    }
  });

  // The rest of a row's buttons, without JavaScript. The panel is one form
  // holding the create form's required Username, so a row button without
  // formnovalidate was a post the browser refused: the press did nothing. New
  // claim link stands in for Change role and Delete, which carry the same
  // attribute (pinned for all of them in test_user_admin_widget.cpp).
  test('a row button on the accounts list works with JavaScript disabled', async ({ browser }) => {
    test.setTimeout(60_000);
    const member = 'e2e-members-nojs-row';
    const row = (page: Page) => page.locator('.user-row', { hasText: member });

    const adminContext = await browser.newContext({ storageState: membersAdminStateFile });
    const admin = await adminContext.newPage();
    try {
      await gotoSettled(admin, '/admin/accounts');
      await submitForm(
        admin,
        [
          ['#new-user-username', member],
          ['#new-user-display-name', member],
          ['#new-user-role', { option: 'Mentor' }],
        ],
        '.create-user-submit',
      );
      await expect(admin.locator('#user-admin-summary')).toContainText(`Account created for '${member}'`);

      const unscripted = await browser.newContext({ javaScriptEnabled: false, storageState: membersAdminStateFile });
      markUnscripted(unscripted);
      try {
        const page = await unscripted.newPage();
        await gotoSettled(page, '/admin/accounts');
        await expect(page.locator('.claim-link')).toHaveCount(0);
        await clickSettled(page, row(page).getByRole('button', { name: `New claim link for ${member}` }));
        await expect(page.locator('#user-admin-summary')).toContainText(`New claim link for '${member}'`);
        await expect(page.locator('.claim-link')).toContainText(/\/claim\/[0-9a-f]{64}/);
      } finally {
        await unscripted.close();
      }
    } finally {
      await gotoSettled(admin, '/admin/accounts');
      if ((await row(admin).count()) > 0) {
        await clickSettled(admin, row(admin).getByRole('button', { name: `Delete ${member}` }));
        await expect(admin.locator('#user-admin-summary')).toContainText(`Deleted the account '${member}'`);
      }
      await adminContext.close();
    }
  });

  // Session fixation: a Wt session id obtained before sign-in must not carry
  // the member's identity after it. northtown_app's on_signed_in calls
  // changeSessionId(), and the only place the id is observable from outside
  // is the ?wtd= every scripted request carries. Unit tests cannot cover
  // this: WebSession::generateNewSessionId() is a no-op until the page has
  // rendered, which a WTestEnvironment never does.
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
      '.button-primary',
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
      '.button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();

    // Unlike the tier-2 renderers in known-issues.md, this state can exist in
    // CI: test accounts are not real people. So it gets scanned for real.
    await scanBothSchemes(page, 'the signed-in states pass axe with no exclusions');

    // The accounts list is /admin/accounts now, reached from My account.
    await clickSettled(page, page.getByRole('link', { name: 'Manage accounts' }));
    await expect(page).toHaveURL(/\/admin\/accounts$/);
    await expect(page.locator('.user-admin')).toBeVisible();
    await scanBothSchemes(page, 'the signed-in states pass axe with no exclusions — /admin/accounts');

    // ...and again with a claim link and its QR on screen, which is a state no
    // other scan in this suite reaches. The accounts panel renders on every
    // visit; the claim link and the QR beside it appear only after a mint, so
    // a scan of the panel as loaded above says nothing at all about them —
    // exactly the "a scan of an empty table proves close to nothing" trap
    // admin.spec.ts already records against its own route sweep.
    //
    // Minted on THIS admin's own row, named explicitly rather than taken with
    // .first(). Re-issuing replaces any live link for the account it names,
    // specs run in parallel workers against one shared server, and other specs
    // hold single-use links of their own — so the only safe row to press is
    // the one whose link this file already spent in the claim test above.
    // Minting touches no password, so the session and credentials survive it.
    // clickSettled, not a bare .click(): this button sits in the tree Wt is
    // still swapping in after the submitForm above, which is the exact race
    // this file's header records being measured under load. A lost click here
    // means .claim-link never appears and the QR's only e2e coverage goes red
    // — and this group runs with retries: 0, so that is a hard failure rather
    // than a retry.
    await clickSettled(
      page,
      page.locator('.user-row', { hasText: adminCredentials.username }).locator('.new-claim-link'),
    );
    await expect(page.locator('.claim-link')).toBeVisible();

    // The QR is an inline <svg> with role="img" and an accessible name, and
    // the link text it duplicates comes first in the DOM. Asserted here as
    // well as scanned: axe reports nothing about an element that is not on the
    // page, so "no violations" alone would pass just as happily over a QR that
    // failed to render at all.
    const qr = page.locator('#claim-qr svg');
    await expect(qr).toHaveAttribute('role', 'img');
    await expect(qr).toHaveAttribute('aria-label', 'QR code for this claim link');

    await scanBothSchemes(page, 'the signed-in states pass axe with no exclusions — with a claim link and its QR');
  });

  // The gate that matters, and the only one in the project that is not our
  // own reading of ISO 18004 checking itself. The known-answer vectors, the
  // per-rule mask-penalty mutations and the widget test that compares the
  // rendered markup against qr::svg_for's own output all share one premise:
  // that we read the specification correctly. Every one of them would still
  // pass if we had not. This test hands the pixels a real browser painted to
  // a decoder that never saw src/qr/, and asks it what the code says.
  //
  // The chain is deliberately end-to-end and shares nothing with the
  // encoder: Chrome rasterises the inline <svg> (an element screenshot),
  // pngjs turns those PNG bytes into raw RGBA, and jsQR reads them. Building
  // the pixel grid ourselves from the <rect> elements would have been less
  // code and would have proved much less — it would re-use our own idea of
  // what the SVG means, which is the thing under test. jsQR and pngjs are
  // devDependencies of e2e/ only; nothing decodes in the page, so the site's
  // CSP is untouched and no decoder ships.
  test('the rendered QR decodes, through a decoder that never read our encoder', async ({
    page,
  }) => {
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      '.button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();
    await gotoSettled(page, '/admin/accounts');

    // The admin's own row, named rather than taken with .first(), and
    // clickSettled rather than a bare click — for the two reasons the axe
    // test above spells out: other specs hold single-use links of their own,
    // and this group runs with retries: 0.
    await clickSettled(
      page,
      page.locator('.user-row', { hasText: adminCredentials.username }).locator('.new-claim-link'),
    );
    await expect(page.locator('.claim-link')).toBeVisible();

    // Lifted out of the visible sentence, not rebuilt here from the token.
    // That makes this an assertion about the two things that must agree —
    // what a coach reads off the screen and what a phone scans off it —
    // rather than two restatements of one constant in this file.
    const linkText = (await page.locator('.claim-link').innerText()).trim();
    const shown = linkText.match(/https?:\/\/\S+\/claim\/[0-9a-f]{64}/);
    expect(shown, `no claim URL in the link text: ${JSON.stringify(linkText)}`).not.toBeNull();
    const claimUrl = shown![0];

    const qr = page.locator('#claim-qr svg');
    await expect(qr).toBeVisible();
    const painted = await qr.screenshot();

    const decoded = decodeQrPng(painted);
    // "expected X, got null" is not enough to debug an encoder: a decode
    // that returns the WRONG string and a decode that finds no code at all
    // are different bugs, in different stages, and the message has to say
    // which happened.
    expect(
      decoded,
      `QR round-trip failed. Expected ${JSON.stringify(claimUrl)}; jsQR returned ` +
        (decoded === null ? 'no code found' : JSON.stringify(decoded)),
    ).toBe(claimUrl);

    // ...and the same code under a dark scheme. The QR is literal black on
    // white in BOTH themes (src/qr/svg.cpp's fill attributes, and nothing in
    // the stylesheet may override them): a dark palette inherited onto it
    // would invert the code, and many scanners reject an inverted code.
    //
    // In this test rather than one of its own because e2e-admin is near the
    // per-username sign-in limiter's cap of ten for this file, and a test of
    // its own would need one more sign-in. The switch is the device scheme
    // changing with the page open, which Auto follows without a reload
    // (theme-auto.spec.ts), so the minted link is still on screen.
    //
    // Checked by what the browser computes for every rect — the attributes
    // alone would still read #000/#fff under a CSS fill rule that repaints
    // them — and then by decoding what is actually painted.
    await page.emulateMedia({ colorScheme: 'dark' });
    await expect
      .poll(() => page.evaluate(() => getComputedStyle(document.documentElement).colorScheme))
      .toBe('dark');
    const fills = await qr.evaluate((svg) => {
      const rects = Array.from(svg.querySelectorAll('rect'));
      return {
        ground: getComputedStyle(rects[0]).fill,
        modules: [...new Set(rects.slice(1).map((r) => getComputedStyle(r).fill))],
        count: rects.length,
      };
    });
    expect(fills.count, JSON.stringify(fills)).toBeGreaterThan(1);
    expect(fills.ground, JSON.stringify(fills)).toBe('rgb(255, 255, 255)');
    expect(fills.modules, JSON.stringify(fills)).toEqual(['rgb(0, 0, 0)']);
    expect(decodeQrPng(await qr.screenshot()), 'the QR does not decode under dark').toBe(claimUrl);
  });

  test('the session survives a reload and ends at sign-out', async ({ page }) => {
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', adminCredentials.username],
        ['#signin-password', adminCredentials.password],
      ],
      '.button-primary',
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
      '.button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();

    await expect(page.locator('#notification-toggle')).toBeVisible();
    await expect(memberArea(page).getByRole('link', { name: 'Tasks', exact: true })).toBeVisible();
    await expect(memberArea(page).getByRole('link', { name: 'Admin', exact: true })).toBeVisible();
    await expect(page.locator('#notification-toggle')).toHaveAccessibleName(
      /^(No unread notifications|Notifications: (\d+ unread|\d+ new contact messages?|\d+ unread, \d+ new contact messages?))$/,
    );

    await clickSettled(page, page.getByRole('button', { name: 'Sign out' }));
    await expect(page.locator('#signin-username')).toBeVisible();
    // Genuinely gone, on the SAME page, with no reload in between.
    await expect(page.locator('#notification-toggle')).toHaveCount(0);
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
      '.button-primary',
    );
    await expect(page.getByRole('link', { name: 'Manage accounts' })).toBeVisible();
    await gotoSettled(page, '/admin/accounts');
    await expect(page.locator('.user-admin')).toBeVisible();

    await submitForm(
      page,
      [
        ['#new-user-username', memberStudentCredentials.username],
        ['#new-user-display-name', memberStudentCredentials.username],
        ['#new-user-role', { option: 'Student' }],
      ],
      '.create-user-submit',
    );
    // The action's own on-screen result, before anything else happens: see
    // docs/known-issues.md on a click followed by a navigation.
    await expect(page.locator('#user-admin-summary')).toContainText(
      `Account created for '${memberStudentCredentials.username}'`,
    );
    const link = page.locator('.claim-link');
    await expect(link).toBeVisible();
    const studentClaim = ((await link.textContent()) ?? '').match(/\/claim\/[0-9a-f]{64}/)?.[0] ?? '';
    expect(studentClaim, 'no claim link shown for the student').toMatch(/\/claim\/[0-9a-f]{64}/);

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
      '.button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();
    await expect(page.locator('.user-admin')).toHaveCount(0);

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
      '.button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();

    await expect(memberArea(page).getByRole('link', { name: 'Tasks', exact: true })).toBeVisible();
    await expect(memberArea(page).getByRole('link', { name: 'Admin', exact: true })).toHaveCount(0);
    await expect(page.locator('#notification-toggle')).toBeVisible();

    // No Manage accounts, and the screen it would open is the site's 404.
    await expect(page.getByRole('link', { name: 'Manage accounts' })).toHaveCount(0);
    await gotoSettled(page, '/admin/accounts');
    await expect(page).toHaveTitle('Page not found | Northtown Robotics');
    await expect(page.locator('.user-admin')).toHaveCount(0);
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
      '.button-primary',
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
    await expect(page.locator('.display-preferences [role="status"]')).toHaveText('Saved.');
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
        '.button-primary',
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
      await expect(plain.locator('.display-preferences [role="status"]')).toHaveText('Saved.');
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
      '.button-primary',
    );
    const box = page.locator('#task-pref-watch-on-create');
    const status = page.locator('.task-preferences [role="status"]');
    await expect(box).toBeChecked();
    await clickSettled(page, box);
    await expect(status).toHaveText('Saved.');
    await waitForDomQuiet(page);
    await reloadSettled(page);
    await expect(box).not.toBeChecked();

    // Put back, the same way.
    await clickSettled(page, box);
    await expect(status).toHaveText('Saved.');
    await waitForDomQuiet(page);
    await reloadSettled(page);
    await expect(box).toBeChecked();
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
        '.button-primary',
      );
      const box = plain.locator('#task-pref-watch-on-assign');
      const status = plain.locator('.task-preferences [role="status"]');
      await expect(plain.locator('#task-prefs-save')).toBeVisible();
      await expect(box).toBeChecked();

      await submitForm(plain, [['#task-pref-watch-on-assign', { checked: false }]], '#task-prefs-save');
      await expect(status).toHaveText('Saved.');
      await reloadSettled(plain);
      await expect(box).not.toBeChecked();

      // And back.
      await submitForm(plain, [['#task-pref-watch-on-assign', { checked: true }]], '#task-prefs-save');
      await expect(status).toHaveText('Saved.');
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
      '.button-primary',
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
      '.button-primary',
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
      '.button-primary',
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
