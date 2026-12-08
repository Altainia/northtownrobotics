import { test, expect, type Browser, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';
import { join as joinPath } from 'node:path';

import {
  mediaDir,
  pageDraftsAdminClaimLinkFile,
  pageDraftsAdminCredentials,
  pageDraftsAdminStateFile,
} from '../playwright.config';
import { CLAIM_LINK, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import {
  answerLeave,
  clickSettled,
  gotoSettled,
  nativeDialogs,
  setForm,
  submitForm,
  waitForDomQuiet,
} from '../wt-helpers';
import { newestTrayPhotoOf } from '../draft-fixtures';
import { removeUnusedImage } from '../media-cleanup';
import { placementWords, restorePlacementWords } from '../placement-words';
import { scanBothSchemes } from '../axe-scan';

// A 16 x 16 JPEG, for the tray.
const JPEG = Buffer.from(
  '/9j/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwzOko+MzZGNywtQFdBRkxOUlNSMj5aYVpQYEpRUk//wAALCAAQABABAREA/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/9oACAEBAAA/APMKKKK//9k=',
  'base64',
);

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
    'main .button-primary',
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

// A photo in the tray, uploaded by whoever `page` is signed in as; scripted
// or not, the Photos tab's own form.
async function uploadToTray(page: Page, name: string) {
  await gotoSettled(page, '/admin/photos');
  await page.locator('#photo-tray-file-group input[type="file"]').setInputFiles({
    name,
    mimeType: 'image/jpeg',
    buffer: JPEG,
  });
  await clickSettled(page, '#photo-tray-submit');
  await expect(page.locator('#photo-tray-live')).toContainText('Added 1 photo.', { timeout: 20_000 });
}

// Deletes the tray photo stored as `file`, through the Photos tab (scripted).
async function deleteTrayPhoto(page: Page, file: string) {
  await gotoSettled(page, '/admin/photos');
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  const card = page.locator('li.photo-tray-card').filter({ has: page.locator(`img[src$="/${file}"]`) });
  if ((await card.count()) === 0) return;
  await clickSettled(page, card.locator('button[id^="photo-delete-"]'));
  await clickSettled(page, '#photo-delete-action');
  await expect(card).toHaveCount(0);
}

// The id of frc's first image-key field that names nothing.
async function emptyImageField(page: Page): Promise<string> {
  const id = await page.evaluate(() => {
    const inputs = Array.from(document.querySelectorAll<HTMLInputElement>('input[id^="section-"][id$="-asset-key"]'));
    return inputs.find((input) => input.value === '' && document.getElementById(`${input.id}-preview`))?.id ?? '';
  });
  expect(id, 'frc has an image section with no key').not.toBe('');
  return id;
}

// As the coach `page` is signed in as: a new page whose one section is a
// gallery naming `album`, published. Returns the page's first slug, for a
// cleanup that runs before the publish took.
async function publishGalleryPage(page: Page, fields: { slug: string; title: string; album: string }) {
  await gotoSettled(page, '/admin/pages');
  await clickSettled(page, '#new-page');
  await page.waitForURL(/\/admin\/pages\/new-page[^/]*$/);
  const live = new URL(page.url()).pathname.split('/').pop()!;
  await gotoSettled(page, `/admin/pages/${live}`);
  await clickSettled(page, '#add-section');
  await expect(page.locator('#section-new-1-type')).toBeVisible();
  await gotoSettled(page, `/admin/pages/${live}`);
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await setForm(page, [
    ['#page-slug', fields.slug],
    ['#page-title', fields.title],
    ['#page-nav-label', fields.title],
    ['#section-new-1-type', { option: 'Gallery' }],
    ['#section-new-1-asset-key', fields.album],
  ]);
  await clickSettled(page, '#save-draft');
  await expect(page.locator('#page-editor-live')).toHaveText('Saved.');
  await clickSettled(page, '#publish-page');
  await clickSettled(page, '#publish-confirm');
  await expect(page.locator('#page-editor-live')).toContainText('Published.');
  return live;
}

// Deletes the page at `slug` through its editor, when it is there.
async function deletePageAt(page: Page, slug: string) {
  await gotoSettled(page, `/admin/pages/${slug}`);
  if ((await page.locator('#delete-page').count()) === 0) return;
  await clickSettled(page, '#delete-page');
  await clickSettled(page, '#delete-page-confirm');
  await page.waitForURL(/\/admin\/pages(\?|$)/);
  await waitForDomQuiet(page);
}

test.describe('Page drafts', () => {
  let coach: { username: string; password: string };
  // A second coach for the two-pages test: the server allows ten sign-ins per
  // username an hour, and `coach` already spends all ten in this file.
  let wordsCoach: { username: string; password: string };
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
    wordsCoach = await members.create(browser, 'words-coach', 'Coach');
    drafter = await drafterAccount(browser);
  });

  // Before any draft of frc exists, so the drafts list has nothing of frc's
  // in it to begin with (preview-unsaved spec).
  test('Preview keeps the typing as a private copy: no question, no draft, and Back brings it back', async ({
    browser,
  }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    const asked: string[] = [];
    page.on('dialog', async (dialog) => {
      asked.push(`${dialog.type()}: ${dialog.message()}`);
      await dialog.dismiss();
    });
    const typed = `Previewed, not saved ${Date.now().toString(36)}`;
    try {
      // As the drafter: this file already signs the coach in as many times
      // as a username may sign in in an hour.
      await signIn(page, drafter);
      await openEditor(page);
      const original = await page.locator('#page-meta-description').inputValue();
      await expect(page.locator('#discard-draft')).toHaveCount(0);
      await setForm(page, [['#page-meta-description', typed]]);
      await expect(page.locator('#editor-bar-status')).toHaveText('Unsaved changes');

      // Not leaving the work: no "Discard what you've entered?", no
      // browser prompt.
      await clickSettled(page, '#preview-draft');
      await page.waitForURL(/\/admin\/pages\/frc\/preview\/unsaved$/);
      expect(asked).toEqual([]);

      // Kept for this person only: no draft, so nothing in the drafts list.
      const other = await context.newPage();
      await gotoSettled(other, '/admin/worklists/drafts');
      await expect(other.locator('main a[href$="/admin/pages/frc"]')).toHaveCount(0);
      await other.close();

      // Back: the editor, with the typing, dirty, and the note.
      await page.evaluate(() => window.history.back());
      await expect(page).toHaveURL(/\/admin\/pages\/frc$/);
      await expect(page.locator('#unsaved-note-text')).toContainText("They're not in the draft yet.");
      await expect(page.locator('#page-meta-description')).toHaveValue(typed);
      await expect(page.locator('#editor-bar-status')).toHaveText('Unsaved changes');
      await expect(page.locator('#save-draft')).toBeEnabled();

      expect(asked).toEqual([]);

      // Discard them: asked first; the copy goes and the form is clean.
      await clickSettled(page, '#discard-unsaved');
      await expect(page.locator('dialog#editor-dialog[open]')).toContainText(
        'Discard your unsaved changes? The draft is not affected.',
      );
      await clickSettled(page, '#discard-unsaved-confirm');
      await expect(page.locator('#unsaved-note')).toHaveCount(0);
      await expect(page.locator('#page-meta-description')).toHaveValue(original);
      await expect(page.locator('#editor-bar-status')).toHaveText('No unsaved changes');
      await openEditor(page);
      await expect(page.locator('#unsaved-note')).toHaveCount(0);
      await expect(page.locator('#discard-draft')).toHaveCount(0);
    } finally {
      await context.close();
    }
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

      // The next change takes "Saved ✓" away again (a real one: the nav
      // label typed as it already is would be no change).
      await setForm(page, [['#page-nav-label', 'FRC team']]);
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

  // A change undone is no change (confirmation popups spec): typed and
  // erased without leaving the field, Save draft goes back to disabled. And
  // a toolbar press (ui::md_editor) is typing like any other.
  test('a section body typed and erased is no change, and its toolbar is typing: Save draft follows, Ctrl+Z undoes, Preview matches the page', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      // As the drafter: this file already signs the coach in as many times
      // as a username may sign in in an hour.
      await signIn(page, drafter);
      await openEditor(page);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const body = page.locator('textarea[id^="section-"][id$="-body"]').first();
      const loaded = await body.inputValue();
      await expect(page.locator('#save-draft')).toBeDisabled();
      await body.click();
      await body.press('ControlOrMeta+End');
      await body.press('x');
      await expect(page.locator('#save-draft')).toBeEnabled();
      await expect(page.locator('#editor-bar-status')).toHaveText('Unsaved changes');
      await body.press('Backspace');
      await expect(body).toHaveValue(loaded);
      await expect(page.locator('#save-draft')).toBeDisabled();
      await expect(page.locator('#editor-bar-status')).toHaveText('No unsaved changes');

      // A section body's Markdown toolbar (ui::md_editor), in the same
      // sign-in (this file is at the hourly cap): Quote is a change Save
      // draft follows and Ctrl+Z takes back, and the body's Preview is what
      // the public page draws for it.
      const mailBody = page.locator('textarea[id^="section-"][id$="-body"]', { hasText: 'Team e-mail' }).first();
      const id = await mailBody.getAttribute('id');
      const mailLoaded = await mailBody.inputValue();
      await expect(page.locator(`#${id}-toolbar[role="toolbar"] button[data-md-action]`)).toHaveCount(8);
      await expect(page.locator('#save-draft')).toBeDisabled();

      await mailBody.focus();
      await mailBody.evaluate((el) => (el as HTMLTextAreaElement).setSelectionRange(0, 0));
      await page.locator(`#${id}-quote`).click();
      await expect(mailBody).toHaveValue(`> ${mailLoaded}`);
      await expect(page.locator('#save-draft')).toBeEnabled();
      await page.keyboard.press('ControlOrMeta+z');
      await expect(mailBody).toHaveValue(mailLoaded);
      await expect(page.locator('#save-draft')).toBeDisabled();

      await clickSettled(page, `#${id}-preview-tab`);
      const previewed = page.locator(`#${id}-preview .md-preview-body`);
      await expect(previewed.locator('a[href^="mailto:"]')).toBeVisible();
      const html = await previewed.innerHTML();

      const visitor = await browser.newContext();
      try {
        const visit = await visitor.newPage();
        await gotoSettled(visit, '/frc');
        const drawn = visit.locator('main .prose', { hasText: 'Team e-mail' }).first();
        expect(await drawn.innerHTML()).toBe(html);
      } finally {
        await visitor.close();
      }
    } finally {
      await context.close();
    }
  });

  // The same for a section's image key, whose change the server hears of:
  // typed, left and typed back, Save draft goes back to disabled.
  test("a section's image key typed back is no change: Save draft is disabled again", async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      await signIn(page, drafter);
      await openEditor(page);
      const key = page.locator('input[id^="section-"][id$="-asset-key"]').first();
      const loaded = await key.inputValue();
      await expect(page.locator('#save-draft')).toBeDisabled();
      await key.click();
      await key.press('End');
      await key.press('x');
      await key.press('Tab');
      await waitForDomQuiet(page);
      await expect(page.locator('#save-draft')).toBeEnabled();
      await key.click();
      await key.press('End');
      await key.press('Backspace');
      await expect(key).toHaveValue(loaded);
      await key.press('Tab');
      await waitForDomQuiet(page);
      await expect(page.locator('#save-draft')).toBeDisabled();
      await expect(page.locator('#editor-bar-status')).toHaveText('No unsaved changes');
    } finally {
      await context.close();
    }
  });

  // A pick is a change the server marks: the picked key typed back to what
  // it was still leaves the draft to save.
  test("a picked section image typed back stays a change: Save draft stays enabled", async ({ browser }) => {
    // Its own account: `coach` is already near the sign-in cap of 10 an hour.
    test.setTimeout(120_000);
    const own = await members.create(browser, 'picker', 'Coach');
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      await signIn(page, own);
      await openEditor(page);
      const key = page.locator('input[id^="section-"][id$="-asset-key"]').first();
      const keyId = await key.getAttribute('id');
      const save = page.locator('#save-draft');
      const loaded = await key.inputValue();
      expect(loaded).not.toBe('fixture.svg');
      const box = `#${keyId!.replace(/-asset-key$/, '')}-placement`;
      const words = await placementWords(page, box);
      await expect(save).toBeDisabled();
      await clickSettled(page, `#${keyId}-choose`);
      const dialog = page.locator('dialog#picker-dialog[open]');
      await expect(dialog).toBeVisible();
      await page.locator('#picker-search').fill('fixture.svg');
      await waitForDomQuiet(page);
      await clickSettled(page, dialog.locator('.picker-grid > li > button', { hasText: 'fixture.svg' }));
      await clickSettled(page, dialog.getByRole('button', { name: 'Use fixture.svg' }));
      // Its words here: none are carried from the image or another place.
      await dialog.locator('#placement-alt').fill('The fixture drawing, here');
      await clickSettled(page, '#placement-done');
      await expect(dialog).toHaveCount(0);
      await expect(key).toHaveValue('fixture.svg');
      await expect(save).toBeEnabled();
      await restorePlacementWords(page, box, words);
      await key.fill(loaded);
      await key.press('Tab');
      await waitForDomQuiet(page);
      await expect(key).toHaveValue(loaded);
      await expect(save).toBeEnabled();
    } finally {
      await context.close();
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

  test('leaving with unsaved changes asks first, in the site\'s popup', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    try {
      await signIn(page, coach);
      await openEditor(page);
      await setForm(page, [['#page-meta-description', 'Typed and never saved']]);
      const asked = nativeDialogs(page);
      // How many times the Robots list is reached (a history push counts).
      let reached = 0;
      page.on('framenavigated', (frame) => {
        if (frame === page.mainFrame() && /\/admin\/robots$/.test(frame.url())) reached += 1;
      });

      // An admin tab moves this session in place (no unload): it asks in the
      // site's popup, and Keep editing stays on the editor with the typing.
      const tab = page.locator('a[data-in-session]').filter({ hasText: 'Robots' }).first();
      await tab.click();
      await answerLeave(page, 'keep');
      await expect(page).toHaveURL(/\/admin\/pages\/frc$/);
      await expect(page.locator('#page-meta-description')).toHaveValue('Typed and never saved');
      await expect(page.locator('#editor-bar-status')).toHaveText('Unsaved changes');
      expect(reached).toBe(0);

      // Again, Discard: the Robots list, reached once.
      await tab.click();
      await answerLeave(page, 'discard');
      await expect(page).toHaveURL(/\/admin\/robots$/);
      await expect(page.locator('#editor-bar')).toHaveCount(0);
      await waitForDomQuiet(page);
      expect(reached).toBe(1);
      expect(asked).toEqual([]);

      // Any other way out: the browser's own Leave page? prompt.
      await openEditor(page);
      await setForm(page, [['#page-meta-description', 'Typed and never saved']]);
      await page.close({ runBeforeUnload: true });
      await expect.poll(() => asked.map((a) => a.split(':')[0])).toEqual(['beforeunload']);
    } finally {
      await context.close();
    }
  });

  test('a header link and Back ask too; Keep editing keeps the typing, Discard leaves', async ({ browser }) => {
    const context = await newContext(browser);
    const page = await context.newPage();
    const typed = 'Typed, then a way out of the page';
    try {
      await signIn(page, coach);
      await gotoSettled(page, '/admin');
      await openEditor(page);
      await setForm(page, [['#page-meta-description', typed]]);
      const asked = nativeDialogs(page);

      // A main-navigation link: a Wt internal-path link, followed in this
      // session with no unload, so beforeunload never fires for it.
      const nav = page.locator('#site-nav a[data-slug="frc"]');
      await nav.click();
      await answerLeave(page, 'keep');
      await expect(page).toHaveURL(/\/admin\/pages\/frc$/);
      await expect(page.locator('#page-meta-description')).toHaveValue(typed);

      // Back, Keep editing: still here, still typed.
      await page.evaluate(() => window.history.back());
      await answerLeave(page, 'keep');
      await expect(page).toHaveURL(/\/admin\/pages\/frc$/);
      await expect(page.locator('#page-meta-description')).toHaveValue(typed);
      await expect(page.locator('#editor-bar-status')).toHaveText('Unsaved changes');

      // Back, Discard: the page before the editor, with no second question.
      await page.evaluate(() => window.history.back());
      await answerLeave(page, 'discard');
      await expect(page).toHaveURL(/\/admin$/);
      await waitForDomQuiet(page);
      await expect(page.locator('dialog#leave-dialog[open]')).toHaveCount(0);

      // The header link, Discard: it navigates.
      await openEditor(page);
      await setForm(page, [['#page-meta-description', typed]]);
      await page.locator('.site-brand').click();
      await answerLeave(page, 'discard');
      await expect(page).toHaveURL(/\/$/);
      await expect(page.locator('#editor-bar')).toHaveCount(0);
      expect(asked).toEqual([]);

      // A link Wt redrew away while the question was open: Discard still goes
      // where it led, by its address, and asks nothing more.
      await openEditor(page);
      await setForm(page, [['#page-meta-description', typed]]);
      await page.locator('.site-brand').click();
      await expect(page.locator('dialog#leave-dialog[open]')).toBeVisible();
      await page.evaluate(() => document.querySelector('.site-brand')!.remove());
      await answerLeave(page, 'discard');
      await expect(page).toHaveURL(/\/$/);
      await expect(page.locator('#editor-bar')).toHaveCount(0);
      expect(asked).toEqual([]);
    } finally {
      await context.close();
    }
  });

  test('the Back question: Escape, Close or a click outside keep editing; Back during a link question keeps the guard', async ({
    browser,
  }) => {
    // An account of its own: the coach's sign-ins are near the per-username
    // cap of ten an hour already.
    const leaver = await members.create(browser, 'coach', 'Coach');
    const context = await newContext(browser);
    // Counts popstate events ahead of form_dirty.js's own listener (which
    // stops the event), so a test knows a Back has been handled.
    await context.addInitScript(() => {
      window.addEventListener(
        'popstate',
        () => {
          (window as unknown as { e2ePops: number }).e2ePops =
            ((window as unknown as { e2ePops?: number }).e2ePops ?? 0) + 1;
        },
        true,
      );
    });
    const page = await context.newPage();
    const typed = 'Typed, then the Back question dismissed';
    const open = page.locator('dialog#leave-dialog[open]');
    async function back() {
      const before = await page.evaluate(() => (window as unknown as { e2ePops?: number }).e2ePops ?? 0);
      await page.evaluate(() => window.history.back());
      await page.waitForFunction((n) => ((window as unknown as { e2ePops?: number }).e2ePops ?? 0) > n, before);
    }
    // The guard entry is put back by the popup's close event, which the
    // browser dispatches a task after the close: a Back pressed before it
    // would find no guard (no person is that fast).
    async function guardBack() {
      await page.waitForFunction(() => {
        const state = window.history.state as { ntrDirtyGuard?: boolean } | null;
        return !!state && state.ntrDirtyGuard === true;
      });
    }
    try {
      await signIn(page, leaver);
      await gotoSettled(page, '/admin');
      await openEditor(page);
      await setForm(page, [['#page-meta-description', typed]]);
      const asked = nativeDialogs(page);

      // Each way of closing the Back question other than Discard is Keep
      // editing: still here, still typed, and the next Back asks again.
      for (const [how, dismiss] of [
        ['Escape', () => page.keyboard.press('Escape')],
        ['Close', () => page.locator('#leave-dialog-close').click()],
        ['a click outside', () => page.mouse.click(4, 4)],
      ] as const) {
        await back();
        await expect(open, how).toBeVisible();
        await expect(page.locator('#leave-keep'), how).toBeFocused();
        await dismiss();
        await expect(open, how).toHaveCount(0);
        await guardBack();
        await expect(page, how).toHaveURL(/\/admin\/pages\/frc$/);
        await expect(page.locator('#page-meta-description'), how).toHaveValue(typed);
        await expect(page.locator('#editor-bar-status'), how).toHaveText('Unsaved changes');
      }

      // Back while a link's question is open: the question stays the link's,
      // and Keep editing leaves the history guard in place, so the next Back
      // still asks rather than leaving the page.
      await page.locator('#site-nav a[data-slug="frc"]').click();
      await expect(open).toBeVisible();
      await back();
      await expect(open).toBeVisible();
      await answerLeave(page, 'keep');
      await expect(page).toHaveURL(/\/admin\/pages\/frc$/);
      await guardBack();
      await back();
      await answerLeave(page, 'keep');
      await expect(page).toHaveURL(/\/admin\/pages\/frc$/);
      await expect(page.locator('#page-meta-description')).toHaveValue(typed);

      // And Discard from there goes back.
      await guardBack();
      await back();
      await answerLeave(page, 'discard');
      await expect(page).toHaveURL(/\/admin$/);
      expect(asked).toEqual([]);
    } finally {
      await context.close();
    }
  });

  test("a coach publishes a drafter's new page with a tray photo; the nav follows Publish and Unpublish", async ({
    browser,
  }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-pdraft-outreach-${stamp}`;
    const title = `E2E Outreach ${stamp}`;
    const alt = 'Students demonstrating the robot at the library';
    const drafterContext = await newContext(browser);
    const drafterPage = await drafterContext.newPage();
    const coachContext = await newContext(browser);
    const coachPage = await coachContext.newPage();
    const visitor = await newContext(browser);
    let live = '';
    let photo: { key: string; file: string } | undefined;
    let published = false;
    try {
      // The drafter: a photo in the tray, then a new page whose one section
      // shows it and still has a NEEDS-INPUT body.
      await signIn(drafterPage, drafter);
      await gotoSettled(drafterPage, '/admin/photos');
      await drafterPage.locator('#photo-tray-file-group input[type="file"]').setInputFiles({
        name: 'outreach.jpg',
        mimeType: 'image/jpeg',
        buffer: JPEG,
      });
      await clickSettled(drafterPage, '#photo-tray-submit');
      await expect(drafterPage.locator('#photo-tray-live')).toContainText('Added 1 photo.', { timeout: 20_000 });
      photo = newestTrayPhotoOf(drafter.username);

      await gotoSettled(drafterPage, '/admin/pages');
      await clickSettled(drafterPage, '#new-page');
      await drafterPage.waitForURL(/\/admin\/pages\/new-page[^/]*$/);
      live = new URL(drafterPage.url()).pathname.split('/').pop()!;
      await gotoSettled(drafterPage, `/admin/pages/${live}`);
      await clickSettled(drafterPage, '#add-section');
      await expect(drafterPage.locator('#section-new-1-type')).toBeVisible();
      await gotoSettled(drafterPage, `/admin/pages/${live}`);
      await drafterPage.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await setForm(drafterPage, [
        ['#page-slug', slug],
        ['#page-title', title],
        ['#page-nav-label', title],
        ['#section-new-1-heading', 'At the library'],
        ['#section-new-1-body', 'NEEDS-INPUT: what the outreach team did'],
      ]);

      // The photo, through the drafters' picker (drafts spec §4): the tray's
      // tile says it is not on the site yet, and choosing it asks for its alt
      // text as used here.
      await clickSettled(drafterPage, '#section-new-1-asset-key-choose');
      const picker = drafterPage.locator('dialog#picker-dialog[open]');
      await expect(picker).toBeVisible();
      await expect(picker.locator('#picker-tab-add')).toHaveCount(0);
      await expect(picker.locator('#picker-tab-tray')).toHaveText('Upload to the tray');
      const tile = picker.locator('.picker-grid > li > button', { hasText: photo.key });
      await expect(tile).toContainText('Not yet on the site');
      await clickSettled(drafterPage, tile);
      await clickSettled(drafterPage, '#picker-use');
      await expect(picker.locator('#placement-alt')).toBeVisible();
      await expect(picker.locator('#placement-alt')).toHaveValue('');
      await expect(picker.locator('#placement-credit')).toHaveValue('');
      // Done refuses until the photo has words.
      await clickSettled(drafterPage, '#placement-done');
      await expect(picker.locator('#placement-alt-error')).toHaveText('Describe this image, or tick Decorative.');
      await picker.locator('#placement-alt').fill(alt);
      await clickSettled(drafterPage, '#placement-done');
      await expect(picker).toHaveCount(0);
      await expect(drafterPage.locator('#section-new-1-asset-key')).toHaveValue(photo.key);
      await expect(drafterPage.locator('#section-new-1-asset-key-preview')).toContainText(alt);
      await clickSettled(drafterPage, '#save-draft');
      await expect(drafterPage.locator('#page-editor-live')).toHaveText('Saved.');

      // The drafter previews it: the tray photo with the alt text they wrote.
      await gotoSettled(drafterPage, `/admin/pages/${live}/preview`);
      const previewed = drafterPage.locator(`main img[alt="${alt}"]`);
      await expect(previewed).toBeVisible();
      await expect(previewed).toHaveAttribute('src', new RegExp(`/unlisted/tray/${photo.file}$`));
      // Nothing of it is public.
      expect((await visitor.request.get(`/${slug}`)).status()).toBe(404);
      expect((await visitor.request.get(`/${live}`)).status()).toBe(404);

      // The coach asks to publish: the confirmation names the new page, the
      // NEEDS-INPUT body, and the photo going on the site.
      await signIn(coachPage, coach);
      await gotoSettled(coachPage, `/admin/pages/${live}`);
      await coachPage.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(coachPage.locator('#draft-banner')).toContainText('This page is not on the site yet.');
      await expect(coachPage.locator('#publish-page')).toHaveText('Publish draft…');
      await clickSettled(coachPage, '#publish-page');
      const dialog = coachPage.locator('dialog#editor-dialog[open]');
      await expect(dialog).toBeVisible();
      await expect(coachPage.locator('#publish-summary')).toHaveText(`Published the new page '${slug}'`);
      await expect(coachPage.locator('#publish-needs-input')).toContainText('Section 1 body: hidden from visitors');
      await expect(coachPage.locator('#publish-photos img')).toHaveAttribute('alt', alt);
      await expect(coachPage.locator('#site-nav a[data-slug="' + slug + '"]')).toHaveCount(0);

      await clickSettled(coachPage, '#publish-confirm');
      published = true;
      await expect(dialog).toHaveCount(0);
      await expect(coachPage.locator('#page-editor-live')).toContainText('Published.');
      await expect(coachPage.locator('#publish-page')).toHaveText('Published ✓');
      await expect(coachPage.locator('#publish-page')).toBeDisabled();
      await expect(coachPage.locator('#this-page')).toContainText('This page is live on the site.');
      // This tab's nav, without a reload.
      await expect(coachPage.locator('#site-nav a[data-slug="' + slug + '"]')).toHaveText(title);

      // The public page: the edit and the photo, with the drafter's alt text.
      const v = await visitor.newPage();
      const response = await gotoSettled(v, `/${slug}`);
      expect(response?.status()).toBe(200);
      await expect(v.locator('main h1')).toHaveText(title);
      const picture = v.locator(`main img[alt="${alt}"]`);
      await expect(picture).toBeVisible();
      await expect(picture).toHaveAttribute('src', new RegExp(`img/${photo.file}$`));
      await expect(v.locator('main')).not.toContainText('NEEDS-INPUT');
      // And in the image list, under its neutral key with no words of its
      // own: the alt text is its place's, the section's.
      const manifest = JSON.parse(readFileSync(joinPath(mediaDir, 'manifest.json'), 'utf8')) as {
        assets: { key: string; file: string; alt?: string }[];
        places: { place: string; image: string; alt: string }[];
      };
      const entry = manifest.assets.find((a) => a.key === photo!.key);
      expect(entry?.alt).toBeUndefined();
      expect(entry?.file).toBe(`img/${photo.file}`);
      const places = manifest.places.filter((p) => p.image === photo!.key);
      expect(places.map((p) => p.alt)).toEqual([alt]);
      expect(places[0].place).toMatch(/^section:\d+$/);
      // Out of the tray.
      expect((await coachPage.request.get(`/unlisted/tray/${photo.file}`)).status()).toBe(404);

      // Unpublish: asked first, then off the site and out of the nav.
      await clickSettled(coachPage, '#unpublish-page');
      await expect(dialog).toContainText(`Take ${title} off the site? It stays here and can be published again.`);
      await clickSettled(coachPage, '#unpublish-confirm');
      await expect(coachPage.locator('#page-editor-live')).toContainText('Unpublished.');
      await expect(coachPage.locator('#site-nav a[data-slug="' + slug + '"]')).toHaveCount(0);
      expect((await visitor.request.get(`/${slug}`)).status()).toBe(404);

      // And published again as it stands, with no draft: back in the nav.
      await expect(coachPage.locator('#publish-page')).toHaveText('Publish…');
      await expect(coachPage.locator('#publish-page')).toBeEnabled();
      await clickSettled(coachPage, '#publish-page');
      await expect(coachPage.locator('#publish-summary')).toHaveText(`Published the page '${slug}'`);
      await clickSettled(coachPage, '#publish-confirm');
      await expect(coachPage.locator('#page-editor-live')).toContainText('Published.');
      await expect(coachPage.locator('#site-nav a[data-slug="' + slug + '"]')).toHaveText(title);
      expect((await visitor.request.get(`/${slug}`)).status()).toBe(200);
    } finally {
      try {
        if (live) {
          // Deleted through the app (its draft with it); then the photo, which
          // nothing uses once the page is gone.
          await gotoSettled(coachPage, `/admin/pages/${published ? slug : live}`);
          if ((await coachPage.locator('#delete-page').count()) > 0) {
            await clickSettled(coachPage, '#delete-page');
            await clickSettled(coachPage, '#delete-page-confirm');
            await coachPage.waitForURL(/\/admin\/pages(\?|$)/);
            await waitForDomQuiet(coachPage);
          }
          if (published && photo) {
            await removeUnusedImage(coachPage, photo.key);
          }
        }
      } finally {
        await drafterContext.close();
        await coachContext.close();
        await visitor.close();
      }
    }
  });

  test('the drafts tile and list follow a draft from its save to its publish', async ({ browser }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-pdraft-tile-${stamp}`;
    const title = `E2E Drafts tile ${stamp}`;
    const drafterContext = await newContext(browser);
    const drafterPage = await drafterContext.newPage();
    // The page-drafts admin's saved session stands in for the coach: one
    // more coach sign-in would pass the per-username cap of 10 an hour, and
    // the afterAll's own sign-in would then be refused.
    const admin = await members.adminPage(browser);
    const coachPage = admin.page;
    let live = '';
    let published = false;
    // Other specs share the server and may hold drafts of their own, so the
    // row for this page is what is checked, never the tile's count.
    const rowFor = (page: Page) => page.locator('#dashboard-drafts tr[id^="draft-row-"]', { hasText: title });
    try {
      // The drafter starts a page and saves it as a draft.
      await signIn(drafterPage, drafter);
      await gotoSettled(drafterPage, '/admin/pages');
      await clickSettled(drafterPage, '#new-page');
      await drafterPage.waitForURL(/\/admin\/pages\/new-page[^/]*$/);
      live = new URL(drafterPage.url()).pathname.split('/').pop()!;
      await gotoSettled(drafterPage, `/admin/pages/${live}`);
      await drafterPage.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await setForm(drafterPage, [
        ['#page-slug', slug],
        ['#page-title', title],
        ['#page-nav-label', title],
        ['#page-meta-description', 'NEEDS-INPUT: a description'],
      ]);
      await clickSettled(drafterPage, '#save-draft');
      await expect(drafterPage.locator('#page-editor-live')).toHaveText('Saved.');

      // The drafter's overview: the drafts tile and nothing else.
      await gotoSettled(drafterPage, '/admin');
      await expect(drafterPage.locator('#tile-drafts')).toBeVisible();
      await expect(drafterPage.locator('#tile-needs-input')).toHaveCount(0);
      await expect(drafterPage.locator('#tile-unhandled')).toHaveCount(0);
      await expect(drafterPage.locator('#dashboard-export')).toHaveCount(0);
      await clickSettled(drafterPage, '#tile-drafts');
      await drafterPage.waitForURL(/\/admin\/worklists\/drafts$/);
      const row = rowFor(drafterPage);
      await expect(row).toHaveCount(1);
      await expect(row).toContainText('Not on site');
      await expect(row.locator('td').nth(-1)).toHaveText('1');

      // A coach sees it too, among the other tiles, and opens its editor
      // from the row.
      await gotoSettled(coachPage, '/admin');
      await expect(coachPage.locator('#tile-drafts')).toBeVisible();
      await gotoSettled(coachPage, '/admin/worklists/drafts');
      await clickSettled(coachPage, rowFor(coachPage).locator('th a'));
      await coachPage.waitForURL(new RegExp(`/admin/pages/${live}$`));
      await coachPage.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(coachPage.locator('#page-title')).toHaveValue(title);

      // Published: the draft is gone, and its row with it.
      await clickSettled(coachPage, '#publish-page');
      await expect(coachPage.locator('dialog#editor-dialog[open]')).toBeVisible();
      await clickSettled(coachPage, '#publish-confirm');
      published = true;
      await expect(coachPage.locator('#page-editor-live')).toContainText('Published.');
      await gotoSettled(coachPage, '/admin/worklists/drafts');
      await expect(rowFor(coachPage)).toHaveCount(0);
    } finally {
      try {
        if (live) {
          await gotoSettled(coachPage, `/admin/pages/${published ? slug : live}`);
          if ((await coachPage.locator('#delete-page').count()) > 0) {
            await clickSettled(coachPage, '#delete-page');
            await clickSettled(coachPage, '#delete-page-confirm');
            await coachPage.waitForURL(/\/admin\/pages(\?|$)/);
            await waitForDomQuiet(coachPage);
          }
        }
      } finally {
        await drafterContext.close();
        await admin.context.close();
      }
    }
  });

  test('a drafter adds a tray photo to an album; the public gallery shows it only once a coach publishes', async ({
    browser,
  }) => {
    test.setTimeout(150_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-pdraft-album-${stamp}`;
    const title = `E2E Album ${stamp}`;
    const album = `e2e-pdraft-album-${stamp}`;
    const alt = 'The drive team in the pit';
    const caption = `Pit crew ${stamp}`;
    const drafterContext = await newContext(browser);
    const drafterPage = await drafterContext.newPage();
    const coachContext = await newContext(browser);
    const coachPage = await coachContext.newPage();
    const visitor = await newContext(browser);
    let live = '';
    let photo: { key: string; file: string } | undefined;
    let published = false;
    let albumPublished = false;

    const visitorSees = async (shown: boolean) => {
      const v = await visitor.newPage();
      try {
        const response = await gotoSettled(v, `/${slug}`);
        expect(response?.status()).toBe(200);
        await expect(v.locator('.section-gallery figcaption', { hasText: caption })).toHaveCount(shown ? 1 : 0);
        await expect(v.locator(`main img[alt="${alt}"]`)).toHaveCount(shown ? 1 : 0);
      } finally {
        await v.close();
      }
    };
    const gallerySection = (page: Page) =>
      page.locator('section.section-block').filter({ has: page.locator('[id$="-album-photos"]') });

    try {
      // The coach: a live page whose one section is a gallery naming an
      // album with nothing in it yet.
      await signIn(coachPage, coach);
      live = await publishGalleryPage(coachPage, { slug, title, album });
      published = true;
      await visitorSees(false);

      // The drafter: a photo in the tray, added to that album from the
      // gallery section, with its alt text and a caption.
      await signIn(drafterPage, drafter);
      await uploadToTray(drafterPage, 'pit.jpg');
      photo = newestTrayPhotoOf(drafter.username);
      await gotoSettled(drafterPage, `/admin/pages/${slug}`);
      await drafterPage.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const section = gallerySection(drafterPage);
      const photos = section.locator('[id$="-album-photos"]');
      await expect(photos).toHaveText('No photos in this album yet.');
      // /admin/media is a coach's.
      await expect(section.locator('[id$="-album-edit-link"]')).toHaveCount(0);
      await clickSettled(drafterPage, section.locator('[id$="-album-add"]'));
      const picker = drafterPage.locator('dialog#picker-dialog[open]');
      await expect(picker).toBeVisible();
      const tile = picker.locator('.picker-grid > li > button', { hasText: photo.key });
      await expect(tile).toContainText('Not yet on the site');
      await clickSettled(drafterPage, tile);
      await clickSettled(drafterPage, '#picker-use');
      await expect(picker.locator('#placement-caption')).toBeVisible();
      await picker.locator('#placement-alt').fill(alt);
      await picker.locator('#placement-caption').fill(caption);
      await clickSettled(drafterPage, '#placement-done');
      await expect(picker).toHaveCount(0);
      await expect(drafterPage.locator('#page-editor-live')).toHaveText(
        'Added to the draft. It goes on the site when the page is published.',
      );
      await expect(photos).toContainText('Added in this draft');
      await expect(photos).toContainText(caption);
      const thumb = photos.locator(`img[alt="${alt}"]`);
      await expect(thumb).toHaveAttribute('src', new RegExp(`/unlisted/tray/${photo.file}$`));
      await expect(photos.getByRole('button', { name: `Remove ${photo.key} from this album` })).toBeVisible();
      await scanBothSchemes(drafterPage, "a gallery section's album with a photo added in the draft");

      // Not public: the album on the site is unchanged.
      await visitorSees(false);

      // The coach publishes the draft: the photo goes into the image list and
      // the album, and the public gallery shows it.
      await gotoSettled(coachPage, `/admin/pages/${slug}`);
      await coachPage.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(gallerySection(coachPage).locator('[id$="-album-photos"]')).toContainText('Added in this draft');
      await clickSettled(coachPage, '#publish-page');
      await expect(coachPage.locator('#publish-confirm')).toBeVisible();
      await clickSettled(coachPage, '#publish-confirm');
      albumPublished = true;
      await expect(coachPage.locator('#page-editor-live')).toContainText('Published.');
      await expect(gallerySection(coachPage).locator('[id$="-album-photos"]')).not.toContainText('in this draft');
      await visitorSees(true);
    } finally {
      try {
        if (albumPublished) {
          // The album entry, through /admin/media, then the image itself.
          await gotoSettled(coachPage, '/admin/media');
          const remove = coachPage.locator(`[id^="item-delete-"][id$="--${album}"]`);
          if ((await remove.count()) > 0) {
            await clickSettled(coachPage, remove.first());
            await clickSettled(coachPage, coachPage.locator('button[id^="item-delete-confirm-"][id$="-action"]:visible'));
            await expect(remove).toHaveCount(0);
          }
        }
        if (live) {
          await gotoSettled(coachPage, `/admin/pages/${published ? slug : live}`);
          if ((await coachPage.locator('#delete-page').count()) > 0) {
            await clickSettled(coachPage, '#delete-page');
            await clickSettled(coachPage, '#delete-page-confirm');
            await coachPage.waitForURL(/\/admin\/pages(\?|$)/);
            await waitForDomQuiet(coachPage);
          }
        }
        if (photo) {
          if (albumPublished) {
            await removeUnusedImage(coachPage, photo.key);
          } else {
            await deleteTrayPhoto(coachPage, photo.file);
          }
        }
      } finally {
        await drafterContext.close();
        await coachContext.close();
        await visitor.close();
      }
    }
  });

  test('without JavaScript a drafter adds a tray photo to an album with the form under its list', async ({
    browser,
  }) => {
    test.setTimeout(120_000);
    const stamp = Date.now().toString(36);
    const slug = `e2e-pdraft-nojs-album-${stamp}`;
    const album = `e2e-pdraft-nojs-album-${stamp}`;
    const alt = `A robot on the field, without scripts ${stamp}`;
    const caption = `No-script caption ${stamp}`;
    const coachContext = await newContext(browser);
    const coachPage = await coachContext.newPage();
    const context = await newContext(browser, false);
    const page = await context.newPage();
    let live = '';
    let photo: { key: string; file: string } | undefined;
    try {
      await signIn(coachPage, coach);
      live = await publishGalleryPage(coachPage, { slug, title: `E2E No-script album ${stamp}`, album });

      await signIn(page, drafter);
      await uploadToTray(page, 'no-script-album.jpg');
      photo = newestTrayPhotoOf(drafter.username);
      await gotoSettled(page, `/admin/pages/${slug}`);
      const list = page.locator('[id$="-album-photos"]');
      const prefix = (await list.getAttribute('id'))!.replace(/-album-photos$/, '');
      await expect(page.locator(`#${prefix}-album-add`)).toHaveCount(0);
      await expect(page.locator(`#${prefix}-album-new`)).toBeVisible();

      // No description and not Decorative: refused, on the alt field.
      await submitForm(page, [[`#${prefix}-album-new-key`, photo.key]], `#${prefix}-album-new-submit`);
      await expect(page.locator(`#${prefix}-album-new-alt-error`)).toHaveText('Describe this photo, or tick Decorative.');
      await submitForm(
        page,
        [
          [`#${prefix}-album-new-key`, photo.key],
          [`#${prefix}-album-new-alt`, alt],
          [`#${prefix}-album-new-caption`, caption],
        ],
        `#${prefix}-album-new-submit`,
      );
      await expect(page.locator('#page-editor-live')).toHaveText(
        'Added to the draft. It goes on the site when the page is published.',
      );
      await expect(list).toContainText('Added in this draft');
      await expect(list).toContainText(caption);
      await expect(list.locator(`img[alt="${alt}"]`)).toHaveAttribute('src', new RegExp(`/unlisted/tray/${photo.file}$`));

      // Not on the site.
      const v = await coachContext.newPage();
      await gotoSettled(v, `/${slug}`);
      await expect(v.locator('.section-gallery figcaption', { hasText: caption })).toHaveCount(0);
      await v.close();
    } finally {
      try {
        // The page goes with its draft, then the tray photo nothing uses.
        if (live) await deletePageAt(coachPage, slug).catch(() => deletePageAt(coachPage, live));
        if (photo) await deleteTrayPhoto(coachPage, photo.file);
      } finally {
        await context.close();
        await coachContext.close();
      }
    }
  });

  test("a drafter's picker: the tray in Choose, and Upload to the tray in place of Add", async ({ browser }) => {
    test.setTimeout(90_000);
    const context = await newContext(browser);
    const page = await context.newPage();
    let photo: { key: string; file: string } | undefined;
    try {
      await signIn(page, drafter);
      await uploadToTray(page, 'picker-state.jpg');
      photo = newestTrayPhotoOf(drafter.username);
      await openEditor(page);
      const field = await emptyImageField(page);
      await clickSettled(page, `#${field}-choose`);
      const picker = page.locator('dialog#picker-dialog[open]');
      await expect(picker).toBeVisible();
      await expect(picker.locator('.picker-grid > li > button', { hasText: photo.key })).toContainText(
        'Not yet on the site',
      );
      await scanBothSchemes(page, "a drafter's picker, Choose tab with a tray photo");
      await clickSettled(page, '#picker-tab-tray');
      await expect(page.locator('#picker-tab-tray')).toHaveAttribute('aria-selected', 'true');
      await expect(page.locator('#picker-panel-tray')).toBeVisible();
      await expect(page.locator('#picker-tray-file-group')).toBeVisible();
      await expect(picker.locator('#picker-tab-add')).toHaveCount(0);
      await scanBothSchemes(page, "a drafter's picker, Upload to the tray tab");
      await page.keyboard.press('Escape');
      await expect(picker).toHaveCount(0);
    } finally {
      try {
        if (photo) await deleteTrayPhoto(page, photo.file);
      } finally {
        await context.close();
      }
    }
  });

  test('without JavaScript a drafter places a tray photo by its key and writes its alt text', async ({ browser }) => {
    test.setTimeout(90_000);
    const context = await newContext(browser, false);
    const page = await context.newPage();
    const alt = `Students at the library, without scripts ${Date.now().toString(36)}`;
    let photo: { key: string; file: string } | undefined;
    try {
      await signIn(page, drafter);
      await uploadToTray(page, 'no-script.jpg');
      photo = newestTrayPhotoOf(drafter.username);
      await gotoSettled(page, EDITOR);
      const field = await emptyImageField(page);
      const prefix = field.replace(/-asset-key$/, '');
      // No description yet: refused, on its Alt text, and the fields to
      // write it in are on the page now.
      await submitForm(page, [[`#${field}`, photo.key]], '#save-draft');
      await expect(page.locator(`#${prefix}-alt-error`)).toHaveText('Describe this image, or tick Decorative.');
      await expect(page.locator(`#${prefix}-alt`)).toBeVisible();
      await submitForm(
        page,
        [
          [`#${prefix}-alt`, alt],
          [`#${prefix}-credit`, ''],
        ],
        '#save-draft',
      );
      await expect(page.locator('#page-editor-live')).toHaveText('Saved.');
      await gotoSettled(page, EDITOR);
      await expect(page.locator(`#${field}`)).toHaveValue(photo.key);
      await expect(page.locator(`#${prefix}-alt`)).toHaveValue(alt);
      // And the preview draws it with those words.
      await gotoSettled(page, '/admin/pages/frc/preview');
      await expect(page.locator(`main img[alt="${alt}"]`)).toHaveAttribute('src', new RegExp(`/unlisted/tray/${photo.file}$`));
    } finally {
      await context.close();
      // The draft goes first (a placed photo cannot be deleted), as a coach.
      const coachContext = await newContext(browser);
      const coachPage = await coachContext.newPage();
      try {
        await signIn(coachPage, coach);
        await openEditor(coachPage);
        if ((await coachPage.locator('#discard-draft').count()) > 0) {
          await clickSettled(coachPage, '#discard-draft');
          await clickSettled(coachPage, '#discard-draft-confirm');
          await expect(coachPage.locator('#discard-draft')).toHaveCount(0);
        }
        if (photo) await deleteTrayPhoto(coachPage, photo.file);
      } finally {
        await coachContext.close();
      }
    }
  });

  test('a coach gives one photo different words on two pages, and each public page shows its own', async ({
    browser,
  }) => {
    test.setTimeout(180_000);
    const stamp = Date.now().toString(36);
    const image = 'frc.about.photo';
    const pages = [
      { slug: `e2e-pdraft-words-a-${stamp}`, title: `E2E Words A ${stamp}`, alt: `Our team at the regional ${stamp}` },
      { slug: `e2e-pdraft-words-b-${stamp}`, title: `E2E Words B ${stamp}`, alt: `Tim lifting a crate ${stamp}` },
    ];
    const context = await newContext(browser);
    const page = await context.newPage();
    const made: string[] = [];
    try {
      await signIn(page, wordsCoach);
      for (const target of pages) {
        await gotoSettled(page, '/admin/pages');
        await clickSettled(page, '#new-page');
        await page.waitForURL(/\/admin\/pages\/new-page[^/]*$/);
        const live = new URL(page.url()).pathname.split('/').pop()!;
        made.push(live);
        await gotoSettled(page, `/admin/pages/${live}`);
        await clickSettled(page, '#add-section');
        await expect(page.locator('#section-new-1-type')).toBeVisible();
        await gotoSettled(page, `/admin/pages/${live}`);
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await setForm(page, [
          ['#page-slug', target.slug],
          ['#page-title', target.title],
          ['#page-nav-label', target.title],
          ['#section-new-1-type', { option: 'Text' }],
          ['#section-new-1-heading', `Words ${stamp}`],
          ['#section-new-1-body', `A page with its own words for one photo ${stamp}`],
        ]);
        await clickSettled(page, '#save-draft');
        await expect(page.locator('#page-editor-live')).toHaveText('Saved.');

        // The image, then its words here: the fields follow the key, empty,
        // never the other page's words for the same photo. (The draft's slug
        // is the page's address only once it is published.)
        await gotoSettled(page, `/admin/pages/${live}`);
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await page.locator('#section-new-1-asset-key').fill(image);
        await page.locator('#section-new-1-asset-key').press('Tab');
        await waitForDomQuiet(page);
        await expect(page.locator('#section-new-1-alt')).toBeVisible();
        await expect(page.locator('#section-new-1-alt')).toHaveValue('');
        await setForm(page, [['#section-new-1-alt', target.alt]]);
        await clickSettled(page, '#save-draft');
        await expect(page.locator('#page-editor-live')).toHaveText('Saved.');
        await clickSettled(page, '#publish-page');
        await clickSettled(page, '#publish-confirm');
        await expect(page.locator('#page-editor-live')).toContainText('Published.');
        made[made.length - 1] = target.slug;
      }

      // A visitor sees each page's own words for the one photo.
      const visitor = await newContext(browser);
      try {
        const v = await visitor.newPage();
        for (const target of pages) {
          await gotoSettled(v, `/${target.slug}`);
          await expect(v.locator(`main img[alt="${target.alt}"]`)).toHaveCount(1);
          for (const other of pages.filter((p) => p !== target)) {
            await expect(v.locator(`main img[alt="${other.alt}"]`)).toHaveCount(0);
          }
        }
      } finally {
        await visitor.close();
      }

      // And the first page's editor still holds its own words.
      await gotoSettled(page, `/admin/pages/${pages[0].slug}`);
      await expect(page.locator('input[id^="section-"][id$="-alt"]').first()).toHaveValue(pages[0].alt);
    } finally {
      try {
        for (const slug of made) await deletePageAt(page, slug);
      } finally {
        await context.close();
      }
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
