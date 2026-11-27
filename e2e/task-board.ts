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
