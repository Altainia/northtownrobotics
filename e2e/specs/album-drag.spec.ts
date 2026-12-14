import { test, expect, type Locator, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  albumDragAdminClaimLinkFile,
  albumDragAdminCredentials,
  albumDragAdminStateFile,
  albumDragWebkitAdminClaimLinkFile,
  albumDragWebkitAdminCredentials,
  albumDragWebkitAdminStateFile,
} from '../playwright.config';
import { GALLERY_PAGE } from '../global-setup';
import { claimAccount } from '../claim-flow';
import { clickSettled, gotoSettled, markUnscripted, submitForm, waitForDomQuiet } from '../wt-helpers';
import { revealSection } from '../sections';
import { expectToast } from '../toasts';

// Dragging an album photo to a new place in its album
// (resources/js/album_drag.js; the album editor spec). The script calls
// window.ntrAlbumDrop, which album_drop_bridge defines on the Ajax upgrade
// and for an editor built after it; the server stores the move in the
// person's working copy, redraws the grid, focuses the moved tile and says
// where it went.
//
// The album is the gallery fixture page's eight photos ("e2e-eight"), edited
// in this file's own admin's working copy, which nobody else sees and which
// is never published: every check is relative to the order the grid shows
// when the test starts. This file also runs in WebKit (the `webkit-iphone`
// project) at the same time, with its own admin and so its own copy.

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;
const ALBUM = 'e2e-eight';

function onWebkit(): boolean {
  return test.info().project.name === 'webkit-iphone';
}

function accounts() {
  return onWebkit()
    ? { claimFile: albumDragWebkitAdminClaimLinkFile, admin: albumDragWebkitAdminCredentials, state: albumDragWebkitAdminStateFile }
    : { claimFile: albumDragAdminClaimLinkFile, admin: albumDragAdminCredentials, state: albumDragAdminStateFile };
}

type Point = { x: number; y: number };

async function centre(target: Locator): Promise<Point> {
  await target.scrollIntoViewIfNeeded();
  const box = await target.boundingBox();
  expect(box, 'nothing to drag to or from').toBeTruthy();
  return { x: box!.x + box!.width / 2, y: box!.y + box!.height / 2 };
}

// The page editor, scrolled to the e2e-eight gallery's grid; its locator.
async function openAlbum(page: Page): Promise<Locator> {
  await gotoSettled(page, `/admin/pages${GALLERY_PAGE}`);
  const id = await page.evaluate((album) => {
    const field = Array.from(document.querySelectorAll<HTMLInputElement>('input[id$="-asset-key"]')).find(
      (input) => input.value === album,
    );
    return field ? field.id.replace(/-asset-key$/, '-album-photos') : null;
  }, ALBUM);
  expect(id, `no gallery section naming ${ALBUM}`).toBeTruthy();
  const grid = page.locator(`#${id}`);
  await expect(grid).toHaveAttribute('data-drag', 'on');
  // Its section, drawn closed on this fresh load, opened.
  await revealSection(page, grid);
  await expect(grid.locator('ul.album-grid > li > button[data-album-key]')).toHaveCount(8);
  await page.waitForFunction(() => typeof (window as unknown as { ntrAlbumDrop?: unknown }).ntrAlbumDrop === 'function');
  await grid.scrollIntoViewIfNeeded();
  return grid;
}

function tile(grid: Locator, n: number): Locator {
  return grid.locator('ul.album-grid > li').nth(n - 1).locator('button[data-album-key]');
}

async function order(grid: Locator): Promise<string[]> {
  return grid.locator('ul.album-grid > li > button[data-album-key]').evaluateAll((tiles) =>
    tiles.map((t) => t.getAttribute('data-album-key') ?? ''),
  );
}

// Each tile's visible caption, for the announcement.
async function captionOf(target: Locator): Promise<string> {
  return (await target.locator('.album-tile-caption').textContent())!.trim();
}

// The final order once the photo at `from` (0-based) takes `to`.
function moved(keys: string[], from: number, to: number): string[] {
  const out = keys.slice();
  const [key] = out.splice(from, 1);
  out.splice(to, 0, key);
  return out;
}

// A point in the right-hand quarter of a tile: a drop there lands after it.
async function afterTile(target: Locator): Promise<Point> {
  const box = await target.boundingBox();
  expect(box, 'no tile to drop after').toBeTruthy();
  return { x: box!.x + box!.width * 0.8, y: box!.y + box!.height / 2 };
}

