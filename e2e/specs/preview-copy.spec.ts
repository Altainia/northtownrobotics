import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  previewCopyAdminClaimLinkFile,
  previewCopyAdminCredentials,
  previewCopyAdminStateFile,
  previewCopyStateFile,
} from '../playwright.config';
import { CLAIM_LINK, deleteAccountIfPresent, manageStatus, openManagePage } from '../accounts';
import { deleteTrayPhoto, newestTrayPhotoOf, placeFromTray, trayCard, uploadToTray } from '../draft-fixtures';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import {
  clickSettled,
  gotoSettled,
  markUnscripted,
  reloadSettled,
  setForm,
  submitForm,
} from '../wt-helpers';
import { deleteRobotAt } from '../robot-editor';
import { scanBothSchemes } from '../axe-scan';
import { expectToast } from '../toasts';

// The preview of a person's own working copy (working-copy spec): an
// editor's Preview stores the typing as the person's working copy and opens
// /admin/<kind>/<id>/preview, which draws that copy under "Preview of your
// changes — not on the site" and Back to the editor; with no copy, the draft,
// else the item as it stands. There is nothing to save or publish on it and
// nothing to lose by leaving it: the copy is stored, so no link, reload or
// Back asks anything. /preview/unsaved, its old address, is the 404.
//
// Every robot here is one the test makes and deletes, which ends every copy of
// it. Every account signs in once and each test opens a browser from that
// saved sign-in. Serial, retries 0: the first test spends this file's own
// single-use claim link.
test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-preview-copy-secret';
const members = freshMembers({ prefix: 'e2e-pvc-', adminStateFile: previewCopyAdminStateFile, password: PASSWORD });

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
  const context = await browser.newContext({ storageState: previewCopyStateFile(who), javaScriptEnabled });
  if (!javaScriptEnabled) markUnscripted(context);
  return { context, page: await context.newPage() };
}

async function scripted(page: Page) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
}

// Every native question the page asks, dismissed. Leaving asks in the
// site's own popup, so a spec expects this to stay empty.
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
  await expectToast(page, 'Submitted for review.');
  return path;
}

async function openEditor(page: Page, path: string) {
  await gotoSettled(page, path);
  await scripted(page);
  await expect(page.locator('#editor-bar')).toBeVisible();
}

const NOTE_COPY = 'Preview of your changes — not on the site';
const NOTE_DRAFT = 'Preview of a draft — not on the site';

// Types `season` into the robot's editor and presses Preview.
async function previewTyping(page: Page, path: string, season: string) {
  await openEditor(page, path);
  await setForm(page, [['#robot-season', season]]);
  await clickSettled(page, '#preview-draft');
  await page.waitForURL(new RegExp(`${path}/preview$`));
  await expect(page.locator('#preview-note h2')).toHaveText(NOTE_COPY);
}

