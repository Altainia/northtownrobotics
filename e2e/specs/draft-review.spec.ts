import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  draftReviewAdminClaimLinkFile,
  draftReviewAdminCredentials,
  draftReviewAdminStateFile,
  draftReviewStateFile,
} from '../playwright.config';
import { CLAIM_LINK, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import { clickSettled, gotoSettled, markUnscripted, setForm, submitForm, waitForDomQuiet } from '../wt-helpers';
import { expectToast } from '../toasts';
import { expectClearOfEditorBar } from '../editor-bar';

// Review on the task board (draft changes and review spec): a student drafter
// submits a page; the coach finds the review task on the board in Review, of
// the Site review type; the coach sends the draft back with a note (with
// JavaScript in its popup, and without in place), which assigns the student
// (their bell says so) and puts "Sent back by …" in the editor's banner; the
// student submits again; the coach publishes, and the task is archived.
//
// The page is one this spec makes and deletes. Serial, retries 0: the first
// test spends this file's own single-use claim link.
test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-draft-review-secret';
const members = freshMembers({ prefix: 'e2e-drev-', adminStateFile: draftReviewAdminStateFile, password: PASSWORD });

type Account = { username: string; password: string };
type Who = 'coach' | 'student';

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

async function as(
  browser: Browser,
  who: Who,
  javaScriptEnabled = true,
): Promise<{ context: BrowserContext; page: Page }> {
  const context = await browser.newContext({ storageState: draftReviewStateFile(who), javaScriptEnabled });
  if (!javaScriptEnabled) markUnscripted(context);
  return { context, page: await context.newPage() };
}

async function openEditor(page: Page, slug: string) {
  await gotoSettled(page, `/admin/pages/${slug}`);
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await expect(page.locator('#editor-bar')).toBeVisible();
}

// As the student: the page's title typed and Submit for review pressed.
async function submitTitle(browser: Browser, slug: string, title: string) {
  const { context, page } = await as(browser, 'student');
  try {
    await openEditor(page, slug);
    await setForm(page, [['#page-title', title]]);
    await clickSettled(page, '#save-draft');
    await expectToast(page, 'Submitted for review.');
  } finally {
    await context.close();
  }
}

async function deletePageAt(page: Page, slug: string) {
  await gotoSettled(page, `/admin/pages/${slug}`);
  if ((await page.locator('#delete-page').count()) === 0) return;
  await clickSettled(page, '#delete-page');
  await clickSettled(page, '#delete-page-confirm');
  await page.waitForURL(/\/admin\/pages(\?|$)/);
  await waitForDomQuiet(page);
}

// The review task's card in the board's Review column.
function reviewCard(page: Page, title: string) {
  return page.locator('.board-column[data-status="review"] .board-card', { hasText: title });
}

test.describe('Review on the task board', () => {
  const stamp = Date.now().toString(36);
  const slug = `e2e-review-${stamp}`;
  let created = '';
  let studentName = '';
  // The "Comment on this change" address the scripted test followed.
  let commentPath = '';

  test.afterAll(async ({ browser }) => {
    test.setTimeout(60_000 + members.count() * 8_000);
    const coach = await as(browser, 'coach').catch(() => null);
    if (coach !== null) {
      try {
        if (created !== '') await deletePageAt(coach.page, created);
        await deletePageAt(coach.page, slug);
      } finally {
        await coach.context.close();
      }
    }
    await members.deleteAll(browser);
  });

  test('the draft-review admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(draftReviewAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, draftReviewAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, draftReviewAdminCredentials);
    await page.context().storageState({ path: draftReviewAdminStateFile });
  });

  test('a coach and a student drafter are made and signed in once', async ({ browser }) => {
    test.setTimeout(120_000);
    const coach = await members.create(browser, 'coach', 'Coach');
    const student = await members.create(browser, 'ava');
    const admin = await members.adminPage(browser);
    try {
      const id = await openManagePage(admin.page, student.username);
      await clickSettled(admin.page, `#content-drafter-switch-${id}`);
      await expect(manageStatus(admin.page)).toContainText('can now draft site content.');
    } finally {
      await admin.context.close();
    }
    for (const [who, account] of [
      ['coach', coach],
      ['student', student],
    ] as const) {
      const context = await newContext(browser);
      try {
        const page = await context.newPage();
        await signIn(page, account);
        if (who === 'student') {
          studentName = ((await page.locator('#signin-name').textContent()) ?? '').trim();
        }
        await context.storageState({ path: draftReviewStateFile(who) });
      } finally {
        await context.close();
      }
    }
    expect(studentName).toMatch(/^Member ava /);
  });

  test('submit, review on the board, send back with a note, submit again, publish: the task follows', async ({
    browser,
  }) => {
    test.setTimeout(180_000);
    const coach = await as(browser, 'coach');
    try {
      // The coach's new page: Not on site, with the coach's own draft (no task).
      await gotoSettled(coach.page, '/admin/pages');
      await clickSettled(coach.page, '#new-page');
      await coach.page.waitForURL(/\/admin\/pages\/new-page[^/]*$/);
      created = new URL(coach.page.url()).pathname.split('/').pop()!;
      await openEditor(coach.page, created);
      await setForm(coach.page, [
        ['#page-slug', slug],
        ['#page-title', `Review ${stamp}`],
        ['#page-nav-label', `Review ${stamp}`],
      ]);
      await clickSettled(coach.page, '#save-draft');
      await expectToast(coach.page, 'Submitted for review.');
      await clickSettled(coach.page, '#publish-page');
      await clickSettled(coach.page, '#publish-confirm');
      await expect(coach.page.locator('#page-state-text')).toHaveText('Live');
      created = '';

      // The student's Submit makes the review task, in Review, of its type.
      await submitTitle(browser, slug, `Review ${stamp} by a student`);
      const title = `Review: Draft of the Review ${stamp} by a student page`;
      await gotoSettled(coach.page, '/tasks');
      const card = reviewCard(coach.page, title);
      await expect(card).toHaveCount(1);
      await expect(card.locator('.card-type')).toHaveText('Site review');

      // Send back…, with a note, in its popup.
      await openEditor(coach.page, slug);
      await clickSettled(coach.page, '#send-back');
      const dialog = coach.page.locator('dialog#send-back-dialog[open]');
      await expect(dialog).toBeVisible();
      await expect(dialog).toContainText(`Send this draft back to ${studentName}?`);
      await expect(coach.page.locator('#send-back-confirm-safe')).toBeFocused();
      await coach.page.locator('#send-back-note').fill(`Please say which season ${stamp}.`);
      await clickSettled(coach.page, '#send-back-confirm-action');
      await expect(dialog).toHaveCount(0);
      await expectToast(coach.page, `Sent back to ${studentName}.`);
      await expect(coach.page.locator('#sent-back-note')).toContainText('Sent back by Member coach');
      const taskHref = (await coach.page.locator('#sent-back-task').getAttribute('href')) ?? '';
      expect(taskHref).toMatch(/tasks\/\d+$/);
      const taskPath = `/tasks/${taskHref.match(/(\d+)$/)![1]}`;

      // The task: In progress, the note its comment.
      await gotoSettled(coach.page, taskPath);
      await expect(coach.page.locator('main')).toContainText(`Please say which season ${stamp}.`);

      // The student: the banner, the bell, and Notifications saying they were assigned.
      {
        const { context, page } = await as(browser, 'student');
        try {
          await openEditor(page, slug);
          await expect(page.locator('#sent-back-note')).toContainText('Sent back by Member coach');
          await expect(page.locator('#sent-back-task')).toHaveText('see the review task');
          await clickSettled(page, '#notification-toggle');
          await expect(page.locator('#notification-panel')).toContainText(`Review: Draft of the Review ${stamp}`);
          await gotoSettled(page, '/notifications');
          await expect(page.locator('main')).toContainText('assigned you to this task');
        } finally {
          await context.close();
        }
      }

      // Submitted again: back in Review, no longer sent back.
      await submitTitle(browser, slug, `Review ${stamp} by a student, again`);
      await gotoSettled(coach.page, '/tasks');
      await expect(reviewCard(coach.page, `Review: Draft of the Review ${stamp} by a student, again page`)).toHaveCount(1);
      await openEditor(coach.page, slug);
      await expect(coach.page.locator('#sent-back-note')).toHaveCount(0);

      // Published: the task is archived, said in its comment.
      await clickSettled(coach.page, '#publish-page');
      await clickSettled(coach.page, '#publish-confirm');
      await expect(coach.page.locator('#draft-banner')).toHaveCount(0);
      await gotoSettled(coach.page, '/tasks');
      await expect(reviewCard(coach.page, `Review ${stamp}`)).toHaveCount(0);
      await gotoSettled(coach.page, taskPath);
      await expect(coach.page.locator('main')).toContainText('Published');
      await expect(coach.page.locator('main')).toContainText('archived');
    } finally {
      await coach.context.close();
    }
  });

  test('without JavaScript, Send back… asks in place and sends the draft back with its note', async ({
    browser,
  }) => {
    test.setTimeout(120_000);
    await submitTitle(browser, slug, `Review ${stamp} without scripts`);
    const { context, page } = await as(browser, 'coach', false);
    try {
      await page.setViewportSize({ width: 1280, height: 720 });
      await gotoSettled(page, `/admin/pages/${slug}`);
      await clickSettled(page, '#send-back');
      await expect(page.locator('#send-back-confirm-question')).toHaveText(`Send this draft back to ${studentName}?`);
      // Arriving on the question: its safe answer has the focus, and the note
      // and both answers are on screen, none of them under the sticky bar.
      await expect(page.locator('#send-back-confirm-safe')).toBeFocused();
      await expectClearOfEditorBar(page, ['#send-back-note', '#send-back-confirm-safe', '#send-back-confirm-action']);
      await page.locator('#send-back-note').fill(`No scripts ${stamp}.`);
      await clickSettled(page, '#send-back-confirm-action');
      await expect(page.locator('#sent-back-note')).toContainText('Sent back by Member coach');
      const taskHref = (await page.locator('#sent-back-task').getAttribute('href')) ?? '';
      await gotoSettled(page, `/tasks/${taskHref.match(/(\d+)$/)![1]}`);
      await expect(page.locator('main')).toContainText(`No scripts ${stamp}.`);
    } finally {
      await context.close();
    }
  });

  test('a review card cannot be dragged, and a change is commented on from its submission\'s view', async ({
    browser,
  }) => {
    test.setTimeout(150_000);
    await submitTitle(browser, slug, `Review ${stamp} commented`);
    const title = `Review: Draft of the Review ${stamp} commented page`;
    const coach = await as(browser, 'coach');
    const page = coach.page;
    try {
      // The card: locked, no "⋯"; a drag is refused and leaves it in Review.
      //
      // On the board filtered to Site review, never the whole board: every
      // worker adds cards to the shared board, and a column is only as tall
      // as its cards (align-items: start), so on a long Review column the
      // card sat below the end of In progress and the drop landed on no
      // column at all, which refuses nothing.
      await gotoSettled(page, '/tasks');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#board-type-filter').selectOption({ label: 'Site review' });
      await clickSettled(page, '#board-type-apply');
      await page.waitForURL(/\/tasks\/type\/\d+$/);
      await waitForDomQuiet(page);
      const card = reviewCard(page, title);
      await expect(card).toHaveCount(1);
      await expect(card).toHaveAttribute('data-locked', 'review');
      await expect(card.locator('.card-move-slot')).toHaveCount(0);
      await card.scrollIntoViewIfNeeded();
      const box = (await card.boundingBox())!;
      await page.mouse.move(box.x + 6, box.y + 6);
      await page.mouse.down();
      await page.mouse.move(box.x + 18, box.y + 18, { steps: 3 });
      const column = page.locator('.board-column[data-status="in_progress"]');
      const target = (await column.boundingBox())!;
      const viewport = page.viewportSize()!;
      // Inside the column and the viewport both, whatever their heights.
      const top = Math.max(target.y, 0) + 10;
      const bottom = Math.min(target.y + target.height, viewport.height) - 10;
      expect(bottom, 'In progress is not on screen beside the card').toBeGreaterThan(top);
      const y = Math.min(Math.max(box.y + 18, top), bottom);
      await page.mouse.move(target.x + target.width / 2, y, { steps: 10 });
      await page.mouse.up();
      await expect(page.locator('#board-summary')).toContainText('This review moves with its draft.');
      await expect(reviewCard(page, title)).toHaveCount(1);

      // The task page: nothing the draft moves, the note under the box.
      const href = (await reviewCard(page, title).locator('a.card-title').getAttribute('href')) ?? '';
      const taskPath = `/tasks/${href.match(/tasks\/(\d+)/)![1]}`;
      await gotoSettled(page, taskPath);
      await expect(page.locator('#task-review-locked')).toHaveText('This review moves with its draft.');
      await expect(page.locator('#task-status')).toHaveCount(0);
      await expect(page.locator('#comment-review-note')).toHaveText(
        "The task board is seen by the whole team. Keep students' names and photo descriptions out of comments.",
      );
      await expect(page.locator('main')).toContainText('Only coaches and site drafters can open the changes.');

      // The description's link: the latest submission's view, its change's
      // "Comment on this change".
      // Absolute, on the site's address (it is read in mail too).
      const changes = (await page.getByRole('link', { name: 'See what this draft changes' }).getAttribute('href')) ?? '';
      expect(changes).toMatch(/^https?:\/\/[^/]+\/admin\/pages\/[^/]+\/changes\/submission\/\d+$/);
      await gotoSettled(page, new URL(changes).pathname);
      const titleChange = page.locator('#change-item-title');
      await expect(titleChange).toBeVisible();
      await clickSettled(page, '#change-item-title a.changes-comment');
      await expect(page).toHaveURL(new RegExp(`${taskPath}/comment/\\d+/item-title$`));
      commentPath = new URL(page.url()).pathname;
      const box2 = page.locator('#comment-body');
      await expect(box2).toBeFocused();
      const prefilled = await box2.inputValue();
      expect(prefilled).toMatch(/^> Title — /);
      expect(prefilled).toContain('added “commented”');
      expect(prefilled).toMatch(/\[See this change\]\(http[^)]*\/changes\/submission\/\d+#change-item-title\)$/);

      // Posted, its link opens the change in the submission's view.
      await clickSettled(page, '#comment-post');
      // Posted: the address is the task's own, so a reload quotes nothing.
      await expect(page).toHaveURL(new RegExp(`${taskPath}$`));
      const posted = page.locator('main a', { hasText: 'See this change' }).last();
      await expect(posted).toBeVisible();
      const link = (await posted.getAttribute('href')) ?? '';
      expect(link).toMatch(/\/changes\/submission\/\d+#change-item-title$/);
      await gotoSettled(page, new URL(link, page.url()).pathname + '#change-item-title');
      await expect(page.locator('#change-item-title')).toBeVisible();

      // Anything else under /comment/ is the 404.
      await gotoSettled(page, `${taskPath}/comment/999/item-title`);
      await expect(page.locator('h1')).toHaveText('Page not found');
    } finally {
      await coach.context.close();
    }
  });

  test('without JavaScript, the comment box holds the quote, posts it, and lands on the task', async ({ browser }) => {
    test.setTimeout(90_000);
    expect(commentPath, 'the test before found the comment link').toMatch(/^\/tasks\/\d+\/comment\/\d+\/item-title$/);
    const taskPath = commentPath.replace(/\/comment\/.*$/, '');
    const { context, page } = await as(browser, 'coach', false);
    try {
      await gotoSettled(page, commentPath);
      const box = page.locator('#comment-body');
      await expect(box).toBeVisible();
      const prefilled = await box.inputValue();
      expect(prefilled).toMatch(/^> Title — /);
      expect(prefilled).toMatch(/\[See this change\]\(http[^)]*\/changes\/submission\/\d+#change-item-title\)$/);
      await box.fill(`${prefilled}\n\nNo scripts here ${stamp}.`);
      await clickSettled(page, '#comment-post');
      // Posted, and on the task's own address, so a reload quotes nothing.
      await expect(page.locator('main')).toContainText(`No scripts here ${stamp}.`);
      expect(new URL(page.url()).pathname).toBe(taskPath);
      await expect(page.locator('#comment-body')).toHaveValue('');
    } finally {
      await context.close();
    }
  });
});
