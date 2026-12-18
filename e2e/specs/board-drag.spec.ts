import { test, expect, type Locator, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import {
  dragAdminClaimLinkFile,
  dragAdminCredentials,
  dragCoachCredentials,
  dragCoachStateFile,
  dragWebkitAdminClaimLinkFile,
  dragWebkitAdminCredentials,
  dragWebkitCoachCredentials,
  dragWebkitCoachStateFile,
} from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { createAccount } from '../accounts';
import { addAssignee, openNewTaskPopup } from '../task-board';
import { furthestScroll, letScrollSettle, watchScroll } from '../scroll-watch';
import { clickSettled, gotoSettled, holdLiveTicks, submitForm, waitForDomQuiet } from '../wt-helpers';
import { expectToast } from '../toasts';

// Dragging a board card onto another column with a mouse or pen
// (resources/js/board_drag.js; spec 2026-11-30-board-drag-design.md). The
// script calls window.ntrBoardDrop, which board_view defines on the Ajax
// upgrade and for a board built after it, and the server moves the card
// through perform_move, announcing it and focusing the card's "⋯" in place.
//
// Every test runs twice: once on a board reached by a page load, and once on
// one reached by the task sub-nav's Board link in a running session. A
// function only defined on one of those paths passes the other (CLAUDE.md,
// "No Wt::JSlot for client-only behaviour").

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;

// This file also runs in WebKit (playwright.config.ts's `webkit-iphone`
// project), at the same time as the Chromium run, so each project has its own
// bootstrap admin and coach.
function onWebkit(): boolean {
  return test.info().project.name === 'webkit-iphone';
}

function accounts() {
  return onWebkit()
    ? {
        claimFile: dragWebkitAdminClaimLinkFile,
        admin: dragWebkitAdminCredentials,
        coach: dragWebkitCoachCredentials,
        state: dragWebkitCoachStateFile,
      }
    : { claimFile: dragAdminClaimLinkFile, admin: dragAdminCredentials, coach: dragCoachCredentials, state: dragCoachStateFile };
}

// The coach's saved session for whichever project is running.
const coachSession = async ({}, use: (state: string) => Promise<void>) => {
  await use(accounts().state);
};

type Credentials = { username: string; password: string };

async function signIn(page: Page, who: Credentials) {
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

function uniqueTitle(what: string): string {
  return `Drag ${what} ${randomUUID().slice(0, 8)}`;
}

// Created through the board's New task popup, staying on the board; with
// `mine`, assigned to this project's own coach, for a test that measures the
// board on /tasks/mine.
async function createTask(page: Page, title: string, mine = false) {
  await gotoSettled(page, '/tasks');
  await openNewTaskPopup(page);
  if (mine) {
    await addAssignee(page, accounts().coach.username, '#task-assignees');
  }
  await submitForm(page, [['#task-title', title]], '#task-create');
  await expect(page.locator('#board-dialog')).toBeHidden();
  await expectToast(page, 'Created.');
  await expect(card(page, title)).toBeVisible();
}

function card(page: Page, title: string): Locator {
  return page.locator('.board-card', { hasText: title });
}

function cardTitle(page: Page, title: string): Locator {
  return card(page, title).locator('a.card-title');
}

// The board summary's height with its margins: what showing a refusal adds
// above the columns.
async function summaryHeight(page: Page): Promise<number> {
  return page.locator('#board-summary').evaluate((el) => {
    const style = getComputedStyle(el);
    return (el as HTMLElement).offsetHeight + parseFloat(style.marginTop) + parseFloat(style.marginBottom);
  });
}

function column(page: Page, label: string): Locator {
  return page.locator('.board-column', { has: page.getByRole('heading', { name: new RegExp(`^${label} \\(`) }) });
}

// What a move said: a toast, heard from the page's one live region (the
// repeat mark trimmed by toHaveText). A refused move is said in the board's
// summary instead (boardSummary).
function liveRegion(page: Page): Locator {
  return page.locator('#toasts-live');
}

function boardSummary(page: Page): Locator {
  return page.locator('#board-summary');
}

async function centre(target: Locator): Promise<{ x: number; y: number }> {
  const box = await target.boundingBox();
  expect(box, 'nothing to drag to or from').toBeTruthy();
  return { x: box!.x + box!.width / 2, y: box!.y + box!.height / 2 };
}

// Where a press lands: a locator's centre, or a point inside it.
type Grip = Locator | { locator: Locator; position: { x: number; y: number } };

// A card's own padding, clear of its title and "⋯": a fresh task's meta row
// is empty, so this is the one part of every card that is always there.
function edgeOf(page: Page, title: string): Grip {
  return { locator: card(page, title), position: { x: 6, y: 6 } };
}

async function press(grip: Grip) {
  if ('position' in grip) {
    await grip.locator.hover({ position: grip.position });
  } else {
    await grip.hover();
  }
}

// Press on `from`, move in ten steps to `to`, run `during` while still held,
// and let go.
//
// The shared server's board fills up as the suite runs, so a card can sit far
// down its column with `to` (a short column) wholly above the window. When it
// is, the card is lifted first (a move past the threshold) and the window
// scrolled to `to` while it is held, as a person would with the wheel; the
// script re-tests the target on the next move.
async function mouseDrag(page: Page, from: Grip, to: Locator, during?: () => Promise<void>) {
  await press(from);
  await page.mouse.down();
  if (!(await isInWindow(page, to))) {
    const here = await pointerAt(from);
    await page.mouse.move(here.x + 12, here.y + 12, { steps: 3 });
    await to.evaluate((element) => element.scrollIntoView({ block: 'nearest' }));
  }
  const end = await visibleCentre(page, to);
  await page.mouse.move(end.x, end.y, { steps: 10 });
  if (during) await during();
  await page.mouse.up();
}

async function pointerAt(grip: Grip): Promise<{ x: number; y: number }> {
  if (!('position' in grip)) return centre(grip);
  const box = await grip.locator.boundingBox();
  expect(box, 'nothing to drag').toBeTruthy();
  return { x: box!.x + grip.position.x, y: box!.y + grip.position.y };
}

async function isInWindow(page: Page, target: Locator): Promise<boolean> {
  const box = await target.boundingBox();
  const view = page.viewportSize()!;
  if (!box) return false;
  return Math.min(box.y + box.height, view.height) - Math.max(box.y, 0) > 10;
}

// The centre of the part of `target` inside the window: a tall column's own
// centre can be below the fold, where nothing is under the pointer.
async function visibleCentre(page: Page, target: Locator): Promise<{ x: number; y: number }> {
  const box = await target.boundingBox();
  expect(box, 'nothing to drag to').toBeTruthy();
  const view = page.viewportSize()!;
  const top = Math.max(box!.y, 0);
  const bottom = Math.min(box!.y + box!.height, view.height);
  expect(bottom - top, 'the target is outside the window').toBeGreaterThan(10);
  return { x: box!.x + box!.width / 2, y: (top + bottom) / 2 };
}

// The board as each path reaches it: a fresh page load, or the sub-nav's
// Board link pressed in a session already running scripts.
const ARRIVALS = ['page load', 'in-app link'] as const;
type Arrival = (typeof ARRIVALS)[number];

async function reachBoard(page: Page, how: Arrival, path = '/tasks') {
  if (how === 'page load') {
    await gotoSettled(page, path);
    return;
  }
  await gotoSettled(page, '/tasks/archive');
  await clickSettled(page, '#tasks-tab-board');
  await expect(page).toHaveURL(/\/tasks$/);
  await expect(page.locator('.board[data-drag="on"]')).toBeVisible();
  if (path !== '/tasks') {
    // A filter chip is a page link: this leg is a document load.
    await clickSettled(page, page.locator(`a[href$="${path}"]`).first());
    await expect(page).toHaveURL(new RegExp(`${path}$`));
    await page.waitForLoadState('networkidle');
  }
  await waitForDomQuiet(page);
}

test.describe('fixture', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('a coach to drag cards as', async ({ page, browser }) => {
    test.setTimeout(90_000);
    const { claimFile, admin, coach, state } = accounts();
    const claim = readFileSync(claimFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim, 'no claim link for the board drag admin').toBeTruthy();
    await claimAccount(page, claim!, admin.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, admin);
    const coachClaim = await createAccount(page, coach.username, coach.username, 'Coach');

    const coachContext = await browser.newContext();
    const coachPage = await coachContext.newPage();
    await claimAccount(coachPage, coachClaim, coach.password, { spentAfterPendingIsClaimed: true });
    await signIn(coachPage, coach);
    await coachContext.storageState({ path: state });
    await coachContext.close();
  });
});

for (const how of ARRIVALS) {
  test.describe(`dragging a card, the board reached by ${how}`, () => {
    test.use({ storageState: coachSession });

    test('dragging a card onto another column moves it and announces it', async ({ page }) => {
      const title = uniqueTitle('moves');
      await createTask(page, title);
      await reachBoard(page, how);
      await expect(column(page, 'To do').locator('.board-card', { hasText: title })).toBeVisible();

      await mouseDrag(page, edgeOf(page, title), column(page, 'In progress'), async () => {
        await expect(column(page, 'In progress')).toHaveClass(/is-drop-over/);
        await expect(column(page, 'Review')).toHaveClass(/is-drop-target/);
        await expect(column(page, 'To do')).not.toHaveClass(/is-drop-target/);
        await expect(card(page, title).first()).toHaveClass(/is-drag-origin/);
        await expect(page.locator('body > .board-drag-copy')).toHaveCount(1);
      });

      await expect(liveRegion(page)).toHaveText(`${title} moved to In progress.`);
      await expect(column(page, 'In progress').locator('.board-card').first()).toContainText(title);
      await expect(column(page, 'To do').locator('.board-card', { hasText: title })).toHaveCount(0);
      await expect(page.locator('.board-drag-copy')).toHaveCount(0);
      await expect(page.locator('.is-drop-target')).toHaveCount(0);
    });

    test('a plain click on the title still opens the quick look', async ({ page }) => {
      const title = uniqueTitle('click');
      await createTask(page, title);
      await reachBoard(page, how);
      await clickSettled(page, cardTitle(page, title));
      await expect(page.locator('#board-dialog')).toBeVisible();
      await expect(page.locator('#board-dialog-title')).toHaveText(title);
    });

    test('a pen hovering a card stops it panning, and anything else gives the pan back', async ({ page }) => {
      // touch-action covers pens: a pen press on a card started a pan, which
      // cancelled the pointer and dropped the card back (review #30).
      const title = uniqueTitle('pen');
      await createTask(page, title);
      await reachBoard(page, how);
      const target = card(page, title).first();
      await expect(target).toHaveCSS('touch-action', 'auto');
      await target.dispatchEvent('pointerover', { pointerType: 'pen', bubbles: true, isPrimary: true });
      await expect(target).toHaveCSS('touch-action', 'none');
      await target.dispatchEvent('pointerover', { pointerType: 'mouse', bubbles: true, isPrimary: true });
      await expect(target).toHaveCSS('touch-action', 'auto');
    });

    test('a drag that starts on the title does not', async ({ page }) => {
      const title = uniqueTitle('title drag');
      await createTask(page, title);
      await reachBoard(page, how);
      await mouseDrag(page, cardTitle(page, title), column(page, 'Review'));
      await expect(liveRegion(page)).toHaveText(`${title} moved to Review.`);
      await waitForDomQuiet(page);
      await expect(page.locator('#board-dialog')).toBeHidden();
      await expect(page).toHaveURL(/\/tasks$/);
    });

    test("Escape and a drop on the card's own column leave it where it was", async ({ page }) => {
      const title = uniqueTitle('stays');
      await createTask(page, title);
      await reachBoard(page, how);
      const before = await liveRegion(page).textContent();

      await mouseDrag(page, edgeOf(page, title), column(page, 'Done'), async () => {
        await expect(column(page, 'Done')).toHaveClass(/is-drop-over/);
        await page.keyboard.press('Escape');
        await expect(page.locator('.board-drag-copy')).toHaveCount(0);
        await expect(page.locator('.is-drop-target')).toHaveCount(0);
      });
      await waitForDomQuiet(page);

      await mouseDrag(page, edgeOf(page, title), column(page, 'To do').locator('h2'), async () => {
        await expect(page.locator('body > .board-drag-copy')).toHaveCount(1);
        await expect(column(page, 'To do')).not.toHaveClass(/is-drop-target/);
      });
      await waitForDomQuiet(page);

      await expect(liveRegion(page)).toHaveText(before ?? '');
      await expect(column(page, 'To do').locator('.board-card', { hasText: title })).toBeVisible();
      await expect(page.locator('.board-drag-copy')).toHaveCount(0);
      await expect(page.locator('.is-drop-target')).toHaveCount(0);
      await expect(page.locator('.is-drag-origin')).toHaveCount(0);
      await expect(page.locator('#board-dialog')).toBeHidden();
    });

    test("the page stays put and focus is on the moved card's ⋯", async ({ page, browser }) => {
      await page.setViewportSize({ width: 1280, height: 500 });
      const title = uniqueTitle('stays put');
      await createTask(page, title);
      await reachBoard(page, how);
      // A warm-up drag, deliberately unmeasured. The board's live region is
      // empty on arrival, and the first sentence written into it pushes every
      // column down (about 57px; a "⋯" menu move does the same, and Chrome's
      // scroll anchoring then shifts scrollY to keep the cards in place). That
      // is the region's own layout, not the drag's. This test measures whether
      // a drop scrolls the page, so the region is given its first sentence
      // here and the measured drop below only replaces it.
      await mouseDrag(page, edgeOf(page, title), column(page, 'In progress'));
      await expect(liveRegion(page)).toHaveText(`${title} moved to In progress.`);
      await waitForDomQuiet(page);
      // Room below the board, so a column getting shorter cannot pull the
      // window up against the end of the page.
      await page.evaluate(() => {
        document.body.style.paddingBottom = '1000px';
      });
      // The card 120px below the top of the window, so the press needs no
      // scroll to reach it (a hover scrolls a hidden target into view).
      const y = await cardTitle(page, title).evaluate((element) => {
        window.scrollTo(0, window.scrollY + element.getBoundingClientRect().top - 120);
        return window.scrollY;
      });
      expect(y, 'the board does not scroll far enough to test keeping its place').toBeGreaterThan(20);
      await letScrollSettle(page);

      // Watched from the moment before letting go: reaching Review may have
      // needed a scroll while the card was held (see mouseDrag).
      let held = 0;
      await mouseDrag(page, cardTitle(page, title), column(page, 'Review'), async () => {
        await letScrollSettle(page);
        held = await page.evaluate(() => window.scrollY);
        await watchScroll(page);
      });
      await expect(liveRegion(page)).toHaveText(`${title} moved to Review.`);
      await waitForDomQuiet(page);
      await letScrollSettle(page);

      expect(await furthestScroll(page), 'furthest the page moved').toBeLessThan(2);
      expect(Math.abs((await page.evaluate(() => window.scrollY)) - held)).toBeLessThan(2);
      const focused = page.locator(':focus');
      await expect(focused).toHaveAccessibleName(`Move ${title}`);
      await expect(column(page, 'Review').locator('.board-card', { hasText: title }).locator(':focus')).toHaveCount(1);

      // A refused drop keeps the page in place too. The card is moved to Done
      // in another browser while this one holds it, so this board's drop is
      // stale: the refusal rebuilds the board under the pressed title, and
      // without a focus of its own Wt.js focuses the last thing it saw
      // focused, at the top. While the card is held: a board left open draws
      // another browser's move within one tick (live_updates.js), and sends
      // no tick while a drag is under way.
      const other = await browser.newContext({ storageState: accounts().state });
      const otherPage = await other.newPage();
      await gotoSettled(otherPage, '/tasks');

      await letScrollSettle(page);
      let columnAt = 0;
      await mouseDrag(page, cardTitle(page, title), column(page, 'In progress'), async () => {
        await mouseDrag(otherPage, edgeOf(otherPage, title), column(otherPage, 'Done'));
        await expect(liveRegion(otherPage)).toHaveText(`${title} moved to Done.`);
        await other.close();
        await letScrollSettle(page);
        columnAt = (await column(page, 'In progress').boundingBox())?.y ?? Number.NaN;
        await watchScroll(page);
      });
      await expect(boardSummary(page)).toHaveText(
        `${title} was not moved: someone else moved it to Done. The board has been updated.`,
      );
      await waitForDomQuiet(page);
      await letScrollSettle(page);

      // The refusal is shown in the board's summary, above the columns, so the
      // columns may move by the summary's height (or the browser's scroll
      // anchoring scroll by it instead): that one step, never a jump to the
      // top and back.
      const shown = await summaryHeight(page);
      expect(await furthestScroll(page), 'the page moved only by the summary it showed').toBeLessThanOrEqual(
        shown + 2,
      );
      expect(
        Math.abs(((await column(page, 'In progress').boundingBox())?.y ?? Number.NaN) - columnAt),
        'the column moved only by the summary it showed',
      ).toBeLessThanOrEqual(shown + 2);
      await expect(page.locator(':focus')).toHaveAccessibleName(`Move ${title}`);
    });

    test('two drags back to back both land', async ({ page }) => {
      const title = uniqueTitle('twice');
      await createTask(page, title);
      await reachBoard(page, how);
      await mouseDrag(page, edgeOf(page, title), column(page, 'In progress'));
      await expect(column(page, 'In progress').locator('.board-card', { hasText: title })).toBeVisible();
      await mouseDrag(page, edgeOf(page, title), column(page, 'Done'));
      await expect(liveRegion(page)).toHaveText(`${title} moved to Done.`);
      await expect(column(page, 'Done').locator('.board-card', { hasText: title })).toBeVisible();
    });

    test('a press on ⋯ that moves does not lift, and its click opens the menu', async ({ page }) => {
      const title = uniqueTitle('menu');
      await createTask(page, title);
      await reachBoard(page, how);
      const more = card(page, title).getByRole('button', { name: `Move ${title}` });
      await more.hover();
      const at = await centre(more);
      await page.mouse.down();
      await page.mouse.move(at.x - 20, at.y, { steps: 5 });
      await expect(page.locator('.board-drag-copy')).toHaveCount(0);
      await expect(page.locator('.is-drop-target')).toHaveCount(0);
      await page.mouse.move(at.x, at.y, { steps: 5 });
      await page.mouse.up();
      await expect(card(page, title).locator('.card-move-menu')).toBeVisible();
    });

    test('a drag right after arriving lifts and moves or does nothing, and never throws', async ({ page }) => {
      const title = uniqueTitle('early');
      await createTask(page, title);
      const errors: Error[] = [];
      page.on('pageerror', (error) => {
        // WebKit reports the request Wt still had in flight when this test
        // navigates as an "access control" error; it is the navigation's own
        // abort, not anything the drag script did, and Chromium is silent.
        if (onWebkit() && /XMLHttpRequest cannot load .*access control checks/.test(String(error))) return;
        errors.push(error);
      });
      if (how === 'page load') {
        await page.goto('/tasks');
      } else {
        await gotoSettled(page, '/tasks/archive');
        await page.locator('#tasks-tab-board').click();
      }
      await expect(card(page, title)).toBeVisible();
      await mouseDrag(page, edgeOf(page, title), column(page, 'In progress'));
      await waitForDomQuiet(page);
      await expect(page.locator('.board-drag-copy')).toHaveCount(0);
      await expect(page.locator('.is-drop-target')).toHaveCount(0);
      const moved = await column(page, 'In progress').locator('.board-card', { hasText: title }).count();
      const stayed = await column(page, 'To do').locator('.board-card', { hasText: title }).count();
      expect(moved + stayed).toBe(1);
      expect(errors).toEqual([]);
    });

    test('navigating away mid-drag leaves no copy behind', async ({ page }) => {
      const title = uniqueTitle('away');
      await createTask(page, title);
      await reachBoard(page, how);
      await press(edgeOf(page, title));
      await page.mouse.down();
      const end = await visibleCentre(page, column(page, 'To do'));
      await page.mouse.move(end.x, end.y, { steps: 10 });
      await expect(page.locator('body > .board-drag-copy')).toHaveCount(1);
      await page.evaluate(() => {
        const tab = document.querySelector<HTMLAnchorElement>('#tasks-tab-timeline');
        tab?.click();
      });
      await page.mouse.up();
      await expect(page).toHaveURL(/\/tasks\/timeline/);
      await waitForDomQuiet(page);
      await expect(page.locator('.board-drag-copy')).toHaveCount(0);
      await expect(page.locator('html.board-drag-active')).toHaveCount(0);
    });

    test('the bar never appears at 1280px', async ({ page }) => {
      await page.setViewportSize({ width: 1280, height: 800 });
      const title = uniqueTitle('no bar');
      await createTask(page, title);
      await reachBoard(page, how);
      await mouseDrag(page, edgeOf(page, title), column(page, 'Review'), async () => {
        await expect(page.locator('body > .board-drag-copy')).toHaveCount(1);
        await expect(page.locator('.board-drop-bar')).toHaveCount(0);
      });
      await expect(liveRegion(page)).toHaveText(`${title} moved to Review.`);
      await expect(page.locator('.board-drop-bar')).toHaveCount(0);
      await expect(page.locator('.board-drop-strip')).toHaveCount(0);
    });

    test('on /tasks/unassigned a dragged card moves and is announced', async ({ page }) => {
      const title = uniqueTitle('unassigned');
      await createTask(page, title);
      await reachBoard(page, how, '/tasks/unassigned');
      await expect(card(page, title)).toBeVisible();
      await mouseDrag(page, edgeOf(page, title), column(page, 'Review'));
      await expect(liveRegion(page)).toHaveText(`${title} moved to Review.`);
      await expect(column(page, 'Review').locator('.board-card', { hasText: title })).toBeVisible();
    });
  });
}

// ── On a phone: a long press lifts, a drop bar at the bottom ─────────────────

type Point = { x: number; y: number };

// The bar covers the bottom of the window while a card is held: the part of
// a target a finger can reach is what lies above it.
async function reachableCentre(page: Page, target: Locator): Promise<Point> {
  const box = await target.boundingBox();
  expect(box, 'nothing to drag to').toBeTruthy();
  const view = page.viewportSize()!;
  const bars = page.locator('.board-drop-bar');
  const bar = (await bars.count()) > 0 ? await bars.boundingBox() : null;
  const floor = Math.min(view.height, bar ? bar.y - 60 : view.height - 60);
  const top = Math.max(box!.y, 60);
  const bottom = Math.min(box!.y + box!.height, floor);
  expect(bottom - top, 'the target is outside the reachable window').toBeGreaterThan(10);
  return { x: box!.x + box!.width / 2, y: (top + bottom) / 2 };
}

// One finger on the screen. In Chromium it goes through the DevTools
// protocol, so the browser's own gesture handling (scrolling, the non-passive
// touchmove) runs as it would for a person. WebKit has no such protocol here,
// Playwright's touchscreen only taps, and WebKit refuses `new Touch(...)`, so
// there the touch events are built in the page and dispatched on the element
// first touched, as a browser does: board_drag.js's touch logic runs, but no
// native scrolling or gesture handling does.
interface Finger {
  down(at: Point): Promise<void>;
  move(at: Point): Promise<void>;
  up(): Promise<void>;
  cancel(): Promise<void>;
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
      cancel: async () => {
        await cdp.send('Input.dispatchTouchEvent', { type: 'touchCancel', touchPoints: [] });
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
    cancel: () => send('touchcancel'),
  };
}

// A finger: down on `from`, held `holdMs`, ten moves to `to` (resolved once
// the hold is over, so a bar entry can be named), `during` while still down,
// then up (see `finger` for how it reaches each browser). A Locator `to` in the drop bar is pressed at its centre; one that is
// a column outside the window is scrolled to while the card is held, as
// auto-scroll would, and pressed at the part of it above the bar.
async function touchDrag(
  page: Page,
  from: Point,
  to: Locator | Point,
  holdMs = 600,
  during?: () => Promise<void>,
) {
  const touch = await finger(page);
  await touch.down(from);
  if (holdMs > 0) await page.waitForTimeout(holdMs);
  let end: Point;
  if ('x' in to) {
    end = to;
  } else if (await to.evaluate((element) => element.closest('.board-drop-bar') !== null)) {
    end = await centre(to);
  } else {
    const box = await to.boundingBox();
    const view = page.viewportSize()!;
    if (!box || box.y > view.height - 260 || box.y + box.height < 60) {
      await to.evaluate((element) => {
        const top = element.getBoundingClientRect().top;
        window.scrollBy(0, top - 120);
      });
    }
    end = await reachableCentre(page, to);
  }
  for (let step = 1; step <= 10; step += 1) {
    const x = from.x + ((end.x - from.x) * step) / 10;
    const y = from.y + ((end.y - from.y) * step) / 10;
    await touch.move({ x, y });
  }
  if (during) await during();
  await touch.up();
}

// The card scrolled to `at` px below the top of the window, with room below
// the board to scroll into; its edge (clear of the title and "⋯") returned.
async function placeCard(page: Page, title: string, at = 200): Promise<Point> {
  await page.evaluate(() => {
    document.body.style.paddingBottom = '1200px';
  });
  await card(page, title).evaluate((element, offset) => {
    window.scrollBy(0, element.getBoundingClientRect().top - offset);
  }, at);
  await letScrollSettle(page);
  const box = await card(page, title).boundingBox();
  expect(box, 'no card').toBeTruthy();
  return { x: box!.x + 8, y: box!.y + 8 };
}

test.describe('on a phone', () => {
  test.use({ storageState: coachSession, viewport: { width: 390, height: 844 }, hasTouch: true, isMobile: true });

  test('hold, then drop on a stacked column', async ({ page }) => {
    const title = uniqueTitle('phone column');
    await createTask(page, title);
    await gotoSettled(page, '/tasks');
    const from = await placeCard(page, title);
    await touchDrag(page, from, column(page, 'In progress'), 600, async () => {
      await expect(page.locator('body > .board-drag-copy')).toHaveCount(1);
      await expect(column(page, 'In progress')).toHaveClass(/is-drop-over/);
    });
    await expect(liveRegion(page)).toHaveText(`${title} moved to In progress.`);
    await expect(column(page, 'In progress').locator('.board-card', { hasText: title })).toBeVisible();
    await expect(page.locator('.board-drop-bar')).toHaveCount(0);
    await expect(page.locator('.board-drag-copy')).toHaveCount(0);
  });

  test('hold, then drop on a bar entry', async ({ page }) => {
    const title = uniqueTitle('phone bar');
    await createTask(page, title);
    await gotoSettled(page, '/tasks');
    const from = await placeCard(page, title);
    const done = page.locator('.board-drop-bar-target[data-status="done"]');
    await touchDrag(page, from, done, 600, async () => {
      await expect(page.locator('body > .board-drop-bar[aria-hidden="true"]')).toBeVisible();
      await expect(page.locator('.board-drop-bar-heading')).toHaveText('Drop on a column to move it');
      await expect(page.locator('.board-drop-bar-target')).toHaveCount(4);
      await expect(page.locator('.board-drop-bar-target.is-current')).toHaveText('To do (now)');
      await expect(page.locator('.board-drop-bar-cancel')).toHaveText('Drop here to cancel');
      await expect(done).toHaveClass(/is-drop-over/);
    });
    await expect(liveRegion(page)).toHaveText(`${title} moved to Done.`);
    await expect(column(page, 'Done').locator('.board-card', { hasText: title })).toHaveCount(1);
    await expect(page.locator('.board-drop-bar')).toHaveCount(0);
  });

  test('"Drop here to cancel" and the "(now)" entry move nothing', async ({ page }) => {
    const title = uniqueTitle('phone cancel');
    await createTask(page, title);
    await gotoSettled(page, '/tasks');
    const before = await liveRegion(page).textContent();
    let from = await placeCard(page, title);
    await touchDrag(page, from, page.locator('.board-drop-bar-cancel'));
    await waitForDomQuiet(page);
    await expect(page.locator('.board-drop-bar')).toHaveCount(0);
    from = await placeCard(page, title);
    await touchDrag(page, from, page.locator('.board-drop-bar-target.is-current'));
    await waitForDomQuiet(page);
    await expect(page.locator('.board-drop-bar')).toHaveCount(0);
    await expect(liveRegion(page)).toHaveText(before ?? '');
    await expect(column(page, 'To do').locator('.board-card', { hasText: title })).toBeVisible();
    await expect(page.locator('.is-drag-origin')).toHaveCount(0);
    await expect(page.locator('.board-drag-copy')).toHaveCount(0);
    await expect(page.locator('#board-dialog')).toBeHidden();
  });

  test('a quick swipe scrolls and lifts nothing', async ({ page }) => {
    test.skip(onWebkit(), 'touch synthesised in the page does not scroll it (see `finger`)');
    const title = uniqueTitle('phone swipe');
    await createTask(page, title);
    await gotoSettled(page, '/tasks');
    const from = await placeCard(page, title, 500);
    const scrolled = await page.evaluate(() => window.scrollY);
    const before = await liveRegion(page).textContent();
    await touchDrag(page, from, { x: from.x, y: from.y - 300 }, 0, async () => {
      await expect(page.locator('.board-drag-copy')).toHaveCount(0);
    });
    await letScrollSettle(page);
    expect(await page.evaluate(() => window.scrollY)).not.toBe(scrolled);
    await expect(page.locator('.board-drag-copy')).toHaveCount(0);
    await expect(page.locator('.board-drop-bar')).toHaveCount(0);
    await expect(liveRegion(page)).toHaveText(before ?? '');
  });

  test('holding a lifted card at the bottom edge scrolls the page', async ({ page }) => {
    const title = uniqueTitle('phone edge');
    await createTask(page, title);
    await gotoSettled(page, '/tasks');
    const from = await placeCard(page, title);
    const touch = await finger(page);
    await touch.down(from);
    await page.waitForTimeout(600);
    await expect(page.locator('.board-drop-bar')).toBeVisible();
    const bar = (await page.locator('.board-drop-bar').boundingBox())!;
    const start = await page.evaluate(() => window.scrollY);
    for (let step = 1; step <= 10; step += 1) {
      const y = from.y + ((bar.y - 10 - from.y) * step) / 10;
      await touch.move({ x: from.x, y });
    }
    await page.waitForTimeout(500);
    expect(await page.evaluate(() => window.scrollY)).toBeGreaterThan(start);
    await touch.cancel();
    await expect(page.locator('.board-drag-copy')).toHaveCount(0);
    await expect(page.locator('.board-drop-bar')).toHaveCount(0);
  });

  test('a lifted card and the drop bar do not make the page scroll sideways', async ({ page }) => {
    const title = uniqueTitle('phone sideways');
    await createTask(page, title);
    await gotoSettled(page, '/tasks');
    const from = await placeCard(page, title);
    await touchDrag(page, from, { x: from.x + 40, y: from.y + 40 }, 600, async () => {
      await expect(page.locator('body > .board-drag-copy')).toHaveCount(1);
      await expect(page.locator('.board-drop-bar')).toBeVisible();
      const widths = await page.evaluate(() => ({
        page: document.documentElement.scrollWidth,
        window: window.innerWidth,
      }));
      expect(widths.page, JSON.stringify(widths)).toBeLessThanOrEqual(widths.window);
    });
    await expect(page.locator('.board-drop-bar')).toHaveCount(0);
  });

  test('after a refused bar drop while scrolled down, the strip shows the refusal and then goes', async ({
    page,
    browser,
  }) => {
    const title = uniqueTitle('phone strip');
    // On the board of tasks assigned to this project's own coach: the whole
    // board is shared with every spec running at the same time, and the
    // refusal redraws it, so a card another spec added to a column above
    // Review in the meantime moves Review by its height (CLAUDE.md, "Two e2e
    // races that look like flakes").
    await createTask(page, title, true);
    await gotoSettled(page, '/tasks/mine');
    // Moved to Review first, the third stacked column, well below the board's
    // summary. A move is a toast at the foot of the screen, in sight already,
    // so it draws no strip.
    let from = await placeCard(page, title);
    await touchDrag(page, from, page.locator('.board-drop-bar-target[data-status="review"]'));
    await expect(liveRegion(page)).toHaveText(`${title} moved to Review.`);
    await waitForDomQuiet(page);
    expect(await page.locator('.board-drop-strip').count(), 'a strip for a move').toBe(0);

    // Moved to Done in another browser while this one holds the card (below),
    // so this board's drop is stale: a board left open draws another
    // browser's move within one tick (live_updates.js), and sends no tick
    // while a drag is under way.
    const other = await browser.newContext({ storageState: accounts().state });
    const otherPage = await other.newPage();
    await gotoSettled(otherPage, '/tasks');

    from = await placeCard(page, title);
    // The summary is hidden until the refusal, so it is the board's top that
    // must be far enough above the window for the summary, once shown at it,
    // to stay out of sight.
    const board = await page.locator('.board').boundingBox();
    expect(board, 'no board').toBeTruthy();
    expect(board!.y + 160, 'the summary, once shown, would be in sight').toBeLessThan(0);
    // Measured with the card held over the bar's entry, just before letting
    // go: on its way there the finger crosses the band above the bar, which
    // auto-scrolls the window for as long as it is in it (longer the slower
    // the machine), and that scroll is the drag's, not the refusal's.
    let columnAt = Number.NaN;
    await touchDrag(page, from, page.locator('.board-drop-bar-target[data-status="in_progress"]'), 600, async () => {
      try {
        // The other browser is at phone width too (the context takes this
        // describe's viewport), so its card goes to Done through the bar: a
        // drag onto the Done column would let go wherever the bar then covers.
        await mouseBarDrop(otherPage, edgeOf(otherPage, title), 'done');
        await expect(liveRegion(otherPage)).toHaveText(`${title} moved to Done.`);
      } finally {
        await other.close();
      }
      await letScrollSettle(page);
      columnAt = (await column(page, 'Review').boundingBox())?.y ?? Number.NaN;
      await watchScroll(page);
    });
    const refusal = `${title} was not moved: someone else moved it to Done. The board has been updated.`;
    await expect(boardSummary(page)).toHaveText(refusal);
    const strip = page.locator('body > .board-drop-strip[aria-hidden="true"]');
    await expect(strip).toBeVisible();
    await expect(strip).toHaveText(refusal);
    // Never a pointer target: a strip over a later lift's bar must not take its drops.
    await expect(strip).toHaveCSS('pointer-events', 'none');
    await expect(strip).toHaveCount(0, { timeout: 6_000 });
    // The summary, out of sight above, grew: the column moves by its height,
    // or scroll anchoring scrolls by it instead, and nothing more.
    const shown = await summaryHeight(page);
    expect(await furthestScroll(page), 'the page moved only by the summary it showed').toBeLessThanOrEqual(shown + 2);
    expect(
      Math.abs(((await column(page, 'Review').boundingBox())?.y ?? Number.NaN) - columnAt),
      'the column moved only by the summary it showed',
    ).toBeLessThanOrEqual(shown + 2);
  });

  // The bar appears under a finger held low on the screen: letting go there
  // without moving is a hold put down, never a drop on the entry beneath.
  test('a hold released without moving, where the bar appears, moves nothing', async ({ page }) => {
    const title = uniqueTitle('phone still');
    await createTask(page, title);
    await gotoSettled(page, '/tasks');
    const before = await liveRegion(page).textContent();

    // Where the bar's Review entry lies, from a lift put back with touchcancel.
    let from = await placeCard(page, title);
    const measuring = await finger(page);
    await measuring.down(from);
    await page.waitForTimeout(600);
    const review = await page.locator('.board-drop-bar-target[data-status="review"]').boundingBox();
    expect(review, 'no bar on the measuring lift').toBeTruthy();
    await measuring.cancel();
    await expect(page.locator('.board-drop-bar')).toHaveCount(0);

    // Room above the board, so the card can be scrolled down to the bar.
    await page.evaluate(() => {
      document.body.style.paddingTop = '900px';
    });
    from = await placeCard(page, title, review!.y + review!.height / 2 - 8);

    const touch = await finger(page);
    await touch.down(from);
    await page.waitForTimeout(600);
    await expect(page.locator('.board-drop-bar')).toBeVisible();
    const under = await page.evaluate(({ x, y }) => {
      const hit = document.elementFromPoint(x, y);
      const entry = hit && hit.closest('.board-drop-bar-target');
      return entry ? entry.getAttribute('data-status') : null;
    }, from);
    expect(under, 'the finger is not over a bar entry, so this proves nothing').toBe('review');
    await touch.up();
    await waitForDomQuiet(page);

    await expect(page.locator('.board-drop-bar')).toHaveCount(0);
    await expect(page.locator('.board-drag-copy')).toHaveCount(0);
    await expect(page.locator('.is-drag-origin')).toHaveCount(0);
    await expect(liveRegion(page)).toHaveText(before ?? '');
    await expect(column(page, 'To do').locator('.board-card', { hasText: title })).toBeVisible();
    await expect(page.locator('#board-dialog')).toBeHidden();
  });
});

// ── At phone width with a mouse: the bar without a touch ─────────────────────

// Pressed on `grip`, lifted, carried to the bar's entry for `status`, let go.
// `during` runs once the card is lifted, before it is carried to the entry:
// a board sends no tick while a drag is under way, so another browser's write
// made then is still unseen when this one lets go.
async function mouseBarDrop(
  page: Page,
  grip: Grip,
  status: string,
  release = true,
  during?: () => Promise<void>,
) {
  await press(grip);
  await page.mouse.down();
  const here = await pointerAt(grip);
  await page.mouse.move(here.x + 12, here.y + 12, { steps: 3 });
  const entry = page.locator(`.board-drop-bar-target[data-status="${status}"]`);
  await expect(entry).toBeVisible();
  if (during) await during();
  const end = await centre(entry);
  await page.mouse.move(end.x, end.y, { steps: 10 });
  if (release) await page.mouse.up();
}

test.describe('at phone width with a mouse', () => {
  test.use({ storageState: coachSession, viewport: { width: 390, height: 844 } });

  // The outcome watcher of one drop runs for a while after it: its strip must
  // never be drawn over the bar of a card lifted before the answer came.
  test('a lift before the last drop is answered shows no strip over its bar', async ({ page, browser }) => {
    const first = uniqueTitle('mouse first');
    const second = uniqueTitle('mouse second');
    await createTask(page, first);
    await createTask(page, second);
    await gotoSettled(page, '/tasks');
    // Both to Review, the third stacked column, well below the live region.
    await mouseBarDrop(page, edgeOf(page, first), 'review');
    await expect(liveRegion(page)).toHaveText(`${first} moved to Review.`);
    await waitForDomQuiet(page);
    await mouseBarDrop(page, edgeOf(page, second), 'review');
    await expect(liveRegion(page)).toHaveText(`${second} moved to Review.`);
    await expect(page.locator('.board-drop-strip')).toHaveCount(0, { timeout: 6_000 });
    await waitForDomQuiet(page);

    // The first card is moved to Done in another browser while this one holds
    // it (below), so this board's drop of it is refused: a refusal is what a
    // strip repeats (a move is a toast). While it is held: a board left open
    // draws another browser's move within one tick (live_updates.js), and
    // sends no tick while a drag is under way.
    const other = await browser.newContext({ storageState: accounts().state });
    const otherPage = await other.newPage();
    await gotoSettled(otherPage, '/tasks');

    await placeCard(page, first, 300);
    const region = await page.locator('.board > .form-summary').boundingBox();
    expect(region === null || region.y + region.height < 0, 'the summary is still in sight').toBe(true);
    await expect(card(page, second)).toBeInViewport();

    // No tick from here on: the refusal must come from the drop. A tick that
    // came due during the drag goes out at the release, in the same request
    // as the drop (Wt sends the drop's signal some 60 ms after the release),
    // so the hold below held the tick too, and the second lift waited for its
    // answer (board_drag.js) past the last move this test makes.
    await holdLiveTicks(page);

    // The first drop's answer held back until the second card is lifted.
    const firstId = await card(page, first).getAttribute('data-task-id');
    let holdNext = true;
    await page.route('**/*', async (route) => {
      const body = route.request().postData() ?? '';
      if (holdNext && body.includes('&name=boardDrop&') && body.includes(`&a0=${firstId}&`)) {
        holdNext = false;
        await new Promise((resolve) => setTimeout(resolve, 1500));
      }
      await route.continue();
    });
    await mouseBarDrop(page, edgeOf(page, first), 'in_progress', true, async () => {
      try {
        await mouseDrag(otherPage, edgeOf(otherPage, first), column(otherPage, 'Done'));
        await expect(liveRegion(otherPage)).toHaveText(`${first} moved to Done.`);
      } finally {
        await other.close();
      }
    });
    await mouseBarDrop(page, edgeOf(page, second), 'in_progress', false);
    await expect(boardSummary(page)).toHaveText(
      `${first} was not moved: someone else moved it to Done. The board has been updated.`,
    );
    await page.waitForTimeout(200);
    await expect(page.locator('.board-drop-bar')).toBeVisible();
    // Counted once, never retried: a strip removes itself after a few seconds,
    // so a retrying assertion would wait it out and pass.
    expect(await page.locator('.board-drop-strip').count(), 'a strip over the lifted card\'s bar').toBe(0);
    await page.mouse.up();
    await page.unroute('**/*');
    await expect(liveRegion(page)).toHaveText(`${second} moved to In progress.`);
  });
});
