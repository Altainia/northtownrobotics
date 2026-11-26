import { expect, type Page } from '@playwright/test';

import { gotoSettled } from './wt-helpers';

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
