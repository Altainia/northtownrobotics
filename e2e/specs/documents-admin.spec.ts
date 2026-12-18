import { test, expect, type Browser, type Locator, type Page } from '@playwright/test';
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
import { expectToast, expectToastContaining, toast } from '../toasts';

// The Site admin Documents tab (spec 2026-12-07-team-documents-design.md, "The
// Site admin tab"): a coach adds headings, reorders them, renames one and
// deletes the empty ones, with scripts (popups) and without (pages); a heading
// with a document under it is not deleted; and the tab is the ordinary 404 for
// a drafter. Then documents: a coach uploads a PDF for Parents only, a parent
// downloads it and a student cannot, the coach adds Students and the student
// can, and once the coach deletes it the parent's link is the 404, with scripts
// and without. Headings are this file's own ("E2E tab …") and gone at the end.

test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-documents-tab-secret';
const members = freshMembers({
  prefix: 'e2e-doctab-',
  adminStateFile: documentsTabAdminStateFile,
  password: PASSWORD,
});

let coach: { username: string; password: string } | undefined;
// A second coach: the first signs in ten times an hour at most, and is spent by the tests above.
let formCoach: { username: string; password: string } | undefined;
let drafter: { username: string; password: string } | undefined;
// The drag tests' coach: each sign-in counts against the first coach's hour.
let dragCoach: { username: string; password: string } | undefined;
// The heading fold and drag test's coach, for the same reason.
let headingsCoach: { username: string; password: string } | undefined;
// The layout tests' coach (tooltips, a long title's row), for the same reason.
let layoutCoach: { username: string; password: string } | undefined;
// The link tests' coach (links as team documents), for the same reason.
let linkCoach: { username: string; password: string } | undefined;
// The highlight tests' coach, for the same reason.
let highlightCoach: { username: string; password: string } | undefined;
let parent: { username: string; password: string } | undefined;
let student: { username: string; password: string } | undefined;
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
  formCoach = await members.create(browser, 'formcoach', 'Coach');
  dragCoach = await members.create(browser, 'dragcoach', 'Coach');
  headingsCoach = await members.create(browser, 'headcoach', 'Coach');
  layoutCoach = await members.create(browser, 'layoutcoach', 'Coach');
  highlightCoach = await members.create(browser, 'highcoach', 'Coach');
  linkCoach = await members.create(browser, 'linkcoach', 'Coach');
  drafter = await members.create(browser, 'drafter');
  parent = await members.create(browser, 'parent', 'Parent');
  student = await members.create(browser, 'student', 'Student');
  const admin = await members.adminPage(browser);
  try {
    const id = await openManagePage(admin.page, drafter.username);
    await clickSettled(admin.page, `#content-drafter-switch-${id}`);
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
      await expectToastContaining(page, `Added the heading ${title}.`);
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
    // On its Move up, unless it is now the first heading, where Move up is
    // gone and Move down takes the focus (documents_admin::refocus_after_move).
    const moved = await headingOrder(page);
    const expected = moved.indexOf(secondId) === 0 ? 'down' : 'up';
    await expect(page.locator(':focus')).toHaveAttribute('id', `documents-heading-${expected}-${secondId}`);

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

// The document's row id under a heading, once it is drawn there.
async function documentIdUnder(page: Page, headingId: string, title: string): Promise<string> {
  const row = page.locator(`#documents-heading-${headingId} tr[id^="documents-row-"]`, { hasText: title });
  await expect(row).toHaveCount(1);
  return ((await row.getAttribute('id')) ?? '').replace('documents-row-', '');
}

// What `who` gets at a document's address, as their own signed-in browser asks.
async function downloadAs(browser: Browser, who: { username: string; password: string }, id: string) {
  const { context, page } = await signedIn(browser, who);
  try {
    const response = await page.request.get(`/document/${id}`);
    return { status: response.status(), body: response.status() === 200 ? await response.body() : Buffer.alloc(0) };
  } finally {
    await context.close();
  }
}

for (const javaScriptEnabled of [true, false]) {
  const how = javaScriptEnabled ? 'with scripts' : 'without scripts';

  test(`${how}, a coach uploads a document for parents, opens it to students, then deletes it`, async ({
    browser,
  }) => {
    test.setTimeout(180_000);
    const stamp = Date.now().toString(36);
    const headingTitle = `E2E tab documents ${javaScriptEnabled ? 'scripted' : 'plain'} ${stamp}`;
    const title = `E2E tab permission slip ${stamp}`;
    const bytes = pdfBytes(`documents-admin.spec ${how} ${stamp}`);
    const { context, page } = await signedIn(browser, coach!, javaScriptEnabled);
    let headingId = '';
    try {
      // A heading to put it under.
      if (javaScriptEnabled) {
        await gotoSettled(page, '/admin/documents');
        await clickSettled(page, '#documents-add-heading');
        await page.locator('#documents-heading-title').fill(headingTitle);
        await clickSettled(page, '#documents-heading-save');
        await expect(page.locator('dialog#documents-heading-dialog[open]')).toHaveCount(0);
      } else {
        await gotoSettled(page, '/admin/documents/headings/new');
        await submitForm(page, [['#documents-heading-title', headingTitle]], '#documents-heading-save');
        await expect(page).toHaveURL(/\/admin\/documents$/);
      }
      headingId = await headingIdNamed(page, headingTitle);

      // Upload and save, one press: Parents only.
      if (javaScriptEnabled) {
        await clickSettled(page, `#documents-add-${headingId}`);
        await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
      } else {
        await page.locator(`#documents-add-${headingId}`).click();
        await expect(page).toHaveURL(new RegExp(`/admin/documents/new/${headingId}$`));
      }
      await expect(page.locator('#documents-heading-select')).toHaveValue(/.*/);
      await expect(page.locator('#documents-heading-select option:checked')).toHaveText(headingTitle);
      await expect(page.locator('#documents-upload-note')).toHaveText(
        'Files are shared exactly as uploaded, including any location a camera saved in a photo.',
      );
      await page
        .locator('#documents-file-group input[type="file"]')
        .setInputFiles({ name: 'Permission slip.pdf', mimeType: 'application/pdf', buffer: bytes });
      await submitForm(
        page,
        [
          ['#documents-title', title],
          ['#documents-heading-select', { option: headingTitle }],
          ['#documents-role-parent', { checked: true }],
        ],
        '#documents-save',
      );
      if (javaScriptEnabled) {
        await expect(page.locator('dialog#documents-dialog[open]')).toHaveCount(0);
        await expectToast(page, `Added ${title}.`);
      } else {
        await expect(page).toHaveURL(/\/admin\/documents$/);
      }
      const id = await documentIdUnder(page, headingId, title);
      await expect(page.locator(`#documents-row-${id}`)).toContainText('Parents');

      // A parent downloads it, byte for byte, from /documents.
      {
        const viewer = await signedIn(browser, parent!, javaScriptEnabled);
        try {
          await gotoSettled(viewer.page, '/documents');
          const link = viewer.page.locator(`#document-link-${id}`);
          await expect(link).toHaveText(title);
          const response = await viewer.page.request.get(`/document/${id}`);
          expect(response.status()).toBe(200);
          expect((await response.body()).equals(bytes)).toBe(true);
          expect(response.headers()['content-disposition']).toContain('attachment');
        } finally {
          await viewer.context.close();
        }
      }
      // A student does not see it, and its address is the 404.
      {
        const viewer = await signedIn(browser, student!, javaScriptEnabled);
        try {
          await gotoSettled(viewer.page, '/documents');
          await expect(viewer.page.locator(`#document-link-${id}`)).toHaveCount(0);
          expect((await viewer.page.request.get(`/document/${id}`)).status()).toBe(404);
        } finally {
          await viewer.context.close();
        }
      }

      // The coach adds Students.
      if (javaScriptEnabled) {
        await clickSettled(page, `#documents-edit-${id}`);
        await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
        await expect(page.locator('#documents-file-group')).toHaveCount(0);
        await expect(page.locator('#documents-title')).toHaveValue(title);
        await submitForm(page, [['#documents-role-student', { checked: true }]], '#documents-save');
        await expect(page.locator('dialog#documents-dialog[open]')).toHaveCount(0);
        await expectToast(page, `Saved ${title}.`);
      } else {
        await page.locator(`#documents-edit-${id}`).click();
        await expect(page).toHaveURL(new RegExp(`/admin/documents/${id}$`));
        await expect(page.locator('#documents-file-group')).toHaveCount(0);
        await submitForm(page, [['#documents-role-student', { checked: true }]], '#documents-save');
        await expect(page).toHaveURL(/\/admin\/documents$/);
      }
      await expect(page.locator(`#documents-row-${id}`)).toContainText('Students');
      const asStudent = await downloadAs(browser, student!, id);
      expect(asStudent.status).toBe(200);
      expect(asStudent.body.equals(bytes)).toBe(true);

      // Deleted: the parent's link is now the 404.
      if (javaScriptEnabled) {
        await clickSettled(page, `#documents-delete-${id}`);
        await expect(page.locator('dialog#documents-confirm[open]')).toBeVisible();
        await clickSettled(page, '#documents-delete-document-action');
      } else {
        await page.locator(`#documents-delete-${id}`).click();
        await expect(page).toHaveURL(new RegExp(`/admin/documents/${id}/delete$`));
        await submitForm(page, [], '#documents-delete-document-action');
        await expect(page).toHaveURL(/\/admin\/documents$/);
      }
      await expect(page.locator(`#documents-row-${id}`)).toHaveCount(0);
      expect((await downloadAs(browser, parent!, id)).status).toBe(404);
    } finally {
      await context.close();
    }

    // The heading goes too.
    const cleanup = await signedIn(browser, coach!);
    try {
      await gotoSettled(cleanup.page, '/admin/documents');
      await clickSettled(cleanup.page, `#documents-heading-delete-${headingId}`);
      await clickSettled(cleanup.page, '#documents-delete-heading-action');
      await expect(cleanup.page.locator(`#documents-heading-${headingId}`)).toHaveCount(0);
    } finally {
      await cleanup.context.close();
    }
  });
}

// Links as team documents (spec 2026-12-17-document-links-design.md): the
// add form's A file / A link, the address completed and edited, and a link's
// delete, which removes only its row.
for (const javaScriptEnabled of [true, false]) {
  const how = javaScriptEnabled ? 'with scripts' : 'without scripts';

  test(`${how}, a coach adds a link for parents, edits its address, and deletes it`, async ({ browser }) => {
    test.setTimeout(180_000);
    const stamp = Date.now().toString(36);
    const headingTitle = `E2E tab links ${javaScriptEnabled ? 'scripted' : 'plain'} ${stamp}`;
    const title = `E2E tab FRC page ${stamp}`;
    const { context, page } = await signedIn(browser, linkCoach!, javaScriptEnabled);
    let headingId = '';
    try {
      if (javaScriptEnabled) {
        await gotoSettled(page, '/admin/documents');
        await clickSettled(page, '#documents-add-heading');
        await page.locator('#documents-heading-title').fill(headingTitle);
        await clickSettled(page, '#documents-heading-save');
        await expect(page.locator('dialog#documents-heading-dialog[open]')).toHaveCount(0);
      } else {
        await gotoSettled(page, '/admin/documents/headings/new');
        await submitForm(page, [['#documents-heading-title', headingTitle]], '#documents-heading-save');
        await expect(page).toHaveURL(/\/admin\/documents$/);
      }
      headingId = await headingIdNamed(page, headingTitle);

      // The choice: A file at first. With scripts only the chosen part shows;
      // without, both do and the chosen one is read.
      if (javaScriptEnabled) {
        await clickSettled(page, `#documents-add-${headingId}`);
        await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
      } else {
        await page.locator(`#documents-add-${headingId}`).click();
        await expect(page).toHaveURL(new RegExp(`/admin/documents/new/${headingId}$`));
      }
      await expect(page.locator('#documents-source-file')).toBeChecked();
      if (javaScriptEnabled) {
        // A file and A link sit in one row at a phone's and a desktop's width.
        const original = page.viewportSize();
        for (const width of [390, 1280]) {
          await page.setViewportSize({ width, height: 900 });
          const fileBox = (await page.locator('#documents-source-file').boundingBox())!;
          const linkBox = (await page.locator('#documents-source-link').boundingBox())!;
          expect(fileBox.y).toBe(linkBox.y);
        }
        if (original) await page.setViewportSize(original);
      }
      await expect(page.locator('#documents-file-group')).toBeVisible();
      if (javaScriptEnabled) {
        await expect(page.locator('#documents-url')).toBeHidden();
        await page.locator('#documents-source-link').check();
        await expect(page.locator('#documents-url')).toBeVisible();
        await expect(page.locator('#documents-file-group')).toBeHidden();
      } else {
        await expect(page.locator('#documents-url')).toBeVisible();
      }
      await expect(page.locator('#documents-url-note')).toHaveText(
        'Who can open it only hides this link on Documents. Anyone with the address can still open the page.',
      );
      await submitForm(
        page,
        [
          ['#documents-source-link', { checked: true }],
          ['#documents-url', 'firstinspires.org/robotics/frc'],
          ['#documents-title', title],
          ['#documents-role-parent', { checked: true }],
        ],
        '#documents-save',
      );
      if (javaScriptEnabled) {
        await expect(page.locator('dialog#documents-dialog[open]')).toHaveCount(0);
        await expectToast(page, `Added ${title}.`);
      } else {
        await expect(page).toHaveURL(/\/admin\/documents$/);
      }
      const id = await documentIdUnder(page, headingId, title);
      const row = page.locator(`#documents-row-${id}`);
      await expect(row).toContainText('Link, firstinspires.org');
      await expect(row).toContainText('Parents');
      // Its address is the ordinary 404, a coach's included.
      expect((await page.request.get(`/document/${id}`)).status()).toBe(404);

      // Edit: the stored address, and no choice or file.
      if (javaScriptEnabled) {
        await clickSettled(page, `#documents-edit-${id}`);
        await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
      } else {
        await page.locator(`#documents-edit-${id}`).click();
        await expect(page).toHaveURL(new RegExp(`/admin/documents/${id}$`));
      }
      await expect(page.locator('#documents-url')).toHaveValue('https://firstinspires.org/robotics/frc');
      await expect(page.locator('#documents-source')).toHaveCount(0);
      await expect(page.locator('#documents-file-group')).toHaveCount(0);
      await submitForm(page, [['#documents-url', 'https://www.firstinspires.org']], '#documents-save');
      if (javaScriptEnabled) {
        await expect(page.locator('dialog#documents-dialog[open]')).toHaveCount(0);
        await expectToast(page, `Saved ${title}.`);
      } else {
        await expect(page).toHaveURL(/\/admin\/documents$/);
      }
      await expect(row).toContainText('Link, www.firstinspires.org');

      // Delete link: the row goes.
      if (javaScriptEnabled) {
        await clickSettled(page, `#documents-delete-${id}`);
        await expect(page.locator('dialog#documents-confirm[open]')).toBeVisible();
      } else {
        await page.locator(`#documents-delete-${id}`).click();
        await expect(page).toHaveURL(new RegExp(`/admin/documents/${id}/delete$`));
      }
      await expect(page.locator('#documents-delete-document-explanation')).toHaveText(
        'Members will no longer see this link. The page it points to is not changed.',
      );
      await expect(page.locator('#documents-delete-document-action')).toHaveText('Delete link');
      if (javaScriptEnabled) {
        await clickSettled(page, '#documents-delete-document-action');
      } else {
        await submitForm(page, [], '#documents-delete-document-action');
        await expect(page).toHaveURL(/\/admin\/documents$/);
      }
      await expect(page.locator(`#documents-row-${id}`)).toHaveCount(0);
    } finally {
      await context.close();
    }

    const cleanup = await signedIn(browser, linkCoach!);
    try {
      await gotoSettled(cleanup.page, '/admin/documents');
      await clickSettled(cleanup.page, `#documents-heading-delete-${headingId}`);
      await clickSettled(cleanup.page, '#documents-delete-heading-action');
      await expect(cleanup.page.locator(`#documents-heading-${headingId}`)).toHaveCount(0);
    } finally {
      await cleanup.context.close();
    }
  });
}

test('each heading has its own Add document, the one at the top is gone, and the form fills its width', async ({
  browser,
}) => {
  const { context, page } = await signedIn(browser, coach!);
  try {
    await gotoSettled(page, '/admin/documents');
    await expect(page.locator('#documents-add')).toHaveCount(0);
    await expect(page.locator(`#documents-heading-${full!.headingId} #documents-add-${full!.headingId}`)).toHaveText(
      /\+ Add document/,
    );
    await clickSettled(page, `#documents-add-${full!.headingId}`);
    await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
    await expect(page.locator('#documents-heading-select option:checked')).toHaveText(/E2E tab full/);

    // The note and the chosen file's name take the form's width.
    await page
      .locator('#documents-file-group input[type="file"]')
      .setInputFiles({ name: 'A-rather-long-file-name.pdf', mimeType: 'application/pdf', buffer: pdfBytes('width') });
    await expect(page.locator('#documents-file-preview .upload-preview-name')).toBeVisible();
    const form = (await page.locator('#documents-form').boundingBox())!;
    for (const selector of ['#documents-upload-note', '#documents-file-preview .upload-preview-name']) {
      const box = (await page.locator(selector).boundingBox())!;
      expect(Math.abs(box.width - form.width), selector).toBeLessThanOrEqual(4);
    }
  } finally {
    await context.close();
  }
});

test('/admin/documents/new/<id> is the ordinary 404 for a heading that is not there', async ({ browser }) => {
  const { context, page } = await signedIn(browser, coach!, false);
  try {
    for (const address of ['/admin/documents/new/99999999', '/admin/documents/new/x']) {
      const response = await page.goto(address);
      expect(response?.status(), address).toBe(404);
      await expect(page.locator('main h1')).toHaveText('Page not found');
    }
  } finally {
    await context.close();
  }
});

test('with scripts, a refused add says each sentence on its field and keeps the typing', async ({ browser }) => {
  test.setTimeout(90_000);
  const { context, page } = await signedIn(browser, coach!);
  try {
    await gotoSettled(page, '/admin/documents');
    await clickSettled(page, `#documents-add-${full!.headingId}`);
    await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
    await submitForm(page, [['#documents-title', 'E2E tab refused']], '#documents-save');
    await expect(page.locator('#documents-file-error')).toHaveText('Choose a file to upload.');
    await expect(page.locator('#documents-roles-error')).toHaveText('Choose at least one role.');
    await expect(page.locator('#documents-title')).toHaveValue('E2E tab refused');
    await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
  } finally {
    await context.close();
  }
});

// A refused add after the file has gone up: with scripts, Save starts the
// upload and the refusal is found once it arrives. Saving again must post the
// same file again and add exactly one document, holding those bytes (review
// I2: the reading of WFileUpload.C that says it does, as a test).
test('with scripts, an add refused for its roles after the upload saves once a role is ticked', async ({
  browser,
}) => {
  test.setTimeout(120_000);
  const stamp = Date.now().toString(36);
  const headingTitle = `E2E tab resave ${stamp}`;
  const title = `E2E tab resaved ${stamp}`;
  const bytes = pdfBytes(`documents-admin.spec resave ${stamp}`);
  const { context, page } = await signedIn(browser, coach!);
  let headingId = '';
  try {
    await gotoSettled(page, '/admin/documents');
    await clickSettled(page, '#documents-add-heading');
    await page.locator('#documents-heading-title').fill(headingTitle);
    await clickSettled(page, '#documents-heading-save');
    await expect(page.locator('dialog#documents-heading-dialog[open]')).toHaveCount(0);
    headingId = await headingIdNamed(page, headingTitle);

    await clickSettled(page, `#documents-add-${headingId}`);
    await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
    await page
      .locator('#documents-file-group input[type="file"]')
      .setInputFiles({ name: 'Resaved.pdf', mimeType: 'application/pdf', buffer: bytes });
    await submitForm(
      page,
      [
        ['#documents-title', title],
        ['#documents-heading-select', { option: headingTitle }],
      ],
      '#documents-save',
    );
    await expect(page.locator('#documents-roles-error')).toHaveText('Choose at least one role.');
    await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
    await expect(page.locator(`#documents-heading-${headingId} tr[id^="documents-row-"]`)).toHaveCount(0);

    await submitForm(page, [['#documents-role-parent', { checked: true }]], '#documents-save');
    await expect(page.locator('dialog#documents-dialog[open]')).toHaveCount(0);
    await expectToast(page, `Added ${title}.`);
    await expect(page.locator(`#documents-heading-${headingId} tr[id^="documents-row-"]`)).toHaveCount(1);
    const id = await documentIdUnder(page, headingId, title);
    const asParent = await downloadAs(browser, parent!, id);
    expect(asParent.status).toBe(200);
    expect(asParent.body.equals(bytes)).toBe(true);

    await clickSettled(page, `#documents-delete-${id}`);
    await clickSettled(page, '#documents-delete-document-action');
    await expect(page.locator(`#documents-row-${id}`)).toHaveCount(0);
    await clickSettled(page, `#documents-heading-delete-${headingId}`);
    await clickSettled(page, '#documents-delete-heading-action');
    await expect(page.locator(`#documents-heading-${headingId}`)).toHaveCount(0);
  } finally {
    await context.close();
  }
});

const ROLES = ['student', 'mentor', 'parent', 'coach', 'admin'];

test('with scripts, the Title follows the chosen file until one is typed', async ({ browser }) => {
  const { context, page } = await signedIn(browser, formCoach!);
  try {
    await gotoSettled(page, '/admin/documents');
    await clickSettled(page, `#documents-add-${full!.headingId}`);
    await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
    const file = page.locator('#documents-file-group input[type="file"]');
    const bytes = pdfBytes('title from file');

    await file.setInputFiles({ name: 'Permission slip.pdf', mimeType: 'application/pdf', buffer: bytes });
    await expect(page.locator('#documents-title')).toHaveValue('Permission slip');

    // Only the last extension goes, and a Title already there is left alone.
    await file.setInputFiles({ name: 'archive.tar.gz', mimeType: 'application/pdf', buffer: bytes });
    await expect(page.locator('#documents-title')).toHaveValue('Permission slip');
    await page.locator('#documents-title').fill('');
    await file.setInputFiles({ name: 'archive.tar.gz', mimeType: 'application/pdf', buffer: bytes });
    await expect(page.locator('#documents-title')).toHaveValue('archive.tar');
    await page.locator('#documents-title').fill('Typed first');
    await file.setInputFiles({ name: 'Other.pdf', mimeType: 'application/pdf', buffer: bytes });
    await expect(page.locator('#documents-title')).toHaveValue('Typed first');
  } finally {
    await context.close();
  }
});

// All and None (spec 2026-12-13-toasts-drag-batch-design.md, §5): a joined
// pair before the five, ticking and unticking them in the browser as typing.
test('with scripts, All ticks the five and None unticks them, as one joined pair, counted as a change', async ({
  browser,
}) => {
  const { context, page } = await signedIn(browser, formCoach!);
  try {
    await gotoSettled(page, '/admin/documents');
    await clickSettled(page, `#documents-edit-${full!.id}`);
    const dialog = page.locator('dialog#documents-dialog');
    await expect(dialog).toBeVisible();
    await expect(page.locator('#documents-role-everyone')).toHaveCount(0);

    const group = page.getByRole('group', { name: 'Select roles' });
    await expect(group).toBeVisible();
    const all = group.getByRole('button', { name: 'All', exact: true });
    const none = group.getByRole('button', { name: 'None', exact: true });
    await expect(all).toHaveId('documents-roles-first');
    await expect(none).toHaveId('documents-roles-second');

    // One group: the same size, side by side, touching.
    const a = (await all.boundingBox())!;
    const n = (await none.boundingBox())!;
    expect(Math.abs(a.width - n.width)).toBeLessThanOrEqual(1);
    expect(Math.abs(a.height - n.height)).toBeLessThanOrEqual(1);
    expect(Math.abs(a.y - n.y)).toBeLessThanOrEqual(1);
    expect(Math.abs(a.x + a.width - n.x)).toBeLessThanOrEqual(1);

    // The seeded document is for Coaches alone.
    await expect(page.locator('#documents-role-coach')).toBeChecked();
    await all.click();
    for (const role of ROLES) {
      await expect(page.locator(`#documents-role-${role}`)).toBeChecked();
    }
    await none.click();
    for (const role of ROLES) {
      await expect(page.locator(`#documents-role-${role}`)).not.toBeChecked();
    }

    // Coaches was ticked when the popup opened, so closing now asks.
    await page.locator('#documents-dialog-close').click();
    await expect(page.locator('#documents-dialog-confirm')).toBeVisible();
    await expect(page.locator('#documents-dialog-confirm-q')).toHaveText("Discard what you've entered?");
    await page.locator('#documents-dialog-keep').click();
    await expect(page.locator('#documents-dialog-confirm')).toBeHidden();
    await expect(page.locator('#documents-role-coach')).not.toBeChecked();

    // Coaches back by hand: nothing differs from the popup's opening, so
    // closing asks nothing.
    await page.locator('#documents-role-coach').check();
    await page.locator('#documents-dialog-close').click();
    await expect(dialog).toBeHidden();
    await expect(page.locator('#documents-dialog-confirm')).toBeHidden();
  } finally {
    await context.close();
  }
});

test('without scripts, there is no All or None, the five ticked save all five, and none ticked is refused', async ({
  browser,
}) => {
  test.setTimeout(90_000);
  const stamp = Date.now().toString(36);
  const title = `E2E tab all roles ${stamp}`;
  const { context, page } = await signedIn(browser, formCoach!, false);
  try {
    await gotoSettled(page, `/admin/documents/new/${full!.headingId}`);
    await expect(page.locator('#documents-roles-first')).toHaveCount(0);
    await expect(page.locator('#documents-roles-second')).toHaveCount(0);
    await expect(page.locator('#documents-role-everyone')).toHaveCount(0);
    await page
      .locator('#documents-file-group input[type="file"]')
      .setInputFiles({ name: 'All.pdf', mimeType: 'application/pdf', buffer: pdfBytes(`all ${stamp}`) });
    await submitForm(page, [['#documents-title', title]], '#documents-save');
    await expect(page.locator('#documents-roles-error')).toHaveText('Choose at least one role.');

    // A page posted without scripts comes back with an empty file control.
    await page
      .locator('#documents-file-group input[type="file"]')
      .setInputFiles({ name: 'All.pdf', mimeType: 'application/pdf', buffer: pdfBytes(`all ${stamp}`) });
    await submitForm(
      page,
      ROLES.map((role) => [`#documents-role-${role}`, { checked: true }] as [string, { checked: boolean }]),
      '#documents-save',
    );
    await expect(page).toHaveURL(/\/admin\/documents$/);
    const id = await documentIdUnder(page, String(full!.headingId), title);
    await expect(page.locator(`#documents-row-${id} .documents-role`)).toHaveCount(5);

    // Editing it without scripts: the five are drawn ticked, and unticking
    // Parent takes Parent off.
    await gotoSettled(page, `/admin/documents/${id}`);
    for (const role of ROLES) {
      await expect(page.locator(`#documents-role-${role}`)).toBeChecked();
    }
    await submitForm(page, [['#documents-role-parent', { checked: false }]], '#documents-save');
    await expect(page).toHaveURL(/\/admin\/documents$/);
    await expect(page.locator(`#documents-row-${id} .documents-role`)).toHaveCount(4);
    await expect(page.locator(`#documents-row-${id}`)).not.toContainText('Parents');
    await gotoSettled(page, `/admin/documents/${id}`);
    await expect(page.locator('#documents-role-parent')).not.toBeChecked();

    await gotoSettled(page, '/admin/documents');
    await page.locator(`#documents-delete-${id}`).click();
    await submitForm(page, [], '#documents-delete-document-action');
    await expect(page.locator(`#documents-row-${id}`)).toHaveCount(0);
  } finally {
    await context.close();
  }
});

// Documents by drag (spec 2026-12-13-toasts-drag-batch-design.md, §4): two
// headings of this test's own, seeded with a document each.

// The id of the heading drawn just above `headingId`.
async function headingAbove(page: Page, headingId: number): Promise<number> {
  const order = await headingOrder(page);
  const at = order.indexOf(String(headingId));
  expect(at, 'the heading is not the first').toBeGreaterThan(0);
  return Number(order[at - 1]);
}

// The ids of the documents drawn under a heading, in order.
async function documentsUnder(page: Page, headingId: number): Promise<string[]> {
  return page
    .locator(`#documents-heading-${headingId} tr[data-document-id]`)
    .evaluateAll((rows) => rows.map((r) => r.getAttribute('data-document-id') ?? ''));
}

// A mouse drag of `grip` to `to`, held over it for the bar, then let go.
async function mouseDrag(
  page: Page,
  grip: Locator,
  to: () => Promise<{ x: number; y: number }>,
  bar = 'body > .documents-drop-bar',
) {
  await grip.scrollIntoViewIfNeeded();
  const box = await grip.boundingBox();
  expect(box, 'no grip').toBeTruthy();
  await page.mouse.move(box!.x + box!.width / 2, box!.y + box!.height / 2);
  await page.mouse.down();
  await page.mouse.move(box!.x + box!.width / 2, box!.y + box!.height / 2 + 10, { steps: 3 });
  const target = await to();
  await page.mouse.move(target.x, target.y, { steps: 12 });
  await expect(page.locator(bar)).toBeVisible();
  await page.mouse.up();
}

// A point in the lower (or upper) part of `row`, where a drop lands after
// (or before) it.
function partOf(row: Locator, lower: boolean) {
  return async () => {
    const box = await row.boundingBox();
    expect(box, 'no row').toBeTruthy();
    return {
      x: box!.x + box!.width / 2,
      y: box!.y + box!.height * (lower ? 0.8 : 0.2),
    };
  };
}

// `act`, then its toast. Only the headings a drop touches are checked, and
// they are this test's own, so documents other specs seed meanwhile never
// make it stale.
async function moveAndSay(page: Page, act: () => Promise<void>, words: string) {
  await act();
  await expectToast(page, words);
}

test('with scripts, a document is dragged to another heading, within it, into an empty one, and moved by keyboard', async ({
  browser,
}) => {
  const stamp = Date.now().toString(36);
  const one = seedDocument({
    heading: `E2E tab drag one ${stamp}`,
    title: `E2E drag alpha ${stamp}`,
    roles: ['parent'],
    bytes: pdfBytes('drag one'),
  });
  const two = seedDocument({
    heading: `E2E tab drag two ${stamp}`,
    title: `E2E drag beta ${stamp}`,
    roles: ['parent'],
    bytes: pdfBytes('drag two'),
  });
  const alpha = `E2E drag alpha ${stamp}`;
  const beta = `E2E drag beta ${stamp}`;
  const headingOne = `E2E tab drag one ${stamp}`;
  const headingTwo = `E2E tab drag two ${stamp}`;
  const { context, page } = await signedIn(browser, dragCoach!);
  try {
    await gotoSettled(page, '/admin/documents');
    const grip = (doc: { id: number }) => page.locator(`#documents-grip-${doc.id}`);
    await expect(grip(one)).toHaveAccessibleName(`Move ${alpha}`);
    await expect(page.locator(`#documents-up-${one.id}`)).toHaveAccessibleName(`Move ${alpha} up`);
    await expect(page.locator(`#documents-down-${one.id}`)).toHaveAccessibleName(`Move ${alpha} down`);

    // Alpha to another heading, after Beta.
    await moveAndSay(
      page,
      () => mouseDrag(page, grip(one), partOf(page.locator(`#documents-row-${two.id}`), true)),
      `Moved ${alpha} to position 2 of 2 under ${headingTwo}.`,
    );
    expect(await documentsUnder(page, two.headingId)).toEqual([String(two.id), String(one.id)]);
    await expect(grip(one)).toBeFocused();

    // Within it, before Beta, from the keyboard: Space lifts, Up moves, Enter drops.
    await moveAndSay(
      page,
      async () => {
        await grip(one).focus();
        await page.keyboard.press('Space');
        await expect(page.locator(`#documents-row-${one.id}.is-drag-origin`)).toBeVisible();
        await expect(page.locator('#drag-status')).toContainText(`Lifted ${alpha}.`);
        await page.keyboard.press('ArrowUp');
        await expect(page.locator('#drag-status')).toHaveText(`Position 1 of 2 in ${headingTwo}.`);
        await page.keyboard.press('Enter');
      },
      `Moved ${alpha} to position 1 of 2 under ${headingTwo}.`,
    );
    expect(await documentsUnder(page, two.headingId)).toEqual([String(one.id), String(two.id)]);
    await expect(grip(one)).toBeFocused();

    // Escape puts it back and sends nothing.
    await page.keyboard.press('Space');
    await page.keyboard.press('ArrowDown');
    await expect(page.locator('body > .documents-drop-bar')).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(page.locator('body > .documents-drop-bar')).toHaveCount(0);
    await expect(page.locator('#drag-status')).toHaveText(`${alpha} put back.`);
    expect(await documentsUnder(page, two.headingId)).toEqual([String(one.id), String(two.id)]);

    // A document dropped into an empty heading: the first is empty now, and
    // its line is the drop zone.
    const zone = page.locator(`#documents-heading-empty-${one.headingId}`);
    await expect(zone).toBeVisible();
    await moveAndSay(
      page,
      () =>
        mouseDrag(page, grip(two), async () => {
          const box = await zone.boundingBox();
          expect(box, 'no zone').toBeTruthy();
          return { x: box!.x + box!.width / 2, y: box!.y + box!.height / 2 };
        }),
      `Moved ${beta} to position 1 of 1 under ${headingOne}.`,
    );
    expect(await documentsUnder(page, one.headingId)).toEqual([String(two.id)]);

    // Move up from the top of a heading: the end of the heading drawn above
    // it (another spec may have seeded one between this test's two).
    const above = await headingAbove(page, two.headingId);
    await moveAndSay(page, () => clickSettled(page, `#documents-up-${one.id}`), `Moved ${alpha} up.`);
    expect((await documentsUnder(page, above)).at(-1)).toBe(String(one.id));
    // And Move down from the bottom: the start of the heading below.
    await moveAndSay(page, () => clickSettled(page, `#documents-down-${one.id}`), `Moved ${alpha} down.`);
    expect(await documentsUnder(page, two.headingId)).toEqual([String(one.id)]);
  } finally {
    await context.close();
    removeSeededDocument(one);
    removeSeededDocument(two);
  }
});

test('with scripts, a link is dragged to another heading like a file', async ({ browser }) => {
  const stamp = Date.now().toString(36);
  const link = seedDocument({
    heading: `E2E tab link drag one ${stamp}`,
    title: `E2E link drag manual ${stamp}`,
    roles: ['parent'],
    bytes: Buffer.alloc(0),
    url: 'https://frc-manual.firstinspires.org/2027/manual.pdf',
  });
  const file = seedDocument({
    heading: `E2E tab link drag two ${stamp}`,
    title: `E2E link drag file ${stamp}`,
    roles: ['parent'],
    bytes: pdfBytes('link drag two'),
  });
  const title = `E2E link drag manual ${stamp}`;
  const { context, page } = await signedIn(browser, linkCoach!);
  try {
    await gotoSettled(page, '/admin/documents');
    await expect(page.locator(`#documents-row-${link.id}`)).toContainText('Link, frc-manual.firstinspires.org');
    await moveAndSay(
      page,
      () =>
        mouseDrag(
          page,
          page.locator(`#documents-grip-${link.id}`),
          partOf(page.locator(`#documents-row-${file.id}`), true),
        ),
      `Moved ${title} to position 2 of 2 under E2E tab link drag two ${stamp}.`,
    );
    await gotoSettled(page, '/admin/documents');
    expect(await documentsUnder(page, file.headingId)).toEqual([String(file.id), String(link.id)]);
  } finally {
    await context.close();
    removeSeededDocument(link);
    removeSeededDocument(file);
  }
});

// Headings that fold and drag (spec 2026-12-15-sponsors-drag-document-headings-design.md,
// Part 2): three headings of this test's own, seeded with a document each.
test('with scripts, headings fold, keep their fold across a document move, and drag and keyboard-move with their documents', async ({
  browser,
}) => {
  test.setTimeout(90_000);
  const stamp = Date.now().toString(36);
  const seeded = ['one', 'two', 'three'].map((n) =>
    seedDocument({
      heading: `E2E tab fold ${n} ${stamp}`,
      title: `E2E fold doc ${n} ${stamp}`,
      roles: ['parent'],
      bytes: pdfBytes(`fold ${n}`),
    }),
  );
  const [one, two, three] = seeded;
  const headingThree = `E2E tab fold three ${stamp}`;
  const { context, page } = await signedIn(browser, headingsCoach!);
  try {
    await gotoSettled(page, '/admin/documents');
    const fold = (h: { headingId: number }) => page.locator(`#documents-heading-fold-${h.headingId} > details`);
    const summary = (h: { headingId: number }) => fold(h).locator(':scope > summary');
    const headingGrip = (h: { headingId: number }) => page.locator(`#documents-heading-grip-${h.headingId}`);

    // All start open, each summary its heading and how many documents it holds.
    for (const h of seeded) {
      await expect(fold(h)).toHaveJSProperty('open', true);
    }
    await expect(summary(one)).toContainText('E2E tab fold one');
    await expect(summary(one).locator('.visually-hidden')).toHaveText(', 1 document');
    await expect(headingGrip(three)).toHaveAccessibleName(`Move ${headingThree}`);

    // Folding hides the documents; the summary still names the heading.
    await summary(three).click();
    await expect(fold(three)).toHaveJSProperty('open', false);
    await expect(page.locator(`#documents-row-${three.id}`)).toBeHidden();

    // Rename… and the heading's Move buttons are beside the summary, not in
    // it: pressing Rename… opens its popup and folds nothing.
    await clickSettled(page, `#documents-heading-rename-${one.headingId}`);
    await expect(page.locator('dialog#documents-heading-dialog[open]')).toBeVisible();
    await expect(fold(one)).toHaveJSProperty('open', true);
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog#documents-heading-dialog[open]')).toHaveCount(0);
    await clickSettled(page, `#documents-heading-rename-${three.headingId}`);
    await expect(page.locator('dialog#documents-heading-dialog[open]')).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog#documents-heading-dialog[open]')).toHaveCount(0);
    await expect(fold(three)).toHaveJSProperty('open', false);
    await expect(fold(one)).toHaveJSProperty('open', true);

    // A document moved by its button redraws the list: the folded heading
    // stays folded, and the heading the document lands in is drawn open even
    // when it was folded.
    await summary(two).click();
    await expect(fold(two)).toHaveJSProperty('open', false);
    await clickSettled(page, `#documents-down-${one.id}`);
    await expectToastContaining(page, 'Moved E2E fold doc one');
    const landed = page.locator(`#documents-admin-list > section:has(#documents-row-${one.id})`);
    await expect(landed.locator(':scope > [data-documents-fold] > details')).toHaveJSProperty('open', true);
    await expect(fold(three)).toHaveJSProperty('open', false);

    // The folded heading dragged by its grip above the first: it takes its
    // document with it, stays folded, and its grip keeps the focus.
    await mouseDrag(
      page,
      headingGrip(three),
      async () => {
        const box = await page.locator(`#documents-heading-${one.headingId}`).boundingBox();
        expect(box, 'no heading').toBeTruthy();
        return { x: box!.x + box!.width / 2, y: box!.y + Math.min(10, box!.height * 0.2) };
      },
      'body > .documents-headings-drop-bar',
    );
    await expect
      .poll(async () => {
        const now = await headingOrder(page);
        return now.indexOf(String(three.headingId)) === now.indexOf(String(one.headingId)) - 1;
      })
      .toBe(true);
    // Its place and the count are the shared server's (other specs add
    // headings meanwhile), so only their shape is checked.
    const movedTo = new RegExp(`^Moved ${headingThree} to position \\d+ of \\d+\\.$`);
    await expectToast(page, movedTo);
    await expect(fold(three)).toHaveJSProperty('open', false);
    await expect(page.locator(`#documents-heading-${three.headingId} #documents-row-${three.id}`)).toHaveCount(1);
    await expect(headingGrip(three)).toBeFocused();

    // From the keyboard: Space lifts, Down moves it past the first, Enter drops.
    await page.keyboard.press('Space');
    await expect(page.locator(`#documents-heading-${three.headingId}.is-drag-origin`)).toBeVisible();
    await expect(page.locator('#drag-status')).toContainText(`Lifted ${headingThree}.`);
    await page.keyboard.press('ArrowDown');
    await expect(page.locator('#drag-status')).toContainText('in the headings.');
    await page.keyboard.press('Enter');
    // Placed just after the first, read after the drop; then its toast.
    await expect
      .poll(async () => {
        const now = await headingOrder(page);
        return now.indexOf(String(three.headingId)) === now.indexOf(String(one.headingId)) + 1;
      })
      .toBe(true);
    // The drag's toast may still show with the same shape: the newest is this one.
    await expect(toast(page, movedTo).last()).toBeVisible();
    await expect
      .poll(async () => ((await page.locator('#toasts-live').textContent()) ?? '').trim())
      .toMatch(movedTo);
    await expect(headingGrip(three)).toBeFocused();

    // A grip's Space and Escape fold nothing.
    await page.keyboard.press('Space');
    await page.keyboard.press('Escape');
    await expect(page.locator('#drag-status')).toHaveText(`${headingThree} put back.`);
    await expect(fold(three)).toHaveJSProperty('open', false);

    // A document is never dropped into a folded heading: lifted from the
    // heading below it, the keyboard passes over it.
    const docGrip = page.locator(`#documents-grip-${one.id}`);
    await docGrip.focus();
    await page.keyboard.press('Space');
    await expect(page.locator(`#documents-row-${one.id}.is-drag-origin`)).toBeVisible();
    for (let i = 0; i < 2; i += 1) {
      await page.keyboard.press('ArrowUp');
      await expect(page.locator('#drag-status')).toContainText('Position');
      await expect(page.locator('#drag-status')).not.toContainText(headingThree);
    }
    await page.keyboard.press('Escape');
    await expect(page.locator('#drag-status')).toHaveText(`E2E fold doc one ${stamp} put back.`);
  } finally {
    await context.close();
    for (const h of seeded) removeSeededDocument(h);
  }
});

test('without scripts, there is no grip, and Move up posts across a heading', async ({ browser }) => {
  const stamp = Date.now().toString(36);
  const one = seedDocument({
    heading: `E2E tab plain drag one ${stamp}`,
    title: `E2E plain alpha ${stamp}`,
    roles: ['parent'],
    bytes: pdfBytes('plain one'),
  });
  const two = seedDocument({
    heading: `E2E tab plain drag two ${stamp}`,
    title: `E2E plain beta ${stamp}`,
    roles: ['parent'],
    bytes: pdfBytes('plain two'),
  });
  const { context, page } = await signedIn(browser, dragCoach!, false);
  try {
    await gotoSettled(page, '/admin/documents');
    await expect(page.locator('[data-documents-grip]')).toHaveCount(0);
    const above = await headingAbove(page, two.headingId);
    await submitForm(page, [], `#documents-up-${two.id}`);
    await expect.poll(async () => (await documentsUnder(page, above)).at(-1)).toBe(String(two.id));
  } finally {
    await context.close();
    removeSeededDocument(one);
    removeSeededDocument(two);
  }
});

// How much of `target` is drawn, 0 to 1, after every clip on the way to the
// viewport (a scrolling box's included): an IntersectionObserver's ratio,
// which a bounding box, unclipped, cannot say.
async function drawnRatio(target: Locator): Promise<number> {
  return target.evaluate(
    (el) =>
      new Promise<number>((resolve) => {
        const observer = new IntersectionObserver((entries) => {
          observer.disconnect();
          resolve(entries[0].intersectionRatio);
        });
        observer.observe(el);
      }),
  );
}

// Hovers `control` and checks its tooltip is shown whole: inside the
// viewport, past an edge of the scroll region holding the control (so the
// region would clip it), and not clipped. Moves the mouse away after.
async function expectTooltipUnclipped(page: Page, control: Locator) {
  await control.scrollIntoViewIfNeeded();
  await page.evaluate(() => window.scrollBy(0, -200));
  await control.hover();
  const tip = control.locator('.icon-tooltip');
  await expect(tip).toBeVisible();
  const box = (await tip.boundingBox())!;
  const region = (await control.locator('xpath=ancestor::*[contains(@class, "scroll-region")][1]').boundingBox())!;
  const viewport = page.viewportSize()!;
  expect(box.x).toBeGreaterThanOrEqual(0);
  expect(box.x + box.width).toBeLessThanOrEqual(viewport.width);
  expect(box.y).toBeGreaterThanOrEqual(0);
  expect(box.y + box.height).toBeLessThanOrEqual(viewport.height);
  // Centred under its control, as the stylesheet alone places it, the
  // tooltip would cross an edge of the region (its first column's, or its
  // last row's): where the region clipped it.
  const own = (await control.boundingBox())!;
  const middle = own.x + own.width / 2;
  const wouldCross =
    middle - box.width / 2 < region.x ||
    middle + box.width / 2 > region.x + region.width ||
    own.y + own.height + box.height > region.y + region.height;
  expect(
    wouldCross,
    `${await control.getAttribute('id')}'s tooltip ${JSON.stringify(box)} fits in its region ${JSON.stringify(region)}`,
  ).toBe(true);
  expect(await drawnRatio(tip)).toBeGreaterThan(0.99);
  await page.mouse.move(0, 0);
}

test('with scripts, an icon control in a table that scrolls shows its whole tooltip: Documents and Pages', async ({
  browser,
}) => {
  const stamp = Date.now().toString(36);
  const title = `E2E tooltip document with a title long enough to wrap its tooltip ${stamp}`;
  const doc = seedDocument({
    heading: `E2E tab tooltip ${stamp}`,
    title,
    roles: ['parent'],
    bytes: pdfBytes('tooltip'),
  });
  const { context, page } = await signedIn(browser, layoutCoach!);
  try {
    await page.setViewportSize({ width: 1280, height: 900 });
    await gotoSettled(page, '/admin/documents');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    // Its heading's only row, so the region ends just under it.
    await expectTooltipUnclipped(page, page.locator(`#documents-grip-${doc.id}`));
    await expectTooltipUnclipped(page, page.locator(`#documents-up-${doc.id}`));

    await gotoSettled(page, '/admin/pages');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const last = page.locator('#pages-admin-list tr[data-page-id]').last();
    const id = (await last.getAttribute('data-page-id'))!;
    // The grip, in the first column: its tooltip, centred, runs past the region's left.
    await expectTooltipUnclipped(page, page.locator(`#pages-grip-${id}`));
  } finally {
    await context.close();
    removeSeededDocument(doc);
  }
});

// Each of a row's grip, title and Move up / Move down stack, measured from the
// row's top: one row's offsets are every row's, however long its title.
async function rowOffsets(page: Page, id: number) {
  const row = (await page.locator(`#documents-row-${id}`).boundingBox())!;
  const at = async (selector: string) => {
    const box = (await page.locator(selector).boundingBox())!;
    return { top: Math.round(box.y - row.y), right: Math.round(row.x + row.width - (box.x + box.width)) };
  };
  return {
    height: row.height,
    grip: (await at(`#documents-grip-${id}`)).top,
    title: (await at(`#documents-row-${id} .documents-admin-title`)).top,
    edit: (await at(`#documents-edit-${id}`)).top,
    stack: await at(`#documents-row-${id} .documents-move-stack`),
  };
}

for (const width of [390, 1280]) {
  test(`with scripts at ${width}px, a long title's row keeps its grip, title and Move arrows in line with a short one's`, async ({
    browser,
  }) => {
    const stamp = Date.now().toString(36);
    const short = seedDocument({
      heading: `E2E tab align short ${stamp}`,
      title: `E2E short ${stamp}`,
      roles: ['parent'],
      bytes: pdfBytes('align short'),
    });
    const long = seedDocument({
      heading: `E2E tab align long ${stamp}`,
      title: `E2E Programming Captain Description, a title long enough to wrap over several lines ${stamp}`,
      description: 'A description long enough to wrap, as the partner saw it.',
      roles: ['parent', 'student', 'mentor', 'coach', 'admin'],
      bytes: pdfBytes('align long'),
    });
    const { context, page } = await signedIn(browser, layoutCoach!);
    try {
      await page.setViewportSize({ width, height: 900 });
      await gotoSettled(page, '/admin/documents');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(page.locator(`#documents-grip-${long.id}`)).toBeVisible();
      await page.locator(`#documents-row-${long.id}`).scrollIntoViewIfNeeded();
      await page
        .locator(`#documents-row-${long.id}`)
        .evaluate((r) => r.closest('.scroll-region')!.scrollBy(10000, 0));
      const a = await rowOffsets(page, short.id);
      const b = await rowOffsets(page, long.id);
      expect(b.height, 'the long title wraps').toBeGreaterThan(a.height + 10);
      // Top alignment: everything starts the same distance from its row's top.
      expect(b.grip).toBe(a.grip);
      expect(b.title).toBe(a.title);
      expect(b.edit).toBe(a.edit);
      expect(b.stack.top).toBe(a.stack.top);
      // The arrows beside Edit and Delete, at the row's right, never wrapped under them.
      expect(b.stack.right).toBe(a.stack.right);
      // Edit's middle the arrows' middle, on one line.
      const stackBox = (await page.locator(`#documents-row-${long.id} .documents-move-stack`).boundingBox())!;
      const editBox = (await page.locator(`#documents-edit-${long.id}`).boundingBox())!;
      const deleteBox = (await page.locator(`#documents-delete-${long.id}`).boundingBox())!;
      expect(Math.abs(stackBox.y + stackBox.height / 2 - (editBox.y + editBox.height / 2))).toBeLessThanOrEqual(1);
      expect(Math.round(deleteBox.y)).toBe(Math.round(editBox.y));
      expect(stackBox.x).toBeGreaterThanOrEqual(deleteBox.x + deleteBox.width);
      // The actions' cell is a cell of the row: its bottom (and border) the row's.
      const cell = (await page.locator(`#documents-row-${long.id} > td:last-child`).boundingBox())!;
      const rowBox = (await page.locator(`#documents-row-${long.id}`).boundingBox())!;
      expect(Math.round(cell.y + cell.height)).toBe(Math.round(rowBox.y + rowBox.height));
    } finally {
      await context.close();
      removeSeededDocument(short);
      removeSeededDocument(long);
    }
  });
}

// A day counted from today as a date input holds it (yyyy-mm-dd), in the
// machine's own zone: the tests keep two days clear of any zone difference.
function dayFromToday(days: number): string {
  const day = new Date();
  day.setDate(day.getDate() + days);
  const pad = (n: number) => String(n).padStart(2, '0');
  return `${day.getFullYear()}-${pad(day.getMonth() + 1)}-${pad(day.getDate())}`;
}

// Highlighting (spec 2026-12-15-document-highlights-design.md, "The coach's
// side"). Each document is its own, ticked for no role (only coaches and
// admins may open it, and a highlight counts only for a role ticked), and
// removed at the end: a highlight reaches the bell and the Documents link of
// everyone it counts for, and document-highlights.spec.ts reads its parents'
// bells exactly.
test('with scripts, a coach highlights a document indefinitely, until a date, and stops', async ({ browser }) => {
  test.setTimeout(120_000);
  const stamp = Date.now().toString(36);
  const title = `E2E highlight ${stamp}`;
  const doc = seedDocument({
    heading: `E2E tab highlight ${stamp}`,
    title,
    roles: [],
    bytes: pdfBytes('highlight'),
  });
  const { context, page } = await signedIn(browser, highlightCoach!);
  try {
    const dialog = page.locator('dialog#documents-highlight-dialog[open]');
    const button = page.locator(`#documents-highlight-${doc.id}`);
    const pill = page.locator(`#documents-highlighted-${doc.id}`);
    await gotoSettled(page, '/admin/documents');
    await expect(button).toContainText('Highlight…');
    await expect(pill).toHaveCount(0);

    // Indefinitely, the choice it opens on; the other parts hidden.
    await clickSettled(page, button);
    await expect(dialog).toBeVisible();
    await expect(dialog.locator('h2').first()).toHaveText(`Highlight “${title}”`);
    await expect(page.locator('#documents-highlight-indefinitely')).toBeChecked();
    await expect(page.locator('#documents-highlight-indefinitely')).toBeFocused();
    await expect(page.locator('#documents-highlight-date')).toBeHidden();
    await expect(page.locator('#documents-highlight-count')).toBeHidden();
    await expect(page.locator('#documents-highlight-stop')).toHaveCount(0);
    await clickSettled(page, '#documents-highlight-save');
    await expectToast(page, `Highlighted “${title}”.`);
    await expect(dialog).toHaveCount(0);
    await expect(pill).toHaveText('Highlighted');
    await expect(page.locator(`#documents-highlight-end-${doc.id}`)).toContainText('indefinitely');
    await expect(button).toContainText('Highlighted…');
    await expect(button).toBeFocused();

    // Until a date: its field shows once chosen, and the end is saved.
    const later = dayFromToday(10);
    await clickSettled(page, button);
    await expect(dialog).toBeVisible();
    await expect(page.locator('#documents-highlight-stop')).toBeVisible();
    await page.locator('#documents-highlight-until').check();
    await expect(page.locator('#documents-highlight-date')).toBeVisible();
    await page.locator('#documents-highlight-date').fill(later);
    await clickSettled(page, '#documents-highlight-save');
    await expectToast(page, `Highlighted “${title}”.`);
    await expect(page.locator(`#documents-highlight-end-${doc.id}`)).toContainText('until');
    await clickSettled(page, button);
    await expect(page.locator('#documents-highlight-until')).toBeChecked();
    await expect(page.locator('#documents-highlight-date')).toHaveValue(later);

    // A day already past: refused on its field, the typing kept.
    const past = dayFromToday(-2);
    await page.locator('#documents-highlight-date').fill(past);
    await clickSettled(page, '#documents-highlight-save');
    await expect(page.locator('#documents-highlight-date-error')).toHaveText('Choose today or a later date.');
    await expect(page.locator('#documents-highlight-date')).toHaveAttribute('aria-invalid', 'true');
    await expect(page.locator('#documents-highlight-date')).toHaveValue(past);
    await expect(dialog).toBeVisible();

    // Stop highlighting: the pill goes.
    await clickSettled(page, '#documents-highlight-stop');
    await expectToast(page, `Stopped highlighting “${title}”.`);
    await expect(dialog).toHaveCount(0);
    await expect(pill).toHaveCount(0);
    await expect(button).toContainText('Highlight…');
  } finally {
    await context.close();
    removeSeededDocument(doc);
  }
});

test('a document deleted while its highlight popup is open says so', async ({ browser }) => {
  test.setTimeout(90_000);
  const stamp = Date.now().toString(36);
  const doc = seedDocument({
    heading: `E2E tab highlight gone ${stamp}`,
    title: `E2E highlight gone ${stamp}`,
    roles: [],
    bytes: pdfBytes('highlight gone'),
  });
  const { context, page } = await signedIn(browser, highlightCoach!);
  try {
    await gotoSettled(page, '/admin/documents');
    await clickSettled(page, `#documents-highlight-${doc.id}`);
    await expect(page.locator('dialog#documents-highlight-dialog[open]')).toBeVisible();
    removeSeededDocument(doc);
    await clickSettled(page, '#documents-highlight-save');
    await expect(page.locator('#documents-admin-summary')).toHaveText('That document no longer exists.');
    await expect(page.locator('dialog#documents-highlight-dialog[open]')).toHaveCount(0);
    await expect(page.locator(`#documents-row-${doc.id}`)).toHaveCount(0);
  } finally {
    await context.close();
    removeSeededDocument(doc);
  }
});

test('without scripts, the highlight page saves Until, ignores For, and returns to the list with the toast', async ({
  browser,
}) => {
  test.setTimeout(90_000);
  const stamp = Date.now().toString(36);
  const title = `E2E highlight plain ${stamp}`;
  const doc = seedDocument({
    heading: `E2E tab highlight plain ${stamp}`,
    title,
    roles: [],
    bytes: pdfBytes('highlight plain'),
  });
  const { context, page } = await signedIn(browser, highlightCoach!, false);
  try {
    await gotoSettled(page, '/admin/documents');
    await page.locator(`#documents-highlight-${doc.id}`).click();
    await expect(page).toHaveURL(new RegExp(`/admin/documents/${doc.id}/highlight$`));
    await expect(page.locator('#documents-highlight-heading')).toHaveText(`Highlight “${title}”`);
    // Every part shows without scripts.
    await expect(page.locator('#documents-highlight-count')).toBeVisible();
    await expect(page.locator('#documents-highlight-date')).toBeVisible();
    await page.locator('#documents-highlight-until').check();
    await submitForm(
      page,
      [
        ['#documents-highlight-count', 'abc'],
        ['#documents-highlight-date', dayFromToday(3)],
      ],
      '#documents-highlight-save',
    );
    // In this session: its id rides along, as a redirect without cookies needs.
    await expect(page).toHaveURL(/\/admin\/documents(\?wtd=[^&]+)?$/);
    await expect(toast(page, `Highlighted “${title}”.`)).toBeVisible();
    await expect(page.locator(`#documents-highlighted-${doc.id}`)).toHaveText('Highlighted');
    await expect(page.locator(`#documents-highlight-end-${doc.id}`)).toContainText('until');

    // Anything under the page is the 404.
    const response = await page.goto(`/admin/documents/${doc.id}/highlight/x`);
    expect(response?.status()).toBe(404);
  } finally {
    await context.close();
    removeSeededDocument(doc);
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
      '/admin/documents/new',
      `/admin/documents/new/${full!.headingId}`,
      `/admin/documents/${full!.id}`,
      `/admin/documents/headings/${full!.headingId}`,
      `/admin/documents/${full!.id}/delete`,
      `/admin/documents/${full!.id}/highlight`,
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
