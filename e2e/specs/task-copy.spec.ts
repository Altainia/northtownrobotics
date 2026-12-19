import { test, expect, type Locator, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import {
  copyAdminClaimLinkFile,
  copyAdminCredentials,
  copyCoachCredentials,
  copyCoachStateFile,
  copyStudentCredentials,
  copyStudentStateFile,
} from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { createAccount } from '../accounts';
import { archiveTask, openNewTaskPopup, openTaskMenu } from '../task-board';
import { clickSettled, gotoSettled, markUnscripted, submitForm, waitForDomQuiet } from '../wt-helpers';
import { expectToast, expectToastContaining } from '../toasts';

// Copying a task (spec 2026-12-17-checklists-copy-search-design.md, Part 2):
// Copy… in the task page's and the quick look's "⋯" menu, its popup
// (#task-copy-dialog), the /tasks/<id>/copy page without scripts, and the
// copy's Activity naming its source. The fixture makes the accounts the tests
// run as; each test makes its own source task.

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;
// The type the sources carry, made once by the fixture.
const TYPE = 'Copy kit';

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

  test('copy fixture: the admin claims its link', async ({ page }) => {
    test.setTimeout(60_000);
    const claim = readFileSync(copyAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim, 'no claim link for the copy admin').toBeTruthy();
    await claimAccount(page, claim!, copyAdminCredentials.password, { spentAfterPendingIsClaimed: true });
  });

  test('copy fixture: makes the copy coach', async ({ page, browser }) => {
    test.setTimeout(90_000);
    await signIn(page, copyAdminCredentials);
    const coachClaim = await createAccount(page, copyCoachCredentials.username, copyCoachCredentials.username, 'Coach');
    const coachContext = await browser.newContext();
    const coachPage = await coachContext.newPage();
    await claimAccount(coachPage, coachClaim, copyCoachCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(coachPage, copyCoachCredentials);
    // The type every source carries.
    await gotoSettled(coachPage, '/tasks/settings');
    await clickSettled(coachPage, '#tasks-settings-add-type');
    await expect(coachPage.locator('#type-dialog')).toBeVisible();
    await submitForm(coachPage, [['#type-form-name', TYPE]], '#type-form-save');
    await expectToastContaining(coachPage, 'Type added.');
    await coachContext.storageState({ path: copyCoachStateFile });
    await coachContext.close();
  });

  test('copy fixture: makes a student without the task grant', async ({ page, browser }) => {
    test.setTimeout(90_000);
    await signIn(page, copyAdminCredentials);
    const studentClaim = await createAccount(
      page,
      copyStudentCredentials.username,
      copyStudentCredentials.username,
      'Student',
    );
    const studentContext = await browser.newContext();
    const studentPage = await studentContext.newPage();
    await claimAccount(studentPage, studentClaim, copyStudentCredentials.password, {
      spentAfterPendingIsClaimed: true,
    });
    await signIn(studentPage, copyStudentCredentials);
    await studentContext.storageState({ path: copyStudentStateFile });
    await studentContext.close();
  });
});

// A title no other test (or a retry of this one) has used.
function uniqueTitle(what: string): string {
  return `CP ${what} ${randomUUID().slice(0, 8)}`;
}

// The checklist block whose heading is `name`.
function checklistBlock(page: Page, name: string, scope = ''): Locator {
  return page.locator(`${scope} .checklist`.trim(), { has: page.locator('.checklist-name', { hasText: name }) });
}

// A source task made through the New task popup, with the type, then on its
// page a description and a checklist "Packing" of two items, the first
// ticked. Answers the task's id.
async function makeSource(page: Page, title: string): Promise<string> {
  await gotoSettled(page, '/tasks');
  await openNewTaskPopup(page);
  await submitForm(
    page,
    [
      ['#task-title', title],
      ['#task-type', { option: TYPE }],
    ],
    '#task-create',
  );
  await expect(page.locator('#board-dialog')).toBeHidden();
  await expectToast(page, 'Created.');
  const href = await page.locator('.board-card', { hasText: title }).locator('a.card-title').getAttribute('href');
  const id = new URL(href!, page.url()).pathname.match(/^\/tasks\/(\d+)$/)?.[1];
  expect(id, `no task id in the ${title} card's href`).toBeTruthy();

  await gotoSettled(page, `/tasks/${id}`);
  await submitForm(page, [['#task-editor-description', 'Bring the spare tools.']], '#save-task');
  await expectToastContaining(page, 'Saved.');

  await clickSettled(page, '#checklist-add-open');
  const name = page.locator('#checklist-add-name');
  await expect(name).toBeFocused();
  await name.fill('Packing');
  await name.press('Enter');
  await expectToast(page, 'Added the checklist “Packing”.');
  const cid = (await checklistBlock(page, 'Packing').getAttribute('id'))?.match(/^checklist-(\d+)$/)?.[1];
  expect(cid, 'no id on the Packing checklist').toBeTruthy();
  await page.locator(`#checklist-${cid}-new`).fill('Tape\nGloves');
  await clickSettled(page, `#checklist-${cid}-add`);
  // Added items wait for Save changes (checklist polish, decision 1).
  await expect(page.locator(`#checklist-${cid}-items > li.checklist-item-pending-row`)).toHaveCount(2);
  await clickSettled(page, '#save-task');
  await expect(page.locator(`#checklist-${cid}-items > li[data-checklist-item]`)).toHaveCount(2);
  await page.locator(`#checklist-${cid}-items > li`, { hasText: 'Tape' }).locator('input[type="checkbox"]').check();
  await expect(page.locator(`#checklist-${cid}-count`)).toHaveText('1 of 2');
  return id!;
}

