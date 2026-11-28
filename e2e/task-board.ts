import { expect, type Page } from '@playwright/test';

import { clickSettled } from './wt-helpers';

// "+ New task" (or a column's "+ Add to <column>"), pressed: the New task
// popup, open with its title field. Since the layout overhaul the board has
// no form at its top; this popup is its only create control with JavaScript.
export async function openNewTaskPopup(page: Page, opener = '#board-new-task') {
  await clickSettled(page, opener);
  await expect(page.locator('#new-task-dialog')).toBeVisible();
  await expect(page.locator('#task-title')).toBeVisible();
}

// The task page's "⋯" pressed: its menu open ("Archive this task…", or
// "Unarchive this task" on an archived task).
export async function openTaskMenu(page: Page) {
  await clickSettled(page, '#task-more');
  await expect(page.locator('#task-more-menu')).toBeVisible();
}

// "Archive this task…" from the menu, the popup's optional reason, and
// "Archive task": waits for the page's own "Task archived."
export async function archiveTask(page: Page, reason = '') {
  await openTaskMenu(page);
  await clickSettled(page, '#archive-toggle');
  await expect(page.locator('#archive-dialog')).toBeVisible();
  if (reason) {
    await page.locator('#archive-reason').fill(reason);
  }
  await clickSettled(page, '#archive-confirm');
  await expect(page.locator('#archive-dialog')).toBeHidden();
  await expect(page.locator('.task-page [role="status"]')).toContainText('Task archived.');
}

// "Unarchive this task" from the menu, which acts at once.
export async function unarchiveTask(page: Page) {
  await openTaskMenu(page);
  await clickSettled(page, '#archive-toggle');
  await expect(page.locator('.task-page [role="status"]')).toContainText('Task unarchived.');
}

// The assignee picker's "Add a person…": types the name and presses the
// match. Display names are usernames in every e2e fixture account.
export async function addAssignee(page: Page, name: string, picker = '#task-editor-assignees') {
  await page.locator(`${picker}-search`).fill(name);
  const match = page.locator(`${picker}-matches`).getByRole('button', { name: `Add ${name}`, exact: true });
  await clickSettled(page, match);
  await expect(page.locator(`${picker}-chips`)).toContainText(name);
}
