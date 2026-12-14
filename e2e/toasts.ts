import { expect, type Page } from '@playwright/test';

// The toasts (src/widgets/toast.hpp, resources/js/toast.js): one wording of
// where a confirmation is said, for every spec that asserts one.
//
// A toast is `#toast-list .toast`, its words `.toast-text`, its X the button
// in `.toast-dismiss` named "Dismiss notification". What a screen reader hears
// is the live region `#toasts-live`, which holds the latest words (with a
// trailing no-break space when the same words came twice, which toHaveText
// trims).

/** The shown toast with exactly these words (a RegExp: words matching it). */
export function toast(page: Page, text: string | RegExp) {
  return page.locator('#toast-list .toast:not([hidden])').filter({
    has: page.locator('.toast-text', {
      hasText: typeof text === 'string' ? new RegExp(`^\\s*${escape(text)}\\s*$`) : text,
    }),
  });
}

/** A shown toast whose words contain `text`. */
export function toastContaining(page: Page, text: string) {
  return page.locator('#toast-list .toast:not([hidden])').filter({
    has: page.locator('.toast-text', { hasText: text }),
  });
}

/**
 * A toast says `text` (exactly, or matching a RegExp), and the live region has
 * said it. `timeout` is for a confirmation that follows a slow step (an upload).
 */
export async function expectToast(page: Page, text: string | RegExp, options: { timeout?: number } = {}) {
  await expect(toast(page, text)).toBeVisible(options);
  if (typeof text === 'string') {
    await expect(page.locator('#toasts-live')).toHaveText(text, options);
  } else {
    // The repeat mark (a trailing no-break space) is not part of the words.
    await expect
      .poll(async () => ((await page.locator('#toasts-live').textContent()) ?? '').trim(), options)
      .toMatch(text);
  }
}

/** A toast whose words contain `text` (a confirmation with more after it). */
export async function expectToastContaining(page: Page, text: string, options: { timeout?: number } = {}) {
  // The newest: an earlier toast may contain the same words ("Published."
  // twice, each with more after it) while it is still shown.
  await expect(toastContaining(page, text).last()).toBeVisible(options);
  await expect(page.locator('#toasts-live')).toContainText(text, options);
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
