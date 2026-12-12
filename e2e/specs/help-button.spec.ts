import { test, expect, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  helpButtonAdminClaimLinkFile,
  helpButtonAdminCredentials,
  helpButtonAdminStateFile,
} from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { GALLERY_PAGE } from '../global-setup';
import { revealSection } from '../sections';
import { clickSettled, gotoSettled, submitForm } from '../wt-helpers';

// The help button (ui::add_help_button, resources/js/tooltip.js): a circled
// "?" whose bubble shows on hover and keyboard focus, is pinned by a press,
// and closes on Escape or a press elsewhere; placed inside the viewport while
// shown. /admin/accounts' "Set up" header is its first use. (Inside a popup,
// where the bubble closes before the popup, is the place fields', later.)

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;
const HELP =
  'Whether this person has used their claim link to choose a password.';

test.describe('fixture', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('an admin to read help as', async ({ page }) => {
    test.setTimeout(60_000);
    const claim = readFileSync(helpButtonAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim, 'no claim link for the help button admin').toBeTruthy();
    await claimAccount(page, claim!, helpButtonAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await gotoSettled(page, '/members');
    if (await page.locator('#signin-username').isVisible()) {
      await submitForm(
        page,
        [
          ['#signin-username', helpButtonAdminCredentials.username],
          ['#signin-password', helpButtonAdminCredentials.password],
        ],
        'main .button-primary',
      );
    }
    await expect(page.locator('.account-panel')).toBeVisible();
    await page.context().storageState({ path: helpButtonAdminStateFile });
  });
});

async function openAccounts(page: Page) {
  await gotoSettled(page, '/admin/accounts');
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  const button = page.locator('#accounts-set-up-help-button');
  await expect(button).toBeVisible();
  return { button, bubble: button.locator('.icon-tooltip') };
}

async function expectInsideViewport(page: Page, selector: string) {
  const box = await page.locator(selector).boundingBox();
  expect(box).toBeTruthy();
  const width = page.viewportSize()!.width;
  expect(box!.x).toBeGreaterThanOrEqual(0);
  expect(box!.x + box!.width).toBeLessThanOrEqual(width);
}

for (const width of [1280, 390]) {
  test.describe(`at ${width}px`, () => {
    test.use({ storageState: helpButtonAdminStateFile, viewport: { width, height: 800 } });

    test('the Set up header: its words, then the button, named and describing itself', async ({ page }) => {
      const { button, bubble } = await openAccounts(page);
      await expect(button).toHaveAccessibleName('About Set up');
      await expect(button).toHaveAccessibleDescription(HELP);
      await expect(button).toHaveAttribute('aria-expanded', 'false');
      await expect(page.locator('table.accounts-table thead [title]')).toHaveCount(0);
      await expect(bubble).toBeHidden();
      await expect(page.locator('#accounts-set-up-help-text')).toHaveText(HELP);
    });

    test('hover and keyboard focus show the bubble', async ({ page }) => {
      const { button, bubble } = await openAccounts(page);
      await button.hover();
      await expect(bubble).toBeVisible();
      await expect(bubble).toHaveText(HELP);
      await page.mouse.move(0, 0);
      await expect(bubble).toBeHidden();

      // Tab into it from the control just before it, the way a keyboard does.
      await page.locator('#accounts-search').focus();
      let reached = false;
      for (let i = 0; i < 40 && !reached; ++i) {
        await page.keyboard.press('Tab');
        reached = await button.evaluate((b) => b === document.activeElement);
      }
      expect(reached, 'Tab never reached the help button').toBe(true);
      await expect(bubble).toBeVisible();
      await expectInsideViewport(page, '#accounts-set-up-help-button .icon-tooltip');
    });

    test('a press pins it, and Escape or a press elsewhere closes it', async ({ page }) => {
      const { button, bubble } = await openAccounts(page);
      await button.click();
      await expect(button).toHaveAttribute('aria-expanded', 'true');
      await page.mouse.move(0, 0);
      await expect(bubble).toBeVisible();
      await expectInsideViewport(page, '#accounts-set-up-help-button .icon-tooltip');
      // Fixed, so the table's scroll region does not clip it.
      await expect(bubble).toHaveCSS('position', 'fixed');

      await page.keyboard.press('Escape');
      await expect(button).toHaveAttribute('aria-expanded', 'false');
      await expect(bubble).toBeHidden();

      await button.click();
      await expect(button).toHaveAttribute('aria-expanded', 'true');
      await expect(bubble).toBeVisible();
      await page.locator('h1').click();
      await expect(button).toHaveAttribute('aria-expanded', 'false');
      await expect(bubble).toBeHidden();

      // Pressed again, it closes.
      await button.click();
      await expect(button).toHaveAttribute('aria-expanded', 'true');
      await button.click();
      await expect(button).toHaveAttribute('aria-expanded', 'false');
      await page.mouse.move(0, 0);
      await expect(bubble).toBeHidden();
    });

    test('a tap pins it on a touch screen, inside the viewport', async ({ browser }) => {
      const context = await browser.newContext({
        storageState: helpButtonAdminStateFile,
        viewport: { width, height: 800 },
        hasTouch: true,
      });
      const page = await context.newPage();
      try {
        const { button, bubble } = await openAccounts(page);
        await button.tap();
        await expect(button).toHaveAttribute('aria-expanded', 'true');
        await expect(bubble).toBeVisible();
        await expectInsideViewport(page, '#accounts-set-up-help-button .icon-tooltip');
        await page.locator('h1').tap();
        await expect(button).toHaveAttribute('aria-expanded', 'false');
        await expect(bubble).toBeHidden();
      } finally {
        await context.close();
      }
    });
  });
}

