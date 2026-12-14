import { expect, type Locator, type Page } from '@playwright/test';

import { clickSettled, gotoSettled, submitForm } from './wt-helpers';

// /admin/accounts, driven the way the specs that only need an account (or
// need one gone) drive it: through the pages that stand in for the popups
// without JavaScript, which work just as well with it. Every navigation is
// a full page load, so there is no popup to wait for and no Ajax race
// between creating one account and the next.
//
// accounts.spec.ts drives the table and the popups themselves.

export const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;

function escapeRegExp(text: string) {
  return text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
}

// The table row for exactly this username (a search for "e2e-x" also finds
// "e2e-x2", so the row is matched on the whole username).
export function accountRow(page: Page, username: string): Locator {
  return page
    .locator('tr.account-row')
    .filter({ has: page.locator('.account-username', { hasText: new RegExp(`^${escapeRegExp(username)}$`) }) });
}

// What Manage (popup or page) and the create form confirmed: a toast, heard
// from the page's one live region (src/widgets/toast.hpp). A refusal stays in
// the form's own summary (#account-manage-summary, #account-create-summary).
export function manageStatus(page: Page): Locator {
  return page.locator('#toasts-live');
}

export function createStatus(page: Page): Locator {
  return page.locator('#toasts-live');
}

// Creates an account through /admin/accounts/new and returns the claim path
// it showed (shown once: the database holds only its hash).
export async function createAccount(page: Page, username: string, displayName: string, roleLabel: string) {
  await gotoSettled(page, '/admin/accounts/new');
  await expect(page.locator('.claim-link')).toHaveCount(0);
  await submitForm(
    page,
    [
      ['#new-user-username', username],
      ['#new-user-display-name', displayName],
      ['#new-user-role', { option: roleLabel }],
    ],
    '#new-user-submit',
  );
  await expect(createStatus(page)).toContainText(`Account created for '${username}'`);
  const claim = ((await page.locator('.claim-link').textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
  expect(claim, `no claim link shown for ${username}`).toMatch(CLAIM_LINK);
  return claim;
}

// The account's id, read off its row, or null when there is no such account.
export async function accountId(page: Page, username: string): Promise<string | null> {
  await gotoSettled(page, `/admin/accounts/find/${encodeURIComponent(username)}`);
  const row = accountRow(page, username);
  if ((await row.count()) === 0) {
    return null;
  }
  const id = (await row.getAttribute('id')) ?? '';
  expect(id).toMatch(/^account-row-\d+$/);
  return id.slice('account-row-'.length);
}

// Opens the account's Manage page and returns its id.
export async function openManagePage(page: Page, username: string): Promise<string> {
  const id = await accountId(page, username);
  expect(id, `no account ${username}`).not.toBeNull();
  await gotoSettled(page, `/admin/accounts/${id}`);
  await expect(page.locator('#account-manage-heading')).toBeVisible();
  return id!;
}

// Deletes the account through its confirmation page, if it exists.
export async function deleteAccountIfPresent(page: Page, username: string) {
  const id = await accountId(page, username);
  if (id === null) {
    return;
  }
  await gotoSettled(page, `/admin/accounts/${id}/delete`);
  await page.locator('#delete-account-typed').fill(username);
  await clickSettled(page, '#delete-account-action');
  await expect(manageStatus(page)).toContainText(`Deleted the account '${username}'`);
}

// An admin grants the account attendance editing, from its Manage page.
export async function allowAttendanceEditing(page: Page, username: string) {
  const id = await openManagePage(page, username);
  await clickSettled(page, `#attendance-editor-switch-${id}`);
  await expect(manageStatus(page)).toContainText(`'${username}' can now edit attendance.`);
}

// An attendance editor sets a student's number, from its Manage page.
export async function setAttendanceNumber(page: Page, username: string, number: string) {
  const id = await openManagePage(page, username);
  await page.locator(`#attendance-number-${id}`).fill(number);
  await clickSettled(page, `#attendance-number-save-${id}`);
  await expect(manageStatus(page)).toContainText(`'${username}' now has attendance number ${number}.`);
}

// ...and takes it away again.
export async function removeAttendanceEditing(page: Page, username: string) {
  const id = await openManagePage(page, username);
  await clickSettled(page, `#attendance-editor-switch-${id}`);
  await expect(manageStatus(page)).toContainText(`'${username}' can no longer edit attendance.`);
}

// The screen's one popup, open.
export const ACCOUNT_DIALOG = 'dialog#account-dialog[open][aria-labelledby="account-dialog-title"]';
// The screen's confirmation popup (New claim link…, Delete account…), open
// over Manage.
export const ACCOUNT_CONFIRM = 'dialog#account-confirm[open][aria-labelledby="account-confirm-title"]';

// The Manage popup for one account, with JavaScript: the table narrowed to
// them by its address (a full page load, as every e2e must make at least
// once), then their Manage button.
export async function openManagePopup(page: Page, username: string) {
  await gotoSettled(page, `/admin/accounts/find/${encodeURIComponent(username)}`);
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await clickSettled(page, accountRow(page, username).locator('.account-manage-button'));
  await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
}
