import { expect, type Page } from '@playwright/test';

import { clickSettled, gotoSettled } from './wt-helpers';

// Removing a listed image a test made, through the app.
//
// Shared because admin.spec.ts and a11y-states.spec.ts both put images in the
// image list (by upload or by adopting an unlisted file) and both must take
// them out again: a listed image nothing uses, left behind, moves the
// dashboard's Unused count that other workers read while this one runs.

// Removes the listed image `key` through the dashboard's Unused review, when it
// is there, and says whether it was. For a test's `finally`, where whether the
// test got far enough to create it is exactly what a failure leaves uncertain.
// Removing it removes its file too.
export async function removeUnusedImage(page: Page, key: string): Promise<boolean> {
  await gotoSettled(page, '/admin/worklists/unused');
  // The key exactly: e2e-picker-adopt is a prefix of e2e-picker-adopted.
  const exactly = new RegExp(`^${key.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}$`);
  const unused = page.locator('#dashboard-unused > ul > li').filter({
    has: page.locator('.worklist-key', { hasText: exactly }),
  });
  if ((await unused.count()) === 0) {
    return false;
  }
  await clickSettled(page, unused.getByRole('button', { name: /^Review/ }));
  await clickSettled(page, '#review-remove');
  await clickSettled(page, '#review-confirm-action');
  await expect(unused).toHaveCount(0);
  return true;
}
