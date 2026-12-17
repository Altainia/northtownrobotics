import { test, expect, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  checklistsAdminClaimLinkFile,
  checklistsAdminCredentials,
  checklistsCoachCredentials,
  checklistsCoachStateFile,
} from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { createAccount } from '../accounts';
import { openNewTaskPopup } from '../task-board';
import { gotoSettled, submitForm } from '../wt-helpers';
import { expectToast } from '../toasts';

// A task's checklists (spec 2026-12-17-checklists-copy-search-design.md, Part
// 1): the panel under the description on the task page and in the quick look.
// The tests that drive it arrive with "+ Add checklist" (plan, Task 4); this
// file holds the accounts they run as and the task they start from.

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