async function mouseDrag(page: Page, from: Locator, to: Point, during?: () => Promise<void>) {
  const start = await centre(from);
  await page.mouse.move(start.x, start.y);
  await page.mouse.down();
  await page.mouse.move(to.x, to.y, { steps: 12 });
  if (during) await during();
  await page.mouse.up();
}

test.describe('fixture', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('an admin to drag photos as', async ({ page }) => {
    test.setTimeout(60_000);
    const { claimFile, admin, state } = accounts();
    const claim = readFileSync(claimFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim, 'no claim link for the album drag admin').toBeTruthy();
    await claimAccount(page, claim!, admin.password, { spentAfterPendingIsClaimed: true });
    await gotoSettled(page, '/members');
    if (await page.locator('#signin-username').isVisible()) {
      await submitForm(
        page,
        [
          ['#signin-username', admin.username],
          ['#signin-password', admin.password],
        ],
        'main .button-primary',
      );
    }
    await expect(page.locator('.account-panel')).toBeVisible();
    await page.context().storageState({ path: state });
  });
});

test.describe('dragging a photo', () => {
  // One admin, one working copy: a test at a time, or two tabs' stores
  // would each find the other's copy.
  test.describe.configure({ mode: 'serial' });
  test.use({ storageState: async ({}, use) => use(accounts().state) });

  test('with a mouse: the bar shows where it lands, and the drop moves it and says so', async ({ page }) => {
    test.skip(onWebkit(), 'the mouse path is Chromium’s; WebKit runs the touch test');
    await page.setViewportSize({ width: 1280, height: 900 });
    const grid = await openAlbum(page);
    const before = await order(grid);
    const name = await captionOf(tile(grid, 1));

    await mouseDrag(page, tile(grid, 1), await afterTile(tile(grid, 3)), async () => {
      await expect(page.locator('body > .album-drop-bar')).toBeVisible();
      await expect(page.locator('body > .album-drag-copy')).toHaveCount(1);
      await expect(tile(grid, 1)).toHaveClass(/is-drag-origin/);
      await page.screenshot({ path: test.info().outputPath('album-drag-1280.png') });
    });
    await waitForDomQuiet(page);

    await expect.poll(() => order(grid)).toEqual(moved(before, 0, 2));
    await expectToast(page, `Moved ${name} to position 3 of 8.`);
    await expect(tile(grid, 3)).toBeFocused();
    await expect(page.locator('.album-drop-bar, .album-drag-copy, .is-drag-origin')).toHaveCount(0);
    // The drop's click opened no popup.
    await expect(page.locator('dialog#album-photo-dialog[open]')).toHaveCount(0);
  });

  test('Escape, and a drop where it already is, leave the album as it was', async ({ page }) => {
    test.skip(onWebkit(), 'the mouse path is Chromium’s; WebKit runs the touch test');
    const grid = await openAlbum(page);
    const before = await order(grid);

    await mouseDrag(page, tile(grid, 2), await afterTile(tile(grid, 5)), async () => {
      await expect(page.locator('body > .album-drop-bar')).toBeVisible();
      await page.keyboard.press('Escape');
      await expect(page.locator('.album-drop-bar, .album-drag-copy')).toHaveCount(0);
    });
    await waitForDomQuiet(page);
    expect(await order(grid)).toEqual(before);

    // Onto its own right half: no bar, and nothing sent.
    const own = tile(grid, 2);
    const box = (await own.boundingBox())!;
    await mouseDrag(page, own, { x: box.x + box.width * 0.85, y: box.y + box.height * 0.7 }, async () => {
      await expect(page.locator('body > .album-drag-copy')).toHaveCount(1);
      await expect(page.locator('body > .album-drop-bar')).toBeHidden();
    });
    await waitForDomQuiet(page);
    expect(await order(grid)).toEqual(before);
    await expect(page.locator('.album-drop-bar, .album-drag-copy, .is-drag-origin')).toHaveCount(0);
    await expect(page.locator('dialog#album-photo-dialog[open]')).toHaveCount(0);
  });

  test('with a touch long press on a phone', async ({ page }) => {
    await page.setViewportSize({ width: 390, height: 844 });
    const grid = await openAlbum(page);
    const before = await order(grid);
    const name = await captionOf(tile(grid, 1));
    // Two tiles a row at 390: the first photo after the fourth.
    const from = await centre(tile(grid, 1));
    const to = await afterTile(tile(grid, 4));

    const touch = await finger(page);
    await touch.down(from);
    await page.waitForTimeout(650);
    await expect(tile(grid, 1)).toHaveClass(/is-drag-origin/);
    for (let step = 1; step <= 10; step += 1) {
      await touch.move({ x: from.x + ((to.x - from.x) * step) / 10, y: from.y + ((to.y - from.y) * step) / 10 });
    }
    await expect(page.locator('body > .album-drop-bar')).toBeVisible();
    await page.screenshot({ path: test.info().outputPath('album-drag-390.png') });
    await touch.up();
    await waitForDomQuiet(page);

    await expect.poll(() => order(grid)).toEqual(moved(before, 0, 3));
    await expectToast(page, `Moved ${name} to position 4 of 8.`);
    await expect(page.locator('.album-drop-bar, .album-drag-copy, .is-drag-origin')).toHaveCount(0);
    await expect(page.locator('dialog#album-photo-dialog[open]')).toHaveCount(0);
  });
});

