import { test, expect, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import {
  searchAdminClaimLinkFile,
  searchAdminCredentials,
  searchCoachCredentials,
  searchCoachStateFile,
} from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { createAccount } from '../accounts';
import { addAssignee, archiveTask, openNewTaskPopup } from '../task-board';
import { clickSettled, gotoSettled, markUnscripted, submitForm, waitForDomQuiet } from '../wt-helpers';
import { expectToast, expectToastContaining } from '../toasts';

// Searching the board (spec 2026-12-17-checklists-copy-search-design.md,
// Part 3): #board-search filters the board in place as it is typed, the
// address follows on Enter and on leaving the box, the chips keep the query,
// and without scripts Search posts to the address. The board is shared by
// every worker, so each test searches for a word only its own tasks hold.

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
    'main .button-primary',
  );
  await expect(page.locator('.account-panel')).toBeVisible();
}

test.describe('fixture', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('search fixture: the admin claims its link', async ({ page }) => {
    test.setTimeout(60_000);
    const claim = readFileSync(searchAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim, 'no claim link for the search admin').toBeTruthy();
    await claimAccount(page, claim!, searchAdminCredentials.password, { spentAfterPendingIsClaimed: true });
  });

  test('search fixture: makes the search coach', async ({ page, browser }) => {
    test.setTimeout(90_000);
    await signIn(page, searchAdminCredentials);
    const coachClaim = await createAccount(
      page,
      searchCoachCredentials.username,
      searchCoachCredentials.username,
      'Coach',
    );
    const coachContext = await browser.newContext();
    const coachPage = await coachContext.newPage();
    await claimAccount(coachPage, coachClaim, searchCoachCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(coachPage, searchCoachCredentials);
    await coachContext.storageState({ path: searchCoachStateFile });
    await coachContext.close();
  });
});

// A word no other test (or a retry of this one) has used.
function uniqueWord(): string {
  return `zq${randomUUID().slice(0, 8)}`;
}

// A task made through the New task popup, then, on its page, a description
// and a checklist "Kit" holding `item`, when asked. Answers its id.
// With `mine`, assigned to the search coach (whose display name is its
// username), for a test on /tasks/mine.
async function makeTask(
  page: Page,
  title: string,
  more: { description?: string; item?: string; mine?: boolean } = {},
) {
  await gotoSettled(page, '/tasks');
  await openNewTaskPopup(page);
  if (more.mine) {
    await addAssignee(page, searchCoachCredentials.username, '#task-assignees');
  }
  await submitForm(page, [['#task-title', title]], '#task-create');
  await expect(page.locator('#board-dialog')).toBeHidden();
  await expectToast(page, 'Created.');
  const href = await page.locator('.board-card', { hasText: title }).locator('a.card-title').getAttribute('href');
  const id = new URL(href!, page.url()).pathname.match(/^\/tasks\/(\d+)$/)?.[1];
  expect(id, `no task id in the ${title} card's href`).toBeTruthy();
  if (more.description === undefined && more.item === undefined) {
    return id!;
  }

  await gotoSettled(page, `/tasks/${id}`);
  if (more.description !== undefined) {
    await submitForm(page, [['#task-editor-description', more.description]], '#save-task');
    await expectToastContaining(page, 'Saved.');
  }
  if (more.item !== undefined) {
    await clickSettled(page, '#checklist-add-open');
    const name = page.locator('#checklist-add-name');
    await expect(name).toBeFocused();
    await name.fill('Kit');
    await name.press('Enter');
    await expectToast(page, 'Added the checklist “Kit”.');
    const block = page.locator('.checklist', { has: page.locator('.checklist-name', { hasText: 'Kit' }) });
    const cid = (await block.getAttribute('id'))?.match(/^checklist-(\d+)$/)?.[1];
    expect(cid, 'no id on the Kit checklist').toBeTruthy();
    await page.locator(`#checklist-${cid}-new`).fill(more.item);
    await clickSettled(page, `#checklist-${cid}-add`);
    // Added items wait for Save changes (checklist polish, decision 1).
    await expect(page.locator(`#checklist-${cid}-items > li.checklist-item-pending-row`)).toHaveCount(1);
    await clickSettled(page, '#save-task');
    await expect(page.locator(`#checklist-${cid}-items > li[data-checklist-item]`)).toHaveCount(1);
  }
  return id!;
}

