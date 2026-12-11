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

// An image key as /admin/media spells it in its ids (`asset_id_part` in
// media_editor.cpp): letters, digits and '-' as they are, every other byte,
// '_' included, '_' and its two hex digits. The library's tile
// (`media-tile-`), the image popup's Delete (`asset-delete-`) and the
// confirmation's ids (`asset-delete-confirm-<part>-…`) all use it.
export function assetIdPart(key: string): string {
  return Array.from(new TextEncoder().encode(key), (b) =>
    (b >= 0x61 && b <= 0x7a) || (b >= 0x41 && b <= 0x5a) || (b >= 0x30 && b <= 0x39) || b === 0x2d
      ? String.fromCharCode(b)
      : '_' + b.toString(16).padStart(2, '0'),
  ).join('');
}

// Deletes the listed image `key` through /admin/media's library, used or not:
// its popup's Delete… takes the image, every gallery entry that shows it and
// its file, which is how a test takes out a photo it published into an album.
// Says whether the image was there. Searched for by its key, so no page of
// other workers' images hides its tile.
export async function deleteListedImage(page: Page, key: string): Promise<boolean> {
  await gotoSettled(page, `/admin/media/find/${encodeURIComponent(key)}`);
  const tile = page.locator(`#media-tile-${assetIdPart(key)}`);
  if ((await tile.count()) === 0) {
    return false;
  }
  await clickSettled(page, tile);
  await expect(page.locator('dialog#media-image-dialog[open]')).toBeVisible();
  await clickSettled(page, `#asset-delete-${assetIdPart(key)}`);
  await clickSettled(page, `#asset-delete-confirm-${assetIdPart(key)}-action`);
  await expect(tile).toHaveCount(0);
  return true;
}
