import { test, expect, type Locator, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import {
  checklistsAdminClaimLinkFile,
  checklistsAdminCredentials,
  checklistsCoachCredentials,
  checklistsCoachStateFile,
} from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { createAccount } from '../accounts';
import { addAssignee, openNewTaskPopup } from '../task-board';
import {
  clickSettled,
  gotoSettled,
  holdLiveTicks,
  hurryLiveTicks,
  markUnscripted,
  setForm,
  submitForm,
  waitForDomQuiet,
} from '../wt-helpers';
import { expectToast } from '../toasts';

// A task's checklists (spec 2026-12-17-checklists-copy-search-design.md, Part
// 1): the panel under the description on the task page and in the quick look.
// The fixture makes the accounts the tests run as; each test makes its own task.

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

// A task made through the board's New task popup; answers its page's path,
// /tasks/<id>.
export async function checklistTask(page: Page, title: string): Promise<string> {
  await gotoSettled(page, '/tasks');
  await openNewTaskPopup(page);
  await submitForm(page, [['#task-title', title]], '#task-create');
  await expect(page.locator('#board-dialog')).toBeHidden();
  await expectToast(page, 'Created.');
  const href = await page.locator('.board-card', { hasText: title }).locator('a.card-title').getAttribute('href');
  const path = new URL(href!, page.url()).pathname;
  expect(path, `no task path in the ${title} card's href`).toMatch(/^\/tasks\/\d+$/);
  return path;
}

test.describe('fixture', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('checklists fixture: the admin claims its link', async ({ page }) => {
    test.setTimeout(60_000);
    const claim = readFileSync(checklistsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim, 'no claim link for the checklists admin').toBeTruthy();
    await claimAccount(page, claim!, checklistsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
  });

  test('checklists fixture: makes the checklists coach', async ({ page, browser }) => {
    test.setTimeout(90_000);
    await signIn(page, checklistsAdminCredentials);
    const coachClaim = await createAccount(
      page,
      checklistsCoachCredentials.username,
      checklistsCoachCredentials.username,
      'Coach',
    );
    const coachContext = await browser.newContext();
    const coachPage = await coachContext.newPage();
    await claimAccount(coachPage, coachClaim, checklistsCoachCredentials.password, {
      spentAfterPendingIsClaimed: true,
    });
    await signIn(coachPage, checklistsCoachCredentials);
    await coachContext.storageState({ path: checklistsCoachStateFile });
    await coachContext.close();
  });
});

// A title no other test (or a retry of this one) has used.
function uniqueTitle(what: string): string {
  return `CL ${what} ${randomUUID().slice(0, 8)}`;
}

// The checklist block whose heading is `name`, and its id.
function checklistBlock(page: Page, name: string, scope = ''): Locator {
  return page.locator(`${scope} .checklist`.trim(), { has: page.locator('.checklist-name', { hasText: name }) });
}

async function checklistId(page: Page, name: string, scope = ''): Promise<string> {
  const id = await checklistBlock(page, name, scope).getAttribute('id');
  const cid = id?.match(/^checklist-(\d+)$/)?.[1];
  expect(cid, `no id on the ${name} checklist`).toBeTruthy();
  return cid!;
}

// "+ Add checklist", a name, Enter; answers the new checklist's id.
async function addChecklist(page: Page, name: string, scope = ''): Promise<string> {
  await clickSettled(page, `${scope} #checklist-add-open`.trim());
  const field = page.locator(`${scope} #checklist-add-name`.trim());
  await expect(field).toBeFocused();
  await field.fill(name);
  await field.press('Enter');
  await expectToast(page, `Added the checklist “${name}”.`);
  const cid = await checklistId(page, name, scope);
  await expect(page.locator(`#checklist-${cid}-new`)).toBeFocused();
  return cid;
}

// Items typed into the checklist's add field, one per line, then Add, then
// the task's Save changes, which writes them (an added item is pending until
// then: spec 2026-12-19-checklist-polish-design.md, decision 1).
async function addItems(page: Page, cid: string, lines: string[]) {
  const stored = page.locator(`#checklist-${cid}-items > li[data-checklist-item]`);
  const before = await stored.count();
  await page.locator(`#checklist-${cid}-new`).fill(lines.join('\n'));
  await clickSettled(page, `#checklist-${cid}-add`);
  await expect(page.locator(`#checklist-${cid}-items > li.checklist-item-pending-row`)).toHaveCount(lines.length);
  await clickSettled(page, '#save-task');
  await expectToast(page, 'Saved.');
  await expect(stored).toHaveCount(before + lines.length);
  for (const line of lines) {
    await expect(page.locator(`#checklist-${cid}-items`)).toContainText(line);
  }
}

function itemRow(page: Page, cid: string, text: string): Locator {
  return page.locator(`#checklist-${cid}-items > li`, { hasText: text });
}

test.describe('checklists', () => {
  test.use({ storageState: checklistsCoachStateFile });

  test('a coach adds items, Enter keeping the field, and they wait for Save changes', async ({ page }) => {
    const path = await checklistTask(page, uniqueTitle('adds'));
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Packing');
    await expect(page.locator('#save-task')).toBeDisabled();

    const field = page.locator(`#checklist-${cid}-new`);
    await field.fill('Tape');
    await field.press('Enter');
    await expectToast(page, 'Added.');
    await expect(page.locator('#task-checklists-summary-note')).toHaveText('Save changes to keep it.');
    // Pending: shown at the end, "Not saved", with Remove and no box.
    const pending = page.locator(`#checklist-${cid}-items > li.checklist-item-pending-row`, { hasText: 'Tape' });
    await expect(pending).toBeVisible();
    await expect(pending.locator('.checklist-item-pending')).toHaveText('Not saved');
    await expect(pending.locator('input[type="checkbox"]')).toHaveCount(0);
    await expect(pending.locator('[id$="-remove"]')).toBeVisible();
    await expect(field).toBeFocused();
    await expect(field).toHaveValue('');
    await expect(page.locator(`#checklist-${cid}-count`)).toHaveText('0 of 0');
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: 1 checklist item.');
    await expect(page.locator('#save-task')).toBeEnabled();
    await expect(page.locator('.task-activity')).toContainText('added the checklist Packing');

    // Save changes writes it: a stored row, the bar clean.
    await clickSettled(page, '#save-task');
    await expectToast(page, 'Saved.');
    await expect(page.locator(`#checklist-${cid}-items > li[data-checklist-item]`, { hasText: 'Tape' })).toBeVisible();
    await expect(page.locator(`#checklist-${cid}-items > li.checklist-item-pending-row`)).toHaveCount(0);
    await expect(page.locator(`#checklist-${cid}-count`)).toHaveText('0 of 1');
    await expect(page.locator('#task-unsaved')).toHaveText('No unsaved changes.');
    await gotoSettled(page, path);
    await expect(itemRow(page, cid, 'Tape')).toBeVisible();
  });

  test('pasting three lines adds three pending items, and Revert changes discards them', async ({ page }) => {
    const path = await checklistTask(page, uniqueTitle('paste'));
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Spares');
    await page.locator(`#checklist-${cid}-new`).fill('a\nb\nc');
    await clickSettled(page, `#checklist-${cid}-add`);
    await expectToast(page, 'Added 3 items.');
    await expect(page.locator('#task-checklists-summary-note')).toHaveText('Save changes to keep them.');
    await expect(page.locator(`#checklist-${cid}-items > li.checklist-item-pending-row`)).toHaveCount(3);
    await expect(page.locator(`#checklist-${cid}-new`)).toHaveValue('');
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: 3 checklist items.');

    // Leaving asks first.
    await page.locator('.task-breadcrumb a').first().click();
    await expect(page.locator('#leave-dialog')).toBeVisible();
    await clickSettled(page, '#leave-keep');
    await expect(page.locator('#leave-dialog')).toBeHidden();

    await clickSettled(page, '#task-revert');
    await expect(page.locator('#task-confirm')).toContainText('Revert your changes to 3 checklist items?');
    await expect(page.locator('#task-confirm')).toContainText('The checklist items you added are removed.');
    await clickSettled(page, '#task-revert-action');
    await expectToast(page, 'Your changes were reverted.');
    await expect(page.locator(`#checklist-${cid}-items > li`)).toHaveCount(0);
    await expect(page.locator('#task-unsaved')).toHaveText('No unsaved changes.');
    await expect(page.locator('#save-task')).toBeDisabled();
    await gotoSettled(page, path);
    await expect(page.locator(`#checklist-${cid}-items > li`)).toHaveCount(0);
  });

  test('in the quick look a pending item asks before closing, and Save changes writes it', async ({ page }) => {
    const title = uniqueTitle('quick pending');
    const path = await checklistTask(page, title);
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Kit');

    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    const dialog = page.locator('#board-dialog');
    await expect(dialog.locator('.task-editor')).toBeVisible();
    await waitForDomQuiet(page);
    const field = dialog.locator(`#checklist-${cid}-new`);
    await field.fill('Goggles');
    await field.press('Enter');
    await expectToast(page, 'Added.');
    await expect(dialog.locator('li.checklist-item-pending-row', { hasText: 'Goggles' })).toBeVisible();
    await expect(dialog.locator('#task-unsaved')).toHaveText('Unsaved changes: 1 checklist item.');
    await waitForDomQuiet(page);

    // Closing asks; Keep editing keeps it.
    await clickSettled(page, '#board-dialog-close');
    await expect(page.locator('#board-dialog-confirm')).toBeVisible();
    await clickSettled(page, '#board-dialog-keep');
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    await expect(dialog).toBeVisible();

    await clickSettled(page, dialog.locator('#save-task'));
    await expectToast(page, 'Saved.');
    await expect(dialog.locator(`#checklist-${cid}-items > li[data-checklist-item]`, { hasText: 'Goggles' })).toBeVisible();
    await expect(dialog.locator('li.checklist-item-pending-row')).toHaveCount(0);
    await expect(dialog.locator('#task-unsaved')).toHaveText('No unsaved changes.');
    await waitForDomQuiet(page);

    // Nothing left to ask about: the popup closes at once.
    await clickSettled(page, '#board-dialog-close');
    await expect(dialog).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    await gotoSettled(page, path);
    await expect(itemRow(page, cid, 'Goggles')).toBeVisible();
  });

  test('Add then Remove leaves nothing to save, and Remove keeps a typed title dirty', async ({ page }) => {
    const title = uniqueTitle('remove pending');
    const path = await checklistTask(page, title);
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Bag');
    const field = page.locator(`#checklist-${cid}-new`);
    const pending = page.locator(`#checklist-${cid}-items > li.checklist-item-pending-row`);

    // Alone: Remove leaves the form clean, Save disabled, leaving asks nothing.
    await field.fill('Rope');
    await field.press('Enter');
    await expect(pending).toHaveCount(1);
    await expect(page.locator('#save-task')).toBeEnabled();
    await clickSettled(page, pending.locator('[id$="-remove"]'));
    await expectToast(page, 'Removed.');
    await expect(pending).toHaveCount(0);
    await expect(page.locator('#task-unsaved')).toHaveText('No unsaved changes.');
    await expect(page.locator('#save-task')).toBeDisabled();

    // With the title typed: Remove leaves the title's change, still to save.
    await page.locator('#task-editor-title').fill(`${title} renamed`);
    await expect(page.locator('#save-task')).toBeEnabled();
    await field.fill('Rope');
    await field.press('Enter');
    await expect(pending).toHaveCount(1);
    await clickSettled(page, pending.locator('[id$="-remove"]'));
    await expect(pending).toHaveCount(0);
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: Title.');
    await expect(page.locator('#save-task')).toBeEnabled();
    await page.locator('.task-breadcrumb a').first().click();
    await expect(page.locator('#leave-dialog')).toBeVisible();
    await clickSettled(page, '#leave-keep');

    // In the quick look: Add then Remove, and closing asks nothing.
    await page.locator('#task-editor-title').fill(title);
    await expect(page.locator('#save-task')).toBeDisabled();
    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    const dialog = page.locator('#board-dialog');
    await expect(dialog.locator('.task-editor')).toBeVisible();
    await waitForDomQuiet(page);
    const quickField = dialog.locator(`#checklist-${cid}-new`);
    await quickField.fill('Rope');
    await quickField.press('Enter');
    const quickPending = dialog.locator('li.checklist-item-pending-row');
    await expect(quickPending).toHaveCount(1);
    await clickSettled(page, quickPending.locator('[id$="-remove"]'));
    await expect(quickPending).toHaveCount(0);
    await expect(dialog.locator('#task-unsaved')).toHaveText('No unsaved changes.');
    await expect(dialog.locator('#save-task')).toBeDisabled();
    await waitForDomQuiet(page);
    await clickSettled(page, '#board-dialog-close');
    await expect(dialog).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
  });

  // A pending item's mark on the quick look is withdrawn when it is removed
  // (ntrDialog.undirtyFrom), so a title typed and put back is no change.
  test('in the quick look, Remove keeps a typed title asking, and the title put back asks nothing', async ({
    page,
  }) => {
    const title = uniqueTitle('quick undirty');
    const path = await checklistTask(page, title);
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Crate');

    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    const dialog = page.locator('#board-dialog');
    await expect(dialog.locator('.task-editor')).toBeVisible();
    await waitForDomQuiet(page);

    const titleField = dialog.locator('#task-editor-title');
    await titleField.fill(`${title} renamed`);
    await expect(dialog.locator('#save-task')).toBeEnabled();
    const field = dialog.locator(`#checklist-${cid}-new`);
    await field.fill('Rope');
    await field.press('Enter');
    const pending = dialog.locator('li.checklist-item-pending-row');
    await expect(pending).toHaveCount(1);
    await clickSettled(page, pending.locator('[id$="-remove"]'));
    await expect(pending).toHaveCount(0);
    await expect(dialog.locator('#task-unsaved')).toHaveText('Unsaved changes: Title.');
    await waitForDomQuiet(page);

    // The title is still typed: closing asks.
    await clickSettled(page, '#board-dialog-close');
    await expect(page.locator('#board-dialog-confirm')).toBeVisible();
    await clickSettled(page, '#board-dialog-keep');
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    await expect(dialog).toBeVisible();

    // Put back: nothing is left to lose, and closing asks nothing.
    await titleField.fill(title);
    await expect(dialog.locator('#save-task')).toBeDisabled();
    await waitForDomQuiet(page);
    await clickSettled(page, '#board-dialog-close');
    await expect(dialog).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
  });

  // Revert discards the pending items before the chips are back: the popup's
  // mark must end withdrawn, or Close asks about nothing.
  test('in the quick look, Revert of a pending item and a chip leaves Close asking nothing', async ({ page }) => {
    const title = uniqueTitle('quick revert');
    const path = await checklistTask(page, title);
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Tote');

    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    const dialog = page.locator('#board-dialog');
    await expect(dialog.locator('.task-editor')).toBeVisible();
    await waitForDomQuiet(page);

    const field = dialog.locator(`#checklist-${cid}-new`);
    await field.fill('Rope');
    await field.press('Enter');
    await expect(dialog.locator('li.checklist-item-pending-row')).toHaveCount(1);
    await addAssignee(page, checklistsCoachCredentials.username);
    await expect(dialog.locator('#task-unsaved')).toHaveText('Unsaved changes: Assignees and 1 checklist item.');

    await clickSettled(page, '#task-revert');
    await clickSettled(page, '#task-revert-action');
    await expectToast(page, 'Your changes were reverted.');
    await expect(dialog.locator('li.checklist-item-pending-row')).toHaveCount(0);
    await expect(dialog.locator('#task-editor-assignees-chips')).not.toContainText(
      checklistsCoachCredentials.username,
    );
    await expect(dialog.locator('#save-task')).toBeDisabled();
    await waitForDomQuiet(page);
    await clickSettled(page, '#board-dialog-close');
    await expect(dialog).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
  });

  test('ticking shows who and when, and the page has no unsaved changes', async ({ page }) => {
    const path = await checklistTask(page, uniqueTitle('tick'));
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Tools');
    await addItems(page, cid, ['Wrench']);

    const row = itemRow(page, cid, 'Wrench');
    await row.locator('input[type="checkbox"]').check();
    await expect(row.locator('.checklist-item-by')).toContainText(`${checklistsCoachCredentials.username} · `);
    await expect(page.locator(`#checklist-${cid}-count`)).toHaveText('1 of 1');
    await expect(page.locator('#task-unsaved')).toHaveText('No unsaved changes.');
  });

  test('an item is edited with Enter and deleted without a question', async ({ page }) => {
    const path = await checklistTask(page, uniqueTitle('edit'));
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Parts');
    await addItems(page, cid, ['Bolt', 'Nut']);

    const bolt = itemRow(page, cid, 'Bolt');
    const iid = (await bolt.getAttribute('id'))!.replace('checklist-item-', '');
    await clickSettled(page, `#checklist-item-${iid}-edit`);
    const edit = page.locator(`#checklist-item-${iid}-field`);
    await expect(edit).toBeFocused();
    await edit.fill('Bolt M5');
    await edit.press('Enter');
    await expectToast(page, 'Saved.');
    await expect(page.locator(`#checklist-item-${iid}`)).toContainText('Bolt M5');

    await clickSettled(page, `#checklist-item-${iid}-delete`);
    await expectToast(page, 'Deleted “Bolt M5”.');
    await expect(page.locator(`#checklist-item-${iid}`)).toHaveCount(0);
    await expect(page.locator('#task-confirm')).toBeHidden();
  });

  test('Delete checklist asks, naming the items', async ({ page }) => {
    const path = await checklistTask(page, uniqueTitle('delete'));
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Shopping');
    await addItems(page, cid, ['a', 'b']);

    await clickSettled(page, `#checklist-${cid}-more`);
    await expect(page.locator(`#checklist-${cid}-menu`)).toBeVisible();
    await expect(page.locator(`#checklist-${cid}-more`)).toHaveAttribute('aria-expanded', 'true');
    await clickSettled(page, `#checklist-${cid}-delete`);
    const dialog = page.locator('#task-confirm');
    await expect(dialog).toBeVisible();
    await expect(dialog).toContainText('Delete the checklist Shopping?');
    await expect(dialog).toContainText('It holds 2 items. They are deleted with it.');
    await expect(page.locator('#checklist-delete-safe')).toBeFocused();

    await clickSettled(page, '#checklist-delete-safe');
    await expect(dialog).toBeHidden();
    await expect(page.locator(`#checklist-${cid}`)).toBeVisible();

    await clickSettled(page, `#checklist-${cid}-more`);
    await clickSettled(page, `#checklist-${cid}-delete`);
    await clickSettled(page, '#checklist-delete-action');
    await expectToast(page, 'Deleted the checklist “Shopping”.');
    await expect(page.locator(`#checklist-${cid}`)).toHaveCount(0);
    await expect(page.locator('#task-checklists-heading')).toBeFocused();
    await expect(page.locator('.task-activity')).toContainText('deleted the checklist Shopping (2 items)');
  });

  test('Uncheck all asks, then clears', async ({ page }) => {
    const path = await checklistTask(page, uniqueTitle('uncheck'));
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Pit');
    await addItems(page, cid, ['Battery', 'Charger']);
    for (const text of ['Battery', 'Charger']) {
      await itemRow(page, cid, text).locator('input[type="checkbox"]').check();
    }
    await expect(page.locator(`#checklist-${cid}-count`)).toHaveText('2 of 2');

    await clickSettled(page, `#checklist-${cid}-more`);
    // Escape closes the menu, the focus staying on the "⋯".
    await page.keyboard.press('Escape');
    await expect(page.locator(`#checklist-${cid}-menu`)).toBeHidden();
    await expect(page.locator(`#checklist-${cid}-more`)).toBeFocused();
    await expect(page.locator(`#checklist-${cid}-more`)).toHaveAttribute('aria-expanded', 'false');

    await clickSettled(page, `#checklist-${cid}-more`);
    await clickSettled(page, `#checklist-${cid}-uncheck-all`);
    await expect(page.locator('#task-confirm')).toContainText('Uncheck every item in Pit?');
    await clickSettled(page, '#checklist-uncheck-action');
    await expectToast(page, 'Unchecked 2 items.');
    await expect(page.locator(`#checklist-${cid}-count`)).toHaveText('0 of 2');
    await expect(page.locator(`#checklist-${cid}-more`)).toBeFocused();
  });

  test('a checklist is renamed and moved from its menu', async ({ page }) => {
    const path = await checklistTask(page, uniqueTitle('rename'));
    await gotoSettled(page, path);
    const a = await addChecklist(page, 'Packing');
    const b = await addChecklist(page, 'Tools');

    await clickSettled(page, `#checklist-${b}-more`);
    await clickSettled(page, `#checklist-${b}-rename`);
    const name = page.locator(`#checklist-${b}-name`);
    await expect(name).toBeFocused();
    await expect(name).toHaveValue('Tools');
    await expect(page.locator(`#checklist-${b}-menu`)).toBeHidden();
    await name.fill('Pit tools');
    await name.press('Enter');
    await expectToast(page, 'Renamed the checklist to “Pit tools”.');
    await expect(page.locator(`#checklist-${b}-heading`)).toHaveText('Pit tools');
    await expect(page.locator(`#checklist-${b}-more`)).toBeFocused();
    await expect(page.locator('.task-activity')).toContainText('renamed the checklist Tools to Pit tools');

    await clickSettled(page, `#checklist-${b}-more`);
    await clickSettled(page, `#checklist-${b}-move-up`);
    await expectToast(page, 'Moved “Pit tools” to position 1 of 2.');
    await expect(page.locator('#task-checklists .checklist').first()).toHaveAttribute('id', `checklist-${b}`);
    await expect(page.locator(`#checklist-${a}`)).toBeVisible();
    await expect(page.locator(`#checklist-${b}-more`)).toBeFocused();
  });

  test('a long unbroken item wraps on a phone', async ({ page }) => {
    await page.setViewportSize({ width: 390, height: 844 });
    const title = uniqueTitle('wraps');
    const path = await checklistTask(page, title);
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Long');
    await addItems(page, cid, ['x'.repeat(200)]);
    const fits = () =>
      page.evaluate(() => document.documentElement.scrollWidth <= document.documentElement.clientWidth);
    expect(await fits()).toBe(true);

    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
    await expect(page.locator(`#board-dialog #checklist-${cid}`)).toBeVisible();
    await waitForDomQuiet(page);
    expect(await fits()).toBe(true);
    const dialogFits = await page
      .locator('#board-dialog > .modal-dialog-body')
      .evaluate((body) => body.scrollWidth <= body.clientWidth);
    expect(dialogFits).toBe(true);
  });

  test('the quick look shows the checklists, editable', async ({ page }) => {
    const title = uniqueTitle('quick look');
    const path = await checklistTask(page, title);
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Kit');
    await addItems(page, cid, ['Goggles']);
    const iid = (await itemRow(page, cid, 'Goggles').getAttribute('id'))!.replace('checklist-item-', '');

    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    const dialog = page.locator('#board-dialog');
    await expect(dialog.locator('.task-editor')).toBeVisible();
    await waitForDomQuiet(page);
    await dialog.locator(`#checklist-item-${iid}-box`).check();
    await expect(dialog.locator(`#checklist-item-${iid}-box`)).toBeChecked();
    await expect(dialog.locator(`#checklist-${cid}-count`)).toHaveText('1 of 1');
    await waitForDomQuiet(page);

    await clickSettled(page, '#board-dialog-close');
    await expect(dialog).toBeHidden();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
  });
  test('in the quick look, a checklist menu closes on Escape and Delete asks over the popup', async ({ page }) => {
    const title = uniqueTitle('quick menu');
    const path = await checklistTask(page, title);
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Crate');
    await addItems(page, cid, ['Drill']);

    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    const dialog = page.locator('#board-dialog');
    await expect(dialog.locator('.task-editor')).toBeVisible();
    await waitForDomQuiet(page);
    const more = dialog.locator(`#checklist-${cid}-more`);
    const menu = dialog.locator(`#checklist-${cid}-menu`);

    await clickSettled(page, more);
    await expect(menu).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(menu).toBeHidden();
    await expect(dialog).toBeVisible();
    await expect(more).toBeFocused();

    // Escape with the focus elsewhere still closes the menu, not the popup.
    await clickSettled(page, more);
    await expect(menu).toBeVisible();
    await page.evaluate(() => (document.activeElement as HTMLElement | null)?.blur());
    await page.keyboard.press('Escape');
    await expect(menu).toBeHidden();
    await expect(dialog).toBeVisible();

    // Delete checklist… asks over the quick look: Cancel keeps both.
    await clickSettled(page, more);
    await clickSettled(page, dialog.locator(`#checklist-${cid}-delete`));
    const question = page.locator('#board-confirm');
    await expect(question).toContainText('Delete the checklist Crate?');
    await clickSettled(page, '#checklist-delete-safe');
    await expect(question).toBeHidden();
    await expect(dialog).toBeVisible();
    await expect(more).toBeFocused();

    // The action deletes it and leaves the quick look open.
    await clickSettled(page, more);
    await clickSettled(page, dialog.locator(`#checklist-${cid}-delete`));
    await clickSettled(page, '#checklist-delete-action');
    await expectToast(page, 'Deleted the checklist “Crate”.');
    await expect(question).toBeHidden();
    await expect(dialog).toBeVisible();
    await expect(dialog.locator(`#checklist-${cid}`)).toHaveCount(0);
  });

  test('without scripts every action is a post, and Save ticks keeps another\'s tick', async ({ page, browser }) => {
    test.setTimeout(90_000);
    const path = await checklistTask(page, uniqueTitle('plain'));
    const context = await browser.newContext({ storageState: checklistsCoachStateFile, javaScriptEnabled: false });
    markUnscripted(context);
    try {
      const plain = await context.newPage();
      await gotoSettled(plain, path);
      // "+ Add checklist" is its name form, drawn open; no "⋯" anywhere.
      await expect(plain.locator('#checklist-add-open')).toHaveCount(0);
      await plain.locator('#checklist-add-name').fill('Kit');
      await plain.locator('#checklist-add-confirm').click();
      await expect(checklistBlock(plain, 'Kit')).toBeVisible();
      const cid = await checklistId(plain, 'Kit');
      await expect(plain.locator(`#checklist-${cid}-more`)).toHaveCount(0);
      await expect(plain.locator(`#checklist-${cid}-rename`)).toBeVisible();

      // Two lines, two pending items: Enter is a newline here. Save changes
      // writes them.
      await plain.locator(`#checklist-${cid}-new`).fill('One\nTwo');
      await plain.locator(`#checklist-${cid}-add`).click();
      await expect(plain.locator(`#checklist-${cid}-items > li.checklist-item-pending-row`)).toHaveCount(2);
      await expect(plain.locator(`#checklist-${cid}-count`)).toHaveText('0 of 0');
      await plain.locator('#save-task').click();
      await expect(plain.locator(`#checklist-${cid}-items > li[data-checklist-item]`)).toHaveCount(2);
      await expect(plain.locator(`#checklist-${cid}-items > li.checklist-item-pending-row`)).toHaveCount(0);
      await expect(plain.locator(`#checklist-${cid}-count`)).toHaveText('0 of 2');

      // Another tab ticks Two.
      await gotoSettled(page, path);
      await itemRow(page, cid, 'Two').locator('input[type="checkbox"]').check();
      await expect(page.locator(`#checklist-${cid}-count`)).toHaveText('1 of 2');

      // This page, not reloaded, ticks One and saves: Two, drawn unticked
      // here, is left as the other tab made it.
      await itemRow(plain, cid, 'One').locator('input[type="checkbox"]').check();
      await plain.locator(`#checklist-${cid}-save-ticks`).click();
      await expect(plain.locator(`#checklist-${cid}-count`)).toHaveText('2 of 2');

      await gotoSettled(plain, path);
      await expect(itemRow(plain, cid, 'One').locator('input[type="checkbox"]')).toBeChecked();
      await expect(itemRow(plain, cid, 'Two').locator('input[type="checkbox"]')).toBeChecked();
    } finally {
      await context.close();
    }
  });

  test('an item is dragged within its checklist, by mouse and by keyboard', async ({ page }) => {
    const path = await checklistTask(page, uniqueTitle('drag'));
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Crate');
    await addItems(page, cid, ['Alpha', 'Beta', 'Gamma']);
    const order = () =>
      page
        .locator(`#checklist-${cid}-items > li .checklist-item-text`)
        .evaluateAll((els) => els.map((e) => e.textContent ?? ''));
    const idOf = async (text: string) =>
      (await itemRow(page, cid, text).getAttribute('id'))!.replace('checklist-item-', '');
    const alpha = await idOf('Alpha');
    const gamma = await idOf('Gamma');
    const grip = (iid: string) => page.locator(`#checklist-item-${iid}-grip`);
    await expect(grip(alpha)).toBeVisible();
    await holdLiveTicks(page);

    // The mouse: Alpha pressed on its grip and let go over the lower part of
    // Beta's row, where a drop lands after it.
    await grip(alpha).scrollIntoViewIfNeeded();
    const from = (await grip(alpha).boundingBox())!;
    const beta = (await itemRow(page, cid, 'Beta').boundingBox())!;
    await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2);
    await page.mouse.down();
    await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2 + 10, { steps: 3 });
    await page.mouse.move(from.x + from.width / 2, beta.y + beta.height * 0.8, { steps: 12 });
    await expect(page.locator('body > .checklist-drop-bar')).toBeVisible();
    await expect(page.locator('body > .checklist-drag-copy')).toHaveText('Alpha');
    await page.mouse.up();
    await expectToast(page, 'Moved “Alpha” to position 2 of 3.');
    await expect.poll(order).toEqual(['Beta', 'Alpha', 'Gamma']);
    await expect(grip(alpha)).toBeFocused();
    await expect(page.locator('body > .checklist-drop-bar')).toHaveCount(0);

    // The keyboard: Space lifts Gamma, Up moves the bar, Enter drops.
    await waitForDomQuiet(page);
    await grip(gamma).focus();
    await page.keyboard.press('Space');
    await expect(page.locator(`#checklist-item-${gamma}.is-drag-origin`)).toBeVisible();
    await expect(page.locator('#drag-status')).toContainText('Lifted Gamma.');
    await page.keyboard.press('ArrowUp');
    await expect(page.locator('#drag-status')).toHaveText('Position 2 of 3 in the checklist Crate.');
    await page.keyboard.press('Enter');
    await expectToast(page, 'Moved “Gamma” to position 2 of 3.');
    await expect.poll(order).toEqual(['Beta', 'Gamma', 'Alpha']);
    await expect(grip(gamma)).toBeFocused();

    // Both written: the order after a reload.
    await gotoSettled(page, path);
    await expect.poll(order).toEqual(['Beta', 'Gamma', 'Alpha']);
  });

  test('in the quick look an item is dragged by its grip, the popup staying open', async ({ page }) => {
    const title = uniqueTitle('quick drag');
    const path = await checklistTask(page, title);
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Bench');
    await addItems(page, cid, ['Alpha', 'Beta', 'Gamma']);
    const idOf = async (text: string) =>
      (await itemRow(page, cid, text).getAttribute('id'))!.replace('checklist-item-', '');
    const alpha = await idOf('Alpha');

    await gotoSettled(page, '/tasks');
    // The board must never lift the card under the popup: any lift sets
    // html.board-drag-active, which this records.
    await page.evaluate(() => {
      const w = window as unknown as { boardLifted: boolean };
      w.boardLifted = false;
      new MutationObserver(() => {
        if (document.documentElement.classList.contains('board-drag-active')) w.boardLifted = true;
      }).observe(document.documentElement, { attributes: true, attributeFilter: ['class'] });
    });
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    const dialog = page.locator('#board-dialog');
    await expect(dialog.locator('.task-editor')).toBeVisible();
    await waitForDomQuiet(page);
    const order = () =>
      dialog
        .locator(`#checklist-${cid}-items > li .checklist-item-text`)
        .evaluateAll((els) => els.map((e) => e.textContent ?? ''));
    // No tick redraws the shared board (or holds the press back, ready()'s
    // in-flight wait) while this test drags.
    await holdLiveTicks(page);
    const grip = dialog.locator(`#checklist-item-${alpha}-grip`);
    await expect(grip).toBeVisible();
    await expect(grip).toHaveAttribute('aria-describedby', 'checklist-grip-help');
    await expect(dialog.locator('#checklist-grip-help')).toHaveCount(1);

    // Lifted, then Escape: the drag is put back and the popup stays open.
    // The list in the middle of the popup, clear of its sticky save bar.
    await dialog.locator(`#checklist-${cid}-items`).evaluate((list) => list.scrollIntoView({ block: 'center' }));
    let from = (await grip.boundingBox())!;
    let gamma = (await itemRow(page, cid, 'Gamma').boundingBox())!;
    await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2);
    await page.mouse.down();
    await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2 + 10, { steps: 3 });
    await page.mouse.move(from.x + from.width / 2, gamma.y + gamma.height * 0.8, { steps: 12 });
    // Drawn inside the popup (the top layer), never under it in the page.
    await expect(page.locator('#board-dialog > .checklist-drop-bar')).toBeVisible();
    await expect(page.locator('#board-dialog > .checklist-drag-copy')).toHaveText('Alpha');
    await expect(page.locator('body > .checklist-drop-bar')).toHaveCount(0);
    await page.keyboard.press('Escape');
    await expect(page.locator('#board-dialog > .checklist-drop-bar')).toHaveCount(0);
    await expect(dialog).toBeVisible();
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    await page.mouse.up();
    await expect(dialog).toBeVisible();
    expect(await order()).toEqual(['Alpha', 'Beta', 'Gamma']);

    // Lifted again and let go over the lower part of Gamma's row: moved last.
    await waitForDomQuiet(page);
    from = (await grip.boundingBox())!;
    gamma = (await itemRow(page, cid, 'Gamma').boundingBox())!;
    await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2);
    await page.mouse.down();
    await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2 + 10, { steps: 3 });
    await page.mouse.move(from.x + from.width / 2, gamma.y + gamma.height * 0.8, { steps: 12 });
    await expect(page.locator('#board-dialog > .checklist-drop-bar')).toBeVisible();
    await page.mouse.up();
    await expectToast(page, 'Moved “Alpha” to position 3 of 3.');
    await expect.poll(order).toEqual(['Beta', 'Gamma', 'Alpha']);
    await expect(dialog.locator(`#checklist-item-${alpha}-grip`)).toBeFocused();
    await expect(dialog).toBeVisible();
    await expect(page.locator('#board-dialog > .checklist-drop-bar')).toHaveCount(0);
    expect(await page.evaluate(() => (window as unknown as { boardLifted: boolean }).boardLifted)).toBe(false);

    // Written: the task page after a reload shows the new order.
    await gotoSettled(page, path);
    await expect
      .poll(() =>
        page
          .locator(`#checklist-${cid}-items > li .checklist-item-text`)
          .evaluateAll((els) => els.map((e) => e.textContent ?? ''))
      )
      .toEqual(['Beta', 'Gamma', 'Alpha']);
  });

  // Reload draws the task again in the open popup, with a new checklist
  // panel and drop bridge; a drag must reach the new one (each bridge's id is
  // its own, never one fixed id the retired panel's still holds).
  test('in the quick look, after Reload, an item is still dragged by its grip', async ({ page, browser }) => {
    test.setTimeout(90_000);
    const title = uniqueTitle('reload drag');
    const path = await checklistTask(page, title);
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Rack');
    await addItems(page, cid, ['Alpha', 'Beta', 'Gamma']);
    const alpha = (await itemRow(page, cid, 'Alpha').getAttribute('id'))!.replace('checklist-item-', '');

    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    const dialog = page.locator('#board-dialog');
    await expect(dialog.locator('.task-editor')).toBeVisible();
    await waitForDomQuiet(page);
    await hurryLiveTicks(page, 1_000);

    // Another browser changes the task's description through its page.
    const other = await browser.newContext({ storageState: checklistsCoachStateFile });
    try {
      const second = await other.newPage();
      await gotoSettled(second, path);
      await setForm(second, [['#task-editor-description', 'Changed by the other browser.']]);
      await clickSettled(second, '#save-task');
      await expectToast(second, 'Saved.');
    } finally {
      await other.close();
    }

    await expect(dialog.locator('#quick-look-changed')).toHaveText(
      'This task was changed since you opened it. Reload it to see the change.',
      { timeout: 10_000 },
    );
    await clickSettled(page, '#quick-look-reload');
    await expect(dialog.locator('#quick-look-reload')).toHaveCount(0);
    await expect(dialog.locator('#task-editor-description')).toHaveValue('Changed by the other browser.');
    await waitForDomQuiet(page);
    await holdLiveTicks(page);

    const order = () =>
      dialog
        .locator(`#checklist-${cid}-items > li .checklist-item-text`)
        .evaluateAll((els) => els.map((e) => e.textContent ?? ''));
    const grip = dialog.locator(`#checklist-item-${alpha}-grip`);
    await expect(grip).toBeVisible();
    await dialog.locator(`#checklist-${cid}-items`).evaluate((list) => list.scrollIntoView({ block: 'center' }));
    const from = (await grip.boundingBox())!;
    const gamma = (await itemRow(page, cid, 'Gamma').boundingBox())!;
    await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2);
    await page.mouse.down();
    await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2 + 10, { steps: 3 });
    await page.mouse.move(from.x + from.width / 2, gamma.y + gamma.height * 0.8, { steps: 12 });
    await expect(page.locator('#board-dialog > .checklist-drop-bar')).toBeVisible();
    await page.mouse.up();
    await expectToast(page, 'Moved “Alpha” to position 3 of 3.');
    await expect.poll(order).toEqual(['Beta', 'Gamma', 'Alpha']);
    await expect(dialog).toBeVisible();

    // Written: the task page after a reload shows the new order.
    await gotoSettled(page, path);
    await expect
      .poll(() =>
        page
          .locator(`#checklist-${cid}-items > li .checklist-item-text`)
          .evaluateAll((els) => els.map((e) => e.textContent ?? ''))
      )
      .toEqual(['Beta', 'Gamma', 'Alpha']);
  });

  test('an item\'s Move up and Move down are one stack at the right', async ({ page }) => {
    const path = await checklistTask(page, uniqueTitle('stack'));
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Shelf');
    await addItems(page, cid, ['One', 'Two', 'Three']);
    const two = (await itemRow(page, cid, 'Two').getAttribute('id'))!.replace('checklist-item-', '');
    const one = (await itemRow(page, cid, 'One').getAttribute('id'))!.replace('checklist-item-', '');
    const up = (await page.locator(`#checklist-item-${two}-up`).boundingBox())!;
    const down = (await page.locator(`#checklist-item-${two}-down`).boundingBox())!;
    // Stacked: the same x and width, Move down directly under Move up.
    expect(Math.abs(up.x - down.x)).toBeLessThanOrEqual(1);
    expect(Math.abs(up.width - down.width)).toBeLessThanOrEqual(1);
    expect(down.y).toBeGreaterThanOrEqual(up.y + up.height - 1);
    expect(down.y - (up.y + up.height)).toBeLessThanOrEqual(2);
    // Every row's stack lines up: the first row's Move down is in the same
    // column as the middle row's.
    const firstDown = (await page.locator(`#checklist-item-${one}-down`).boundingBox())!;
    expect(Math.abs(firstDown.x - down.x)).toBeLessThanOrEqual(1);
    // At the right of the row: nothing of the row's actions after it.
    const row = (await itemRow(page, cid, 'Two').boundingBox())!;
    expect(row.x + row.width - (up.x + up.width)).toBeLessThanOrEqual(2);
    // And it still moves.
    await clickSettled(page, `#checklist-item-${two}-up`);
    await expectToast(page, 'Moved “Two” to position 1 of 3.');
  });

  test('the save bar\'s status and button sit inside its band, in the popup and on the page', async ({ page }) => {
    const title = uniqueTitle('save bar');
    const path = await checklistTask(page, title);
    const inset = async (scope: string) => {
      const bar = (await page.locator(`${scope} #task-save-bar`).boundingBox())!;
      const status = (await page.locator(`${scope} #task-unsaved`).boundingBox())!;
      const save = (await page.locator(`${scope} #save-task`).boundingBox())!;
      return { left: status.x - bar.x, right: bar.x + bar.width - (save.x + save.width) };
    };
    for (const width of [1280, 390]) {
      await page.setViewportSize({ width, height: 844 });
      await gotoSettled(page, path);
      await expect(page.locator('#task-unsaved')).toBeVisible();
      const onPage = await inset('');
      expect(onPage.left, `page ${width}: status inset`).toBeGreaterThanOrEqual(8);
      expect(onPage.right, `page ${width}: Save inset`).toBeGreaterThanOrEqual(8);
      expect(
        await page.evaluate(() => document.documentElement.scrollWidth <= document.documentElement.clientWidth)
      ).toBe(true);

      await gotoSettled(page, '/tasks');
      await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
      await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
      await waitForDomQuiet(page);
      await expect(page.locator('#board-dialog #task-unsaved')).toBeVisible();
      const inPopup = await inset('#board-dialog');
      expect(inPopup.left, `popup ${width}: status inset`).toBeGreaterThanOrEqual(8);
      expect(inPopup.right, `popup ${width}: Save inset`).toBeGreaterThanOrEqual(8);
      const fits = await page
        .locator('#board-dialog > .modal-dialog-body')
        .evaluate((body) => body.scrollWidth <= body.clientWidth);
      expect(fits).toBe(true);
    }
  });

  test('two browsers ticking at once each see both ticks', async ({ page, browser }) => {
    test.setTimeout(60_000);
    const path = await checklistTask(page, uniqueTitle('two ticks'));
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Both');
    await addItems(page, cid, ['Left', 'Right']);
    const idOf = async (text: string) =>
      (await itemRow(page, cid, text).getAttribute('id'))!.replace('checklist-item-', '');
    const left = await idOf('Left');
    const right = await idOf('Right');

    const other = await browser.newContext({ storageState: checklistsCoachStateFile });
    try {
      const second = await other.newPage();
      await gotoSettled(second, path);
      await waitForDomQuiet(page);
      await waitForDomQuiet(second);

      // Each ticks its own item in the same moment.
      await Promise.all([
        page.locator(`#checklist-item-${left}-box`).check(),
        second.locator(`#checklist-item-${right}-box`).check(),
      ]);

      // Each page shows both within a tick or two, with no reload.
      for (const shown of [page, second]) {
        await expect(shown.locator(`#checklist-item-${left}-box`)).toBeChecked({ timeout: 10_000 });
        await expect(shown.locator(`#checklist-item-${right}-box`)).toBeChecked({ timeout: 10_000 });
        await expect(shown.locator(`#checklist-${cid}-count`)).toHaveText('2 of 2', { timeout: 10_000 });
        await expect(shown.locator(`#checklist-item-${left}-by`)).toContainText(
          `${checklistsCoachCredentials.username} · `,
        );
        await expect(shown.locator(`#checklist-item-${right}-by`)).toContainText(
          `${checklistsCoachCredentials.username} · `,
        );
        await expect(shown.locator('#task-unsaved')).toHaveText('No unsaved changes.');
      }
    } finally {
      await other.close();
    }
  });

  test('a tick elsewhere reaches an open quick look within seconds, typing kept', async ({ page, browser }) => {
    test.setTimeout(60_000);
    const title = uniqueTitle('quick live');
    const path = await checklistTask(page, title);
    await gotoSettled(page, path);
    const cid = await addChecklist(page, 'Bench');
    await addItems(page, cid, ['Vise', 'Clamp']);
    const vise = (await itemRow(page, cid, 'Vise').getAttribute('id'))!.replace('checklist-item-', '');

    // The quick look over the board, with words typed and left in the add field.
    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
    const dialog = page.locator('#board-dialog');
    await expect(dialog.locator('.task-editor')).toBeVisible();
    await waitForDomQuiet(page);
    const field = dialog.locator(`#checklist-${cid}-new`);
    await field.click();
    await field.pressSequentially('Half typed');
    await expect(field).toBeFocused();

    const other = await browser.newContext({ storageState: checklistsCoachStateFile });
    try {
      const second = await other.newPage();
      await gotoSettled(second, path);
      await second.locator(`#checklist-item-${vise}-box`).check();
      await expect(second.locator(`#checklist-${cid}-count`)).toHaveText('1 of 2');
    } finally {
      await other.close();
    }

    await expect(dialog.locator(`#checklist-item-${vise}-box`)).toBeChecked({ timeout: 10_000 });
    await expect(dialog.locator(`#checklist-${cid}-count`)).toHaveText('1 of 2');
    await expect(field).toHaveValue('Half typed');
    await expect(field).toBeFocused();
    // A checklist write is no change to the task: no "changed since" note.
    await expect(dialog.locator('#quick-look-changed')).toHaveText('');
    await expect(dialog).toBeVisible();
  });

  test('a checklist and an item moved elsewhere are drawn in the new order, and still work', async ({
    page,
    browser,
  }) => {
    test.setTimeout(90_000);
    const scriptErrors: string[] = [];
    page.on('pageerror', (error) => scriptErrors.push(error.message));
    const path = await checklistTask(page, uniqueTitle('reorder'));
    await gotoSettled(page, path);
    const first = await addChecklist(page, 'Front');
    const second = await addChecklist(page, 'Back');
    await addItems(page, second, ['One', 'Two', 'Three', 'Four']);
    const idOf = async (text: string) =>
      (await itemRow(page, second, text).getAttribute('id'))!.replace('checklist-item-', '');
    const three = await idOf('Three');
    const order = () =>
      page.locator(`#checklist-${second}-items > li .checklist-item-text`).allTextContents();

    // Tab B moves "Back" above "Front" and "Three" above "Two".
    const other = await browser.newContext({ storageState: checklistsCoachStateFile });
    try {
      const second_tab = await other.newPage();
      await gotoSettled(second_tab, path);
      await clickSettled(second_tab, `#checklist-${second}-more`);
      await clickSettled(second_tab, `#checklist-${second}-move-up`);
      await expectToast(second_tab, 'Moved “Back” to position 1 of 2.');
      await clickSettled(second_tab, `#checklist-item-${three}-up`);
      await expectToast(second_tab, 'Moved “Three” to position 2 of 4.');
    } finally {
      await other.close();
    }

    // Tab A follows within a tick or two, with no reload.
    await expect(page.locator('#task-checklists .checklist').first()).toHaveAttribute('id', `checklist-${second}`, {
      timeout: 10_000,
    });
    await expect.poll(order, { timeout: 10_000 }).toEqual(['One', 'Three', 'Two', 'Four']);
    await expect(page.locator(`#checklist-${first}`)).toBeVisible();

    // The moved block's "⋯" opens its menu.
    await clickSettled(page, `#checklist-${second}-more`);
    await expect(page.locator(`#checklist-${second}-menu`)).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(page.locator(`#checklist-${second}-menu`)).toBeHidden();

    // Its Add adds, written by Save changes.
    await page.locator(`#checklist-${second}-new`).fill('Five');
    await clickSettled(page, `#checklist-${second}-add`);
    await expectToast(page, 'Added.');
    await expect.poll(order).toEqual(['One', 'Three', 'Two', 'Four', 'Five']);
    await clickSettled(page, '#save-task');
    await expectToast(page, 'Saved.');
    await expect(page.locator(`#checklist-${second}-items > li[data-checklist-item]`)).toHaveCount(5);

    // The moved row's Move up moves it.
    await clickSettled(page, `#checklist-item-${three}-up`);
    await expectToast(page, 'Moved “Three” to position 1 of 5.');
    await expect.poll(order).toEqual(['Three', 'One', 'Two', 'Four', 'Five']);
    expect(scriptErrors).toEqual([]);
  });
});
