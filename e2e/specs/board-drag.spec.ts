import { test, expect, type Locator, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import {
  dragAdminClaimLinkFile,
  dragAdminCredentials,
  dragCoachCredentials,
  dragCoachStateFile,
} from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { createAccount } from '../accounts';
import { openNewTaskPopup } from '../task-board';
import { furthestScroll, letScrollSettle, watchScroll } from '../scroll-watch';
import { clickSettled, gotoSettled, submitForm, waitForDomQuiet } from '../wt-helpers';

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

type Credentials = { username: string; password: string };

async function signIn(page: Page, who: Credentials) {
  await gotoSettled(page, '/members');
  await submitForm(
    page,
    [
      ['#signin-username', who.username],
      ['#signin-password', who.password],
    ],
    '.button-primary',
  );
  await expect(page.locator('.account-panel')).toBeVisible();
}

function uniqueTitle(what: string): string {
  return `Drag ${what} ${randomUUID().slice(0, 8)}`;
}

// Created through the board's New task popup, staying on the board.
async function createTask(page: Page, title: string) {
  await gotoSettled(page, '/tasks');
  await openNewTaskPopup(page);
  await submitForm(page, [['#task-title', title]], '#task-create');
  await expect(page.locator('#board-dialog')).toBeHidden();
  await expect(page.locator('.board > [role="status"]')).toHaveText('Created.');
  await expect(card(page, title)).toBeVisible();
}

function card(page: Page, title: string): Locator {
  return page.locator('.board-card', { hasText: title });
}

function cardTitle(page: Page, title: string): Locator {
  return card(page, title).locator('a.card-title');
}

function column(page: Page, label: string): Locator {
  return page.locator('.board-column', { has: page.getByRole('heading', { name: new RegExp(`^${label} \\(`) }) });
}

function liveRegion(page: Page): Locator {
  return page.locator('.board > [role="status"]');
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
  await gotoSettled(page, '/tasks/notifications');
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
    const claim = readFileSync(dragAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim, 'no claim link for the board drag admin').toBeTruthy();
    await claimAccount(page, claim!, dragAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, dragAdminCredentials);
    const coachClaim = await createAccount(page, dragCoachCredentials.username, dragCoachCredentials.username, 'Coach');

    const coachContext = await browser.newContext();
    const coachPage = await coachContext.newPage();
    await claimAccount(coachPage, coachClaim, dragCoachCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(coachPage, dragCoachCredentials);
    await coachContext.storageState({ path: dragCoachStateFile });
    await coachContext.close();
  });
});

for (const how of ARRIVALS) {
  test.describe(`dragging a card, the board reached by ${how}`, () => {
    test.use({ storageState: dragCoachStateFile });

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

    test("the page stays put and focus is on the moved card's ⋯", async ({ page }) => {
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
      page.on('pageerror', (error) => errors.push(error));
      if (how === 'page load') {
        await page.goto('/tasks');
      } else {
        await gotoSettled(page, '/tasks/notifications');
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
