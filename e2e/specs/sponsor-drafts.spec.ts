import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  sponsorDraftsAdminClaimLinkFile,
  sponsorDraftsAdminCredentials,
  sponsorDraftsAdminStateFile,
  sponsorDraftsStateFile,
} from '../playwright.config';
import { CLAIM_LINK, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import { clickSettled, gotoSettled, markUnscripted, setForm, submitForm, waitForDomQuiet } from '../wt-helpers';
import { newestTrayPhotoOf } from '../draft-fixtures';
import { removeUnusedImage } from '../media-cleanup';
import { scanBothSchemes } from '../axe-scan';
import { expectToast, expectToastContaining } from '../toasts';

// The sponsor editor on drafts (drafts Part B): Submit for review writes the
// sponsor's draft (its tier among it, never its order: the Sponsors list sets
// that, live) and never the live sponsor; a
// new sponsor is Not on site (left off /sponsors) until a coach publishes it;
// its logo is placed from the tray with its alt text; and a stale second Save
// draft is refused with the typing kept.
//
// Every sponsor here is one the test makes and deletes. Every account signs
// in once and each test opens a browser from that saved sign-in. Serial,
// retries 0: the first test spends this file's own single-use claim link.
test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-sponsor-drafts-secret';
const members = freshMembers({ prefix: 'e2e-sdraft-', adminStateFile: sponsorDraftsAdminStateFile, password: PASSWORD });

// A 16 x 16 JPEG, for the tray.
const JPEG = Buffer.from(
  '/9j/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwzOko+MzZGNywtQFdBRkxOUlNSMj5aYVpQYEpRUk//wAALCAAQABABAREA/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/9oACAEBAAA/APMKKKK//9k=',
  'base64',
);

type Account = { username: string; password: string };

async function signIn(page: Page, who: Account) {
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

// A browser signed in as `who`, from the sign-in the setup test saved.
async function as(
  browser: Browser,
  who: 'coach' | 'drafter',
  javaScriptEnabled = true,
): Promise<{ context: BrowserContext; page: Page }> {
  const context = await browser.newContext({ storageState: sponsorDraftsStateFile(who), javaScriptEnabled });
  if (!javaScriptEnabled) markUnscripted(context);
  return { context, page: await context.newPage() };
}

async function scripted(page: Page) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
}

async function uploadToTray(page: Page, name: string) {
  await gotoSettled(page, '/admin/photos');
  await page.locator('#photo-tray-file-group input[type="file"]').setInputFiles({
    name,
    mimeType: 'image/jpeg',
    buffer: JPEG,
  });
  await clickSettled(page, '#photo-tray-submit');
  await expectToastContaining(page, 'Added 1 photo.', { timeout: 20_000 });
}

async function deleteTrayPhoto(page: Page, file: string) {
  await gotoSettled(page, '/admin/photos');
  await scripted(page);
  const card = page.locator('li.photo-tray-card').filter({ has: page.locator(`img[src$="/${file}"]`) });
  if ((await card.count()) === 0) return;
  await clickSettled(page, card.locator('button[id^="photo-delete-"]'));
  await clickSettled(page, '#photo-delete-action');
  await expect(card).toHaveCount(0);
}

// Choose the tray photo `key` in the open picker and write its alt text.
async function placeFromTray(page: Page, key: string, alt: string) {
  const picker = page.locator('dialog#picker-dialog[open]');
  await expect(picker).toBeVisible();
  const tile = picker.locator('.picker-grid > li > button', { hasText: key });
  await expect(tile).toContainText('Not yet on the site');
  await clickSettled(page, tile);
  await clickSettled(page, '#picker-use');
  await expect(picker.locator('#placement-alt')).toBeVisible();
  await picker.locator('#placement-alt').fill(alt);
  await clickSettled(page, '#placement-done');
  await expect(picker).toHaveCount(0);
}

// As the coach `page` is signed in as: a new sponsor (Not on site), named in
// its editor, nothing saved. Returns its editor's path.
async function newSponsor(page: Page, name: string) {
  await gotoSettled(page, '/admin/sponsors');
  await clickSettled(page, '#new-sponsor');
  await page.waitForURL(/\/admin\/sponsors\/\d+$/);
  const path = new URL(page.url()).pathname;
  await gotoSettled(page, path);
  await scripted(page);
  await setForm(page, [['#sponsor-name', name]]);
  return path;
}

// The sponsor editor's Publish… and its confirmation's Publish (scripted).
async function publish(page: Page) {
  await clickSettled(page, '#publish-sponsor');
  await expect(page.locator('dialog#editor-dialog[open] #publish-confirm')).toBeVisible();
  await clickSettled(page, '#publish-confirm');
  await expectToastContaining(page, 'Published.');
}

// Deletes the sponsor whose editor is at `path`, through Delete sponsor… and
// its confirmation, when it is there.
async function deleteSponsorAt(page: Page, path: string) {
  await gotoSettled(page, path);
  if ((await page.locator('#delete-sponsor').count()) === 0) return;
  await clickSettled(page, '#delete-sponsor');
  await clickSettled(page, '#delete-sponsor-confirm');
  await page.waitForURL(/\/admin\/sponsors(\?|$)/);
  await waitForDomQuiet(page);
}

// What a visitor (no session) gets at /sponsors.
async function visit(browser: Browser) {
  const context = await browser.newContext();
  const page = await context.newPage();
  await gotoSettled(page, '/sponsors');
  return { context, page };
}

// The sponsor cards listed under the tier heading `tier`.
function cardsUnder(page: Page, tier: string) {
  return page
    .locator('main :is(h2, h3)', { hasText: tier })
    .locator('xpath=following-sibling::*[1]')
    .locator('.sponsor-card');
}

test.describe('Sponsor drafts', () => {
  let coach: Account;
  let drafter: Account;

  test.afterAll(async ({ browser }) => {
    test.setTimeout(60_000 + members.count() * 8_000);
    await members.deleteAll(browser);
  });

  test('the sponsor-drafts admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(sponsorDraftsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, sponsorDraftsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, sponsorDraftsAdminCredentials);
    await page.context().storageState({ path: sponsorDraftsAdminStateFile });
  });

  test('a coach and a drafter are made and signed in once', async ({ browser }) => {
    test.setTimeout(120_000);
    coach = await members.create(browser, 'coach', 'Coach');
    drafter = await members.create(browser, 'ava');
    const admin = await members.adminPage(browser);
    try {
      const id = await openManagePage(admin.page, drafter.username);
      await clickSettled(admin.page, `#content-drafter-switch-${id}`);
      await expect(manageStatus(admin.page)).toContainText('can now draft site content.');
    } finally {
      await admin.context.close();
    }
    for (const [who, account] of [
      ['coach', coach],
      ['drafter', drafter],
    ] as const) {
      const context = await newContext(browser);
      try {
        const page = await context.newPage();
        await signIn(page, account);
        await context.storageState({ path: sponsorDraftsStateFile(who) });
      } finally {
        await context.close();
      }
    }
  });

  test('a new sponsor is Not on site until published, in the tier its draft names', async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const name = `E2E New Sponsor ${stamp}`;
    const { context, page } = await as(browser, 'coach');
    let path = '';
    try {
      path = await newSponsor(page, name);
      await expect(page.locator('.editor-title-pills')).toContainText('Not on site');
      await expect(page.locator('#sponsor-state-text')).toHaveText('Not on site');
      await page.locator('#sponsor-tier').selectOption('Education');
      await clickSettled(page, '#save-draft');
      await expectToast(page, 'Submitted for review.');
      await expect(page.locator('#draft-banner-text')).toContainText('This sponsor is not on the site yet.');

      // The list says so in words (the row is the live sponsor's, under the
      // name it was created with).
      await gotoSettled(page, '/admin/sponsors');
      const row = page.locator('main tr').filter({ has: page.locator(`a[href$="${path}"]`) });
      await expect(row).toContainText('Not on site, with a draft');

      // A visitor: the drafted name nowhere.
      let seen = await visit(browser);
      try {
        await expect(seen.page.locator('main')).not.toContainText(name);
      } finally {
        await seen.context.close();
      }

      // The preview draws it in the draft's tier, inside its frame.
      await gotoSettled(page, `${path}/preview`);
      await expect(page.locator('#preview-note h2')).toHaveText('Preview of a draft — not on the site');
      await expect(cardsUnder(page, 'Education').filter({ hasText: name })).toHaveCount(1);
      await scanBothSchemes(page, "a sponsor's draft preview");

      await gotoSettled(page, path);
      await scripted(page);
      await expect(page.locator('#publish-sponsor')).toHaveText('Publish draft…');
      await publish(page);
      await expect(page.locator('.editor-title-pills')).toContainText('Live');
      await expect(page.locator('#draft-banner')).toHaveCount(0);

      seen = await visit(browser);
      try {
        await expect(cardsUnder(seen.page, 'Education').filter({ hasText: name })).toHaveCount(1);
      } finally {
        await seen.context.close();
      }

      // Unpublish takes it off the sponsors page again.
      await clickSettled(page, '#unpublish-sponsor');
      await clickSettled(page, '#unpublish-confirm');
      await expectToastContaining(page, 'Unpublished.');
      seen = await visit(browser);
      try {
        await expect(seen.page.locator('main')).not.toContainText(name);
      } finally {
        await seen.context.close();
      }
    } finally {
      try {
        if (path) await deleteSponsorAt(page, path);
      } finally {
        await context.close();
      }
    }
  });

  test("a coach's tray logo with its alt text shows on the sponsors page only after publish", async ({ browser }) => {
    test.setTimeout(150_000);
    const stamp = Date.now().toString(36);
    const name = `E2E Logo Sponsor ${stamp}`;
    const alt = `The logo of ${name}`;
    const { context, page } = await as(browser, 'coach');
    let path = '';
    let photo: { key: string; file: string } | undefined;
    let published = false;

    const visitorSeesLogo = async (shown: boolean) => {
      const seen = await visit(browser);
      try {
        await expect(seen.page.locator('main').getByText(name)).toHaveCount(1);
        await expect(seen.page.locator(`main img[alt="${alt}"]`)).toHaveCount(shown ? 1 : 0);
        await expect(seen.page.locator('main img[src*="/unlisted/"]')).toHaveCount(0);
      } finally {
        await seen.context.close();
      }
    };

    try {
      path = await newSponsor(page, name);
      await publish(page);
      await visitorSeesLogo(false);

      await uploadToTray(page, 'logo.jpg');
      photo = newestTrayPhotoOf(coach.username);
      await gotoSettled(page, path);
      await scripted(page);
      await clickSettled(page, '#sponsor-logo-asset-key-choose');
      await placeFromTray(page, photo.key, alt);
      await expect(page.locator('#sponsor-logo-asset-key')).toHaveValue(photo.key);
      await expect(page.locator('#sponsor-logo-placement')).toBeVisible();
      await expect(page.locator('#sponsor-logo-alt')).toHaveValue(alt);
      await clickSettled(page, '#save-draft');
      await expectToast(page, 'Submitted for review.');

      await visitorSeesLogo(false);
      // The preview draws the tray photo with the draft's words.
      await gotoSettled(page, `${path}/preview`);
      await expect(page.locator(`main img[alt="${alt}"]`)).toBeVisible();

      await gotoSettled(page, path);
      await scripted(page);
      await clickSettled(page, '#publish-sponsor');
      await expect(page.locator('#publish-photos img')).toHaveAttribute('alt', alt);
      await clickSettled(page, '#publish-confirm');
      await expectToastContaining(page, 'Published.');
      published = true;
      await visitorSeesLogo(true);
    } finally {
      try {
        if (path) await deleteSponsorAt(page, path);
        if (photo) {
          if (published) {
            await removeUnusedImage(page, photo.key);
          } else {
            await deleteTrayPhoto(page, photo.file);
          }
        }
      } finally {
        await context.close();
      }
    }
  });

  test('a drafter drafts a logo from the tray; the sponsors page shows it only once a coach publishes', async ({
    browser,
  }) => {
    test.setTimeout(150_000);
    const stamp = Date.now().toString(36);
    const name = `E2E Drafted Logo ${stamp}`;
    const alt = `The drafted logo of ${name}`;
    const coachSide = await as(browser, 'coach');
    const drafterSide = await as(browser, 'drafter');
    let path = '';
    let photo: { key: string; file: string } | undefined;
    let published = false;

    const visitorSeesLogo = async (shown: boolean) => {
      const seen = await visit(browser);
      try {
        await expect(seen.page.locator(`main img[alt="${alt}"]`)).toHaveCount(shown ? 1 : 0);
        await expect(seen.page.locator('main img[src*="/unlisted/"]')).toHaveCount(0);
      } finally {
        await seen.context.close();
      }
    };

    try {
      path = await newSponsor(coachSide.page, name);
      await publish(coachSide.page);

      const page = drafterSide.page;
      await uploadToTray(page, 'logo.jpg');
      photo = newestTrayPhotoOf(drafter.username);
      await gotoSettled(page, path);
      await scripted(page);
      await expect(page.locator('#publish-sponsor')).toHaveCount(0);
      await expect(page.locator('#delete-sponsor')).toHaveCount(0);
      await clickSettled(page, '#sponsor-logo-asset-key-choose');
      await placeFromTray(page, photo.key, alt);
      await clickSettled(page, '#save-draft');
      await expectToast(page, 'Submitted for review.');
      await visitorSeesLogo(false);

      await gotoSettled(coachSide.page, path);
      await scripted(coachSide.page);
      await clickSettled(coachSide.page, '#publish-sponsor');
      await expect(coachSide.page.locator('#publish-photos img')).toHaveAttribute('alt', alt);
      await clickSettled(coachSide.page, '#publish-confirm');
      await expectToastContaining(coachSide.page, 'Published.');
      published = true;
      await visitorSeesLogo(true);
    } finally {
      try {
        if (path) await deleteSponsorAt(coachSide.page, path);
        if (photo) {
          if (published) {
            await removeUnusedImage(coachSide.page, photo.key);
          } else {
            await deleteTrayPhoto(coachSide.page, photo.file);
          }
        }
      } finally {
        await coachSide.context.close();
        await drafterSide.context.close();
      }
    }
  });

  test('a second Submit over a newer one is refused and keeps the typing', async ({ browser }) => {
    test.setTimeout(90_000);
    const stamp = Date.now().toString(36);
    const first = await as(browser, 'coach');
    const second = await as(browser, 'coach');
    let path = '';
    try {
      path = await newSponsor(first.page, `E2E Stale Sponsor ${stamp}`);
      await clickSettled(first.page, '#save-draft');
      await expectToast(first.page, 'Submitted for review.');

      // Both open the draft; the first saves again, then the second saves.
      await gotoSettled(second.page, path);
      await scripted(second.page);
      await first.page.locator('#sponsor-url').fill('https://saved-first.example.org');
      await clickSettled(first.page, '#save-draft');
      await expectToast(first.page, 'Submitted for review.');

      await second.page.locator('#sponsor-url').fill('https://typed-second.example.org');
      await clickSettled(second.page, '#save-draft');
      await expect(second.page.locator('#sponsor-editor-summary')).toContainText(
        'This sponsor changed since you started editing. Discard your changes to start again from the current version.',
      );
      await expect(second.page.locator('#sponsor-url')).toHaveValue('https://typed-second.example.org');

      // Both tabs are the one coach: Discard my changes in the second, as
      // the sentence says, starts again from the current version.
      await clickSettled(second.page, '#discard-mine');
      await clickSettled(second.page, '#discard-mine-confirm');
      await expect(second.page.locator('#discard-mine')).toBeHidden();

      // The draft is the first one's.
      await gotoSettled(first.page, path);
      await expect(first.page.locator('#sponsor-url')).toHaveValue('https://saved-first.example.org');
    } finally {
      try {
        if (path) await deleteSponsorAt(first.page, path);
      } finally {
        await first.context.close();
        await second.context.close();
      }
    }
  });

  test("without JavaScript the drafter's Save draft and the coach's publish work", async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const name = `E2E No-script Drafted ${stamp}`;
    const scriptedCoach = await as(browser, 'coach');
    const drafterSide = await as(browser, 'drafter', false);
    const coachSide = await as(browser, 'coach', false);
    let path = '';
    try {
      path = await newSponsor(scriptedCoach.page, name);
      await publish(scriptedCoach.page);

      const website = `https://drafted-${stamp}.example.org`;
      await gotoSettled(drafterSide.page, path);
      await expect(drafterSide.page.locator('#save-draft')).toBeEnabled();
      await submitForm(drafterSide.page, [['#sponsor-url', website]], '#save-draft');
      await expectToast(drafterSide.page, 'Submitted for review.');
      await expect(drafterSide.page.locator('#draft-banner')).toBeVisible();

      // The coach, also without scripts, publishes the drafter's draft:
      // the question in the page, then the sponsor's website live.
      await gotoSettled(coachSide.page, path);
      await expect(coachSide.page.locator('#draft-banner')).toBeVisible();
      await clickSettled(coachSide.page, '#publish-sponsor');
      await expect(coachSide.page.locator('#editor-confirm #publish-confirm')).toBeVisible();
      await expect(coachSide.page.locator('#publish-summary')).toContainText("'s draft: changed website");
      await clickSettled(coachSide.page, '#publish-confirm');
      await expectToastContaining(coachSide.page, 'Published.');
      await expect(coachSide.page.locator('#draft-banner')).toHaveCount(0);
      const seen = await visit(browser);
      try {
        await expect(seen.page.locator(`main a[href^="${website}"]`)).toHaveCount(1);
      } finally {
        await seen.context.close();
      }
    } finally {
      try {
        if (path) await deleteSponsorAt(scriptedCoach.page, path);
      } finally {
        await scriptedCoach.context.close();
        await drafterSide.context.close();
        await coachSide.context.close();
      }
    }
  });

  test("without JavaScript a coach's Save draft, Publish and Delete work", async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const name = `E2E Coach No-script Sponsor ${stamp}`;
    const scriptedSide = await as(browser, 'coach');
    const { context, page } = await as(browser, 'coach', false);
    let path = '';
    try {
      // Made with scripts (the list's New sponsor moves the tab to the
      // editor); everything after it without.
      await gotoSettled(scriptedSide.page, '/admin/sponsors');
      await clickSettled(scriptedSide.page, '#new-sponsor');
      await scriptedSide.page.waitForURL(/\/admin\/sponsors\/\d+$/);
      path = new URL(scriptedSide.page.url()).pathname;

      await gotoSettled(page, path);
      await expect(page.locator('#save-draft')).toBeEnabled();
      await submitForm(page, [['#sponsor-name', name]], '#save-draft');
      await expectToast(page, 'Submitted for review.');

      await clickSettled(page, '#publish-sponsor');
      await expect(page.locator('#editor-confirm #publish-confirm')).toBeVisible();
      await clickSettled(page, '#publish-confirm');
      await expectToastContaining(page, 'Published.');
      const seen = await visit(browser);
      try {
        await expect(seen.page.locator('main')).toContainText(name);
      } finally {
        await seen.context.close();
      }

      await clickSettled(page, '#delete-sponsor');
      await expect(page.locator('#editor-confirm #delete-sponsor-confirm')).toBeVisible();
      await clickSettled(page, '#delete-sponsor-confirm');
      // The sponsors list, drawn in the post's own answer (without scripts
      // the address stays the form's).
      await expect(page.locator('#new-sponsor')).toBeVisible();
      await expect(page.locator(`main a[href$="${path}"]`)).toHaveCount(0);
      path = '';
    } finally {
      try {
        if (path) await deleteSponsorAt(scriptedSide.page, path);
      } finally {
        await scriptedSide.context.close();
        await context.close();
      }
    }
  });

  test('the Sponsors list sets the order within a tier: a drag, the keyboard, and Move up without JavaScript', async ({
    browser,
  }) => {
    test.setTimeout(180_000);
    // Two sponsors of this test's own, published into Business (last there),
    // and a third published into Education, the other tier a drag must not
    // reach. Only their order relative to each other is checked: other specs
    // add sponsors (at the end) meanwhile, and a move here is placed between
    // the sponsors drawn either side of it, which nobody else moves.
    const stamp = Date.now().toString(36);
    const first = `E2E Order A ${stamp}`;
    const second = `E2E Order B ${stamp}`;
    const elsewhere = `E2E Order C ${stamp}`;
    const { context, page } = await as(browser, 'coach');
    const paths: string[] = [];
    try {
      for (const name of [first, second]) {
        paths.push(await newSponsor(page, name));
        await publish(page);
      }
      paths.push(await newSponsor(page, elsewhere));
      await page.locator('#sponsor-tier').selectOption('Education');
      await publish(page);
      const idOf = (path: string) => path.split('/').pop()!;
      const a = idOf(paths[0]);
      const b = idOf(paths[1]);
      const c = idOf(paths[2]);

      await gotoSettled(page, '/admin/sponsors');
      await scripted(page);
      await expect(page.locator('#sponsors-order-note')).toHaveText(
        'Sponsors appear on the site in this order within each tier.',
      );
      const table = page.locator('#sponsors-tier-business');
      await expect(table.locator('caption')).toHaveText('Business');
      // Each tier is headed by its name, reachable by heading.
      await expect(page.locator('#sponsors-tier-business-heading')).toHaveText('Business');
      await expect(page.getByRole('heading', { level: 2, name: 'Business', exact: true })).toBeVisible();
      await expect(page.getByRole('heading', { level: 2, name: 'Education', exact: true })).toBeVisible();
      expect(await page.locator('main th').allTextContents()).not.toContain('Tier');
      const listed = () =>
        table.locator('tr[data-sponsor-id]').evaluateAll((rows) => rows.map((r) => r.getAttribute('data-sponsor-id')));
      const adjacent = (order: (string | null)[], x: string, y: string) => order.indexOf(y) - order.indexOf(x) === 1;
      expect(adjacent(await listed(), a, b)).toBe(true);

      const grip = (id: string) => page.locator(`#sponsors-grip-${id}`);
      await expect(grip(b)).toHaveAccessibleName(`Move ${second}`);
      await expect(page.locator(`#sponsors-up-${b}`)).toHaveAccessibleName(`Move ${second} up`);

      // B dragged above A.
      await grip(b).scrollIntoViewIfNeeded();
      const from = (await grip(b).boundingBox())!;
      await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2);
      await page.mouse.down();
      await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2 - 10, { steps: 3 });
      const target = (await page.locator(`#sponsors-row-${a}`).boundingBox())!;
      await page.mouse.move(target.x + target.width / 2, target.y + target.height * 0.2, { steps: 12 });
      await expect(page.locator('body > .sponsors-drop-bar')).toBeVisible();
      await page.mouse.up();
      await expectToastContaining(page, `Moved ${second} to position `);
      await expect.poll(async () => adjacent(await listed(), b, a)).toBe(true);
      await expect(grip(b)).toBeFocused();

      // A visitor sees the list's order.
      let seen = await visit(browser);
      try {
        const names = await cardsUnder(seen.page, 'Business').allTextContents();
        const at = (name: string) => names.findIndex((n) => n.includes(name));
        expect(at(first) - at(second)).toBe(1);
      } finally {
        await seen.context.close();
      }

      // From the keyboard: Space lifts, Down moves one place, Enter drops.
      await page.keyboard.press('Space');
      await expect(page.locator(`#sponsors-row-${b}.is-drag-origin`)).toBeVisible();
      await page.keyboard.press('ArrowDown');
      await expect(page.locator('#drag-status')).toContainText('Business');
      await page.keyboard.press('Enter');
      await expect.poll(async () => adjacent(await listed(), a, b)).toBe(true);
      await expect(grip(b)).toBeFocused();

      // Let go over another tier's table: nothing is offered, nothing moves.
      const other = page.locator(`#sponsors-tier-education #sponsors-row-${c}`);
      await expect(other).toBeVisible();
      const educationOrder = () =>
        page
          .locator('#sponsors-tier-education tr[data-sponsor-id]')
          .evaluateAll((rows) => rows.map((r) => r.getAttribute('data-sponsor-id')));
      const educationBefore = await educationOrder();
      await grip(b).scrollIntoViewIfNeeded();
      const start = (await grip(b).boundingBox())!;
      await page.mouse.move(start.x + start.width / 2, start.y + start.height / 2);
      await page.mouse.down();
      await page.mouse.move(start.x + start.width / 2, start.y + start.height / 2 - 10, { steps: 3 });
      await other.scrollIntoViewIfNeeded();
      const over = (await other.boundingBox())!;
      await page.mouse.move(over.x + over.width / 2, over.y + over.height * 0.2, { steps: 12 });
      await expect(page.locator('body > .sponsors-drop-bar')).toBeHidden();
      await page.mouse.up();
      await waitForDomQuiet(page);
      expect(adjacent(await listed(), a, b)).toBe(true);
      expect(await educationOrder()).toEqual(educationBefore);
      expect(await page.locator(`#sponsors-tier-business #sponsors-row-${b}`).count()).toBe(1);

      // Without JavaScript: no grip, and Move up posts.
      const plain = await as(browser, 'coach', false);
      try {
        await gotoSettled(plain.page, '/admin/sponsors');
        await expect(plain.page.locator('[data-sponsors-grip]')).toHaveCount(0);
        await submitForm(plain.page, [], `#sponsors-up-${b}`);
        await expectToast(plain.page, `Moved ${second} up.`);
        await expect
          .poll(async () =>
            adjacent(
              await plain.page
                .locator('#sponsors-tier-business tr[data-sponsor-id]')
                .evaluateAll((rows) => rows.map((r) => r.getAttribute('data-sponsor-id'))),
              b,
              a,
            ),
          )
          .toBe(true);
      } finally {
        await plain.context.close();
      }

      // History says what happened, with no Revert.
      await gotoSettled(page, '/admin/history');
      const row = page.locator('main tr', { hasText: 'Reordered the sponsors' }).first();
      await expect(row).toContainText('The order is set on the Sponsors list.');
    } finally {
      try {
        for (const path of paths) await deleteSponsorAt(page, path);
      } finally {
        await context.close();
      }
    }
  });

  test("a drafter moves only a sponsor not on the site; a live one's move is refused", async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const live = `E2E Order Live ${stamp}`;
    const coachSide = await as(browser, 'coach');
    const { context, page } = await as(browser, 'drafter');
    const paths: string[] = [];
    try {
      paths.push(await newSponsor(coachSide.page, live));
      await publish(coachSide.page);
      // Not on site: made by the coach, never published.
      await gotoSettled(coachSide.page, '/admin/sponsors');
      await clickSettled(coachSide.page, '#new-sponsor');
      await coachSide.page.waitForURL(/\/admin\/sponsors\/\d+$/);
      paths.push(new URL(coachSide.page.url()).pathname);
      const liveId = paths[0].split('/').pop()!;
      const newId = paths[1].split('/').pop()!;

      await gotoSettled(page, '/admin/sponsors');
      await scripted(page);
      await expect(page.locator(`#sponsors-grip-${liveId}`)).toHaveCount(0);
      await expect(page.locator(`#sponsors-up-${liveId}`)).toHaveCount(0);
      await expect(page.locator(`#sponsors-grip-${newId}`)).toBeVisible();

      // Their sponsor one place up, from the keyboard.
      await page.locator(`#sponsors-grip-${newId}`).focus();
      await page.keyboard.press('Space');
      await page.keyboard.press('ArrowUp');
      await page.keyboard.press('Enter');
      await expectToastContaining(page, 'Moved Untitled sponsor to position ');

      // A forged report moving the live sponsor: refused, said in place.
      const build = (await page.locator('#sponsors-tier-business').getAttribute('data-sponsors-build'))!;
      await page.evaluate(
        ([id, b]) => (window as unknown as { ntrSponsorsDrop: (...a: unknown[]) => void }).ntrSponsorsDrop('Business', id, 0, b),
        [liveId, build] as const,
      );
      await expect(page.locator('#sponsor-list-summary')).toContainText(
        'That sponsor is on the site now; only a coach can move it.',
      );
    } finally {
      try {
        for (const path of paths) await deleteSponsorAt(coachSide.page, path);
      } finally {
        await coachSide.context.close();
        await context.close();
      }
    }
  });
});
