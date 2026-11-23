import { test, expect } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';
import { readFileSync } from 'node:fs';
import jsQR from 'jsqr';
import { PNG } from 'pngjs';

import { adminCredentials, claimLinkFile } from '../playwright.config';
import {
  clickSettled,
  gotoSettled,
  markUnscripted,
  reloadSettled,
  submitForm,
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
    const results = await new AxeBuilder({ page }).analyze();
    expect(results.violations).toEqual([]);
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
    const results = await new AxeBuilder({ page }).analyze();
    expect(results.violations).toEqual([]);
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
    const done = await new AxeBuilder({ page }).analyze();
    expect(done.violations).toEqual([]);

    // Single use: the same link is now spent.
    await gotoSettled(page, claimPath);
    await expect(page.locator('main')).toContainText('no longer valid');
  });

  test('signing in shows the account panel, and the admin list for an admin', async ({ page }) => {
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
    await expect(page.locator('.signin-methods')).toBeVisible();
    // The admin holds manage_users, so the accounts panel is present.
    await expect(page.locator('.user-admin')).toBeVisible();
    await expect(page.locator('#signin-username')).toHaveCount(0);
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
    const results = await new AxeBuilder({ page }).analyze();
    expect(results.violations).toEqual([]);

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

    const minted = await new AxeBuilder({ page }).analyze();
    expect(minted.violations).toEqual([]);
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

  // admin holds use_task_board (role.hpp's capabilities_for), so a SESSION
  // signed in as admin builds a real notification_badge in the header, the
  // same as any coach or student would get. The bug this pins: the badge
  // used to be built once and never re-checked, so it survived sign-out
  // entirely -- still showing this account's count, its panel still
  // openable and still naming its watched task titles -- for whoever used
  // the browser next on a shared machine. Sign-out does not change the
  // internal path (the visitor stays on /members), so this specifically
  // exercises the IMMEDIATE half of the fix (northtown_app's sign-out
  // callback), not the next-navigation refresh, which a reload would also
  // happen to cover.
  //
  // The reload after signing in is deliberate and load-bearing, not
  // incidental: notification_badge is built once, in northtown_app's
  // CONSTRUCTOR, gated on whatever session cookie that request already
  // carried. Signing in through this form is an AJAX submit on the SAME
  // WApplication instance that was constructed signed-out -- it sets the
  // cookie and updates the session in place, but never re-runs the
  // constructor, so no badge exists yet to show. Confirmed directly:
  // asserting the badge's presence right after submitForm(), with no
  // reload, failed with "element(s) not found" -- the accepted, cosmetic
  // gap set_authorized's own header comment describes ("signing in
  // mid-session gets no badge until reload"), not the bug this test is
  // for. Reloading here is what makes a badge exist in the first place, so
  // the sign-out click below can prove it disappears immediately rather
  // than merely never having existed.
  test('the notification badge disappears immediately at sign-out, without a reload', async ({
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

    await reloadSettled(page);
    await expect(page.locator('.account-panel')).toBeVisible();
    await expect(page.locator('#notification-toggle')).toBeVisible();

    await clickSettled(page, page.getByRole('button', { name: 'Sign out' }));

    await expect(page.locator('#signin-username')).toBeVisible();
    // Not merely absent from the accessible tree — genuinely gone, on the
    // SAME page, with no reload in between.
    await expect(page.locator('#notification-toggle')).toBeHidden();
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
