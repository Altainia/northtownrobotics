import { test, expect, type Browser, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  documentHighlightsAdminClaimLinkFile,
  documentHighlightsAdminCredentials,
  documentHighlightsAdminStateFile,
} from '../playwright.config';
import { CLAIM_LINK } from '../accounts';
import { claimAccount } from '../claim-flow';
import { pdfBytes, removeSeededDocument, seedDocument, type SeededDocument } from '../document-fixtures';
import { freshMembers, newContext } from '../fresh-member';
import { clickSettled, gotoSettled, holdLiveTicks, reloadSettled, submitForm } from '../wt-helpers';
import { expectToast } from '../toasts';

// Highlighted documents as their readers meet them (spec
// 2026-12-15-document-highlights-design.md, "The reader's side", "The
// Documents link", "The bell" and "Who sees what"): a coach highlights a
// document through the Documents tab; a parent it is for sees the Documents
// link glow, a row in the bell and, on /documents, the Highlighted section
// with a dot; opening the page clears the bell and the dots but not the
// glow; a role ticked later reaches only that role; Stop highlighting takes
// the glow away at the next navigation.
//
// The shared server's rules (the spec's "Testing on the shared e2e server"):
// the highlighted document is ticked for Parents only, read by this file's
// own parents, because a highlight reaches the bell and the link of everyone
// it counts for and no other spec reads a parent's bell. Other workers may
// highlight Parents' documents of their own at the same time
// (a11y-states.spec.ts's reader states, with a highlight from long ago that
// rings only a parent who never opened /documents), so a parent's COUNT is
// never asserted exactly here: what is exact is what belongs to this file's
// document (its dot, its place in the Highlighted section) and, after a parent
// has opened /documents, the absence of a bell row. The Mentor role is ticked
// only for this file's mentor, for as short a time as the case needs, and is
// the one reader whose counts are exact.

test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-document-highlights-secret';
const members = freshMembers({
  prefix: 'e2e-hl-',
  adminStateFile: documentHighlightsAdminStateFile,
  password: PASSWORD,
});

type Account = { username: string; password: string };
let coach: Account | undefined;
let parentA: Account | undefined;
let parentB: Account | undefined;
let mentor: Account | undefined;
let doc: SeededDocument | undefined;
let mentorsOnly: SeededDocument | undefined;
const stamp = Date.now().toString(36);
const title = `E2E highlighted travel form ${stamp}`;
const heading = `E2E highlights heading ${stamp}`;

async function signIn(page: Page, who: Account) {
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

async function signedIn(browser: Browser, who: Account) {
  const context = await newContext(browser);
  const page = await context.newPage();
  await signIn(page, who);
  return { context, page };
}

// Opens the bell's panel, which every signed-in role has.
async function openBell(page: Page) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await clickSettled(page, '#notification-toggle');
  await expect(page.locator('#notification-toggle')).toHaveAttribute('aria-expanded', 'true');
  await expect(page.locator('#notification-panel')).toBeVisible();
}

test.beforeAll(async ({ browser }) => {
  test.setTimeout(240_000);
  const context = await browser.newContext();
  try {
    const page = await context.newPage();
    const claim = readFileSync(documentHighlightsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, documentHighlightsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, documentHighlightsAdminCredentials);
    await context.storageState({ path: documentHighlightsAdminStateFile });
  } finally {
    await context.close();
  }
  coach = await members.create(browser, 'coach', 'Coach');
  parentA = await members.create(browser, 'parenta', 'Parent');
  parentB = await members.create(browser, 'parentb', 'Parent');
  mentor = await members.create(browser, 'mentor', 'Mentor');
  doc = seedDocument({ heading, title, roles: ['parent'], bytes: pdfBytes(`highlights ${stamp}`) });
});

test.afterAll(async ({ browser }) => {
  test.setTimeout(120_000);
  removeSeededDocument(doc);
  removeSeededDocument(mentorsOnly);
  await members.deleteAll(browser);
});