test.describe("Preview of a person's own copy", () => {
  let coach: Account;
  let drafter: Account;

  test.afterAll(async ({ browser }) => {
    test.setTimeout(60_000 + members.count() * 8_000);
    await members.deleteAll(browser);
  });

  test('the preview-copy admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(previewCopyAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, previewCopyAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, previewCopyAdminCredentials);
    await page.context().storageState({ path: previewCopyAdminStateFile });
  });

  test('a coach and a drafter are made and signed in once', async ({ browser }) => {
    test.setTimeout(120_000);
    coach = await members.create(browser, 'coach', 'Coach');
    drafter = await members.create(browser, 'ava');
    const admin = await members.adminPage(browser);
    try {
      const id = await openManagePage(admin.page, drafter.username);
      await clickSettled(admin.page, `#content-drafter-switch-${id}`);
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
        await context.storageState({ path: previewCopyStateFile(who) });
      } finally {
        await context.close();
      }
    }
  });

  test('Preview shows your typing, survives a reload, and every way off it asks nothing and keeps the typing', async ({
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
      path = await newRobot(coachSide.page, `E2E Preview Robot ${stamp}`, `e2e-pvc-show-${stamp}`);
      const typed = `Typed season ${stamp}`;
      await previewTyping(page, path, typed);

      // The copy drawn as the robot's page, under the note; nothing to save,
      // publish or answer on it.
      await expect(page.locator('main')).toContainText(typed);
      await expect(page.locator('#preview-back')).toHaveText('Back to the editor');
      await expect(page.locator('#unsaved-bar, #unsaved-save, #unsaved-publish')).toHaveCount(0);
      await expect(page.locator('[data-dirty-form]')).toHaveCount(0);

      // A reload still draws the copy: the address names the robot, the
      // sign-in names the person. Scanned after it: a page reached in the
      // session keeps the first document's skip-link base (known-issues).
      await reloadSettled(page);
      await expect(page.locator('#preview-note h2')).toHaveText(NOTE_COPY);
      await expect(page.locator('main')).toContainText(typed);
      await scanBothSchemes(page, 'the preview of your changes');

      // Back to the editor: the typing is there, stored.
      await clickSettled(page, '#preview-back');
      await page.waitForURL(new RegExp(`${path}$`));
      await scripted(page);
      await expect(page.locator('#robot-season')).toHaveValue(typed);
      await expect(page.locator('#unsaved-note-text')).toContainText("aren't submitted yet.");
      await expect(page.locator('#discard-mine')).toBeVisible();
      await expect(page.locator('#editor-bar-status')).toHaveText('All changes saved');

      // The browser's Back from the preview: the editor, with the typing.
      await clickSettled(page, '#preview-draft');
      await page.waitForURL(new RegExp(`${path}/preview$`));
      await expect(page.locator('main')).toContainText(typed);
      await page.goBack();
      await expect(page).toHaveURL(new RegExp(`${path}$`));
      await expect(page.locator('#robot-season')).toHaveValue(typed);

      // Any other link off the preview: no question, and the copy stays.
      await clickSettled(page, '#preview-draft');
      await page.waitForURL(new RegExp(`${path}/preview$`));
      await page.locator('a.site-brand').click();
      await page.waitForURL((url) => !url.pathname.startsWith('/admin'));
      await openEditor(page, path);
      await expect(page.locator('#robot-season')).toHaveValue(typed);
      expect(questions.asked).toEqual([]);
      expect(await leaveDialogEverOpened(page), 'the leave question opened').toBe(false);

      // Another person opening the address sees their own view (the coach
      // has no copy: the submitted draft), never this person's typing.
      const other = await coachSide.context.newPage();
      await gotoSettled(other, `${path}/preview`);
      await expect(other.locator('#preview-note h2')).toHaveText(NOTE_DRAFT);
      await expect(other.locator('main')).not.toContainText(typed);
      await other.close();

      // The old address of the preview of unsaved changes is the 404.
      const gone = await gotoSettled(page, `${path}/preview/unsaved`);
      expect(gone?.status()).toBe(404);
    } finally {
      try {
        if (path) await deleteRobotAt(coachSide.page, path);
      } finally {
        await coachSide.context.close();
        await context.close();
      }
    }
  });

  test('the banner previews the submitted draft while Preview shows your typing over it', async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const name = `E2E Banner Robot ${stamp}`;
    const coachSide = await as(browser, 'coach');
    const { context, page } = await as(browser, 'drafter');
    let path = '';
    try {
      path = await newRobot(coachSide.page, name, `e2e-pvc-banner-${stamp}`);
      const typed = `Typed over the draft ${stamp}`;
      await previewTyping(page, path, typed);

      await openEditor(page, path);
      const banner = page.locator('#draft-banner-preview');
      await expect(banner).toHaveText('Preview the draft');
      await expect(banner).toHaveAttribute('href', new RegExp(`${path}/preview/draft$`));
      await clickSettled(page, banner);
      await page.waitForURL(new RegExp(`${path}/preview/draft$`));
      await expect(page.locator('#preview-note h2')).toHaveText(NOTE_DRAFT);
      await expect(page.locator('main')).toContainText(name);
      await expect(page.locator('main')).not.toContainText(typed);
    } finally {
      try {
        if (path) await deleteRobotAt(coachSide.page, path);
      } finally {
        await coachSide.context.close();
        await context.close();
      }
    }
  });

  test('without JavaScript Preview stores the typing first and shows it', async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const coachSide = await as(browser, 'coach');
    const drafterSide = await as(browser, 'drafter', false);
    let path = '';
    try {
      path = await newRobot(coachSide.page, `E2E No-script Preview Robot ${stamp}`, `e2e-pvc-nojs-${stamp}`);

      const page = drafterSide.page;
      await gotoSettled(page, path);
      const drafted = `Previewed without scripts ${stamp}`;
      await submitForm(page, [['#robot-season', drafted]], '#preview-draft');
      await expect(page).toHaveURL(new RegExp(`${path}/preview$`));
      await expect(page.locator('#preview-note h2')).toHaveText(NOTE_COPY);
      await expect(page.locator('main')).toContainText(drafted);

      // Back to the editor is a plain link, and the editor loads the copy.
      await clickSettled(page, '#preview-back');
      await expect(page).toHaveURL(new RegExp(`${path}$`));
      await expect(page.locator('#robot-season')).toHaveValue(drafted);
      await expect(page.locator('#unsaved-note-text')).toContainText("aren't submitted yet.");
    } finally {
      try {
        if (path) await deleteRobotAt(coachSide.page, path);
      } finally {
        await coachSide.context.close();
        await drafterSide.context.close();
      }
    }
  });

  test('an editor restored from a copy asks nothing on leaving, before or after more typing', async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const coachSide = await as(browser, 'coach');
    const { context, page } = await as(browser, 'drafter');
    const questions = recordQuestions(page);
    await watchLeaveDialog(page);
    let path = '';
    try {
      path = await newRobot(coachSide.page, `E2E Restored Robot ${stamp}`, `e2e-pvc-restored-${stamp}`);
      const typed = `Restored ${stamp}`;
      await previewTyping(page, path, typed);

      // Opened again: the copy is in the form, and a link off the page
      // leaves without a question: the copy is stored.
      await openEditor(page, path);
      await expect(page.locator('#robot-season')).toHaveValue(typed);
      await expect(page.locator('#robot-editor-form')).toHaveAttribute('data-working-copy', '1');
      await page.locator('a.site-brand').click();
      await page.waitForURL((url) => !url.pathname.startsWith('/admin'));
      expect(questions.asked).toEqual([]);
      expect(await leaveDialogEverOpened(page), 'the leave question opened').toBe(false);

      // The copy is still there; typing something new and leaving at once:
      // the link waits for the store, then goes, asking nothing.
      await openEditor(page, path);
      await expect(page.locator('#unsaved-note')).toBeVisible();
      await page.locator('#robot-season').fill(`${typed}, and more`);
      await page.locator('a.site-brand').click();
      await page.waitForURL((url) => !url.pathname.startsWith('/admin'));
      expect(questions.asked).toEqual([]);
      expect(await leaveDialogEverOpened(page), 'the leave question opened').toBe(false);
      await openEditor(page, path);
      await expect(page.locator('#robot-season')).toHaveValue(`${typed}, and more`);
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
      await clickSettled(admin.page, `#content-drafter-switch-${id}`);
      await expect(manageStatus(admin.page)).toContainText('can now draft site content.');
      const page = await leaverContext.newPage();
      await signIn(page, leaver);
      path = await newRobot(coachSide.page, `E2E Leaver Robot ${stamp}`, `e2e-pvc-leaver-${stamp}`);

      // The drafter: a tray photo, placed as the hero and only previewed, so
      // it is held by their working copy and nothing else.
      await uploadToTray(page, 'leaver.jpg');
      photo = newestTrayPhotoOf(leaver.username);
      await openEditor(page, path);
      await clickSettled(page, '#robot-hero-asset-key-choose');
      await placeFromTray(page, photo.key, alt);
      await clickSettled(page, '#preview-draft');
      await page.waitForURL(new RegExp(`${path}/preview$`));
      await expect(page.locator('#preview-note h2')).toHaveText(NOTE_COPY);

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
