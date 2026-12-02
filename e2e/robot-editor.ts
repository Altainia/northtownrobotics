import { expect, type Page } from '@playwright/test';

import { clickSettled, gotoSettled, waitForDomQuiet } from './wt-helpers';

// A SEEDED robot's editor, for a test that only needs some robot to open.
//
// The LAST robot on /admin/robots, never the first: the list is newest year
// first, and admin.spec.ts creates robots (this year's, so listed first) and
// deletes them again while other workers run. Opening the first link raced
// that delete: the editor vanished before its controls could be pressed, and
// the failure's worker restart re-provisioned e2e/.media under every other
// media test in flight. Shared so that no spec writes `.first()` here again.
export async function openSeededRobotEditor(page: Page) {
  await gotoSettled(page, '/admin/robots');
  const href = await page.locator('main a[href*="/admin/robots/"]').last().getAttribute('href');
  expect(href, 'no robot editor link on /admin/robots').toBeTruthy();
  await gotoSettled(page, new URL(href!, page.url()).pathname);
}

// The robot editor's Publish… (Save & publish… while something is typed) and
// its confirmation's Publish, as the coach `page` is signed in as, scripted:
// what is typed goes into the draft first, then the draft goes live.
export async function publishRobot(page: Page) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await clickSettled(page, '#publish-robot');
  await expect(page.locator('dialog#editor-dialog[open] #publish-confirm')).toBeVisible();
  await clickSettled(page, '#publish-confirm');
  await expect(page.locator('#robot-editor-live')).toContainText('Published.');
}

// Deletes the robot whose editor is at `path`, through its Delete robot… and
// the confirmation, when it is there.
export async function deleteRobotAt(page: Page, path: string) {
  await gotoSettled(page, path);
  if ((await page.locator('#delete-robot').count()) === 0) return;
  await clickSettled(page, '#delete-robot');
  await clickSettled(page, '#delete-robot-confirm');
  await page.waitForURL(/\/admin\/robots(\?|$)/);
  await waitForDomQuiet(page);
}
