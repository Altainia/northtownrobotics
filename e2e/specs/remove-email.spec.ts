import { test, expect, type Browser, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  removeEmailAdminClaimLinkFile,
  removeEmailAdminCredentials,
  removeEmailAdminStateFile,
} from '../playwright.config';
import { CLAIM_LINK } from '../accounts';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import { clickSettled, gotoSettled, reloadSettled, submitForm, waitForDomQuiet } from '../wt-helpers';
import { expectToastContaining } from '../toasts';

// My account's "Remove my email" asks before it removes anything, in a popup
// with JavaScript and in place without (specs 2026-11-30-confirm-remove-email
// and 2026-12-03-confirmation-popups), and no burst of clicks or key presses
// on it can reach the Remove email that confirms.

test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-remove-email-secret';

const members = freshMembers({ prefix: 'e2e-rme-', adminStateFile: removeEmailAdminStateFile, password: PASSWORD });

async function signIn(page: Page, who: { username: string; password: string }) {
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

// A fresh member, signed in on a page of its own, with an unconfirmed address.
async function memberWithAddress(browser: Browser, name: string, address: string, javaScriptEnabled = true) {
  // A mentor: a Student holds no address (students-no-email spec).
  const member = await members.create(browser, name, 'Mentor');
  const context = await newContext(browser, javaScriptEnabled);
  const page = await context.newPage();
  await signIn(page, member);
  await submitForm(page, [['#email-address', address]], '#email-save');
  await expect(page.locator('#email-status')).toContainText('not confirmed');
  return { context, page };
}

async function addressAfterReload(page: Page) {
  await reloadSettled(page);
  return page.locator('#email-address').inputValue();
}

test.describe('Remove my email', () => {
  test.afterAll(async ({ browser }) => {
    test.setTimeout(30_000 + members.count() * 8_000);
    await members.deleteAll(browser);
  });

  test('the remove-email admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(removeEmailAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, removeEmailAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, removeEmailAdminCredentials);
    await page.context().storageState({ path: removeEmailAdminStateFile });
  });

  test('asking names the address in a popup and puts focus on Keep it', async ({ browser }) => {
    const address = 'rme-focus@example.invalid';
    const { context, page } = await memberWithAddress(browser, 'focus', address);
    try {
      await expect(page.locator('#email-remove')).toHaveText('Remove my email');
      await clickSettled(page, '#email-remove');
      await expect(page.locator('#account-page-confirm')).toBeVisible();
      await expect(page.locator('#account-page-confirm-title')).toHaveText(`Remove ${address} from your account?`);
      await expect(page.locator('#email-remove-safe')).toBeFocused();
      await expect(page.locator('#email-remove-action')).not.toBeFocused();
      // Escape is Keep it: the popup closes and focus goes back.
      await page.keyboard.press('Escape');
      await expect(page.locator('#account-page-confirm')).toBeHidden();
      await expect(page.locator('#email-remove')).toBeFocused();
      expect(await addressAfterReload(page)).toBe(address);
    } finally {
      await context.close();
    }
  });

  test('Enter pressed again and again on Remove my email never removes it', async ({ browser }) => {
    const address = 'rme-enter@example.invalid';
    const { context, page } = await memberWithAddress(browser, 'enter', address);
    try {
      await page.locator('#email-remove').focus();
      for (let i = 0; i < 6; i++) {
        await page.keyboard.press('Enter');
        await page.waitForTimeout(150);
      }
      await waitForDomQuiet(page);
      // Six presses: asked and kept three times, so the button is back and
      // has the focus, never Remove email.
      expect(await page.evaluate(() => document.activeElement?.id)).toBe('email-remove');
      expect(await addressAfterReload(page)).toBe(address);
    } finally {
      await context.close();
    }
  });

  test('clicking again and again where Remove my email was never removes it', async ({ browser }) => {
    const address = 'rme-click@example.invalid';
    const { context, page } = await memberWithAddress(browser, 'click', address);
    try {
      // A phone, where the card is one column: a button put back where Remove
      // my email was would be under the clicks that follow.
      await page.setViewportSize({ width: 390, height: 844 });
      // In the middle of the screen, never where the resize happened to leave
      // it: kept from the wide layout's scroll, it sat at the screen's foot
      // (its top at 802 of 844), so a few pixels' difference in layout put
      // the clicks below it and the question never opened.
      await page.locator('#email-remove').evaluate((el) => el.scrollIntoView({ block: 'center' }));
      await waitForDomQuiet(page);
      const box = await page.locator('#email-remove').boundingBox();
      expect(box).not.toBeNull();
      const x = box!.x + box!.width / 2;
      const y = box!.y + box!.height / 2;
      // The point the mouse presses is the button, before anything is pressed.
      const onButton = await page.evaluate(
        ([px, py]) => document.elementFromPoint(px, py)?.closest('#email-remove') !== null,
        [x, y],
      );
      expect(onButton, 'the clicks land on Remove my email').toBe(true);
      // The first click asks. The ones a person keeps making land after the
      // question has replaced the button, at the same point on the screen
      // (three clicks sent at once all reach the old button before the
      // server's answer arrives, which tests nothing).
      await page.mouse.click(x, y);
      await expect(page.locator('#account-page-confirm')).toBeVisible();
      await page.mouse.click(x, y);
      await page.waitForTimeout(100);
      await page.mouse.click(x, y);
      await waitForDomQuiet(page);
      expect(await addressAfterReload(page)).toBe(address);
    } finally {
      await context.close();
    }
  });

  for (const viewport of [
    { width: 390, height: 844 },
    { width: 1280, height: 800 },
  ]) {
    test(`Remove email is never where Remove my email was, at ${viewport.width}px`, async ({ browser }) => {
      // Sixty characters, so the question wraps on a phone and moves the
      // buttons below it.
      const address = `rme-geometry-${viewport.width}-${'x'.repeat(30)}@example.invalid`;
      expect(address.length).toBeGreaterThanOrEqual(60);
      const { context, page } = await memberWithAddress(browser, `geo${viewport.width}`, address);
      try {
        await page.setViewportSize(viewport);
        // Measured where it is pressed: in view. A box below the fold has no
        // element at its centre for elementFromPoint, which read as a hit.
        await page.locator('#email-remove').scrollIntoViewIfNeeded();
        const before = await page.locator('#email-remove').boundingBox();
        expect(before).not.toBeNull();
        await clickSettled(page, '#email-remove');
        const confirm = page.locator('#email-remove-action');
        await expect(confirm).toBeVisible();

        const cx = before!.x + before!.width / 2;
        const cy = before!.y + before!.height / 2;
        const hit = await page.evaluate(
          ([x, y]) => document.elementFromPoint(x, y)?.closest('#email-remove-action') !== null,
          [cx, cy],
        );
        expect(hit, 'Remove email is under the old button').toBe(false);

        const after = await confirm.boundingBox();
        const overlaps =
          after!.x < before!.x + before!.width &&
          before!.x < after!.x + after!.width &&
          after!.y < before!.y + before!.height &&
          before!.y < after!.y + after!.height;
        expect(overlaps, 'Remove email overlaps where Remove my email was').toBe(false);
      } finally {
        await context.close();
      }
    });
  }

  test('Keep it closes the popup, and Remove email removes the address', async ({ browser }) => {
    const address = 'rme-flow@example.invalid';
    const { context, page } = await memberWithAddress(browser, 'flow', address);
    try {
      await clickSettled(page, '#email-remove');
      await clickSettled(page, '#email-remove-safe');
      await expect(page.locator('#account-page-confirm')).toBeHidden();
      await expect(page.locator('#email-remove')).toBeFocused();
      await expect(page.locator('#email-address')).toHaveValue(address);

      await clickSettled(page, '#email-remove');
      await clickSettled(page, '#email-remove-action');
      await expect(page.locator('#account-page-confirm')).toBeHidden();
      await expectToastContaining(page, 'Email removed.');
      await expect(page.locator('#email-address')).toHaveValue('');
      await expect(page.locator('#email-address')).toBeFocused();
      await expect(page.locator('#email-remove')).toHaveCount(0);
      expect(await addressAfterReload(page)).toBe('');
    } finally {
      await context.close();
    }
  });

  test('without JavaScript the same question asks in place and the same buttons answer it', async ({ browser }) => {
    const address = 'rme-nojs@example.invalid';
    const { context, page } = await memberWithAddress(browser, 'nojs', address, false);
    try {
      await clickSettled(page, '#email-remove');
      await expect(page.locator('#account-page-confirm')).toBeHidden();
      await expect(page.locator('#email-remove-ask')).toBeVisible();
      await expect(page.locator('#email-remove-question')).toHaveText(`Remove ${address} from your account?`);
      await expect(page.locator('#email-remove')).toHaveCount(0);
      await clickSettled(page, '#email-remove-safe');
      await expect(page.locator('#email-remove')).toBeVisible();
      await expect(page.locator('#email-address')).toHaveValue(address);

      await clickSettled(page, '#email-remove');
      await clickSettled(page, '#email-remove-action');
      await expect(page.locator('#email-remove')).toHaveCount(0);
      expect(await addressAfterReload(page)).toBe('');
    } finally {
      await context.close();
    }
  });
});