// The board, scripted and ready to take typing.
async function openBoard(page: Page, at = '/tasks') {
  await gotoSettled(page, at);
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await waitForDomQuiet(page);
}

const cards = (page: Page) => page.locator('.board-columns .board-card');
const decodedPath = (url: string) => decodeURIComponent(new URL(url).pathname);

test.describe('searching the board', () => {
  test.use({ storageState: searchCoachStateFile });

  test('the empty count is rendered and takes no room, on the board and the archive', async ({ page }) => {
    test.setTimeout(60_000);
    // display: none would take the live region out of the tree, and a region
    // that arrives holding its first count is often not read.
    for (const [at, id] of [
      ['/tasks', '#board-search-status'],
      ['/tasks/archive', '#archive-search-status'],
    ] as const) {
      await openBoard(page, at);
      const status = page.locator(id);
      await expect(status, at).toHaveText('');
      const box = await status.evaluate((el) => {
        const style = getComputedStyle(el);
        return {
          display: style.display,
          height: el.getBoundingClientRect().height,
          margins: [style.marginTop, style.marginBottom],
        };
      });
      expect(box.display, at).not.toBe('none');
      expect(box.height, at).toBe(0);
      expect(box.margins, at).toEqual(['0px', '0px']);
      await expect(page.getByRole('status').and(status), at).toHaveCount(1);
    }
  });

  test('typing filters the board in place, and Enter puts it in the address', async ({ page }) => {
    test.setTimeout(90_000);
    const word = uniqueWord();
    const title = `Order ${word} wheels`;
    await makeTask(page, title);

    await openBoard(page);
    await page.locator('#board-search').pressSequentially(word);
    await expect(cards(page)).toHaveCount(1);
    await expect(cards(page).first()).toContainText(title);
    await expect(page.locator('.board-column[data-status="done"] .board-column-empty')).toHaveText(
      'No matching tasks.',
    );
    await expect(page.locator('.board-column[data-status="todo"] .board-column-empty')).toBeHidden();
    await expect(page.locator('#board-search-status')).toHaveText('1 task found.');
    // Not per keystroke: the address waits for Enter.
    expect(new URL(page.url()).pathname).toBe('/tasks');

    await page.locator('#board-search').press('Enter');
    await expect(page).toHaveURL(new RegExp(`/tasks/find/${word}$`));
    expect(page.url()).not.toContain('wtd=');
    await page.reload();
    await waitForDomQuiet(page);
    await expect(page.locator('#board-search')).toHaveValue(word);
    await expect(cards(page)).toHaveCount(1);
    await expect(cards(page).first()).toContainText(title);

    // Leaving the box writes the address too, and emptying it the plain board.
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await page.locator('#board-search').fill('');
    await expect(page.locator('#board-search-status')).toHaveText('');
    await page.locator('#board-search').blur();
    await expect(page).toHaveURL(/\/tasks$/);
  });

  test('a word found only in a checklist finds the task', async ({ page }) => {
    test.setTimeout(90_000);
    const word = uniqueWord();
    const title = `Pack the bag ${randomUUID().slice(0, 8)}`;
    await makeTask(page, title, { item: `spare ${word} batteries` });

    await openBoard(page);
    await page.locator('#board-search').pressSequentially(word);
    await expect(cards(page)).toHaveCount(1);
    await expect(cards(page).first()).toContainText(title);
    await expect(page.locator('#board-search-status')).toHaveText('1 task found.');
  });

  test('two words must both be found', async ({ page }) => {
    test.setTimeout(120_000);
    const word = uniqueWord();
    const red = `Paint ${word} red`;
    const blue = `Paint ${word} blue`;
    await makeTask(page, red);
    await makeTask(page, blue, { description: 'Use the crimson tin.' });

    await openBoard(page);
    await page.locator('#board-search').pressSequentially(`${word} red`);
    await expect(cards(page)).toHaveCount(1);
    await expect(cards(page).first()).toContainText(red);

    // A second word found in the description counts too.
    await page.locator('#board-search').fill('');
    await page.locator('#board-search').pressSequentially(`${word} crimson`);
    await expect(cards(page)).toHaveCount(1);
    await expect(cards(page).first()).toContainText(blue);

    // One word found nowhere: nothing, said with the query.
    await page.locator('#board-search').pressSequentially(' green');
    await expect(cards(page)).toHaveCount(0);
    await expect(page.locator('.board-no-match')).toContainText(`No tasks match “${word} crimson green”.`);
    await expect(page.locator('.board-no-match a', { hasText: 'Show all tasks' })).toBeVisible();
    await expect(page.locator('#board-search-status')).toHaveText('0 tasks found.');
  });

  test('a query with ?, #, /, %, \\, a quote and é survives a reload', async ({ page, context }) => {
    test.setTimeout(90_000);
    const word = uniqueWord();
    const text = `${word} O?Brien #3 a/b 100% back\\slash "q" café`;
    await makeTask(page, text);

    await openBoard(page);
    await page.locator('#board-search').pressSequentially(text);
    await expect(cards(page)).toHaveCount(1);
    await page.locator('#board-search').press('Enter');
    await waitForDomQuiet(page);
    const expectFilter = async (on: Page, how: string) => {
      await expect.poll(() => decodedPath(on.url()), { message: how }).toBe(`/tasks/find/${text}`);
      const url = new URL(on.url());
      expect(url.search, how).toBe('');
      expect(url.hash, how).toBe('');
      await expect(on.locator('#board-search'), how).toHaveValue(text);
      await expect(cards(on), how).toHaveCount(1);
      await expect(cards(on).first(), how).toContainText(text);
    };
    await expectFilter(page, 'after Enter');

    await page.reload();
    await waitForDomQuiet(page);
    await expectFilter(page, 'after a reload');

    const copied = await context.newPage();
    await gotoSettled(copied, page.url());
    await waitForDomQuiet(copied);
    await expectFilter(copied, 'from a copied link');
    await copied.close();
  });

  test('Mine keeps the search', async ({ page }) => {
    test.setTimeout(150_000);
    const word = uniqueWord();
    // Under Mine only the first shows: the second is not assigned, and the
    // third (assigned, without the word) must not show for the search.
    const mineTitle = `Mount ${word} wheels`;
    const othersTitle = `Fit ${word} bumpers`;
    const other = uniqueWord();
    const unmatchedTitle = `Sweep the shop ${other}`;
    await makeTask(page, mineTitle, { mine: true });
    await makeTask(page, othersTitle);
    await makeTask(page, unmatchedTitle, { mine: true });

    await openBoard(page);
    await page.locator('#board-search').pressSequentially(word);
    await expect(page.locator('#board-search-status')).toHaveText('2 tasks found.');
    const mine = page.locator('.board-filter-chips a', { hasText: 'Mine' });
    await expect.poll(async () => new URL((await mine.getAttribute('href'))!, page.url()).pathname).toBe(
      `/tasks/mine/find/${word}`,
    );
    await clickSettled(page, mine);
    await expect(page).toHaveURL(new RegExp(`/tasks/mine/find/${word}$`));
    await expect(page.locator('#board-search')).toHaveValue(word);
    await expect(mine).toHaveAttribute('aria-current', 'page');
    await expect(cards(page)).toHaveCount(1);
    await expect(cards(page).first()).toContainText(mineTitle);
    await expect(page.locator('#board-search-status')).toHaveText('1 task found.');

    // Typed on Mine, the search still keeps to Mine.
    await page.locator('#board-search').fill('');
    await page.locator('#board-search').pressSequentially(other);
    await expect(cards(page)).toHaveCount(1);
    await expect(cards(page).first()).toContainText(unmatchedTitle);
  });

  test('without scripts Search posts and redirects', async ({ browser }) => {
    test.setTimeout(90_000);
    const word = uniqueWord();
    const title = `Sort ${word} zip ties`;
    {
      const context = await browser.newContext({ storageState: searchCoachStateFile });
      const page = await context.newPage();
      await makeTask(page, title);
      await context.close();
    }

    const context = await browser.newContext({ storageState: searchCoachStateFile, javaScriptEnabled: false });
    markUnscripted(context);
    try {
      const plain = await context.newPage();
      await gotoSettled(plain, '/tasks');
      await plain.locator('#board-search').fill(`  ${word}   zip `);
      await plain.locator('#board-search-submit').click();
      await expect(plain).toHaveURL(new RegExp(`/tasks/find/${word}%20zip$`));
      await expect(plain.locator('#board-search')).toHaveValue(`${word} zip`);
      await expect(cards(plain)).toHaveCount(1);
      await expect(cards(plain).first()).toContainText(title);
      await expect(plain.locator('#board-search-status')).toHaveText('1 task found.');

      // Enter in the box submits the page's form through its first submit
      // button, whichever that is: the typed words still go to the address.
      await plain.locator('#board-search').fill(`${word} ties`);
      await plain.locator('#board-search').press('Enter');
      await expect(plain).toHaveURL(new RegExp(`/tasks/find/${word}%20ties$`));
      await expect(plain.locator('#board-search')).toHaveValue(`${word} ties`);
      // The toggle Enter pressed is left as it was drawn.
      await expect(plain.locator('#mail-toggle')).toHaveAttribute('aria-expanded', 'false');
      await expect(cards(plain)).toHaveCount(1);
      await expect(cards(plain).first()).toContainText(title);
    } finally {
      await context.close();
    }
  });
});

