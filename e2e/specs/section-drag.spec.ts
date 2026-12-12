import { test, expect, type Locator, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  sectionDragAdminClaimLinkFile,
  sectionDragAdminCredentials,
  sectionDragAdminStateFile,
  sectionDragWebkitAdminClaimLinkFile,
  sectionDragWebkitAdminCredentials,
  sectionDragWebkitAdminStateFile,
} from '../playwright.config';
import { GALLERY_PAGE, GALLERY_SECTIONS } from '../global-setup';
import { claimAccount } from '../claim-flow';
import { assetIdPart } from '../media-cleanup';
import { clickSettled, gotoSettled, submitForm, waitForDomQuiet } from '../wt-helpers';
import { openSection, sectionIds } from '../sections';

// A page editor's sections (the accordion spec, §3): dragging one by its bar
// to reorder (resources/js/section_drag.js, which calls window.ntrSectionDrop,
// defined by section_list_bridge on the Ajax upgrade), a click on a bar still
// opening and closing it, the bar following its Heading field as it is typed,
// and a "Used in" link landing inside a closed section, opened.
//
// The page is the gallery fixture's seven sections, edited in this file's
// own admin's working copy, which nobody else sees and which each test
// discards before it starts: every check is relative to the order the list
// shows then. This file also runs in WebKit (the `webkit-iphone` project) at
// the same time, with its own admin and so its own copy.

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;

function onWebkit(): boolean {
  return test.info().project.name === 'webkit-iphone';
}

function accounts() {
  return onWebkit()
    ? { claimFile: sectionDragWebkitAdminClaimLinkFile, admin: sectionDragWebkitAdminCredentials, state: sectionDragWebkitAdminStateFile }
    : { claimFile: sectionDragAdminClaimLinkFile, admin: sectionDragAdminCredentials, state: sectionDragAdminStateFile };
}

type Point = { x: number; y: number };

function summary(page: Page, id: string): Locator {
  return page.locator(`#${id} > details > summary`);
}

// The summary's shown words, without its hidden suffix.
async function shownWords(page: Page, id: string): Promise<string> {
  return summary(page, id).evaluate((s) =>
    Array.from(s.children)
      .filter((c) => !c.classList.contains('visually-hidden'))
      .map((c) => c.textContent ?? '')
      .join(''),
  );
}

async function isOpen(page: Page, id: string): Promise<boolean> {
  return page.locator(`#${id} > details`).evaluate((d) => (d as HTMLDetailsElement).open);
}

async function centre(target: Locator): Promise<Point> {
  await target.scrollIntoViewIfNeeded();
  const box = await target.boundingBox();
  expect(box, 'nothing to drag to or from').toBeTruthy();
  return { x: box!.x + box!.width / 2, y: box!.y + box!.height / 2 };
}

// A point in the lower part of a bar: a drop there lands after its section.
async function below(target: Locator): Promise<Point> {
  const box = await target.boundingBox();
  expect(box, 'no bar to drop after').toBeTruthy();
  return { x: box!.x + box!.width / 2, y: box!.y + box!.height * 0.8 };
}

// A point in the upper part of a bar: a drop there lands before its section.
async function above(target: Locator): Promise<Point> {
  const box = await target.boundingBox();
  expect(box, 'no bar to drop before').toBeTruthy();
  return { x: box!.x + box!.width / 2, y: box!.y + box!.height * 0.2 };
}

// The editor of the gallery page, with nothing of this admin's own stored:
// a copy an earlier test left is discarded first. Its section ids, in order.
async function openEditor(page: Page): Promise<string[]> {
  await gotoSettled(page, `/admin/pages${GALLERY_PAGE}`);
  if (await page.locator('#discard-mine').isVisible()) {
    await clickSettled(page, '#discard-mine');
    await clickSettled(page, '#discard-mine-confirm');
    await expect(page.locator('#discard-mine')).toBeHidden();
    await gotoSettled(page, `/admin/pages${GALLERY_PAGE}`);
  }
  await page.waitForFunction(() => typeof (window as unknown as { ntrSectionDrop?: unknown }).ntrSectionDrop === 'function');
  const ids = await sectionIds(page);
  expect(ids.length).toBeGreaterThanOrEqual(3);
  await expect(page.locator(`#${ids[0]}`)).toHaveAttribute('data-drag', 'on');
  return ids;
}

function moved(ids: string[], from: number, to: number): string[] {
  const out = ids.slice();
  const [id] = out.splice(from, 1);
  out.splice(to, 0, id);
  return out;
}

async function mouseDrag(page: Page, from: Locator, to: Point, during?: () => Promise<void>) {
  const start = await centre(from);
  await page.mouse.move(start.x, start.y);
  await page.mouse.down();
  await page.mouse.move(to.x, to.y, { steps: 12 });
  if (during) await during();
  await page.mouse.up();
}

const LEFTOVERS = '.section-drop-bar, .section-drag-copy, .is-drag-origin';

