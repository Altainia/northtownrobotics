import { test, expect, type Browser, type BrowserContext, type Locator, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  peopleDragAdminClaimLinkFile,
  peopleDragAdminCredentials,
  peopleDragAdminStateFile,
  peopleDragWebkitAdminClaimLinkFile,
  peopleDragWebkitAdminCredentials,
  peopleDragWebkitAdminStateFile,
} from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { clickSettled, gotoSettled, markUnscripted, submitForm, waitForDomQuiet } from '../wt-helpers';
import { gotoPersonPage, personCard } from '../people';
import { expectToast } from '../toasts';

// Dragging a person's card to a new place in its grid on /admin/media/people
// (resources/js/people_drag.js; docs/superpowers/specs/
// 2026-12-11-people-cards-used-in-design.md, §2). The script calls
// window.ntrPeopleDrop, which people_drop_bridge defines on the Ajax upgrade;
// the server stores the move in the manifest, redraws, focuses the moved card
// and says where it went. A drag never leaves its grid, so an alumnus cannot
// change year by dragging.
//
// Each project drags only its own people (global-setup.ts): three coaches
// and three alumni in a year nobody else has, "E2E Drag …" in Chromium and
// "E2E WebKit Drag …" in WebKit, which run at the same time. The staff grid is
// shared with every other coach, so each check reads the relative order of
// its own three, computed from the order it reads first.

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;

function onWebkit(): boolean {
  return test.info().project.name === 'webkit-iphone';
}

function accounts() {
  return onWebkit()
    ? { claimFile: peopleDragWebkitAdminClaimLinkFile, admin: peopleDragWebkitAdminCredentials, state: peopleDragWebkitAdminStateFile }
    : { claimFile: peopleDragAdminClaimLinkFile, admin: peopleDragAdminCredentials, state: peopleDragAdminStateFile };
}

function coachPrefix(): string {
  return onWebkit() ? 'E2E WebKit Drag Coach' : 'E2E Drag Coach';
}

function graduatePrefix(): string {
  return onWebkit() ? 'E2E WebKit Drag Graduate' : 'E2E Drag Graduate';
}

// A coach a test adds for itself: this spec's, never read by ownOrder.
function addedPrefix(): string {
  return onWebkit() ? 'E2E WebKit Drag Added' : 'E2E Drag Added';
}

// The admin in a second browser without scripts.
async function unscriptedAdmin(browser: Browser): Promise<BrowserContext> {
  const context = await browser.newContext({ storageState: accounts().state, javaScriptEnabled: false });
  markUnscripted(context);
  return context;
}

// Deletes every coach this spec added, a leftover of an aborted run included.
async function removeAdded(page: Page): Promise<void> {
  for (let tries = 0; tries < 10; tries += 1) {
    await gotoSettled(page, '/admin/media/people');
    const leftover = page.locator(`[id^="staff-card-"][aria-label^="${addedPrefix()} "]`).first();
    if ((await leftover.count()) === 0) return;
    const i = Number((await leftover.getAttribute('id'))!.slice('staff-card-'.length));
    await gotoSettled(page, `/admin/media/people/staff/${i}`);
    await clickSettled(page, `#staff-delete-${i}`);
    await clickSettled(page, `#staff-delete-confirm-${i}-action`);
  }
  throw new Error('could not remove the coaches this spec added');
}

function ownYear(): number {
  return onWebkit() ? 1991 : 1990;
}

type Point = { x: number; y: number };

async function centre(target: Locator): Promise<Point> {
  const box = await target.boundingBox();
  expect(box, 'nothing to drag to or from').toBeTruthy();
  return { x: box!.x + box!.width / 2, y: box!.y + box!.height / 2 };
}

// A point in the right-hand part of a card: a drop there lands after it.
async function afterCard(target: Locator): Promise<Point> {
  const box = await target.boundingBox();
  expect(box, 'no card to drop after').toBeTruthy();
  return { x: box!.x + box!.width * 0.8, y: box!.y + box!.height / 2 };
}

async function openPeople(page: Page): Promise<void> {
  await gotoSettled(page, '/admin/media/people');
  await expect(page.locator('#people-staff-grid')).toHaveAttribute('data-drag', 'on');
  await page.waitForFunction(() => typeof (window as unknown as { ntrPeopleDrop?: unknown }).ntrPeopleDrop === 'function');
}

