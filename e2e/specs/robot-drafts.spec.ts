import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  robotDraftsAdminClaimLinkFile,
  robotDraftsAdminCredentials,
  robotDraftsAdminStateFile,
  robotDraftsStateFile,
} from '../playwright.config';
import { CLAIM_LINK, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import { clickSettled, expectAllSaved, gotoSettled, markUnscripted, setForm, submitForm } from '../wt-helpers';
import { newestTrayPhotoOf, workingCopyOf } from '../draft-fixtures';
import { removeUnusedImage } from '../media-cleanup';
import { deleteRobotAt } from '../robot-editor';
import { scanBothSchemes } from '../axe-scan';

// The robot editor on drafts (drafts Part B): Submit for review writes the robot's
// draft and never the live robot; a new robot is Not on site (its page the
// ordinary 404) until a coach publishes it; its hero is placed from the tray
// with its alt text; its gallery is the album its slug names, edited in the
// draft; and a stale second Save draft is refused with the typing kept.
//
// Every robot here is one the test makes and deletes. Every account signs in
// once (a username may sign in ten times an hour) and each test opens a
// browser from that saved sign-in. Serial, retries 0: the first test spends
// this file's own single-use claim link.
test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-robot-drafts-secret';
const members = freshMembers({ prefix: 'e2e-rdraft-', adminStateFile: robotDraftsAdminStateFile, password: PASSWORD });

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
  const context = await browser.newContext({ storageState: robotDraftsStateFile(who), javaScriptEnabled });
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
  await expect(page.locator('#photo-tray-live')).toContainText('Added 1 photo.', { timeout: 20_000 });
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

// Choose the tray photo `key` in the open picker and write its words.
async function placeFromTray(page: Page, key: string, words: { alt: string; caption?: string }) {
  const picker = page.locator('dialog#picker-dialog[open]');
  await expect(picker).toBeVisible();
  const tile = picker.locator('.picker-grid > li > button', { hasText: key });
  await expect(tile).toContainText('Not yet on the site');
  await clickSettled(page, tile);
  await clickSettled(page, '#picker-use');
  await expect(picker.locator('#placement-alt')).toBeVisible();
  await picker.locator('#placement-alt').fill(words.alt);
  if (words.caption !== undefined) {
    await picker.locator('#placement-caption').fill(words.caption);
  }
  await clickSettled(page, '#placement-done');
  await expect(picker).toHaveCount(0);
}

// As the coach `page` is signed in as: a new robot (Not on site), named and
// slugged in its editor, nothing saved. Returns its editor's path.
async function newRobot(page: Page, fields: { name: string; slug: string }) {
  await gotoSettled(page, '/admin/robots');
  await clickSettled(page, '#new-robot');
  await page.waitForURL(/\/admin\/robots\/\d+$/);
  const path = new URL(page.url()).pathname;
  await gotoSettled(page, path);
  await scripted(page);
  await setForm(page, [
    ['#robot-name', fields.name],
    ['#robot-slug', fields.slug],
  ]);
  return path;
}

// The robot editor's Publish… and its confirmation's Publish (scripted).
async function publish(page: Page) {
  await clickSettled(page, '#publish-robot');
  await expect(page.locator('dialog#editor-dialog[open] #publish-confirm')).toBeVisible();
  await clickSettled(page, '#publish-confirm');
  await expect(page.locator('#robot-editor-live')).toContainText('Published.');
}

// What a visitor (no session) gets at /robots/<slug>.
async function visit(browser: Browser, slug: string) {
  const context = await browser.newContext();
  const page = await context.newPage();
  const response = await gotoSettled(page, `/robots/${slug}`);
  return { context, page, status: response?.status() };
}

// The album entries a published draft wrote under `album`, through /admin/media.
async function removeAlbumEntries(page: Page, album: string) {
  await gotoSettled(page, '/admin/media');
  const remove = page.locator(`[id^="item-delete-"][id$="--${album}"]`);
  while ((await remove.count()) > 0) {
    const before = await remove.count();
    await clickSettled(page, remove.first());
    // Delete… asks first (the popup, or the row without scripts).
    await clickSettled(page, page.locator('button[id^="item-delete-confirm-"][id$="-action"]:visible'));
    await expect(remove).toHaveCount(before - 1);
  }
}

test.describe('Robot drafts', () => {
  let coach: Account;
  let drafter: Account;

  test.afterAll(async ({ browser }) => {
    test.setTimeout(60_000 + members.count() * 8_000);
    await members.deleteAll(browser);
  });

  test('the robot-drafts admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(robotDraftsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, robotDraftsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, robotDraftsAdminCredentials);
    await page.context().storageState({ path: robotDraftsAdminStateFile });
  });

  test('a coach and a drafter are made and signed in once', async ({ browser }) => {
    test.setTimeout(120_000);
    coach = await members.create(browser, 'coach', 'Coach');
    drafter = await members.create(browser, 'ava');
    const admin = await members.adminPage(browser);
    try {
      const id = await openManagePage(admin.page, drafter.username);
      await clickSettled(admin.page, `#content-drafter-${id}`);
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
        await context.storageState({ path: robotDraftsStateFile(who) });
      } finally {
        await context.close();
      }
    }
  });

  test('a new robot is Not on site until published', async ({ browser }) => {
    test.setTimeout(90_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-rdraft-new-${stamp}`;
    const name = `E2E New Robot ${stamp}`;
    const { context, page } = await as(browser, 'coach');
    let path = '';
    try {
      path = await newRobot(page, { name, slug });
      await expect(page.locator('.editor-title-pills')).toContainText('Not on site');
      await expect(page.locator('#robot-state-text')).toHaveText('Not on site');
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#robot-editor-live')).toHaveText('Submitted for review.');
      await expect(page.locator('#draft-banner-text')).toContainText('This robot is not on the site yet.');

      // The list says so in words (the row is the live robot's, under the
      // name and slug it was created with).
      await gotoSettled(page, '/admin/robots');
      const row = page.locator('main tr').filter({ has: page.locator(`a[href$="${path}"]`) });
      await expect(row.locator('.robot-row-state')).toHaveText('Not on site, with a draft');

      // A visitor: the ordinary 404, and the drafted name nowhere.
      let seen = await visit(browser, slug);
      try {
        expect(seen.status).toBe(404);
        await expect(seen.page.locator('main')).not.toContainText(name);
      } finally {
        await seen.context.close();
      }

      // The preview shows it, inside its frame.
      await gotoSettled(page, `${path}/preview`);
      await expect(page.locator('#preview-note h2')).toHaveText('Preview of a draft — not on the site');
      await expect(page.locator('main h1')).toContainText(name);
      await scanBothSchemes(page, "a robot's draft preview");

      await gotoSettled(page, path);
      await scripted(page);
      await expect(page.locator('#publish-robot')).toHaveText('Publish draft…');
      await publish(page);
      await expect(page.locator('.editor-title-pills')).toContainText('Live');
      await expect(page.locator('#draft-banner')).toHaveCount(0);

      seen = await visit(browser, slug);
      try {
        expect(seen.status).toBe(200);
        await expect(seen.page.locator('main h1')).toContainText(name);
      } finally {
        await seen.context.close();
      }
      await gotoSettled(page, '/admin/robots');
      await expect(row.locator('.robot-row-state')).toHaveText('Live');
      await expect(row).toContainText(slug);

      // Unpublish… with something typed: the typing goes into the draft
      // first, and the rebuilt form is clean (nothing left to ask about).
      await gotoSettled(page, path);
      await scripted(page);
      await setForm(page, [['#robot-season', 'Typed before Unpublish']]);
      await clickSettled(page, '#unpublish-robot');
      await clickSettled(page, page.locator('dialog#editor-dialog[open] #unpublish-confirm'));
      await expect(page.locator('#robot-editor-live')).toContainText('Saved your changes to the draft. Unpublished.');
      await expect(page.locator('.editor-title-pills')).toContainText('Not on site');
      await expect(page.locator('#robot-season')).toHaveValue('Typed before Unpublish');
      await expect(page.locator('#discard-mine')).toBeHidden();
      await expect(page.locator('#editor-bar-status')).toHaveText('All changes saved');
      await expect(page.locator('#draft-banner')).toBeVisible();
    } finally {
      try {
        if (path) await deleteRobotAt(page, path);
      } finally {
        await context.close();
      }
    }
  });

  // The Markdown toolbar on a robot's three text fields (ui::md_editor): a
  // press is typing (stored as it goes, Ctrl+Z takes it back), and the
  // field's Preview is what the robot's page draws.
  test("a robot's description: a toolbar press is stored, Ctrl+Z undoes it, and Preview is the page's rendering", async ({
    browser,
  }) => {
    test.setTimeout(90_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-rdraft-md-${stamp}`;
    const { context, page } = await as(browser, 'coach');
    let path = '';
    try {
      path = await newRobot(page, { name: `E2E Markdown Robot ${stamp}`, slug });
      for (const field of ['robot-description', 'robot-specs', 'robot-awards']) {
        await expect(page.locator(`#${field}-toolbar[role="toolbar"] button[data-md-action]`)).toHaveCount(8);
      }
      const description = page.locator('#robot-description');
      await description.fill('Built **fast** with [plans](https://example.org/plans) and _care_.');
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#robot-editor-live')).toHaveText('Submitted for review.');
      await expect(page.locator('#discard-mine')).toBeHidden();

      // Italic over "Built": a toolbar press is a change, stored.
      await description.focus();
      await description.evaluate((el) => (el as HTMLTextAreaElement).setSelectionRange(0, 5));
      await page.locator('#robot-description-italic').click();
      await expect(description).toHaveValue('*Built* **fast** with [plans](https://example.org/plans) and _care_.');
      await expect(page.locator('#discard-mine')).toBeVisible({ timeout: 15_000 });
      await page.keyboard.press('ControlOrMeta+z');
      await expect(description).toHaveValue('Built **fast** with [plans](https://example.org/plans) and _care_.');
      // Typed back to the draft: the copy ends.
      await expect(page.locator('#discard-mine')).toBeHidden({ timeout: 15_000 });

      await clickSettled(page, '#robot-description-preview-tab');
      const previewed = page.locator('#robot-description-preview .md-preview-body');
      await expect(previewed.locator('strong')).toHaveText('fast');
      const html = await previewed.innerHTML();

      // The draft's preview page draws the description with the same markup.
      await gotoSettled(page, `${path}/preview`);
      const drawn = page.locator('main .prose', { hasText: 'Built' }).first();
      await expect(drawn.locator('strong')).toHaveText('fast');
      expect(await drawn.innerHTML()).toBe(html);
    } finally {
      try {
        if (path) await deleteRobotAt(page, path);
      } finally {
        await context.close();
      }
    }
  });

  test('a gallery photo added in the draft appears only after publish', async ({ browser }) => {
    test.setTimeout(150_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-rdraft-gallery-${stamp}`;
    const name = `E2E Gallery Robot ${stamp}`;
    const alt = `The robot at the pit ${stamp}`;
    const caption = `Week one ${stamp}`;
    const { context, page } = await as(browser, 'coach');
    let path = '';
    let photo: { key: string; file: string } | undefined;
    let albumPublished = false;

    const visitorSees = async (shown: boolean) => {
      const seen = await visit(browser, slug);
      try {
        expect(seen.status).toBe(200);
        await expect(seen.page.locator(`main img[alt="${alt}"]`)).toHaveCount(shown ? 1 : 0);
        await expect(seen.page.locator('main figcaption', { hasText: caption })).toHaveCount(shown ? 1 : 0);
      } finally {
        await seen.context.close();
      }
    };

    try {
      path = await newRobot(page, { name, slug });
      await publish(page);
      await visitorSees(false);

      await uploadToTray(page, 'gallery.jpg');
      photo = newestTrayPhotoOf(coach.username);
      await gotoSettled(page, path);
      await scripted(page);
      const photos = page.locator('#robot-gallery-album-photos');
      await expect(photos).toHaveText('No photos in this album yet.');
      await clickSettled(page, '#robot-gallery-album-add');
      await placeFromTray(page, photo.key, { alt, caption });
      await expect(page.locator('#robot-editor-live')).toHaveText(
        'Added to your changes. It goes on the site when the robot is published.',
      );
      await expect(photos).toContainText('Added, not on the site yet');
      await expect(photos).toContainText(caption);
      await expect(photos.locator(`li button[data-album-key="${photo.key}"] img`)).toHaveAttribute(
        'src',
        new RegExp(`/unlisted/tray/${photo.file}$`),
      );
      await scanBothSchemes(page, "a robot's gallery with a photo added in the draft");

      // Not public: the robot's page has no gallery yet.
      await visitorSees(false);
      // In the coach's own copy until it is submitted for review.
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#robot-editor-live')).toHaveText('Submitted for review.');
      // The preview shows the draft's gallery.
      await gotoSettled(page, `${path}/preview`);
      await expect(page.locator(`main img[alt="${alt}"]`)).toBeVisible();

      await gotoSettled(page, path);
      await scripted(page);
      await publish(page);
      albumPublished = true;
      await expect(photos).not.toContainText(/Added, not on the site yet|still on the site until published/);
      await visitorSees(true);
    } finally {
      try {
        if (albumPublished) await removeAlbumEntries(page, slug);
        if (path) await deleteRobotAt(page, path);
        if (photo) {
          if (albumPublished) {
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

  test('a second Submit over a newer one is refused and keeps the typing', async ({ browser }) => {
    test.setTimeout(90_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-rdraft-stale-${stamp}`;
    const first = await as(browser, 'coach');
    const second = await as(browser, 'coach');
    let path = '';
    try {
      path = await newRobot(first.page, { name: `E2E Stale Robot ${stamp}`, slug });
      await clickSettled(first.page, '#save-draft');
      await expect(first.page.locator('#robot-editor-live')).toHaveText('Submitted for review.');

      // Both open the draft; the first saves again, then the second saves.
      await gotoSettled(second.page, path);
      await scripted(second.page);
      await first.page.locator('#robot-season').fill('Saved first');
      await clickSettled(first.page, '#save-draft');
      await expect(first.page.locator('#robot-editor-live')).toHaveText('Submitted for review.');

      await second.page.locator('#robot-season').fill('Typed second');
      await clickSettled(second.page, '#save-draft');
      await expect(second.page.locator('#robot-editor-summary')).toHaveText(
        'This robot changed since you started editing. Discard your changes to start again from the current version.',
      );
      await expect(second.page.locator('#robot-season')).toHaveValue('Typed second');

      // Both tabs are the one coach: Discard my changes in the second, as
      // the sentence says, starts again from the current version.
      await clickSettled(second.page, '#discard-mine');
      await clickSettled(second.page, '#discard-mine-confirm');
      await expect(second.page.locator('#discard-mine')).toBeHidden();

      // The draft is the first one's.
      await gotoSettled(first.page, path);
      await expect(first.page.locator('#robot-season')).toHaveValue('Saved first');
    } finally {
      try {
        if (path) await deleteRobotAt(first.page, path);
      } finally {
        await first.context.close();
        await second.context.close();
      }
    }
  });

  // Publish… asks about the coach's own typing, but hands it to the shared
  // draft only on the question's Publish: Keep editing leaves the drafter's
  // submitted draft as it was and the coach's copy private.
  test("Publish… cancelled keeps the coach's changes private and the drafter's draft as it was", async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-rdraft-cancel-${stamp}`;
    const drafted = `Drafter's season ${stamp}`;
    const typed = `Coach's season ${stamp}`;
    const coachSide = await as(browser, 'coach');
    const drafterSide = await as(browser, 'drafter');
    let path = '';
    try {
      path = await newRobot(coachSide.page, { name: `E2E Cancel Robot ${stamp}`, slug });
      await publish(coachSide.page);

      // The drafter submits a draft.
      await gotoSettled(drafterSide.page, path);
      await scripted(drafterSide.page);
      await setForm(drafterSide.page, [['#robot-season', drafted]]);
      await clickSettled(drafterSide.page, '#save-draft');
      await expect(drafterSide.page.locator('#robot-editor-live')).toHaveText('Submitted for review.');

      // The coach types over it, asks to publish, and keeps editing.
      const page = coachSide.page;
      await gotoSettled(page, path);
      await scripted(page);
      await setForm(page, [['#robot-season', typed]]);
      await expectAllSaved(page);
      await clickSettled(page, '#publish-robot');
      const dialog = page.locator('dialog#editor-dialog[open]');
      await expect(dialog.locator('#publish-confirm')).toBeVisible();
      await expect(dialog.locator('#publish-summary')).toHaveText('Changed season');
      await clickSettled(page, dialog.locator('#confirm-keep'));
      await expect(dialog).toHaveCount(0);
      await expect(page.locator('#robot-season')).toHaveValue(typed);
      expect(workingCopyOf(coach.username, 'robot')).toContain(typed);

      // The drafter's draft is untouched: their editor still shows it.
      await gotoSettled(drafterSide.page, path);
      await expect(drafterSide.page.locator('#robot-season')).toHaveValue(drafted);

      // Publish… then Publish: the coach's typing goes live, and no copy is left.
      await publish(page);
      await expect(page.locator('#robot-season')).toHaveValue(typed);
      expect(workingCopyOf(coach.username, 'robot')).toBeNull();
      const seen = await visit(browser, slug);
      try {
        await expect(seen.page.locator('main')).toContainText(typed);
      } finally {
        await seen.context.close();
      }
    } finally {
      try {
        if (path) await deleteRobotAt(coachSide.page, path);
      } finally {
        await coachSide.context.close();
        await drafterSide.context.close();
      }
    }
  });

  test('a drafter drafts a robot with a tray hero photo and alt text; the visitor sees nothing; a coach publishes; the visitor sees it', async ({
    browser,
  }) => {
    test.setTimeout(150_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-rdraft-hero-${stamp}`;
    const name = `E2E Hero Robot ${stamp}`;
    const alt = `The robot lifting a cone ${stamp}`;
    const coachSide = await as(browser, 'coach');
    const drafterSide = await as(browser, 'drafter');
    let path = '';
    let photo: { key: string; file: string } | undefined;
    let published = false;

    const visitorSeesHero = async (shown: boolean) => {
      const seen = await visit(browser, slug);
      try {
        expect(seen.status).toBe(200);
        await expect(seen.page.locator(`main img[alt="${alt}"]`)).toHaveCount(shown ? 1 : 0);
        await expect(seen.page.locator('main img[src*="/unlisted/"]')).toHaveCount(0);
      } finally {
        await seen.context.close();
      }
    };

    try {
      // The coach: a live robot with no hero.
      path = await newRobot(coachSide.page, { name, slug });
      await publish(coachSide.page);
      await visitorSeesHero(false);

      // The drafter: a photo in the tray, placed as the hero with its words.
      const page = drafterSide.page;
      await uploadToTray(page, 'hero.jpg');
      photo = newestTrayPhotoOf(drafter.username);
      await gotoSettled(page, path);
      await scripted(page);
      await expect(page.locator('#publish-robot')).toHaveCount(0);
      await expect(page.locator('#delete-robot')).toHaveCount(0);
      await clickSettled(page, '#robot-hero-asset-key-choose');
      await placeFromTray(page, photo.key, { alt });
      await expect(page.locator('#robot-hero-asset-key')).toHaveValue(photo.key);
      await expect(page.locator('#robot-hero-alt')).toHaveValue(alt);
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#robot-editor-live')).toHaveText('Submitted for review.');

      await visitorSeesHero(false);

      // The coach publishes the drafter's draft.
      await gotoSettled(coachSide.page, path);
      await scripted(coachSide.page);
      await clickSettled(coachSide.page, '#publish-robot');
      await expect(coachSide.page.locator('#publish-photos img')).toHaveAttribute('alt', alt);
      await clickSettled(coachSide.page, '#publish-confirm');
      await expect(coachSide.page.locator('#robot-editor-live')).toContainText('Published.');
      published = true;
      await visitorSeesHero(true);
    } finally {
      try {
        if (path) await deleteRobotAt(coachSide.page, path);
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

  test("without JavaScript the drafter's Save draft and the coach's publish work", async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-rdraft-nojs-${stamp}`;
    const name = `E2E No-script Robot ${stamp}`;
    const scriptedCoach = await as(browser, 'coach');
    const drafterSide = await as(browser, 'drafter', false);
    const coachSide = await as(browser, 'coach', false);
    let path = '';
    try {
      path = await newRobot(scriptedCoach.page, { name, slug });
      await publish(scriptedCoach.page);

      // The drafter, without scripts: Save draft is always enabled.
      await gotoSettled(drafterSide.page, path);
      await expect(drafterSide.page.locator('#save-draft')).toBeEnabled();
      await submitForm(drafterSide.page, [['#robot-season', `Drafted without scripts ${stamp}`]], '#save-draft');
      await expect(drafterSide.page.locator('#robot-editor-live')).toHaveText('Submitted for review.');
      await expect(drafterSide.page.locator('#draft-banner')).toBeVisible();

      // The coach, without scripts: Publish… asks in the page, then publishes.
      await gotoSettled(coachSide.page, path);
      await clickSettled(coachSide.page, '#publish-robot');
      await expect(coachSide.page.locator('#editor-confirm #publish-confirm')).toBeVisible();
      await clickSettled(coachSide.page, '#publish-confirm');
      await expect(coachSide.page.locator('#robot-editor-live')).toContainText('Published.');

      const seen = await visit(browser, slug);
      try {
        await expect(seen.page.locator('main')).toContainText(`Drafted without scripts ${stamp}`);
      } finally {
        await seen.context.close();
      }
    } finally {
      try {
        if (path) await deleteRobotAt(scriptedCoach.page, path);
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
    const slug = `e2e-rdraft-coach-nojs-${stamp}`;
    const name = `E2E Coach No-script ${stamp}`;
    const scriptedSide = await as(browser, 'coach');
    const { context, page } = await as(browser, 'coach', false);
    let path = '';
    try {
      // Made with scripts (the list's New robot moves the tab to the editor);
      // everything after it without.
      await gotoSettled(scriptedSide.page, '/admin/robots');
      await clickSettled(scriptedSide.page, '#new-robot');
      await scriptedSide.page.waitForURL(/\/admin\/robots\/\d+$/);
      path = new URL(scriptedSide.page.url()).pathname;

      await gotoSettled(page, path);
      await expect(page.locator('#save-draft')).toBeEnabled();
      await submitForm(
        page,
        [
          ['#robot-name', name],
          ['#robot-slug', slug],
        ],
        '#save-draft',
      );
      await expect(page.locator('#robot-editor-live')).toHaveText('Submitted for review.');

      await clickSettled(page, '#publish-robot');
      await expect(page.locator('#editor-confirm #publish-confirm')).toBeVisible();
      await clickSettled(page, '#publish-confirm');
      await expect(page.locator('#robot-editor-live')).toContainText('Published.');
      const seen = await visit(browser, slug);
      try {
        expect(seen.status).toBe(200);
      } finally {
        await seen.context.close();
      }

      await clickSettled(page, '#delete-robot');
      await expect(page.locator('#editor-confirm #delete-robot-confirm')).toBeVisible();
      await clickSettled(page, '#delete-robot-confirm');
      // The robots list, drawn in the post's own answer (without scripts the
      // address stays the form's).
      await expect(page.locator('#new-robot')).toBeVisible();
      await expect(page.locator(`main a[href$="${path}"]`)).toHaveCount(0);
      path = '';
    } finally {
      try {
        if (path) await deleteRobotAt(scriptedSide.page, path);
      } finally {
        await scriptedSide.context.close();
        await context.close();
      }
    }
  });
  // Typing is kept as this person's working copy, never the draft; Preview
  // shows it, and Back to the editor brings it back.
  test('typing is kept as a private copy: Preview asks nothing, no draft, and Back brings it back', async ({
    browser,
  }) => {
    test.setTimeout(90_000);
    const stamp = Date.now().toString(36);
    const name = `E2E Previewed Robot ${stamp}`;
    const { context, page } = await as(browser, 'coach');
    const asked: string[] = [];
    page.on('dialog', async (dialog) => {
      asked.push(`${dialog.type()}: ${dialog.message()}`);
      await dialog.dismiss();
    });
    let path = '';
    try {
      // A new robot has no draft.
      path = await newRobot(page, { name, slug: `e2e-rdraft-preview-${stamp}` });
      await expectAllSaved(page);
      await expect(page.locator('#discard-mine')).toBeVisible();
      await clickSettled(page, '#preview-draft');
      await page.waitForURL(new RegExp(`${path}/preview$`));
      await expect(page.locator('#preview-note h2')).toHaveText('Preview of your changes — not on the site');
      await expect(page.locator('main')).toContainText(name);
      expect(asked).toEqual([]);

      // Not a draft: the drafts list does not name it.
      const other = await context.newPage();
      await gotoSettled(other, '/admin/worklists/drafts');
      await expect(other.locator(`main a[href$="${path}"]`)).toHaveCount(0);
      await expect(other.locator('main')).not.toContainText(name);
      await other.close();

      await page.evaluate(() => window.history.back());
      await expect(page).toHaveURL(new RegExp(`${path}$`));
      await expect(page.locator('#unsaved-note-text')).toContainText("aren't submitted yet.");
      await expect(page.locator('#robot-name')).toHaveValue(name);
      await expect(page.locator('#editor-bar-status')).toHaveText('All changes saved');

      // Submit for review: the copy goes into the draft, and the note with it.
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#robot-editor-live')).toHaveText('Submitted for review.');
      await expect(page.locator('#unsaved-note')).toHaveCount(0);
      await gotoSettled(page, path);
      await scripted(page);
      await expect(page.locator('#unsaved-note')).toHaveCount(0);
      await expect(page.locator('#robot-name')).toHaveValue(name);
      expect(asked).toEqual([]);
    } finally {
      try {
        if (path) await deleteRobotAt(page, path);
      } finally {
        await context.close();
      }
    }
  });

  test('without JavaScript Preview stores the typing first, and Discard my changes asks in the page', async ({ browser }) => {
    test.setTimeout(90_000);
    const stamp = Date.now().toString(36);
    const scriptedSide = await as(browser, 'coach');
    const { context, page } = await as(browser, 'coach', false);
    let path = '';
    try {
      path = await newRobot(scriptedSide.page, { name: `E2E No-script Preview ${stamp}`, slug: `e2e-rdraft-npv-${stamp}` });
      await clickSettled(scriptedSide.page, '#save-draft');
      await expect(scriptedSide.page.locator('#robot-editor-live')).toHaveText('Submitted for review.');

      await gotoSettled(page, path);
      await submitForm(page, [['#robot-season', 'Typed without scripts']], '#preview-draft');
      await expect(page).toHaveURL(new RegExp(`${path}/preview$`));
      await expect(page.locator('main')).toContainText('Typed without scripts');

      await gotoSettled(page, path);
      await expect(page.locator('#unsaved-note-text')).toContainText("aren't submitted yet.");
      await expect(page.locator('#robot-season')).toHaveValue('Typed without scripts');

      await clickSettled(page, '#discard-mine');
      await expect(page.locator('#editor-confirm')).toContainText('Discard your changes? The draft is not affected.');
      await clickSettled(page, '#discard-mine-confirm');
      await expect(page.locator('#unsaved-note')).toHaveCount(0);
      await expect(page.locator('#robot-season')).toHaveValue('');
      await expect(page.locator('#robot-editor-live')).toHaveText('Discarded your changes. This is the draft.');
      // The draft is untouched.
      await expect(page.locator('#draft-banner')).toBeVisible();
    } finally {
      try {
        if (path) await deleteRobotAt(scriptedSide.page, path);
      } finally {
        await scriptedSide.context.close();
        await context.close();
      }
    }
  });
});
