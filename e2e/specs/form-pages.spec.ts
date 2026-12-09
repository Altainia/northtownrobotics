import { test, expect, type Page } from '@playwright/test';

import { createAccount, deleteAccountIfPresent } from '../accounts';
import { claimAccount } from '../claim-flow';
import {
  formPagesAdminClaimLinkFile,
  formPagesAdminCredentials,
  formPagesAdminStateFile,
} from '../playwright.config';
import { readFileSync } from 'node:fs';
import { gotoSettled, submitForm } from '../wt-helpers';

// The claim page, the verify page and signed-out /members are form pages:
// the heading keeps the page's left edge, and the form column is centered
// below it with side gutters (spec 2026-12-08-test-drive-feedback, section 1).

const USERNAME = 'e2e-formpage-claim';

async function claimLink(browser: import('@playwright/test').Browser): Promise<string> {
  const context = await browser.newContext({ storageState: formPagesAdminStateFile });
  try {
    const admin = await context.newPage();
    await deleteAccountIfPresent(admin, USERNAME);
    return await createAccount(admin, USERNAME, USERNAME, 'Student');
  } finally {
    await context.close();
  }
}

// The form's own column: the first of the page's form controls' containers.
async function geometry(page: Page, column: string) {
  return page.evaluate((selector) => {
    const h = document.querySelector('main h1, h1')!;
    // The heading's text, not its box: the box may be full width with padding.
    const range = document.createRange();
    range.selectNodeContents(h);
    const heading = range.getBoundingClientRect();
    const col = document.querySelector(selector)!.getBoundingClientRect();
    return { headingLeft: heading.left, colLeft: col.left, colRight: col.right, width: window.innerWidth };
  }, column);
}

async function expectCentered(page: Page, column: string) {
  await page.setViewportSize({ width: 1280, height: 900 });
  const g = await geometry(page, column);
  expect(Math.abs((g.colLeft + g.colRight) / 2 - g.width / 2)).toBeLessThanOrEqual(8);
  expect(g.colLeft).toBeGreaterThan(g.headingLeft);

  await page.setViewportSize({ width: 390, height: 800 });
  const narrow = await geometry(page, column);
  expect(narrow.colLeft).toBeGreaterThanOrEqual(16);
  expect(narrow.width - narrow.colRight).toBeGreaterThanOrEqual(16);
  expect(narrow.headingLeft).toBeGreaterThanOrEqual(16);
}

test.describe.configure({ mode: 'serial', retries: 0 });

test.describe('form pages', () => {
  test('the admin for this file claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(formPagesAdminClaimLinkFile, 'utf8').match(/\/claim\/[0-9a-f]{64}/)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toBeTruthy();
    await claimAccount(page, claim, formPagesAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', formPagesAdminCredentials.username],
        ['#signin-password', formPagesAdminCredentials.password],
      ],
      'main .button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();
    await page.context().storageState({ path: formPagesAdminStateFile });
  });

  test.afterAll(async ({ browser }) => {
    const context = await browser.newContext({ storageState: formPagesAdminStateFile });
    try {
      await deleteAccountIfPresent(await context.newPage(), USERNAME);
    } finally {
      await context.close();
    }
  });

  test('the claim page is centered below a left heading', async ({ page, browser }) => {
    await gotoSettled(page, await claimLink(browser));
    await expect(page.locator('#claim-password')).toBeVisible();
    await expectCentered(page, '.claim-page .claim-form');
  });

  test('an invalid claim link and an invalid verify link are too', async ({ page }) => {
    await gotoSettled(page, `/claim/${'0'.repeat(64)}`);
    await expectCentered(page, '.claim-page .prose');
    await gotoSettled(page, `/verify/${'0'.repeat(64)}`);
    await expect(page.locator('.verify-page h1')).toHaveText('That link is no longer valid');
    await expectCentered(page, '.verify-page p');
  });

  test('signed-out /members is centered below a left heading', async ({ page }) => {
    await gotoSettled(page, '/members');
    await expect(page.locator('#signin-username')).toBeVisible();
    await expectCentered(page, '.section-members.form-page > div');
    // "Forgot your password?" is a section of its own, not the tail of Sign in.
    for (const width of [1280, 390]) {
      await page.setViewportSize({ width, height: 900 });
      const signIn = (await page.locator('.members-form:not(.reset-form) .button-primary').boundingBox())!;
      const heading = (await page.locator('.reset-form h2').boundingBox())!;
      expect(heading.y - (signIn.y + signIn.height)).toBeGreaterThanOrEqual(24);
    }
  });
});
