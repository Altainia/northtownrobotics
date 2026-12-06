import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  previewUnsavedAdminClaimLinkFile,
  previewUnsavedAdminCredentials,
  previewUnsavedAdminStateFile,
  previewUnsavedStateFile,
} from '../playwright.config';
import { CLAIM_LINK, deleteAccountIfPresent, manageStatus, openManagePage } from '../accounts';
import { deleteTrayPhoto, newestTrayPhotoOf, placeFromTray, trayCard, uploadToTray } from '../draft-fixtures';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import {
  answerLeave,
  clickSettled,
  gotoSettled,
  markUnscripted,
  reloadSettled,
  setForm,
  submitForm,
} from '../wt-helpers';
import { deleteRobotAt } from '../robot-editor';
import { scanBothSchemes } from '../axe-scan';

// The preview of unsaved changes (preview-unsaved spec): an editor's Preview
// keeps the typing as the person's own copy and opens
// /admin/<kind>/<id>/preview/unsaved, which draws it under a bar ("You're
// previewing unsaved changes.", Back to editing, Save draft, Publish…). It
// survives a reload; Back to editing and the browser's Back bring the typing
// back without asking; any other link off the page asks "Discard what you've
// entered?", and confirming discards the copy.
//
// Every robot here is one the test makes and deletes. Every account signs in
// once and each test opens a browser from that saved sign-in. Serial,
// retries 0: the first test spends this file's own single-use claim link.
test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-preview-unsaved-secret';
const members = freshMembers({ prefix: 'e2e-pvu-', adminStateFile: previewUnsavedAdminStateFile, password: PASSWORD });

type Account = { username: string; password: string };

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
  who: 'coach' | 'drafter',
  javaScriptEnabled = true,
): Promise<{ context: BrowserContext; page: Page }> {
  const context = await browser.newContext({ storageState: previewUnsavedStateFile(who), javaScriptEnabled });
  if (!javaScriptEnabled) markUnscripted(context);
  return { context, page: await context.newPage() };
}

async function scripted(page: Page) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
}

// Every native question the page asks, dismissed. Leaving asks in the
// site's own popup (answerLeave), so a spec expects this to stay empty.
function recordQuestions(page: Page) {
  const asked: string[] = [];
  page.on('dialog', async (dialog) => {
    asked.push(`${dialog.type()}: ${dialog.message()}`);
    await dialog.dismiss();
  });
  return { asked };
}

// Whether the site's own leave question ever opened in this tab, on any page it
// has shown. A check made after a navigation has finished reads the next
// document and cannot fail, so this records from the first document on, into
// sessionStorage (which survives the navigation) and is read afterwards.
async function watchLeaveDialog(page: Page) {
  await page.addInitScript(() => {
    const armedProbe = () => {
      try {
        sessionStorage.setItem('e2eLeaveProbe', '1');
        sessionStorage.removeItem('e2eLeaveProbe');
        return true;
      } catch {
        return false;
      }
    };
    const note = () => {
      try {
        sessionStorage.setItem('e2eLeaveOpened', '1');
      } catch {
        /* storage unavailable: the armed flag below is then never set, and the read asserts it */
      }
    };
    new MutationObserver((records) => {
      for (const record of records) {
        const target = record.target as Element;
        if (target.id === 'leave-dialog' && target.hasAttribute('open')) note();
      }
    }).observe(document, { attributes: true, attributeFilter: ['open'], subtree: true });
    // Set only once the observer is installed and storage accepted a write, so
    // a watcher that could not record reads as broken, not as "never opened".
    (window as unknown as { __ntrLeaveWatchArmed?: boolean }).__ntrLeaveWatchArmed = armedProbe();
  });
}

async function leaveDialogEverOpened(page: Page): Promise<boolean> {
  const armed = await page.evaluate(
    () => (window as unknown as { __ntrLeaveWatchArmed?: boolean }).__ntrLeaveWatchArmed === true,
  );
  expect(armed, 'the leave-dialog watcher is armed on this page').toBe(true);
  return page.evaluate(() => sessionStorage.getItem('e2eLeaveOpened') === '1');
}

