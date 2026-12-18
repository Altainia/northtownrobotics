import { test, expect, type Browser, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  documentsAdminClaimLinkFile,
  documentsAdminCredentials,
  documentsAdminStateFile,
} from '../playwright.config';
import { CLAIM_LINK } from '../accounts';
import { claimAccount } from '../claim-flow';
import { pdfBytes, removeSeededDocument, seedDocument, type SeededDocument } from '../document-fixtures';
import { freshMembers, newContext } from '../fresh-member';
import { clickSettled, gotoSettled, submitForm } from '../wt-helpers';

// /documents (spec 2026-12-07-team-documents-design.md, "Who sees what" and
// "The member area"): a member sees the documents their role may open and
// downloads them; anyone else gets the ordinary 404, at the page signed out
// and at a document's address; the member area offers Documents to every
// signed-in role. Each flow with scripts and without.
//
// The documents are seeded straight into the server's database and media
// (../document-fixtures.ts), under headings of this file's own, and removed
// in afterAll: serial-after-all's empty-documents scan needs none left.

test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-documents-secret';
const members = freshMembers({ prefix: 'e2e-doc-', adminStateFile: documentsAdminStateFile, password: PASSWORD });

const PARENT_BYTES = pdfBytes('documents.spec parent');
let parentDoc: SeededDocument | undefined;
// A link (spec 2026-12-17-document-links-design.md) under parentDoc's heading.
let parentLink: SeededDocument | undefined;
const LINK_ADDRESS = 'https://frc-manual.firstinspires.org/2027/manual.pdf';
let studentDoc: SeededDocument | undefined;
let parent: { username: string; password: string } | undefined;
let student: { username: string; password: string } | undefined;
let coach: { username: string; password: string } | undefined;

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

async function signedIn(browser: Browser, who: { username: string; password: string }, javaScriptEnabled: boolean) {
  const context = await newContext(browser, javaScriptEnabled);
  const page = await context.newPage();
  await signIn(page, who);
  return { context, page };
}

// One setup for both describes below, so each runs alone (`-g` naming either)
// with its accounts and documents in place.
test.beforeAll(async ({ browser }) => {
  test.setTimeout(180_000);
  const context = await browser.newContext();
  try {
    const page = await context.newPage();
    const claim = readFileSync(documentsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, documentsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, documentsAdminCredentials);
    await context.storageState({ path: documentsAdminStateFile });
  } finally {
    await context.close();
  }
  parent = await members.create(browser, 'parent', 'Parent');
  student = await members.create(browser, 'student', 'Student');
  coach = await members.create(browser, 'coach', 'Coach');
  const stamp = Date.now().toString(36);
  parentDoc = seedDocument({
    heading: `E2E parents' heading ${stamp}`,
    title: `E2E permission slip ${stamp}`,
    description: 'Sign and return by Friday.',
    roles: ['parent'],
    bytes: PARENT_BYTES,
    displayName: 'Permiso de excursión.pdf',
  });
  parentLink = seedDocument({
    heading: '',
    headingId: parentDoc.headingId,
    title: `E2E game manual ${stamp}`,
    roles: ['parent'],
    bytes: Buffer.alloc(0),
    url: LINK_ADDRESS,
  });
  studentDoc = seedDocument({
    heading: `E2E students' heading ${stamp}`,
    title: `E2E packing list ${stamp}`,
    roles: ['student'],
    bytes: pdfBytes('documents.spec student'),
  });
});

// Opens a heading's fold on /documents by its summary (the heading's h2), as a
// person does; a <details>, so the same with or without JavaScript.
async function openGroup(page: Page, headingId: number) {
  const fold = page.locator(`#documents-group-fold-${headingId} details`);
  if ((await fold.getAttribute('open')) === null) {
    await page.locator(`#documents-group-${headingId}`).click();
  }
  await expect(fold).toHaveAttribute('open', /.*/);
}

