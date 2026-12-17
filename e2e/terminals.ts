import { expect, type Page } from '@playwright/test';

import { expectToastContaining } from './toasts';
import { clickSettled, submitForm } from './wt-helpers';

// /attendance/terminals' Register terminal (src/admin/terminals_view.cpp): with
// JavaScript a popup, #terminal-dialog, holding the name and then the key; one
// wording of it for every spec that registers a terminal with scripts. Without
// JavaScript the form and the key panel are in the page, as before.

/** Opens Register terminal's popup, its name field focused. The page is on /attendance/terminals. */
export async function openRegisterTerminal(page: Page) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await expect(page.locator('#terminal-register-open')).toBeVisible();
  await clickSettled(page, '#terminal-register-open');
  await expect(page.locator('dialog#terminal-dialog[open]')).toBeVisible();
  await expect(page.locator('dialog#terminal-dialog #terminal-name')).toBeFocused();
}

/**
 * Registers a terminal through the popup and answers its key, read from the
 * popup. With `keepOpen`, the popup is left showing the key; otherwise Done
 * closes it, and nothing on the page holds the key afterwards.
 */
export async function registerTerminalInPopup(
  page: Page,
  name: string,
  options: { keepOpen?: boolean } = {},
): Promise<string> {
  await openRegisterTerminal(page);
  await submitForm(page, [['#terminal-name', name]], '#terminal-register');
  await expectToastContaining(page, `Registered ${name}.`);
  const key = page.locator('dialog#terminal-dialog[open] #terminal-key');
  await expect(key).not.toBeEmpty();
  const text = ((await key.textContent()) ?? '').trim();
  if (!options.keepOpen) {
    await clickSettled(page, '#terminal-key-done');
    await expect(page.locator('dialog#terminal-dialog[open]')).toHaveCount(0);
    await expect(page.locator('#terminal-key')).toHaveCount(0);
  }
  return text;
}