// A bare task made through the New task popup; answers its id.
async function makePlainTask(page: Page, title: string): Promise<string> {
  await gotoSettled(page, '/tasks');
  await openNewTaskPopup(page);
  await submitForm(page, [['#task-title', title]], '#task-create');
  await expect(page.locator('#board-dialog')).toBeHidden();
  await expectToast(page, 'Created.');
  const href = await page.locator('.board-card', { hasText: title }).locator('a.card-title').getAttribute('href');
  const id = new URL(href!, page.url()).pathname.match(/^\/tasks\/(\d+)$/)?.[1];
  expect(id, `no task id in the ${title} card's href`).toBeTruthy();
  return id!;
}

// "⋯", then Copy…: the popup open, its title focused.
async function openCopyPopup(page: Page, scope = '') {
  await clickSettled(page, `${scope} #task-more`.trim());
  await expect(page.locator(`${scope} #task-more-menu`.trim())).toBeVisible();
  // Copy… comes first in the menu.
  await expect(page.locator(`${scope} #task-more-menu li`.trim()).first().locator('#task-copy')).toHaveCount(1);
  await clickSettled(page, `${scope} #task-copy`.trim());
  await expect(page.locator('#task-copy-dialog')).toBeVisible();
  await expect(page.locator('#copy-title')).toBeFocused();
}

// What part of the title field is selected: [start, end, length].
function titleSelection(page: Page): Promise<[number, number, number]> {
  return page
    .locator('#copy-title')
    .evaluate((el) => {
      const input = el as HTMLInputElement;
      return [input.selectionStart ?? -1, input.selectionEnd ?? -1, input.value.length] as [number, number, number];
    });
}

