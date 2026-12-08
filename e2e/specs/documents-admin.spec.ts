import { test, expect, type Browser, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  documentsTabAdminClaimLinkFile,
  documentsTabAdminCredentials,
  documentsTabAdminStateFile,
} from '../playwright.config';
import { CLAIM_LINK, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { removeSeededDocument, seedDocument, pdfBytes, type SeededDocument } from '../document-fixtures';
import { freshMembers, newContext } from '../fresh-member';
import { clickSettled, gotoSettled, submitForm } from '../wt-helpers';

// The Site admin Documents tab (spec 2026-12-07-team-documents-design.md, "The
// Site admin tab"): a coach adds headings, reorders them, renames one and
// deletes the empty ones, with scripts (popups) and without (pages); a heading
// with a document under it is not deleted; and the tab is the ordinary 404 for
// a drafter. Headings are this file's own ("E2E tab …") and gone at the end.

test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-documents-tab-secret';
const members = freshMembers({
  prefix: 'e2e-doctab-',
  adminStateFile: documentsTabAdminStateFile,
  password: PASSWORD,
});

let coach: { username: string; password: string } | undefined;
let drafter: { username: string; password: string } | undefined;
let full: SeededDocument | undefined;

async function signIn(page: Page, who: { username: string; password: string }) {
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

async function signedIn(browser: Browser, who: { username: string; password: string }, javaScriptEnabled = true) {
  const context = await newContext(browser, javaScriptEnabled);
  const page = await context.newPage();
  await signIn(page, who);
  return { context, page };
}

// The ids of the headings drawn, in order.
async function headingOrder(page: Page): Promise<string[]> {
  return page
    .locator('#documents-admin-list > section')
    .evaluateAll((sections) => sections.map((s) => s.id.replace('documents-heading-', '')));
}

async function headingIdNamed(page: Page, title: string): Promise<string> {
  const heading = page.locator('#documents-admin-list h2', { hasText: title });
  await expect(heading).toHaveCount(1);
  return ((await heading.getAttribute('id')) ?? '').replace('documents-heading-name-', '');
}

test('the documents tab admin claims the account; a coach and a drafter are made', async ({ browser }) => {
  test.setTimeout(180_000);
  const context = await browser.newContext();
  try {
    const page = await context.newPage();
    const claim = readFileSync(documentsTabAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, documentsTabAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, documentsTabAdminCredentials);
    await context.storageState({ path: documentsTabAdminStateFile });
  } finally {
    await context.close();
  }
  coach = await members.create(browser, 'coach', 'Coach');
  drafter = await members.create(browser, 'drafter');
  const admin = await members.adminPage(browser);
  try {
    const id = await openManagePage(admin.page, drafter.username);
    await clickSettled(admin.page, `#content-drafter-${id}`);
    await expect(manageStatus(admin.page)).toContainText('can now draft site content.');
  } finally {
    await admin.context.close();
  }
  full = seedDocument({
    heading: `E2E tab full ${Date.now().toString(36)}`,
    title: 'E2E tab document',
    roles: ['coach'],
    bytes: pdfBytes('documents-admin.spec'),
  });
});

test('with scripts, a coach adds two headings, reorders them, renames one and deletes the empty ones', async ({
  browser,
}) => {
  test.setTimeout(120_000);
  const { context, page } = await signedIn(browser, coach!);
  try {
    const stamp = Date.now().toString(36);
    const first = `E2E tab first ${stamp}`;
    const second = `E2E tab second ${stamp}`;
    await gotoSettled(page, '/admin/documents');
    await expect(page.locator('h1')).toHaveText('Documents');
    await expect(page.locator('nav[aria-label="Admin sections"] a[aria-current="page"] .admin-tab-label')).toHaveText(
      'Documents',
    );

    for (const title of [first, second]) {
      await clickSettled(page, '#documents-add-heading');
      const dialog = page.locator('dialog#documents-heading-dialog[open]');
      await expect(dialog).toBeVisible();
      await page.locator('#documents-heading-title').fill(title);
      await clickSettled(page, '#documents-heading-save');
      await expect(dialog).toHaveCount(0);
      await expect(page.locator('#documents-admin-live')).toContainText(`Added the heading ${title}.`);
    }
    const firstId = await headingIdNamed(page, first);
    const secondId = await headingIdNamed(page, second);
    const before = await headingOrder(page);
    expect(before.indexOf(firstId)).toBe(before.indexOf(secondId) - 1);

    // The second up past the first, and the focus stays on the moved heading.
    await clickSettled(page, `#documents-heading-up-${secondId}`);
    await expect
      .poll(async () => {
        const after = await headingOrder(page);
        return after.indexOf(secondId) === after.indexOf(firstId) - 1;
      })
      .toBe(true);
    await expect(page.locator(':focus')).toHaveAttribute('id', new RegExp(`^documents-heading-(up|down)-${secondId}$`));

    // Rename the first.
    const renamed = `E2E tab renamed ${stamp}`;
    await clickSettled(page, `#documents-heading-rename-${firstId}`);
    await expect(page.locator('#documents-heading-title')).toHaveValue(first);
    await page.locator('#documents-heading-title').fill(renamed);
    await clickSettled(page, '#documents-heading-save');
    await expect(page.locator(`#documents-heading-name-${firstId}`)).toHaveText(renamed);

    // A heading with a document under it is not deleted, and nothing asks.
    await clickSettled(page, `#documents-heading-delete-${full!.headingId}`);
    await expect(page.locator('#documents-admin-summary')).toHaveText('Move or delete its documents first.');
    await expect(page.locator('dialog#documents-confirm[open]')).toHaveCount(0);

    // The empty ones go, behind their question.
    for (const id of [secondId, firstId]) {
      await clickSettled(page, `#documents-heading-delete-${id}`);
      await expect(page.locator('dialog#documents-confirm[open]')).toBeVisible();
      await clickSettled(page, '#documents-delete-heading-action');
      await expect(page.locator(`#documents-heading-${id}`)).toHaveCount(0);
    }
  } finally {
    await context.close();
  }
});

test('without scripts, the same on pages of their own', async ({ browser }) => {
  test.setTimeout(120_000);
  const { context, page } = await signedIn(browser, coach!, false);
  try {
    const stamp = Date.now().toString(36);
    const first = `E2E tab plain one ${stamp}`;
    const second = `E2E tab plain two ${stamp}`;
    for (const title of [first, second]) {
      await gotoSettled(page, '/admin/documents');
      await page.locator('#documents-add-heading').click();
      await expect(page).toHaveURL(/\/admin\/documents\/headings\/new$/);
      await submitForm(page, [['#documents-heading-title', title]], '#documents-heading-save');
      await expect(page).toHaveURL(/\/admin\/documents$/);
    }
    const firstId = await headingIdNamed(page, first);
    const secondId = await headingIdNamed(page, second);

    await submitForm(page, [], `#documents-heading-down-${firstId}`);
    await expect
      .poll(async () => {
        const after = await headingOrder(page);
        return after.indexOf(secondId) === after.indexOf(firstId) - 1;
      })
      .toBe(true);

    const renamed = `E2E tab plain renamed ${stamp}`;
    await page.locator(`#documents-heading-rename-${firstId}`).click();
    await expect(page).toHaveURL(new RegExp(`/admin/documents/headings/${firstId}$`));
    await submitForm(page, [['#documents-heading-title', renamed]], '#documents-heading-save');
    await expect(page.locator(`#documents-heading-name-${firstId}`)).toHaveText(renamed);

    for (const id of [firstId, secondId]) {
      await page.locator(`#documents-heading-delete-${id}`).click();
      await expect(page).toHaveURL(new RegExp(`/admin/documents/headings/${id}/delete$`));
      await submitForm(page, [], '#documents-delete-heading-action');
      await expect(page).toHaveURL(/\/admin\/documents$/);
      await expect(page.locator(`#documents-heading-${id}`)).toHaveCount(0);
    }
  } finally {
    await context.close();
  }
});

test('the tab and every page under it is the ordinary 404 for a drafter, and not in their tab bar', async ({
  browser,
}) => {
  const { context, page } = await signedIn(browser, drafter!);
  try {
    await gotoSettled(page, '/admin/pages');
    await expect(page.locator('#admin-nav-content .admin-tab-label')).not.toContainText(['Documents']);
    for (const address of [
      '/admin/documents',
      '/admin/documents/headings/new',
      `/admin/documents/headings/${full!.headingId}`,
      `/admin/documents/${full!.id}/delete`,
    ]) {
      const response = await page.goto(address);
      expect(response?.status(), address).toBe(404);
      await expect(page.locator('main h1')).toHaveText('Page not found');
    }
  } finally {
    await context.close();
  }
});

test.afterAll(async ({ browser }) => {
  test.setTimeout(30_000 + members.count() * 8_000);
  removeSeededDocument(full);
  await members.deleteAll(browser);
});