for (const javaScriptEnabled of [true, false]) {
  const how = javaScriptEnabled ? 'with scripts' : 'without scripts';

  test.describe(`Documents ${how}`, () => {
    test('a parent sees the parents’ document and downloads it, byte for byte', async ({ browser }) => {
      test.setTimeout(90_000);
      const { context, page } = await signedIn(browser, parent!, javaScriptEnabled);
      try {
        // The member area's link, for a parent the first there.
        const link = page.locator('#member-documents');
        await expect(link).toHaveText('Documents');
        await clickSettled(page, link);
        // Like every member-area link, an internal-path link: without scripts
        // Wt keeps this tab's session id on it.
        await expect(page).toHaveURL(/\/documents(\?wtd=[A-Za-z0-9]+)?$/);
        await expect(page.locator('main h1')).toHaveText('Documents');
        await expect(page.locator('#documents-heading')).toHaveText('Documents');
        await expect(page.locator(`#documents-group-${parentDoc!.headingId}`)).toBeVisible();
        await expect(page.locator(`#documents-group-${studentDoc!.headingId}`)).toHaveCount(0);
        await expect(page.locator(`#document-link-${studentDoc!.id}`)).toHaveCount(0);
        // Each heading starts closed, saying how many documents it holds for
        // this viewer; opened, its documents show.
        const fold = page.locator(`#documents-group-fold-${parentDoc!.headingId} details`);
        await expect(fold).not.toHaveAttribute('open', /.*/);
        await expect(page.locator(`#document-link-${parentDoc!.id}`)).toBeHidden();
        await expect(page.locator(`#documents-group-count-${parentDoc!.headingId}`)).toBeVisible();
        await expect(page.locator(`#documents-group-count-${parentDoc!.headingId}`)).toHaveText(/^ ?\(\d+ documents?\)$/);
        await openGroup(page, parentDoc!.headingId);
        await expect(page.locator(`#document-description-${parentDoc!.id}`)).toHaveText('Sign and return by Friday.');
        await expect(page.locator(`#document-meta-${parentDoc!.id}`)).toHaveText(/^PDF, \d/);
        // A parent is shown no "Visible to" line.
        await expect(page.locator(`#document-visible-${parentDoc!.id}`)).toHaveCount(0);

        const docLink = page.locator(`#document-link-${parentDoc!.id}`);
        await expect(docLink).not.toHaveAttribute('target', /.+/);
        // A download, never a navigation: a browser that opens a file type
        // itself (Firefox with an image or a PDF) would otherwise start
        // leaving the page and leave Wt's connection hanging.
        await expect(docLink).toHaveAttribute('download', '');
        const [download] = await Promise.all([page.waitForEvent('download'), docLink.click()]);
        expect(download.suggestedFilename()).toBe('Permiso de excursión.pdf');
        const saved = await download.path();
        expect(readFileSync(saved).equals(PARENT_BYTES)).toBe(true);
      } finally {
        await context.close();
      }
    });

    test('a student does not see the parents’ document and gets the 404 at its address', async ({ browser }) => {
      test.setTimeout(90_000);
      const { context, page } = await signedIn(browser, student!, javaScriptEnabled);
      try {
        await expect(page.locator('#member-documents')).toHaveText('Documents');
        await gotoSettled(page, '/documents');
        await expect(page.locator('main h1')).toHaveText('Documents');
        await openGroup(page, studentDoc!.headingId);
        await expect(page.locator(`#document-link-${studentDoc!.id}`)).toBeVisible();
        await expect(page.locator(`#document-link-${parentDoc!.id}`)).toHaveCount(0);
        await expect(page.locator(`#documents-group-${parentDoc!.headingId}`)).toHaveCount(0);

        const refused = await page.request.get(`/document/${parentDoc!.id}`);
        expect(refused.status()).toBe(404);
        const allowed = await page.request.get(`/document/${studentDoc!.id}`);
        expect(allowed.status()).toBe(200);
      } finally {
        await context.close();
      }
    });

    test('a coach sees every document, with who else it is for', async ({ browser }) => {
      test.setTimeout(90_000);
      const { context, page } = await signedIn(browser, coach!, javaScriptEnabled);
      try {
        await expect(page.locator('#member-documents')).toHaveText('Documents');
        await gotoSettled(page, '/documents');
        await openGroup(page, parentDoc!.headingId);
        if (studentDoc!.headingId !== parentDoc!.headingId) {
          await openGroup(page, studentDoc!.headingId);
        }
        await expect(page.locator(`#document-link-${parentDoc!.id}`)).toBeVisible();
        await expect(page.locator(`#document-link-${studentDoc!.id}`)).toBeVisible();
        await expect(page.locator(`#document-visible-${parentDoc!.id}`)).toHaveText('Visible to: Parents');
        await expect(page.locator(`#document-visible-${studentDoc!.id}`)).toHaveText('Visible to: Students');
      } finally {
        await context.close();
      }
    });

    test('signed out, /documents and every address under it is the ordinary 404', async ({ browser }) => {
      const context = await newContext(browser, javaScriptEnabled);
      try {
        const page = await context.newPage();
        await expect(page.locator('#member-documents')).toHaveCount(0);
        for (const address of ['/documents', '/documents/', `/documents/${parentDoc!.id}`]) {
          const response = await page.goto(address);
          expect(response?.status(), address).toBe(404);
          await expect(page.locator('main h1')).toHaveText('Page not found');
        }
        await expect(page.locator('#member-documents')).toHaveCount(0);
        const download = await page.request.get(`/document/${parentDoc!.id}`);
        expect(download.status()).toBe(404);
      } finally {
        await context.close();
      }
    });

    test('a parent sees the link among the files, opening in a new tab, with its host', async ({ browser }) => {
      test.setTimeout(90_000);
      const { context, page } = await signedIn(browser, parent!, javaScriptEnabled);
      try {
        await gotoSettled(page, '/documents');
        await openGroup(page, parentDoc!.headingId);
        const link = page.locator(`#document-link-${parentLink!.id}`);
        await expect(link).toBeVisible();
        await expect(link).toHaveAttribute('href', LINK_ADDRESS);
        await expect(link).toHaveAttribute('target', '_blank');
        await expect(page.locator(`#document-meta-${parentLink!.id}`)).toHaveText('frc-manual.firstinspires.org');
      } finally {
        await context.close();
      }
    });

    test('/document/<link id> is the ordinary 404 for a parent and a coach', async ({ browser }) => {
      test.setTimeout(90_000);
      for (const who of [parent!, coach!]) {
        const { context, page } = await signedIn(browser, who, javaScriptEnabled);
        try {
          const refused = await page.request.get(`/document/${parentLink!.id}`);
          expect(refused.status(), who.username).toBe(404);
          const none = await page.request.get('/document/999999999');
          expect(none.status()).toBe(404);
          expect(await refused.text(), who.username).toBe(await none.text());
        } finally {
          await context.close();
        }
      }
    });

    test('a student does not see the parents’ link', async ({ browser }) => {
      test.setTimeout(90_000);
      const { context, page } = await signedIn(browser, student!, javaScriptEnabled);
      try {
        await gotoSettled(page, '/documents');
        await expect(page.locator('main h1')).toHaveText('Documents');
        await expect(page.locator(`#document-link-${parentLink!.id}`)).toHaveCount(0);
      } finally {
        await context.close();
      }
    });

    test('signed in, an address under /documents/ is the ordinary 404 too', async ({ browser }) => {
      const { context, page } = await signedIn(browser, parent!, javaScriptEnabled);
      try {
        for (const address of ['/documents/', `/documents/${parentDoc!.id}`]) {
          const response = await page.goto(address);
          expect(response?.status(), address).toBe(404);
          await expect(page.locator('main h1')).toHaveText('Page not found');
        }
      } finally {
        await context.close();
      }
    });
  });
}

test.afterAll(async ({ browser }) => {
  test.setTimeout(30_000 + members.count() * 8_000);
  removeSeededDocument(parentLink);
  removeSeededDocument(parentDoc);
  removeSeededDocument(studentDoc);
  await members.deleteAll(browser);
});
