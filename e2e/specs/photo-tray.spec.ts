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
    await clickSettled(admin.page, `#photo-uploader-switch-${id}`);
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
  // A large photo, made in the page: 4000 x 3000 of noise, so it is well over
  // the 1 MB the browser leaves alone.
  async function largePhoto(page: Page): Promise<Buffer> {
    const base64 = await page.evaluate(async () => {
      const canvas = document.createElement('canvas');
      canvas.width = 4000;
      canvas.height = 3000;
      const context = canvas.getContext('2d')!;
      const image = context.createImageData(4000, 3000);
      let seed = 7;
      for (let i = 0; i < image.data.length; i += 4) {
        seed = (seed * 1103515245 + 12345) & 0x7fffffff;
        image.data[i] = seed & 0xff;
        image.data[i + 1] = (seed >> 8) & 0xff;
        image.data[i + 2] = (seed >> 16) & 0xff;
        image.data[i + 3] = 255;
      }
      context.putImageData(image, 0, 0);
      const blob: Blob = await new Promise((done) => canvas.toBlob((b) => done(b!), 'image/jpeg', 0.92));
      const bytes = new Uint8Array(await blob.arrayBuffer());
      let text = '';
      for (let i = 0; i < bytes.length; i += 0x8000) text += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
      return btoa(text);
    });
    return Buffer.from(base64, 'base64');
  }

  test('a large photo is made smaller in the browser, the press waiting with Preparing…, and its send shows progress, announced at start and end',
    async ({ browser }) => {
      test.setTimeout(90_000);
      const context = await newContext(browser);
      const page = await context.newPage();
      try {
        await signIn(page, ben);
        await gotoSettled(page, '/admin/photos');
        await expect(page.locator('#photo-tray-rules')).toContainText(/Each photo can be up to \d+ MB, and large photos are made smaller\. The photos you choose at once are sent together, up to \d+ MB in all\./);
        const photo = await largePhoto(page);
        expect(photo.length).toBeGreaterThan(2 * 1024 * 1024);

        // Every text the status region takes, in order.
        await page.evaluate(() => {
          const status = document.getElementById('photo-tray-progress-status')!;
          const said: string[] = [];
          (window as unknown as { ntrSaid: string[] }).ntrSaid = said;
          new MutationObserver(() => {
            const text = status.textContent ?? '';
            if (text !== said[said.length - 1]) said.push(text);
          }).observe(status, { childList: true, characterData: true, subtree: true });
        });

        // Slow the send, so the bar can be seen moving.
        const cdp = await context.newCDPSession(page);
        await cdp.send('Network.enable');
        await cdp.send('Network.emulateNetworkConditions', {
          offline: false,
          latency: 20,
          downloadThroughput: 4 * 1024 * 1024,
          uploadThroughput: 256 * 1024,
        });

        // The upload is the largest request the page sends (the file control's
        // form, posted into its hidden frame).
        // Its body is not exposed for a file, so its length is read off the
        // request's own Content-Length.
        let sentBytes = -1;
        const lengths: Promise<void>[] = [];
        page.on('request', (request) => {
          if (request.method() !== 'POST') return;
          lengths.push(
            request.allHeaders().then((headers) => {
              sentBytes = Math.max(sentBytes, Number(headers['content-length'] ?? -1));
            }),
          );
        });

        await fileInput(page).setInputFiles([{ name: 'big.jpg', mimeType: 'image/jpeg', buffer: photo }]);
        await page.locator('#photo-tray-submit').click();
        await expect(page.locator('#photo-tray-progress-status')).toHaveText('Sending…', { timeout: 20_000 });
        await expect(page.locator('#photo-tray-progress-bar')).toBeVisible();
        // The bar follows the bytes the server has received.
        await expect(page.locator('#photo-tray-progress-percent')).toHaveText(/^[1-9]\d?%$/, { timeout: 30_000 });
        await expect(page.locator('#photo-tray-live')).toContainText('Added 1 photo.', { timeout: 60_000 });
        await expect(page.locator('#photo-tray-progress-status')).toHaveText('Sent.');
        await expect(page.locator('#photo-tray-progress-bar')).toBeHidden();
        await cdp.send('Network.emulateNetworkConditions', {
          offline: false, latency: 0, downloadThroughput: -1, uploadThroughput: -1,
        });

        // The press came while the photo was still being made smaller, so it
        // waited, saying "Preparing…"; then the send is announced twice,
        // never once per percent.
        const said = await page.evaluate(() => (window as unknown as { ntrSaid: string[] }).ntrSaid);
        expect(said.filter((text) => text !== '')).toEqual(['Preparing…', 'Sending…', 'Sent.']);
        // What was sent is the browser's smaller copy, not the original.
        await Promise.all(lengths);
        expect(sentBytes).toBeGreaterThan(100 * 1024);
        expect(sentBytes).toBeLessThan(photo.length * 0.6);
      } finally {
        await context.close();
      }
    });
});
