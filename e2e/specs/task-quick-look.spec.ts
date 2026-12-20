import { test, expect, type Locator, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import {
  quickLookAdminClaimLinkFile,
  quickLookAdminCredentials,
  quickLookCoachCredentials,
  quickLookCoachStateFile,
} from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { createAccount } from '../accounts';
import { addAssignee, openNewTaskPopup, openTaskMenu, removeAssignee } from '../task-board';
import { furthestScroll, letScrollSettle, watchScroll } from '../scroll-watch';
import { clickSettled, gotoSettled, markUnscripted, submitForm, waitForDomQuiet } from '../wt-helpers';
import { expectToast } from '../toasts';

// The task quick look: a plain click on a board card's title opens that task's
// whole editor in the board's popup (#board-dialog), without leaving the board
// or changing the address; closing it redraws the board with focus on the
// card. The editor's own "Archive this task…" opens a second <dialog>
// (#archive-dialog) inside the first, which resources/js/dialog.js keeps
// apart: an Escape or typed work belongs to the innermost popup only.
//
// Every test reaches the board with a page load first. A popup reached only
// through an Ajax update never meets the page-load hazards (CLAUDE.md, "No
// Wt::JSlot for client-only behaviour").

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

// A title no other test (or a retry of this one) has used.
function uniqueTitle(what: string): string {
  return `QL ${what} ${randomUUID().slice(0, 8)}`;
}

// Created through the board's New task popup, staying on the board.
async function createTask(page: Page, title: string) {
  await gotoSettled(page, '/tasks');
  await openNewTaskPopup(page);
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

function column(page: Page, label: string): Locator {
  return page.locator('.board-column', { has: page.getByRole('heading', { name: new RegExp(`^${label} \\(`) }) });
}

async function taskId(page: Page, title: string): Promise<string> {
  const href = await cardTitle(page, title).getAttribute('href');
  const id = new URL(href!, page.url()).pathname.match(/\/tasks\/(\d+)$/)?.[1];
  expect(id, `no task id in the ${title} card's href`).toBeTruthy();
  return id!;
}

// From a fresh load of the board: a plain click on the card's title.
async function openQuickLook(page: Page, title: string) {
  await gotoSettled(page, '/tasks');
  await clickSettled(page, cardTitle(page, title));
  await expect(page.locator('#board-dialog')).toBeVisible();
  await expect(page.locator('#board-dialog-title')).toHaveText(title);
  await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
  await waitForDomQuiet(page);
}

async function isOpen(page: Page, id: string): Promise<boolean> {
  return page.locator(`#${id}`).evaluate((d) => (d as HTMLDialogElement).open);
}

test.describe('fixture', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('a coach to drive the board as', async ({ page, browser }) => {
    test.setTimeout(90_000);
    const claim = readFileSync(quickLookAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim, 'no claim link for the quick look admin').toBeTruthy();
    await claimAccount(page, claim!, quickLookAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, quickLookAdminCredentials);
    const coachClaim = await createAccount(
      page,
      quickLookCoachCredentials.username,
      quickLookCoachCredentials.username,
      'Coach',
    );

    const coachContext = await browser.newContext();
    const coachPage = await coachContext.newPage();
    await claimAccount(coachPage, coachClaim, quickLookCoachCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(coachPage, quickLookCoachCredentials);
    await coachContext.storageState({ path: quickLookCoachStateFile });
    await coachContext.close();
  });
});

test.describe('the quick look, as a coach', () => {
  test.use({ storageState: quickLookCoachStateFile });

  test('a plain click on a card title opens its quick look', async ({ page }) => {
    const title = uniqueTitle('opens');
    await createTask(page, title);
    await openQuickLook(page, title);
    await expect(page.getByRole('dialog', { name: title })).toBeVisible();
    await expect(page).toHaveURL(/\/tasks$/);
  });

  test('inside the quick look, the ⋯ menu closes on a press outside it', async ({ page }) => {
    const title = uniqueTitle('outside');
    await createTask(page, title);
    await openQuickLook(page, title);
    const dialog = page.locator('#board-dialog');
    await clickSettled(page, dialog.locator('#task-more'));
    await expect(dialog.locator('#task-more-menu')).toBeVisible();
    await dialog.locator('#board-dialog-title').click();
    await expect(dialog.locator('#task-more-menu')).toBeHidden();
    await expect(dialog.locator('#task-more')).toHaveAttribute('aria-expanded', 'false');
    // The popup itself stays open: the press was inside it.
    await expect(dialog).toBeVisible();
  });

  test("with the phone menu open, a popup's Escape leaves focus on its opener", async ({ page }) => {
    // nav.js closed the open menu on every Escape and focused its toggle,
    // after dialog.js had already put focus back on the card (review #32).
    const title = uniqueTitle('menu open');
    await createTask(page, title);
    await page.setViewportSize({ width: 390, height: 844 });
    await gotoSettled(page, '/tasks');
    await clickSettled(page, '#nav-toggle');
    await expect(page.locator('#nav-toggle')).toHaveAttribute('aria-expanded', 'true');

    // From the keyboard: a press elsewhere closes the menu (nav.js), and the
    // point of this test is Escape with the menu still open.
    await cardTitle(page, title).focus();
    await page.keyboard.press('Enter');
    await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
    await waitForDomQuiet(page);
    await expect(page.locator('#site-nav')).toHaveAttribute('data-open', 'true');
    await page.keyboard.press('Escape');
    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(cardTitle(page, title)).toBeFocused();
    await waitForDomQuiet(page);
    await expect(cardTitle(page, title)).toBeFocused();
    await expect(page.locator('#nav-toggle')).not.toBeFocused();
  });

  test('changing the status and closing moves the card, focus on its title', async ({ page }) => {
    const title = uniqueTitle('moves');
    await createTask(page, title);
    await expect(column(page, 'To do').locator('.board-card', { hasText: title })).toBeVisible();
    await openQuickLook(page, title);

    await page.locator('#board-dialog #task-status').selectOption({ label: 'In progress' });
    await expect(page.locator('#board-dialog')).toContainText('Moved to In progress.');
    await waitForDomQuiet(page);
    await clickSettled(page, '#board-dialog-close');

    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    await expect(column(page, 'In progress').locator('.board-card', { hasText: title })).toBeVisible();
    await expect(column(page, 'To do').locator('.board-card', { hasText: title })).toHaveCount(0);
    await expect(cardTitle(page, title)).toBeFocused();
    await expect(page).toHaveURL(/\/tasks$/);
  });

  test('a saved title renames the popup and the card', async ({ page }) => {
    const title = uniqueTitle('before');
    const renamed = uniqueTitle('after');
    await createTask(page, title);
    await openQuickLook(page, title);

    await page.locator('#task-editor-title').fill(renamed);
    await clickSettled(page, '#save-task');
    await expect(page.locator('#board-dialog-title')).toHaveText(renamed);
    await expect(page.getByRole('dialog', { name: renamed })).toBeVisible();
    await waitForDomQuiet(page);

    await page.keyboard.press('Escape');
    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(cardTitle(page, renamed)).toBeVisible();
    await expect(cardTitle(page, title)).toHaveCount(0);
    await expect(cardTitle(page, renamed)).toBeFocused();
  });

  test('Escape straight after typing asks to discard', async ({ page }) => {
    const title = uniqueTitle('discard');
    await createTask(page, title);
    await openQuickLook(page, title);

    // Typed and never left: the field has reported nothing to the server.
    await page.locator('#task-editor-description').focus();
    await page.locator('#task-editor-description').pressSequentially('Half a thought');
    await page.keyboard.press('Escape');

    await expect(page.locator('#board-dialog-confirm')).toBeVisible();
    expect(await isOpen(page, 'board-dialog')).toBe(true);
  });

  // The picker changes its selection with buttons, which fire no input or
  // change event, so the popup never knew it held unsaved work: Escape closed
  // it and the assignee change was lost without a word.
  test('Escape after only an assignee change asks to discard', async ({ page }) => {
    const title = uniqueTitle('assignee');
    await createTask(page, title);
    await openQuickLook(page, title);

    await addAssignee(page, quickLookCoachCredentials.username);
    await waitForDomQuiet(page);
    await page.keyboard.press('Escape');

    await expect(page.locator('#board-dialog-confirm')).toBeVisible();
    expect(await isOpen(page, 'board-dialog')).toBe(true);
  });

  test('the New task popup asks too, after only an assignee', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    await addAssignee(page, quickLookCoachCredentials.username, '#task-assignees');
    await waitForDomQuiet(page);
    await page.keyboard.press('Escape');

    await expect(page.locator('#board-dialog-confirm')).toBeVisible();
    expect(await isOpen(page, 'board-dialog')).toBe(true);
  });

  // A chip added then removed is no change: the mark its Add made is
  // withdrawn once the chips are back to those the task was opened with,
  // while a typed field still counts.
  test('a chip added then removed closes without asking, unless a field is typed', async ({ page }) => {
    const name = quickLookCoachCredentials.username;
    const title = uniqueTitle('chip undone');
    await createTask(page, title);
    await openQuickLook(page, title);
    await addAssignee(page, name);
    await removeAssignee(page, name);
    await expect(page.locator('#board-dialog #save-task')).toBeDisabled();
    await waitForDomQuiet(page);
    await clickSettled(page, '#board-dialog-close');
    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();

    // With the title typed, the same add and remove leaves the title to ask about.
    await openQuickLook(page, title);
    const field = page.locator('#board-dialog #task-editor-title');
    await field.fill(`${title} renamed`);
    await addAssignee(page, name);
    await removeAssignee(page, name);
    await expect(page.locator('#board-dialog #task-unsaved')).toHaveText('Unsaved changes: Title.');
    await waitForDomQuiet(page);
    await clickSettled(page, '#board-dialog-close');
    await expect(page.locator('#board-dialog-confirm')).toBeVisible();
    await clickSettled(page, '#board-dialog-keep');
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();

    // And put back, nothing is left: closing asks nothing.
    await field.fill(title);
    await expect(page.locator('#board-dialog #save-task')).toBeDisabled();
    await waitForDomQuiet(page);
    await clickSettled(page, '#board-dialog-close');
    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
  });

  test('the New task popup closes without asking after a chip added then removed', async ({ page }) => {
    const name = quickLookCoachCredentials.username;
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    await addAssignee(page, name, '#task-assignees');
    await removeAssignee(page, name, '#task-assignees');
    await waitForDomQuiet(page);
    await clickSettled(page, '#board-dialog-close');
    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();

    // A typed title still asks.
    await openNewTaskPopup(page);
    await page.locator('#task-title').fill(uniqueTitle('new chip'));
    await addAssignee(page, name, '#task-assignees');
    await removeAssignee(page, name, '#task-assignees');
    await waitForDomQuiet(page);
    await clickSettled(page, '#board-dialog-close');
    await expect(page.locator('#board-dialog-confirm')).toBeVisible();
    await clickSettled(page, '#board-dialog-discard');
    await expect(page.locator('#board-dialog')).toBeHidden();
  });

  test('on the task page, a chip added then removed leaves without asking, unless a field is typed', async ({
    page,
  }) => {
    const name = quickLookCoachCredentials.username;
    const title = uniqueTitle('page chip undone');
    await createTask(page, title);
    const id = await taskId(page, title);
    await gotoSettled(page, `/tasks/${id}`);
    await addAssignee(page, name);
    await removeAssignee(page, name);
    await expect(page.locator('#task-unsaved')).toHaveText('No unsaved changes.');
    await expect(page.locator('#save-task')).toBeDisabled();
    await waitForDomQuiet(page);
    await page.locator('.task-breadcrumb a').first().click();
    await expect(page).toHaveURL(/\/tasks$/);
    await expect(page.locator('dialog#leave-dialog[open]')).toHaveCount(0);

    // With the title typed, leaving asks.
    await gotoSettled(page, `/tasks/${id}`);
    await page.locator('#task-editor-title').fill(`${title} renamed`);
    await addAssignee(page, name);
    await removeAssignee(page, name);
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: Title.');
    await expect(page.locator('#save-task')).toBeEnabled();
    await waitForDomQuiet(page);
    await page.locator('.task-breadcrumb a').first().click();
    await expect(page.locator('#leave-dialog')).toBeVisible();
    await clickSettled(page, '#leave-keep');
    await expect(page.locator('#leave-dialog')).toBeHidden();
  });

  test('Escape after only a status change closes', async ({ page }) => {
    const title = uniqueTitle('status only');
    await createTask(page, title);
    await openQuickLook(page, title);

    await page.locator('#board-dialog #task-status').selectOption({ label: 'Review' });
    await expect(page.locator('#board-dialog')).toContainText('Moved to Review.');
    await waitForDomQuiet(page);
    await page.locator('#task-editor-title').focus();
    await page.keyboard.press('Escape');

    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    await expect(column(page, 'Review').locator('.board-card', { hasText: title })).toBeVisible();
  });

  // form_dirty.js leaves a form inside a <dialog> to the popup's own question:
  // no guard entry in the history (it would be left behind when the popup
  // closes), no beforeunload, no question on a link.
  test('a form inside a popup pushes no history entry', async ({ page }) => {
    const title = uniqueTitle('popup history');
    await createTask(page, title);
    await openQuickLook(page, title);
    // The task form is tracked: what this test is about.
    await expect(page.locator('#board-dialog [data-dirty-form]')).toHaveCount(1);
    await expect(page.locator('#board-dialog #task-form')).toHaveCount(1);
    const before = await page.evaluate(() => history.length);

    await page.locator('#task-editor-title').focus();
    await page.locator('#task-editor-title').pressSequentially(' more');
    await expect(page.locator('#board-dialog #task-form')).toHaveAttribute('data-dirty', '1');
    await expect(page.locator('#save-task')).toBeEnabled();
    expect(await page.evaluate(() => history.length)).toBe(before);

    // Neither a link nor closing asks through the browser's own prompt.
    let browserAsked = false;
    page.on('dialog', async (dialog) => {
      browserAsked = true;
      await dialog.dismiss();
    });

    // A same-tab link inside the popup (every link the editor draws there
    // opens a new tab, so the test adds one): form_dirty.js does not ask.
    // The link's own listener stops the navigation, after the document's
    // capture-phase one has had its say. Inside the description's field
    // group, which no Wt update here rewrites.
    await page.locator('#board-dialog #task-form .task-description').evaluate((help) => {
      const link = document.createElement('a');
      link.id = 'e2e-same-tab-link';
      link.href = '/tasks/timeline';
      link.textContent = ' A same-tab link';
      link.addEventListener('click', (event) => event.preventDefault());
      help.appendChild(link);
    });
    await page.locator('#e2e-same-tab-link').click();
    await waitForDomQuiet(page);
    expect(browserAsked).toBe(false);
    await expect(page.locator('dialog#leave-dialog[open]')).toHaveCount(0);
    await expect(page.locator('#board-dialog #task-form')).toHaveAttribute('data-dirty', '1');

    // Closing asks in the popup.
    await page.locator('#board-dialog-close').click();
    await expect(page.locator('#board-dialog-confirm')).toBeVisible();
    expect(await isOpen(page, 'board-dialog')).toBe(true);
    expect(browserAsked).toBe(false);
  });

  test('a half-typed comment survives a title save', async ({ page }) => {
    const title = uniqueTitle('comment');
    const renamed = uniqueTitle('comment renamed');
    await createTask(page, title);
    await openQuickLook(page, title);

    await page.locator('#comment-body').focus();
    await page.locator('#comment-body').pressSequentially('Not posted yet');
    await page.locator('#task-editor-title').fill(renamed);
    await clickSettled(page, '#save-task');
    await expect(page.locator('#board-dialog-title')).toHaveText(renamed);
    await waitForDomQuiet(page);

    await page.keyboard.press('Escape');
    await expect(page.locator('#board-dialog-confirm')).toBeVisible();
    expect(await isOpen(page, 'board-dialog')).toBe(true);
    await expect(page.locator('#comment-body')).toHaveValue('Not posted yet');
  });

  test('the archive confirmation opens over the quick look and Escape closes only it', async ({ page }) => {
    const title = uniqueTitle('nested');
    await createTask(page, title);
    await openQuickLook(page, title);

    await openTaskMenu(page);
    await clickSettled(page, '#archive-toggle');
    await expect(page.locator('#archive-dialog')).toBeVisible();
    // The archive popup sits inside the quick look's, and both are open.
    await expect(page.locator('#board-dialog #archive-dialog')).toHaveCount(1);
    expect(await isOpen(page, 'board-dialog')).toBe(true);

    await page.locator('#archive-reason').focus();
    await page.locator('#archive-reason').pressSequentially('Done elsewhere');

    // The reason is the archive popup's work, not the quick look's: Escape
    // asks on the archive popup alone.
    await page.keyboard.press('Escape');
    await expect(page.locator('#archive-dialog-confirm')).toBeVisible();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    expect(await isOpen(page, 'archive-dialog')).toBe(true);
    expect(await isOpen(page, 'board-dialog')).toBe(true);

    // A second Escape answers Keep editing, on the archive popup only.
    await page.keyboard.press('Escape');
    await expect(page.locator('#archive-dialog-confirm')).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    expect(await isOpen(page, 'archive-dialog')).toBe(true);
    expect(await isOpen(page, 'board-dialog')).toBe(true);
    await expect(page.locator('#archive-reason')).toHaveValue('Done elsewhere');
    await expect(card(page, title)).toHaveCount(1);
  });

  // With focus on <body> an Escape's target is outside every dialog, so no
  // dialog's own listener sees it as its own; the browser's close request
  // then goes to the topmost modal dialog, and only that one may close.
  test('with focus on the page, Escape closes only the close question', async ({ page }) => {
    const title = uniqueTitle('body escape');
    await createTask(page, title);
    await openQuickLook(page, title);

    await page.locator('#task-editor-description').focus();
    await page.locator('#task-editor-description').pressSequentially('Half a thought');
    await page.keyboard.press('Escape');
    await expect(page.locator('#board-dialog-confirm')).toBeVisible();

    await page.evaluate(() => (document.activeElement as HTMLElement | null)?.blur());
    expect(await page.evaluate(() => document.activeElement === document.body)).toBe(true);
    // The blur must not have closed the question: the Escape below is what does.
    await expect(page.locator('#board-dialog-confirm')).toBeVisible();
    await page.keyboard.press('Escape');

    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    expect(await isOpen(page, 'board-dialog')).toBe(true);
    await expect(page.locator('#task-editor-description')).toHaveValue('Half a thought');
  });

  // A dirty inner popup: the first body Escape asks on it, the second closes
  // only that question, and neither popup closes.
  test('with focus on the page, Escape in a dirty inner popup closes only its question', async ({ page }) => {
    const title = uniqueTitle('body escape dirty nested');
    await createTask(page, title);
    await openQuickLook(page, title);

    await openTaskMenu(page);
    await clickSettled(page, '#archive-toggle');
    await expect(page.locator('#archive-dialog')).toBeVisible();
    await page.locator('#archive-reason').focus();
    await page.locator('#archive-reason').pressSequentially('Done elsewhere');

    await page.evaluate(() => (document.activeElement as HTMLElement | null)?.blur());
    expect(await page.evaluate(() => document.activeElement === document.body)).toBe(true);
    await page.keyboard.press('Escape');
    await expect(page.locator('#archive-dialog-confirm')).toBeVisible();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();

    await page.evaluate(() => (document.activeElement as HTMLElement | null)?.blur());
    expect(await page.evaluate(() => document.activeElement === document.body)).toBe(true);
    await expect(page.locator('#archive-dialog-confirm')).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(page.locator('#archive-dialog-confirm')).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    expect(await isOpen(page, 'archive-dialog')).toBe(true);
    expect(await isOpen(page, 'board-dialog')).toBe(true);
    await expect(page.locator('#archive-reason')).toHaveValue('Done elsewhere');
  });

  test('with focus on the page, Escape closes only the inner popup', async ({ page }) => {
    const title = uniqueTitle('body escape nested');
    await createTask(page, title);
    await openQuickLook(page, title);

    await openTaskMenu(page);
    await clickSettled(page, '#archive-toggle');
    await expect(page.locator('#archive-dialog')).toBeVisible();
    // Wt's setFocus lands on a 10 ms timer after the response: wait for it,
    // or it takes the focus back from <body> after the blur below.
    await expect(page.locator('#archive-reason')).toBeFocused();

    await page.evaluate(() => (document.activeElement as HTMLElement | null)?.blur());
    expect(await page.evaluate(() => document.activeElement === document.body)).toBe(true);
    await page.keyboard.press('Escape');

    await expect(page.locator('#archive-dialog')).toBeHidden();
    expect(await isOpen(page, 'board-dialog')).toBe(true);
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
  });

  test('a clean archive confirmation closes on Escape and leaves the quick look open', async ({ page }) => {
    const title = uniqueTitle('nested clean');
    await createTask(page, title);
    await openQuickLook(page, title);

    await openTaskMenu(page);
    await clickSettled(page, '#archive-toggle');
    await expect(page.locator('#archive-dialog')).toBeVisible();
    await page.keyboard.press('Escape');

    await expect(page.locator('#archive-dialog')).toBeHidden();
    await expect(page.locator('#board-dialog')).toBeVisible();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    expect(await isOpen(page, 'board-dialog')).toBe(true);
  });

  test('archiving from the quick look closes both popups and takes the card off the board', async ({ page }) => {
    const title = uniqueTitle('archived');
    const other = uniqueTitle('still here');
    await createTask(page, other);
    await createTask(page, title);

    const errors: string[] = [];
    page.on('console', (message) => {
      if (message.type() === 'error') errors.push(message.text());
    });
    page.on('pageerror', (error) => errors.push(error.message));

    await openQuickLook(page, title);
    await openTaskMenu(page);
    await clickSettled(page, '#archive-toggle');
    await expect(page.locator('#archive-dialog')).toBeVisible();
    await clickSettled(page, '#archive-confirm');

    await expect(page.locator('#archive-dialog')).toBeHidden();
    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(card(page, title)).toHaveCount(0);
    await expectToast(page, `${title} was archived.`);
    await expect(page).toHaveURL(/\/tasks$/);

    // The board still answers: another card's quick look opens.
    await waitForDomQuiet(page);
    await clickSettled(page, cardTitle(page, other));
    await expect(page.locator('#board-dialog')).toBeVisible();
    await expect(page.locator('#board-dialog-title')).toHaveText(other);
    await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
    expect(errors, errors.join('\n')).toEqual([]);
  });

  test('Open full page opens a new tab and leaves the popup', async ({ page, context }) => {
    const title = uniqueTitle('full page');
    await createTask(page, title);
    const id = await taskId(page, title);
    await openQuickLook(page, title);

    const link = page.locator('#task-open-full-page');
    await expect(link).toHaveAttribute('target', '_blank');
    const [tab] = await Promise.all([context.waitForEvent('page'), link.click()]);
    // A new tab is a new Wt session: under the full suite's parallel load its
    // first response once took longer than the default 10s to commit (the
    // tab's URL was still empty), so it gets the test's whole budget.
    await tab.waitForURL(new RegExp(`/tasks/${id}$`), { timeout: 25_000 });
    await expect(tab.locator('.task-editor')).toBeVisible();

    await expect(page.locator('#board-dialog')).toBeVisible();
    expect(await isOpen(page, 'board-dialog')).toBe(true);
    await expect(page).toHaveURL(/\/tasks$/);
    await tab.close();
  });

  test('a blocker link opens a new tab and leaves the board and the popup', async ({ page, context }) => {
    const title = uniqueTitle('blocked');
    const blocker = uniqueTitle('blocker');
    await createTask(page, blocker);
    const blockerId = await taskId(page, blocker);
    await createTask(page, title);
    await openQuickLook(page, title);

    await submitForm(page, [['#blocker-add', { option: blocker }]], '#blocker-add-submit');
    // The row itself, not the picker's option of the same name.
    const row = page.locator('#board-dialog .task-editor-blocker', { hasText: blocker });
    await expect(row).toBeVisible();
    await waitForDomQuiet(page);

    const link = row.locator('a.task-editor-blocker-title');
    await expect(link).toHaveAttribute('target', '_blank');
    const [tab] = await Promise.all([context.waitForEvent('page'), link.click()]);
    await tab.waitForLoadState();
    await expect(tab).toHaveURL(new RegExp(`/tasks/${blockerId}$`));
    await expect(tab.locator('.task-editor')).toBeVisible();

    await expect(page.locator('#board-dialog')).toBeVisible();
    expect(await isOpen(page, 'board-dialog')).toBe(true);
    await expect(page.locator('#board-dialog-title')).toHaveText(title);
    await expect(page).toHaveURL(/\/tasks$/);
    await tab.close();
  });

  // Revert changes… inside the quick look writes the loaded values back and
  // cleans the popup: those values are its baselines, so closing it then
  // asks nothing, and a keystroke landing the moment the revert has (before
  // any timer the update left behind) still counts as work.
  async function typedThenAskRevert(page: Page, title: string) {
    await createTask(page, title);
    await openQuickLook(page, title);
    const field = page.locator('#board-dialog #task-editor-title');
    await field.fill(`${title}, typed`);
    await field.blur();
    await expect(page.locator('#board-dialog #task-revert')).toBeVisible();
    await clickSettled(page, page.locator('#board-dialog #task-revert'));
    await expect(page.locator('#task-revert-action')).toBeVisible();
    return field;
  }

  test('after Revert changes… in the quick look, closing it asks nothing', async ({ page }) => {
    const title = uniqueTitle('revert');
    const field = await typedThenAskRevert(page, title);
    await clickSettled(page, '#task-revert-action');
    await expect(page.locator('dialog[open]')).toHaveCount(1);
    await expect(field).toHaveValue(title);
    await expect(field).toBeFocused();
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog[open]')).toHaveCount(0);
  });

  test('a keystroke at once after Revert changes… in the quick look still counts', async ({ page }) => {
    const title = uniqueTitle('revert type');
    const field = await typedThenAskRevert(page, title);
    // The keystroke, typed in the first task after the revert's update: a
    // timer set before the popup's clean runs, so it comes ahead of any the
    // clean sets for itself.
    await page.evaluate(() => {
      const dialogs = (window as unknown as { ntrDialog: { clean: (id: string) => void } }).ntrDialog;
      const clean = dialogs.clean;
      dialogs.clean = function (id: string) {
        dialogs.clean = clean;
        (window as unknown as { ntrCleanWrapped: boolean }).ntrCleanWrapped = true;
        setTimeout(() => {
          const input = document.querySelector<HTMLInputElement>('#board-dialog #task-editor-title')!;
          input.dispatchEvent(new KeyboardEvent('keydown', { key: 'x', bubbles: true }));
          input.dispatchEvent(new InputEvent('beforeinput', { data: 'x', inputType: 'insertText', bubbles: true }));
          input.value += 'x';
          input.dispatchEvent(new InputEvent('input', { data: 'x', inputType: 'insertText', bubbles: true }));
          (window as unknown as { ntrTypedAtOnce: boolean }).ntrTypedAtOnce = true;
        }, 0);
        clean(id);
      };
    });
    await clickSettled(page, '#task-revert-action');
    // The patched clean ran (a rename of ntrDialog.clean would leave this unset).
    await page.waitForFunction(() => (window as unknown as { ntrCleanWrapped?: boolean }).ntrCleanWrapped === true);
    await page.waitForFunction(() => (window as unknown as { ntrTypedAtOnce?: boolean }).ntrTypedAtOnce === true);
    await expect(field).toHaveValue(`${title}x`);
    await expect(page.locator('#board-dialog #save-task')).toBeEnabled();
    // Work in the popup: closing it asks.
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog[open]')).toHaveCount(2);
    await expect(page.locator('#board-dialog-keep')).toBeFocused();
  });

  test('closing a quick look on a scrolled board keeps its place', async ({ page }) => {
    const title = uniqueTitle('scrolled');
    // Narrow and short, so the columns stack and the board scrolls.
    await page.setViewportSize({ width: 390, height: 600 });
    // On the board of tasks assigned to this file's own coach: the whole
    // board is shared with every other spec running at the same time, and a
    // card they move or archive above this one while the quick look is open
    // moves this one (and the page's length) when the close redraws the
    // board, which is the page following the data, not losing its place.
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    await addAssignee(page, quickLookCoachCredentials.username, '#task-assignees');
    await submitForm(page, [['#task-title', title]], '#task-create');
    await expect(page.locator('#board-dialog')).toBeHidden();
    await expectToast(page, 'Created.');
    await gotoSettled(page, '/tasks/mine');

    // The card's title 24 px below the top of the window, as a reader would
    // have scrolled to it.
    const titleLink = cardTitle(page, title);
    const y = await titleLink.evaluate((element) => {
      window.scrollTo(0, window.scrollY + element.getBoundingClientRect().top - 24);
      return window.scrollY;
    });
    expect(y, 'the board does not scroll far enough to test keeping its place').toBeGreaterThan(20);
    await letScrollSettle(page);

    await watchScroll(page);
    await clickSettled(page, titleLink);
    await expect(page.locator('#board-dialog')).toBeVisible();
    await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
    await waitForDomQuiet(page);

    // A change, saved, so the close redraws a card the quick look changed.
    await page.locator('#task-editor-description').fill('Changed in the quick look');
    await clickSettled(page, '#save-task');
    await expect(page.locator('#board-dialog')).toContainText('Saved.');
    await waitForDomQuiet(page);

    await page.keyboard.press('Escape');
    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(cardTitle(page, title)).toBeFocused();
    await waitForDomQuiet(page);

    expect(await furthestScroll(page), 'furthest the board moved').toBeLessThanOrEqual(4);
    expect(Math.abs((await page.evaluate(() => window.scrollY)) - y), 'scroll after the close').toBeLessThanOrEqual(4);
  });

  test('Ctrl-click on a card title opens the task in a new tab', async ({ page, context }) => {
    const title = uniqueTitle('ctrl click');
    await createTask(page, title);
    const id = await taskId(page, title);
    await gotoSettled(page, '/tasks');

    const [tab] = await Promise.all([
      context.waitForEvent('page'),
      cardTitle(page, title).click({ modifiers: ['Control'] }),
    ]);
    await tab.waitForLoadState();
    await expect(tab).toHaveURL(new RegExp(`/tasks/${id}$`));

    // And this tab opened nothing.
    await waitForDomQuiet(page);
    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(page).toHaveURL(/\/tasks$/);
    await tab.close();
  });

  test('without JavaScript the title goes to the task page', async ({ page, browser }) => {
    const title = uniqueTitle('no script');
    await createTask(page, title);
    const id = await taskId(page, title);

    const plain = await browser.newContext({ javaScriptEnabled: false, storageState: quickLookCoachStateFile });
    markUnscripted(plain);
    const plainPage = await plain.newPage();
    try {
      await gotoSettled(plainPage, '/tasks');
      await cardTitle(plainPage, title).click();
      await expect(plainPage).toHaveURL(new RegExp(`/tasks/${id}$`));
      await expect(plainPage.locator('.task-editor')).toBeVisible();
      await expect(plainPage.locator('h1.task-page-heading')).toHaveText(title);
    } finally {
      await plain.close();
    }
  });

  test('at 1280 px the quick look shows both columns, and the save bar stays in view', async ({ page }) => {
    const title = uniqueTitle('wide');
    await page.setViewportSize({ width: 1280, height: 800 });
    await createTask(page, title);
    await openQuickLook(page, title);

    const main = (await page.locator('#board-dialog .task-main').boundingBox())!;
    const side = (await page.locator('#board-dialog .task-side').boundingBox())!;
    // Side by side: the panel to the right of the main column, level with it.
    expect(side.x).toBeGreaterThanOrEqual(main.x + main.width - 1);
    expect(side.y).toBeLessThan(main.y + main.height);
    expect(main.y).toBeLessThan(side.y + side.height);

    // The save bar shows once something is typed, and stays at the bottom of
    // the popup's own scrolling area however far it is scrolled.
    await page.locator('#task-editor-title').pressSequentially(' more');
    const bar = page.locator('#task-save-bar');
    await expect(bar).toBeVisible();
    const dialog = page.locator('#board-dialog');
    const scrolls = await dialog.evaluate((d) => d.scrollHeight > d.clientHeight + 50);
    expect(scrolls, 'the quick look must be taller than the window for this test to mean anything').toBe(true);
    for (const at of [0, 0.5, 1]) {
      await dialog.evaluate((d, fraction) => {
        d.scrollTop = (d.scrollHeight - d.clientHeight) * fraction;
      }, at);
      await page.waitForTimeout(100);
      const box = (await dialog.boundingBox())!;
      const barBox = (await bar.boundingBox())!;
      expect(barBox.y, `the save bar above the popup's top at ${at}`).toBeGreaterThanOrEqual(box.y);
      expect(barBox.y + barBox.height, `the save bar below the popup's bottom at ${at}`).toBeLessThanOrEqual(
        box.y + box.height + 1,
      );
      // Stuck to the bottom while there is more below it. At the very end it
      // sits where it is laid out, above the popup body's own bottom padding.
      if (at < 1) {
        expect(box.y + box.height - (barBox.y + barBox.height), `the save bar off the bottom at ${at}`).toBeLessThan(4);
      }
    }
  });

  test('at 390 px the quick look fills the viewport', async ({ page }) => {
    const title = uniqueTitle('phone');
    await page.setViewportSize({ width: 390, height: 844 });
    await createTask(page, title);
    await openQuickLook(page, title);

    const box = (await page.locator('#board-dialog').boundingBox())!;
    expect(box.x).toBeLessThanOrEqual(1);
    expect(box.y).toBeLessThanOrEqual(1);
    expect(box.width).toBeGreaterThanOrEqual(389);
    expect(box.height).toBeGreaterThanOrEqual(843);
  });
});

// The Markdown toolbar (ui::md_editor, resources/js/md_editor.js) on the task
// page's description: a press is typing the browser did, so the page's Save
// follows it and Ctrl+Z takes it back; the link popup checks the address; and
// Preview is the server's rendering of what is in the field.
test.describe('the Markdown toolbar, on the task page', () => {
  test.use({ storageState: quickLookCoachStateFile });

  async function openTaskPage(page: Page, what: string): Promise<Locator> {
    const title = uniqueTitle(what);
    await createTask(page, title);
    const id = await taskId(page, title);
    await gotoSettled(page, `/tasks/${id}`);
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await expect(page.locator('#task-description-toolbar')).toBeVisible();
    return page.locator('#task-editor-description');
  }

  // Selects `from`..`to` in the field, as a person dragging over it would.
  async function select(field: Locator, from: number, to: number) {
    await field.focus();
    await field.evaluate((el, [a, b]) => (el as HTMLTextAreaElement).setSelectionRange(a, b), [from, to]);
  }

  test('Bold on a selection wraps it, enables Save, and Ctrl+Z undoes it', async ({ page }) => {
    const field = await openTaskPage(page, 'bold');
    await expect(page.locator('#save-task')).toBeDisabled();
    await field.fill('a bold word');
    await page.locator('#save-task').waitFor();
    // Saved state for the comparison below: start clean.
    await clickSettled(page, '#save-task');
    await expect(page.locator('#save-task')).toBeDisabled();

    await select(field, 2, 6);
    await page.locator('#task-description-bold').click();
    await expect(field).toHaveValue('a **bold** word');
    await expect(field).toBeFocused();
    expect(await field.evaluate((el) => [(el as HTMLTextAreaElement).selectionStart, (el as HTMLTextAreaElement).selectionEnd])).toEqual([4, 8]);
    await expect(page.locator('#save-task')).toBeEnabled();
    await expect(page.locator('#task-unsaved')).toHaveText(/^Unsaved changes/);

    await page.keyboard.press('ControlOrMeta+z');
    await expect(field).toHaveValue('a bold word');
    await expect(page.locator('#save-task')).toBeDisabled();
  });

  test('Ctrl+B in the field, and the other buttons, each do their one thing', async ({ page }) => {
    const field = await openTaskPage(page, 'keys');
    await field.fill('word');
    await select(field, 0, 4);
    await page.keyboard.press('Control+b');
    await expect(field).toHaveValue('**word**');
    await page.keyboard.press('Control+i');
    await expect(field).toHaveValue('***word***');

    await field.fill('line');
    await select(field, 0, 0);
    await page.locator('#task-description-heading').click();
    await expect(field).toHaveValue('### line');
    await page.locator('#task-description-heading').click();
    await expect(field).toHaveValue('line');
    await page.locator('#task-description-bullets').click();
    await expect(field).toHaveValue('- line');

    // The toolbar is one Tab stop; the arrows move within it.
    await page.locator('#task-description-bold').focus();
    await page.keyboard.press('ArrowRight');
    await expect(page.locator('#task-description-italic')).toBeFocused();
    await page.keyboard.press('End');
    await expect(page.locator('#task-description-code')).toBeFocused();
    await page.keyboard.press('ArrowRight');
    await expect(page.locator('#task-description-bold')).toBeFocused();
    await expect(page.locator('#task-description-toolbar [tabindex="0"]')).toHaveCount(1);
  });

  test('the link popup inserts [t](https://x), refuses javascript:, and Escape closes it', async ({ page }) => {
    const field = await openTaskPage(page, 'link');
    await field.fill('see t here');
    await select(field, 4, 5);
    await page.locator('#task-description-link').click();
    const dialog = page.locator('#link-dialog');
    await expect(dialog).toBeVisible();
    // The selection is the text, so the address is what is asked for.
    await expect(page.locator('#link-text')).toHaveValue('t');
    await expect(page.locator('#link-address')).toBeFocused();

    await page.locator('#link-address').fill('javascript:alert(1)');
    await page.locator('#link-insert').click();
    await expect(page.locator('#link-address-error')).toHaveText(
      'Enter a web address (https://…), an email (mailto:…) or a page on this site (/…).',
    );
    await expect(page.locator('#link-address')).toHaveAttribute('aria-invalid', 'true');
    await expect(dialog).toBeVisible();
    await expect(field).toHaveValue('see t here');

    await page.locator('#link-address').fill('https://x');
    await expect(page.locator('#link-address-error')).toHaveText('');
    await page.keyboard.press('Enter');
    await expect(dialog).toBeHidden();
    await expect(field).toHaveValue('see [t](https://x) here');
    await expect(field).toBeFocused();
    await expect(page.locator('#save-task')).toBeEnabled();

    // Ctrl+K opens it from the field; Escape closes it with nothing typed.
    await page.keyboard.press('Control+k');
    await expect(dialog).toBeVisible();
    await expect(page.locator('#link-text')).toBeFocused();
    await page.keyboard.press('Escape');
    await expect(dialog).toBeHidden();
    await expect(field).toHaveValue('see [t](https://x) here');
  });

  test('Escape on the link popup returns focus to the field it was opened from', async ({ page }) => {
    const field = await openTaskPage(page, 'link-escape');
    const dialog = page.locator('#link-dialog');
    await field.fill('see t here');

    // From the toolbar's Link button, the focus on the button as it opens.
    await select(field, 4, 5);
    await page.locator('#task-description-link').click();
    await expect(dialog).toBeVisible();
    await expect(page.locator('#link-address')).toBeFocused();
    await page.keyboard.press('Escape');
    await expect(dialog).toBeHidden();
    await expect(field).toBeFocused();

    // From the field, by Ctrl+K.
    await select(field, 0, 0);
    await page.keyboard.press('Control+k');
    await expect(dialog).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(dialog).toBeHidden();
    await expect(field).toBeFocused();

    // Another editor on the page gets its own field back, not the first.
    const comment = page.locator('#comment-body');
    await comment.fill('a note');
    await page.locator('#comment-body-link').click();
    await expect(dialog).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(dialog).toBeHidden();
    await expect(comment).toBeFocused();
    await expect(field).toHaveValue('see t here');
  });

  test('the link popup gives no focus back once it has moved on before the close is reported', async ({ page }) => {
    // The popup's `close` event comes a task after the close. A field the
    // person (or the test) went to in between keeps the focus, or what they
    // type next lands in the field the popup was opened from.
    const field = await openTaskPage(page, 'link-moved-on');
    const dialog = page.locator('#link-dialog');
    await field.fill('see t here');
    await select(field, 0, 0);
    await page.keyboard.press('Control+k');
    await expect(dialog).toBeVisible();
    await expect(page.locator('#link-text')).toBeFocused();
    await page.evaluate(() => {
      const popup = document.getElementById('link-dialog')!;
      // Added after md_editor.js's own listener, so it runs after it.
      popup.addEventListener('close', () => ((window as unknown as { ntrLinkClosed: boolean }).ntrLinkClosed = true), {
        once: true,
      });
      document.activeElement!.dispatchEvent(
        new KeyboardEvent('keydown', { key: 'Escape', bubbles: true, cancelable: true }),
      );
      document.getElementById('comment-body')!.focus();
    });
    await page.waitForFunction(() => (window as unknown as { ntrLinkClosed?: boolean }).ntrLinkClosed === true);
    await expect(dialog).toBeHidden();
    await expect(page.locator('#comment-body')).toBeFocused();
  });

  test("Preview is the server's rendering: a live link, no javascript: link, and an empty field says so", async ({
    page,
  }) => {
    const field = await openTaskPage(page, 'preview');
    await clickSettled(page, '#task-description-preview-tab');
    await expect(page.locator('#task-description-preview')).toHaveText('Nothing to preview.');
    await expect(field).toBeHidden();
    await expect(page.locator('#task-description-toolbar')).toBeHidden();

    await clickSettled(page, '#task-description-write-tab');
    await expect(field).toBeVisible();
    await field.fill('**b** [x](javascript:alert(1)) [site](https://example.org)');
    await clickSettled(page, '#task-description-preview-tab');
    const preview = page.locator('#task-description-preview');
    await expect(preview.locator('strong')).toHaveText('b');
    await expect(preview.locator('a[href^="javascript"]')).toHaveCount(0);
    await expect(preview.locator('a[href="https://example.org"]')).toHaveAttribute('target', '_blank');

    // Saved, the page renders it for a reader the same way the preview did.
    const previewed = await preview.locator('.md-preview-body').innerHTML();
    await clickSettled(page, '#task-description-write-tab');
    await clickSettled(page, '#save-task');
    await expect(page.locator('#save-task')).toBeDisabled();
    const comment = page.locator('#comment-body');
    await comment.fill('**b** [x](javascript:alert(1)) [site](https://example.org)');
    await clickSettled(page, '#comment-post');
    const posted = page.locator('.comment-body').last();
    await expect(posted.locator('strong')).toHaveText('b');
    expect(await posted.innerHTML()).toBe(previewed);
  });
});