// Without JavaScript there is no drag: a tile is a link to its photo's own
// page, whose Move earlier is a form post that lands on the photo's new page.
test.describe('without JavaScript', () => {
  test.use({ storageState: async ({}, use) => use(accounts().state), javaScriptEnabled: false });

  test("the photo's own page moves it earlier", async ({ page }) => {
    test.skip(onWebkit(), 'Chromium alone: nothing here is a touch');
    markUnscripted(page.context());
    await gotoSettled(page, `/admin/pages${GALLERY_PAGE}`);
    const id = await page.evaluate((album) => {
      const field = Array.from(document.querySelectorAll<HTMLInputElement>('input[id$="-asset-key"]')).find(
        (input) => input.value === album,
      );
      return field ? field.id.replace(/-asset-key$/, '') : null;
    }, ALBUM);
    expect(id, `no gallery section naming ${ALBUM}`).toBeTruthy();
    const grid = page.locator(`#${id}-album-photos`);
    const second = grid.locator('ul.album-grid > li > a.album-tile').nth(1);
    const key = await second.getAttribute('data-album-key');
    const section = id!.replace(/^section-/, '');
    await expect(second).toHaveAttribute('href', new RegExp(`/admin/pages${GALLERY_PAGE}/album/${section}/2$`));

    for (const width of [1280, 390]) {
      await page.setViewportSize({ width, height: 900 });
      await gotoSettled(page, `/admin/pages${GALLERY_PAGE}/album/${section}/2`);
      await expect(page.locator('#album-photo-key')).toHaveText(key!);
      await expect(page.locator('#album-photo-position')).toHaveText(/^Position 2 of 8 — after “.+”, before “.+”$/);
      await page.screenshot({ path: test.info().outputPath(`album-photo-page-${width}.png`), fullPage: true });
    }

    await clickSettled(page, '#album-photo-earlier');
    await expect(page).toHaveURL(new RegExp(`/album/${section}/1$`));
    await expect(page.locator('#album-photo-key')).toHaveText(key!);
    await expect(page.locator('#album-photo-position')).toHaveText(/^Position 1 of 8 — first, before “.+”$/);
    await expect(page.locator('#album-photo-first')).toBeDisabled();
  });

  test('Back to the editor lands in the gallery section, opened', async ({ page }) => {
    test.skip(onWebkit(), 'Chromium alone: nothing here is a touch');
    markUnscripted(page.context());
    await gotoSettled(page, `/admin/pages${GALLERY_PAGE}`);
    const id = await page.evaluate((album) => {
      const field = Array.from(document.querySelectorAll<HTMLInputElement>('input[id$="-asset-key"]')).find(
        (input) => input.value === album,
      );
      return field ? field.id.replace(/-asset-key$/, '') : null;
    }, ALBUM);
    expect(id, `no gallery section naming ${ALBUM}`).toBeTruthy();
    // Drawn closed on a fresh load.
    await expect(page.locator(`#${id} > details`)).toHaveJSProperty('open', false);
    const section = id!.replace(/^section-/, '');
    await gotoSettled(page, `/admin/pages${GALLERY_PAGE}/album/${section}/1`);
    await expect(page.locator('#album-photo-page')).toBeVisible();

    // The address names the section, so the server draws it open; the
    // fragment only scrolls.
    await clickSettled(page, '#album-photo-back');
    await expect(page).toHaveURL(new RegExp(`/admin/pages${GALLERY_PAGE}/open/${section}#${id}-album$`));
    await expect(page.locator(`#${id} > details[open]`)).toHaveCount(1);
    await expect(page.locator(`#${id}-album`)).toBeInViewport();
  });

  test("Remove goes back to the editor with the gallery section open", async ({ page }) => {
    test.skip(onWebkit(), 'Chromium alone: nothing here is a touch');
    markUnscripted(page.context());
    await gotoSettled(page, `/admin/pages${GALLERY_PAGE}`);
    const id = await page.evaluate((album) => {
      const field = Array.from(document.querySelectorAll<HTMLInputElement>('input[id$="-asset-key"]')).find(
        (input) => input.value === album,
      );
      return field ? field.id.replace(/-asset-key$/, '') : null;
    }, ALBUM);
    expect(id, `no gallery section naming ${ALBUM}`).toBeTruthy();
    const section = id!.replace(/^section-/, '');
    try {
      await gotoSettled(page, `/admin/pages${GALLERY_PAGE}/album/${section}/1`);
      await clickSettled(page, '#album-photo-remove');
      await clickSettled(page, '#album-remove-action');
      await expect(page).toHaveURL(new RegExp(`/admin/pages${GALLERY_PAGE}/open/${section}#${id}-album$`));
      await expect(page.locator(`#${id} > details[open]`)).toHaveCount(1);
      await expect(page.locator(`#${id}-album`)).toBeInViewport();
    } finally {
      // The removal is this admin's working copy: put the album back.
      await gotoSettled(page, `/admin/pages${GALLERY_PAGE}`);
      if (await page.locator('#discard-mine').isVisible()) {
        await clickSettled(page, '#discard-mine');
        await clickSettled(page, '#discard-mine-confirm');
      }
      await expect(page.locator('#unsaved-note')).toHaveCount(0);
    }
  });
});