// As the coach: a new robot, saved as a draft (Not on site). Returns its
// editor's path.
async function newRobot(page: Page, name: string, slug: string) {
  await gotoSettled(page, '/admin/robots');
  await clickSettled(page, '#new-robot');
  await page.waitForURL(/\/admin\/robots\/\d+$/);
  const path = new URL(page.url()).pathname;
  await gotoSettled(page, path);
  await scripted(page);
  await setForm(page, [
    ['#robot-name', name],
    ['#robot-slug', slug],
  ]);
  await clickSettled(page, '#save-draft');
  await expect(page.locator('#robot-editor-live')).toHaveText('Saved.');
  return path;
}

async function openEditor(page: Page, path: string) {
  await gotoSettled(page, path);
  await scripted(page);
  await expect(page.locator('#editor-bar')).toBeVisible();
}

// Types `season` into the robot's editor and presses Preview.
async function previewTyping(page: Page, path: string, season: string) {
  await openEditor(page, path);
  await setForm(page, [['#robot-season', season]]);
  await clickSettled(page, '#preview-draft');
  await page.waitForURL(new RegExp(`${path}/preview/unsaved$`));
  await expect(page.locator('#unsaved-bar-heading')).toHaveText("You're previewing unsaved changes.");
}

test.describe('Preview unsaved changes', () => {
  let coach: Account;
  let drafter: Account;

  test.afterAll(async ({ browser }) => {
    test.setTimeout(60_000 + members.count() * 8_000);
    await members.deleteAll(browser);
  });

  test('the preview-unsaved admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(previewUnsavedAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, previewUnsavedAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, previewUnsavedAdminCredentials);
    await page.context().storageState({ path: previewUnsavedAdminStateFile });
  });

  test('a coach and a drafter are made and signed in once', async ({ browser }) => {
    test.setTimeout(120_000);
    coach = await members.create(browser, 'coach', 'Coach');
    drafter = await members.create(browser, 'ava');
    const admin = await members.adminPage(browser);
    try {
      const id = await openManagePage(admin.page, drafter.username);
      await clickSettled(admin.page, `#content-drafter-${id}`);
      await expect(manageStatus(admin.page)).toContainText('can now draft site content.');
    } finally {
      await admin.context.close();
    }
    for (const [who, account] of [
      ['coach', coach],
      ['drafter', drafter],
    ] as const) {
      const context = await newContext(browser);
      try {
        const page = await context.newPage();
        await signIn(page, account);
        await context.storageState({ path: previewUnsavedStateFile(who) });
      } finally {
        await context.close();
      }
    }
  });

  test('the preview shows the typing under its bar, survives a reload, and both ways back restore the typing', async ({
    browser,
  }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const coachSide = await as(browser, 'coach');
    const { context, page } = await as(browser, 'drafter');
    const questions = recordQuestions(page);
    await watchLeaveDialog(page);
    let path = '';
    try {
      path = await newRobot(coachSide.page, `E2E Preview Robot ${stamp}`, `e2e-pvu-show-${stamp}`);
      const typed = `Typed season ${stamp}`;
      await previewTyping(page, path, typed);

      // The copy drawn as the robot's page, under the bar.
      await expect(page.locator('main')).toContainText(typed);
      await expect(page.locator('#unsaved-back')).toHaveText('Back to editing');
      await expect(page.locator('#unsaved-save')).toHaveText('Save draft');
      // A drafter saves; publishing is a coach's.
      await expect(page.locator('#unsaved-publish')).toHaveCount(0);

      // A reload still draws the copy: the address names the robot, the
      // sign-in names the person. Scanned after it: a page reached in the
      // session keeps the first document's skip-link base (known-issues).
      await reloadSettled(page);
      await expect(page.locator('#unsaved-bar-heading')).toHaveText("You're previewing unsaved changes.");
      await expect(page.locator('main')).toContainText(typed);
      await scanBothSchemes(page, 'the preview of unsaved changes');

      // Back to editing: no question, and the typing is back.
      await clickSettled(page, '#unsaved-back');
      await page.waitForURL(new RegExp(`${path}$`));
      await scripted(page);
      await expect(page.locator('#robot-season')).toHaveValue(typed);
      await expect(page.locator('#unsaved-note-text')).toContainText("They're not in the draft yet.");
      // Restored, with nothing typed since: still a change (the server's
      // mark), so Save draft is offered though no field differs from what
      // the page loaded with.
      await expect(page.locator('#save-draft')).toBeEnabled();
      await expect(page.locator('#editor-bar-status')).toHaveText('Unsaved changes');

      // The browser's Back from the preview: no question either.
      await clickSettled(page, '#preview-draft');
      await page.waitForURL(new RegExp(`${path}/preview/unsaved$`));
      await expect(page.locator('main')).toContainText(typed);
      await page.goBack();
      await expect(page).toHaveURL(new RegExp(`${path}$`));
      await expect(page.locator('#robot-season')).toHaveValue(typed);
      expect(questions.asked).toEqual([]);
      expect(await leaveDialogEverOpened(page), 'the leave question opened').toBe(false);

      // Another person opening the address sees no copy of theirs.
      const other = await coachSide.context.newPage();
      await gotoSettled(other, `${path}/preview/unsaved`);
      await expect(other.locator('#unsaved-bar-text')).toHaveText('There are no unsaved changes to preview.');
      await expect(other.locator('main')).not.toContainText(typed);
      await other.close();
    } finally {
      try {
        if (path) await deleteRobotAt(coachSide.page, path);
      } finally {
        await coachSide.context.close();
        await context.close();
      }
    }
  });

  test('a link off the preview asks first; declined it stays, confirmed the copy is gone', async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const coachSide = await as(browser, 'coach');
    const { context, page } = await as(browser, 'drafter');
    const questions = recordQuestions(page);
    let path = '';
    try {
      path = await newRobot(coachSide.page, `E2E Leave Robot ${stamp}`, `e2e-pvu-leave-${stamp}`);
      const typed = `Left behind ${stamp}`;
      await previewTyping(page, path, typed);

      // Keep editing: still the preview of the copy.
      await page.locator('a.site-brand').click();
      await answerLeave(page, 'keep');
      await expect(page).toHaveURL(new RegExp(`${path}/preview/unsaved$`));
      await expect(page.locator('main')).toContainText(typed);

      // Confirmed toward another site: the server refuses to go there, so
      // the copy stays and the page is marked dirty again (the browser had
      // cleared its marks), and the next link still asks.
      await page.evaluate(() => {
        const link = document.createElement('a');
        link.id = 'e2e-offsite';
        link.href = 'https://example.invalid/';
        link.textContent = 'Elsewhere';
        document.querySelector('main')!.appendChild(link);
      });
      await page.locator('#e2e-offsite').click();
      await answerLeave(page, 'discard');
      await expect(page.locator('#unsaved-preview')).toHaveAttribute('data-dirty', '1');
      await expect(page).toHaveURL(new RegExp(`${path}/preview/unsaved$`));
      await expect(page.locator('main')).toContainText(typed);

      // Discard: the site's home page, and the copy discarded.
      await page.locator('a.site-brand').click();
      await answerLeave(page, 'discard');
      await page.waitForURL((url) => !url.pathname.startsWith('/admin'));
      // Asked in the site's popup every time, never the browser's.
      expect(questions.asked).toEqual([]);

      await openEditor(page, path);
      await expect(page.locator('#unsaved-note')).toHaveCount(0);
      await expect(page.locator('#robot-season')).toHaveValue('');
      await expect(page.locator('#editor-bar-status')).toHaveText('No unsaved changes');
    } finally {
      try {
        if (path) await deleteRobotAt(coachSide.page, path);
      } finally {
        await coachSide.context.close();
        await context.close();
      }
    }
  });

  test('Save draft from the preview: the bar says so, and the drafts list gains it', async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const name = `E2E Saved Preview Robot ${stamp}`;
    const coachSide = await as(browser, 'coach');
    const { context, page } = await as(browser, 'drafter');
    const questions = recordQuestions(page);
    await watchLeaveDialog(page);
    let path = '';
    try {
      path = await newRobot(coachSide.page, name, `e2e-pvu-save-${stamp}`);
      const typed = `Saved from the preview ${stamp}`;
      await previewTyping(page, path, typed);

      await clickSettled(page, '#unsaved-save');
      await expect(page.locator('#unsaved-preview-live')).toHaveText('Saved as the draft.');
      await expect(page.locator('#unsaved-bar-heading')).toHaveCount(0);
      await expect(page.locator('#preview-note h2')).toHaveText('Preview of a draft — not on the site');
      await expect(page.locator('main')).toContainText(typed);

      // Clean now: leaving asks nothing.
      await page.locator('a.site-brand').click();
      await page.waitForURL((url) => !url.pathname.startsWith('/admin'));
      expect(questions.asked).toEqual([]);
      expect(await leaveDialogEverOpened(page), 'the leave question opened').toBe(false);

      await gotoSettled(page, '/admin/worklists/drafts');
      await expect(page.locator(`main a[href$="${path}"]`)).toHaveCount(1);
      await openEditor(page, path);
      await expect(page.locator('#unsaved-note')).toHaveCount(0);
      await expect(page.locator('#robot-season')).toHaveValue(typed);
    } finally {
      try {
        if (path) await deleteRobotAt(coachSide.page, path);
      } finally {
        await coachSide.context.close();
        await context.close();
      }
    }
  });

  test("a coach's Publish… from the preview puts the typing on the site", async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-pvu-pub-${stamp}`;
    const { context, page } = await as(browser, 'coach');
    const visitor = await newContext(browser);
    let path = '';
    try {
      path = await newRobot(page, `E2E Published Preview Robot ${stamp}`, slug);
      const typed = `Published from the preview ${stamp}`;
      await previewTyping(page, path, typed);
      await reloadSettled(page);

      await clickSettled(page, '#unsaved-publish');
      await expect(page.locator('dialog#editor-dialog[open] #publish-confirm')).toBeVisible();
      await expect(page.locator('#unsaved-preview-live')).toHaveText('Saved as the draft.');
      await scanBothSchemes(page, 'Publish from the preview of unsaved changes');
      await clickSettled(page, '#publish-confirm');
      await expect(page.locator('#unsaved-preview-live')).toContainText('Published');

      const visit = await visitor.newPage();
      const response = await gotoSettled(visit, `/robots/${slug}`);
      expect(response?.status()).toBe(200);
      await expect(visit.locator('main')).toContainText(typed);
    } finally {
      try {
        if (path) await deleteRobotAt(page, path);
      } finally {
        await visitor.close();
        await context.close();
      }
    }
  });

  test("without JavaScript the Preview button, the preview's Save draft and a coach's Publish work", async ({
    browser,
  }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-pvu-nojs-${stamp}`;
    const coachSide = await as(browser, 'coach');
    const drafterSide = await as(browser, 'drafter', false);
    const coachPlain = await as(browser, 'coach', false);
    const visitor = await newContext(browser);
    let path = '';
    try {
      path = await newRobot(coachSide.page, `E2E No-script Preview Robot ${stamp}`, slug);

      // The drafter: Preview is a submit; the preview's Save draft too.
      const page = drafterSide.page;
      await gotoSettled(page, path);
      const drafted = `Drafted without scripts ${stamp}`;
      await submitForm(page, [['#robot-season', drafted]], '#preview-draft');
      await expect(page).toHaveURL(new RegExp(`${path}/preview/unsaved$`));
      await expect(page.locator('#unsaved-bar-heading')).toHaveText("You're previewing unsaved changes.");
      await expect(page.locator('main')).toContainText(drafted);
      await clickSettled(page, '#unsaved-save');
      await expect(page.locator('#unsaved-preview-live')).toHaveText('Saved as the draft.');
      await expect(page.locator('main')).toContainText(drafted);

      // The coach: Publish… asks in the bar, and the confirm publishes.
      const coach = coachPlain.page;
      await gotoSettled(coach, path);
      const published = `Published without scripts ${stamp}`;
      await submitForm(coach, [['#robot-season', published]], '#preview-draft');
      await expect(coach).toHaveURL(new RegExp(`${path}/preview/unsaved$`));
      await clickSettled(coach, '#unsaved-publish');
      await expect(coach.locator('#editor-confirm')).toContainText('Publish this robot?');
      await clickSettled(coach, '#publish-confirm');
      await expect(coach.locator('#unsaved-preview-live')).toContainText('Published');

      const visit = await visitor.newPage();
      const response = await gotoSettled(visit, `/robots/${slug}`);
      expect(response?.status()).toBe(200);
      await expect(visit.locator('main')).toContainText(published);
    } finally {
      try {
        if (path) await deleteRobotAt(coachSide.page, path);
      } finally {
        await coachSide.context.close();
        await drafterSide.context.close();
        await coachPlain.context.close();
        await visitor.close();
      }
    }
  });
  test('an editor restored from a copy asks nothing on leaving until something new is typed', async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const coachSide = await as(browser, 'coach');
    const { context, page } = await as(browser, 'drafter');
    const questions = recordQuestions(page);
    await watchLeaveDialog(page);
    let path = '';
    try {
      path = await newRobot(coachSide.page, `E2E Restored Robot ${stamp}`, `e2e-pvu-restored-${stamp}`);
      const typed = `Restored ${stamp}`;
      await previewTyping(page, path, typed);

      // Opened again: the copy is in the form, dirty (Save draft offered),
      // and a link off the page leaves without a question: the copy is stored.
      await openEditor(page, path);
      await expect(page.locator('#robot-season')).toHaveValue(typed);
      await expect(page.locator('#robot-editor-form')).toHaveAttribute('data-dirty', '1');
      await expect(page.locator('#robot-editor-form')).toHaveAttribute('data-dirty-kept', 'restored');
      await expect(page.locator('#save-draft')).toBeEnabled();
      await page.locator('a.site-brand').click();
      await page.waitForURL((url) => !url.pathname.startsWith('/admin'));
      expect(questions.asked).toEqual([]);
      expect(await leaveDialogEverOpened(page), 'the leave question opened').toBe(false);

      // The copy is still there; typing something new makes leaving ask.
      await openEditor(page, path);
      await expect(page.locator('#unsaved-note')).toBeVisible();
      await page.locator('#robot-season').fill(`${typed}, and more`);
      await expect(page.locator('#robot-editor-form')).not.toHaveAttribute('data-dirty-kept', 'restored');
      await page.locator('a.site-brand').click();
      await answerLeave(page, 'keep');
      await expect(page).toHaveURL(new RegExp(`${path}$`));
      expect(questions.asked).toEqual([]);
    } finally {
      try {
        if (path) await deleteRobotAt(coachSide.page, path);
      } finally {
        await coachSide.context.close();
        await context.close();
      }
    }
  });

  test("deleting an account takes its copies along, and a tray photo only a copy used can be deleted", async ({
    browser,
  }) => {
    test.setTimeout(180_000);
    const stamp = Date.now().toString(36);
    const alt = `A photo kept in a copy ${stamp}`;
    // A drafter of this test's own, whose account is deleted below.
    const leaver = await members.create(browser, 'leaver');
    const admin = await members.adminPage(browser);
    const coachSide = await as(browser, 'coach');
    const leaverContext = await newContext(browser);
    let path = '';
    let photo: { key: string; file: string } | undefined;
    try {
      const id = await openManagePage(admin.page, leaver.username);
      await clickSettled(admin.page, `#content-drafter-${id}`);
      await expect(manageStatus(admin.page)).toContainText('can now draft site content.');
      const page = await leaverContext.newPage();
      await signIn(page, leaver);
      path = await newRobot(coachSide.page, `E2E Leaver Robot ${stamp}`, `e2e-pvu-leaver-${stamp}`);

      // The drafter: a tray photo, placed as the hero and only previewed, so
      // it is held by their unsaved copy and nothing else.
      await uploadToTray(page, 'leaver.jpg');
      photo = newestTrayPhotoOf(leaver.username);
      await openEditor(page, path);
      await clickSettled(page, '#robot-hero-asset-key-choose');
      await placeFromTray(page, photo.key, alt);
      await clickSettled(page, '#preview-draft');
      await page.waitForURL(new RegExp(`${path}/preview/unsaved$`));
      await expect(page.locator('#unsaved-bar-heading')).toHaveText("You're previewing unsaved changes.");

      // The coach: in use, by nobody named, so it cannot be deleted.
      await gotoSettled(coachSide.page, '/admin/photos');
      const card = trayCard(coachSide.page, photo.file);
      await expect(card.locator('[id^="photo-uses-"]')).toHaveText(/^Used in someone's unsaved changes to the robot /);
      await expect(card.locator('button[id^="photo-delete-"]')).toHaveCount(0);

      // The account is deleted through Manage: its copy goes with it.
      await deleteAccountIfPresent(admin.page, leaver.username);
      await gotoSettled(coachSide.page, '/admin/photos');
      await expect(card.locator('[id^="photo-uses-"]')).toHaveText('Not used in a draft');
      await deleteTrayPhoto(coachSide.page, photo.file);
      await expect(trayCard(coachSide.page, photo.file)).toHaveCount(0);
      photo = undefined;
    } finally {
      try {
        if (path) await deleteRobotAt(coachSide.page, path);
        if (photo) await deleteTrayPhoto(coachSide.page, photo.file);
      } finally {
        await leaverContext.close();
        await coachSide.context.close();
        await admin.context.close();
      }
    }
  });
});