// The card of the person named `name` in `grid`.
function card(grid: Locator, name: string): Locator {
  return grid.locator('li > button[data-person-index]').filter({ has: grid.page().locator('.person-card-name', { hasText: new RegExp(`^${name}$`) }) });
}

// The names on `grid`'s cards, in order, that start with `prefix`.
async function ownOrder(grid: Locator, prefix: string): Promise<string[]> {
  const names = await grid.locator('li > button .person-card-name').allTextContents();
  return names.map((n) => n.trim()).filter((n) => n.startsWith(prefix));
}

// The names `selector` shows on a public page, in order, that start with `prefix`.
async function publicOrder(page: Page, path: string, selector: string, prefix: string): Promise<string[]> {
  await gotoSettled(page, path);
  const names = await page.locator(selector).allTextContents();
  return names.map((n) => n.trim()).filter((n) => n.startsWith(prefix));
}

// The order once the person at `from` takes `to`.
function moved(names: string[], from: number, to: number): string[] {
  const out = names.slice();
  const [name] = out.splice(from, 1);
  out.splice(to, 0, name);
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

const LEFTOVERS = '.people-drop-bar, .people-drag-copy, .is-drag-origin';

test.describe('fixture', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('an admin to drag people as', async ({ page }) => {
    test.setTimeout(60_000);
    const { claimFile, admin, state } = accounts();
    const claim = readFileSync(claimFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim, 'no claim link for the people drag admin').toBeTruthy();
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

test.describe('dragging a card', () => {
  // One admin's people: a test at a time.
  test.describe.configure({ mode: 'serial' });
  test.use({ storageState: async ({}, use) => use(accounts().state) });

  test('a coach with a mouse: the bar shows where it lands, and the drop moves them here and on the site', async ({
    page,
  }) => {
    test.skip(onWebkit(), 'the mouse path is Chromium’s; WebKit runs the touch test');
    await page.setViewportSize({ width: 1280, height: 900 });
    await openPeople(page);
    const grid = page.locator('#people-staff-grid');
    const prefix = coachPrefix();
    const before = await ownOrder(grid, prefix);
    expect(before).toHaveLength(3);
    const [first, , last] = before;
    await card(grid, first).scrollIntoViewIfNeeded();

    await mouseDrag(page, card(grid, first), await afterCard(card(grid, last)), async () => {
      await expect(page.locator('body > .people-drop-bar')).toBeVisible();
      await expect(page.locator('body > .people-drag-copy')).toHaveCount(1);
      await expect(card(grid, first)).toHaveClass(/is-drag-origin/);
      await page.screenshot({ path: test.info().outputPath('people-drag-1280.png') });
    });
    await waitForDomQuiet(page);

    const after = moved(before, 0, 2);
    await expect.poll(() => ownOrder(grid, prefix)).toEqual(after);
    await expectToast(page, new RegExp(`^Moved ${first} to position \\d+ of \\d+\\.$`));
    await expect(card(grid, first)).toBeFocused();
    await expect(page.locator(LEFTOVERS)).toHaveCount(0);
    // The drop's click opened no popup.
    await expect(page.locator('dialog#person-dialog[open]')).toHaveCount(0);

    expect(await publicOrder(page, '/frc', '.staff-card h3', prefix)).toEqual(after);
  });

  // A drop is refused only when the people drawn either side of it are gone or
  // swapped (list_order::place_in_list, as on the Pages list): a coach added
  // to the shared staff list after this page drew it, by another browser,
  // refuses nothing. The drop lands between two of this spec's own coaches,
  // so no other worker's coach is a neighbour of it.
  test('a drop lands when someone was added to the grid since it was drawn', async ({ page, browser }) => {
    test.skip(onWebkit(), 'the mouse path is Chromium’s; WebKit runs the touch test');
    await page.setViewportSize({ width: 1280, height: 900 });
    await openPeople(page);
    const grid = page.locator('#people-staff-grid');
    const prefix = coachPrefix();
    const before = await ownOrder(grid, prefix);
    expect(before).toHaveLength(3);

    // Another browser, without scripts, adds a coach (last in the list). The
    // name is this spec's own and this run's, never one ownOrder reads.
    const added = `${addedPrefix()} ${Date.now().toString(36)}`;
    const other = await unscriptedAdmin(browser);
    const otherPage = await other.newPage();
    try {
      await gotoSettled(otherPage, '/admin/media/people/staff/new');
      await otherPage.locator('#staff-add-name').fill(added);
      await clickSettled(otherPage, '#staff-add-save');
      await expectToast(otherPage, `Added ${added}. They are not on the site until you publish them.`);
      // Not yet on the page that drags.
      await expect(personCard(page, 'staff', added)).toHaveCount(0);

      await card(grid, before[0]).scrollIntoViewIfNeeded();
      await mouseDrag(page, card(grid, before[0]), await afterCard(card(grid, before[1])));
      await waitForDomQuiet(page);

      const after = moved(before, 0, 1);
      await expect.poll(() => ownOrder(grid, prefix)).toEqual(after);
      await expectToast(page, new RegExp(`^Moved ${before[0]} to position \\d+ of \\d+\\.$`));
      await expect(card(grid, before[0])).toBeFocused();
      // The redraw shows the coach added meanwhile.
      await expect(personCard(page, 'staff', added)).toHaveCount(1);
    } finally {
      await removeAdded(otherPage);
      await other.close();
    }
  });

  // Someone else made the same move first: the drop lands where the person
  // already is, writes and says nothing, and the focus stays on their card.
  test('a drop where someone else already put them keeps the focus on the card', async ({ page, browser }) => {
    test.skip(onWebkit(), 'the mouse path is Chromium’s; WebKit runs the touch test');
    await page.setViewportSize({ width: 1280, height: 900 });
    await openPeople(page);
    const grid = page.locator('#people-staff-grid');
    const prefix = coachPrefix();
    const before = await ownOrder(grid, prefix);
    expect(before).toHaveLength(3);

    // Another browser, without scripts, moves the first one after the second.
    const other = await unscriptedAdmin(browser);
    try {
      const otherPage = await other.newPage();
      await gotoPersonPage(otherPage, 'staff', before[0]);
      await clickSettled(otherPage, '#person-later');
      await expect(otherPage.locator('#person-position')).toHaveText(/^Position \d+ of \d+ — after “/);
    } finally {
      await other.close();
    }

    // The same move here, from the order as drawn.
    await card(grid, before[0]).scrollIntoViewIfNeeded();
    await mouseDrag(page, card(grid, before[0]), await afterCard(card(grid, before[1])));
    await waitForDomQuiet(page);

    const after = moved(before, 0, 1);
    await expect.poll(() => ownOrder(grid, prefix)).toEqual(after);
    await expect(card(grid, before[0])).toBeFocused();
    await expect(page.locator('#people-editor-summary')).not.toContainText('Nothing was moved.');
    await expect(page.locator(LEFTOVERS)).toHaveCount(0);
  });

  test('Escape, and a drop where it already is, leave the order as it was', async ({ page }) => {
    test.skip(onWebkit(), 'the mouse path is Chromium’s; WebKit runs the touch test');
    await page.setViewportSize({ width: 1280, height: 900 });
    await openPeople(page);
    const grid = page.locator('#people-staff-grid');
    const prefix = coachPrefix();
    const before = await ownOrder(grid, prefix);
    await card(grid, before[0]).scrollIntoViewIfNeeded();

    await mouseDrag(page, card(grid, before[0]), await afterCard(card(grid, before[2])), async () => {
      await expect(page.locator('body > .people-drop-bar')).toBeVisible();
      await page.keyboard.press('Escape');
      await expect(page.locator('.people-drop-bar, .people-drag-copy')).toHaveCount(0);
    });
    await waitForDomQuiet(page);
    expect(await ownOrder(grid, prefix)).toEqual(before);

    // Onto its own right half: no bar, and nothing sent.
    const own = card(grid, before[1]);
    const box = (await own.boundingBox())!;
    await mouseDrag(page, own, { x: box.x + box.width * 0.85, y: box.y + box.height * 0.7 }, async () => {
      await expect(page.locator('body > .people-drag-copy')).toHaveCount(1);
      await expect(page.locator('body > .people-drop-bar')).toBeHidden();
    });
    await waitForDomQuiet(page);
    expect(await ownOrder(grid, prefix)).toEqual(before);
    await expect(page.locator(LEFTOVERS)).toHaveCount(0);
    await expect(page.locator('dialog#person-dialog[open]')).toHaveCount(0);
  });

  test('an alumnus moves within their year, and the public Alumni section follows', async ({ page }) => {
    test.skip(onWebkit(), 'the mouse path is Chromium’s; WebKit runs the touch test');
    await page.setViewportSize({ width: 1280, height: 900 });
    await openPeople(page);
    const grid = page.locator(`#people-alumni-grid-${ownYear()}`);
    await expect(grid).toHaveAttribute('data-drag', 'on');
    const prefix = graduatePrefix();
    const before = await ownOrder(grid, prefix);
    expect(before).toHaveLength(3);
    await grid.scrollIntoViewIfNeeded();

    await mouseDrag(page, card(grid, before[0]), await afterCard(card(grid, before[2])));
    await waitForDomQuiet(page);

    const after = moved(before, 0, 2);
    await expect.poll(() => ownOrder(grid, prefix)).toEqual(after);
    await expectToast(page, `Moved ${before[0]} to position 3 of 3.`);
    await expect(card(grid, before[0])).toBeFocused();

    expect(await publicOrder(page, '/alumni', '.alumni-card :is(h2, h3, h4)', prefix)).toEqual(after);
  });

  test('a drag cannot drop an alumnus into another year', async ({ page }) => {
    test.skip(onWebkit(), 'the mouse path is Chromium’s; WebKit runs the touch test');
    await page.setViewportSize({ width: 1280, height: 900 });
    await openPeople(page);
    const own = page.locator(`#people-alumni-grid-${ownYear()}`);
    // The neighbouring year (the other project's, which only its touch test,
    // on the staff grid, ever drags): both grids on screen at once.
    const other = page.locator(`#people-alumni-grid-${ownYear() === 1990 ? 1991 : 1990}`);
    const prefix = graduatePrefix();
    const before = await ownOrder(own, prefix);
    const otherBefore = await other.locator('li > button .person-card-name').allTextContents();
    await other.scrollIntoViewIfNeeded();
    await own.scrollIntoViewIfNeeded();
    await expect(other).toBeInViewport();
    const target = other.locator('li > button[data-person-index]').first();

    await mouseDrag(page, card(own, before[0]), await afterCard(target), async () => {
      await expect(page.locator('body > .people-drag-copy')).toHaveCount(1);
      await expect(page.locator('body > .people-drop-bar')).toBeHidden();
    });
    await waitForDomQuiet(page);
    expect(await ownOrder(own, prefix)).toEqual(before);
    expect(await other.locator('li > button .person-card-name').allTextContents()).toEqual(otherBefore);
    await expect(page.locator(LEFTOVERS)).toHaveCount(0);
  });

  test('a coach with a touch long press on a phone', async ({ page }) => {
    await page.setViewportSize({ width: 390, height: 844 });
    await openPeople(page);
    const grid = page.locator('#people-staff-grid');
    const prefix = coachPrefix();
    const before = await ownOrder(grid, prefix);
    expect(before).toHaveLength(3);
    // Last of the three to before the first: a drop in the left part of a card
    // lands before it.
    await card(grid, before[2]).scrollIntoViewIfNeeded();
    const from = await centre(card(grid, before[2]));
    const firstBox = (await card(grid, before[0]).boundingBox())!;
    const to = { x: firstBox.x + firstBox.width * 0.2, y: firstBox.y + firstBox.height / 2 };

    const touch = await finger(page);
    await touch.down(from);
    await page.waitForTimeout(650);
    await expect(card(grid, before[2])).toHaveClass(/is-drag-origin/);
    for (let step = 1; step <= 10; step += 1) {
      await touch.move({ x: from.x + ((to.x - from.x) * step) / 10, y: from.y + ((to.y - from.y) * step) / 10 });
    }
    await expect(page.locator('body > .people-drop-bar')).toBeVisible();
    await page.screenshot({ path: test.info().outputPath('people-drag-390.png') });
    await touch.up();
    await waitForDomQuiet(page);

    const after = moved(before, 2, 0);
    await expect.poll(() => ownOrder(grid, prefix)).toEqual(after);
    await expectToast(page, new RegExp(`^Moved ${before[2]} to position \\d+ of \\d+\\.$`));
    await expect(page.locator(LEFTOVERS)).toHaveCount(0);
    await expect(page.locator('dialog#person-dialog[open]')).toHaveCount(0);

    expect(await publicOrder(page, '/frc', '.staff-card h3', prefix)).toEqual(after);
  });
});

// One finger on the screen, as album-drag.spec.ts's `finger`: in Chromium
// through the DevTools protocol, in WebKit built in the page and dispatched
// on the element first touched (people_drag.js's touch logic runs, no native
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