// One finger on the screen, as board-drag.spec.ts's `finger`: in Chromium
// through the DevTools protocol, in WebKit built in the page and dispatched
// on the element first touched (album_drag.js's touch logic runs, no native
// gesture handling does).
interface Finger {
  down(at: Point): Promise<void>;
  move(at: Point): Promise<void>;
  up(): Promise<void>;
}

async function finger(page: Page): Promise<Finger> {
  if (!onWebkit()) {
    const cdp = await page.context().newCDPSession(page);
    return {
      down: async (at) => void (await cdp.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [at] })),
      move: async (at) => void (await cdp.send('Input.dispatchTouchEvent', { type: 'touchMove', touchPoints: [at] })),
      up: async () => {
        await cdp.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
        await cdp.detach();
      },
    };
  }
  const send = (type: string, at?: Point) =>
    page.evaluate(
      ({ type, at }) => {
        type Held = { target: Element; x: number; y: number };
        const w = window as unknown as { __finger?: Held | null };
        if (type === 'touchstart') {
          w.__finger = { target: document.elementFromPoint(at!.x, at!.y) ?? document.body, x: at!.x, y: at!.y };
        }
        const held = w.__finger;
        if (!held) return;
        if (at) {
          held.x = at.x;
          held.y = at.y;
        }
        const touch = {
          identifier: 42,
          target: held.target,
          clientX: held.x,
          clientY: held.y,
          pageX: held.x + window.scrollX,
          pageY: held.y + window.scrollY,
          screenX: held.x,
          screenY: held.y,
        };
        const down = type === 'touchstart' || type === 'touchmove';
        const event = new Event(type, { bubbles: true, cancelable: true, composed: true });
        Object.defineProperty(event, 'touches', { value: down ? [touch] : [] });
        Object.defineProperty(event, 'targetTouches', { value: down ? [touch] : [] });
        Object.defineProperty(event, 'changedTouches', { value: [touch] });
        held.target.dispatchEvent(event);
        if (!down) w.__finger = null;
      },
      { type, at },
    );
  return {
    down: (at) => send('touchstart', at),
    move: (at) => send('touchmove', at),
    up: () => send('touchend'),
  };
}