test('a coach highlights a Parents document; a parent sees the glow, the bell row and the dot until they look', async ({
  browser,
}) => {
  test.setTimeout(180_000);
  const id = doc!.id;

  // The coach, through the Documents tab's popup: Indefinitely.
  const admin = await signedIn(browser, coach!);
  try {
    await gotoSettled(admin.page, '/admin/documents');
    // Not highlighted: the row's highlight cell holds nothing at all, so the
    // stylesheet's :empty takes its padding away.
    const cell = admin.page.locator(`#documents-row-${id} .documents-admin-highlight`);
    await expect(cell).toHaveCount(1);
    expect(await cell.evaluate((el) => el.matches(':empty'))).toBe(true);
    await clickSettled(admin.page, `#documents-highlight-${id}`);
    await expect(admin.page.locator('dialog#documents-highlight-dialog[open]')).toBeVisible();
    await expect(admin.page.locator('#documents-highlight-indefinitely')).toBeChecked();
    await clickSettled(admin.page, '#documents-highlight-save');
    await expectToast(admin.page, `Highlighted “${title}”.`);
    await expect(admin.page.locator(`#documents-highlighted-${id}`)).toHaveText('Highlighted');
    expect(await cell.evaluate((el) => el.matches(':empty'))).toBe(false);
  } finally {
    await admin.context.close();
  }

  const a = await signedIn(browser, parentA!);
  try {
    await gotoSettled(a.page, '/');
    // The steady glow, and its count in the link's name.
    const link = a.page.locator('#member-documents');
    await expect(link).toHaveClass(/(^|\s)member-link-highlighted(\s|$)/);
    await expect(link).toHaveAccessibleName(/^Documents, \d+ highlighted$/);
    await expect(a.page.locator('#notification-toggle')).toHaveAccessibleName(
      /^Notifications: \d+ documents? highlighted since your last visit$/,
    );

    // The bell: one row for the documents, a page link to /documents, and no
    // "View all notifications" (a parent's /notifications is the 404).
    await openBell(a.page);
    const row = a.page.locator('#notification-documents');
    await expect(row).toBeVisible();
    await expect(row).toHaveText(/^Documents: \d+ highlighted since your last visit$/);
    await expect(row).toHaveAttribute('href', /\/documents$/);
    await expect(a.page.locator('#notifications-view-all')).toHaveCount(0);
    await a.page.keyboard.press('Escape');
    await expect(a.page.locator('#notification-panel')).toBeHidden();

    // /documents: the Highlighted section first and open, this document in
    // it with where it lives, and the dot here and under its own heading.
    await clickSettled(a.page, '#member-documents');
    await expect(a.page).toHaveURL(/\/documents$/);
    const section = a.page.locator('#documents-highlighted details');
    await expect(section).toHaveAttribute('open', /.*/);
    await expect(a.page.locator('#documents-highlighted-heading')).toContainText('Highlighted');
    const highlighted = a.page.locator(`#highlighted-document-link-${id}`);
    await expect(highlighted).toBeVisible();
    await expect(highlighted).toHaveText(title);
    await expect(a.page.locator(`#highlighted-document-under-${id}`)).toHaveText(`Under ${heading}`);
    await expect(a.page.locator(`#highlighted-document-unseen-${id}`)).toBeVisible();
    await expect(highlighted).toHaveAccessibleDescription('Highlighted since your last visit');
    await expect(a.page.locator(`#document-unseen-${id}`)).toHaveCount(1);
    await expect(a.page.locator(`#document-link-${id}`)).toHaveAttribute(
      'aria-describedby',
      `document-unseen-text-${id}`,
    );
    // Opening the page saw everything: the bell's row went in the same
    // response, the glow stays (the highlight still counts).
    await openBell(a.page);
    await expect(a.page.locator('#notification-documents')).toHaveCount(0);
    await a.page.keyboard.press('Escape');
    await expect(link).toHaveClass(/(^|\s)member-link-highlighted(\s|$)/);

    // Again: no dots, still listed, still glowing.
    await reloadSettled(a.page);
    await expect(highlighted).toBeVisible();
    await expect(a.page.locator(`#highlighted-document-unseen-${id}`)).toHaveCount(0);
    await expect(a.page.locator(`#document-unseen-${id}`)).toHaveCount(0);
    await expect(highlighted).not.toHaveAttribute('aria-describedby', /.+/);
    await expect(link).toHaveClass(/(^|\s)member-link-highlighted(\s|$)/);
    await openBell(a.page);
    await expect(a.page.locator('#notification-documents')).toHaveCount(0);
  } finally {
    await a.context.close();
  }

  // The coach is not counted for a Parents document: no bell row and no
  // glow, but the Highlighted section lists it, with no dot.
  const c = await signedIn(browser, coach!);
  try {
    await gotoSettled(c.page, '/');
    await expect(c.page.locator('#member-documents')).not.toHaveClass(/member-link-highlighted/);
    await expect(c.page.locator('#member-documents')).toHaveAccessibleName('Documents');
    await openBell(c.page);
    await expect(c.page.locator('#notification-documents')).toHaveCount(0);
    await c.page.keyboard.press('Escape');
    await gotoSettled(c.page, '/documents');
    await expect(c.page.locator(`#highlighted-document-link-${id}`)).toBeVisible();
    await expect(c.page.locator(`#highlighted-document-unseen-${id}`)).toHaveCount(0);
  } finally {
    await c.context.close();
  }
});