test.describe('copying a task', () => {
  test.use({ storageState: copyCoachStateFile });

  test('Copy… makes a partial copy with unticked boxes and opens it', async ({ page }) => {
    test.setTimeout(90_000);
    const title = uniqueTitle('partial');
    const source = await makeSource(page, title);
    await gotoSettled(page, `/tasks/${source}`);
    await openCopyPopup(page);

    // The whole title is selected, for retyping.
    await expect(page.locator('#copy-title')).toHaveValue(`Copy of ${title}`);
    await expect.poll(() => titleSelection(page)).toEqual([0, `Copy of ${title}`.length, `Copy of ${title}`.length]);

    const copyTitle = uniqueTitle('the copy');
    await page.locator('#copy-title').fill(copyTitle);
    await page.locator('#copy-description').setChecked(false);
    await expect(page.locator('#copy-description')).not.toBeChecked();
    await clickSettled(page, '#copy-create-open');

    // The copy's own page, not the source's.
    await expect(page).toHaveURL(new RegExp(`/tasks/(?!${source}$)\\d+$`));
    await expect(page.locator('h1')).toHaveText(copyTitle);
    await expect(page.locator('#task-editor-description')).toHaveValue('');
    await expect(page.locator('.task-meta .card-type')).toHaveText(TYPE);
    const packing = checklistBlock(page, 'Packing');
    await expect(packing.locator('input[type="checkbox"]')).toHaveCount(2);
    for (const box of await packing.locator('input[type="checkbox"]').all()) {
      await expect(box).not.toBeChecked();
    }
    const from = page.locator('.task-activity a.activity-task-link');
    await expect(page.locator('.task-activity')).toContainText(`copied this from #${source}`);
    await expect(from).toHaveText(`#${source}`);
    expect(new URL((await from.getAttribute('href'))!, page.url()).pathname).toBe(`/tasks/${source}`);

    // The source keeps its tick.
    await gotoSettled(page, `/tasks/${source}`);
    await expect(checklistBlock(page, 'Packing').locator('.checklist-count')).toHaveText('1 of 2');
  });

  test('an archived task is copied from the archive', async ({ page }) => {
    test.setTimeout(90_000);
    const title = uniqueTitle('archived');
    const source = await makeSource(page, title);
    await gotoSettled(page, `/tasks/${source}`);
    await archiveTask(page);

    await gotoSettled(page, '/tasks/archive');
    await clickSettled(page, page.locator('a.archive-task-link', { hasText: title }));
    await expect(page).toHaveURL(new RegExp(`/tasks/${source}$`));
    await expect(page.locator('#task-archived-notice')).toBeVisible();
    await openCopyPopup(page);
    await clickSettled(page, '#copy-create');
    await expect(page.locator('#task-copy-dialog')).toBeHidden();
    await expectToast(page, `Copied as “Copy of ${title}”.`);
    // The focus went back to the "⋯".
    await expect(page.locator('#task-more')).toBeFocused();
    // The popup closed and the page stayed where it was.
    await expect(page).toHaveURL(new RegExp(`/tasks/${source}$`));
  });

  test('Copy from the quick look keeps the look open and the board shows the copy', async ({ page }) => {
    test.setTimeout(90_000);
    const title = uniqueTitle('quick look');
    await makeSource(page, title);
    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    const look = page.locator('#board-dialog');
    await expect(look.locator('.task-editor')).toBeVisible();
    await waitForDomQuiet(page);

    await openCopyPopup(page, '#board-dialog');
    await clickSettled(page, '#copy-create');
    await expect(page.locator('#task-copy-dialog')).toBeHidden();
    await expectToast(page, `Copied as “Copy of ${title}”.`);
    await expect(look).toBeVisible();
    await expect(look.locator('.task-editor')).toBeVisible();
    await expect(page.locator('.board-card', { hasText: `Copy of ${title}` })).toHaveCount(1);
    // The focus went back to the quick look's "⋯".
    await expect(look.locator('#task-more')).toBeFocused();
  });

  test('a title with an emoji is selected whole', async ({ page }) => {
    test.setTimeout(90_000);
    const title = `🤖 ${uniqueTitle('emoji')}`;
    const source = await makePlainTask(page, title);
    await gotoSettled(page, `/tasks/${source}`);
    await openCopyPopup(page);
    const value = `Copy of ${title}`;
    await expect(page.locator('#copy-title')).toHaveValue(value);
    // JavaScript's length counts UTF-16 units, as the selection does: the
    // emoji is two of them.
    await expect.poll(() => titleSelection(page)).toEqual([0, value.length, value.length]);
    // Typing replaces all of it.
    await page.keyboard.type('Spare robot');
    await expect(page.locator('#copy-title')).toHaveValue('Spare robot');
  });

  test('Create copy and open from the quick look opens the copy on a live page', async ({ page }) => {
    test.setTimeout(90_000);
    const title = uniqueTitle('quick open');
    const source = await makePlainTask(page, title);
    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
    await waitForDomQuiet(page);

    await openCopyPopup(page, '#board-dialog');
    await clickSettled(page, '#copy-create-open');
    await expect(page).toHaveURL(new RegExp(`/tasks/(?!${source}$)\\d+$`));
    await expect(page.locator('h1')).toHaveText(`Copy of ${title}`);
    await waitForDomQuiet(page);
    // No popup is left open, and nothing on the page is inert.
    await expect(page.locator('dialog[open]')).toHaveCount(0);
    expect(await page.evaluate(() => document.querySelector('[inert]') === null)).toBe(true);
    const board = page.locator('.task-breadcrumb a', { hasText: 'Task board' });
    await board.focus();
    await expect(board).toBeFocused();
    await board.click();
    await expect(page).toHaveURL(/\/tasks$/);
  });

  test('Escape on the copy popup asks only when the title was changed', async ({ page }) => {
    test.setTimeout(90_000);
    const title = uniqueTitle('escape');
    const source = await makeSource(page, title);
    await gotoSettled(page, `/tasks/${source}`);

    await openCopyPopup(page);
    await page.keyboard.press('Escape');
    await expect(page.locator('#task-copy-dialog')).toBeHidden();
    await expect(page.locator('#task-copy-dialog-confirm')).toBeHidden();

    await openCopyPopup(page);
    await page.keyboard.type('Another name');
    await expect(page.locator('#copy-title')).toHaveValue('Another name');
    await page.keyboard.press('Escape');
    await expect(page.locator('#task-copy-dialog-confirm')).toBeVisible();
    await expect(page.locator('#task-copy-dialog-keep')).toBeFocused();
    await clickSettled(page, '#task-copy-dialog-discard');
    await expect(page.locator('#task-copy-dialog')).toBeHidden();
  });

  test('the copy popup holds a long title on a phone', async ({ page }) => {
    test.setTimeout(90_000);
    await page.setViewportSize({ width: 390, height: 844 });
    // Unbroken and 200 characters long, and this run's own.
    const unique = randomUUID().replace(/-/g, '');
    const title = unique + 'x'.repeat(200 - unique.length);
    const source = await makePlainTask(page, title);
    const fits = () =>
      page.evaluate(() => document.documentElement.scrollWidth <= document.documentElement.clientWidth);

    await gotoSettled(page, `/tasks/${source}`);
    await openCopyPopup(page);
    await waitForDomQuiet(page);
    expect(await fits()).toBe(true);
    const dialogFits = await page
      .locator('#task-copy-dialog > .modal-dialog-body')
      .evaluate((body) => body.scrollWidth <= body.clientWidth);
    expect(dialogFits).toBe(true);

    await gotoSettled(page, `/tasks/${source}/copy`);
    await expect(page.locator('#copy-title')).toBeVisible();
    expect(await fits()).toBe(true);
  });

  test('without scripts /tasks/<id>/copy makes the copy', async ({ page, browser }) => {
    test.setTimeout(90_000);
    const title = uniqueTitle('plain');
    const source = await makeSource(page, title);
    const context = await browser.newContext({ storageState: copyCoachStateFile, javaScriptEnabled: false });
    markUnscripted(context);
    try {
      const plain = await context.newPage();
      await gotoSettled(plain, `/tasks/${source}`);
      // Copy… is a link to the copy page, before Archive this task….
      const link = plain.locator('#task-copy');
      await expect(link).toHaveAttribute('href', new RegExp(`/tasks/${source}/copy$`));
      await link.click();
      await expect(plain).toHaveURL(new RegExp(`/tasks/${source}/copy$`));
      await expect(plain.locator('#copy-title')).toHaveValue(`Copy of ${title}`);

      // Checklists is drawn on; unticked, the copy has none.
      await expect(plain.locator('#copy-checklists')).toBeChecked();
      await plain.locator('#copy-checklists').setChecked(false);
      await plain.locator('#copy-create').click();
      await expectToast(plain, `Copied as “Copy of ${title}”.`);
      // A fresh form for another copy, its switch drawn on again.
      await expect(plain.locator('#copy-checklists')).toBeChecked();
      await expect(plain.locator('#copy-title')).toHaveValue(`Copy of ${title}`);
    } finally {
      await context.close();
    }

    // The copy is on the board with its type and no checklist.
    await gotoSettled(page, '/tasks');
    const card = page.locator('.board-card', { hasText: `Copy of ${title}` });
    await expect(card).toHaveCount(1);
    const href = await card.locator('a.card-title').getAttribute('href');
    await gotoSettled(page, new URL(href!, page.url()).pathname);
    await expect(page.locator('h1')).toHaveText(`Copy of ${title}`);
    await expect(page.locator('.task-meta .card-type')).toHaveText(TYPE);
    await expect(page.locator('#task-editor-description')).toHaveValue('Bring the spare tools.');
    await expect(page.locator('.task-activity')).toContainText(`copied this from #${source}`);
    await expect(page.locator('.checklist')).toHaveCount(0);
  });
});