test.describe('searching the archive', () => {
  test.use({ storageState: searchCoachStateFile });

  test('the archive is searched best first, saying where each matched', async ({ page }) => {
    test.setTimeout(150_000);
    const word = uniqueWord();
    const titled = `Charge the ${word} kit`;
    const listed = `Pack the bag ${randomUUID().slice(0, 8)}`;
    const titledId = await makeTask(page, titled);
    const listedId = await makeTask(page, listed, { item: `spare ${word} batteries` });
    // The title match archived first: only its score puts it first.
    for (const id of [titledId, listedId]) {
      await gotoSettled(page, `/tasks/${id}`);
      await archiveTask(page);
    }

    await gotoSettled(page, '/tasks/archive');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await waitForDomQuiet(page);
    const rows = page.locator('.archive-results li');
    const expectResults = async (how: string) => {
      await expect(rows, how).toHaveCount(2);
      await expect(rows.nth(0), how).toContainText(titled);
      await expect(rows.nth(1), how).toContainText(listed);
      await expect(page.locator(`#archive-found-${titledId}`), how).toHaveText('Found in the title.');
      await expect(page.locator(`#archive-found-${listedId}`), how).toHaveText('Found in a checklist.');
      await expect(page.locator('#archive-search-status'), how).toHaveText('2 tasks found.');
    };

    await page.locator('#archive-search').pressSequentially(word);
    await expectResults('typed');
    // Not per keystroke: the address waits for Enter.
    expect(new URL(page.url()).pathname).toBe('/tasks/archive');

    await page.locator('#archive-search').press('Enter');
    await expect(page).toHaveURL(new RegExp(`/tasks/archive/find/${word}$`));
    expect(page.url()).not.toContain('wtd=');
    await page.reload();
    await waitForDomQuiet(page);
    await expect(page.locator('#archive-search')).toHaveValue(word);
    await expectResults('after a reload');

    // A word found nowhere says so with the query.
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await page.locator('#archive-search').press('End');
    await page.locator('#archive-search').pressSequentially(' green');
    await expect(rows).toHaveCount(0);
    await expect(page.locator('#archive-no-match')).toHaveText(`No tasks match “${word} green”.`);
    await expect(page.locator('#archive-search-status')).toHaveText('0 tasks found.');
  });
});
