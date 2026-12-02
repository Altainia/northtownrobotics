import { test, expect, type Browser, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  pageDraftsAdminClaimLinkFile,
  pageDraftsAdminCredentials,
  pageDraftsAdminStateFile,
} from '../playwright.config';
import { CLAIM_LINK, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import { clickSettled, gotoSettled, setForm, submitForm } from '../wt-helpers';

// The page editor on drafts (drafts spec §3, §7): Save draft writes the
// page's draft and never the live page; the bar's controls follow what is
// unsaved; Add section keeps what was typed; a drafter has no Publish; leaving
// with unsaved changes asks; and the same Save draft works without JavaScript.
//
// On the seeded FRC page, which this spec alone drafts: afterAll discards the
// draft, so the page is as it was for every other spec. Serial, retries 0: the
// first test spends this file's own single-use claim link.
test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-page-drafts-secret';
const members = freshMembers({ prefix: 'e2e-pdraft-', adminStateFile: pageDraftsAdminStateFile, password: PASSWORD });
const EDITOR = '/admin/pages/frc';

async function signIn(page: Page, who: { username: string; password: string }) {
  await gotoSettled(page, '/members');
  await submitForm(
    page,
    [
      ['#signin-username', who.username],
      ['#signin-password', who.password],
    ],
    '.button-primary',
  );
  await expect(page.locator('.account-panel')).toBeVisible();
}

async function openEditor(page: Page) {
  await gotoSettled(page, EDITOR);
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await expect(page.locator('#editor-bar')).toBeVisible();
}

// A student the admin has granted "May draft site content".
async function drafterAccount(browser: Browser) {
  const member = await members.create(browser, 'ava');
  const admin = await members.adminPage(browser);
  try {
    const id = await openManagePage(admin.page, member.username);
    await clickSettled(admin.page, `#content-drafter-${id}`);
    await expect(manageStatus(admin.page)).toContainText('can now draft site content.');
  } finally {
    await admin.context.close();
  }
  return member;
}

test.describe('Page drafts', () => {
  let coach: { username: string; password: string };
  let drafter: { username: string; password: string };
  const drafted = `FRC drafted ${Date.now().toString(36)}`;

  test.afterAll(async ({ browser }) => {
    test.setTimeout(60_000 + members.count() * 8_000);
    if (coach) {
      const context = await newContext(browser);
      const page = await context.newPage();
      try {
        await signIn(page, coach);
        await openEditor(page);
        if ((await page.locator('#discard-draft').count()) > 0) {
          await clickSettled(page, '#discard-draft');
          await clickSettled(page, '#discard-draft-confirm');
          await expect(page.locator('#discard-draft')).toHaveCount(0);
        }
      } finally {
        await context.close();
      }
    }
    await members.deleteAll(browser);
  });

  test('the page-drafts admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(pageDraftsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, pageDraftsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, pageDraftsAdminCredentials);
    await page.context().storageState({ path: pageDraftsAdminStateFile });
  });

  test('a coach and a drafter are made', async ({ browser }) => {
    test.setTimeout(120_000);
    coach = await members.create(browser, 'coach', 'Coach');
    drafter = await drafterAccount(browser);
  });

  test('Save draft follows the typing, writes the draft and leaves the live page alone', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    const visitor = await newContext(browser);
    try {
      await signIn(page, coach);
      await openEditor(page);
      const original = await page.locator('#page-title').inputValue();

      // Nothing unsaved: Save draft is disabled, and Publish has nothing to
      // publish. A page load, not an Ajax link: the bar's behaviour must not
      // depend on anything defined only by an update (CLAUDE.md, JSlot).
      await expect(page.locator('#save-draft')).toBeDisabled();
      await expect(page.locator('#save-draft')).toHaveText('Save draft');
      await expect(page.locator('#publish-page')).toBeDisabled();
      await expect(page.locator('#publish-page')).toHaveText('Publish…');
      await expect(page.locator('#page-published')).toHaveCount(0);

      await setForm(page, [['#page-title', drafted]]);
      await expect(page.locator('#save-draft')).toBeEnabled();
      await expect(page.locator('#publish-page')).toHaveText('Save & publish…');
      await expect(page.locator('#editor-bar-status')).toHaveText('Unsaved changes');

      await page.locator('#save-draft').click();
      await expect(page.locator('#page-editor-live')).toHaveText('Saved.');
      await expect(page.locator('#save-draft')).toBeDisabled();
      await expect(page.locator('#save-draft')).toHaveText('Saved ✓');
      await expect(page.locator('#publish-page')).toHaveText('Publish draft…');
      await expect(page.locator('#publish-page')).toBeEnabled();
      await expect(page.locator('#editor-bar-status')).toContainText('Saved by you');
      await expect(page.locator('#draft-banner')).toContainText('The live page has not changed.');
      await expect(page.locator('#discard-draft')).toBeVisible();

      // The next change takes "Saved ✓" away again.
      await setForm(page, [['#page-nav-label', 'FRC']]);
      await expect(page.locator('#save-draft')).toHaveText('Save draft');
      await expect(page.locator('#save-draft')).toBeEnabled();

      // A visitor sees the live page.
      const v = await visitor.newPage();
      await gotoSettled(v, '/frc');
      await expect(v.locator('h1')).toHaveText(original);

      // Preview shows the draft (a page link: a plain navigation).
      await gotoSettled(page, '/admin/pages/frc/preview');
      await expect(page.locator('#preview-note')).toContainText('Preview of a draft');
      await expect(page.locator('h1.page-title')).toHaveText(drafted);
    } finally {
      await context.close();
      await visitor.close();
    }
  });

  test('Add section keeps what was typed in another section', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      await signIn(page, coach);
      await openEditor(page);
      const body = page.locator('textarea[id^="section-"][id$="-body"]').first();
      const bodyId = await body.getAttribute('id');
      const added = page.locator('select[id^="section-new-"][id$="-type"]');
      const before = await added.count();

      await setForm(page, [[`#${bodyId}`, 'Typed into a section, not yet saved']]);
      await clickSettled(page, '#add-section');
      await expect(page.locator('#page-editor-live')).toContainText('Added a section to the draft.');
      await expect(added).toHaveCount(before + 1);
      await expect(page.locator(`#${bodyId}`)).toHaveValue('Typed into a section, not yet saved');
      // Saved into the draft with the new section: nothing is left unsaved.
      await expect(page.locator('#save-draft')).toBeDisabled();
    } finally {
      await context.close();
    }
  });

  test('a drafter has Save draft and Preview but no Publish, Unpublish or Delete page', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      await signIn(page, drafter);
      await openEditor(page);
      await expect(page.locator('#save-draft')).toBeVisible();
      await expect(page.locator('#preview-draft')).toBeVisible();
      await expect(page.locator('#publish-page')).toHaveCount(0);
      await expect(page.locator('#unpublish-page')).toHaveCount(0);
      await expect(page.locator('#delete-page')).toHaveCount(0);
      await expect(page.locator('#this-page')).toContainText('This page is live on the site.');
    } finally {
      await context.close();
    }
  });

  test('leaving with unsaved changes asks first', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      await signIn(page, coach);
      await openEditor(page);
      await setForm(page, [['#page-meta-description', 'Typed and never saved']]);

      // An admin tab moves this session in place (no unload): it asks, and
      // declining stays on the editor with the typing intact.
      const tab = page.locator('a[data-in-session]').filter({ hasText: 'Robots' }).first();
      const asked = new Promise<string>((resolve) => {
        page.once('dialog', async (dialog) => {
          resolve(`${dialog.type()}: ${dialog.message()}`);
          await dialog.dismiss();
        });
      });
      await tab.click();
      expect(await asked).toBe("confirm: Discard what you've entered?");
      await expect(page.locator('#page-meta-description')).toHaveValue('Typed and never saved');
      await expect(page).toHaveURL(/\/admin\/pages\/frc$/);

      // Any other way out: the browser's own Leave page? prompt.
      const unload = new Promise<string>((resolve) => {
        page.once('dialog', async (dialog) => {
          resolve(dialog.type());
          await dialog.accept();
        });
      });
      await page.close({ runBeforeUnload: true });
      expect(await unload).toBe('beforeunload');
    } finally {
      await context.close();
    }
  });

  test('a header link and Back ask too; declining keeps the typing, accepting leaves', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    // The next dialog's "type: message", answered as asked.
    const answer = (accept: boolean) =>
      new Promise<string>((resolve) => {
        page.once('dialog', async (dialog) => {
          resolve(`${dialog.type()}: ${dialog.message()}`);
          await (accept ? dialog.accept() : dialog.dismiss());
        });
      });
    const QUESTION = "confirm: Discard what you've entered?";
    const typed = 'Typed, then a way out of the page';
    try {
      await signIn(page, coach);
      await gotoSettled(page, '/admin');
      await openEditor(page);
      await setForm(page, [['#page-meta-description', typed]]);

      // A main-navigation link: a Wt internal-path link, followed in this
      // session with no unload, so beforeunload never fires for it.
      const nav = page.locator('#site-nav a[data-slug="frc"]');
      let asked = answer(false);
      await nav.click();
      expect(await asked).toBe(QUESTION);
      await expect(page).toHaveURL(/\/admin\/pages\/frc$/);
      await expect(page.locator('#page-meta-description')).toHaveValue(typed);

      // Back, declined: still here, still typed.
      asked = answer(false);
      await page.evaluate(() => window.history.back());
      expect(await asked).toBe(QUESTION);
      await expect(page).toHaveURL(/\/admin\/pages\/frc$/);
      await expect(page.locator('#page-meta-description')).toHaveValue(typed);
      await expect(page.locator('#editor-bar-status')).toHaveText('Unsaved changes');

      // Back, accepted: the page before the editor, with no second question.
      asked = answer(true);
      await page.evaluate(() => window.history.back());
      expect(await asked).toBe(QUESTION);
      await expect(page).toHaveURL(/\/admin$/);

      // The header link, accepted: it navigates.
      await openEditor(page);
      await setForm(page, [['#page-meta-description', typed]]);
      asked = answer(true);
      await page.locator('.site-brand').click();
      expect(await asked).toBe(QUESTION);
      await expect(page).toHaveURL(/\/$/);
      await expect(page.locator('#editor-bar')).toHaveCount(0);
    } finally {
      await context.close();
    }
  });

  test('without JavaScript Save draft is always enabled and saves a draft', async ({ browser }) => {
    const context = await newContext(browser, false);
    const page = await context.newPage();
    const words = `Saved without scripts ${Date.now().toString(36)}`;
    try {
      await signIn(page, coach);
      await gotoSettled(page, EDITOR);
      await expect(page.locator('#save-draft')).toBeEnabled();
      await expect(page.locator('#publish-page')).toHaveText('Publish…');
      await submitForm(page, [['#page-meta-description', words]], '#save-draft');
      await expect(page.locator('#page-editor-live')).toHaveText('Saved.');
      await gotoSettled(page, EDITOR);
      await expect(page.locator('#page-meta-description')).toHaveValue(words);
      await expect(page.locator('#draft-banner')).toBeVisible();

      // A confirmation is part of the page: Keep editing leaves the draft.
      await clickSettled(page, '#discard-draft');
      await expect(page.locator('#editor-confirm')).toContainText('Discard this draft? The live page is not affected.');
      await clickSettled(page, '#confirm-keep');
      await expect(page.locator('#editor-confirm')).toHaveCount(0);
      await expect(page.locator('#draft-banner')).toBeVisible();
    } finally {
      await context.close();
    }
  });
});
