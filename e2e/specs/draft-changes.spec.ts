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

      // The ways in: the banner, the drafts list and Publish's question.
      await gotoSettled(page, `/admin/pages/${slug}`);
      await scripted(page);
      await expect(page.locator('#draft-changes-link')).toHaveAttribute('href', new RegExp(`/admin/pages/${slug}/changes/draft$`));
      await expect(page.locator('#draft-changes-link')).toHaveText('See changes');
      await clickSettled(page, '#publish-page');
      const see = page.locator('#publish-see-changes');
      await expect(see).toHaveAttribute('href', new RegExp(`/admin/pages/${slug}/changes$`));
      await expect(see).toHaveAttribute('target', '_blank');
      await expect(see).toContainText('See all changes');
      await clickSettled(page, 'dialog#editor-dialog[open] #confirm-keep');
      await gotoSettled(page, '/admin/worklists/drafts');
      const listed = page.locator('a[id^="draft-changes-page-"][href$="/admin/pages/' + slug + '/changes/draft"]');
      await expect(listed).toHaveCount(1);
      await expect(listed).toContainText('Changes');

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
      await expect(folded.locator('summary')).toHaveText('1 section unchanged — Show', { useInnerText: true });
      await expect(folded).toHaveJSProperty('open', false);
      await folded.locator('summary').click();
      await expect(folded).toHaveJSProperty('open', true);
      // Open, its last word says what pressing it again does.
      await expect(folded.locator('summary')).toHaveText('1 section unchanged — Hide', { useInnerText: true });
      await expect(folded.locator('.changes-unchanged-section')).toContainText('These words stay as they are.');

      // A centered column, like the site's form pages: at 1280 the heading and
      // the boxes share one column centered in the window; at 390 both keep
      // the page's gutters.
      for (const width of [1280, 390]) {
        await page.setViewportSize({ width, height: 900 });
        const [title, box] = [await page.locator('#changes-heading').boundingBox(), await section.boundingBox()];
        expect(title && box).toBeTruthy();
        if (width === 1280) {
          expect(Math.abs(box!.x + box!.width / 2 - width / 2)).toBeLessThanOrEqual(8);
          expect(Math.abs(title!.x - box!.x)).toBeLessThanOrEqual(1);
          const back = await page.locator('#changes-back').boundingBox();
          expect(Math.abs(back!.x - box!.x)).toBeLessThanOrEqual(1);
        }
        expect(box!.x).toBeGreaterThanOrEqual(16);
        expect(width - (box!.x + box!.width)).toBeGreaterThanOrEqual(16);
        expect(title!.x).toBeGreaterThanOrEqual(16);
      }
      await page.setViewportSize({ width: 1280, height: 720 });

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

  // Albums and images as cards (mockup A): in this coach's own working copy
  // of the seeded Guido robot (whose gallery of five nothing else edits, and
  // a working copy is private), the fifth photo removed and e2e-gallery.tall
  // added in its place, so /changes draws a Replaced card. That image is in a
  // published album already, so a working copy using it changes no spec's
  // Unused list (fixture.svg's, say).
  test('an album change is a card, and a Replaced photo opens full screen', async ({ browser }) => {
    test.setTimeout(120_000);
    const { context, page } = await asCoach(browser);
    let editor = '';
    try {
      await gotoSettled(page, '/admin/robots');
      const href = await page.locator('main a', { hasText: /^Guido$/ }).getAttribute('href');
      expect(href, 'no Guido on /admin/robots').toBeTruthy();
      editor = new URL(href!, page.url()).pathname;
      await gotoSettled(page, editor);
      await scripted(page);
      const photos = page.locator('#robot-gallery-album-photos');
      await expect(photos.locator('ul.album-grid > li > button')).toHaveCount(5);
      await clickSettled(page, photos.locator('ul.album-grid > li > button').nth(4));
      await expect(page.locator('dialog#album-photo-dialog[open]')).toBeVisible();
      await clickSettled(page, '#album-photo-remove');
      await clickSettled(page, '#album-remove-action');
      await expect(page.locator('dialog#album-photo-dialog[open]')).toHaveCount(0);
      await clickSettled(page, '#robot-gallery-album-add');
      const picker = page.locator('dialog#picker-dialog[open]');
      await expect(picker).toBeVisible();
      await clickSettled(page, picker.locator('.picker-grid > li > button', { hasText: 'e2e-gallery.tall' }));
      await clickSettled(page, picker.getByRole('button', { name: 'Use e2e-gallery.tall' }));
      await page.locator('#placement-alt').fill('The drive base in its place');
      await clickSettled(page, '#placement-done');
      await expect(picker).toHaveCount(0);
      await expect(page.locator('#editor-bar-status')).toHaveText('All changes saved');

      await gotoSettled(page, `${editor}/changes`);
      await scripted(page);
      const album = page.locator('.changes-album');
      await expect(album.locator('.changes-album-header')).toHaveText('Gallery — 1 change, 4 unchanged');
      const card = album.locator('li.changes-photo-replaced');
      await expect(card).toHaveCount(1);
      await expect(card.locator('.changes-card-title')).toHaveText('Photo 5 of 5');
      await expect(card.locator('.changes-tag')).toHaveText('Replaced');
      await expect(card.locator('.changes-side img')).toHaveCount(2);
      await expect(card.locator('.changes-side').nth(1).locator('img')).toHaveAttribute('src', /e2e-gallery-tall/);
      // Each picture described by its own side's words.
      await expect(card.locator('.changes-side').nth(1).locator('img')).toHaveAttribute('alt', 'The drive base in its place');
      await expect(card.locator('.changes-side').nth(0).locator('img')).not.toHaveAttribute('alt', '');
      // The alt text, word by word against the photo it replaces.
      const alt = card.locator('[id$="-alt-text"] .changes-text');
      await expect(alt).toContainText('added: ');
      await expect(alt.locator('u').last()).toContainText('in its place');
      // The whole album as it will be: five tiles, the last outlined and
      // labelled Replaced.
      const tiles = album.locator('.changes-strip-region[role="region"] li.changes-strip-tile');
      await expect(tiles).toHaveCount(5);
      await expect(tiles.nth(4)).toHaveAttribute('data-change', 'replaced');
      await expect(tiles.nth(4)).toContainText('Replaced');
      await expect(album.locator('[data-change]')).toHaveCount(1);

      // The draft's picture, full screen; Before shows the one on the site;
      // Escape closes.
      await clickSettled(page, card.locator('.changes-side').nth(1).locator('a.changes-picture'));
      const viewer = page.locator('dialog#changes-photo-dialog[open]');
      await expect(viewer).toBeVisible();
      await expect(viewer.locator('#changes-photo-dialog-title')).toHaveText('Photo 5 of 5');
      await expect(page.locator('#changes-photo-second')).toHaveAttribute('aria-pressed', 'true');
      await expect(viewer.locator('img.changes-viewer-picture')).toHaveAttribute('src', /e2e-gallery-tall/);
      await expect(viewer.locator('img.changes-viewer-picture')).toHaveAttribute('alt', 'The drive base in its place');
      await clickSettled(page, '#changes-photo-first');
      await expect(page.locator('#changes-photo-first')).toHaveAttribute('aria-pressed', 'true');
      await expect(viewer.locator('img.changes-viewer-picture')).not.toHaveAttribute('src', /e2e-gallery-tall/);
      await expect(viewer.locator('.changes-viewer-caption')).toHaveText('On the site');
      await page.keyboard.press('Escape');
      await expect(page.locator('dialog#changes-photo-dialog[open]')).toHaveCount(0);

      // At a phone's width the two pictures stay side by side, and the
      // album scrolls inside its own region, never the page.
      const phone = await asCoach(browser, { viewport: { width: 390, height: 844 } });
      try {
        await gotoSettled(phone.page, `${editor}/changes`);
        const sides = phone.page.locator('li.changes-photo-replaced .changes-side');
        await expect(sides).toHaveCount(2);
        const [left, right] = [await sides.nth(0).boundingBox(), await sides.nth(1).boundingBox()];
        expect(left && right).toBeTruthy();
        expect(Math.abs(left!.y - right!.y)).toBeLessThan(2);
        expect(right!.x).toBeGreaterThan(left!.x + left!.width - 1);
        const region = phone.page.locator('.changes-strip-region');
        const overflow = await region.evaluate((el) => el.scrollWidth - el.clientWidth);
        expect(overflow).toBeGreaterThan(0);
        const sideways = await phone.page.evaluate(
          () => document.documentElement.scrollWidth - document.documentElement.clientWidth,
        );
        expect(sideways).toBeLessThanOrEqual(0);
      } finally {
        await phone.context.close();
      }
    } finally {
      try {
        if (editor !== '') {
          await gotoSettled(page, editor);
          await scripted(page);
          if (await page.locator('#discard-mine').isVisible()) {
            await clickSettled(page, '#discard-mine');
            await clickSettled(page, '#discard-mine-confirm');
            await expect(page.locator('#discard-mine')).toBeHidden();
          }
        }
      } finally {
        await context.close();
      }
    }
  });
});
