import { test, expect, type Page } from '@playwright/test';

import { dismissToasts, expectToast, raiseToast, toast } from '../toasts';
import { gotoSettled } from '../wt-helpers';

// The toast area (src/widgets/toast.hpp, resources/js/toast.js): toasts at the
// foot of the page that fade, pause under the pointer, are dismissed by their
// X (the focus going back where it was), at most three, and shown above an
// open popup. Raised here in the browser (window.ntrToast.show), the same
// element the server draws; a server producer (status_region::announce) comes
// with the confirmations themselves.

async function home(page: Page) {
  await gotoSettled(page, '/');
  await page.waitForFunction(() => 'ntrToast' in window && document.getElementById('toast-list') !== null);
}

test('a toast appears, is said in the live region, and fades', async ({ page }) => {
  await home(page);
  await raiseToast(page, 'Saved.');
  await expectToast(page, 'Saved.');
  // Its words are a copy for sight; the X is a named button.
  await expect(toast(page, 'Saved.').locator('.toast-text')).toHaveAttribute('aria-hidden', 'true');
  await expect(toast(page, 'Saved.').getByRole('button', { name: 'Dismiss notification' })).toBeVisible();
  // About five seconds.
  await expect(toast(page, 'Saved.')).toHaveCount(0, { timeout: 8_000 });
});

test('the pointer over a toast keeps it', async ({ page }) => {
  await home(page);
  await raiseToast(page, 'Held.');
  await toast(page, 'Held.').locator('.toast-text').hover();
  await page.waitForTimeout(6_500);
  await expect(toast(page, 'Held.')).toBeVisible();
  // Leaving starts it again.
  await page.mouse.move(5, 5);
  await expect(toast(page, 'Held.')).toHaveCount(0, { timeout: 8_000 });
});

test('the X dismisses a toast and the focus goes back where it was', async ({ page }) => {
  await home(page);
  const skip = page.locator('.skip-link');
  await skip.focus();
  await raiseToast(page, 'Dismiss me.');
  // Shift+Tab from the skip link would leave the page; reach the X directly.
  const x = toast(page, 'Dismiss me.').getByRole('button', { name: 'Dismiss notification' });
  await x.focus();
  await page.keyboard.press('Enter');
  await expect(toast(page, 'Dismiss me.')).toHaveCount(0);
  await expect(skip).toBeFocused();
});

test('Escape in a toast dismisses it alone', async ({ page }) => {
  await home(page);
  await raiseToast(page, 'First.');
  await raiseToast(page, 'Second.');
  await toast(page, 'Second.').getByRole('button', { name: 'Dismiss notification' }).focus();
  await page.keyboard.press('Escape');
  await expect(toast(page, 'Second.')).toHaveCount(0);
  await expect(toast(page, 'First.')).toBeVisible();
  // Nothing was focused before the toast: the focus is on the page's heading or <main>, never <body>.
  expect(await page.evaluate(() => document.activeElement?.tagName)).not.toBe('BODY');
});

test('three at most, the newest last, and the same words restart rather than add', async ({ page }) => {
  await home(page);
  for (const words of ['One.', 'Two.', 'Three.', 'Four.']) await raiseToast(page, words);
  const shown = page.locator('#toast-list .toast:not([hidden]) .toast-text');
  await expect(shown).toHaveText(['Two.', 'Three.', 'Four.']);
  await raiseToast(page, 'Three.');
  await expect(shown).toHaveText(['Two.', 'Four.', 'Three.']);
  await dismissToasts(page);
  await expect(shown).toHaveCount(0);
});

test('a toast shows above an open popup, and its X works there', async ({ page }) => {
  await home(page);
  // The Markdown link popup, a modal <dialog> on every page (site_shell).
  await page.evaluate(() => (document.getElementById('link-dialog') as HTMLDialogElement).showModal());
  await expect(page.locator('dialog#link-dialog[open]')).toBeVisible();
  await raiseToast(page, 'Over the popup.');
  const x = toast(page, 'Over the popup.').getByRole('button', { name: 'Dismiss notification' });
  await expect(x).toBeVisible();
  // Nothing covers it: the X is what is under its own middle.
  const covered = await x.evaluate((button) => {
    const r = button.getBoundingClientRect();
    const top = document.elementFromPoint(r.x + r.width / 2, r.y + r.height / 2);
    return !(top && button.contains(top));
  });
  expect(covered).toBe(false);
  await expect(page.locator('#toasts-live')).toHaveText('Over the popup.');
  await x.click();
  await expect(toast(page, 'Over the popup.')).toHaveCount(0);
  // The popup stayed open.
  await expect(page.locator('dialog#link-dialog[open]')).toBeVisible();
  // Closed, the area goes back to its place on the page.
  await page.evaluate(() => (document.getElementById('link-dialog') as HTMLDialogElement).close());
  await expect(page.locator('dialog#link-dialog #toasts')).toHaveCount(0);
  await raiseToast(page, 'After the popup.');
  await expect(toast(page, 'After the popup.')).toBeVisible();
});
