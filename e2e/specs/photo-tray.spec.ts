import { test, expect, type Browser, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  photoTrayAdminClaimLinkFile,
  photoTrayAdminCredentials,
  photoTrayAdminStateFile,
} from '../playwright.config';
import { CLAIM_LINK, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import { clickSettled, gotoSettled, submitForm } from '../wt-helpers';

// /admin/photos: the shared photo tray (drafts spec section 4). An uploader
// uploads several photos at once, sees everyone's, deletes only their own, and
// the files are served to nobody who may not handle the tray.
//
// Serial, retries 0: the first test spends this file's own single-use claim
// link, and a retry of the group would find it spent.
test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-photo-tray-secret';
const members = freshMembers({ prefix: 'e2e-ptray-', adminStateFile: photoTrayAdminStateFile, password: PASSWORD });

// A 16 x 16 JPEG.
const JPEG = Buffer.from(
  '/9j/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwzOko+MzZGNywtQFdBRkxOUlNSMj5aYVpQYEpRUk//wAALCAAQABABAREA/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/9oACAEBAAA/APMKKKK//9k=',
  'base64',
);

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

// An uploader: a fresh student the admin has granted "Allow uploading photos".
async function uploader(browser: Browser, name: string) {
  const member = await members.create(browser, name);
  const admin = await members.adminPage(browser);
  try {
    const id = await openManagePage(admin.page, member.username);
    await clickSettled(admin.page, `#photo-uploader-${id}`);
    await expect(manageStatus(admin.page)).toContainText('can now upload photos.');
  } finally {
    await admin.context.close();
  }
  return member;
}

// The shared server holds other specs' photos too (the a11y states upload
// one), so every count is of ada's own cards.
const cards = (page: Page) => page.locator('li.photo-tray-card').filter({ hasText: 'Member ada' });

test.describe('Photos tab', () => {
  let ada: { username: string; password: string };
  let ben: { username: string; password: string };

  test.afterAll(async ({ browser }) => {
    test.setTimeout(30_000 + members.count() * 8_000);
    await members.deleteAll(browser);
  });

  test('the photo-tray admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(photoTrayAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, photoTrayAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, photoTrayAdminCredentials);
    await page.context().storageState({ path: photoTrayAdminStateFile });
  });

  test('two uploaders are granted photo uploading', async ({ browser }) => {
    test.setTimeout(120_000);
    ada = await uploader(browser, 'ada');
    ben = await uploader(browser, 'ben');
  });

  test('an uploader uploads two photos at once and both are listed', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      await signIn(page, ada);
      await gotoSettled(page, '/admin/photos');
      await expect(page.getByRole('heading', { level: 1, name: 'Photos' })).toBeVisible();
      const input = page.locator('#photo-tray-file-group input[type="file"]');
      await expect(input).toHaveAttribute('multiple', 'multiple');
      await input.setInputFiles([
        { name: 'first.jpg', mimeType: 'image/jpeg', buffer: JPEG },
        { name: 'second.jpg', mimeType: 'image/jpeg', buffer: JPEG },
      ]);
      await clickSettled(page, '#photo-tray-submit');
      await expect(page.locator('#photo-tray-live')).toContainText('Added 2 photos.', { timeout: 20_000 });
      await expect(cards(page)).toHaveCount(2);
      await expect(cards(page).first()).toContainText('Member ada');
      await expect(cards(page).first().locator('img')).toHaveAttribute('alt', /^Uploaded photo \d+$/);
      // The tray never shows the name the file arrived under.
      await expect(page.locator('body')).not.toContainText('first.jpg');
    } finally {
      await context.close();
    }
  });

  test('the tray files are served to the tray users only', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    const visitor = await newContext(browser);
    try {
      await signIn(page, ada);
      await gotoSettled(page, '/admin/photos');
      const src = await cards(page).first().locator('img').getAttribute('src');
      expect(src).toMatch(/^\/unlisted\/tray\/[0-9-]+\.jpg$/);
      expect(src).not.toContain('wtd=');
      const signedIn = await page.request.get(src!);
      expect(signedIn.status()).toBe(200);
      const anonymous = await visitor.request.get(src!);
      expect(anonymous.status()).toBe(404);
    } finally {
      await context.close();
      await visitor.close();
    }
  });

  test("another uploader sees the photos but cannot delete them", async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      await signIn(page, ben);
      await gotoSettled(page, '/admin/photos');
      await expect(cards(page)).toHaveCount(2);
      await expect(cards(page).locator('[id^="photo-delete-"]')).toHaveCount(0);
    } finally {
      await context.close();
    }
  });

  test('the uploader deletes one of their own, after confirming', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      await signIn(page, ada);
      await gotoSettled(page, '/admin/photos');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(cards(page)).toHaveCount(2);
      const opener = cards(page).first().getByRole('button', { name: 'Delete' });
      await clickSettled(page, opener);
      const dialog = page.locator('dialog#photo-tray-dialog[open]');
      await expect(dialog).toBeVisible();
      await expect(dialog.getByRole('heading', { name: 'Delete this photo?' })).toBeVisible();
      await expect(page.locator('#photo-delete-safe')).toBeFocused();
      // Cancel deletes nothing, and returns to the Delete that asked.
      await clickSettled(page, dialog.getByRole('button', { name: 'Cancel' }));
      await expect(dialog).toHaveCount(0);
      await expect(cards(page)).toHaveCount(2);
      await expect(opener).toBeFocused();
      await clickSettled(page, cards(page).first().getByRole('button', { name: 'Delete' }));
      await clickSettled(page, '#photo-delete-action');
      await expect(page.locator('#photo-tray-live')).toContainText('Deleted the photo.');
      await expect(cards(page)).toHaveCount(1);
    } finally {
      await context.close();
    }
  });

  test('a page load without JavaScript uploads one photo', async ({ browser }) => {
    const context = await newContext(browser, false);
    const page = await context.newPage();
    try {
      await signIn(page, ada);
      await gotoSettled(page, '/admin/photos');
      await expect(cards(page)).toHaveCount(1);
      await page
        .locator('#photo-tray-file-group input[type="file"]')
        .setInputFiles({ name: 'plain.jpg', mimeType: 'image/jpeg', buffer: JPEG });
      await clickSettled(page, '#photo-tray-submit');
      await expect(page.locator('#photo-tray-live')).toContainText('Added 1 photo.');
      await expect(cards(page)).toHaveCount(2);
    } finally {
      await context.close();
    }
  });

  test('the admin deletes the rest, without JavaScript, after confirming on the card', async ({ browser }) => {
    const context = await newContext(browser, false);
    const page = await context.newPage();
    try {
      await signIn(page, photoTrayAdminCredentials);
      await gotoSettled(page, '/admin/photos');
      for (let left = await cards(page).count(); left > 0; left--) {
        await clickSettled(page, cards(page).first().getByRole('button', { name: 'Delete' }));
        await clickSettled(page, '#photo-delete-action');
        await expect(cards(page)).toHaveCount(left - 1);
      }
    } finally {
      await context.close();
    }
  });

  // ben's own cards: the earlier tests count only ada's.
  const bens = (page: Page) => page.locator('li.photo-tray-card').filter({ hasText: 'Member ben' });
  const fileInput = (page: Page) => page.locator('#photo-tray-file-group input[type="file"]');
  const items = (page: Page) => page.locator('#photo-tray-preview .upload-preview-item');

  test('choosing photos previews every one of them, by name, before anything is uploaded', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      await signIn(page, ben);
      await gotoSettled(page, '/admin/photos');
      await fileInput(page).setInputFiles([
        { name: 'one.jpg', mimeType: 'image/jpeg', buffer: JPEG },
        { name: 'two.jpg', mimeType: 'image/jpeg', buffer: JPEG },
      ]);
      await expect(items(page)).toHaveCount(2);
      await expect(items(page).nth(0).locator('.upload-preview-name')).toHaveText('one.jpg');
      await expect(items(page).nth(1).locator('.upload-preview-name')).toHaveText('two.jpg');
      // Thumbnails side by side, not full-size pictures stacked in a column.
      const first = (await items(page).nth(0).boundingBox())!;
      const second = (await items(page).nth(1).boundingBox())!;
      expect(Math.abs(second.y - first.y)).toBeLessThan(2);
      expect(second.x).toBeGreaterThan(first.x + first.width - 1);
      const tall = await items(page).locator('img').evaluateAll((all) =>
        Math.max(...all.map((i) => i.getBoundingClientRect().height)),
      );
      expect(tall).toBeLessThanOrEqual(128);
      for (const image of await items(page).locator('img').all()) {
        await expect.poll(() => image.evaluate((i) => (i as HTMLImageElement).naturalWidth)).toBeGreaterThan(0);
      }

      // Choosing again replaces them; an empty choice clears them.
      await fileInput(page).setInputFiles([{ name: 'three.jpg', mimeType: 'image/jpeg', buffer: JPEG }]);
      await expect(items(page)).toHaveCount(1);
      await expect(items(page).locator('.upload-preview-name')).toHaveText('three.jpg');
      await fileInput(page).setInputFiles([]);
      await expect(items(page)).toHaveCount(0);

      // A file the browser cannot draw keeps its name and says so.
      await fileInput(page).setInputFiles([
        { name: 'broken.png', mimeType: 'image/png', buffer: Buffer.from('not an image at all') },
        { name: 'fine.jpg', mimeType: 'image/jpeg', buffer: JPEG },
      ]);
      await expect(items(page)).toHaveCount(2);
      const broken = items(page).filter({ hasText: 'broken.png' });
      await expect(broken.locator('.upload-preview-fallback')).toBeVisible();
      await expect(broken.locator('img')).toHaveCount(0);
      await expect(items(page).filter({ hasText: 'fine.jpg' }).locator('img')).toBeVisible();
      await expect(bens(page)).toHaveCount(0);
    } finally {
      await context.close();
    }
  });

  test('Upload clears the chosen files, so pressing it again adds nothing', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      await signIn(page, ben);
      await gotoSettled(page, '/admin/photos');
      await fileInput(page).setInputFiles([{ name: 'once.jpg', mimeType: 'image/jpeg', buffer: JPEG }]);
      await expect(items(page)).toHaveCount(1);
      await clickSettled(page, '#photo-tray-submit');
      await expect(page.locator('#photo-tray-live')).toContainText('Added 1 photo.', { timeout: 20_000 });
      await expect(bens(page)).toHaveCount(1);
      await expect(items(page)).toHaveCount(0);
      await expect
        .poll(() => fileInput(page).evaluate((i) => (i as HTMLInputElement).files?.length ?? 0))
        .toBe(0);

      await clickSettled(page, '#photo-tray-submit');
      await page.waitForTimeout(1_000);
      await expect(bens(page)).toHaveCount(1);
    } finally {
      await context.close();
    }
  });
});
