import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  draftChangesAdminClaimLinkFile,
  draftChangesAdminCredentials,
  draftChangesAdminStateFile,
  draftChangesStateFile,
} from '../playwright.config';
import { CLAIM_LINK } from '../accounts';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import { openSection, sectionIds } from '../sections';
import { clickSettled, gotoSettled, setForm, submitForm, waitForDomQuiet } from '../wt-helpers';
import { expectToast, expectToastContaining } from '../toasts';

// The changes view (draft changes and review spec, "Text: inline, word by
// word"): a coach publishes a page of two sections, edits one word of one
// section's body, submits, and opens /changes/draft: the old word struck
// through, the new one underlined, each with its hidden "removed:" /
// "added:", and the untouched section folded to one line. At a phone's width
// the view never scrolls sideways.
//
// The page is one this spec makes and deletes. Serial, retries 0: the first
// test spends this file's own single-use claim link.
test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-draft-changes-secret';
const members = freshMembers({ prefix: 'e2e-dchg-', adminStateFile: draftChangesAdminStateFile, password: PASSWORD });

type Account = { username: string; password: string };

async function signIn(page: Page, who: Account) {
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

async function asCoach(
  browser: Browser,
  options: { viewport?: { width: number; height: number } } = {},
): Promise<{ context: BrowserContext; page: Page }> {
  const context = await browser.newContext({ storageState: draftChangesStateFile('coach'), ...options });
  return { context, page: await context.newPage() };
}

async function scripted(page: Page) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
}

async function deletePageAt(page: Page, slug: string) {
  await gotoSettled(page, `/admin/pages/${slug}`);
  if ((await page.locator('#delete-page').count()) === 0) return;
  await clickSettled(page, '#delete-page');
  await clickSettled(page, '#delete-page-confirm');
  await page.waitForURL(/\/admin\/pages(\?|$)/);
  await waitForDomQuiet(page);
}

test.describe('The changes view', () => {
  const stamp = Date.now().toString(36);
  const slug = `e2e-changes-${stamp}`;
  let created = '';

  test.afterAll(async ({ browser }) => {
    test.setTimeout(60_000 + members.count() * 8_000);
    // The page, under its generated slug if it never got its own.
    const coach = await asCoach(browser).catch(() => null);
    if (coach !== null) {
      try {
        if (created !== '') await deletePageAt(coach.page, created);
        await deletePageAt(coach.page, slug);
      } finally {
        await coach.context.close();
      }
    }
    await members.deleteAll(browser);
  });

  test('the draft-changes admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(draftChangesAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, draftChangesAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, draftChangesAdminCredentials);
    await page.context().storageState({ path: draftChangesAdminStateFile });
  });

  test('a coach is made and signed in once', async ({ browser }) => {
    test.setTimeout(90_000);
    const coach = await members.create(browser, 'coach', 'Coach');
    const context = await newContext(browser);
    try {
      const page = await context.newPage();
      await signIn(page, coach);
      await context.storageState({ path: draftChangesStateFile('coach') });
    } finally {
      await context.close();
    }
  });

  test('one word changed is struck and added inline, and the untouched section is folded', async ({ browser }) => {
    test.setTimeout(120_000);
    const { context, page } = await asCoach(browser);
    try {
      // A live page with two text sections.
      await gotoSettled(page, '/admin/pages');
      await clickSettled(page, '#new-page');
      await page.waitForURL(/\/admin\/pages\/new-page[^/]*$/);
      created = new URL(page.url()).pathname.split('/').pop()!;
      await gotoSettled(page, `/admin/pages/${created}`);
      await clickSettled(page, '#add-section');
      await expect(page.locator('#section-new-1-type')).toBeAttached();
      await clickSettled(page, '#add-section');
      await expect(page.locator('#section-new-2-type')).toBeAttached();
      await gotoSettled(page, `/admin/pages/${created}`);
      await scripted(page);
      await openSection(page, 'section-new-1');
      await openSection(page, 'section-new-2');
      await setForm(page, [
        ['#page-slug', slug],
        ['#page-title', `Changes ${stamp}`],
        ['#page-nav-label', `Changes ${stamp}`],
        ['#section-new-1-type', { option: 'Text' }],
        ['#section-new-2-type', { option: 'Text' }],
        ['#section-new-1-heading', 'Kept'],
        ['#section-new-1-body', 'These words stay as they are.'],
        ['#section-new-2-heading', 'Our season'],
        ['#section-new-2-body', 'We placed fourth at the regional.'],
      ]);
      await clickSettled(page, '#save-draft');
      await expectToast(page, 'Submitted for review.');
      await clickSettled(page, '#publish-page');
      await clickSettled(page, '#publish-confirm');
      await expectToastContaining(page, 'Published.');
      created = '';

      // One word of the second section's body, submitted.
      await gotoSettled(page, `/admin/pages/${slug}`);
      await scripted(page);
      const ids = await sectionIds(page);
      expect(ids).toHaveLength(2);
      await openSection(page, ids[1]);
      await setForm(page, [[`#${ids[1]}-body`, 'We placed third at the regional.']]);
      await clickSettled(page, '#save-draft');
      await expectToast(page, 'Submitted for review.');

      await gotoSettled(page, `/admin/pages/${slug}/changes/draft`);
      await expect(page.locator('h1#changes-heading')).toHaveText('Changes in the draft');
      const section = page.locator('.changes-section');
      await expect(section).toHaveCount(1);
      await expect(section.locator('.changes-box-title')).toHaveText('Section 2 · Text · “Our season”');
      await expect(section.locator('.changes-tag')).toHaveText('Changed');
      await expect(section.locator('.changes-field-label')).toHaveText('Body');
      await expect(section.locator('.changes-text s')).toHaveText('fourth');
      await expect(section.locator('.changes-text u')).toHaveText('third');
      await expect(section.locator('.changes-text')).toContainText('removed: fourth');
      await expect(section.locator('.changes-text')).toContainText('added: third');
      // The anchor of the change, for a review comment's link.
      await expect(section.locator('.changes-field')).toHaveId(`change-${ids[1]}-body`);

      // The untouched section, folded before it, opens to show it as it is.
      const folded = page.locator('#changes-unchanged-1 details');
      await expect(folded.locator('summary')).toHaveText('1 section unchanged — Show');
      await expect(folded).toHaveJSProperty('open', false);
      await folded.locator('summary').click();
      await expect(folded).toHaveJSProperty('open', true);
      await expect(folded.locator('.changes-unchanged-section')).toContainText('These words stay as they are.');

      // A tail under /changes the view does not answer is the ordinary 404,
      // for a coach too.
      await gotoSettled(page, `/admin/pages/${slug}/changes/x`);
      await expect(page.locator('main h1')).toHaveText('Page not found');
      // So is a submission the page has not had: this coach's draft was a
      // coach's Submit, and the page has had at most a couple, never 99.
      await gotoSettled(page, `/admin/pages/${slug}/changes/submission/99`);
      await expect(page.locator('main h1')).toHaveText('Page not found');
    } finally {
      await context.close();
    }
  });

  test('at a phone’s width the view never scrolls sideways', async ({ browser }) => {
    const { context, page } = await asCoach(browser, { viewport: { width: 390, height: 844 } });
    try {
      await gotoSettled(page, `/admin/pages/${slug}/changes/draft`);
      await expect(page.locator('.changes-section')).toHaveCount(1);
      const sideways = await page.evaluate(
        () => document.documentElement.scrollWidth - document.documentElement.clientWidth,
      );
      expect(sideways).toBeLessThanOrEqual(0);
    } finally {
      await context.close();
    }
  });
});
