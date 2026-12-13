import { expect, type Page } from '@playwright/test';

// The toasts (src/widgets/toast.hpp, resources/js/toast.js): one wording of
// where a confirmation is said, for every spec that asserts one.
//
// A toast is `#toast-list .toast`, its words `.toast-text`, its X the button
// in `.toast-dismiss` named "Dismiss notification". What a screen reader hears
// is the live region `#toasts-live`, which holds the latest words (with a
// trailing no-break space when the same words came twice, which toHaveText
// trims).

/** The shown toast with exactly these words. */
export function toast(page: Page, text: string) {
  return page.locator('#toast-list .toast:not([hidden])').filter({
    has: page.locator('.toast-text', { hasText: new RegExp(`^\\s*${escape(text)}\\s*$`) }),
  });
}

/** A toast says `text`, and the live region has said it. */
export async function expectToast(page: Page, text: string) {
  await expect(toast(page, text)).toBeVisible();
  await expect(page.locator('#toasts-live')).toHaveText(text);
}

/** Every shown toast dismissed by its X, so none covers what a test presses next. */
export async function dismissToasts(page: Page) {
  const shown = page.locator('#toast-list .toast:not([hidden])');
  for (let n = await shown.count(); n > 0; n = await shown.count()) {
    await shown.first().getByRole('button', { name: 'Dismiss notification' }).click();
    await expect(shown).toHaveCount(n - 1);
  }
}

/**
 * Raises a toast in the browser alone (window.ntrToast.show), with no server
 * round trip: for testing the toast area itself, before anything on the page
 * says a confirmation there.
 */
export async function raiseToast(page: Page, text: string) {
  await page.evaluate((words) => (window as unknown as { ntrToast: { show(t: string): void } }).ntrToast.show(words), text);
}

function escape(text: string): string {
  return text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
}

/**
 * Keeps every shown toast on screen: each is told the pointer is over it, which
 * pauses its timer (no pointer-out ever follows), so a scan or a measurement
 * longer than the toasts' few seconds still finds them.
 */
export async function holdToasts(page: Page) {
  await page.evaluate(() => {
    for (const el of document.querySelectorAll('#toast-list .toast:not([hidden])')) {
      el.dispatchEvent(new MouseEvent('mouseover', { bubbles: true }));
    }
  });
}