test.describe('the page editor and the place fields', () => {
  test.use({ storageState: helpButtonAdminStateFile, viewport: { width: 1280, height: 900 } });

  test('Slug has its help, pinned by a press and named in its description', async ({ page }) => {
    await gotoSettled(page, '/admin/pages/frc');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const button = page.locator('#page-slug-help-button');
    await expect(button).toBeVisible();
    await expect(button).toHaveAccessibleName('About Slug');
    await expect(page.locator('#page-slug')).toHaveAccessibleDescription(/Lower-case letters, digits and hyphens/);
    await button.click();
    await expect(button).toHaveAttribute('aria-expanded', 'true');
    await expect(button.locator('.icon-tooltip')).toBeVisible();
    await expect(button.locator('.icon-tooltip')).toContainText('northtownrobotics.com/<slug>');
    await page.keyboard.press('Escape');
    await expect(button).toHaveAttribute('aria-expanded', 'false');
  });

  test('focus leaving a pinned help button closes it, so the next Escape is not swallowed', async ({ page }) => {
    await gotoSettled(page, '/admin/pages/frc');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const button = page.locator('#page-slug-help-button');
    await button.click();
    await expect(button).toHaveAttribute('aria-expanded', 'true');
    await page.keyboard.press('Tab');
    await expect(button).toHaveAttribute('aria-expanded', 'false');
  });

  test('a pinned bubble with no room above or below its button is held inside a short viewport', async ({ page }) => {
    await gotoSettled(page, `/admin/pages${GALLERY_PAGE}`);
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const tile = page.locator('ul.album-grid > li > button[data-album-key]').first();
    await revealSection(page, tile);
    await clickSettled(page, tile);
    const dialog = page.locator('dialog#album-photo-dialog[open]');
    await expect(dialog).toBeVisible();
    // A landscape phone with its keyboard up: too short for the Alt text
    // help's bubble on either side of its button.
    const height = 240;
    await page.setViewportSize({ width: 844, height });
    const button = dialog.locator('[id$="-alt-help-button"]');
    await button.evaluate((el) => el.scrollIntoView({ block: 'center' }));
    await button.click();
    await expect(button).toHaveAttribute('aria-expanded', 'true');
    const bubble = button.locator('.icon-tooltip');
    await expect(bubble).toBeVisible();
    const box = await bubble.boundingBox();
    expect(box).toBeTruthy();
    expect(box!.y).toBeGreaterThanOrEqual(0);
    expect(box!.y + box!.height).toBeLessThanOrEqual(height);
    // Held to the room it has, its words scroll inside it.
    await expect(bubble).toHaveCSS('overflow-y', 'auto');
    await page.keyboard.press('Escape');
    await expect(button).toHaveAttribute('aria-expanded', 'false');
  });

  test('in the photo popup, Escape closes the pinned Alt text help first, then the popup', async ({ page }) => {
    await gotoSettled(page, `/admin/pages${GALLERY_PAGE}`);
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const tile = page.locator('ul.album-grid > li > button[data-album-key]').first();
    // The album is in a gallery section, closed until opened.
    await revealSection(page, tile);
    await clickSettled(page, tile);
    const dialog = page.locator('dialog#album-photo-dialog[open]');
    await expect(dialog).toBeVisible();
    const button = dialog.locator('[id$="-alt-help-button"]');
    await expect(button).toBeVisible();
    await button.click();
    await expect(button).toHaveAttribute('aria-expanded', 'true');
    await page.keyboard.press('Escape');
    await expect(button).toHaveAttribute('aria-expanded', 'false');
    await expect(dialog).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog#album-photo-dialog[open]')).toHaveCount(0);
  });
});