test('a highlight not ticked for parents is never listed or counted for them', async ({ browser }) => {
  test.setTimeout(120_000);
  // Mentors only, highlighted now by someone else: for this file's mentor
  // only, and gone before the mentor's own case below.
  mentorsOnly = seedDocument({
    heading: `E2E highlights mentors ${stamp}`,
    title: `E2E mentors' highlight ${stamp}`,
    roles: ['mentor'],
    bytes: pdfBytes(`highlights mentors ${stamp}`),
    highlight: {},
  });
  const other = mentorsOnly.id;
  try {
    // Parent A has looked since their own highlight: nothing new rings.
    const a = await signedIn(browser, parentA!);
    try {
      await gotoSettled(a.page, '/');
      await openBell(a.page);
      await expect(a.page.locator('#notification-documents')).toHaveCount(0);
      await a.page.keyboard.press('Escape');
      await gotoSettled(a.page, '/documents');
      await expect(a.page.locator(`#highlighted-document-link-${other}`)).toHaveCount(0);
      await expect(a.page.locator(`#document-link-${other}`)).toHaveCount(0);
    } finally {
      await a.context.close();
    }

    // Parent B has never looked: the Parents document has its dot, the
    // Mentors one is nowhere.
    const b = await signedIn(browser, parentB!);
    try {
      await gotoSettled(b.page, '/documents');
      await expect(b.page.locator(`#highlighted-document-unseen-${doc!.id}`)).toBeVisible();
      await expect(b.page.locator(`#highlighted-document-link-${other}`)).toHaveCount(0);
      await expect(b.page.locator(`#document-link-${other}`)).toHaveCount(0);
      expect((await b.page.request.get(`/document/${other}`)).status()).toBe(404);
    } finally {
      await b.context.close();
    }
  } finally {
    removeSeededDocument(mentorsOnly);
    mentorsOnly = undefined;
  }
});

test('ticking Mentors on the highlighted document reaches the mentor, and no parent again; Stop ends the glow', async ({
  browser,
}) => {
  test.setTimeout(180_000);
  const id = doc!.id;
  const admin = await signedIn(browser, coach!);
  const m = await signedIn(browser, mentor!);
  try {
    // The mentor before: nothing counts for them.
    await gotoSettled(m.page, '/');
    await expect(m.page.locator('#member-documents')).not.toHaveClass(/member-link-highlighted/);

    // The coach ticks Mentors in the document's Edit popup.
    await gotoSettled(admin.page, '/admin/documents');
    await clickSettled(admin.page, `#documents-edit-${id}`);
    await expect(admin.page.locator('dialog#documents-dialog[open]')).toBeVisible();
    await submitForm(admin.page, [['#documents-role-mentor', { checked: true }]], '#documents-save');
    await expectToast(admin.page, `Saved ${title}.`);

    // The mentor, at the next navigation: the glow and the bell row, exactly
    // this one document (no other worker ticks Mentors on a highlight).
    await gotoSettled(m.page, '/');
    // Held: the page must keep what it drew until its next navigation, below.
    await holdLiveTicks(m.page);
    const link = m.page.locator('#member-documents');
    await expect(link).toHaveClass(/(^|\s)member-link-highlighted(\s|$)/);
    await expect(link).toHaveAccessibleName('Documents, 1 highlighted');
    await openBell(m.page);
    await expect(m.page.locator('#notification-documents')).toHaveText(
      'Documents: 1 highlighted since your last visit',
    );
    await m.page.keyboard.press('Escape');

    // Parent A, who looked before Mentors were ticked: no bell row again,
    // and no dot.
    const a = await signedIn(browser, parentA!);
    try {
      await gotoSettled(a.page, '/');
      await openBell(a.page);
      await expect(a.page.locator('#notification-documents')).toHaveCount(0);
      await a.page.keyboard.press('Escape');
      await gotoSettled(a.page, '/documents');
      await expect(a.page.locator(`#highlighted-document-link-${id}`)).toBeVisible();
      await expect(a.page.locator(`#highlighted-document-unseen-${id}`)).toHaveCount(0);
    } finally {
      await a.context.close();
    }

    // Stop highlighting, from the popup.
    await clickSettled(admin.page, `#documents-highlight-${id}`);
    await expect(admin.page.locator('dialog#documents-highlight-dialog[open]')).toBeVisible();
    await clickSettled(admin.page, '#documents-highlight-stop');
    await expectToast(admin.page, `Stopped highlighting “${title}”.`);
    await expect(admin.page.locator(`#documents-highlighted-${id}`)).toHaveCount(0);

    // The mentor's page still shows what it drew; the next navigation (the
    // Documents link itself, in this session) drops the glow and the name's
    // count, and the page has no Highlighted entry for it.
    await expect(link).toHaveClass(/(^|\s)member-link-highlighted(\s|$)/);
    await clickSettled(m.page, '#member-documents');
    await expect(m.page).toHaveURL(/\/documents$/);
    await expect(link).not.toHaveClass(/member-link-highlighted/);
    await expect(link).toHaveAccessibleName('Documents');
    await expect(m.page.locator(`#highlighted-document-link-${id}`)).toHaveCount(0);
    await expect(m.page.locator('#documents-highlighted')).toHaveCount(0);
  } finally {
    await m.context.close();
    await admin.context.close();
  }

  // Parent A: listed no more, and no dot under its heading.
  const a = await signedIn(browser, parentA!);
  try {
    await gotoSettled(a.page, '/documents');
    await expect(a.page.locator(`#highlighted-document-link-${id}`)).toHaveCount(0);
    await expect(a.page.locator(`#document-link-${id}`)).toHaveCount(1);
    await expect(a.page.locator(`#document-unseen-${id}`)).toHaveCount(0);
  } finally {
    await a.context.close();
  }
});