test.describe('a student without the task grant', () => {
  test('a student without the task grant has no Copy… and the copy page is the 404', async ({ browser }) => {
    test.setTimeout(90_000);
    const coachContext = await browser.newContext({ storageState: copyCoachStateFile });
    let source = '';
    try {
      source = await makeSource(await coachContext.newPage(), uniqueTitle('student'));
    } finally {
      await coachContext.close();
    }

    const studentContext = await browser.newContext({ storageState: copyStudentStateFile });
    try {
      const page = await studentContext.newPage();
      await gotoSettled(page, `/tasks/${source}`);
      await expect(page.locator('h1')).not.toHaveText('Page not found');
      await expect(page.locator('#task-copy')).toHaveCount(0);
      await expect(page.locator('#task-copy-dialog')).toHaveCount(0);

      await gotoSettled(page, `/tasks/${source}/copy`);
      await expect(page.locator('h1')).toHaveText('Page not found');
      await expect(page.locator('#copy-title')).toHaveCount(0);
    } finally {
      await studentContext.close();
    }
  });
});

test.describe('the archive popup', () => {
  test.use({ storageState: copyCoachStateFile });

  test('Escape on the archive popup returns the focus to the "⋯"', async ({ page }) => {
    test.setTimeout(90_000);
    const source = await makePlainTask(page, uniqueTitle('archive escape'));
    await gotoSettled(page, `/tasks/${source}`);
    await openTaskMenu(page);
    await clickSettled(page, '#archive-toggle');
    await expect(page.locator('#archive-dialog')).toBeVisible();
    await waitForDomQuiet(page);
    await page.keyboard.press('Escape');
    await expect(page.locator('#archive-dialog')).toBeHidden();
    await expect(page.locator('#task-more')).toBeFocused();
  });
});
