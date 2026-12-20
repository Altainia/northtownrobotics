import { expect, type Page } from '@playwright/test';

import { clickSettled, waitForDomQuiet } from './wt-helpers';
import { expectToastContaining } from './toasts';

// "+ New task" (or a column's "+ Add to <column>"), pressed: the New task
// popup, open with its title field. Since the layout overhaul the board has
// no form at its top; this popup is its only create control with JavaScript.
export async function openNewTaskPopup(page: Page, opener = '#board-new-task') {
  await clickSettled(page, opener);
  await expect(page.locator('#board-dialog')).toBeVisible();
  await expect(page.locator('#task-title')).toBeVisible();
  // The popup puts the focus in Title with Wt's setFocus, which runs on a
  // timer after the response: until it has, a field the test focuses and
  // types into can have the focus taken back to Title mid-typing.
  await expect(page.locator('#task-title')).toBeFocused();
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
  await expectToastContaining(page, 'Task archived.');
}

// "Unarchive this task" from the menu, which acts at once.
export async function unarchiveTask(page: Page) {
  await openTaskMenu(page);
  await clickSettled(page, '#archive-toggle');
  await expectToastContaining(page, 'Task unarchived.');
}

// The assignee picker's "Add a person…": types the name and presses the
// match. Display names are usernames in every e2e fixture account.
//
// Typed only once the page is quiet, and typed again if the name does not
// stay long enough for its match to appear: under a full run's load, a late
// update from opening the New task popup replaced the field just after the
// name went in, the field came back empty, no match ever showed, and the
// timeline's setup failed (2 full runs in 5). A person cannot type that soon
// after a popup appears; the helper could.
//
// Scrolled into view first, because `fill` does not scroll its field into
// view in WebKit (in Chromium it seems to: inferred, not measured): on the
// task page the field stayed below the fold and assignee_picker.js hid its
// matches, as it does for a field out of sight. Real key presses did scroll in
// Playwright's WebKit (not iOS Safari with an on-screen keyboard): Tab focus
// brought the field into view, and typing into a focused field scrolled away
// brought it back. So this is the helper's gap, not a person's
// (docs/known-issues.md, "Popups in WebKit and Firefox").
export async function addAssignee(page: Page, name: string, picker = '#task-editor-assignees') {
  const search = page.locator(`${picker}-search`);
  const match = page.locator(`${picker}-matches`).getByRole('button', { name: `Add ${name}`, exact: true });
  await expect(async () => {
    await waitForDomQuiet(page);
    await search.scrollIntoViewIfNeeded();
    await search.fill(name);
    await expect(match).toBeVisible({ timeout: 3_000 });
  }).toPass({ timeout: 20_000 });
  await clickSettled(page, match);
  await expect(page.locator(`${picker}-chips`)).toContainText(name);
}

// A chip's "Remove <name>", in the picker whose DOM id prefix is `picker`.
export async function removeAssignee(page: Page, name: string, picker = '#task-editor-assignees') {
  const chips = page.locator(`${picker}-chips`);
  await clickSettled(page, chips.getByRole('button', { name: `Remove ${name}`, exact: true }));
  await expect(chips).not.toContainText(name);
}