test.describe('fixture', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('an admin to drag sections as', async ({ page }) => {
    test.setTimeout(60_000);
    const { claimFile, admin, state } = accounts();
    const claim = readFileSync(claimFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim, 'no claim link for the section drag admin').toBeTruthy();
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

test.describe('dragging a section', () => {
  // One admin, one working copy: a test at a time.
  test.describe.configure({ mode: 'serial' });
  test.use({ storageState: async ({}, use) => use(accounts().state) });

  test('with a mouse: the bar shows where it lands, and the drop is stored and kept on reload', async ({ page }) => {
    test.skip(onWebkit(), 'the mouse path is Chromium’s; WebKit runs the touch test');
    await page.setViewportSize({ width: 1280, height: 900 });
    const ids = await openEditor(page);
    const [first, , third] = ids;
    // In view before the drop point is measured: the drag starts there.
    await summary(page, first).scrollIntoViewIfNeeded();

    await mouseDrag(page, summary(page, first), await below(summary(page, third)), async () => {
      await expect(page.locator('body > .section-drop-bar')).toBeVisible();
      await expect(page.locator('body > .section-drag-copy')).toHaveCount(1);
      await expect(page.locator('body > .section-drag-copy')).toHaveText(GALLERY_SECTIONS.grid);
      await expect(page.locator(`#${first}`)).toHaveClass(/is-drag-origin/);
      await page.screenshot({ path: test.info().outputPath('section-drag-1280.png') });
    });
    await waitForDomQuiet(page);

    const after = moved(ids, 0, 2);
    await expect.poll(() => sectionIds(page)).toEqual(after);
    await expect(page.locator('#page-editor-live')).toHaveText(
      `Moved ${GALLERY_SECTIONS.grid} to position 3 of ${ids.length}.`,
    );
    await expect(summary(page, first)).toBeFocused();
    await expect(page.locator(LEFTOVERS)).toHaveCount(0);
    // The drag's click opened nothing.
    expect(await isOpen(page, first)).toBe(false);
    await expect(summary(page, first)).toContainText(`section 3 of ${ids.length}`);

    // Stored in the working copy: a reload draws the same order.
    await gotoSettled(page, `/admin/pages${GALLERY_PAGE}`);
    expect(await sectionIds(page)).toEqual(after);
  });

  test('Escape, and a drop where it already is, leave the order as it was', async ({ page }) => {
    test.skip(onWebkit(), 'the mouse path is Chromium’s; WebKit runs the touch test');
    await page.setViewportSize({ width: 1280, height: 900 });
    const ids = await openEditor(page);
    await summary(page, ids[0]).scrollIntoViewIfNeeded();

    await mouseDrag(page, summary(page, ids[0]), await below(summary(page, ids[2])), async () => {
      await expect(page.locator('body > .section-drop-bar')).toBeVisible();
      await page.keyboard.press('Escape');
      await expect(page.locator('.section-drop-bar, .section-drag-copy')).toHaveCount(0);
    });
    await waitForDomQuiet(page);
    expect(await sectionIds(page)).toEqual(ids);
    expect(await isOpen(page, ids[0])).toBe(false);

    // Onto its own lower half: no bar, and nothing sent.
    const own = summary(page, ids[1]);
    const box = (await own.boundingBox())!;
    await mouseDrag(page, own, { x: box.x + box.width * 0.8, y: box.y + box.height * 0.9 }, async () => {
      await expect(page.locator('body > .section-drag-copy')).toHaveCount(1);
      await expect(page.locator('body > .section-drop-bar')).toBeHidden();
    });
    await waitForDomQuiet(page);
    expect(await sectionIds(page)).toEqual(ids);
    await expect(page.locator(LEFTOVERS)).toHaveCount(0);
    expect(await isOpen(page, ids[1])).toBe(false);
    await expect(page.locator('#discard-mine')).toBeHidden();

    // Escape, then a release long after, back over the bar that was pressed:
    // the click that ends the cancelled lift still neither opens nor closes it.
    const pressed = await centre(summary(page, ids[0]));
    await page.mouse.move(pressed.x, pressed.y);
    await page.mouse.down();
    await page.mouse.move(pressed.x, pressed.y + 60, { steps: 6 });
    await expect(page.locator('body > .section-drag-copy')).toHaveCount(1);
    await page.mouse.move(pressed.x, pressed.y, { steps: 6 });
    await page.keyboard.press('Escape');
    await expect(page.locator('.section-drop-bar, .section-drag-copy')).toHaveCount(0);
    await page.waitForTimeout(900);
    await page.mouse.up();
    await waitForDomQuiet(page);
    expect(await isOpen(page, ids[0])).toBe(false);
    expect(await sectionIds(page)).toEqual(ids);
  });

  test('a click on a bar still opens and closes its section, and the bar follows the heading typed', async ({
    page,
  }) => {
    test.skip(onWebkit(), 'the mouse path is Chromium’s; WebKit runs the touch test');
    await page.setViewportSize({ width: 1280, height: 900 });
    const ids = await openEditor(page);
    const id = ids[0];

    await summary(page, id).click();
    await expect(page.locator(`#${id} > details`)).toHaveJSProperty('open', true);
    await summary(page, id).click();
    await expect(page.locator(`#${id} > details`)).toHaveJSProperty('open', false);

    await openSection(page, id);
    const suffix = await summary(page, id).locator('.visually-hidden').textContent();
    expect(suffix).toBe(`, Gallery, section 1 of ${ids.length}`);
    const heading = page.locator(`#${id}-heading`);
    await heading.fill('');
    await heading.pressSequentially('  Typed heading');
    expect(await shownWords(page, id)).toBe('Typed heading');
    await heading.fill('');
    expect(await shownWords(page, id)).toBe('Gallery (no heading)');
    await expect(summary(page, id).locator('.visually-hidden')).toHaveText(suffix!);
    await heading.fill(GALLERY_SECTIONS.grid);
    expect(await shownWords(page, id)).toBe(GALLERY_SECTIONS.grid);
  });

  test('with a touch long press on a phone', async ({ page }) => {
    await page.setViewportSize({ width: 390, height: 844 });
    const ids = await openEditor(page);
    const last = ids[2];
    await summary(page, ids[0]).scrollIntoViewIfNeeded();
    const start = await centre(summary(page, last));
    const to = await above(summary(page, ids[0]));

    const touch = await finger(page);
    await touch.down(start);
    await page.waitForTimeout(650);
    await expect(page.locator(`#${last}`)).toHaveClass(/is-drag-origin/);
    for (let step = 1; step <= 10; step += 1) {
      await touch.move({ x: start.x + ((to.x - start.x) * step) / 10, y: start.y + ((to.y - start.y) * step) / 10 });
    }
    await expect(page.locator('body > .section-drop-bar')).toBeVisible();
    await page.screenshot({ path: test.info().outputPath('section-drag-390.png') });
    await touch.up();
    await waitForDomQuiet(page);

    const after = moved(ids, 2, 0);
    await expect.poll(() => sectionIds(page)).toEqual(after);
    await expect(page.locator('#page-editor-live')).toHaveText(
      `Moved ${GALLERY_SECTIONS.five} to position 1 of ${ids.length}.`,
    );
    await expect(page.locator(LEFTOVERS)).toHaveCount(0);
    expect(await isOpen(page, last)).toBe(false);
  });

  test('a Used in link lands inside its closed section, opened and highlighted', async ({ page }) => {
    test.skip(onWebkit(), 'the landing is the same in every engine; Chromium checks it');
    await page.setViewportSize({ width: 1280, height: 700 });
    // The FRC page's first section shows frc.about.photo.
    const key = 'frc.about.photo';
    await gotoSettled(page, `/admin/media/find/${key}`);
    await clickSettled(page, `#media-tile-${assetIdPart(key)}`);
    await expect(page.locator('dialog#media-image-dialog[open]')).toBeVisible();
    const link = page.locator('#media-image-uses > li a').filter({ hasText: 'Page: ' }).first();
    const href = (await link.getAttribute('href')) ?? '';
    const anchor = /#(section-\d+)$/.exec(href)?.[1];
    expect(anchor, `the link names its section: ${href}`).toBeTruthy();

    const [editor] = await Promise.all([page.context().waitForEvent('page'), link.click()]);
    await editor.setViewportSize({ width: 1280, height: 700 });
    const target = editor.locator(`#${anchor}`);
    await expect(target).toHaveClass(/use-highlight/, { timeout: 10_000 });
    await expect(target.locator(':scope > details')).toHaveJSProperty('open', true);
    // Still open once the Ajax upgrade has drawn the editor again.
    await editor.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await waitForDomQuiet(editor);
    await expect(editor.locator(`#${anchor} > details`)).toHaveJSProperty('open', true);
    await expect
      .poll(async () => (await target.boundingBox())?.y ?? -1, { message: 'the section is at the top of the view' })
      .toBeLessThan(100);

    // The server heard the landing's opening: a press that redraws the form
    // (Add section, which stores a working copy, discarded below) draws the
    // landed section open, without anyone opening it again. Pressed once
    // scroll_to_use.js has stopped watching (5 s), so it cannot be the one
    // opening the redrawn section.
    await editor.waitForTimeout(5_500);
    try {
      await clickSettled(editor, '#add-section');
      await expect(editor.locator('[id^="section-new-"]').first()).toBeVisible();
      await expect(editor.locator(`#${anchor} > details`)).toHaveJSProperty('open', true);
    } finally {
      if (await editor.locator('#discard-mine').isVisible()) {
        await clickSettled(editor, '#discard-mine');
        await clickSettled(editor, '#discard-mine-confirm');
        await expect(editor.locator('#discard-mine')).toBeHidden();
      }
      await editor.close();
    }
  });
});

// One finger on the screen, as people-drag.spec.ts's `finger`: in Chromium
// through the DevTools protocol, in WebKit built in the page and dispatched
// on the element first touched (section_drag.js's touch logic runs, no
// native gesture handling does).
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
