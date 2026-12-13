import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  draftsVisitorAdminClaimLinkFile,
  draftsVisitorAdminCredentials,
  draftsVisitorAdminStateFile,
  draftsVisitorStateFile,
} from '../playwright.config';
import { CLAIM_LINK, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import { clickSettled, expectAllSaved, gotoSettled, setForm, submitForm, waitForDomQuiet } from '../wt-helpers';
import { newestTrayPhotoOf } from '../draft-fixtures';
import { deleteListedImage } from '../media-cleanup';
import { openSection } from '../sections';

// The release gates of drafts (drafts spec, "Anti-goals"):
//
// 1. Nothing a drafter or an uploader made reaches a visitor before someone
//    with publish rights publishes it: a new section, a tray photo placed in
//    it, a tray photo added to an album, and a page that is not on the site —
//    not in the page, not in the gallery, not in the nav, not at the tray
//    photo's /unlisted/tray/ address and not at the /asset/img/ address it
//    will have once listed. Then a coach publishes, and the visitor sees all
//    of it. Everything goes through the real editor, picker and publish.
// 2. A drafter reaches no coach-only route: each is the site's ordinary 404.
//
// The live page drafted here is one this spec makes and publishes, not the
// seeded FRC page: page-drafts.spec.ts drafts FRC in another worker, and a
// page has one shared draft.
//
// Every account signs in once (a username may sign in ten times an hour) and
// each test opens a browser from that saved sign-in. Serial, retries 0: the
// first test spends this file's own single-use claim link.
test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-drafts-visitor-secret';
const members = freshMembers({
  prefix: 'e2e-dvis-',
  adminStateFile: draftsVisitorAdminStateFile,
  password: PASSWORD,
});

// A 16 x 16 JPEG, for the tray.
const JPEG = Buffer.from(
  '/9j/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwzOko+MzZGNywtQFdBRkxOUlNSMj5aYVpQYEpRUk//wAALCAAQABABAREA/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/9oACAEBAAA/APMKKKK//9k=',
  'base64',
);

// Every admin path a drafter may not open (admin_routes.hpp's may_open): the
// ordinary 404, as for anyone without administer_site.
const COACH_ONLY = [
  '/admin/inbox',
  '/admin/inbox/all',
  '/admin/history',
  '/admin/media',
  '/admin/media/people',
  '/admin/media/people/staff/new',
  '/admin/media/people/alumni/new',
  '/admin/media/people/staff/0',
  '/admin/media/people/alumni/0',
  '/admin/media/tasks',
  '/admin/accounts',
  '/admin/worklists/missing',
  '/admin/worklists/unlisted',
  '/admin/worklists/unused',
  '/admin/worklists/needs-input',
  '/admin/worklists/problems',
  '/admin/worklists/descriptions',
  '/attendance/terminals',
];

// Paths that are no route at all, for a coach as much as a drafter: robots,
// sponsors and events open for a drafter (drafts Part B), their lists,
// editors and previews, while Publish, Unpublish and Delete stay a coach's
// and are presses, never paths of their own. Listed apart from COACH_ONLY
// because a coach's 404 here says nothing about the drafter's access; the
// unit table in tests/test_admin_routes.cpp is what pins the routing.
const NO_SUCH_PATH = ['/admin/robots/1/publish', '/admin/sponsors/1/delete', '/admin/events/1/unpublish', '/admin/robots/'];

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
async function as(browser: Browser, who: 'coach' | 'drafter' | 'uploader'): Promise<{ context: BrowserContext; page: Page }> {
  const context = await browser.newContext({ storageState: draftsVisitorStateFile(who) });
  return { context, page: await context.newPage() };
}

async function grant(browser: Browser, username: string, control: 'content-drafter' | 'photo-uploader') {
  const admin = await members.adminPage(browser);
  try {
    const id = await openManagePage(admin.page, username);
    await clickSettled(admin.page, `#${control}-switch-${id}`);
    await expect(manageStatus(admin.page)).toContainText(
      control === 'content-drafter' ? 'can now draft site content.' : 'can now upload photos.',
    );
  } finally {
    await admin.context.close();
  }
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

const gallerySection = (page: Page) =>
  page.locator('[data-section-list] > [data-section-index]').filter({ has: page.locator('[id$="-album-photos"]') });

// Deletes the page at `slug` through its editor (its draft with it), when it is there.
async function deletePageAt(page: Page, slug: string) {
  await gotoSettled(page, `/admin/pages/${slug}`);
  if ((await page.locator('#delete-page').count()) === 0) return;
  await clickSettled(page, '#delete-page');
  await clickSettled(page, '#delete-page-confirm');
  await page.waitForURL(/\/admin\/pages(\?|$)/);
  await waitForDomQuiet(page);
}

// Deletes the tray photo stored as `file` through the Photos tab, when it is there.
async function deleteTrayPhoto(page: Page, file: string) {
  await gotoSettled(page, '/admin/photos');
  await scripted(page);
  const card = page.locator('li.photo-tray-card').filter({ has: page.locator(`img[src$="/${file}"]`) });
  if ((await card.count()) === 0) return;
  await clickSettled(page, card.locator('button[id^="photo-delete-"]'));
  await clickSettled(page, '#photo-delete-action');
  await expect(card).toHaveCount(0);
}

test.describe('Drafts and visitors', () => {
  let accounts: { coach: Account; drafter: Account; uploader: Account } | undefined;

  test.afterAll(async ({ browser }) => {
    test.setTimeout(30_000 + members.count() * 8_000);
    await members.deleteAll(browser);
  });

  test('the drafts-visitor admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(draftsVisitorAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, draftsVisitorAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, draftsVisitorAdminCredentials);
    await page.context().storageState({ path: draftsVisitorAdminStateFile });
  });

  test('a coach, a drafter and an uploader are made, and each signs in once', async ({ browser }) => {
    test.setTimeout(180_000);
    const coach = await members.create(browser, 'coach', 'Coach');
    const drafter = await members.create(browser, 'drafter');
    await grant(browser, drafter.username, 'content-drafter');
    const uploader = await members.create(browser, 'uploader');
    await grant(browser, uploader.username, 'photo-uploader');
    for (const [who, account] of [
      ['coach', coach],
      ['drafter', drafter],
      ['uploader', uploader],
    ] as const) {
      const context = await newContext(browser);
      try {
        const page = await context.newPage();
        await signIn(page, account);
        await context.storageState({ path: draftsVisitorStateFile(who) });
      } finally {
        await context.close();
      }
    }
    accounts = { coach, drafter, uploader };
  });

  test('nothing a drafter or an uploader made reaches a visitor until a coach publishes it', async ({ browser }) => {
    test.setTimeout(240_000);
    expect(accounts, 'the accounts were not made').toBeDefined();
    const stamp = Date.now().toString(36);
    const liveSlug = `e2e-dvis-live-${stamp}`;
    const liveTitle = `E2E Drafts live ${stamp}`;
    const album = `e2e-dvis-album-${stamp}`;
    const heading = `Drafted section ${stamp}`;
    const body = `Words nobody has reviewed yet ${stamp}`;
    const sectionAlt = 'Students at the drafted section';
    const albumAlt = 'The drive team in the drafted album';
    const caption = `Drafted caption ${stamp}`;
    const newSlug = `e2e-dvis-new-${stamp}`;
    const newTitle = `E2E Drafts new ${stamp}`;
    const newBody = `A page nobody has published ${stamp}`;

    const coach = await as(browser, 'coach');
    const drafter = await as(browser, 'drafter');
    const uploader = await as(browser, 'uploader');
    const visitor = await newContext(browser);
    let liveCreated = '';
    let newPageLive = '';
    let sectionPhoto: { key: string; file: string } | undefined;
    let albumPhoto: { key: string; file: string } | undefined;
    let published = false;

    // What a visitor sees: `shown` false before the publish, true after.
    const visitorSees = async (shown: boolean) => {
      const v = await visitor.newPage();
      try {
        const live = await gotoSettled(v, `/${liveSlug}`);
        expect(live?.status()).toBe(200);
        const main = v.locator('main');
        await expect(main.locator('h1')).toHaveText(liveTitle);
        if (shown) {
          await expect(main.getByRole('heading', { name: heading })).toBeVisible();
          await expect(main).toContainText(body);
          await expect(main.locator(`img[alt="${sectionAlt}"]`)).toHaveAttribute(
            'src',
            new RegExp(`img/${sectionPhoto!.file}$`),
          );
          await expect(v.locator('.section-gallery figcaption', { hasText: caption })).toHaveCount(1);
          await expect(main.locator(`img[alt="${albumAlt}"]`)).toHaveAttribute(
            'src',
            new RegExp(`img/${albumPhoto!.file}$`),
          );
        } else {
          await expect(main).not.toContainText(heading);
          await expect(main).not.toContainText(body);
          await expect(main).not.toContainText(caption);
          await expect(main.locator(`img[alt="${sectionAlt}"]`)).toHaveCount(0);
          await expect(main.locator(`img[alt="${albumAlt}"]`)).toHaveCount(0);
          // The gallery's album is still empty, so the section is not drawn.
          await expect(v.locator('.section-gallery figure')).toHaveCount(0);
        }
        // The nav: the drafted page only once it is published.
        const navLink = v.locator(`#site-nav a[data-slug="${newSlug}"]`);
        if (shown) {
          await expect(navLink).toHaveText(newTitle);
        } else {
          await expect(navLink).toHaveCount(0);
          await expect(v.locator('#site-nav')).not.toContainText(newTitle);
        }
        // The drafted page, under its drafted slug and the one it was made with.
        const fresh = await gotoSettled(v, `/${newSlug}`);
        expect(fresh?.status()).toBe(shown ? 200 : 404);
        if (shown) {
          await expect(v.locator('main h1')).toHaveText(newTitle);
          await expect(v.locator('main')).toContainText(newBody);
        } else {
          await expect(v.locator('main h1')).toHaveText('Page not found');
          expect((await visitor.request.get(`/${newPageLive}`)).status()).toBe(404);
        }
        // The photos' addresses: never the tray to a visitor; the image list's
        // only once published.
        for (const photo of [sectionPhoto!, albumPhoto!]) {
          expect((await visitor.request.get(`/unlisted/tray/${photo.file}`)).status()).toBe(404);
          expect((await visitor.request.get(`/asset/img/${photo.file}`)).status()).toBe(shown ? 200 : 404);
        }
      } finally {
        await v.close();
      }
    };

    try {
      // The coach: a live page whose one section is a gallery naming an
      // album with nothing in it yet.
      await gotoSettled(coach.page, '/admin/pages');
      await clickSettled(coach.page, '#new-page');
      await coach.page.waitForURL(/\/admin\/pages\/new-page[^/]*$/);
      liveCreated = new URL(coach.page.url()).pathname.split('/').pop()!;
      await gotoSettled(coach.page, `/admin/pages/${liveCreated}`);
      await clickSettled(coach.page, '#add-section');
      await expect(coach.page.locator('#section-new-1-type')).toBeVisible();
      await gotoSettled(coach.page, `/admin/pages/${liveCreated}`);
      await openSection(coach.page, 'section-new-1');
      await scripted(coach.page);
      await setForm(coach.page, [
        ['#page-slug', liveSlug],
        ['#page-title', liveTitle],
        ['#page-nav-label', liveTitle],
        ['#section-new-1-type', { option: 'Gallery' }],
        ['#section-new-1-asset-key', album],
      ]);
      await clickSettled(coach.page, '#save-draft');
      await expect(coach.page.locator('#page-editor-live')).toHaveText('Submitted for review.');
      await clickSettled(coach.page, '#publish-page');
      await clickSettled(coach.page, '#publish-confirm');
      await expect(coach.page.locator('#page-editor-live')).toContainText('Published.');
      // Published under liveSlug: its generated new-page[-N] slug is free
      // again and may be another worker's page by the time this cleans up.
      liveCreated = '';

      // The uploader and the drafter each put a photo in the tray.
      await uploadToTray(uploader.page, 'section.jpg');
      sectionPhoto = newestTrayPhotoOf(accounts!.uploader.username);
      await uploadToTray(drafter.page, 'album.jpg');
      albumPhoto = newestTrayPhotoOf(accounts!.drafter.username);

      // The drafter, on the live page: a new section showing the uploader's
      // photo, then the drafter's photo added to the gallery's album.
      await gotoSettled(drafter.page, `/admin/pages/${liveSlug}`);
      await scripted(drafter.page);
      await clickSettled(drafter.page, '#add-section');
      await expect(drafter.page.locator('#section-new-1-type')).toBeVisible();
      await gotoSettled(drafter.page, `/admin/pages/${liveSlug}`);
      await scripted(drafter.page);
      await openSection(drafter.page, 'section-new-1');
      await setForm(drafter.page, [
        ['#section-new-1-heading', heading],
        ['#section-new-1-body', body],
      ]);
      await clickSettled(drafter.page, '#section-new-1-asset-key-choose');
      await placeFromTray(drafter.page, sectionPhoto.key, { alt: sectionAlt });
      await expect(drafter.page.locator('#section-new-1-asset-key')).toHaveValue(sectionPhoto.key);
      await clickSettled(drafter.page, '#save-draft');
      await expect(drafter.page.locator('#page-editor-live')).toHaveText('Submitted for review.');

      await openSection(drafter.page, (await gallerySection(drafter.page).getAttribute('id'))!);
      await clickSettled(drafter.page, gallerySection(drafter.page).locator('[id$="-album-add"]'));
      await placeFromTray(drafter.page, albumPhoto.key, { alt: albumAlt, caption });
      await expect(drafter.page.locator('#page-editor-live')).toHaveText(
        'Added to your changes. It goes on the site when the page is published.',
      );
      // The album add is in the drafter's own copy until they submit it.
      await clickSettled(drafter.page, '#save-draft');
      await expect(drafter.page.locator('#page-editor-live')).toHaveText('Submitted for review.');

      // Both are in the saved draft: a fresh load of the editor has them.
      await gotoSettled(drafter.page, `/admin/pages/${liveSlug}`);
      await scripted(drafter.page);
      await expect(drafter.page.locator('#section-new-1-heading')).toHaveValue(heading);
      await expect(drafter.page.locator('#section-new-1-asset-key')).toHaveValue(sectionPhoto.key);
      await expect(gallerySection(drafter.page).locator('[id$="-album-photos"]')).toContainText(caption);

      // The drafter's new page, which is not on the site.
      await gotoSettled(drafter.page, '/admin/pages');
      await clickSettled(drafter.page, '#new-page');
      await drafter.page.waitForURL(/\/admin\/pages\/new-page[^/]*$/);
      newPageLive = new URL(drafter.page.url()).pathname.split('/').pop()!;
      await gotoSettled(drafter.page, `/admin/pages/${newPageLive}`);
      await clickSettled(drafter.page, '#add-section');
      await expect(drafter.page.locator('#section-new-1-type')).toBeVisible();
      await gotoSettled(drafter.page, `/admin/pages/${newPageLive}`);
      await scripted(drafter.page);
      await openSection(drafter.page, 'section-new-1');
      await setForm(drafter.page, [
        ['#page-slug', newSlug],
        ['#page-title', newTitle],
        ['#page-nav-label', newTitle],
        ['#section-new-1-heading', 'What we did'],
        ['#section-new-1-body', newBody],
      ]);
      await clickSettled(drafter.page, '#save-draft');
      await expect(drafter.page.locator('#page-editor-live')).toHaveText('Submitted for review.');

      // The visitor sees none of it.
      await visitorSees(false);

      // The coach publishes both drafts.
      for (const editor of [liveSlug, newPageLive]) {
        await gotoSettled(coach.page, `/admin/pages/${editor}`);
        await scripted(coach.page);
        await expect(coach.page.locator('#publish-page')).toHaveText('Publish draft…');
        await clickSettled(coach.page, '#publish-page');
        await clickSettled(coach.page, '#publish-confirm');
        published = true;
        await expect(coach.page.locator('#page-editor-live')).toContainText('Published.');
        // As liveCreated above: the generated slug is not this page's now.
        if (editor === newPageLive) newPageLive = '';
      }

      // And the visitor sees all of it.
      await visitorSees(true);
    } finally {
      try {
        // The pages (their drafts with them), then the photos: listed ones
        // (and their album entries) through /admin/media, tray ones through Photos.
        await deletePageAt(coach.page, newSlug);
        if (newPageLive) await deletePageAt(coach.page, newPageLive);
        await deletePageAt(coach.page, liveSlug);
        if (liveCreated) await deletePageAt(coach.page, liveCreated);
        for (const photo of [sectionPhoto, albumPhoto]) {
          if (!photo) continue;
          // A published album photo is still in its album: /admin/media's
          // Delete takes the entry with the image.
          if (!(await deleteListedImage(coach.page, photo.key))) {
            await deleteTrayPhoto(coach.page, photo.file);
          }
        }
      } finally {
        await coach.context.close();
        await drafter.context.close();
        await uploader.context.close();
        await visitor.close();
      }
    }
  });

  test('every coach-only route is the ordinary 404 for a drafter', async ({ browser }) => {
    test.setTimeout(120_000);
    const drafter = await as(browser, 'drafter');
    try {
      for (const route of [...COACH_ONLY, ...NO_SUCH_PATH]) {
        const response = await gotoSettled(drafter.page, route);
        expect(response?.status(), `${route} should answer 404`).toBe(404);
        await expect(drafter.page.locator('main h1'), route).toHaveText('Page not found');
      }

      // /unlisted/ beyond the tray: a listed file, an unlisted one and
      // pending/, each the same 404 as a path that names nothing.
      const nothing = await drafter.context.request.get('/unlisted/img/e2e-names-nothing.png');
      expect(nothing.status()).toBe(404);
      const notFound = await nothing.text();
      for (const path of [
        '/unlisted/img/frc-about-photo.png',
        `/unlisted/img/${encodeURIComponent('e2e unlisted photo é.png')}`,
        '/unlisted/pending/frc-about-photo.png',
      ]) {
        const response = await drafter.context.request.get(path);
        expect(response.status(), path).toBe(404);
        expect(await response.text(), path).toBe(notFound);
      }
    } finally {
      await drafter.context.close();
    }
  });

  test("a drafter's tab bar is Overview and Content, with Pages, Robots, Sponsors, Events and Photos under Content", async ({ browser }) => {
    test.setTimeout(60_000);
    const drafter = await as(browser, 'drafter');
    try {
      for (const path of ['/admin', '/admin/robots', '/admin/sponsors', '/admin/events']) {
        const response = await gotoSettled(drafter.page, path);
        expect(response?.status(), path).toBe(200);
        await expect(drafter.page.locator('#admin-nav-top li'), path).toHaveText(['Overview', 'Content']);
        await expect(drafter.page.locator('#admin-tab-content'), path).toHaveAttribute('href', /\/admin\/pages$/);
        if (path === '/admin') {
          await expect(drafter.page.locator('#admin-nav-content'), path).toHaveCount(0);
        } else {
          await expect(drafter.page.locator('#admin-nav-content li'), path).toHaveText([
            'Pages',
            'Robots',
            'Sponsors',
            'Events',
            'Photos',
          ]);
        }
      }
    } finally {
      await drafter.context.close();
    }
  });

  test('the drafts list shows a robot, a sponsor and an event draft with links to their editors and previews', async ({
    browser,
  }) => {
    test.setTimeout(150_000);
    const stamp = Date.now().toString(36);
    const robot = `E2E Listed Robot ${stamp}`;
    const sponsor = `E2E Listed Sponsor ${stamp}`;
    const event = `E2E Listed Event ${stamp}`;
    const drafter = await as(browser, 'drafter');
    const coach = await as(browser, 'coach');
    const made: { kind: 'robot' | 'sponsor' | 'event'; path: string; title: string }[] = [];

    // A drafter makes one of `kind` (a drafter may create), types its
    // fields and saves the draft. Returns its editor's path.
    const draftNew = async (kind: 'robot' | 'sponsor' | 'event', title: string, fields: [string, string][]) => {
      const page = drafter.page;
      await gotoSettled(page, `/admin/${kind}s`);
      await scripted(page);
      await clickSettled(page, `#new-${kind}`);
      await page.waitForURL(new RegExp(`/admin/${kind}s/\\d+$`));
      const path = new URL(page.url()).pathname;
      made.push({ kind, path, title });
      await gotoSettled(page, path);
      await scripted(page);
      await setForm(page, fields);
      await clickSettled(page, '#save-draft');
      await expect(page.locator(`#${kind}-editor-live`)).toHaveText('Submitted for review.');
      return path;
    };

    try {
      await draftNew('robot', robot, [
        ['#robot-name', robot],
        ['#robot-slug', `e2e-listed-${stamp}`],
      ]);
      await draftNew('sponsor', sponsor, [['#sponsor-name', sponsor]]);
      await draftNew('event', event, [
        ['#event-title', event],
        ['#event-date', '2099-04-18'], ['#event-start-time', '09:00'],
      ]);

      for (const who of [drafter, coach]) {
        await gotoSettled(who.page, '/admin/worklists/drafts');
        for (const item of made) {
          const id = item.path.split('/').pop();
          const row = who.page.locator(`#draft-row-${item.kind}-${id}`);
          await expect(row).toBeVisible();
          const link = row.locator('th a');
          await expect(link).toHaveText(item.title);
          // Named by its kind too: a page and a robot may share a title.
          await expect(row.locator(`#draft-kind-${item.kind}-${id}`)).toHaveText(
            item.kind.charAt(0).toUpperCase() + item.kind.slice(1),
          );
          await expect(link).toHaveAttribute('href', new RegExp(`${item.path}$`));
          // Its Preview is the submitted draft's, named by its item.
          const preview = row.locator(`#draft-preview-${item.kind}-${id}`);
          await expect(preview).toHaveAttribute('href', new RegExp(`${item.path}/preview/draft$`));
          await expect(preview).toHaveAccessibleName(`Preview ${item.title}`);
          await expect(row).toContainText('Not on site');
        }
        // The overview's tile counts them.
        await gotoSettled(who.page, '/admin');
        await expect(who.page.locator('#tile-drafts')).toBeVisible();
      }

      // Each link opens its editor.
      const robotRow = drafter.page.locator(`#draft-row-robot-${made[0].path.split('/').pop()}`);
      await gotoSettled(drafter.page, '/admin/worklists/drafts');
      await clickSettled(drafter.page, robotRow.locator('th a'));
      await drafter.page.waitForURL(new RegExp(`${made[0].path}$`));
      await expect(drafter.page.locator('#robot-name')).toHaveValue(robot);

      // The coach's own typing is theirs alone: the editor's Preview shows it,
      // while the drafts list's Preview and the editor's banner show the
      // submitted draft. (The coach's copy ends with the robot, below.)
      const robotPath = made[0].path;
      const robotId = robotPath.split('/').pop();
      const retyped = `${robot} retyped`;
      await gotoSettled(coach.page, robotPath);
      await scripted(coach.page);
      await expect(coach.page.locator('#draft-banner-preview')).toHaveAttribute(
        'href',
        new RegExp(`${robotPath}/preview/draft$`),
      );
      await setForm(coach.page, [['#robot-name', retyped]]);
      await expectAllSaved(coach.page);
      await clickSettled(coach.page, '#preview-draft');
      await coach.page.waitForURL(new RegExp(`${robotPath}/preview$`));
      await expect(coach.page.locator('#preview-note h2')).toHaveText('Preview of your changes — not on the site');
      await expect(coach.page.locator('main h1')).toContainText(retyped);

      await gotoSettled(coach.page, '/admin/worklists/drafts');
      await clickSettled(coach.page, `#draft-preview-robot-${robotId}`);
      await coach.page.waitForURL(new RegExp(`${robotPath}/preview/draft$`));
      await expect(coach.page.locator('#preview-note h2')).toHaveText('Preview of a draft — not on the site');
      await expect(coach.page.locator('main h1')).toContainText(robot);
      await expect(coach.page.locator('main h1')).not.toContainText(retyped);

      // The drafter has no copy: their /preview is the draft, never the
      // coach's typing.
      await gotoSettled(drafter.page, `${robotPath}/preview`);
      await expect(drafter.page.locator('#preview-note h2')).toHaveText('Preview of a draft — not on the site');
      await expect(drafter.page.locator('main h1')).toContainText(robot);
      await expect(drafter.page.locator('main h1')).not.toContainText(retyped);
    } finally {
      try {
        for (const item of made) {
          await gotoSettled(coach.page, item.path);
          if ((await coach.page.locator(`#delete-${item.kind}`).count()) === 0) continue;
          await scripted(coach.page);
          await clickSettled(coach.page, `#delete-${item.kind}`);
          await clickSettled(coach.page, `#delete-${item.kind}-confirm`);
          await coach.page.waitForURL(new RegExp(`/admin/${item.kind}s(\\?|$)`));
        }
      } finally {
        await drafter.context.close();
        await coach.context.close();
      }
    }
  });

  test("a drafter's Admin and Site admin links open the overview; an uploader's open Photos", async ({ browser }) => {
    test.setTimeout(90_000);
    const drafter = await as(browser, 'drafter');
    const uploader = await as(browser, 'uploader');
    try {
      await gotoSettled(drafter.page, '/members');
      await scripted(drafter.page);
      const site = drafter.page.locator('.account-site-admin');
      await expect(site).toHaveText('Site admin');
      await expect(site).toHaveAttribute('href', /\/admin$/);
      await clickSettled(drafter.page, site);
      await expect(drafter.page).toHaveURL(/\/admin$/);
      await expect(drafter.page.locator('#tile-drafts, #dashboard-glance-empty').first()).toBeVisible();

      await gotoSettled(drafter.page, '/members');
      await scripted(drafter.page);
      await clickSettled(drafter.page, 'nav.member-area a[href$="/admin"]');
      await expect(drafter.page).toHaveURL(/\/admin$/);
      await expect(drafter.page.locator('main h1')).not.toHaveText('Page not found');

      await gotoSettled(uploader.page, '/members');
      await scripted(uploader.page);
      await expect(uploader.page.locator('.account-site-admin')).toHaveAttribute('href', /\/admin$/);
      await clickSettled(uploader.page, '.account-site-admin');
      await expect(uploader.page).toHaveURL(/\/admin\/photos$/);
      await expect(uploader.page.locator('#photo-tray-file-group')).toBeVisible();
      const direct = await gotoSettled(uploader.page, '/admin');
      expect(direct?.status()).not.toBe(404);
      await expect(uploader.page).toHaveURL(/\/admin\/photos$/);
      await expect(uploader.page.locator('#photo-tray-file-group')).toBeVisible();
    } finally {
      await drafter.context.close();
      await uploader.context.close();
    }
  });
});
