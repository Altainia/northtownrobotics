import { test, expect, type Browser, type BrowserContext, type Locator, type Page } from '@playwright/test';
import { scanBothSchemes } from '../axe-scan';
import { mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { join as joinPath } from 'node:path';

import {
  cmsAdminCredentials,
  cmsClaimLinkFile,
  coachCredentials,
  coachStateFile,
  mediaDir,
  mentorCredentials,
  revokedCoachCredentials,
  switchRefusedCoachCredentials,
  focusDemotedCoachCredentials,
  documentsFocusCoachCredentials,
} from '../playwright.config';
import {
  clickSettled,
  expectFormValues,
  gotoSettled,
  holdLiveTicks,
  markUnscripted,
  reloadSettled,
  setForm,
  submitForm,
  waitForDomQuiet,
  type FormEntry,
  expectTabAt,
  expectAllSaved,
} from '../wt-helpers';
import { createAccount, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { assetIdPart, deleteListedImage, removeUnusedImage } from '../media-cleanup';
import { pdfBytes, removeSeededDocument, seedDocument } from '../document-fixtures';
import { deleteRobotAt, openSeededRobotEditor, publishRobot } from '../robot-editor';
import { archiveTask, openNewTaskPopup } from '../task-board';
import { placementWords, restorePlacementWords } from '../placement-words';
import { expectTabsKeepTheirBoxesOnHover } from '../tab-hover';
import { expectTabKeepsPlace, furthestScroll, letScrollSettle, watchScroll } from '../scroll-watch';
import { messageLinkName, deleteContactMessages, submitContactMessage } from '../contact-fixtures';
import { plantLegacyAlbumDraft, plantUndescribedRobot, removeRobotRow } from '../draft-fixtures';
import { gotoPersonPage, openPerson, personCard, personIndex } from '../people';
import { openSection, revealSection, sectionIds } from '../sections';
import {
  ALUMNUS_DESCRIBED_UNSCRIPTED,
  ALUMNUS_KEEPS_PHOTO_SCRIPTED,
  ALUMNUS_KEEPS_PHOTO_UNSCRIPTED,
  MISSING_ALUMNI_PHOTO,
  STAFF_KEEPS_PHOTO_SCRIPTED,
  STAFF_KEEPS_PHOTO_UNSCRIPTED,
  UNLISTED_NOT_IMAGE,
  UNLISTED_PHOTO,
} from '../global-setup';
import { expectToast, expectToastContaining } from '../toasts';

// NOTE ON STRUCTURE. This file is four independent groups, and only the first
// is serial. That is deliberate and it is the answer to a specific failure:
// when the whole file was one serial chain, a single flake reported the other
// nine tests as "did not run" — including all seven axe scans — and a run that
// skipped the entire accessibility gate looked almost exactly like a green one.
//
//   1. the signed-out /admin 404      — needs nothing at all
//   2. fixture accounts               — SERIAL (single-use claim links)
//   3. the signed-in mentor 404       — needs only group 2
//   4. the editing cycle              — each test makes its own page
//   5. accessibility                  — populates its own screens in beforeAll
//
// Every group is retries: 0. Setup may retry internally (see saveForm and
// claim-flow.ts); assertions never do.
//
// Adding a test here means deciding which group it belongs to, and the honest
// default is "not the serial one".

// This file does far more per test than the rest of the suite — several full
// navigations, a form round trip apiece and an axe scan each — and every
// navigation now waits for Wt's bootstrap to finish arriving. The 30s default
// in playwright.config.ts was tuned for "load a page, assert an h1"; under CPU
// contention two tests here exceeded it while doing nothing wrong, which turned
// a rare wrong answer into a common false alarm. Raised for this file only, so
// the rest of the suite keeps the tighter budget.
//
// 120s rather than the original 90s: submitContactMessage's own retry budget
// (see its comment) is 75s in the worst case, for the same CPU-load reason
// contact.spec.ts:67 is documented to flake — and a test that calls it still
// has real work to do afterward.
test.beforeEach(() => {
  test.setTimeout(120_000);
});

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;

type Credentials = { username: string; password: string };

// An "At a glance" count. A row is there only when its count is above zero
// (sub-project 11), so an absent row reads as 0 rather than as a timeout.
async function glanceCount(page: Page, id: string): Promise<number> {
  const cell = page.locator(`#${id}`);
  return (await cell.count()) === 0 ? 0 : Number(await cell.innerText());
}

// The count after a change: the row's number, or no row at all at zero.
async function expectGlanceCount(page: Page, id: string, expected: number) {
  if (expected === 0) {
    await expect(page.locator(`#${id}`)).toHaveCount(0);
  } else {
    await expect(page.locator(`#${id}`)).toHaveText(String(expected));
  }
}

function readBootstrapClaimPath(): string {
  const output = readFileSync(cmsClaimLinkFile, 'utf8');
  const match = output.match(CLAIM_LINK);
  if (!match) {
    throw new Error(`e2e: no claim link in --create-admin output:\n${output}`);
  }
  return match[0];
}

// gotoSettled, submitForm, clickSettled and waitForDomQuiet all live in
// ../wt-helpers.ts, which carries the reasoning for each of them. They are
// shared because members.spec.ts needs the identical discipline and had been
// flaking under load for the identical reason.
//
// The one rule worth restating at the call sites here: a submit that follows a
// write goes through submitForm, never through a bare click, and everything the
// form carries — text, checkboxes, selects — goes in the SAME submitForm call.
// A checkbox ticked outside the verified group is how the publish flow lost a
// run: the tick was reset by a tree swap while the text fields were not, so the
// save really did save something, reported "Saved", passed every guard, and
// left the page a Draft.

// A save that actually saved something.
//
// "Saved" alone is not enough, and this spec lost a real flake to exactly
// that: describe_page_change answers "Saved with no changes" when a save moved
// nothing, and a fill lost to a race produces precisely that — so an assertion
// matching only "Saved" passes on the failure it exists to catch, and the test
// then fails much later, somewhere confusing, against the public page.
async function expectSaved(page: Page) {
  // Said in a toast: the page's one live region holds the words.
  const live = page.locator('#toasts-live');
  // A drafted editor's Submit for review says so; every other save "Saved".
  await expect(live).toContainText(/Saved|Submitted for review/, { timeout: 10_000 });
  await expect(live).not.toContainText('no changes', { timeout: 5_000 });
}

// Save a form, and insist the save actually saved.
//
// This is the one window that cannot be closed from outside the browser, and
// it was measured rather than reasoned about: 1 loaded run in 5, at the revert
// test's second save, reporting "Saved. Saved with no changes" after setForm
// had re-queried the document and confirmed the new title was in the field.
//
// The sequence is forced, and every step of it is legal:
//
//   1. setForm settles, writes "E2E Revert Two", re-queries, sees it. True.
//   2. Wt applies a pending update and replaces that input with a fresh one
//      carrying the server's value, "E2E Revert One".
//   3. The click on #save-page arrives. Wt serialises the form by reading the
//      elements as they are NOW, so it posts the OLD title.
//   4. The server compares, finds nothing moved, and says so.
//
// Steps 1 and 3 are two separate CDP round trips. Nothing available to a test
// can fuse them, so there is no ordering fix — only detection and recovery.
//
// The announcement alone is NOT the completion signal, and believing it was
// cost another loaded run. "Saved" plus "not no changes" only proves that
// SOMETHING moved — and the loss is per-control, not per-form. When the tick on
// #page-published was reverted in that window while the three text fields
// survived, the save really did change the title, really did announce a real
// summary, and stored a draft. The public route then 404'd two assertions
// later, reporting "Expected E2E Revert Two, Received Page not found".
//
// So the save is confirmed by READING IT BACK — and the read-back has to come
// from a document this test never typed into, which is the whole difficulty.
//
// The first attempt did not, and it is why the flake kept moving instead of
// closing. It called expectFormValues on the form still on screen, reasoning
// that build() is the last statement of both save handlers and repopulates
// every control from the database. True, but it races: waitForDomQuiet is an
// INACTIVITY timer, so a browser starved mid-rebuild looks finished, and the
// verification then reads the values this test typed a moment earlier and
// agrees with itself. A read-back that can pass against pre-rebuild DOM
// confirms nothing at all — it is the test marking its own homework.
//
// The fix is to make the confirmation observe a document that build() is
// finished with, and the cheapest sound way to do that is to stop trying to
// catch the rebuild and simply ask the server again: navigate away and back.
// A freshly loaded editor is rendered from the database, cannot be carrying
// anything this test typed, and gotoSettled already knows how to wait for it.
//
// Recovery is sound because both detected states are proofs that the write did
// not happen: "Saved with no changes" is describe_page_change reporting the
// submitted values equalled the stored ones, and a re-fetched editor that
// disagrees is the database itself saying the control never arrived.
// Re-submitting the same values cannot double-apply anything.
//
// What this deliberately does NOT do is retry an assertion. Every claim this
// spec makes about the admin surface — the state word, the public page, the
// history row count, the 404s — is asserted exactly once, outside this helper.
// The retry is confined to "make the save happen", which is setup for those
// assertions rather than one of them. A save that genuinely cannot store what
// it is given still fails, on the timeout, with the read-back that disagreed.
async function saveForm(page: Page, entries: FormEntry[], submitSelector: string) {
  await expect(async () => {
    await submitForm(page, entries, submitSelector);
    await answerPhotoQuestion(page, submitSelector);
    await expectSaved(page);

    // Re-fetched, not re-read. The pathname is taken AFTER the save because a
    // rename moves it: page_editor sets the internal path to the new slug as
    // part of saving, so the URL here is already the one that will still work
    // on the next request. The query string is dropped deliberately — with
    // JavaScript off it carries Wt's ?wtd= session id, and the editor is
    // reachable by path alone in both modes.
    await gotoSettled(page, new URL(page.url()).pathname);
    await expectFormValues(page, entries);
  }).toPass({ timeout: 60_000, intervals: [500, 1_000, 2_000] });
}

// A person's Save that changes the photo may ask "Save <name>'s changes?"
// first (people_editor.cpp, the Save question): answered with its Save and the
// boxes as drawn, ticked, as every cleanup here wants (the photo is the
// test's own). Any other form, or a Save that asks nothing, is left alone.
async function answerPhotoQuestion(page: Page, submitSelector: string) {
  if (!/^#(staff|alumni)-save-\d+$/.test(submitSelector)) {
    return;
  }
  const question = page.locator('#person-save-photo-action');
  const saved = page.locator('#toast-list .toast:not([hidden])').filter({ hasText: /Saved/ });
  await expect(question.or(saved).first()).toBeVisible({ timeout: 10_000 });
  if (await question.isVisible()) {
    await question.click();
  }
}

// A person's photo key, typed and left, so the row's words fields show
// (people_editor.cpp hides them while the row has no photo) and are emptied
// for the new photo before any words are typed into them. The saveForm that
// follows fills the key again: the same value, so no change fires and
// nothing is emptied twice, and setForm still checks the key with the words.
async function typePhotoKey(page: Page, keySelector: string, key: string, altSelector: string) {
  await expect(async () => {
    await page.locator(keySelector).fill(key);
    await page.locator(keySelector).blur();
    await expect(page.locator(altSelector)).toBeVisible({ timeout: 2_000 });
  }).toPass({ timeout: 20_000 });
}

// Every link on the page that points INTO the admin surface.
//
// Two kinds of link are excluded, and neither is a loophole.
//
// The skip link, by its class. Wt emits it as a fully resolved absolute URL —
// measured, not assumed: on /admin the attribute reads
// "http://localhost:9120/admin#main-content" — and it is built once, when
// site_shell is constructed. So a session that loads /admin and then navigates
// INTERNALLY to /admin/pages still carries the /admin one, which is how the
// revocation test below first failed: the link a demoted coach was reported to
// have was the address they had typed themselves, echoed back by a control
// that jumps to a heading. Excluding it by class rather than by resolved
// pathname is what makes that exclusion independent of where the session has
// since navigated.
//
// Same-page fragment links, by the pathname rule that was already here. Kept
// for every other anchor: a fragment into the page you are already on
// discloses nothing.
async function adminLinkTargets(page: Page): Promise<string[]> {
  return page.locator('a[href]').evaluateAll((nodes) =>
    nodes
      .map((n) => n as HTMLAnchorElement)
      .filter((a) => !a.classList.contains('skip-link'))
      .filter((a) => !(a.hash !== '' && a.pathname === window.location.pathname))
      .map((a) => a.pathname)
      .filter((pathname) => pathname === '/admin' || pathname.startsWith('/admin/')),
  );
}

// A 1x1 transparent PNG carrying nothing but IHDR, IDAT and IEND — the same
// fixture global-setup.ts writes straight into the scratch media directory
// for its placeholder assets. Uploaded here through the real form instead,
// so this exercises accept_upload's sniff/strip_metadata path end to end
// rather than bypassing it.
const UPLOAD_FIXTURE_PNG = Buffer.from(
  'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==',
  'base64',
);

// A second PNG, two pixels by five (global-setup.ts's portrait fixture): a
// Replace file whose bytes differ from UPLOAD_FIXTURE_PNG's.
const REPLACEMENT_PNG = Buffer.from(
  'iVBORw0KGgoAAAANSUhEUgAAAAIAAAAFCAIAAADg0arLAAAAEElEQVR4nGNoSDgARAx4KAAaEhBBYmj1UwAAAABJRU5ErkJggg==',
  'base64',
);

// The /admin/media/tasks fixture: one task on the board, one image attached
// to it, both made by this file's own accessibility group.
//
// The title is distinct from anything tasks.spec.ts creates on purpose. The
// suite runs eight workers against ONE server and ONE database, so this file
// putting a card on the shared board is visible to that spec too — its own
// assertions are all scoped by title (`.board-card`, { hasText: ... }) or
// are `not.toHaveCount(0)`, neither of which an extra card can break, and
// the settings-log counts it does pin are a different table entirely.
const A11Y_ATTACHMENT_TASK = 'E2E A11y Attachment Fixture';
const A11Y_ATTACHMENT_FILE = 'e2e-a11y-attachment.png';
// Real alt text rather than none, so the assertion below distinguishes an
// attribute carrying what the uploader typed from an attribute that is
// merely present. alt="" is also valid on this screen (the figcaption
// carries the filename, size, uploader and date beside it) and
// tasks.spec.ts's own no-alt upload puts that case on this same list.
const A11Y_ATTACHMENT_ALT = 'A hand-drawn sketch of the intake, attached by the e2e fixture.';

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

// A browser already carrying the coach's session cookie, from the state the
// provisioning test saved. See coachStateFile in playwright.config.ts for why
// this is not simply a signIn() call per test: the per-username sign-in
// limiter caps attempts at ten, and this file has more coach tests than that.
async function coachBrowser(
  browser: Browser,
  options: { javaScriptEnabled?: boolean; hasTouch?: boolean } = {},
): Promise<{ context: BrowserContext; page: Page }> {
  const context = await browser.newContext({ storageState: coachStateFile, ...options });
  if (options.javaScriptEnabled === false) {
    markUnscripted(context);
  }
  const page = await context.newPage();
  return { context, page };
}

// The words a person's photo is described with on their row in
// /admin/media/people (alt text per use): a save of a photo with none is
// refused, and the public card draws these.
const PERSON_PHOTO_WORDS = 'An e2e photograph of a person';
// A changed photo is described again: words are for the photo they described.
const NEW_PERSON_PHOTO_WORDS = 'A newer e2e photograph of a person';

// Uploads a PNG through /admin/media under `key`, with a scripted session:
// upload needs JavaScript.
async function uploadImage(page: Page, key: string) {
  await gotoSettled(page, '/admin/media');
  await openAddImage(page);
  await page.locator('#upload-key').fill(key);
  await page.locator('input[type="file"]').setInputFiles({
    name: `${key}.png`,
    mimeType: 'image/png',
    buffer: UPLOAD_FIXTURE_PNG,
  });
  await clickSettled(page, '#upload-submit');
  await expect(page.locator(`#media-tile-${assetIdPart(key)}`)).toBeVisible({ timeout: 20_000 });
}

// /admin/media's "+ Add an image": the upload form in its popup.
async function openAddImage(page: Page) {
  await clickSettled(page, '#media-add');
  await expect(page.locator('dialog#media-add-dialog[open]')).toBeVisible();
  await expect(page.locator('#upload-key')).toBeFocused();
}

// An image's popup on /admin/media, opened from its tile.
async function openImagePopup(page: Page, key: string) {
  await clickSettled(page, `#media-tile-${assetIdPart(key)}`);
  await expect(page.locator('dialog#media-image-dialog[open]')).toBeVisible();
}


// Unlisted image files the review tests plant in the server's media tree, and
// remove again: a real PNG, so the review offers Add to image list.
function plantUnlisted(relativePaths: string[]) {
  for (const relative of relativePaths) {
    const full = joinPath(mediaDir, relative);
    mkdirSync(joinPath(full, '..'), { recursive: true });
    writeFileSync(full, UPLOAD_FIXTURE_PNG);
  }
}

function removePlanted(relativePaths: string[]) {
  for (const relative of relativePaths) {
    rmSync(joinPath(mediaDir, relative), { force: true });
  }
}

// Creates a page through the CMS and returns its LIVE slug, once the fields
// are saved into its draft.
//
// Every test here works on a page it made itself rather than on one of the
// seeded fixtures. The suite runs eight workers against ONE server and ONE
// database, so a spec that changed a seeded page would affect what another
// worker sees, intermittently and confusingly.
//
// Since the editor works on drafts (drafts spec §3), "New page" makes a page
// that is not on the site, slugged new-page[-N], with an empty draft, and Save
// draft writes the slug, title and navigation label here into that draft only.
// The page keeps its generated slug, and its editor its address, until a
// Publish. So without `published` the slug returned is the generated one, read
// off the editor's Preview link, and `fields.slug` is the one the draft holds;
// with `published: true` the draft is published (publishDraft), the page is
// live under `fields.slug`, and that is what is returned.
async function createPage(
  page: Page,
  fields: { slug: string; title: string; published?: boolean },
  options: { scripted?: boolean } = {},
): Promise<string> {
  const scripted = options.scripted ?? true;

  await gotoSettled(page, '/admin/pages');
  await clickSettled(page, '#new-page');
  // "New page" routes straight into the editor for the page it just made.
  if (scripted) await page.waitForURL(/\/admin\/pages\/[^/?]+/);
  await expect(page.locator('#page-title')).toHaveValue('Untitled page');
  // A new page starts with a draft, so its banner links to the draft's
  // preview (the bar's Preview is a button the server answers).
  const href = (await page.locator('#draft-banner-preview').getAttribute('href')) ?? '';
  const live = href.match(/\/admin\/pages\/([^/?]+)\/preview/)?.[1];
  expect(live, `no page slug in the banner's Preview link '${href}'`).toBeTruthy();

  // From a fresh load of the editor's own address: a Wt handler that reports
  // and rebuilds sends both in one response, and a field filled mid-patch is
  // silently cleared (gotoSettled has the detail). saveForm re-fetches this
  // same address to read the draft back.
  await openPageEditor(page, live!, 'Untitled page');
  await saveForm(
    page,
    [
      ['#page-slug', fields.slug],
      ['#page-title', fields.title],
      ['#page-nav-label', fields.title],
    ],
    '#save-draft',
  );
  if (fields.published) {
    await publishDraft(page, live!);
    return fields.slug;
  }
  return live!;
}

// Publishes the saved draft of the page whose LIVE slug is `slug`, from a
// fresh load of its editor, and returns once the editor says it is published.
// The same presses with or without JavaScript: Publish… asks first, in a popup
// or (without) in a box at the top of the form, and Publish confirms.
async function publishDraft(page: Page, slug: string) {
  await gotoSettled(page, `/admin/pages/${slug}`);
  await clickSettled(page, '#publish-page');
  await expect(page.locator('#publish-confirm')).toBeVisible();
  await clickSettled(page, '#publish-confirm');
  await expectToastContaining(page, 'Published.');
}

// Deletes a page from its editor, through its confirmation, and waits for the
// move to the pages list: navigating sooner cancels the delete in flight.
async function deletePage(page: Page, slug: string, title: string) {
  await openPageEditor(page, slug, title);
  await clickSettled(page, '#delete-page');
  await clickSettled(page, '#delete-page-confirm');
  await page.waitForURL(/\/admin\/pages(\?|$)/);
  await waitForDomQuiet(page);
}

// A live page whose one section (a hero, the first type) names the image
// `key`: made, given the section, and published, since the image worklists
// and re-pointing read live content. Returns the section's id prefix as the
// published page's editor has it (a draft-only section's prefix changes once
// Publish gives it a row).
async function publishedPageNamingImage(
  page: Page,
  fields: { slug: string; title: string },
  key: string,
): Promise<string> {
  const live = await createPage(page, fields);
  await clickSettled(page, '#add-section');
  const sectionType = page.locator('select[id^="section-"][id$="-type"]');
  await expect(sectionType).toHaveCount(1);
  await openPageEditor(page, live, fields.title);
  await expect(sectionType).toHaveCount(1);
  const draftPrefix = (await sectionType.getAttribute('id'))!.replace(/-type$/, '');
  // A key the image list lacks has nothing to describe, so no words.
  await saveForm(page, [[`#${draftPrefix}-asset-key`, key]], '#save-draft');
  await publishDraft(page, live);
  await openPageEditor(page, fields.slug, fields.title);
  return (await sectionType.getAttribute('id'))!.replace(/-type$/, '');
}

// Opens a saved page's editor from scratch. Every caller that edits a page it
// has already saved goes through this rather than carrying on with the form in
// front of it — see createPage for why a rebuilt form is not a settled one,
// and gotoSettled for why arriving at one is not either.
//
// A fresh load draws every section closed; each is then opened by its
// summary, as a person would before typing into it. Only on arriving: a
// section a redraw closes later is a regression these tests should see.
async function openPageEditor(page: Page, slug: string, expectedTitle: string) {
  await gotoSettled(page, `/admin/pages/${slug}`);
  await expect(page.locator('#page-title')).toHaveValue(expectedTitle);
  for (const id of await sectionIds(page)) {
    await openSection(page, id);
  }
}

// Creates an event through the CMS and returns once it is saved.
//
// Extracted so the accessibility group can populate /admin/events itself
// instead of inheriting it from the editing test. content/events.json ships
// EMPTY, so without this the events screen has nothing to scan.
//
// The start date is deliberately in the past: /admin/events lists everything,
// which is what this populates, while /upcoming-events filters to the future,
// so this event never changes Upcoming Events under a scan another worker is
// running. It DOES change /schedule, briefly: it is published (so the list
// and History name it) and at once unpublished, and in that window /schedule
// shows it under its season. A shared server makes that difference matter: a
// scan of /schedule that lands in the window sees one more row.
async function createEvent(page: Page, title: string) {
  await gotoSettled(page, '/admin/events');
  await clickSettled(page, '#new-event');
  // Reloaded before it is touched, for the reason createPage records.
  await page.waitForURL(/\/admin\/events\/[^/?]+/);
  await gotoSettled(page, new URL(page.url()).pathname);
  await expect(page.locator('#event-title')).toHaveValue('Untitled event');

  // One transaction, not three fills and a click. Three separate one-field
  // calls each verify their own field and then hand the tree back — so a swap
  // during the second could silently clear the first, and only the third would
  // be provably in place at the moment of the save.
  await saveForm(
    page,
    [
      ['#event-title', title],
      ['#event-date', '2020-03-12'], ['#event-start-time', '08:30'],
      ['#event-location', 'Northtown build space'],
    ],
    '#save-draft',
  );
  // Published, so the list names it by its title and History has its rows;
  // then taken off again, so no public page (the schedule) changes under a
  // scan another worker is running.
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await clickSettled(page, '#publish-event');
  await clickSettled(page, page.locator('dialog#editor-dialog[open] #publish-confirm'));
  await expectToastContaining(page, 'Published.');
  await clickSettled(page, '#unpublish-event');
  await clickSettled(page, page.locator('dialog#editor-dialog[open] #unpublish-confirm'));
  await expectToastContaining(page, 'Unpublished.');
}

// ── The authorization boundary, part one: it needs no fixtures ──────────────

// Deliberately OUTSIDE the serial group below, and this is a judgement worth
// arguing rather than a tidying-up.
//
// Everything after this point depends on two accounts provisioned through
// single-use claim links, which forces serial mode with retries: 0 (a group
// retry would re-run the provisioning against links already spent). The cost
// of that is total: ANY failure anywhere in the group reports every later test
// as "did not run". Under load that is not hypothetical — it is exactly what
// happened, and the run that lost the fixture step also silently dropped the
// only automated pin the project has on the authorization boundary. A test
// that reports "did not run" in a line nobody reads is worth less than no
// test at all, because its absence is invisible.
//
// This assertion needs no fixture, no session and no state. Coupling it to the
// CMS provisioning chain bought nothing and cost its reliability, so it does
// not join it, and declaring it first means it has already run before anything
// else can fail.
//
// retries: 0, like every group here. A second attempt at an authorization
// assertion only makes a real regression intermittent.
test.describe('the admin surface as a stranger sees it', () => {
  test.describe.configure({ mode: 'default', retries: 0 });

  test('/admin is a 404 for a signed-out visitor, disclosing nothing', async ({ page }) => {
    const response = await gotoSettled(page, '/admin');

    // A real 404 status, not a soft one, and specifically not 401 or 403:
    // either of those confirms the surface exists to anyone who asks.
    expect(response?.status(), '/admin should answer 404 to a stranger').toBe(404);

    await expect(page.locator('main h1')).toContainText('Page not found');
    await expect(page).toHaveTitle('Page not found | Northtown Robotics');

    // Nothing about the response may hint that there is something here. Not the
    // admin sub-nav, not a sign-in prompt (which would say "there is something
    // worth signing in for"), not a link into the surface.
    await expect(page.locator('nav[aria-label="Admin sections"]')).toHaveCount(0);
    await expect(page.locator('#signin-username')).toHaveCount(0);
    expect(await adminLinkTargets(page)).toEqual([]);

    const body = (await page.locator('body').textContent()) ?? '';
    expect(body).not.toMatch(/Site administration|administer|permission|not authorised|not authorized|forbidden/i);

    // The sub-paths too: a 404 on /admin alone would be worth very little if
    // /admin/pages answered anything else. /admin/inbox, /admin/media and
    // /admin/media/people joined the implemented set in Part B and get the
    // identical check — a 404 on the six original screens and a live
    // sign-in prompt on these three would disclose exactly as much as no
    // gate at all. /admin/media/tasks is here for a sharper reason than
    // completeness: it is the one screen that puts every photograph on the
    // board, minors included, on a single page.
    for (const path of [
      '/admin/pages',
      '/admin/robots',
      '/admin/history',
      '/admin/inbox',
      '/admin/media',
      '/admin/media/people',
      '/admin/media/tasks',
      // The overview's worklist pages, gated like every other /admin path.
      '/admin/worklists/missing',
      '/admin/worklists/needs-input',
    ]) {
      const sub = await gotoSettled(page, path);
      expect(sub?.status(), `${path} should answer 404 to a stranger`).toBe(404);
      await expect(page.locator('main h1')).toContainText('Page not found');
    }
  });
});

// ── Fixtures ────────────────────────────────────────────────────────────────

// The serial group is now ONLY the provisioning, and shrinking it to that is
// the most valuable change in this file.
//
// It has to be serial: the fixture accounts are claimed through single-use
// links, so a group retry would re-run this against links already spent,
// failing it on a cause unrelated to whatever broke and masking the real
// failure behind it. That is the same argument members.spec.ts records.
//
// But serial mode's cost is total — ANY failure inside the group reports every
// later test as "did not run" — and it used to wrap the whole file. One flake
// in the revert test therefore took the other nine tests with it, INCLUDING
// ALL SEVEN AXE SCANS. A run that silently skipped the entire accessibility
// gate and a green run look nearly identical in the summary, which makes the
// gate untrustworthy: the thing that is supposed to catch a regression is
// missing exactly when something else is already wrong.
//
// So the blast radius is now one test. Everything below is in its own group,
// depends only on this fixture and on the seeded content, and fails on its own
// terms. Nothing below is serial, and nothing below inherits a skip.
//
// Tagged @setup: playwright.config.ts runs it in the `setup` project, before
// `main` starts, because two parts of the editing cycle run in other workers at
// the same time as the rest of this file, and all of them need the coach this
// saves. `main` leaves it out.
test.describe('fixture accounts', { tag: '@setup' }, () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('provisions a coach and a mentor through the accounts panel', async ({ page, context }) => {
    await claimAccount(page, readBootstrapClaimPath(), cmsAdminCredentials.password);
    await signIn(page, cmsAdminCredentials);
    await expect(page.getByRole('link', { name: 'Site admin' })).toBeVisible();

    const claims: Record<string, string> = {};
    let previous = '';

    for (const [who, roleLabel] of [
      [coachCredentials, 'Coach'],
      [mentorCredentials, 'Mentor'],
    ] as Array<[Credentials, string]>) {
      // A fresh load of /admin/accounts/new per account (createAccount), and
      // the role in the same submitForm group as the text fields: a select
      // reset by a tree swap silently gives the DEFAULT role, so the mentor
      // fixture would be a member and the /admin 404 assertion it exists for
      // would pass for the wrong reason.
      const path = await createAccount(page, who.username, who.username, roleLabel);
      expect(path, 'each account must get its own claim link').not.toBe(previous);
      claims[who.username] = path;
      previous = path;
    }

    // Claimed in their own contexts, signed out, exactly as a real member would.
    for (const who of [coachCredentials, mentorCredentials]) {
      const fresh = await context.browser()!.newContext();
      const freshPage = await fresh.newPage();
      await claimAccount(freshPage, claims[who.username], who.password);
      await fresh.close();
    }

    // The mentor is a mentor: signed in, with no accounts panel, because
    // manage_users and administer_site travel together in capabilities_for().
    // If this ever shows the panel, the role assignment above silently failed
    // and the 404 assertion below would be passing for the wrong reason.
    const mentorContext = await context.browser()!.newContext();
    const mentorPage = await mentorContext.newPage();
    await signIn(mentorPage, mentorCredentials);
    await expect(mentorPage.getByRole('link', { name: 'Manage accounts' })).toHaveCount(0);
    await expect(mentorPage.getByRole('link', { name: 'Site admin' })).toHaveCount(0);
    await mentorContext.close();

    // The coach's session, saved once for every test below to reuse. The coach
    // DOES get the accounts panel, which is the other half of the same
    // capability mapping: this is the account the CMS is driven as, so a coach
    // silently created with the wrong role has to fail here rather than turn
    // into a confusing 404 twelve tests later.
    const coachContext = await context.browser()!.newContext();
    const coachPage = await coachContext.newPage();
    await signIn(coachPage, coachCredentials);
    await expect(coachPage.getByRole('link', { name: 'Site admin' })).toBeVisible();
    await coachContext.storageState({ path: coachStateFile });
    await coachContext.close();
  });
});

// ── The authorization boundary, part two: this one needs the fixture ────────

// Out of the serial group, which is as unskippable as this assertion can be
// made. It genuinely cannot be freed the way the signed-out one was: it needs
// an account that is really signed in and really lacks administer_site, and
// the ONLY thing in this system that assigns role `mentor` is the accounts
// panel — which is the provisioning above. That dependency is real and I am
// not going to pretend it away.
//
// What changes is the failure mode. Provisioning is now the only thing that
// can take this test out, and if it does, this FAILS rather than reporting
// "did not run" — because it will try to sign in as an account that does not
// exist. A loud failure and a silent skip are worth very different amounts
// when the thing being skipped is the capability gate.
//
// retries: 0 is deliberate and applies to every group in this file. This is an
// assertion about authorization; a second attempt at it would only make a real
// regression intermittent.
test.describe('the authorization boundary, with a session', () => {
  test.describe.configure({ mode: 'default', retries: 0 });

  test('/admin is a 404 for a signed-in mentor', async ({ page }) => {
    // The assertion this whole spec exists for. try_admin_path checks a
    // CAPABILITY, not a session — so a member who is genuinely signed in, with a
    // genuine session cookie, must still get the same indistinguishable 404 as a
    // stranger. This is what fails if administer_site is ever granted to the
    // wrong role in capabilities_for().
    await signIn(page, mentorCredentials);

    const response = await gotoSettled(page, '/admin');
    expect(response?.status(), '/admin should answer 404 to a signed-in mentor').toBe(404);
    await expect(page.locator('main h1')).toContainText('Page not found');
    await expect(page.locator('nav[aria-label="Admin sections"]')).toHaveCount(0);
    expect(await adminLinkTargets(page)).toEqual([]);

    // Still signed in — the 404 is about capability, not about the session
    // having quietly ended, which would make this pass for the wrong reason.
    await gotoSettled(page, '/members');
    await expect(page.locator('.account-panel')).toBeVisible();

    for (const path of [
      '/admin/pages',
      '/admin/pages/frc',
      '/admin/events',
      '/admin/history',
      '/admin/inbox',
      '/admin/media',
      '/admin/media/people',
      '/admin/media/tasks',
      '/admin/worklists/unlisted',
      '/admin/worklists/problems',
    ]) {
      const sub = await gotoSettled(page, path);
      expect(sub?.status(), `${path} should answer 404 to a signed-in mentor`).toBe(404);
      await expect(page.locator('main h1')).toContainText('Page not found');
    }
  });

});

// ── The authorization boundary, part three: revoked while the tab is open ───

// northtown_app::handle_path re-reads the actor's role and capabilities on
// EVERY internal path change, before try_admin_path and try_tasks_path. This
// is the test for that ordering, and the ordering is the whole of it:
// refreshing AFTER dispatch would leave the account's previous authority
// deciding which screen it gets, and every unit test in the project would
// still pass — no test target constructs northtown_app, so nothing below the
// browser can see this.
//
// Three properties have to hold together or the test proves nothing:
//
//   1. The demotion is real, done by one account to another through the
//      accounts panel — not a database poke — so the refreshed row is the row
//      the UI actually wrote.
//   2. The victim's session is ALREADY LIVE and already holds the admin
//      surface, so there is a stale `auth::session_data` in memory to catch.
//   3. The navigation that follows is an INTERNAL PATH CHANGE, not a reload.
//      This is the load-bearing one. A reload builds a fresh WApplication and
//      re-reads the session in the constructor, so it would 404 even with the
//      refresh deleted — the assertion would pass against the bug. The
//      sentinel on `window` below is what tells the two apart: it survives an
//      internal navigation and cannot survive a document load.
//
// Verified by mutation, and the mutation that was actually RUN was deletion:
// removing the `admin::refresh_actor` call from handle_path() turns this test
// red — `main h1` reads "Pages", i.e. the page editor rendered under the
// demoted account's previous authority — and leaves all 1094 unit tests green.
// Moving the call after the try_*_path dispatch follows by the same mechanism
// but was not measured, so it is not claimed here.
test.describe('the authorization boundary, revoked mid-session', () => {
  test.describe.configure({ mode: 'default', retries: 0 });

  // retries: 0 is not inherited decoration here, it is required: this test
  // mints an account through a single-use claim link and then permanently
  // demotes it, so a second attempt would find the username taken.
  test('a coach demoted mid-session gets the 404 on the next internal navigation', async ({
    browser,
  }) => {
    // ── The demoting coach: e2e-coach, from the state the fixture group saved.
    const { context: demoter, page: demoterPage } = await coachBrowser(browser);
    const victim = revokedCoachCredentials;

    // ── Mint the victim, with role Coach, through the accounts panel.
    //
    // A fresh load first, and the role in the SAME submitForm group as the
    // text fields, for the reasons the fixture group above records at length.
    // The role matters more here than anywhere else in this file: an account
    // silently created with the DEFAULT role would 404 out of /admin from the
    // very first navigation, and this test would then pass without ever
    // demoting anybody.
    const claimPath = await createAccount(demoterPage, victim.username, victim.username, 'Coach');

    // ── The victim claims, signs in, and opens the admin surface for real.
    const victimContext = await browser.newContext();
    const victimPage = await victimContext.newPage();
    await claimAccount(victimPage, claimPath, victim.password);
    await signIn(victimPage, victim);

    await gotoSettled(victimPage, '/admin/pages');
    // Not merely "not a 404": this is the state the demotion has to take
    // away, so it is asserted positively. If the admin surface were never
    // reached, the 404 below would be measuring nothing.
    await expect(victimPage).toHaveTitle('Site administration | Northtown Robotics');
    const adminNav = victimPage.locator('nav[aria-label="Admin sections"]');
    await expect(adminNav).toBeVisible();
    // The member area's Admin link, an internal path link. Not an admin tab:
    // those are page links (widgets/page_link.hpp), each a document load,
    // which is exactly the navigation property 3 rules out.
    const adminLink = victimPage.locator('nav.member-area a[href$="/admin"]');
    await expect(adminLink).toHaveCount(1);

    // The sentinel. Property 3 above: this global belongs to THIS document,
    // and a full page load replaces the document and takes it with it.
    await victimPage.evaluate(() => {
      (window as unknown as { __sessionSentinel?: string }).__sessionSentinel = 'live';
    });

    // ── The demotion, through the account's own Manage page and the
    // documented `role-select-<user_id>` / `apply-role-<user_id>` pair.
    const userId = await openManagePage(demoterPage, victim.username);

    // Mentor, not Parent: mentor keeps use_task_board, so what this removes
    // is administer_site alone rather than every capability at once. A victim
    // stripped of everything could 404 for a reason that has nothing to do
    // with the admin gate.
    await submitForm(
      demoterPage,
      [[`#role-select-${userId}`, { option: 'Mentor' }]],
      `#apply-role-${userId}`,
    );
    await expect(manageStatus(demoterPage)).toContainText(
      `Changed the role for '${victim.username}' to Mentor.`,
    );

    // ── The navigation under test: a click on a link already on the victim's
    // screen. No reload, no goto, nothing that could rebuild the session.
    await clickSettled(victimPage, adminLink);
    await victimPage.waitForURL(/\/admin(\?|$)/);
    await waitForDomQuiet(victimPage);

    // The navigation really was internal. Asserted BEFORE the 404, because a
    // 404 reached by a full document load would be the reload-is-new-session
    // rule passing for this test and telling us nothing about handle_path.
    const sentinel = await victimPage.evaluate(
      () => (window as unknown as { __sessionSentinel?: string }).__sessionSentinel,
    );
    expect(sentinel, 'the navigation must be an internal path change, not a page load').toBe(
      'live',
    );

    // And the demoted coach gets the site's ordinary 404 — the same
    // indistinguishable answer a stranger gets, not a 403 and not a prompt.
    await expect(victimPage.locator('main h1')).toContainText('Page not found');
    // The Admin link the focus was on went with the rebuilt header: the
    // focus is on the page's heading, never left on <body>.
    await expect(victimPage.locator('main h1')).toBeFocused();
    await expect(victimPage.locator('nav[aria-label="Admin sections"]')).toHaveCount(0);
    expect(await adminLinkTargets(victimPage)).toEqual([]);
    const body = (await victimPage.locator('body').textContent()) ?? '';
    expect(body).not.toMatch(/Site administration|not authorised|not authorized|forbidden/i);

    // Still signed in. What was revoked is the capability, not the session —
    // and without this the test would also pass if the refresh had signed the
    // account out, which is a different behaviour with a different meaning
    // (that one is reserved for an account that no longer exists).
    await gotoSettled(victimPage, '/members');
    await expect(victimPage.locator('.account-panel')).toBeVisible();
    await expect(victimPage.getByRole('link', { name: 'Manage accounts' })).toHaveCount(0);
    await expect(victimPage.getByRole('link', { name: 'Site admin' })).toHaveCount(0);

    await victimContext.close();
    await demoter.close();
  });

  // The On the site switch pressed after the person lost the right: the press
  // is refused and said as an alert, the switch is put back, and the focus is
  // the switch's, not the summary's. Mints and demotes an account of its own
  // (retries: 0 above), and acts on a coach it adds itself, never a seeded one.
  test('a refused On the site switch is put back and keeps the focus', async ({ browser }) => {
    const name = 'E2E Switch Refused Coach';
    const { context: demoter, page: demoterPage } = await coachBrowser(browser);
    const victimContext = await browser.newContext();
    const victimPage = await victimContext.newPage();
    const victim = switchRefusedCoachCredentials;
    try {
      // The coach the press will act on: added by the demoter, Not on site.
      await gotoSettled(demoterPage, '/admin/media/people');
      await expect(demoterPage.locator('html')).toHaveAttribute('data-scripted', /.*/);
      await clickSettled(demoterPage, '#staff-add');
      await expect(demoterPage.locator('#staff-add-name')).toBeFocused();
      await demoterPage.locator('#staff-add-name').fill(name);
      await clickSettled(demoterPage, '#staff-add-save');
      await expectToastContaining(demoterPage, `Added ${name}.`);

      const claimPath = await createAccount(demoterPage, victim.username, victim.username, 'Coach');
      await claimAccount(victimPage, claimPath, victim.password);
      await signIn(victimPage, victim);

      await gotoSettled(victimPage, '/admin/media/people');
      await victimPage.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const i = await openPerson(victimPage, 'staff', name);
      await expect(victimPage.locator('dialog#person-dialog[open]')).toBeVisible();
      const onSite = victimPage.locator(`#staff-on-site-${i}`);
      const stored = await onSite.isChecked();
      expect(stored).toBe(false);

      const userId = await openManagePage(demoterPage, victim.username);
      await submitForm(demoterPage, [[`#role-select-${userId}`, { option: 'Mentor' }]], `#apply-role-${userId}`);
      await expect(manageStatus(demoterPage)).toContainText(`Changed the role for '${victim.username}' to Mentor.`);

      await clickSettled(victimPage, onSite);
      await expect(victimPage.locator('#person-summary')).toBeVisible();
      await expect(onSite).toBeChecked({ checked: stored });
      await expect(onSite).toBeFocused();
    } finally {
      try {
        await gotoSettled(demoterPage, '/admin/media/people');
        if ((await personCard(demoterPage, 'staff', name).count()) > 0) {
          const i = await gotoPersonPage(demoterPage, 'staff', name);
          await clickSettled(demoterPage, `#staff-delete-${i}`);
          await clickSettled(demoterPage, `#staff-delete-confirm-${i}-action`);
          await expect(personCard(demoterPage, 'staff', name)).toHaveCount(0);
        }
      } finally {
        await victimContext.close();
        await demoter.close();
      }
    }
  });
});

// ── A demotion rebuilds the header under the focus ──────────────────────────

// northtown_app::populate_member_area rebuilds the member area when a
// navigation finds the account's capabilities changed. A control the focus
// was in leaves the page with it; the focus goes to the same control in the
// new header when there is one, else to the page's heading, never <body>
// (ui::member_area_focus). Both demotions are real, through Manage, and both
// navigations are internal (the sentinel), as in the test above.
test.describe('the header rebuilt under the focus', () => {
  test.describe.configure({ mode: 'default', retries: 0 });

  // retries: 0 for the reason above: the account is minted once and demoted.
  test('the focus stays on a member link that survives a demotion, and goes to the heading when its control does not', async ({
    browser,
  }) => {
    const { context: demoter, page: demoterPage } = await coachBrowser(browser);
    const victim = focusDemotedCoachCredentials;
    const claimPath = await createAccount(demoterPage, victim.username, victim.username, 'Coach');

    const victimContext = await browser.newContext();
    const victimPage = await victimContext.newPage();
    try {
      await claimAccount(victimPage, claimPath, victim.password);
      await signIn(victimPage, victim);
      await gotoSettled(victimPage, '/');
      await expect(victimPage.locator('#member-tasks')).toBeVisible();
      await expect(victimPage.locator('#member-admin')).toBeVisible();
      await victimPage.evaluate(() => {
        (window as unknown as { __sessionSentinel?: string }).__sessionSentinel = 'live';
      });
      const userId = await openManagePage(demoterPage, victim.username);
      const demote = async (role: string) => {
        await submitForm(demoterPage, [[`#role-select-${userId}`, { option: role }]], `#apply-role-${userId}`);
        await expect(manageStatus(demoterPage)).toContainText(
          `Changed the role for '${victim.username}' to ${role}.`,
        );
      };
      const sentinel = () =>
        victimPage.evaluate(() => (window as unknown as { __sessionSentinel?: string }).__sessionSentinel);

      // ── Coach to Mentor, with the focus on Tasks: the click that moves to
      // /tasks finds the demotion and rebuilds the header, which keeps Tasks.
      await demote('Mentor');
      await clickSettled(victimPage, '#member-tasks');
      await victimPage.waitForURL(/\/tasks(\?|$)/);
      await waitForDomQuiet(victimPage);
      expect(await sentinel(), 'the navigation must be an internal path change').toBe('live');
      await expect(victimPage.locator('#member-admin')).toHaveCount(0);
      await expect(victimPage.locator('#member-tasks')).toBeFocused();
      // The board ticks: held, so Back (not a tick) is what finds the next demotion.
      await holdLiveTicks(victimPage);

      // ── Mentor to Parent, with the focus on Tasks: Back to / finds it and
      // rebuilds a header with no Tasks, so the focus goes to the heading.
      await victimPage.locator('#member-tasks').focus();
      await expect(victimPage.locator('#member-tasks')).toBeFocused();
      await demote('Parent');
      await victimPage.goBack();
      await victimPage.waitForURL((url) => url.pathname === '/');
      await waitForDomQuiet(victimPage);
      expect(await sentinel(), 'Back must be an internal path change').toBe('live');
      await expect(victimPage.locator('#member-tasks')).toHaveCount(0);
      await expect(victimPage.locator('main h1')).toBeFocused();
      // A parent keeps the bell (every signed-in role has one, for the
      // document notice), with no "View all notifications": /notifications
      // is the 404 for them.
      await expect(victimPage.locator('#notification-toggle')).toBeVisible();
      await clickSettled(victimPage, '#notification-toggle');
      await expect(victimPage.locator('#notification-panel')).toBeVisible();
      await expect(victimPage.locator('#notifications-view-all')).toHaveCount(0);
    } finally {
      await victimContext.close();
      await demoter.close();
    }
  });

  // Documents is the one link every role keeps, so each demotion rebuilds a
  // header that still has it: the focus on it is given to the new link. The
  // rebuild removes the old link, so without that rule the focus lands where
  // Wt.js puts it (its own focus history), never the new Documents link.
  test('the focus stays on Documents through a demotion to Mentor and one to Parent', async ({ browser }) => {
    const { context: demoter, page: demoterPage } = await coachBrowser(browser);
    const victim = documentsFocusCoachCredentials;
    const claimPath = await createAccount(demoterPage, victim.username, victim.username, 'Coach');

    const victimContext = await browser.newContext();
    const victimPage = await victimContext.newPage();
    try {
      await claimAccount(victimPage, claimPath, victim.password);
      await signIn(victimPage, victim);
      await gotoSettled(victimPage, '/');
      await expect(victimPage.locator('#member-documents')).toBeVisible();
      await expect(victimPage.locator('#member-admin')).toBeVisible();
      await victimPage.evaluate(() => {
        (window as unknown as { __sessionSentinel?: string }).__sessionSentinel = 'live';
      });
      const userId = await openManagePage(demoterPage, victim.username);
      const demote = async (role: string) => {
        await submitForm(demoterPage, [[`#role-select-${userId}`, { option: role }]], `#apply-role-${userId}`);
        await expect(manageStatus(demoterPage)).toContainText(
          `Changed the role for '${victim.username}' to ${role}.`,
        );
      };
      const sentinel = () =>
        victimPage.evaluate(() => (window as unknown as { __sessionSentinel?: string }).__sessionSentinel);
      // The element the focus is on is the one the rebuild put there, not
      // the link that was pressed: that one is gone from the page.
      const documentsLink = victimPage.locator('#member-documents');
      await documentsLink.evaluate((el) => {
        (el as HTMLElement & { __before?: boolean }).__before = true;
      });

      // ── Coach to Mentor: pressing Documents moves to /documents, which
      // finds the demotion and rebuilds the header without Admin.
      await demote('Mentor');
      await clickSettled(victimPage, '#member-documents');
      await victimPage.waitForURL((url) => url.pathname === '/documents');
      await waitForDomQuiet(victimPage);
      expect(await sentinel(), 'the navigation must be an internal path change').toBe('live');
      await expect(victimPage.locator('#member-admin')).toHaveCount(0);
      await expect(documentsLink).toBeFocused();
      expect(
        await documentsLink.evaluate((el) => (el as HTMLElement & { __before?: boolean }).__before === true),
        'the header was rebuilt: the focused Documents link is a new element',
      ).toBe(false);

      // ── Mentor to Parent, the focus put on Documents by hand: Back to /
      // finds it and rebuilds a header holding Documents alone.
      await documentsLink.focus();
      await documentsLink.evaluate((el) => {
        (el as HTMLElement & { __before?: boolean }).__before = true;
      });
      await demote('Parent');
      await victimPage.goBack();
      await victimPage.waitForURL((url) => url.pathname === '/');
      await waitForDomQuiet(victimPage);
      expect(await sentinel(), 'Back must be an internal path change').toBe('live');
      await expect(victimPage.locator('#member-tasks')).toHaveCount(0);
      await expect(documentsLink).toBeFocused();
      expect(
        await documentsLink.evaluate((el) => (el as HTMLElement & { __before?: boolean }).__before === true),
        'the header was rebuilt: the focused Documents link is a new element',
      ).toBe(false);
    } finally {
      await victimContext.close();
      await demoter.close();
    }
  });
});

// ── The editing cycle ───────────────────────────────────────────────────────

// Five tests that were serial for no reason anyone could point at. Each one
// creates the page it works on (e2e-cms-* slugs, never a seeded page — the
// suite runs eight workers against ONE server and ONE database), so none of
// them needs any state from the others. Serial mode was giving them nothing
// and was costing every test after the first failure.
//
// In three parts, two of them in workers of their own: this file is the
// suite's longest after the accessibility state sweep, and run end to end in
// one worker it was most of the suite's wall time. The first part (pages,
// sections, the menu order, the admin tabs and the overview, then the inbox)
// makes its own pages and its own messages and touches no image, robot,
// sponsor or person; so does the albums part further down. The rest of the
// cycle and everything after it in this file share the coach's working copies
// of the seeded robot and sponsor, the image list and the people, so they stay
// one queue, in order, as they were.
test.describe('the editing cycle, in a worker of its own', () => {
  test.describe.configure({ mode: 'parallel' });

  test.describe('the editing cycle: pages, the admin tabs and the inbox', () => {
    test.describe.configure({ mode: 'default', retries: 0 });

    test('a coach can draft a page, publish it, and see it on the public site', async ({ browser }) => {
      const { context: coach, page } = await coachBrowser(browser);
      const live = await createPage(page, { slug: 'e2e-cms-cycle', title: 'E2E Draft Title' });
      let published = false;
      try {
        // Not on the site, with a draft: the list says so in words, never a colour.
        await gotoSettled(page, '/admin/pages');
        const row = page.locator('tr', { has: page.locator(`a[aria-label="Edit ${live}"]`) });
        await expect(row.locator('.page-row-state')).toContainText('Not on site');
        await expect(row.locator('.page-row-state')).toContainText('Draft');

        // Retitle and publish in one press, which is the ordinary way this
        // happens: Publish's label says it saves first.
        await openPageEditor(page, live, 'E2E Draft Title');
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await setForm(page, [
          ['#page-title', 'E2E Published Title'],
          ['#page-nav-label', 'E2E Published'],
        ]);
        await clickSettled(page, '#publish-page');
        await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
        await expect(page.locator('#publish-summary')).toHaveText("Published the new page 'e2e-cms-cycle'");
        await clickSettled(page, '#publish-confirm');
        published = true;
        await expectToastContaining(page, 'Published.');
        // The address follows the page to its published slug.
        await expect(page).toHaveURL(/\/admin\/pages\/e2e-cms-cycle$/);
        // This tab's own nav has the page, without a reload.
        await expect(page.locator('nav[aria-label="Main"] a[href$="/e2e-cms-cycle"]')).toHaveCount(1);

        await gotoSettled(page, '/admin/pages');
        const liveRow = page.locator('tr', { has: page.locator('a[aria-label="Edit e2e-cms-cycle"]') });
        await expect(liveRow.locator('.page-row-state')).toHaveText('Live');

        // The public route, anonymously: a real 200 with the NEW title as its h1.
        const anonymous = await browser.newContext();
        const visitor = await anonymous.newPage();
        const response = await gotoSettled(visitor, '/e2e-cms-cycle');
        expect(response?.status()).toBe(200);
        await expect(visitor.locator('main h1')).toHaveText('E2E Published Title');

        // And in the navigation, which is built from the published pages — the half
        // of "published" that a status code alone does not cover.
        await expect(
          visitor.locator('nav[aria-label="Main"] a[href$="/e2e-cms-cycle"]'),
        ).toHaveCount(1);
        await anonymous.close();
      } finally {
        try {
          await deletePage(page, published ? 'e2e-cms-cycle' : live, published ? 'E2E Published Title' : 'E2E Draft Title');
        } finally {
          await coach.close();
        }
      }
    });

    test('an unpublished page 404s anonymously and previews with its banner for a coach', async ({
      browser,
    }) => {
      const { context: coach, page } = await coachBrowser(browser);
      // Not on the site, under its generated slug; its draft holds the title.
      const live = await createPage(page, { slug: 'e2e-cms-draft', title: 'E2E Draft Preview' });

      // Both halves in one test on purpose. Asserted apart, either half can regress
      // into the other — a preview that leaks to everyone, or a gate that also
      // locks out the person who has to look before publishing — and the surviving
      // test keeps passing.
      const anonymous = await browser.newContext();
      const visitor = await anonymous.newPage();
      const refused = await gotoSettled(visitor, `/${live}`);
      expect(refused?.status(), 'an unpublished page must 404 for a stranger').toBe(404);
      await expect(visitor.locator('main h1')).toContainText('Page not found');
      await expect(visitor.locator('main')).not.toContainText('E2E Draft Preview');
      await expect(visitor.locator('main')).not.toContainText('Untitled page');
      await expect(
        visitor.locator(`nav[aria-label="Main"] a[href$="/${live}"]`),
      ).toHaveCount(0);
      // Nor is the draft's slug a page.
      expect((await anonymous.request.get('/e2e-cms-draft')).status()).toBe(404);
      await anonymous.close();

      // The live (Not on site) page, previewed at its address: the draft's
      // title is not on it, because the draft is not live.
      const preview = await gotoSettled(page, `/${live}`);
      expect(preview?.status(), 'a coach previewing a draft must get a real page').toBe(200);
      await expect(page.locator('main h1')).toHaveText('Untitled page');
      const banner = page.locator('p.draft-banner');
      await expect(banner).toBeVisible();
      await expect(banner).toContainText('Not published');
      await coach.close();
    });

    test('reverting restores the earlier text and makes the history longer, not shorter', async ({
      browser,
    }) => {
      const { context: coach, page } = await coachBrowser(browser);

      await createPage(page, { slug: 'e2e-cms-revert', title: 'E2E Revert One', published: true });

      await openPageEditor(page, 'e2e-cms-revert', 'E2E Revert One');
      await saveForm(page, [['#page-title', 'E2E Revert Two']], '#save-draft');
      await publishDraft(page, 'e2e-cms-revert');

      const anonymous = await browser.newContext();
      const visitor = await anonymous.newPage();
      await gotoSettled(visitor, '/e2e-cms-revert');
      await expect(visitor.locator('main h1')).toHaveText('E2E Revert Two');

      await gotoSettled(page, '/admin/history');
      const rows = page.locator('table.admin-table tbody tr');
      // This page's rows only: History is site-wide, and other workers on the
      // shared server record revisions (a reorder, a publish) at any moment.
      const pageRows = (p: typeof page) =>
        p
          .locator('table.admin-table tbody tr')
          .filter({ has: p.locator('.revision-entity', { hasText: 'e2e-cms-revert' }) });
      const before = await pageRows(page).count();

      // The revision recorded by the second publish holds the state BEFORE it,
      // i.e. the title "E2E Revert One" — a revision records what a page used to
      // be, which is what makes reverting to it a restore.
      //
      // Selected by its SUMMARY rather than by being the newest row. Only the
      // second publish moved the title alone, so "Changed title" identifies exactly
      // one revision, whereas "newest for this entity" silently picks a different
      // one the moment anything else records a revision against this page — which
      // an extra "Saved with no changes" would do, and whose snapshot is the state
      // this test is trying to revert AWAY from.
      const mine = rows
        .filter({ has: page.locator('.revision-entity', { hasText: 'e2e-cms-revert' }) })
        .filter({ has: page.locator('.revision-summary', { hasText: 'Changed title' }) });
      await expect(mine).toHaveCount(1);
      await clickSettled(page, mine.locator('button'));

      await expectToastContaining(page, 'restored to revision');

      // The public page really moved back.
      await gotoSettled(visitor, '/e2e-cms-revert');
      await expect(visitor.locator('main h1')).toHaveText('E2E Revert One');
      await anonymous.close();

      // And the history got LONGER. A revert that deleted the revision it restored
      // would leave the site with no record that the revert happened and no way to
      // put the change back — and it would still pass every assertion above.
      await gotoSettled(page, '/admin/history');
      await expect(pageRows(page)).toHaveCount(before + 1);
      await coach.close();
    });

    test('sections reorder through the move buttons with JavaScript disabled', async ({ browser }) => {
      // The move buttons ARE the reorder mechanism; drag-to-reorder is an
      // enhancement layered on top. So the plain form post is the path that has to
      // keep working, and the only way to prove it is to take the script away —
      // the same argument routes.spec.ts makes about the contact form.
      const { context, page } = await coachBrowser(browser, { javaScriptEnabled: false });

      // A draft, reordered and read back through its Preview: the live page
      // only changes at Publish (Task 9).
      const live = await createPage(page, { slug: 'e2e-cms-order', title: 'E2E Order' }, { scripted: false });

      const sectionTypes = page.locator('select[id^="section-"][id$="-type"]');
      await clickSettled(page, '#add-section');
      await expect(sectionTypes).toHaveCount(1);
      await clickSettled(page, '#add-section');
      await expect(sectionTypes).toHaveCount(2);
      await openPageEditor(page, live, 'E2E Order');

      // Ids are keyed on the stable row id, never the ordinal, so they have to be
      // read off the DOM rather than guessed — which is exactly the property that
      // keeps them pointing at the same section after a reorder. Each section
      // gets a body: a heading with nothing under it is not rendered publicly.
      const sectionTypeIds = await sectionTypes.evaluateAll((nodes) => nodes.map((n) => n.id));
      expect(sectionTypeIds).toHaveLength(2);
      const [first, second] = sectionTypeIds.map((id) => id.replace(/-type$/, ''));

      await saveForm(
        page,
        [
          [`#${first}-heading`, 'Alpha Section'],
          [`#${first}-body`, 'Alpha words.'],
          [`#${second}-heading`, 'Beta Section'],
          [`#${second}-body`, 'Beta words.'],
        ],
        '#save-draft',
      );

      // The sections' own headings, below the preview's note (an h2 too).
      const headings = page.locator('.content-page section h2');
      await gotoSettled(page, `/admin/pages/${live}/preview`);
      await expect(headings).toHaveText(['Alpha Section', 'Beta Section']);

      // Move the first one later, then submit. Nothing is dragged, nothing is
      // scripted: the <details> opens in the browser alone.
      await openPageEditor(page, live, 'E2E Order');
      await expect(page.locator(`#${first}-heading`)).toHaveValue('Alpha Section');
      await expect(page.locator(`#${first}-first`)).toBeDisabled();
      await expect(page.locator(`#${first}-earlier`)).toBeDisabled();
      await clickSettled(page, `#${first}-later`);
      await expectToast(page, 'Moved Alpha Section to position 2 of 2.');
      // The order is the list's: the moved section second, and drawn open, as
      // a press inside it keeps it.
      expect(await sectionIds(page)).toEqual([second, first]);
      await expect(page.locator(`#${first} > details`)).toHaveJSProperty('open', true);
      await clickSettled(page, '#save-draft');
      await expectSaved(page);

      await gotoSettled(page, `/admin/pages/${live}/preview`);
      await expect(headings).toHaveText(['Beta Section', 'Alpha Section']);

      await context.close();
    });

    test('the Pages list sets the menu order: a drag, the keyboard, and Move up without JavaScript', async ({
      browser,
    }) => {
      // Two pages of this test's own, published, so they are in the menu. Only
      // their order relative to each other is checked: other specs add pages
      // (at the end) and move their own meanwhile, and a move here is placed
      // between the pages drawn either side of it, which nobody else moves.
      const stamp = Date.now().toString(36);
      const first = { slug: `e2e-order-a-${stamp}`, title: `E2E Order A ${stamp}` };
      const second = { slug: `e2e-order-b-${stamp}`, title: `E2E Order B ${stamp}` };
      const { context, page } = await coachBrowser(browser);
      const made: (typeof first)[] = [];
      try {
        await createPage(page, { ...first, published: true });
        made.push(first);
        await createPage(page, { ...second, published: true });
        made.push(second);

        await gotoSettled(page, '/admin/pages');
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await expect(page.locator('#pages-order-note')).toHaveText(
          'Pages on the site appear in the main navigation in this order.',
        );
        expect(await page.locator('#pages-admin-list th').allTextContents()).not.toContain('Navigation order');
        const rowOf = (slug: string) => page.locator('tr[data-page-id]', { has: page.locator(`a[aria-label="Edit ${slug}"]`) });
        const idOf = async (slug: string) => (await rowOf(slug).getAttribute('data-page-id'))!;
        const a = await idOf(first.slug);
        const b = await idOf(second.slug);
        const listed = async () =>
          page.locator('#pages-admin-list tr[data-page-id]').evaluateAll((rows) => rows.map((r) => r.getAttribute('data-page-id')));
        const navSlugs = async (where: Page) =>
          where
            .locator('nav[aria-label="Main"] a')
            .evaluateAll((links) => links.map((l) => new URL((l as HTMLAnchorElement).href).pathname.slice(1)));
        const adjacent = (order: (string | null)[], x: string, y: string) => order.indexOf(y) - order.indexOf(x) === 1;

        const grip = (id: string) => page.locator(`#pages-grip-${id}`);
        await expect(grip(b)).toHaveAccessibleName(`Move ${second.title}`);
        await expect(page.locator(`#pages-up-${b}`)).toHaveAccessibleName(`Move ${second.title} up`);

        // B dragged above A.
        await grip(b).scrollIntoViewIfNeeded();
        const from = (await grip(b).boundingBox())!;
        await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2);
        await page.mouse.down();
        await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2 - 10, { steps: 3 });
        const target = (await rowOf(first.slug).boundingBox())!;
        await page.mouse.move(target.x + target.width / 2, target.y + target.height * 0.2, { steps: 12 });
        await expect(page.locator('body > .pages-drop-bar')).toBeVisible();
        await page.mouse.up();
        await expectToastContaining(page, `Moved ${second.title} to position `);
        expect(adjacent(await listed(), b, a)).toBe(true);
        await expect(grip(b)).toBeFocused();
        // This tab's menu follows at once.
        await expect.poll(async () => adjacent(await navSlugs(page), second.slug, first.slug)).toBe(true);

        // From the keyboard: Space lifts, Down moves one place, Enter drops.
        await page.keyboard.press('Space');
        await expect(page.locator(`#pages-row-${b}.is-drag-origin`)).toBeVisible();
        await page.keyboard.press('ArrowDown');
        await expect(page.locator('#drag-status')).toContainText('in the menu order.');
        await page.keyboard.press('Enter');
        // The drag's toast may still be showing with the same opening words, so
        // the order itself is what is waited for.
        await expect.poll(async () => adjacent(await listed(), a, b)).toBe(true);
        await expect(grip(b)).toBeFocused();

        // A visitor's menu is the list's order.
        const anonymous = await browser.newContext();
        const visitor = await anonymous.newPage();
        await gotoSettled(visitor, '/');
        expect(adjacent(await navSlugs(visitor), first.slug, second.slug)).toBe(true);
        await anonymous.close();

        // Without JavaScript: no grip, and Move up posts.
        const plain = await coachBrowser(browser, { javaScriptEnabled: false });
        try {
          await gotoSettled(plain.page, '/admin/pages');
          await expect(plain.page.locator('[data-pages-grip]')).toHaveCount(0);
          await submitForm(plain.page, [], `#pages-up-${b}`);
          await expect
            .poll(async () =>
              adjacent(
                await plain.page
                  .locator('#pages-admin-list tr[data-page-id]')
                  .evaluateAll((rows) => rows.map((r) => r.getAttribute('data-page-id'))),
                b,
                a,
              ),
            )
            .toBe(true);
        } finally {
          await plain.context.close();
        }
      } finally {
        for (const made_ of made) await deletePage(page, made_.slug, made_.title);
        await context.close();
      }
    });

    test('a drag that scrolls the Pages list drops where its bar was at the release', async ({ browser }) => {
      const { context, page } = await coachBrowser(browser);
      // A short window, so the list is taller than it and the drag must scroll.
      await page.setViewportSize({ width: 1280, height: 500 });
      const live = await createPage(page, { slug: `e2e-cms-scroll-drag-${Date.now().toString(36)}`, title: 'E2E Scroll Drag' });
      try {
        await gotoSettled(page, '/admin/pages');
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        const ids = () => page.locator('#pages-admin-list tr[data-page-id]').evaluateAll((r) => r.map((x) => x.getAttribute('data-page-id')!));
        const mine = (await page.locator('tr[data-page-id]', { has: page.locator(`a[aria-label="Edit ${live}"]`) }).getAttribute('data-page-id'))!;
        // A new page is drawn after every older one (another worker's page,
        // made since, may follow it on the shared server).
        const order = await ids();
        expect(order.slice(order.indexOf(mine) + 1).every((id) => Number(id) > Number(mine))).toBe(true);
        const grip = page.locator(`#pages-grip-${mine}`);
        await grip.scrollIntoViewIfNeeded();
        const startScroll = await page.evaluate(() => scrollY);
        expect(startScroll).toBeGreaterThan(0);
        // The gap the bar is drawn in, read in the release's own event, before
        // the gesture sees it.
        await page.evaluate(() => {
          window.addEventListener(
            'pointerup',
            () => {
              const bar = document.querySelector('body > .pages-drop-bar') as HTMLElement | null;
              if (!bar || bar.hidden) return;
              const middle = bar.getBoundingClientRect().top + bar.getBoundingClientRect().height / 2;
              const next = Array.from(document.querySelectorAll('#pages-admin-list tr[data-page-id]')).find(
                (r) => r.getBoundingClientRect().top + 4 >= middle,
              );
              (window as unknown as { barBefore?: string }).barBefore = next?.getAttribute('data-page-id') ?? 'end';
            },
            { capture: true, once: true },
          );
        });
        const from = (await grip.boundingBox())!;
        await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2);
        await page.mouse.down();
        await page.mouse.move(from.x + from.width / 2, from.y + from.height / 2 - 10, { steps: 3 });
        // Held in the top edge band: the page scrolls under the pointer, and it
        // is let go while still scrolling, over a row of the list.
        await page.mouse.move(from.x + from.width / 2, 20, { steps: 8 });
        await expect
          .poll(() =>
            page.evaluate(
              ([x, start]) => {
                const over = document.elementFromPoint(x, 20)?.closest('#pages-admin-list tr[data-page-id]');
                return !!over && scrollY < start - 100;
              },
              [from.x + from.width / 2, startScroll] as const,
            ),
          )
          .toBe(true);
        await page.mouse.up();
        const before = await page.evaluate(() => (window as unknown as { barBefore?: string }).barBefore);
        expect(before, 'the bar was shown at the release').toBeTruthy();
        await expectToastContaining(page, 'to position ');
        await expect.poll(async () => {
          const now = await ids();
          return now[now.indexOf(mine) + 1];
        }).toBe(before);
      } finally {
        await deletePage(page, live, 'E2E Scroll Drag');
        await context.close();
      }
    });

    test('a section opened by its summary stays open when the form is redrawn', async ({ browser }) => {
      const { context, page } = await coachBrowser(browser);
      const live = await createPage(page, { slug: 'e2e-cms-accordion', title: 'E2E Accordion' });
      const sectionTypes = page.locator('select[id^="section-"][id$="-type"]');
      await clickSettled(page, '#add-section');
      await expect(sectionTypes).toHaveCount(1);
      await clickSettled(page, '#add-section');
      await expect(sectionTypes).toHaveCount(2);
      // A fresh load: both sections drawn closed.
      await gotoSettled(page, `/admin/pages/${live}`);
      await expect(page.locator('#page-title')).toHaveValue('E2E Accordion');
      const [first, second] = await sectionIds(page);
      const details = (id: string) => page.locator(`#${id} > details`);
      await expect(details(first)).toHaveJSProperty('open', false);
      await expect(details(second)).toHaveJSProperty('open', false);

      // Opened by its summary, as a person does; the second left closed.
      await details(first).locator(':scope > summary').click();
      await expect(details(first)).toHaveJSProperty('open', true);

      // Add section redraws every section: the one opened stays open, and
      // nothing here opens it again.
      await clickSettled(page, '#add-section');
      await expect(sectionTypes).toHaveCount(3);
      await waitForDomQuiet(page);
      await expect(details(first)).toHaveJSProperty('open', true);
      await expect(details(second)).toHaveJSProperty('open', false);

      // Closed by its summary, it stays closed through the next redraw.
      await details(first).locator(':scope > summary').click();
      await expect(details(first)).toHaveJSProperty('open', false);
      // The second opened by its summary, then moved down by the third's
      // Move earlier: moved and redrawn, it stays open.
      await details(second).locator(':scope > summary').click();
      await expect(details(second)).toHaveJSProperty('open', true);
      // The section Add made is drawn open.
      const [, , third] = await sectionIds(page);
      await expect(details(third)).toHaveJSProperty('open', true);
      await clickSettled(page, `#${third}-earlier`);
      await expectToast(page, /^Moved .* to position 2 of 3\.$/);
      await waitForDomQuiet(page);
      expect(await sectionIds(page)).toEqual([first, third, second]);
      await expect(details(first)).toHaveJSProperty('open', false);
      await expect(details(third)).toHaveJSProperty('open', true);
      await expect(details(second)).toHaveJSProperty('open', true);

      await context.close();
    });

    test("a section's bar says its new type as soon as the Type changes", async ({ browser }) => {
      const { context, page } = await coachBrowser(browser);
      const live = await createPage(page, { slug: 'e2e-cms-bar-type', title: 'E2E Bar Type' });
      const sectionTypes = page.locator('select[id^="section-"][id$="-type"]');
      await clickSettled(page, '#add-section');
      await expect(sectionTypes).toHaveCount(1);
      await gotoSettled(page, `/admin/pages/${live}`);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const [id] = await sectionIds(page);
      await openSection(page, id);
      const summary = page.locator(`#${id} > details > summary`);
      // A new section is a Hero, its heading blank.
      await expect(page.locator(`#${id}-heading`)).toHaveValue('');
      await expect(summary).toHaveText('Hero (no heading), Hero, section 1 of 1');

      // Chosen, not saved and not redrawn: the bar follows in the browser.
      await page.locator(`#${id}-type`).selectOption({ label: 'Gallery' });
      await expect(summary).toHaveText('Gallery (no heading), Gallery, section 1 of 1');
      await expect(summary.locator('.visually-hidden')).toHaveText(', Gallery, section 1 of 1');
      await expect(page.locator(`#${id}`)).toHaveAttribute('data-section-untitled', 'Gallery (no heading)');
      // A heading typed is still the bar's words; the type stays in the suffix.
      await page.locator(`#${id}-heading`).fill('Our photos');
      await expect(summary).toHaveText('Our photos, Gallery, section 1 of 1');
      await page.locator(`#${id}-type`).selectOption({ label: 'Text' });
      await expect(summary).toHaveText('Our photos, Text, section 1 of 1');

      // And the server draws the same once the list is redrawn.
      await page.locator(`#${id}-heading`).fill('');
      await clickSettled(page, '#add-section');
      await expect(sectionTypes).toHaveCount(2);
      await waitForDomQuiet(page);
      await expect(summary).toHaveText('Text (no heading), Text, section 1 of 2');

      await context.close();
    });

    test('an event can be created, so the events screen has rows to scan', async ({ browser }) => {
      const { context: coach, page } = await coachBrowser(browser);

      await createEvent(page, 'E2E Past Build Session');

      await gotoSettled(page, '/admin/events');
      await expect(page.locator('table.admin-table tbody tr')).not.toHaveCount(0);
      await coach.close();
    });

    test('the admin tab bar: six top tabs, a Content row inside Content, each screen marking its own tab, and rows that scroll at 390px', async ({
      browser,
    }) => {
      const { context: coach, page } = await coachBrowser(browser);
      try {
        const top = page.locator('#admin-nav-top .admin-tab-label');
        const content = page.locator('#admin-nav-content .admin-tab-label');
        const contentTab = page.locator('#admin-tab-content');
        // A coach is not offered Terminals, which is an admin's alone by role.
        const expectedTop = ['Overview', 'Content', 'Accounts', 'History', 'Inbox'];
        const expectedContent = ['Pages', 'Robots', 'Sponsors', 'Events', 'Photos', 'Media', 'People', 'Documents'];
        for (const [path, current, inContent] of [
          ['/admin', 'Overview', false],
          ['/admin/worklists/needs-input', 'Overview', false],
          ['/admin/pages/frc', 'Pages', true],
          ['/admin/media', 'Media', true],
          ['/admin/media/people', 'People', true],
          ['/admin/documents', 'Documents', true],
          ['/admin/accounts', 'Accounts', false],
          ['/admin/accounts/new', 'Accounts', false],
          ['/admin/history', 'History', false],
          ['/admin/inbox', 'Inbox', false],
        ] as const) {
          await gotoSettled(page, path);
          await expect(top, path).toHaveText(expectedTop);
          // The second row only inside Content, with Content the current section.
          if (inContent) {
            await expect(content, path).toHaveText(expectedContent);
            await expect(contentTab, path).toHaveAttribute('aria-current', 'true');
          } else {
            await expect(page.locator('#admin-nav-content'), path).toHaveCount(0);
            await expect(contentTab, path).not.toHaveAttribute('aria-current', /.*/);
          }
          const marked = page.locator('nav[aria-label="Admin sections"] a[aria-current="page"]');
          await expect(marked, path).toHaveCount(1);
          await expect(marked.locator('.admin-tab-label'), path).toHaveText(current);
        }
        // Pressing Content goes to Pages.
        await expect(contentTab).toHaveAttribute('href', /\/admin\/pages$/);
        // Each tab is a page link: no session id rides along into a new tab.
        for (const href of await page.locator('nav[aria-label="Admin sections"] a').evaluateAll((as) =>
          as.map((a) => a.getAttribute('href') ?? ''),
        )) {
          expect(href).not.toContain('wtd=');
        }

        // At 1280px neither row scrolls sideways.
        await page.setViewportSize({ width: 1280, height: 800 });
        await gotoSettled(page, '/admin/media/people');
        for (const row of ['#admin-nav-top', '#admin-nav-content']) {
          expect(await page.locator(row).evaluate((el) => el.scrollWidth > el.clientWidth), row).toBe(false);
        }

        // At 390px each row is one line that scrolls sideways inside its own
        // named region; the page does not.
        await page.setViewportSize({ width: 390, height: 800 });
        await gotoSettled(page, '/admin/media/people');
        for (const [row, name] of [
          ['#admin-nav-top', 'Site admin'],
          ['#admin-nav-content', 'Content'],
        ] as const) {
          const region = page.locator(row);
          await expect(region).toHaveAttribute('role', 'region');
          await expect(region).toHaveAttribute('tabindex', '0');
          await expect(page.getByRole('region', { name, exact: true })).toHaveCount(1);
          const lines = await region
            .locator('li')
            .evaluateAll((items) => new Set(items.map((li) => Math.round(li.getBoundingClientRect().top))).size);
          expect(lines, row).toBe(1);
        }
        // Seven content tabs are wider than a phone: that row scrolls.
        expect(await page.locator('#admin-nav-content').evaluate((el) => el.scrollWidth > el.clientWidth)).toBe(true);
        expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(390);
        // The last tab of each row can be scrolled to, and the page still does not move.
        for (const last of ['.admin-nav-inbox a', '#admin-tab-people']) {
          await page.locator(last).scrollIntoViewIfNeeded();
          await expect(page.locator(last)).toBeInViewport();
          expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(390);
        }
      } finally {
        await coach.close();
      }
    });

    test('an admin tab changes the screen in place: the page keeps its place, focus stays on the tab', async ({
      browser,
    }) => {
      const { context: coach, page } = await coachBrowser(browser);
      try {
        // As the partner reached it: the member area's Admin link, then the
        // bar, from a scrolled page.
        await page.setViewportSize({ width: 1024, height: 360 });
        await gotoSettled(page, '/');
        await clickSettled(page, 'nav.member-area a[href="/admin"]');
        await expect(page.locator('#admin-tab-overview')).toHaveAttribute('aria-current', 'page');
        // Content, then a tab in its row, then back out to the top row.
        for (const [tab, url, current] of [
          ['#admin-tab-content', /\/admin\/pages$/, 'true'],
          ['#admin-tab-robots', /\/admin\/robots$/, 'page'],
          ['#admin-tab-history', /\/admin\/history$/, 'page'],
          ['#admin-tab-overview', /\/admin$/, 'page'],
        ] as const) {
          await expectTabKeepsPlace(page, tab, url, current);
        }

        // A Ctrl-click is the browser's: a new tab at the tab's address, no
        // session id in it, and this tab as it was.
        await expectTabKeepsPlace(page, '#admin-tab-content', /\/admin\/pages$/, 'true');
        const here = page.url();
        const [opened] = await Promise.all([
          coach.waitForEvent('page'),
          page.locator('#admin-tab-media').click({ modifiers: ['Control'] }),
        ]);
        await expectTabAt(opened, /\/admin\/media$/);
        await opened.close();
        await page.waitForTimeout(500);
        expect(page.url()).toBe(here);
      } finally {
        await coach.close();
      }
    });

    test('without JavaScript the admin tabs are page links that work', async ({ browser }) => {
      const { context: plain, page } = await coachBrowser(browser, { javaScriptEnabled: false });
      try {
        await gotoSettled(page, '/admin');
        await page.locator('#admin-tab-content').click();
        await expect(page).toHaveURL(/\/admin\/pages$/);
        await expect(page.locator('#admin-tab-pages')).toHaveAttribute('aria-current', 'page');
        await expect(page.locator('#admin-tab-content')).toHaveAttribute('aria-current', 'true');
        await page.locator('#admin-tab-robots').click();
        await expect(page).toHaveURL(/\/admin\/robots$/);
        await expect(page.locator('#admin-tab-robots')).toHaveAttribute('aria-current', 'page');
      } finally {
        await plain.close();
      }
    });

    test('the overview: Recent changes with names and All history, and no Export for a coach', async ({
      browser,
    }) => {
      const { context: coach, page } = await coachBrowser(browser);
      try {
        await gotoSettled(page, '/admin');
        const recent = page.locator('#dashboard-recent');
        await expect(recent.getByRole('heading', { level: 2, name: 'Recent changes' })).toBeVisible();
        // This file's own groups have edited by now; whichever ran, at most five.
        const items = recent.locator('li');
        expect(await items.count()).toBeLessThanOrEqual(5);
        if ((await items.count()) > 0) {
          // A name, never a stored id, and a time in the reader's format,
          // never the database's yyyy-MM-dd.
          await expect(items.first().locator('strong.revision-actor')).not.toHaveText(/^\d+$/);
          await expect(items.first().locator('.revision-when')).not.toContainText(/\d{4}-\d{2}-\d{2}/);
        }
        const all = recent.getByRole('link', { name: 'All history' });
        await expect(all).toHaveAttribute('href', /\/admin\/history$/);

        // Export is the Admin role's: a coach's overview has no such section.
        await expect(page.locator('#dashboard-export')).toHaveCount(0);
        await expect(page.getByRole('button', { name: 'Export the text' })).toHaveCount(0);
        // The terminals section has moved to its own tab, which a coach is not
        // offered.
        await expect(page.getByRole('link', { name: 'Manage attendance terminals' })).toHaveCount(0);
      } finally {
        await coach.close();
      }
    });

    test('the overview offers Export the site\'s text to an Admin, with no server path', async ({ browser }) => {
      const context = await browser.newContext();
      try {
        const page = await context.newPage();
        await signIn(page, cmsAdminCredentials);
        await gotoSettled(page, '/admin');
        const exportCard = page.locator('#dashboard-export');
        await expect(exportCard.getByRole('heading', { level: 2, name: "Export the site's text" })).toBeVisible();
        await expect(exportCard.locator('p')).not.toContainText('/');
        await expect(exportCard.getByRole('button', { name: 'Export the text' })).toBeVisible();
      } finally {
        await context.close();
      }
    });

    test('hovering any admin tab leaves every other tab\'s bounding box unchanged', async ({ browser }) => {
      const { context: coach, page } = await coachBrowser(browser);
      try {
        await gotoSettled(page, '/admin/pages');
        await expectTabsKeepTheirBoxesOnHover(page, '.admin-nav');
        // The Inbox tab stands apart, at the far end of the bar.
        const inbox = await page.locator('.admin-nav-inbox').boundingBox();
        const history = await page.locator('.admin-nav li', { hasText: 'History' }).boundingBox();
        const accounts = await page.locator('.admin-nav li', { hasText: 'Accounts' }).boundingBox();
        expect(inbox && history && accounts).toBeTruthy();
        // Accounts, History, Inbox: the tab before the Inbox sits at the
        // ordinary distance from its neighbour, the Inbox well beyond it.
        const ordinaryGap = history!.x - (accounts!.x + accounts!.width);
        const inboxGap = inbox!.x - (history!.x + history!.width);
        expect(inboxGap).toBeGreaterThan(ordinaryGap * 2);
      } finally {
        await coach.close();
      }
    });

    // ── Inbox, media and people (Part B) ─────────────────────────────────────

    test('the inbox renders a submission and marks it handled, confirmed from a fresh load', async ({
      browser,
    }) => {
      const name = 'E2E Inbox Fixture';

      const visitorContext = await browser.newContext();
      const visitor = await visitorContext.newPage();
      await submitContactMessage(visitor, {
        name,
        email: 'inbox-fixture@example.invalid',
        body: 'Please confirm this reaches the inbox and can be marked handled.',
      });
      await visitorContext.close();

      const { context: coach, page } = await coachBrowser(browser);
      try {
        await gotoSettled(page, '/admin/inbox');
        // .first(): submitContactMessage can file this message twice — see its
        // own comment — so a locator on this exact name has to tolerate a
        // duplicate row rather than throw a strict-mode violation on one.
        await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());
        await expect(page.locator('#inbox-status')).toHaveText('Unhandled');

        await clickSettled(page, '#inbox-mark-handled');
        // The button's own label flipping is the rebuild landing, not the proof
        // this test exists to make — see the fresh reload below for that.
        await expect(page.locator('#inbox-mark-handled')).toHaveText('Mark as unhandled');

        // Read back from a FRESH load, never the screen this click just
        // rebuilt — the identical discipline saveForm's own comment explains
        // for the page editor: a rebuilt form still on screen is not proof the
        // server actually stored anything, only that the client thinks it did.
        // /admin/inbox/all: the default view lists unhandled messages only, so a
        // handled one is read back from the full list.
        await gotoSettled(page, '/admin/inbox/all');
        // .first(): if this message WAS filed twice, only the row this test
        // opened and marked handled is guaranteed to say so.
        const row = page
          .locator('tr')
          .filter({
            has: page.getByRole('link', { name: messageLinkName(name) }),
          })
          .first();
        // Received, From, Subject, Status — see inbox_view.cpp's
        // add_table call for the column order this indexes into.
        await expect(row.locator('td').nth(3)).toHaveText('Handled');
      } finally {
        await deleteContactMessages(page, name);
        await coach.close();
      }
    });

    // "Delete this message permanently…" asks first (the controller's ruling
    // after the partner's gallery one: an action that erases content asks): in
    // the screen's popup with Cancel focused, or in place without JavaScript.
    for (const scripted of [true, false]) {
      test(`deleting a message asks first, ${scripted ? 'in a popup' : 'in place without JavaScript'}`, async ({
        browser,
      }) => {
        const name = scripted ? 'E2E Inbox Delete Asks' : 'E2E Inbox Delete Asks Plain';
        const visitorContext = await browser.newContext();
        const visitor = await visitorContext.newPage();
        await submitContactMessage(visitor, {
          name,
          email: 'inbox-delete-asks@example.invalid',
          subject: 'Disposable',
          body: 'Filed to be deleted by the suite.',
        });
        await visitorContext.close();

        const { context: coach, page: coachPage } = await coachBrowser(browser);
        const actor = scripted ? { context: coach, page: coachPage } : await coachBrowser(browser, { javaScriptEnabled: false });
        const page = actor.page;
        try {
          await gotoSettled(page, '/admin/inbox/all');
          await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());
          if (scripted) {
            await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
          }
          await expect(page.locator('#inbox-delete')).toHaveText('Delete this message permanently…');
          await clickSettled(page, '#inbox-delete');
          const question = scripted ? page.locator('#inbox-confirm-title') : page.locator('#inbox-delete-confirm-question');
          await expect(question).toHaveText(`Delete the message from ${name}, "Disposable"?`);
          await expect(page.locator('#inbox-delete-confirm-action')).toHaveText('Delete permanently');
          if (scripted) {
            await expect(page.locator('dialog[open]')).toHaveCount(1);
            await expect(page.locator('#inbox-delete-confirm-safe')).toBeFocused();
            // Escape is Cancel: the popup closes and focus goes back.
            await page.keyboard.press('Escape');
            await expect(page.locator('dialog[open]')).toHaveCount(0);
            await expect(page.locator('#inbox-delete')).toBeFocused();
            await clickSettled(page, '#inbox-delete');
            await expect(page.locator('#inbox-delete-confirm-safe')).toBeFocused();
          } else {
            await expect(page.locator('#inbox-delete')).toHaveCount(0);
          }
          await clickSettled(page, '#inbox-delete-confirm-safe');
          if (scripted) {
            await expect(page.locator('dialog[open]')).toHaveCount(0);
            await expect(page.locator('#inbox-delete')).toBeFocused();
          } else {
            await expect(page.locator('#inbox-delete-confirm-question')).toHaveCount(0);
          }
          // Still there after Escape and Cancel, from a fresh load.
          await reloadSettled(page);
          await expect(page.locator('#inbox-name')).toHaveText(name);

          await clickSettled(page, '#inbox-delete');
          await clickSettled(page, '#inbox-delete-confirm-action');
          await expect(page.locator('#inbox-deleted')).toBeVisible();
          if (scripted) {
            await expect(page.locator('dialog[open]')).toHaveCount(0);
            await expect(page.locator('#inbox-deleted')).toBeFocused();
          }
          await gotoSettled(page, '/admin/inbox/all');
          await expect(page.getByRole('link', { name: messageLinkName(name) })).toHaveCount(0);
        } finally {
          await deleteContactMessages(coachPage, name);
          if (!scripted) {
            await actor.context.close();
          }
          await coach.close();
        }
      });
    }

    // A message someone else deleted while this question was asked: the press
    // is refused, and the screen is left in one state either way. The question
    // is gone and the refusal is reported (the popup closes, as every refused
    // confirmation's does; in place, the Delete button is back), and with
    // scripts the focus goes to the refusal (focus_after's summary branch).
    for (const scripted of [true, false]) {
      test(`a message deleted elsewhere is refused and the question goes, ${scripted ? 'in a popup' : 'in place without JavaScript'}`, async ({
        browser,
      }) => {
        const name = scripted ? 'E2E Inbox Gone Refused' : 'E2E Inbox Gone Refused Plain';
        const visitorContext = await browser.newContext();
        const visitor = await visitorContext.newPage();
        await submitContactMessage(visitor, {
          name,
          email: 'inbox-gone@example.invalid',
          subject: 'Deleted twice',
          body: 'Filed to be deleted by the suite, twice.',
        });
        await visitorContext.close();

        const { context: other, page: otherPage } = await coachBrowser(browser);
        const actor = await coachBrowser(browser, { javaScriptEnabled: scripted ? undefined : false });
        const page = actor.page;
        try {
          await gotoSettled(page, '/admin/inbox/all');
          await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());
          if (scripted) {
            await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
          }
          await clickSettled(page, '#inbox-delete');
          await expect(page.locator('#inbox-delete-confirm-action')).toBeVisible();

          // Someone else deletes it while the question is asked.
          await deleteContactMessages(otherPage, name);

          await clickSettled(page, '#inbox-delete-confirm-action');
          const summary = page.locator('#inbox-summary');
          await expect(summary).toContainText('This message is no longer in the inbox — someone else deleted it.');
          await expect(page.locator('#inbox-delete-confirm-question')).toHaveCount(0);
          await expect(page.locator('#inbox-delete-confirm-action')).toHaveCount(0);
          await expect(page.locator('#inbox-delete')).toBeVisible();
          if (scripted) {
            await expect(page.locator('dialog[open]')).toHaveCount(0);
            await expect(summary).toBeFocused();
          }
        } finally {
          await deleteContactMessages(otherPage, name);
          await actor.context.close();
          await other.close();
        }
      });
    }

    // A press that began before the question opened never answers it. A
    // finger's: the opener is clicked, and a touch goes down where the action
    // will be before the popup opens (one round trip later, held back here so
    // it surely is later) and lifts once it is open. The tap's click lands on
    // the action, hit-tested when the finger lifts (a mouse's would go to the
    // common ancestor of where it went down and came up, never the action), and
    // it is a single tap, not a double click, so only the "pressed before it
    // opened" half of confirm.js's guard stands between it and the delete.
    test('a press begun before the question opened does not answer it', async ({ browser }) => {
      const name = 'E2E Inbox Early Press';
      const visitorContext = await browser.newContext();
      const visitor = await visitorContext.newPage();
      await submitContactMessage(visitor, {
        name,
        email: 'inbox-early-press@example.invalid',
        subject: 'Pressed early',
        body: 'Filed to be deleted by the suite.',
      });
      await visitorContext.close();

      const { context: coach, page } = await coachBrowser(browser, { hasTouch: true });
      try {
        await gotoSettled(page, '/admin/inbox/all');
        await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

        // Where the action is drawn, learned from one asking and cancelled.
        await clickSettled(page, '#inbox-delete');
        const action = page.locator('#inbox-delete-confirm-action');
        await expect(action).toBeVisible();
        const box = await action.boundingBox();
        expect(box).not.toBeNull();
        await clickSettled(page, '#inbox-delete-confirm-safe');
        await expect(page.locator('dialog[open]')).toHaveCount(0);

        // Every click the page sees, recorded before any document listener
        // (confirm.js's guard among them) can stop it: proof the late press's
        // click really reached the action, so a pass is not a click that went
        // somewhere else.
        await page.evaluate(() => {
          const seen: string[] = [];
          (window as unknown as { ntrSeenClicks: string[] }).ntrSeenClicks = seen;
          window.addEventListener(
            'click',
            (event) => {
              const target = event.target as Element | null;
              seen.push(target && target.id ? target.id : (target?.tagName ?? ''));
            },
            true,
          );
        });

        const at = { x: box!.x + box!.width / 2, y: box!.y + box!.height / 2 };
        let release: () => void = () => {};
        const held = new Promise<void>((resolve) => {
          release = resolve;
        });
        await page.route('**/*', async (route) => {
          if (route.request().method() === 'POST') {
            await held;
          }
          await route.continue();
        });
        const finger = await page.context().newCDPSession(page);
        await page.locator('#inbox-delete').click();
        await finger.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [at] });
        release();
        await expect(page.locator('dialog[open]')).toHaveCount(1);
        await finger.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
        await page.unroute('**/*');

        const seen = await page.evaluate(() => (window as unknown as { ntrSeenClicks: string[] }).ntrSeenClicks);
        expect(seen).toContain('inbox-delete-confirm-action');
        // Any answer the tap sent has had time to come back.
        await waitForDomQuiet(page);
        // Still asked, and the message is still there.
        await expect(page.locator('dialog[open]')).toHaveCount(1);
        await expect(page.locator('#inbox-deleted')).toHaveCount(0);
        await clickSettled(page, '#inbox-delete-confirm-safe');
        await reloadSettled(page);
        await expect(page.locator('#inbox-name')).toHaveText(name);
      } finally {
        await deleteContactMessages(page, name);
        await coach.close();
      }
    });

    test('reply by email link', async ({ browser }) => {
      const name = 'E2E Reply Fixture';

      const visitorContext = await browser.newContext();
      const visitor = await visitorContext.newPage();
      await submitContactMessage(visitor, {
        name,
        email: 'reply-fixture@example.invalid',
        subject: 'About the build',
        body: 'Could we visit your shop?\nWe are a new team.',
      });
      await visitorContext.close();

      const { context: coach, page } = await coachBrowser(browser);
      try {
        await gotoSettled(page, '/admin/inbox');
        await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());
        const reply = page.getByRole('link', { name: 'Reply by email' });
        await expect(reply).toBeVisible();
        await expect(reply).toHaveAttribute('id', 'inbox-reply');
        const href = (await reply.getAttribute('href')) ?? '';
        expect(href.startsWith('mailto:reply-fixture@example.invalid?')).toBe(true);
        expect(href).toContain('subject=Re%3A%20About%20the%20build');
        expect(href).toContain('%0D%0A%3E%20Could%20we%20visit%20your%20shop%3F%0D%0A%3E%20We%20are');
        // Beside the toggle, before it; not an external link.
        expect(await page.locator('#inbox-reply + #inbox-mark-handled').count()).toBe(1);
        expect(await reply.getAttribute('target')).toBeNull();

        // A mail app is not opened in the test; the point is that the link
        // changes nothing on the site.
        await page.reload();
        await expect(page.locator('#inbox-status')).toHaveText('Unhandled');
        // The absent-link case for a stored empty address needs a row the
        // contact form cannot produce and nothing in this suite writes the
        // database directly; test_reply_mailto's "blank email" covers it.
      } finally {
        await deleteContactMessages(page, name);
        await coach.close();
      }
    });

    test('the Inbox tab counts unhandled messages, and the handled view round-trips', async ({ browser }) => {
      const name = 'E2E Inbox Round Trip';

      const visitorContext = await browser.newContext();
      const visitor = await visitorContext.newPage();
      await submitContactMessage(visitor, {
        name,
        email: 'inbox-round-trip@example.invalid',
        body: 'For the tab count and the all/unhandled round trip.',
      });
      await visitorContext.close();

      const { context: coach, page } = await coachBrowser(browser);
      const tab = page.locator('.admin-nav-inbox a');
      const rowFor = page
        .locator('table.admin-table tbody tr')
        .filter({ has: page.getByRole('link', { name: messageLinkName(name) }) })
        .first();
      try {
        await gotoSettled(page, '/admin/inbox');
        // The label and the rows come from the same request, so they agree even
        // while other workers file and delete messages of their own; an absolute
        // number would not.
        const rows = await page.locator('table.admin-table tbody tr').count();
        expect(rows).toBeGreaterThan(0);
        // "Inbox" and the count in a badge, named "Inbox N unhandled": the
        // word saying what the number counts is for a screen reader only.
        await expect(tab).toHaveText(`Inbox ${rows} unhandled`);
        await expect(tab.locator('.admin-nav-count')).toHaveText(String(rows));
        await expect(tab.locator('.admin-nav-count')).toBeVisible();
        await expect(tab.locator('.visually-hidden', { hasText: 'unhandled' })).toHaveCount(1);
        await expect(tab).toHaveAccessibleName(`Inbox ${rows} unhandled`);
        await expect(tab.locator('.admin-tab-label')).toHaveAttribute('data-label', 'Inbox');
        // On every admin screen, not only the inbox's own.
        await gotoSettled(page, '/admin/pages');
        await expect(tab).toHaveText(/^Inbox \d+ unhandled$/);

        // Unopened by this coach, so it is New.
        await gotoSettled(page, '/admin/inbox');
        await expect(rowFor.locator('.inbox-new')).toHaveText('New');
        await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());
        await expect(page.locator('#inbox-status')).toHaveText('Unhandled');
        // Opened, so it is no longer New for this coach — still listed.
        await gotoSettled(page, '/admin/inbox');
        await expect(rowFor).toBeVisible();
        await expect(rowFor.locator('.inbox-new')).toHaveCount(0);

        await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());
        await clickSettled(page, '#inbox-mark-handled');
        await expect(page.locator('#inbox-status')).toHaveText('Handled');

        // Handled: gone from the default view...
        await gotoSettled(page, '/admin/inbox');
        await expect(page.getByRole('link', { name: messageLinkName(name) })).toHaveCount(0);
        // ...and back through "Show handled messages too".
        await clickSettled(page, page.getByRole('link', { name: 'Show handled messages too' }));
        await expect(page).toHaveURL(/\/admin\/inbox\/all$/);
        await expect(rowFor.locator('td').nth(3)).toHaveText('Handled');
        // Still the Inbox tab, marked current.
        await expect(tab).toHaveAttribute('aria-current', 'page');
        await clickSettled(page, page.getByRole('link', { name: 'Show only unhandled messages' }));
        await expect(page).toHaveURL(/\/admin\/inbox$/);
        await expect(page.getByRole('link', { name: 'Show handled messages too' })).toBeVisible();
      } finally {
        await deleteContactMessages(page, name);
        await coach.close();
      }
    });

    test('handled rows are marked and muted', async ({ browser }) => {
      const handledName = 'E2E Inbox Marked Handled';
      const openName = 'E2E Inbox Marked Open';
      const visitorContext = await browser.newContext();
      const visitor = await visitorContext.newPage();
      for (const [name, email] of [
        [handledName, 'inbox-marked-handled@example.invalid'],
        [openName, 'inbox-marked-open@example.invalid'],
      ]) {
        await submitContactMessage(visitor, { name, email, body: 'For the handled-row styling.' });
      }
      await visitorContext.close();

      const { context: coach, page } = await coachBrowser(browser);
      const rowFor = (name: string) =>
        page
          .locator('table.admin-table tbody tr')
          .filter({ has: page.getByRole('link', { name: messageLinkName(name) }) })
          .first();
      try {
        await gotoSettled(page, '/admin/inbox');
        await clickSettled(page, page.getByRole('link', { name: messageLinkName(handledName) }).first());
        await clickSettled(page, '#inbox-mark-handled');
        await expect(page.locator('#inbox-status')).toHaveText('Handled');

        await gotoSettled(page, '/admin/inbox/all');
        const handled = rowFor(handledName);
        await expect(handled).toHaveClass(/inbox-row-handled/);
        await expect(handled.locator('.inbox-status-handled')).toHaveText('Handled');
        const open = rowFor(openName);
        await expect(open).not.toHaveClass(/inbox-row-handled/);
        await expect(open.locator('.inbox-status-unhandled')).toHaveText('Unhandled');
      } finally {
        await deleteContactMessages(page, handledName);
        await deleteContactMessages(page, openName);
        await coach.close();
      }
    });

    test('a new message is tinted with New in its Status cell, and muted once someone else handles it', async ({ browser }) => {
      const name = 'E2E Inbox New Handled';
      const visitorContext = await browser.newContext();
      const visitor = await visitorContext.newPage();
      await submitContactMessage(visitor, { name, email: 'inbox-new-handled@example.invalid', body: 'Handled by someone else.' });
      await visitorContext.close();

      const { context: coach, page } = await coachBrowser(browser);
      const rowFor = page
        .locator('table.admin-table tbody tr')
        .filter({ has: page.getByRole('link', { name: messageLinkName(name) }) })
        .first();
      try {
        // Unopened by this coach: tinted, the subject bold, and New a tag in the
        // Status cell before Unhandled, never in the Subject cell.
        await gotoSettled(page, '/admin/inbox');
        await expect(rowFor).toHaveClass(/inbox-row-new/);
        await expect(rowFor.locator('td').nth(0).locator('.inbox-new')).toHaveCount(0);
        await expect(rowFor.locator('td').nth(3)).toHaveText('New Unhandled');
        await expect(rowFor.locator('td').nth(0)).toHaveCSS('font-weight', '700');
        expect(await rowFor.evaluate((row) => getComputedStyle(row).backgroundColor)).not.toBe('rgba(0, 0, 0, 0)');

        // Handled by another account, which reads it for that account only.
        const adminContext = await browser.newContext();
        const admin = await adminContext.newPage();
        try {
          await signIn(admin, cmsAdminCredentials);
          await gotoSettled(admin, '/admin/inbox');
          await clickSettled(admin, admin.getByRole('link', { name: messageLinkName(name) }).first());
          await clickSettled(admin, '#inbox-mark-handled');
          await expect(admin.locator('#inbox-status')).toHaveText('Handled');
        } finally {
          await adminContext.close();
        }

        // Handled is new to nobody: though this coach never opened it, the row
        // is muted, never tinted, and tagged Handled alone.
        await gotoSettled(page, '/admin/inbox/all');
        await expect(rowFor).toHaveClass(/inbox-row-handled/);
        await expect(rowFor).not.toHaveClass(/inbox-row-new/);
        await expect(rowFor.locator('td').nth(3)).toHaveText('Handled');
        expect(await rowFor.evaluate((row) => getComputedStyle(row).backgroundColor)).toBe('rgba(0, 0, 0, 0)');
      } finally {
        await deleteContactMessages(page, name);
        await coach.close();
      }
    });

    test('the inbox view toggle keeps the scroll', async ({ browser }) => {
      const name = 'E2E Inbox Toggle Scroll';
      const visitorContext = await browser.newContext();
      const visitor = await visitorContext.newPage();
      await submitContactMessage(visitor, { name, email: 'inbox-toggle@example.invalid', body: 'For the toggle.' });
      await visitorContext.close();

      const { context: coach, page } = await coachBrowser(browser);
      try {
        await page.setViewportSize({ width: 1000, height: 300 });
        await gotoSettled(page, '/admin/inbox');
        const toggle = page.locator('#inbox-view-toggle');
        await toggle.scrollIntoViewIfNeeded();
        await page.evaluate(() => window.scrollBy(0, 60));
        await letScrollSettle(page);
        expect(await page.evaluate(() => window.scrollY)).toBeGreaterThan(0);
        await watchScroll(page);
        await clickSettled(page, toggle);
        await expect(page).toHaveURL(/\/admin\/inbox\/all$/);
        await expect(page.locator('#inbox-view-toggle')).toHaveText('Show only unhandled messages');
        await letScrollSettle(page);
        expect(await furthestScroll(page)).toBeLessThan(20);

        await page.locator('#inbox-view-toggle').scrollIntoViewIfNeeded();
        await letScrollSettle(page);
        await watchScroll(page);
        await clickSettled(page, '#inbox-view-toggle');
        await expect(page).toHaveURL(/\/admin\/inbox$/);
        await expect(page.locator('#inbox-view-toggle')).toHaveText('Show handled messages too');
        await letScrollSettle(page);
        expect(await furthestScroll(page)).toBeLessThan(20);
      } finally {
        await deleteContactMessages(page, name);
        await coach.close();
      }
    });

    test('the inbox escapes a hostile submission rather than executing it', async ({ browser }) => {
      const name = 'E2E Hostile Sender';
      const hostileBody = "<script>window.__pwned = true</script>";

      const visitorContext = await browser.newContext();
      const visitor = await visitorContext.newPage();
      await submitContactMessage(visitor, { name, email: 'hostile@example.invalid', body: hostileBody });
      await visitorContext.close();

      const { context: coach, page } = await coachBrowser(browser);
      try {
        await gotoSettled(page, '/admin/inbox');
        // .first(): see submitContactMessage's own comment — a slow-to-confirm
        // submission can be filed twice.
        await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());

        // Rendered as literal text, never executed: inbox_view.cpp routes every
        // field of a submission through set_plain_text, which is
        // Wt::TextFormat::Plain — this is the assertion that fails if that ever
        // regresses to XHTML. Visible verbatim AND inert, both asserted, because
        // either alone would pass on the wrong fix (escaped-but-hidden, or
        // visible-but-somehow-still-executed).
        await expect(page.locator('#inbox-body')).toHaveText(hostileBody);
        expect(await page.evaluate(() => (window as any).__pwned)).toBeUndefined();
      } finally {
        await deleteContactMessages(page, name);
        await coach.close();
      }
    });
  });
});

test.describe('the editing cycle', () => {
  test.describe.configure({ mode: 'default', retries: 0 });

  // The dashboard's image problems are three real lists (one <li> per row,
  // never the comma-joined paragraphs they replaced), and a gallery section's
  // album name is not an image key. The seeded content has eleven gallery
  // sections whose asset_key is an album ("2025", "2024", ...); the dashboard
  // used to report every one of them as a missing image. global-setup.ts no
  // longer provisions images under album names, so if the rule regressed they
  // would show up here as missing rows.
  //
  // Counts and rows are read off ONE page load: other workers upload images
  // into the same server, so a count read after a reload could legitimately
  // differ from the list read before it.
  test("the dashboard's three image lists are lists, and a gallery album is not reported missing", async ({
    browser,
  }) => {
    const { context: coach, page } = await coachBrowser(browser);
    await gotoSettled(page, '/admin');

    // The overview's tiles count only work: the content totals are gone,
    // and every tile is a link with its count, label, help and action.
    const glance = page.locator('#dashboard-glance');
    await expect(glance.getByRole('heading', { level: 2, name: 'Needs attention' })).toBeVisible();
    for (const gone of ['count-pages', 'count-robots', 'count-sponsors', 'count-events']) {
      await expect(page.locator(`#${gone}`)).toHaveCount(0);
    }
    await expect(glance).not.toContainText('Contact messages needing a reply');
    // The seeded content's NEEDS-INPUT markers keep that tile, and the grid, here.
    expect(await glanceCount(page, 'count-needs-input')).toBeGreaterThan(0);
    await expect(page.locator('#dashboard-glance-empty')).toHaveCount(0);
    const needsInput = page.locator('#tile-needs-input');
    await expect(needsInput).toHaveAttribute('href', /admin\/worklists\/needs-input$/);
    await expect(needsInput).toContainText('Text still marked NEEDS-INPUT');
    await expect(needsInput).toContainText('See where');
    // The lists themselves are on pages of their own.
    for (const gone of ['#dashboard-missing', '#dashboard-unlisted', '#dashboard-unused']) {
      await expect(page.locator(gone)).toHaveCount(0);
    }

    // The comma paragraphs are gone.
    await expect(page.locator('p#dashboard-unresolved')).toHaveCount(0);
    await expect(page.locator('p#dashboard-orphans')).toHaveCount(0);

    // Missing: populated by global-setup's unpublished alumni entry, whose
    // photo key nothing provides. Counts and rows are read off ONE page load
    // each: other workers upload images into the same server, so a count
    // read after a reload could legitimately differ from the list read
    // before it — which is why each page carries the tiles too.
    await clickSettled(page, page.locator('#tile-missing'));
    await expect(page.getByRole('heading', { level: 1, name: 'Missing images' })).toBeVisible();
    await expect(page.locator('#tile-missing')).toHaveAttribute('aria-current', 'page');
    const missingRows = page.locator('#dashboard-missing > ul > li');
    await expect(missingRows.filter({ hasText: MISSING_ALUMNI_PHOTO })).toHaveCount(1);
    const missingCount = await glanceCount(page, 'count-unresolved');
    await expect(missingRows).toHaveCount(missingCount);
    // Its use links somewhere real: an alumni photo goes to the people screen.
    const alumniRow = missingRows.filter({ hasText: MISSING_ALUMNI_PHOTO });
    await expect(alumniRow.getByRole('link', { name: /^View/ })).toHaveAttribute('href', /admin\/media\/people$/);

    // No album name is a missing key.
    const pages = JSON.parse(readFileSync(joinPath(__dirname, '..', '..', 'content', 'pages.json'), 'utf8')) as {
      pages: { sections?: { type?: string; asset_key?: string }[] }[];
    };
    const albums = pages.pages.flatMap((p) =>
      (p.sections ?? []).filter((x) => x.type === 'gallery' && x.asset_key).map((x) => x.asset_key as string),
    );
    expect(albums).toContain('2025');
    const missingKeys = await page.locator('#dashboard-missing .worklist-key').allInnerTexts();
    for (const album of albums) {
      expect(missingKeys, `album "${album}" reported as a missing image`).not.toContain(album);
    }

    // Unused: global-setup's fixture.svg is in the image list and nothing
    // refers to it. Each row's thumbnail is decorative (alt="").
    await gotoSettled(page, '/admin/worklists/unused');
    await expect(page.getByRole('heading', { level: 1, name: 'Unused images' })).toBeVisible();
    const unusedRows = page.locator('#dashboard-unused > ul > li');
    await expect(unusedRows.filter({ hasText: 'fixture.svg' })).toHaveCount(1);
    await expect(unusedRows).toHaveCount(await glanceCount(page, 'count-unused'));
    await expect(unusedRows.filter({ hasText: 'fixture.svg' }).locator('img')).toHaveAttribute('alt', '');

    // Unlisted: whatever this run has left (possibly nothing), but always a
    // list or the sentence that replaces an empty one, never both.
    await gotoSettled(page, '/admin/worklists/unlisted');
    await expect(page.getByRole('heading', { level: 1, name: 'Unlisted files' })).toBeVisible();
    const unlistedCount = await glanceCount(page, 'count-orphans');
    if (unlistedCount === 0) {
      await expect(page.locator('#dashboard-unlisted-empty')).toBeVisible();
      await expect(page.locator('#dashboard-unlisted ul')).toHaveCount(0);
    } else {
      await expect(page.locator('#dashboard-unlisted > ul > li')).toHaveCount(unlistedCount);
    }
    // The false "not served" claim is gone, whichever state it is in.
    await expect(page.locator('main')).not.toContainText('They are not served');

    // Needs input: each place, linked to its editor, adding up to the tile.
    await gotoSettled(page, '/admin/worklists/needs-input');
    await expect(page.getByRole('heading', { level: 1, name: 'Needs input' })).toBeVisible();
    const places = page.locator('#dashboard-needs-input > ul > li');
    expect(await places.count()).toBeGreaterThan(0);
    const markers = (await page.locator('#dashboard-needs-input .worklist-meta').allInnerTexts()).reduce(
      (sum, text) => sum + Number(text.split(' ')[0]),
      0,
    );
    expect(markers).toBe(await glanceCount(page, 'count-needs-input'));
    const edit = places.first().getByRole('link', { name: /^Edit / });
    await expect(edit).toHaveAttribute('href', /admin\/(pages|robots|sponsors|events)\/[^/#]+(#[a-z0-9-]+)?$/);
    await clickSettled(page, edit);
    await expect(page.getByRole('heading', { level: 1, name: /^Edit / })).toBeVisible();

    await coach.close();
  });

  // Missing descriptions (alt text per use): a place showing a listed image
  // with no words is a row with "No description" and an Edit link to the editor
  // that describes it. The shared server has no such place of its own, so a
  // robot Not on site is planted with a listed hero and no place.
  test('Missing descriptions lists an undescribed place, and its Edit opens that editor', async ({ browser }) => {
    const name = 'E2E undescribed robot';
    const id = plantUndescribedRobot(name, 'e2e-undescribed-robot', 'robot.robbie-2014.hero');
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin');
      const tile = page.locator('#tile-descriptions');
      await expect(tile).toHaveAttribute('href', /admin\/worklists\/descriptions$/);
      await expect(tile).toContainText('Missing descriptions');
      await clickSettled(page, tile);
      await expect(page.getByRole('heading', { level: 1, name: 'Missing descriptions' })).toBeVisible();
      const rows = page.locator('#dashboard-descriptions > ul > li');
      await expect(rows).toHaveCount(await glanceCount(page, 'count-undescribed'));
      const row = rows.filter({ hasText: `Robot: ${name} (2030)` });
      await expect(row).toHaveCount(1);
      await expect(row).toContainText('No description');
      const edit = row.getByRole('link', { name: /^Edit / });
      await expect(edit).toHaveAttribute('href', new RegExp(`admin/robots/${id}#robot-hero-image$`));
      await clickSettled(page, edit);
      await expect(page).toHaveURL(new RegExp(`/admin/robots/${id}(\\?wtd=[^#]*)?#robot-hero-image$`));
      await expect(page.locator('#robot-name')).toHaveValue(name);

      // Deleting the robot takes it off the list.
      await deleteRobotAt(page, `/admin/robots/${id}`);
      await gotoSettled(page, '/admin/worklists/descriptions');
      await expect(page.locator('#dashboard-descriptions')).not.toContainText(name);
    } finally {
      removeRobotRow(id);
      await coach.close();
    }
  });

  // /unlisted/ is the admin-only preview of a file no image-list entry names —
  // possibly a photograph nobody chose to publish — so its gate is the point.
  // Driven against the real route: the unit tests cover the decision, and only
  // this covers handleRequest calling it, the cookie lookup, the mount, and
  // Wt's own percent-decoding of the path.
  test("an unlisted file's preview is 404 signed out and for a mentor without administer_site, 200 for a coach", async ({
    browser,
    request,
  }) => {
    const previewUrl = (relative: string) => '/unlisted/' + relative.split('/').map(encodeURIComponent).join('/');
    const photo = previewUrl(UNLISTED_PHOTO);
    expect(photo).toContain('%20');
    expect(photo).toContain('%C3%A9');

    const expectHardened = (response: { headers(): Record<string, string> }, what: string) => {
      expect(response.headers()['cache-control'], what).toBe('no-store, private');
      expect(response.headers()['x-content-type-options'], what).toBe('nosniff');
      expect(response.headers()['content-security-policy'], what).toBe(
        "default-src 'none'; style-src 'unsafe-inline'; sandbox",
      );
    };

    // Signed out: the ordinary 404, hardened like every response.
    const stranger = await request.get(photo);
    expect(stranger.status()).toBe(404);
    expectHardened(stranger, 'signed out');
    const notFoundBody = await stranger.text();

    // Signed in without administer_site: the same 404, byte for byte.
    const mentorContext = await browser.newContext();
    const mentorPage = await mentorContext.newPage();
    await signIn(mentorPage, mentorCredentials);
    const mentor = await mentorPage.request.get(photo);
    expect(mentor.status()).toBe(404);
    expectHardened(mentor, 'mentor');
    expect(await mentor.text()).toBe(notFoundBody);
    await mentorContext.close();

    // A coach holds administer_site: the picture, typed by its bytes.
    const { context: coach, page } = await coachBrowser(browser);
    const served = await page.request.get(photo);
    expect(served.status()).toBe(200);
    expect(served.headers()['content-type']).toContain('image/png');
    expectHardened(served, 'coach, 200');
    expect((await served.body()).subarray(0, 4).toString('latin1')).toBe('\x89PNG');

    // Even for a coach: a non-image, a listed image, and a path out of img/
    // are the same 404.
    for (const refused of [
      previewUrl(UNLISTED_NOT_IMAGE),
      '/unlisted/img/fixture.svg',
      '/unlisted/img/%2e%2e/manifest.json',
      '/unlisted/manifest.json',
    ]) {
      const response = await page.request.get(refused);
      expect(response.status(), refused).toBe(404);
      expectHardened(response, refused);
      expect(await response.text(), refused).toBe(notFoundBody);
    }
    await coach.close();
  });

  test('a .DS_Store and a spaced filename appear as unlisted rows', async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    await gotoSettled(page, '/admin/worklists/unlisted');

    const rows = page.locator('#dashboard-unlisted > ul > li');
    const photoRow = rows.filter({ hasText: UNLISTED_PHOTO });
    const litterRow = rows.filter({ hasText: UNLISTED_NOT_IMAGE });
    await expect(photoRow).toHaveCount(1);
    await expect(litterRow).toHaveCount(1);

    // The photo's thumbnail comes from the preview, and really loads.
    const thumb = photoRow.locator('img.worklist-thumb');
    await expect(thumb).toHaveAttribute('alt', '');
    await expect(thumb).toHaveAttribute('src', /^\/unlisted\/img\/e2e%20unlisted%20photo%20%C3%A9\.png$/);
    await expect
      .poll(() => thumb.evaluate((img) => (img as HTMLImageElement).complete && (img as HTMLImageElement).naturalWidth))
      .toBeGreaterThan(0);

    // The litter has no picture to show, and says so in words.
    await expect(litterRow.locator('img')).toHaveCount(0);
    await expect(litterRow.locator('.worklist-badge')).toHaveText('Not an image');

    await coach.close();
  });

  // ── The review popups ─────────────────────────────────────────────────
  //
  // Each test plants its OWN unlisted files under names nothing else uses and
  // removes only those, because every spec shares one server and one media
  // tree. The manifest is never edited from here: entries are made and removed
  // through the app's own actions, so another worker's save is never refused
  // as "changed on disk".

  test('reviewing and deleting an unlisted file removes the row and focuses the next one', async ({ browser }) => {
    const planted = ['img/e2e-review-delete-a.png', 'img/e2e-review-delete-b.png'];
    plantUnlisted(planted);
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/worklists/unlisted');
      const rows = page.locator('#dashboard-unlisted > ul > li');
      const row = rows.filter({ hasText: planted[0] });
      await expect(row).toHaveCount(1);
      // The glance counts the list's rows, so the two agree before and after.
      // Never "before - 1": the delete re-checks every row against the disk
      // (sync_after_adoption), so another worker's planted file removed in
      // the meantime leaves this page's list too, and the global count can
      // drop by more than this test's one.
      expect(await glanceCount(page, 'count-orphans')).toBe(await rows.count());
      // The row after it, whichever that is in this run: b at the latest.
      const nextButton = row.locator('xpath=following-sibling::li[1]').getByRole('button', { name: /^Review/ });
      const nextId = await nextButton.getAttribute('id');
      expect(nextId).not.toBeNull();

      await clickSettled(page, row.getByRole('button', { name: `Review ${planted[0]}` }));
      const dialog = page.locator('dialog#review-dialog[open]');
      await expect(dialog).toBeVisible();
      await expect(dialog).toContainText(planted[0]);
      await clickSettled(page, '#review-delete');
      // The question is a popup of its own over the review, Cancel focused.
      const question = page.locator('dialog#review-confirmation[open]');
      await expect(question).toBeVisible();
      await expect(page.locator('dialog[open]')).toHaveCount(2);
      await expect(question.getByRole('heading', { name: `Delete ${planted[0]} from the server?` })).toBeVisible();
      await expect(page.locator('#review-confirm-safe')).toBeFocused();
      // Cancel closes only the question, back to the button that asked.
      await clickSettled(page, '#review-confirm-safe');
      await expect(question).toHaveCount(0);
      await expect(dialog).toBeVisible();
      await expect(page.locator('#review-delete')).toBeFocused();
      await clickSettled(page, '#review-delete');
      await expect(page.locator('dialog[open]')).toHaveCount(2);
      await clickSettled(page, '#review-confirm-action');

      await expect(dialog).toHaveCount(0);
      await expect(row).toHaveCount(0);
      // Rebuilt with the list: still the row count, now without this row.
      // The other planted file is still listed, so the count row is there.
      await expect(rows.filter({ hasText: planted[1] })).toHaveCount(1);
      await expect(page.locator('#count-orphans')).toHaveText(String(await rows.count()));
      await expect(page.locator(`#${nextId}`)).toBeFocused();
      await expectToastContaining(page, `Deleted ${planted[0]}`);
    } finally {
      removePlanted(planted);
      await coach.close();
    }
  });

  test('Escape closes the review and returns focus to its button', async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    await gotoSettled(page, '/admin/worklists/unlisted');
    const button = page
      .locator('#dashboard-unlisted > ul > li')
      .filter({ hasText: UNLISTED_PHOTO })
      .getByRole('button', { name: /^Review/ });
    await clickSettled(page, button);
    const dialog = page.locator('dialog#review-dialog[open]');
    await expect(dialog).toBeVisible();
    // Modal: labelled by its heading, which names what it is for.
    await expect(page.getByRole('dialog', { name: 'Review an image file' })).toBeVisible();

    await page.keyboard.press('Escape');
    await expect(dialog).toHaveCount(0);
    await expect(button).toBeFocused();
    // Nothing happened to the file.
    await expect(page.locator('#dashboard-unlisted > ul > li').filter({ hasText: UNLISTED_PHOTO })).toHaveCount(1);

    // The visible Close button does the same.
    await clickSettled(page, button);
    await expect(dialog).toBeVisible();
    await clickSettled(page, '#review-dialog-close');
    await expect(dialog).toHaveCount(0);
    await expect(button).toBeFocused();
    await coach.close();
  });

  test('adopting an unlisted file lists it and it is served at /asset/', async ({ browser }) => {
    const file = 'img/e2e-review-adopt.png';
    const key = 'e2e-review-adopted';
    plantUnlisted([file]);
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/worklists/unlisted');
      const row = page.locator('#dashboard-unlisted > ul > li').filter({ hasText: file });
      await clickSettled(page, row.getByRole('button', { name: /^Review/ }));
      await clickSettled(page, '#review-adopt');
      await expect(page.locator('#review-adopt-key-select')).toBeFocused();
      // Not a missing key, so "Another key…"; its field appears once chosen.
      await setForm(page, [['#review-adopt-key-select', { option: 'Another key…' }]]);
      await submitForm(
        page,
        [
          ['#review-adopt-key-other', key],
        ],
        '#review-adopt-continue',
      );
      await expect(page.locator('#review-confirmation')).toContainText(key);
      await clickSettled(page, '#review-confirm-action');

      await expect(page.locator('dialog#review-dialog[open]')).toHaveCount(0);
      await expect(row).toHaveCount(0);
      // Listed now, and nothing uses it yet: the Unused tile above has it
      // without a reload, and so does the unused page.
      await expect(page.locator('#tile-unused')).toBeVisible();
      await gotoSettled(page, '/admin/worklists/unused');
      const unusedRow = page.locator('#dashboard-unused > ul > li').filter({ hasText: key });
      await expect(unusedRow).toHaveCount(1);
      const served = await page.request.get('/asset/' + file);
      expect(served.status()).toBe(200);
      expect(served.headers()['content-type']).toContain('image/png');
      // The admin-only preview stops answering for it the moment it is listed.
      expect((await page.request.get('/unlisted/' + file)).status()).toBe(404);
    } finally {
      // Leave nothing behind, through the app when it was adopted: a listed
      // image left over moves the Unused count other workers read.
      try {
        if (!(await removeUnusedImage(page, key))) {
          removePlanted([file]);
        }
      } finally {
        await coach.close();
      }
    }
  });

  test('upload preview: a chosen file is drawn before anything is uploaded, and replaced by the next', async ({
    browser,
  }) => {
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/media');
      await openAddImage(page);
      const input = page.locator('#upload-file-group input[type="file"]');
      const preview = page.locator('#upload-preview');
      await expect(preview).toBeEmpty();
      await expect(preview).toHaveAttribute('aria-live', 'polite');

      await input.setInputFiles({ name: 'first-choice.png', mimeType: 'image/png', buffer: UPLOAD_FIXTURE_PNG });
      await expect(preview.locator('img')).toBeVisible();
      await expect(preview.locator('img')).toHaveAttribute('alt', '');
      await expect(preview).toContainText('first-choice.png');
      const first = await preview.locator('img').getAttribute('src');

      await input.setInputFiles({ name: 'second-choice.png', mimeType: 'image/png', buffer: UPLOAD_FIXTURE_PNG });
      await expect(preview).toContainText('second-choice.png');
      await expect(preview.locator('img')).toHaveCount(1);
      expect(await preview.locator('img').getAttribute('src')).not.toBe(first);

      // Bytes the browser cannot decode: the sentence, and no picture.
      await input.setInputFiles({ name: 'not-an-image.png', mimeType: 'image/png', buffer: Buffer.from('plain text') });
      await expect(preview).toContainText("This file can't be previewed here; it's checked when you upload it.");
      await expect(preview.locator('img')).toHaveCount(0);

      // Clearing the choice empties it again.
      await input.setInputFiles({ name: 'again.png', mimeType: 'image/png', buffer: UPLOAD_FIXTURE_PNG });
      await expect(preview.locator('img')).toBeVisible();
      await input.setInputFiles([]);
      await expect(preview).toBeEmpty();
    } finally {
      await coach.close();
    }
  });

  test('upload preview: the picker\'s Add tab shows the chosen file too', async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await openSeededRobotEditor(page);
      await clickSettled(page, '#robot-hero-asset-key-choose');
      const dialog = page.locator('dialog#picker-dialog[open]');
      await expect(dialog).toBeVisible();
      await clickSettled(page, '#picker-tab-add');
      await dialog.locator('input[type="file"]').setInputFiles({
        name: 'picked.png',
        mimeType: 'image/png',
        buffer: UPLOAD_FIXTURE_PNG,
      });
      await expect(page.locator('#picker-upload-preview img')).toBeVisible();
      await expect(page.locator('#picker-upload-preview')).toContainText('picked.png');
    } finally {
      await coach.close();
    }
  });

  test('an upload adds its own tile, says so, and states the size the server takes', async ({ browser }) => {
    const key = 'e2e-upload-one-row';
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/media');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await openAddImage(page);
      // The smaller of the shrinker's 40 MB and the server's request size.
      await expect(page.locator('#media-add-dialog')).toContainText(
        /JPEG, PNG, WebP or SVG, up to \d+ MB \(SVG up to 1 MB\)/,
      );

      await page.locator('#upload-key').fill(key);
      await page.locator('input[type="file"]').setInputFiles({
        name: 'fixture.png',
        mimeType: 'image/png',
        buffer: UPLOAD_FIXTURE_PNG,
      });
      await clickSettled(page, '#upload-submit');
      const tile = page.locator(`#media-tile-${assetIdPart(key)}`);
      await expect(tile).toBeVisible({ timeout: 20_000 });
      await expectToastContaining(page, `Uploaded the image for ${key}.`);
      // The popup closed, on the new image's tile: newest first, so first.
      await expect(page.locator('dialog#media-add-dialog[open]')).toHaveCount(0);
      await expect(tile).toBeFocused();
      await expect(page.locator('#media-grid > li').first().locator(`#media-tile-${assetIdPart(key)}`)).toHaveCount(1);
      await expect(page.locator(`#media-tile-${assetIdPart(key)}-uses`)).toHaveText('Not used');

      // A fresh form for the next image: no key, no file.
      await openAddImage(page);
      await expect(page.locator('#upload-key')).toHaveValue('');
      await expect
        .poll(() => page.locator('#upload-file-group input[type="file"]').evaluate((i) => (i as HTMLInputElement).files?.length ?? 0))
        .toBe(0);
    } finally {
      await removeUnusedImage(page, key);
      await coach.close();
    }
  });

  test('removing an unused image makes its /asset/ address 404', async ({ browser }) => {
    const key = 'e2e-review-remove';
    const { context: coach, page } = await coachBrowser(browser);
    // An image nothing uses, made the way a coach makes one.
    await uploadImage(page, key);
    const address = `/asset/img/${key}.png`;
    expect((await page.request.get(address)).status()).toBe(200);

    await gotoSettled(page, '/admin/worklists/unused');
    const row = page.locator('#dashboard-unused > ul > li').filter({ hasText: key });
    const before = await glanceCount(page, 'count-unused');
    await clickSettled(page, row.getByRole('button', { name: /^Review/ }));
    await expect(page.getByRole('dialog', { name: 'Review an unused image' })).toBeVisible();
    await clickSettled(page, '#review-remove');
    await expect(page.locator('#review-confirmation')).toContainText(key);
    await clickSettled(page, '#review-confirm-action');

    await expect(row).toHaveCount(0);
    await expectGlanceCount(page, 'count-unused', before - 1);
    expect((await page.request.get(address)).status()).toBe(404);
    await coach.close();
  });

  test("a deleted image's address answers 404", async ({ browser }) => {
    const file = 'img/e2e-review-deleted-address.png';
    plantUnlisted([file]);
    const { context: coach, page } = await coachBrowser(browser);
    try {
      // Unlisted under img/ is public: that is why it is on the list.
      expect((await page.request.get('/asset/' + file)).status()).toBe(200);
      await gotoSettled(page, '/admin/worklists/unlisted');
      const row = page.locator('#dashboard-unlisted > ul > li').filter({ hasText: file });
      await clickSettled(page, row.getByRole('button', { name: /^Review/ }));
      await clickSettled(page, '#review-delete');
      await clickSettled(page, '#review-confirm-action');
      await expect(row).toHaveCount(0);
      expect((await page.request.get('/asset/' + file)).status()).toBe(404);
    } finally {
      removePlanted([file]);
      await coach.close();
    }
  });

  // /admin/media's Delete… asks in a popup of its own, over the image's popup
  // (admin/media_library_view.cpp), Cancel focused and returning to the
  // Delete… that asked; without JavaScript the same question and ids stand
  // in place on the image's own page.
  for (const scripted of [true, false]) {
    test(`an image's Delete… asks first, ${scripted ? 'in a popup' : 'in place without JavaScript'}`, async ({
      browser,
    }) => {
      const key = scripted ? 'e2e-media-delete-asks' : 'e2e-media-delete-asks-plain';
      const { context: coach, page } = await coachBrowser(browser);
      const actor = scripted ? { context: coach, page } : await coachBrowser(browser, { javaScriptEnabled: false });
      try {
        await uploadImage(page, key);
        const address = `/asset/img/${key}.png`;
        expect((await page.request.get(address)).status()).toBe(200);

        if (scripted) {
          await gotoSettled(actor.page, '/admin/media');
          await actor.page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
          await openImagePopup(actor.page, key);
        } else {
          // Its tile links to its own page.
          await gotoSettled(actor.page, '/admin/media');
          await clickSettled(actor.page, `#media-tile-${assetIdPart(key)}`);
          await expect(actor.page).toHaveURL(new RegExp(`/admin/media/image/${key}$`));
        }
        await clickSettled(actor.page, `#asset-delete-${assetIdPart(key)}`);
        const question = scripted
          ? actor.page.locator('dialog#media-confirm[open]')
          : actor.page.locator(`#asset-delete-confirm-${assetIdPart(key)}-question`);
        await expect(question).toContainText(
          `Delete "${key}" from the image list, with its album photos and its image file?`,
        );
        if (scripted) {
          // Stacked over the image's popup.
          await expect(actor.page.locator('dialog[open]')).toHaveCount(2);
          await expect(actor.page.locator(`#asset-delete-confirm-${assetIdPart(key)}-safe`)).toBeFocused();
        }
        await clickSettled(actor.page, `#asset-delete-confirm-${assetIdPart(key)}-safe`);
        await expect(question).toHaveCount(0);
        if (scripted) {
          await expect(actor.page.locator(`#asset-delete-${assetIdPart(key)}`)).toBeFocused();
        }
        expect((await page.request.get(address)).status()).toBe(200);

        await clickSettled(actor.page, `#asset-delete-${assetIdPart(key)}`);
        await clickSettled(actor.page, `#asset-delete-confirm-${assetIdPart(key)}-action`);
        // Its tile leaves the library, or, on its own page, its Delete goes.
        await expect(
          actor.page.locator(scripted ? `#media-tile-${assetIdPart(key)}` : `#asset-delete-${assetIdPart(key)}`),
        ).toHaveCount(0);
        await expectToastContaining(actor.page, `Deleted ${key}`);
        if (scripted) {
          await expect(actor.page.locator('dialog[open]')).toHaveCount(0);
          await expect(actor.page.locator(`#media-tile-${assetIdPart(key)}`)).toHaveCount(0);
          // The first tile, its own having gone.
          await expect(actor.page.locator('#media-grid > li').first().locator('button')).toBeFocused();
        }
        expect((await page.request.get(address)).status()).toBe(404);
      } finally {
        await removeUnusedImage(page, key);
        if (!scripted) {
          await actor.context.close();
        }
        await coach.close();
      }
    });
  }

  test('without JavaScript each Review button is a sentence naming the file', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser, { javaScriptEnabled: false });
    await gotoSettled(page, '/admin/worklists/unlisted');
    const row = page.locator('#dashboard-unlisted > ul > li').filter({ hasText: UNLISTED_PHOTO });
    await expect(row.getByRole('button')).toHaveCount(0);
    await expect(row.locator('.script-needed')).toBeVisible();
    await expect(row.locator('.script-needed')).toContainText(`Reviewing ${UNLISTED_PHOTO} needs JavaScript`);
    await context.close();
  });

  // ── Popup closing (widgets/modal_dialog.hpp, resources/js/dialog.js) ──
  //
  // Escape, the visible Close and an outside click are close REQUESTS: a
  // clean popup closes, one with typed work in it asks first. Driven on the
  // dashboard's Add image for global-setup.ts's missing alumni photo, which
  // nothing here uploads, so the row stays for every other test.
  test.describe('popup closing', () => {
    const STRIP = '#review-dialog-confirm';

    async function openAddImage(page: Page) {
      await gotoSettled(page, '/admin/worklists/missing');
      const row = page.locator('#dashboard-missing > ul > li').filter({ hasText: MISSING_ALUMNI_PHOTO });
      const opener = row.getByRole('button', { name: /^Add image/ });
      await clickSettled(page, opener);
      const dialog = page.locator('dialog#review-dialog[open]');
      await expect(dialog).toBeVisible();
      await expect(page.locator('#picker-upload-key')).toHaveValue(MISSING_ALUMNI_PHOTO);
      await waitForDomQuiet(page);
      await expect(page.locator(STRIP)).toBeHidden();
      return { dialog, opener };
    }

    // A point on the backdrop: the top-left corner, well clear of a
    // centred 40rem dialog at the default viewport.
    async function clickOutside(page: Page) {
      await page.mouse.click(4, 4);
    }

    test('popup closing: an outside click closes a clean popup; a drag released outside does not', async ({
      browser,
    }) => {
      const { context: coach, page } = await coachBrowser(browser);
      try {
        const { dialog, opener } = await openAddImage(page);

        // A text selection dragged out of the key field onto the backdrop.
        const key = await page.locator('#picker-upload-key').boundingBox();
        expect(key).not.toBeNull();
        await page.mouse.move(key!.x + key!.width / 2, key!.y + key!.height / 2);
        await page.mouse.down();
        await page.mouse.move(40, 40, { steps: 5 });
        await page.mouse.move(4, 4, { steps: 5 });
        await page.mouse.up();
        await waitForDomQuiet(page);
        await expect(dialog).toBeVisible();
        await expect(page.locator(STRIP)).toBeHidden();

        // A click on the dialog's own box is not outside: neither its
        // heading nor its border, which targets the <dialog> element itself
        // exactly as the backdrop does.
        await page.locator('#review-dialog-title').click();
        const box = await dialog.boundingBox();
        expect(box).not.toBeNull();
        await page.mouse.click(box!.x + 1, box!.y + box!.height / 2);
        await waitForDomQuiet(page);
        await expect(dialog).toBeVisible();

        await clickOutside(page);
        await expect(dialog).toHaveCount(0);
        await expect(opener).toBeFocused();
      } finally {
        await coach.close();
      }
    });

    test('popup closing: typed work asks before Escape, Close or an outside click discards it', async ({
      browser,
    }) => {
      const { context: coach, page } = await coachBrowser(browser);
      try {
        const { dialog, opener } = await openAddImage(page);
        const alt = page.locator('#picker-upload-key');
        const typed = 'half.a.key';
        await alt.fill(typed);

        const requests: [string, () => Promise<void>][] = [
          ['Escape', () => page.keyboard.press('Escape')],
          ['Close', () => page.locator('#review-dialog-close').click()],
          ['an outside click', () => clickOutside(page)],
        ];
        for(const [what, request] of requests) {
          await alt.focus();
          await request();
          await expect(page.locator(STRIP), what).toBeVisible();
          await expect(dialog, what).toBeVisible();
          await expect(page.locator('#review-dialog-confirm-q'), what).toHaveText("Discard what you've entered?");
          await expect(page.locator('#review-dialog-keep'), what).toBeFocused();

          // A further outside click while it asks does nothing more.
          await clickOutside(page);
          await expect(dialog, what).toBeVisible();
          await expect(page.locator(STRIP), what).toBeVisible();
          await page.locator('#review-dialog-keep').focus();

          // Keep editing: the strip goes, the text stays, focus is back.
          await page.locator('#review-dialog-keep').click();
          await expect(page.locator(STRIP), what).toBeHidden();
          await expect(dialog, what).toBeVisible();
          await expect(alt, what).toHaveValue(typed);
          await expect(alt, what).toBeFocused();
        }

        // Escape while the strip shows is Keep editing.
        await page.keyboard.press('Escape');
        await expect(page.locator(STRIP)).toBeVisible();
        await page.keyboard.press('Escape');
        await expect(page.locator(STRIP)).toBeHidden();
        await expect(dialog).toBeVisible();
        await expect(alt).toHaveValue(typed);
        await expect(alt).toBeFocused();

        // Discard closes, and focus goes back to the opener.
        await page.keyboard.press('Escape');
        await expect(page.locator('#review-dialog-discard')).toBeVisible();
        await page.locator('#review-dialog-discard').click();
        await expect(dialog).toHaveCount(0);
        await expect(opener).toBeFocused();

        // And the server heard the close: the next open is a fresh use, with
        // nothing typed and nothing asking.
        await clickSettled(page, opener);
        await expect(dialog).toBeVisible();
        await expect(page.locator(STRIP)).toBeHidden();
        await waitForDomQuiet(page);
        await page.keyboard.press('Escape');
        await expect(dialog).toHaveCount(0);
      } finally {
        await coach.close();
      }
    });

    test('popup closing: a search is not typed work, and Escape in a search field clears it first', async ({
      browser,
    }) => {
      const { context: coach, page } = await coachBrowser(browser);
      try {
        const { dialog } = await openAddImage(page);
        await clickSettled(page, '#picker-tab-choose');
        const search = page.locator('#picker-search');
        await expect(search).toHaveAttribute('data-dialog-ignore');
        await search.fill('fixture');
        await waitForDomQuiet(page);

        // Escape in a search field with text in it is the field's own: it
        // empties, and the popup neither closes nor asks.
        await search.focus();
        await page.keyboard.press('Escape');
        await expect(search).toHaveValue('');
        await expect(dialog).toBeVisible();
        await expect(page.locator(STRIP)).toBeHidden();

        // Only the search was typed in, so the next Escape just closes.
        await search.fill('fixture');
        await waitForDomQuiet(page);
        await page.locator('#picker-tab-choose').focus();
        await page.keyboard.press('Escape');
        await expect(dialog).toHaveCount(0);
        await expect(page.locator(STRIP)).toBeHidden();
      } finally {
        await coach.close();
      }
    });

    test('popup closing: Escape in a search field of a popup with typed work clears it without asking', async ({
      browser,
    }) => {
      const { context: coach, page } = await coachBrowser(browser);
      try {
        const { dialog } = await openAddImage(page);
        await page.locator('#picker-upload-key').fill('typed.before.searching');
        await clickSettled(page, '#picker-tab-choose');
        const search = page.locator('#picker-search');
        await search.fill('fixture');
        await waitForDomQuiet(page);
        await search.focus();
        await page.keyboard.press('Escape');
        await expect(search).toHaveValue('');
        await expect(dialog).toBeVisible();
        await expect(page.locator(STRIP)).toBeHidden();
        // The next Escape, with the field empty, is the popup's, and asks.
        await page.keyboard.press('Escape');
        await expect(page.locator(STRIP)).toBeVisible();
      } finally {
        await coach.close();
      }
    });
  });

  // ── The page editor's dropdown (_forms.scss) ──────────────────────────

  test('dropdown: the section-type select is sized like the Heading input beside it', async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/pages/frc');
      const select = page.locator('select[id^="section-"][id$="-type"]').first();
      const prefix = (await select.getAttribute('id'))!.replace(/-type$/, '');
      await openSection(page, prefix);
      await expect(select).toBeVisible();
      const order = page.locator(`#${prefix}-heading`);
      const measure = (el: Element) => {
        const style = getComputedStyle(el);
        return { fontSize: style.fontSize, height: el.getBoundingClientRect().height };
      };
      const selectSize = await select.evaluate(measure);
      const orderSize = await order.evaluate(measure);
      expect(selectSize.fontSize).toBe(orderSize.fontSize);
      expect(selectSize.height).toBe(orderSize.height);
    } finally {
      await coach.close();
    }
  });

  // ── The image picker ──────────────────────────────────────────────────
  //
  // Choose image… beside every image-key field (admin/image_picker.cpp). The
  // field cases never press Save on seeded content: what they pin is that
  // choosing fills the field and nothing else, which a fresh load of the
  // editor proves by showing the stored value unchanged.

  // Picks `key` on the open picker's Choose tab and presses Use, leaving a
  // placed field (a page section, a robot hero, a sponsor logo) at its
  // placement step (alt text as used here, drafts spec §4).
  async function pickInPicker(page: Page, key: string) {
    const dialog = page.locator('dialog#picker-dialog[open]');
    await expect(dialog).toBeVisible();
    await page.locator('#picker-search').fill(key);
    await waitForDomQuiet(page);
    const tile = dialog.locator('.picker-grid > li > button', { hasText: key });
    await clickSettled(page, tile);
    await expect(tile).toHaveAttribute('aria-pressed', 'true');
    await clickSettled(page, dialog.getByRole('button', { name: `Use ${key}` }));
  }

  // pickInPicker, then the placement step's words for a placed field: `alt`
  // written over whatever the step shows (never read from it, so no test
  // leans on words the step should not have offered), and Done.
  async function chooseInPicker(page: Page, key: string, alt?: string) {
    const dialog = page.locator('dialog#picker-dialog[open]');
    await pickInPicker(page, key);
    if (alt !== undefined) {
      await dialog.locator('#placement-alt').fill(alt);
      await clickSettled(page, '#placement-done');
    }
    await expect(dialog).toHaveCount(0);
  }

  async function firstEditorPath(page: Page, list: string, prefix: string): Promise<string> {
    await gotoSettled(page, list);
    const href = await page.locator(`main a[href*="${prefix}"]`).first().getAttribute('href');
    expect(href, `no editor link on ${list}`).toBeTruthy();
    return new URL(href!, page.url()).pathname;
  }

  test('choosing an image in the picker shows it in the hero field\'s preview', async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    try {
      // A seeded robot, never the first: openSeededRobotEditor says why.
      await openSeededRobotEditor(page);
      const preview = page.locator('#robot-hero-asset-key-preview');
      await clickSettled(page, '#robot-hero-asset-key-choose');
      // The hero is placed: Done in its placement step.
      await chooseInPicker(page, 'fixture.svg', 'Described where it is used');
      await expect(page.locator('#robot-hero-asset-key')).toHaveValue('fixture.svg');
      await expect(preview.locator('img')).toBeVisible();
      // The picture's own alt text is all a screen reader gets: the caption is aria-hidden.
      await expect(preview.locator('img')).toHaveAttribute('alt', /\S/);
      await expect(preview.locator('img')).toHaveAttribute('alt', (await preview.locator('.key-preview-caption').textContent()) ?? '');
      await expect(preview.locator('img')).toHaveAttribute('src', /\/asset\//);
      await expect(preview).not.toContainText('No image has this key yet.');
    } finally {
      // The pick was stored in the shared coach's working copy: it goes, so
      // the seeded robot is as it was for every other test.
      await discardMine(page);
      await coach.close();
    }
  });

  test('the picker fills the robot hero field; an edit typed elsewhere survives; both stay in the coach\'s copy, never the draft', async ({
    browser,
  }) => {
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await openSeededRobotEditor(page);
      const editor = new URL(page.url()).pathname;
      const hero = page.locator('#robot-hero-asset-key');
      const season = page.locator('#robot-season');
      const heroBefore = await hero.inputValue();
      const seasonBefore = await season.inputValue();
      expect(heroBefore).not.toBe('fixture.svg');

      // Typed, not saved.
      await season.fill('E2E typed and never saved');

      const open = page.locator('#robot-hero-asset-key-choose');
      await expect(open).toHaveAccessibleName(/^Choose image: Hero image for /);
      await clickSettled(page, open);
      await expect(page.getByRole('dialog', { name: /^Hero image for / })).toBeVisible();

      // The tab pattern's keys: Right to Add, its panel shown; Left back.
      const chooseTab = page.locator('#picker-tab-choose');
      const addTab = page.locator('#picker-tab-add');
      await expect(chooseTab).toHaveAttribute('aria-selected', 'true');
      await chooseTab.focus();
      await page.keyboard.press('ArrowRight');
      await expect(addTab).toBeFocused();
      await expect(addTab).toHaveAttribute('aria-selected', 'true');
      await expect(page.locator('#picker-panel-add')).toBeVisible();
      await expect(page.locator('#picker-panel-choose')).toBeHidden();
      await page.keyboard.press('ArrowLeft');
      await expect(chooseTab).toBeFocused();
      await expect(chooseTab).toHaveAttribute('aria-selected', 'true');
      await expect(page.locator('#picker-panel-choose')).toBeVisible();

      await chooseInPicker(page, 'fixture.svg', 'Described where it is used');
      await expect(hero).toHaveValue('fixture.svg');
      await expect(hero).toBeFocused();
      await expect(season).toHaveValue('E2E typed and never saved');

      // Stored in the coach's own working copy, never the draft: a fresh
      // load shows both, with no draft banner; Discard my changes puts back
      // the stored values.
      await expect(page.locator('#discard-mine')).toBeVisible();
      await gotoSettled(page, editor);
      await expect(hero).toHaveValue('fixture.svg');
      await expect(season).toHaveValue('E2E typed and never saved');
      await expect(page.locator('#draft-banner')).toHaveCount(0);
      await discardMine(page);
      await expect(hero).toHaveValue(heroBefore);
      await expect(season).toHaveValue(seasonBefore);
    } finally {
      await discardMine(page);
      await coach.close();
    }
  });

  test('the picker fills the sponsor logo field into the coach\'s copy, never the draft', async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    try {
      const editor = await firstEditorPath(page, '/admin/sponsors', '/admin/sponsors/');
      await gotoSettled(page, editor);
      const logo = page.locator('#sponsor-logo-asset-key');
      const before = await logo.inputValue();
      await clickSettled(page, '#sponsor-logo-asset-key-choose');
      // The logo's placement step: its words here, then Done.
      await chooseInPicker(page, 'fixture.svg', 'Described where it is used');
      await expect(logo).toHaveValue('fixture.svg');
      await gotoSettled(page, editor);
      await expect(logo).toHaveValue('fixture.svg');
      await expect(page.locator('#draft-banner')).toHaveCount(0);
      await discardMine(page);
      await expect(logo).toHaveValue(before);
    } finally {
      await discardMine(page);
      await coach.close();
    }
  });

  test("the picker fills a page section's image field without saving it", async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    try {
      // A seeded robot's hero, described at the robot's own place.
      await openSeededRobotEditor(page);
      const describedHero = await page.locator('#robot-hero-asset-key').inputValue();
      expect(describedHero).not.toBe('');
      await expect(page.locator('#robot-hero-alt')).not.toHaveValue('');

      const live = await createPage(page, { slug: 'e2e-picker-section', title: 'E2E Picker Section' });
      await clickSettled(page, '#add-section');
      const sectionType = page.locator('select[id^="section-"][id$="-type"]');
      await expect(sectionType).toHaveCount(1);
      // Reloaded before it is touched: see createPage.
      await openPageEditor(page, live, 'E2E Picker Section');
      await expect(sectionType).toHaveCount(1);
      const prefix = (await sectionType.getAttribute('id'))!.replace(/-type$/, '');
      const field = page.locator(`#${prefix}-asset-key`);
      // A new section is a hero, whose key names an image.
      await clickSettled(page, `#${prefix}-asset-key-choose`);
      await chooseInPicker(page, 'fixture.svg', 'Described where it is used');
      await expect(field).toHaveValue('fixture.svg');

      // An image another place already describes: the new place starts with
      // no words, never that place's (alt text per use).
      await clickSettled(page, `#${prefix}-asset-key-choose`);
      await pickInPicker(page, describedHero);
      await expect(page.locator('dialog#picker-dialog[open] #placement-alt')).toHaveValue('');
      await page.locator('#placement-alt').fill('Described where it is used');
      await clickSettled(page, '#placement-done');
      await expect(page.locator('dialog#picker-dialog[open]')).toHaveCount(0);
      await expect(field).toHaveValue(describedHero);
      // A picked image is stored at once in the coach's working copy: a
      // reload asks nothing and keeps it.
      await expect(page.locator('#discard-mine')).toBeVisible();
      await openPageEditor(page, live, 'E2E Picker Section');
      await expect(field).toHaveValue(describedHero);
    } finally {
      await coach.close();
    }
  });

  test("the picker fills an alumnus's photo field without saving it", async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/media/people');
      const i = await openPerson(page, 'alumni', 'Fixture Graduate');
      const field = page.locator(`#alumni-asset-${i}`);
      const before = await field.inputValue();
      await clickSettled(page, `#alumni-asset-${i}-choose`);
      await chooseInPicker(page, 'fixture.svg');
      await expect(field).toHaveValue('fixture.svg');
      await gotoPersonPage(page, 'alumni', 'Fixture Graduate');
      await expect(field).toHaveValue(before);
    } finally {
      await coach.close();
    }
  });

  test("a coach's photo set through the picker shows on their staff card", async ({ browser }) => {
    // Fixture Coach's row (index 0, never removed by any test). Its own
    // image, uploaded here, so the photo is one nothing else in the suite
    // names; the row's photo is cleared and the image removed in the finally.
    const key = 'e2e-staff-photo';
    const alt = 'An e2e photograph of the head coach';
    const { context: coach, page } = await coachBrowser(browser);
    const anonymous = await browser.newContext();
    let saved = false;
    try {
      await gotoSettled(page, '/admin/media');
      await openAddImage(page);
      await page.locator('#upload-key').fill(key);
      await page.locator('input[type="file"]').setInputFiles({
        name: 'coach.png',
        mimeType: 'image/png',
        buffer: UPLOAD_FIXTURE_PNG,
      });
      await clickSettled(page, '#upload-submit');
      await expect(page.locator(`#media-tile-${assetIdPart(key)}`)).toBeVisible({ timeout: 20_000 });

      await gotoSettled(page, '/admin/media/people');
      await openPerson(page, 'staff', 'Fixture Coach');
      await expect(page.locator('#staff-name-0')).toHaveValue('Fixture Coach');
      const field = page.locator('#staff-asset-0');
      await expect(page.getByLabel('Photo', { exact: true })).toHaveAttribute('id', 'staff-asset-0');
      const open = page.locator('#staff-asset-0-choose');
      await expect(open).toHaveAccessibleName('Choose image: Photo');
      await clickSettled(page, open);
      await chooseInPicker(page, key);
      await expect(field).toHaveValue(key);
      // An image has no words of its own: the preview is alt="", and the
      // photo is described on the coach's own row.
      await expect(page.locator('#staff-asset-0-preview img')).toHaveAttribute('alt', '');
      await page.locator('#staff-photo-0-alt').fill(alt);
      saved = true;
      await clickSettled(page, '#staff-save-0');
      await expectToastContaining(page, 'Saved.');

      const visitor = await anonymous.newPage();
      await gotoSettled(visitor, '/frc');
      const card = visitor.locator('.staff-card').filter({ has: visitor.getByRole('heading', { name: 'Fixture Coach' }) });
      const photo = card.locator('img');
      await expect(photo).toHaveAttribute('alt', alt);
      await expect(photo).toHaveAttribute('src', /\/asset\/img\//);
      // Before the name, as on an alumni card.
      await expect(card.locator('> :first-child')).toHaveJSProperty('tagName', 'IMG');
    } finally {
      try {
        if (saved) {
          await gotoPersonPage(page, 'staff', 'Fixture Coach');
          await saveForm(page, [['#staff-asset-0', '']], '#staff-save-0');
        }
        await removeUnusedImage(page, key);
      } finally {
        await anonymous.close();
        await coach.close();
      }
    }
  });

  test("changing an alumnus's photo with the box ticked deletes the previous one", async ({ browser }) => {
    // Second Graduate (alumni index 1): global-setup.ts writes alumni as
    // [Fixture Graduate, Second Graduate, ...], and nothing else in the suite
    // writes to that row. Two images of its own, uploaded here, so nothing
    // else names either one. The finally clears the row's photo and removes
    // whichever image is left.
    const oldKey = 'e2e-change-photo-old';
    const newKey = 'e2e-change-photo-new';
    const { context: coach, page } = await coachBrowser(browser);
    const anonymous = await browser.newContext();
    try {
      for (const key of [oldKey, newKey]) {
        await gotoSettled(page, '/admin/media');
        await openAddImage(page);
        await page.locator('#upload-key').fill(key);
        await page.locator('input[type="file"]').setInputFiles({
          name: `${key}.png`,
          mimeType: 'image/png',
          buffer: UPLOAD_FIXTURE_PNG,
        });
        await clickSettled(page, '#upload-submit');
        await expect(page.locator(`#media-tile-${assetIdPart(key)}`)).toBeVisible({ timeout: 20_000 });
      }

      await gotoPersonPage(page, 'alumni', 'Second Graduate');
      await expect(page.locator('#alumni-name-1')).toHaveValue('Second Graduate');
      await expect(page.getByLabel('Photo', { exact: true })).toHaveAttribute('id', 'alumni-asset-1');
      await typePhotoKey(page, '#alumni-asset-1', oldKey, '#alumni-photo-1-alt');
      await saveForm(page, [['#alumni-asset-1', oldKey], ['#alumni-photo-1-alt', PERSON_PHOTO_WORDS]], '#alumni-save-1');

      const visitor = await anonymous.newPage();
      await gotoSettled(visitor, '/alumni');
      const card = visitor
        .locator('.alumni-card')
        .filter({ has: visitor.getByRole('heading', { name: 'Second Graduate' }) });
      const src = await card.locator('img').getAttribute('src');
      expect(src).toMatch(/\/asset\/img\//);
      const oldUrl = new URL(src!, visitor.url()).toString();
      expect((await anonymous.request.get(oldUrl)).status()).toBe(200);

      await gotoSettled(page, '/admin/media/people');
      await openPerson(page, 'alumni', 'Second Graduate');
      // No photo box on the form: the Save asks.
      await expect(page.locator('dialog#person-dialog [id*="-replace-photo-"]')).toHaveCount(0);
      await page.locator('#alumni-asset-1').fill(newKey);
      await page.locator('#alumni-asset-1').blur();
      // The old words were written for the old photo, so a new key empties
      // them; the same words typed again are the coach's choice for the new one.
      await expect(page.locator('#alumni-photo-1-alt')).toHaveValue('');
      await page.locator('#alumni-photo-1-alt').fill(PERSON_PHOTO_WORDS);
      await clickSettled(page, '#alumni-save-1');
      const question = page.locator('dialog#people-confirm[open]');
      await expect(question.getByRole('heading', { name: "Save Second Graduate's changes?" })).toBeVisible();
      await expect(question).toContainText(`Their previous photo, ${oldKey}, isn't used anywhere else on the site.`);
      const box = page.locator('#person-save-photo-previous');
      await expect(box).toBeChecked();
      await expect(box).toHaveAccessibleName('Also delete their previous photo');
      await expect(box).toHaveAccessibleDescription(
        "The previous photo stays in the image list's backups until a takedown purges them.",
      );
      await expect(page.locator('#person-save-photo-safe')).toBeFocused();
      await clickSettled(page, '#person-save-photo-action');
      await expect(question).toHaveCount(0);
      await expectToast(page, 'Saved. Their previous photo was deleted.');
      await expect(page.locator('#alumni-asset-1')).toHaveValue(newKey);

      expect((await anonymous.request.get(oldUrl)).status()).toBe(404);
      await gotoSettled(visitor, '/alumni');
      await expect(card.locator('img')).toHaveAttribute('alt', PERSON_PHOTO_WORDS);
    } finally {
      try {
        await gotoPersonPage(page, 'alumni', 'Second Graduate');
        if (
          (await page.locator('#alumni-name-1').inputValue()) === 'Second Graduate' &&
          [oldKey, newKey].includes(await page.locator('#alumni-asset-1').inputValue())
        ) {
          // The box is ticked, so clearing the field deletes that photo too.
          await saveForm(page, [['#alumni-asset-1', '']], '#alumni-save-1');
        }
        await removeUnusedImage(page, oldKey);
        await removeUnusedImage(page, newKey);
      } finally {
        await anonymous.close();
        await coach.close();
      }
    }
  });

  // ── Unticking a checkbox (src/widgets/form_checkbox.hpp) ──
  //
  // Without JavaScript a browser posts nothing at all for an unticked box, and
  // Wt's own checkbox reads "nothing" as "unchanged": a box the server built
  // ticked stayed ticked whatever the visitor did. For these two boxes that
  // deleted a photograph the coach had chosen to keep. Each test runs once
  // without JavaScript and once with it, on rows of its own (global-setup.ts).
  for (const scripted of [false, true]) {
    const mode = scripted ? 'with JavaScript on' : 'with JavaScript off';

    test(`${mode}, unticking "Also delete their photo" keeps the photo when the person is removed`, async ({
      browser,
    }) => {
      const name = scripted ? STAFF_KEEPS_PHOTO_SCRIPTED : STAFF_KEEPS_PHOTO_UNSCRIPTED;
      const key = scripted ? 'e2e-keep-photo-scripted' : 'e2e-keep-photo-unscripted';
      // The scripted coach uploads and cleans up (upload needs JavaScript);
      // the actor is the session under test.
      const { context: coach, page } = await coachBrowser(browser);
      const actor = scripted ? { context: coach, page } : await coachBrowser(browser, { javaScriptEnabled: false });
      const anonymous = await browser.newContext();
      try {
        await uploadImage(page, key);
        const i = await gotoPersonPage(page, 'staff', name);
        await typePhotoKey(page, `#staff-asset-${i}`, key, `#staff-photo-${i}-alt`);
        await saveForm(page, [[`#staff-asset-${i}`, key], [`#staff-photo-${i}-alt`, PERSON_PHOTO_WORDS]], `#staff-save-${i}`);

        const visitor = await anonymous.newPage();
        await gotoSettled(visitor, '/frc');
        const card = visitor.locator('.staff-card').filter({ has: visitor.getByRole('heading', { name }) });
        const src = await card.locator('img').getAttribute('src');
        expect(src).toMatch(/\/asset\/img\//);
        const photoUrl = new URL(src!, visitor.url()).toString();
        expect((await anonymous.request.get(photoUrl)).status()).toBe(200);

        // In the person's popup, or on their own page without JavaScript.
        await gotoSettled(actor.page, '/admin/media/people');
        const j = scripted
          ? await openPerson(actor.page, 'staff', name)
          : await gotoPersonPage(actor.page, 'staff', name);
        await clickSettled(actor.page, `#staff-delete-${j}`);
        // Asked first (a popup, or in place without JavaScript), with the
        // photo's box in the question, ticked.
        const question = scripted
          ? actor.page.locator('dialog#people-confirm[open]')
          : actor.page.locator(`#staff-form-${j} .inline-confirmation`);
        await expect(question).toContainText(`Delete ${name}?`);
        const box = question.locator('#person-delete-photo');
        await expect(box).toBeChecked();
        await expect(box).toHaveAccessibleName('Also delete their photo');
        await box.uncheck();
        await expect(box).not.toBeChecked();
        await clickSettled(actor.page, `#staff-delete-confirm-${j}-action`);
        await expectToast(actor.page, 'Removed. Their details are gone from the site and from every backup.');
        if (scripted) {
          // The popup closed with its person gone: the focus is on the
          // section's heading, never the summary the success hid.
          await expect(actor.page.locator('#people-staff-heading')).toBeFocused();
        }

        await gotoSettled(visitor, '/frc');
        await expect(visitor.getByRole('heading', { name })).toHaveCount(0);
        expect((await anonymous.request.get(photoUrl)).status()).toBe(200);
        await gotoSettled(page, '/admin/worklists/unused');
        await expect(
          page.locator('#dashboard-unused > ul > li .worklist-key', { hasText: new RegExp(`^${key}$`) }),
        ).toHaveCount(1);
      } finally {
        try {
          // A failure before the Delete leaves the row holding the photo,
          // which keeps it off the Unused list: clear it first.
          await gotoSettled(page, '/admin/media/people');
          if ((await personCard(page, 'staff', name).count()) === 1) {
            const i = await gotoPersonPage(page, 'staff', name);
            if ((await page.locator(`#staff-asset-${i}`).inputValue()) === key) {
              await saveForm(page, [[`#staff-asset-${i}`, '']], `#staff-save-${i}`);
            }
          }
          await removeUnusedImage(page, key);
        } finally {
          await anonymous.close();
          if (!scripted) {
            await actor.context.close();
          }
          await coach.close();
        }
      }
    });

    test(`${mode}, unticking "Also delete their previous photo" keeps the old photo when it changes`, async ({
      browser,
    }) => {
      const name = scripted ? ALUMNUS_KEEPS_PHOTO_SCRIPTED : ALUMNUS_KEEPS_PHOTO_UNSCRIPTED;
      const suffix = scripted ? 'scripted' : 'unscripted';
      const oldKey = `e2e-keep-old-${suffix}`;
      const newKey = `e2e-keep-new-${suffix}`;
      const { context: coach, page } = await coachBrowser(browser);
      const actor = scripted ? { context: coach, page } : await coachBrowser(browser, { javaScriptEnabled: false });
      const anonymous = await browser.newContext();
      try {
        for (const key of [oldKey, newKey]) {
          await uploadImage(page, key);
        }
        const i = await gotoPersonPage(page, 'alumni', name);
        await typePhotoKey(page, `#alumni-asset-${i}`, oldKey, `#alumni-photo-${i}-alt`);
        await saveForm(page, [[`#alumni-asset-${i}`, oldKey], [`#alumni-photo-${i}-alt`, PERSON_PHOTO_WORDS]], `#alumni-save-${i}`);

        const visitor = await anonymous.newPage();
        await gotoSettled(visitor, '/alumni');
        const card = visitor.locator('.alumni-card').filter({ has: visitor.getByRole('heading', { name }) });
        const src = await card.locator('img').getAttribute('src');
        expect(src).toMatch(/\/asset\/img\//);
        const oldUrl = new URL(src!, visitor.url()).toString();
        expect((await anonymous.request.get(oldUrl)).status()).toBe(200);

        await gotoSettled(actor.page, '/admin/media/people');
        const j = scripted
          ? await openPerson(actor.page, 'alumni', name)
          : await gotoPersonPage(actor.page, 'alumni', name);
        await actor.page.locator(`#alumni-asset-${j}`).fill(newKey);
        // Words for the new photo: the old ones were written for the old one.
        await actor.page.locator(`#alumni-photo-${j}-alt`).fill(NEW_PERSON_PHOTO_WORDS);
        await clickSettled(actor.page, `#alumni-save-${j}`);
        // Asked first (a popup, or in place on the page without JavaScript).
        const question = scripted
          ? actor.page.locator('dialog#people-confirm[open]')
          : actor.page.locator(`#alumni-form-${j} .inline-confirmation`);
        await expect(question).toContainText(`Save ${name}'s changes?`);
        const box = question.locator('#person-save-photo-previous');
        await expect(box).toBeChecked();
        await box.uncheck();
        await expect(box).not.toBeChecked();
        await clickSettled(actor.page, '#person-save-photo-action');
        await expectToast(actor.page, 'Saved.');
        await expect(actor.page.locator(`#alumni-asset-${j}`)).toHaveValue(newKey);

        expect((await anonymous.request.get(oldUrl)).status()).toBe(200);
        await gotoSettled(visitor, '/alumni');
        await expect(card.locator('img')).toHaveAttribute('alt', NEW_PERSON_PHOTO_WORDS);
      } finally {
        try {
          const i = await gotoPersonPage(page, 'alumni', name);
          if ([oldKey, newKey].includes(await page.locator(`#alumni-asset-${i}`).inputValue())) {
            // The box is ticked on a fresh screen, so clearing the field
            // deletes the row's current photo too.
            await saveForm(page, [[`#alumni-asset-${i}`, '']], `#alumni-save-${i}`);
          }
          await removeUnusedImage(page, oldKey);
          await removeUnusedImage(page, newKey);
        } finally {
          await anonymous.close();
          if (!scripted) {
            await actor.context.close();
          }
          await coach.close();
        }
      }
    });
  }

  // Alt text per use without JavaScript: a person's photo words are saved
  // from their own row by a plain form post, and a visitor's page draws them.
  // (An album photo's words are the album editor's now, through a draft:
  // its photo page without JavaScript, album-editor.spec.ts.)
  test("with JavaScript off, a person's photo words save from their page", async ({
    browser,
  }) => {
    const key = 'e2e-nojs-person-words';
    // The scripted coach uploads and cleans up (upload needs JavaScript).
    const { context: coach, page: coachPage } = await coachBrowser(browser);
    const { context, page } = await coachBrowser(browser, { javaScriptEnabled: false });
    const anonymous = await browser.newContext();
    try {
      await uploadImage(coachPage, key);
      const visitor = await anonymous.newPage();

      // A person with no photo: the words are asked for once a photo is.
      const i = await gotoPersonPage(page, 'alumni', ALUMNUS_DESCRIBED_UNSCRIPTED);
      await expect(page.locator(`#alumni-photo-${i}-alt`)).toBeHidden();
      await page.locator(`#alumni-asset-${i}`).fill(key);
      await clickSettled(page, `#alumni-save-${i}`);
      const alt = page.locator(`#alumni-photo-${i}-alt`);
      await expect(alt).toBeVisible();
      await expect(alt).toHaveValue('');
      await expect(alt).toHaveAttribute('aria-invalid', 'true');
      await alt.fill(PERSON_PHOTO_WORDS);
      await clickSettled(page, `#alumni-save-${i}`);
      await expectToast(page, 'Saved.');
      await gotoSettled(visitor, '/alumni');
      const card = visitor
        .locator('.alumni-card')
        .filter({ has: visitor.getByRole('heading', { name: ALUMNUS_DESCRIBED_UNSCRIPTED }) });
      await expect(card.locator('img')).toHaveAttribute('alt', PERSON_PHOTO_WORDS);

      // The words alone, changed on their page.
      await gotoPersonPage(page, 'alumni', ALUMNUS_DESCRIBED_UNSCRIPTED);
      await page.locator(`#alumni-photo-${i}-alt`).fill(NEW_PERSON_PHOTO_WORDS);
      await clickSettled(page, `#alumni-save-${i}`);
      await expectToast(page, 'Saved.');
      await gotoSettled(visitor, '/alumni');
      await expect(card.locator('img')).toHaveAttribute('alt', NEW_PERSON_PHOTO_WORDS);
    } finally {
      try {
        const i = await gotoPersonPage(coachPage, 'alumni', ALUMNUS_DESCRIBED_UNSCRIPTED);
        if ((await coachPage.locator(`#alumni-asset-${i}`).inputValue()) === key) {
          // "Also delete their previous photo" is ticked on a fresh screen,
          // so clearing the field deletes the photo too.
          await saveForm(coachPage, [[`#alumni-asset-${i}`, '']], `#alumni-save-${i}`);
        }
        await removeUnusedImage(coachPage, key);
      } finally {
        await anonymous.close();
        await context.close();
        await coach.close();
      }
    }
  });


  test('with JavaScript off, Unpublish… takes a page off the site and keeps it', async ({ browser }) => {
    const slug = 'e2e-nojs-unpublish';
    const title = 'E2E NoJS Unpublish';
    const { context, page } = await coachBrowser(browser, { javaScriptEnabled: false });
    const { context: coach, page: coachPage } = await coachBrowser(browser);
    const anonymous = await browser.newContext();
    let pageMade = false;
    try {
      await createPage(page, { slug, title, published: true }, { scripted: false });
      pageMade = true;
      expect((await anonymous.request.get(`/${slug}`)).status()).toBe(200);

      // Asked first, in a box at the top of the form: nothing changes yet.
      await openPageEditor(page, slug, title);
      await clickSettled(page, '#unpublish-page');
      await expect(page.locator('#editor-confirm')).toContainText(
        `Take ${title} off the site? It stays here and can be published again.`,
      );
      expect((await anonymous.request.get(`/${slug}`)).status()).toBe(200);

      await clickSettled(page, '#unpublish-confirm');
      await expect(page.locator('#page-state-text')).toHaveText('Not on site');
      expect((await anonymous.request.get(`/${slug}`)).status()).toBe(404);
      // Kept here: the editor still opens it.
      await openPageEditor(page, slug, title);
    } finally {
      try {
        if (pageMade) {
          await deletePage(coachPage, slug, title);
        }
      } finally {
        await anonymous.close();
        await coach.close();
        await context.close();
      }
    }
  });

  test('Add image on a missing key uploads under that key and removes the row', async ({ browser }) => {
    const key = 'e2e-picker-missing';
    const slug = 'e2e-picker-missing-page';
    const { context: coach, page } = await coachBrowser(browser);
    let uploaded = false;
    let pageMade = false;
    try {
      // A live page section that refers to an image nobody has uploaded.
      await publishedPageNamingImage(page, { slug, title: 'E2E Picker Missing' }, key);
      pageMade = true;

      await gotoSettled(page, '/admin/worklists/missing');
      const rows = page.locator('#dashboard-missing > ul > li');
      const row = rows.filter({ hasText: key });
      await expect(row).toHaveCount(1);
      const before = await glanceCount(page, 'count-unresolved');
      // Where focus should land: the next row's button, else the previous
      // row's, else the list's heading.
      const next = row.locator('xpath=following-sibling::li[1]').getByRole('button');
      const previous = row.locator('xpath=preceding-sibling::li[1]').getByRole('button');
      const target =
        (await next.count()) > 0
          ? `#${await next.getAttribute('id')}`
          : (await previous.count()) > 0
            ? `#${await previous.getAttribute('id')}`
            : '#dashboard-missing-heading';

      await clickSettled(page, row.getByRole('button', { name: `Add image for ${key}` }));
      const dialog = page.locator('dialog#review-dialog[open]');
      await expect(dialog).toBeVisible();
      await expect(page.getByRole('dialog', { name: `An image for "${key}"` })).toBeVisible();
      // On Add, the key filled in, with Choose beside it.
      await expect(page.locator('#picker-upload-key')).toHaveValue(key);
      await expect(dialog.getByRole('tab')).toHaveCount(2);
      await expect(page.locator('#picker-tab-add')).toHaveAttribute('aria-selected', 'true');

      // Typed work, used by the upload: the server's close never asks. A
      // MutationObserver notes any moment the close question opened, since
      // once the popup has closed the question is closed either way.
      await page.locator('#review-dialog-confirm').evaluate((question) => {
        (window as unknown as { stripShown: boolean }).stripShown = false;
        new MutationObserver(() => {
          if (question instanceof HTMLDialogElement && question.open)
            (window as unknown as { stripShown: boolean }).stripShown = true;
        }).observe(question, { attributes: true, attributeFilter: ['open'] });
      });
      await dialog.locator('input[type="file"]').setInputFiles({
        name: 'fixture.png',
        mimeType: 'image/png',
        buffer: UPLOAD_FIXTURE_PNG,
      });
      await clickSettled(page, '#picker-upload-submit');
      await expect(dialog).toHaveCount(0, { timeout: 20_000 });
      uploaded = true;
      expect(await page.evaluate(() => (window as unknown as { stripShown: boolean }).stripShown)).toBe(false);

      await expect(row).toHaveCount(0);
      await expectGlanceCount(page, 'count-unresolved', before - 1);
      await expect(page.locator(target)).toBeFocused();
      await expectToastContaining(page, `Uploaded the image for "${key}"`);
      // Under that key, and served.
      expect((await page.request.get(`/asset/img/${key}.png`)).status()).toBe(200);
    } finally {
      // Leave nothing behind, through the app: the page goes, which leaves
      // the image unused, and then the image goes.
      try {
        if (pageMade) {
          await deletePage(page, slug, 'E2E Picker Missing');
        }
        if (uploaded) {
          await gotoSettled(page, '/admin/worklists/unused');
          const unused = page.locator('#dashboard-unused > ul > li').filter({ hasText: key });
          await clickSettled(page, unused.getByRole('button', { name: /^Review/ }));
          await clickSettled(page, '#review-remove');
          await clickSettled(page, '#review-confirm-action');
          await expect(unused).toHaveCount(0);
        }
      } finally {
        await coach.close();
      }
    }
  });

  test('adopting an unlisted file under a missing key resolves that missing row', async ({ browser }) => {
    const file = 'img/e2e-review-missing-key.png';
    const key = 'e2e-review-missing-key';
    const slug = 'e2e-review-missing-key-page';
    plantUnlisted([file]);
    const { context: coach, page } = await coachBrowser(browser);
    let pageMade = false;
    try {
      await publishedPageNamingImage(page, { slug, title: 'E2E Review Missing' }, key);
      pageMade = true;

      await gotoSettled(page, '/admin/worklists/missing');
      const missingRow = page.locator('#dashboard-missing > ul > li').filter({ hasText: key });
      await expect(missingRow).toHaveCount(1);

      // The file is on the unlisted page, where it is reviewed.
      await gotoSettled(page, '/admin/worklists/unlisted');
      const row = page.locator('#dashboard-unlisted > ul > li').filter({ hasText: file });
      await clickSettled(page, row.getByRole('button', { name: /^Review/ }));
      await clickSettled(page, '#review-adopt');
      // The select lists the missing key with where it is used; the text
      // field is not there until "Another key…" is chosen.
      const select = page.locator('#review-adopt-key-select');
      await expect(select).toBeFocused();
      await expect(page.locator('#review-adopt-key-other')).toBeHidden();
      const optionLabel = await select.locator('option').filter({ hasText: key }).first().innerText();
      expect(optionLabel).toContain('Page: E2E Review Missing');
      await submitForm(
        page,
        [
          ['#review-adopt-key-select', { option: optionLabel }],
        ],
        '#review-adopt-continue',
      );
      await clickSettled(page, '#review-confirm-action');
      await expect(page.locator('dialog#review-dialog[open]')).toHaveCount(0);
      await expect(row).toHaveCount(0);

      await gotoSettled(page, '/admin/worklists/missing');
      await expect(missingRow).toHaveCount(0);
      expect((await page.request.get('/asset/' + file)).status()).toBe(200);
    } finally {
      try {
        if (pageMade) {
          await deletePage(page, slug, 'E2E Review Missing');
        }
        // Whether or not the adopt got as far as listing it.
        if (!(await removeUnusedImage(page, key))) {
          removePlanted([file]);
        }
      } finally {
        await coach.close();
      }
    }
  });

  // ── Unlisted files in the picker ───────────────────────────────────────
  //
  // The Choose tab's second group (admin/image_picker.cpp): a file no entry
  // names, adopted and chosen in one step. Each test plants its own file and
  // works on a robot or page it made itself.

  // A new robot starts Not on site, so its public page, which this checks, is
  // the 404 until it is published: the robot editor's Publish puts it there.
  test("adopting an unlisted file from the robot editor's picker fills the hero field, and Publish shows it", async ({
    browser,
  }) => {
    const file = 'img/e2e-picker-adopt.png';
    const key = 'e2e-picker-adopted';
    const slug = 'e2e-picker-adopt-robot';
    const alt = 'An e2e robot adopted from the unlisted files';
    plantUnlisted([file]);
    const { context: coach, page } = await coachBrowser(browser);
    let robotPath = '';
    try {
      await gotoSettled(page, '/admin/robots');
      await clickSettled(page, '#new-robot');
      await page.waitForURL(/\/admin\/robots\/\d+/);
      robotPath = new URL(page.url()).pathname;
      await gotoSettled(page, robotPath);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await setForm(page, [
        ['#robot-name', 'E2E Picker Adopt'],
        ['#robot-slug', slug],
      ]);

      await clickSettled(page, '#robot-hero-asset-key-choose');
      const dialog = page.locator('dialog#picker-dialog[open]');
      await expect(dialog).toBeVisible();
      await expect(page.locator('#picker-unlisted-heading')).toHaveText('Files not in the image list yet');
      const tile = dialog.locator('#picker-unlisted .picker-grid > li > button', { hasText: file });
      await clickSettled(page, tile);
      await expect(page.locator('#picker-adopt')).toBeVisible();
      await expect(page.locator('#picker-panel-choose')).toBeHidden();
      // The hero field is empty, so the key comes from the file's name.
      await expect(page.locator('#picker-adopt-key-other')).toHaveValue('e2e-picker-adopt');
      await page.locator('#picker-adopt-key-other').fill(key);
      await clickSettled(page, '#picker-adopt-submit');
      // The hero is placed: the alt text as used on the robot's page, which
      // starts empty (an image has no words of its own) and is written here.
      await expect(page.locator('#placement-alt')).toHaveValue('');
      await page.locator('#placement-alt').fill(alt);
      await clickSettled(page, '#placement-done');
      await expect(dialog).toHaveCount(0);

      const hero = page.locator('#robot-hero-asset-key');
      await expect(hero).toHaveValue(key);
      await expect(hero).toBeFocused();
      await publishRobot(page);

      await gotoSettled(page, `/robots/${slug}`);
      const picture = page.locator(`main img[alt="${alt}"]`);
      await expect(picture).toBeVisible();
      await expect(picture).toHaveAttribute('src', new RegExp(`${file}$`));
      expect((await page.request.get('/asset/' + file)).status()).toBe(200);
    } finally {
      // Leave nothing behind, through the app: the robot goes, which leaves
      // the image unused, and then the image goes.
      try {
        if (robotPath) {
          await deleteRobotAt(page, robotPath);
        }
        // Whether or not the adopt got as far as listing it.
        if (!(await removeUnusedImage(page, key))) {
          removePlanted([file]);
        }
      } finally {
        await coach.close();
      }
    }
  });

  test("adopting from a missing key's picker resolves the row with no re-point review", async ({ browser }) => {
    const file = 'img/e2e-picker-missing-adopt.png';
    const key = 'e2e-picker-missing-adopt';
    const slug = 'e2e-picker-missing-adopt-page';
    plantUnlisted([file]);
    const { context: coach, page } = await coachBrowser(browser);
    let pageMade = false;
    try {
      await publishedPageNamingImage(page, { slug, title: 'E2E Picker Missing Adopt' }, key);
      pageMade = true;

      await gotoSettled(page, '/admin/worklists/unlisted');
      const unlistedRow = page.locator('#dashboard-unlisted > ul > li').filter({ hasText: file });
      await expect(unlistedRow).toHaveCount(1);
      await gotoSettled(page, '/admin/worklists/missing');
      const row = page.locator('#dashboard-missing > ul > li').filter({ hasText: key });
      await expect(row).toHaveCount(1);

      await clickSettled(page, row.getByRole('button', { name: `Add image for ${key}` }));
      const dialog = page.locator('dialog#review-dialog[open]');
      await expect(dialog).toBeVisible();
      await clickSettled(page, '#picker-tab-choose');
      await clickSettled(page, dialog.locator('#picker-unlisted .picker-grid > li > button', { hasText: file }));
      // The missing key is selected: this file is what it is waiting for.
      const select = page.locator('#picker-adopt-key-select');
      await expect(select.locator('option:checked')).toContainText(key);
      await expect(page.locator('#picker-adopt-key-other')).toBeHidden();
      await clickSettled(page, '#picker-adopt-submit');
      // No re-point summary: adopting under the key is the resolution.
      await expect(dialog).toHaveCount(0);

      await expect(row).toHaveCount(0);
      await expectToastContaining(page, `Added the file to the image list as "${key}"`);
      expect((await page.request.get('/asset/' + file)).status()).toBe(200);
      await gotoSettled(page, '/admin/worklists/unlisted');
      await expect(unlistedRow).toHaveCount(0);
    } finally {
      try {
        if (pageMade) {
          await deletePage(page, slug, 'E2E Picker Missing Adopt');
        }
        // Whether or not the adopt got as far as listing it.
        if (!(await removeUnusedImage(page, key))) {
          removePlanted([file]);
        }
      } finally {
        await coach.close();
      }
    }
  });

  // Task 1's deferred check: an Escape pressed while a select's list is open
  // is the select's, and neither closes the popup nor shows the discard strip.
  test('Escape inside the key select does not close the popup', async ({ browser }) => {
    const file = 'img/e2e-review-select-escape.png';
    plantUnlisted([file]);
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/worklists/unlisted');
      const row = page.locator('#dashboard-unlisted > ul > li').filter({ hasText: file });
      await clickSettled(page, row.getByRole('button', { name: /^Review/ }));
      await clickSettled(page, '#review-adopt');
      const dialog = page.locator('dialog#review-dialog[open]');
      const select = page.locator('#review-adopt-key-select');
      await expect(select).toBeFocused();
      await waitForDomQuiet(page);

      // Make the popup dirty (a select's change is typed work), so a
      // wrongly-handled Escape would show the strip rather than just close.
      await setForm(page, [['#review-adopt-key-select', { option: 'Another key…' }]]);
      await expect(page.locator('#review-adopt-key-other')).toBeVisible();
      // Choosing "Another key…" focuses the revealed field, and Wt sends
      // that focus in a setTimeout of its own (WWebWidget's BIT_GOT_FOCUS),
      // which can run after the field is visible. Focusing the select before
      // it has run lost the select's focus to the field in Firefox, so the
      // Escape below was the field's — a close request, rightly answered
      // with the strip. Wait for it, then move focus back.
      await expect(page.locator('#review-adopt-key-other')).toBeFocused();
      await select.focus();
      await expect(select).toBeFocused();

      // Open the native list with the select's own key. Both browsers then
      // report it :open; without that the Escape below would test nothing.
      const listOpen = () =>
        select.evaluate((el) => {
          try {
            return el.matches(':open');
          } catch {
            return false;
          }
        });
      await page.keyboard.press('Alt+ArrowDown');
      await expect.poll(listOpen).toBe(true);

      await expect(select).toBeFocused();
      await page.keyboard.press('Escape');
      // The first Escape was the select's own: the popup is still there and
      // is not asking. Only Firefox exercises dialog.js here: its keydown
      // reaches the page with the list still :open, dialog.js's :open check
      // (escapeBelongsToControl) is what keeps the popup, and an unhandled
      // one closes a <dialog> outright. Chromium's open list consumes the
      // Escape itself and the page never sees a keydown, so in Chromium this
      // checks only that the browser does that, not dialog.js's :open branch.
      await expect(dialog).toBeVisible();
      await expect(page.locator('#review-dialog-confirm')).toBeHidden();

      // Firefox's list is drawn by the browser's parent process, and
      // Playwright's key events go to the page only, so its Escape never
      // reaches the list and the list stays open (a plain page with no
      // dialog at all does the same). Chromium's closed. Close it with the
      // select's other closing key, which changes no value, so the next
      // Escape is pressed with the list shut in both browsers.
      if (await listOpen()) await page.keyboard.press('Alt+ArrowUp');
      await expect.poll(listOpen).toBe(false);

      // With the list closed, Escape is a close request again, and the popup
      // is dirty, so it asks.
      await select.focus();
      await page.keyboard.press('Escape');
      await expect(page.locator('#review-dialog-confirm')).toBeVisible();
      await page.locator('#review-dialog-discard').click();
      await expect(dialog).toHaveCount(0);
    } finally {
      removePlanted([file]);
      await coach.close();
    }
  });

  test('choosing an existing image for a missing key re-points the robot and the page section and records history', async ({
    browser,
  }) => {
    const missing = 'e2e-repoint-missing';
    const chosen = 'e2e-repoint-chosen';
    const slug = 'e2e-repoint-page';
    const robotName = 'E2E Repoint Robot';
    const { context: coach, page } = await coachBrowser(browser);
    let uploaded = false;
    let pageMade = false;
    let robotPath = '';
    // History rows for one entity with one summary, matched exactly: the
    // saves that set the test up record revisions of their own.
    const historyRows = (entity: string, summary: string) =>
      page
        .locator('table.admin-table tbody tr')
        .filter({ has: page.locator('.revision-entity', { hasText: entity }) })
        .filter({ has: page.locator('.revision-summary', { hasText: new RegExp(`^${summary}$`) }) });
    try {
      // The image to choose: uploaded here, so no other spec's image changes
      // from unused to used under it.
      await gotoSettled(page, '/admin/media');
      await openAddImage(page);
      await page.locator('#upload-key').fill(chosen);
      await page.locator('input[type="file"]').setInputFiles({
        name: 'fixture.png',
        mimeType: 'image/png',
        buffer: UPLOAD_FIXTURE_PNG,
      });
      await clickSettled(page, '#upload-submit');
      await expect(page.locator(`#media-tile-${assetIdPart(chosen)}`)).toBeVisible({ timeout: 20_000 });
      uploaded = true;

      // A page section and a robot, both referring to a key nothing provides.
      const prefix = await publishedPageNamingImage(page, { slug, title: 'E2E Repoint' }, missing);
      pageMade = true;

      await gotoSettled(page, '/admin/robots');
      await clickSettled(page, '#new-robot');
      await page.waitForURL(/\/admin\/robots\/\d+/);
      robotPath = new URL(page.url()).pathname;
      await gotoSettled(page, robotPath);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      // Published, so the live robot is what names the missing key.
      await setForm(page, [
        ['#robot-name', robotName],
        ['#robot-slug', 'e2e-repoint-robot'],
        ['#robot-hero-asset-key', missing],
      ]);
      await publishRobot(page);

      await gotoSettled(page, '/admin/history');
      const robotBefore = await historyRows(robotName, 'Changed hero image').count();
      const pageBefore = await historyRows(slug, 'Changed section content').count();

      await gotoSettled(page, '/admin/worklists/missing');
      const row = page.locator('#dashboard-missing > ul > li').filter({ hasText: missing });
      await expect(row).toHaveCount(1);
      await expect(row).toContainText(`Robot: ${robotName}`);
      await expect(row).toContainText('Page: E2E Repoint, section 1');
      const before = await glanceCount(page, 'count-unresolved');

      await clickSettled(page, row.getByRole('button', { name: `Add image for ${missing}` }));
      const dialog = page.locator('dialog#review-dialog[open]');
      await expect(dialog).toBeVisible();
      await clickSettled(page, '#picker-tab-choose');
      await page.locator('#picker-search').fill(chosen);
      await waitForDomQuiet(page);
      const tile = dialog.locator('.picker-grid > li > button', { hasText: chosen });
      await clickSettled(page, tile);
      await clickSettled(page, dialog.getByRole('button', { name: `Use ${chosen}` }));

      // The question, over the picker, before anything changes: how many,
      // and where, Cancel focused.
      const question = page.locator('dialog#repoint-confirmation[open]');
      await expect(question.getByRole('heading', { name: `Use "${chosen}" for all of these?` })).toBeVisible();
      await expect(page.locator('dialog[open]')).toHaveCount(2);
      await expect(question).toContainText(`2 places refer to "${missing}"`);
      await expect(page.locator('#repoint-uses li')).toHaveCount(2);
      await expect(page.locator('#repoint-confirm-safe')).toBeFocused();
      // Cancel: back to the picker, on the Use that asked.
      await clickSettled(page, '#repoint-confirm-safe');
      await expect(question).toHaveCount(0);
      await expect(dialog).toBeVisible();
      await expect(dialog.getByRole('button', { name: `Use ${chosen}` })).toBeFocused();
      await clickSettled(page, dialog.getByRole('button', { name: `Use ${chosen}` }));
      await clickSettled(page, page.locator('#repoint-confirm-action'));
      await expect(dialog).toHaveCount(0);
      await expect(page.locator('dialog[open]')).toHaveCount(0);

      await expect(row).toHaveCount(0);
      await expectGlanceCount(page, 'count-unresolved', before - 1);
      await expectToastContaining(page, `Changed 2 places to use "${chosen}" instead of "${missing}"`);

      // Changed where a hand edit would change them...
      await gotoSettled(page, robotPath);
      await expect(page.locator('#robot-hero-asset-key')).toHaveValue(chosen);
      await openPageEditor(page, slug, 'E2E Repoint');
      await expect(page.locator(`#${prefix}-asset-key`)).toHaveValue(chosen);

      // ...and recorded as one would be.
      await gotoSettled(page, '/admin/history');
      await expect(historyRows(robotName, 'Changed hero image')).toHaveCount(robotBefore + 1);
      await expect(historyRows(slug, 'Changed section content')).toHaveCount(pageBefore + 1);
    } finally {
      // Leave nothing behind, through the app: the robot and the page go,
      // which leaves the image unused, and then the image goes.
      try {
        if (robotPath) {
          await deleteRobotAt(page, robotPath);
        }
        if (pageMade) {
          await deletePage(page, slug, 'E2E Repoint');
        }
        if (uploaded) {
          await gotoSettled(page, '/admin/worklists/unused');
          const unused = page.locator('#dashboard-unused > ul > li').filter({ hasText: chosen });
          await clickSettled(page, unused.getByRole('button', { name: /^Review/ }));
          await clickSettled(page, '#review-remove');
          await clickSettled(page, '#review-confirm-action');
          await expect(unused).toHaveCount(0);
        }
      } finally {
        await coach.close();
      }
    }
  });

});

// The editing cycle's album half, in a worker of its own for the reason the
// pages-and-inbox half is: each of these tests makes its own page, album and
// images (publishedAlbumPage) or adds an image the seeded home page already
// uses, and none touches the seeded robot or sponsor, the people, or another
// test's images, so they run beside the rest of this file as one queue.
test.describe('the editing cycle, albums in a worker of their own', () => {
  test.describe.configure({ mode: 'parallel' });

  test.describe('the editing cycle: albums and the library', () => {
    test.describe.configure({ mode: 'default', retries: 0 });

    // ── A gallery section's album (drafts spec §5) ───────────────────────
    //
    // Add image to this album records the add in the page's draft: the public
    // gallery shows it only once the page is published.
    test('a photo added to a gallery section\'s album reaches the public gallery only at Publish; a second add is refused', async ({
      browser,
    }) => {
      const { context: coach, page } = await coachBrowser(browser);
      const slug = 'e2e-album-add';
      const album = 'E2E album add';
      const caption = 'An e2e caption for the album';
      const albumWords = 'The team logo at an e2e album add';
      // An image the seeded home page already uses, so adding it here and
      // removing it again never moves the dashboard's Unused count, which
      // another test in this file reads while this one runs.
      const key = 'logo.site';
      let added = false;
      let pageMade = false;
      try {
        const live = await createPage(page, { slug, title: 'E2E Album Add' });
        await clickSettled(page, '#add-section');
        const sectionType = page.locator('select[id^="section-"][id$="-type"]');
        await expect(sectionType).toHaveCount(1);
        await openPageEditor(page, live, 'E2E Album Add');
        const draftPrefix = (await sectionType.getAttribute('id'))!.replace(/-type$/, '');

        // Saved as a gallery naming the album: the controls are built from the
        // saved type, so they appear only after this Save.
        await expect(page.locator(`#${draftPrefix}-album-add`)).toHaveCount(0);
        await saveForm(
          page,
          [
            [`#${draftPrefix}-type`, { option: 'Gallery' }],
            [`#${draftPrefix}-asset-key`, album],
          ],
          '#save-draft',
        );
        await publishDraft(page, live);
        pageMade = true;
        await openPageEditor(page, slug, 'E2E Album Add');
        // The section has its row now, and its prefix with it.
        const prefix = (await sectionType.getAttribute('id'))!.replace(/-type$/, '');
        const photos = page.locator(`#${prefix}-album-photos`);
        await expect(photos).toHaveText('No photos in this album yet.');
        await expect(page.locator(`#${prefix}-album-edit-link`)).toHaveCount(0);

        const addToAlbum = async () => {
          await clickSettled(page, `#${prefix}-album-add`);
          const dialog = page.locator('dialog#picker-dialog[open]');
          await expect(dialog).toBeVisible();
          await expect(page.getByRole('dialog', { name: `Add an image to ${album}` })).toBeVisible();
          await page.locator('#picker-search').fill(key);
          await waitForDomQuiet(page);
          const tile = dialog.locator('.picker-grid > li > button').filter({
            has: page.locator('.picker-tile-key', { hasText: /^logo\.site$/ }),
          });
          await clickSettled(page, tile);
          await clickSettled(page, dialog.getByRole('button', { name: `Use ${key}` }));
          await expect(page.locator('#placement-picture')).toBeVisible();
          await expect(page.locator('#placement-caption')).toBeVisible();
          return dialog;
        };

        const visitorSees = async (shown: boolean) => {
          const anonymous = await browser.newContext();
          try {
            const visitor = await anonymous.newPage();
            await gotoSettled(visitor, `/${slug}`);
            await expect(visitor.locator('.section-gallery figcaption', { hasText: caption })).toHaveCount(
              shown ? 1 : 0,
            );
          } finally {
            await anonymous.close();
          }
        };

        const dialog = await addToAlbum();
        // Described in this album: the image brought no words of its own.
        await expect(page.locator('#placement-alt')).toHaveValue('');
        await page.locator('#placement-alt').fill(albumWords);
        await page.locator('#placement-caption').fill(caption);
        await clickSettled(page, '#placement-done');
        await expect(dialog).toHaveCount(0);
        await expectToast(page, 'Added to your changes. It goes on the site when the page is published.');
        await expect(photos.locator('img[alt]')).toHaveCount(1);
        // A tile is named by its caption; the key is its data, and the popup's.
        await expect(photos.locator(`button[data-album-key="${key}"]`)).toHaveCount(1);
        await expect(photos).toContainText(caption);
        await expect(photos).toContainText('Added, not on the site yet');

        // Not on the site yet.
        await visitorSees(false);

        // Publish names nothing else: no other page shows this album.
        await clickSettled(page, '#publish-page');
        await expect(page.locator('#publish-confirm')).toBeVisible();
        await expect(page.locator('#publish-other-pages')).toHaveCount(0);
        await clickSettled(page, '#publish-confirm');
        // Before anything can fail: the entry is written now.
        added = true;
        await expectToastContaining(page, 'Published.');
        await expect(photos).not.toContainText('Added, not on the site yet');
        await visitorSees(true);

        // The same image again: refused inside the popup, which stays open.
        const again = await addToAlbum();
        await page.locator('#placement-alt').fill(albumWords);
        await clickSettled(page, '#placement-done');
        await expect(page.locator('#picker-summary')).toHaveText('That image is already in this album.');
        await expect(again).toBeVisible();

        // On /admin/media the image's popup lists this album among its uses,
        // with the words written for it there, linking to the page that shows it.
        await gotoSettled(page, `/admin/media/find/${key}`);
        await clickSettled(page, `#media-tile-${assetIdPart(key)}`);
        await expect(page.locator('dialog#media-image-dialog[open]')).toBeVisible();
        const use = page.locator('#media-image-uses > li').filter({ hasText: `Album ${album}` });
        await expect(use).toHaveCount(1);
        await expect(use).toContainText(`Alt: ${albumWords}`);
        // It lands on the gallery section showing the album (scroll_to_use.js).
        await expect(use.getByRole('link')).toHaveAttribute('href', new RegExp(`/admin/pages/${slug}#section-\\d+$`));

        // The words are changed where the album is edited: the photo's popup in
        // the page editor, then Publish.
        await openPageEditor(page, slug, 'E2E Album Add');
        await clickSettled(page, photos.locator(`button[data-album-key="${key}"]`));
        await expect(page.locator('dialog#album-photo-dialog[open]')).toBeVisible();
        await page.locator('#album-photo-alt').fill('The team logo, in the album');
        await clickSettled(page, '#album-photo-done');
        await expect(page.locator('dialog#album-photo-dialog[open]')).toHaveCount(0);
        await clickSettled(page, '#publish-page');
        await clickSettled(page, '#publish-confirm');
        await expectToastContaining(page, 'Published.');
        const anonymous = await browser.newContext();
        try {
          const visitor = await anonymous.newPage();
          await gotoSettled(visitor, `/${slug}`);
          await expect(visitor.locator('.section-gallery img[alt="The team logo, in the album"]')).toHaveCount(1);
        } finally {
          await anonymous.close();
        }
      } finally {
        // Leave nothing behind, through the app: the gallery entry, then the page.
        try {
          if (added) {
            // The album's entry, through its editor: Remove from album, then
            // Publish (logo.site itself is the home page's and stays).
            await openPageEditor(page, slug, 'E2E Album Add');
            const tile = page.locator(`button[data-album-key="${key}"]`);
            if ((await tile.count()) > 0) {
              await clickSettled(page, tile);
              await clickSettled(page, '#album-photo-remove');
              await clickSettled(page, '#album-remove-action');
              await expect(tile).toHaveCount(0);
              await clickSettled(page, '#publish-page');
              await clickSettled(page, '#publish-confirm');
              await expectToastContaining(page, 'Published.');
            }
          }
          if (pageMade) {
            await deletePage(page, slug, 'E2E Album Add');
          }
        } finally {
          await coach.close();
        }
      }
    });

    // The partner's report of 2026-12-10: a photo added to an album, then the
    // editor left and reopened (Preview, or Edit captions and order and Back),
    // was dropped by the next add. The editor's own load() overrode Wt's, so Wt
    // re-read the saved state after the form was built and the next add started
    // from no album changes.
    test('photos uploaded from Add image to this album reach the public gallery at Publish', async ({ browser }) => {
      const { context: coach, page } = await coachBrowser(browser);
      const stamp = Date.now().toString(36);
      const slug = `e2e-album-upload-${stamp}`;
      const title = `E2E Album Upload ${stamp}`;
      const album = `E2E album upload ${stamp}`;
      const keys = [`e2e-album-upload-${stamp}-a`, `e2e-album-upload-${stamp}-b`];
      let pageMade = false;
      try {
        const live = await createPage(page, { slug, title });
        await clickSettled(page, '#add-section');
        const sectionType = page.locator('select[id^="section-"][id$="-type"]');
        await expect(sectionType).toHaveCount(1);
        await openPageEditor(page, live, title);
        const draftPrefix = (await sectionType.getAttribute('id'))!.replace(/-type$/, '');
        await saveForm(
          page,
          [
            [`#${draftPrefix}-type`, { option: 'Gallery' }],
            [`#${draftPrefix}-asset-key`, album],
          ],
          '#save-draft',
        );
        await publishDraft(page, live);
        pageMade = true;
        await openPageEditor(page, slug, title);
        const prefix = (await sectionType.getAttribute('id'))!.replace(/-type$/, '');
        const photos = page.locator(`#${prefix}-album-photos`);

        for (const [i, key] of keys.entries()) {
          await clickSettled(page, `#${prefix}-album-add`);
          const dialog = page.locator('dialog#picker-dialog[open]');
          await expect(dialog).toBeVisible();
          await clickSettled(page, '#picker-tab-add');
          await page.locator('#picker-upload-key').fill(key);
          await dialog.locator('input[type="file"]').setInputFiles({
            name: `album-${i}.png`,
            mimeType: 'image/png',
            buffer: UPLOAD_FIXTURE_PNG,
          });
          await clickSettled(page, '#picker-upload-submit');
          await expect(page.locator('#placement-alt')).toBeVisible({ timeout: 20_000 });
          await page.locator('#placement-alt').fill(`Album upload photo ${i}`);
          await clickSettled(page, '#placement-done');
          await expect(dialog).toHaveCount(0);
          await expect(photos).toContainText(key);
          if (i === 0) {
            // Away and back in this session: the reopened editor must still
            // hold the first add, so the second does not replace it.
            await clickSettled(page, '#preview-draft');
            await clickSettled(page, '#preview-back');
            await expect(photos).toContainText(key);
            // A new editor, its sections drawn closed: opened again.
            await openSection(page, prefix);
          }
        }
        await expect(photos.getByText('Added, not on the site yet')).toHaveCount(2);

        await clickSettled(page, '#publish-page');
        await expect(page.locator('#publish-confirm')).toBeVisible();
        await clickSettled(page, '#publish-confirm');
        await expectToastContaining(page, 'Published.');
        await expect(photos.getByText('Added, not on the site yet')).toHaveCount(0);
        for (const key of keys) {
          await expect(photos).toContainText(key);
        }

        const anonymous = await browser.newContext();
        try {
          const visitor = await anonymous.newPage();
          await gotoSettled(visitor, `/${slug}`);
          for (const i of [0, 1]) {
            await expect(visitor.locator(`.section-gallery img[alt="Album upload photo ${i}"]`)).toHaveCount(1);
          }
        } finally {
          await anonymous.close();
        }
      } finally {
        try {
          if (pageMade) {
            await deletePage(page, slug, title);
          }
        } finally {
          await coach.close();
        }
      }
    });

    // The partner's findings of 2026-12-10, in one gallery section.
    test('a gallery with no album name says so on its field; the picker checks the key and survives a cancelled chooser', async ({
      browser,
    }) => {
      const { context: coach, page } = await coachBrowser(browser);
      const stamp = Date.now().toString(36);
      const slug = `e2e-album-name-${stamp}`;
      const title = `E2E Album Name ${stamp}`;
      let live = '';
      try {
        live = await createPage(page, { slug, title });
        await clickSettled(page, '#add-section');
        const sectionType = page.locator('select[id^="section-"][id$="-type"]');
        await expect(sectionType).toHaveCount(1);
        await openPageEditor(page, live, title);
        const prefix = (await sectionType.getAttribute('id'))!.replace(/-type$/, '');
        await openSection(page, prefix);
        await page.locator(`#${prefix}-type`).selectOption({ label: 'Gallery' });
        await clickSettled(page, '#save-draft');
        // The save redraws the form, the section still open.
        await expect(page.locator(`#${prefix}-album-add`)).toBeVisible();

        // No album name: said on the Album field, which takes the focus.
        await clickSettled(page, `#${prefix}-album-add`);
        const album = page.locator(`#${prefix}-asset-key`);
        await expect(page.locator(`#${prefix}-asset-key-error`)).toHaveText('Name the album first, then add images to it.');
        await expect(album).toHaveAttribute('aria-invalid', 'true');
        await expect(album).toBeFocused();
        await expect(page.locator('dialog#picker-dialog[open]')).toHaveCount(0);

        await album.fill(`E2E album name ${stamp}`);
        await album.blur();
        await expect(page.locator(`#${prefix}-asset-key-error`)).toHaveText('');
        await clickSettled(page, `#${prefix}-album-add`);
        const dialog = page.locator('dialog#picker-dialog[open]');
        await expect(dialog).toBeVisible();
        await clickSettled(page, '#picker-tab-add');

        // Upload with no key: refused on the Key field before anything is sent.
        await dialog.locator('input[type="file"]').setInputFiles({
          name: 'unsent.png',
          mimeType: 'image/png',
          buffer: UPLOAD_FIXTURE_PNG,
        });
        await clickSettled(page, '#picker-upload-submit');
        await expect(page.locator('#picker-upload-key-error')).toHaveText(
          'Give the image a key — a short name like robot.tim.hero that the page content refers to.',
        );
        await expect(page.locator('#picker-upload-progress-status')).toHaveText('');
        await expect(page.locator('#placement-alt')).toHaveCount(0);

        // A file chooser dismissed fires a bubbling cancel at its input: no
        // close request, so neither the popup nor its question answers it.
        await page.locator('#picker-upload-key').fill('typed.but.unsent');
        await dialog
          .locator('input[type="file"]')
          .evaluate((input) => input.dispatchEvent(new Event('cancel', { bubbles: true })));
        await expect(dialog).toBeVisible();
        await expect(page.locator('dialog#picker-dialog-confirm[open]')).toHaveCount(0);
      } finally {
        try {
          if (live) {
            await deletePage(page, live, title);
          }
        } finally {
          await coach.close();
        }
      }
    });

    // ── The album editor (spec 2026-12-11-media-library-album-editor) ──
    //
    // Each test makes its own published page whose one gallery section names
    // its own album, filled through the picker's Add tab with photos uploaded
    // under its own keys, so nothing another worker reads moves. The photos
    // leave with their images (deleteListedImage), then the page goes.
    async function publishedAlbumPage(
      page: Page,
      stamp: string,
      count: number,
    ): Promise<{ slug: string; title: string; album: string; prefix: string; keys: string[]; names: string[] }> {
      const slug = `e2e-album-ed-${stamp}`;
      const title = `E2E Album Editor ${stamp}`;
      const album = `E2E album editor ${stamp}`;
      const keys = Array.from({ length: count }, (_, i) => `e2e-album-ed-${stamp}-${i + 1}`);
      const names = Array.from({ length: count }, (_, i) => `Album editor photo ${i + 1} ${stamp}`);
      const live = await createPage(page, { slug, title });
      await clickSettled(page, '#add-section');
      const sectionType = page.locator('select[id^="section-"][id$="-type"]');
      await expect(sectionType).toHaveCount(1);
      await openPageEditor(page, live, title);
      const draftPrefix = (await sectionType.getAttribute('id'))!.replace(/-type$/, '');
      await saveForm(
        page,
        [
          [`#${draftPrefix}-type`, { option: 'Gallery' }],
          [`#${draftPrefix}-asset-key`, album],
        ],
        '#save-draft',
      );
      await publishDraft(page, live);
      await openPageEditor(page, slug, title);
      const prefix = (await sectionType.getAttribute('id'))!.replace(/-type$/, '');
      for (const [i, key] of keys.entries()) {
        await clickSettled(page, `#${prefix}-album-add`);
        const dialog = page.locator('dialog#picker-dialog[open]');
        await expect(dialog).toBeVisible();
        await clickSettled(page, '#picker-tab-add');
        await page.locator('#picker-upload-key').fill(key);
        await dialog.locator('input[type="file"]').setInputFiles({
          name: `album-editor-${i}.png`,
          mimeType: 'image/png',
          buffer: UPLOAD_FIXTURE_PNG,
        });
        await clickSettled(page, '#picker-upload-submit');
        await expect(page.locator('#placement-alt')).toBeVisible({ timeout: 20_000 });
        await page.locator('#placement-alt').fill(`Words for ${names[i]}`);
        await page.locator('#placement-caption').fill(names[i]);
        await clickSettled(page, '#placement-done');
        await expect(dialog).toHaveCount(0);
        await expect(page.locator(`#${prefix}-album-photos button[data-album-key="${key}"]`)).toHaveCount(1);
      }
      await clickSettled(page, '#publish-page');
      await expect(page.locator('#publish-confirm')).toBeVisible();
      await clickSettled(page, '#publish-confirm');
      await expectToastContaining(page, 'Published.');
      return { slug, title, album, prefix, keys, names };
    }

    async function removeAlbumPage(page: Page, made: { slug: string; title: string; keys: string[] } | undefined) {
      if (made === undefined) return;
      // The page first: its deletion ends every working copy of it, which a
      // test stopped before Publish leaves holding these images, and an image
      // a copy uses cannot be deleted.
      await deletePage(page, made.slug, made.title);
      for (const key of made.keys) {
        await deleteListedImage(page, key);
      }
    }

    // The public gallery's photos, in order: each its alt text.
    async function publicGallery(browser: Browser, slug: string): Promise<string[]> {
      const anonymous = await browser.newContext();
      try {
        const visitor = await anonymous.newPage();
        await gotoSettled(visitor, `/${slug}`);
        return await visitor
          .locator('.section-gallery img')
          .evaluateAll((imgs) => imgs.map((img) => img.getAttribute('alt') ?? '(none)'));
      } finally {
        await anonymous.close();
      }
    }

    test('the album editor: moves in the popup, words and caption, Remove and Undo, and Publish', async ({ browser }) => {
      test.setTimeout(180_000);
      const { context: coach, page } = await coachBrowser(browser);
      const stamp = Date.now().toString(36);
      let made: Awaited<ReturnType<typeof publishedAlbumPage>> | undefined;
      try {
        made = await publishedAlbumPage(page, stamp, 4);
        const { slug, title, prefix, keys, names } = made;
        expect(await publicGallery(browser, slug)).toEqual(names.map((n) => `Words for ${n}`));

        await openPageEditor(page, slug, title);
        const grid = page.locator(`#${prefix}-album-photos`);
        const tiles = grid.locator('ul.album-grid > li > button[data-album-key]');
        const order = () => tiles.evaluateAll((all) => all.map((t) => t.getAttribute('data-album-key')));
        await expect.poll(order).toEqual(keys);

        // Move later twice: the sentence and the outlined square follow, and
        // the focus stays on Move later.
        await openSection(page, prefix);
        await clickSettled(page, tiles.nth(0));
        const popup = page.locator('dialog#album-photo-dialog[open]');
        await expect(popup).toBeVisible();
        await expect(page.locator('#album-photo-position')).toHaveText(`Position 1 of 4 — first, before “${names[1]}”`);
        await expect(page.locator('#album-photo-first')).toBeDisabled();
        await page.locator('#album-photo-later').click();
        await expect(page.locator('#album-photo-position')).toHaveText(
          `Position 2 of 4 — after “${names[1]}”, before “${names[2]}”`,
        );
        await expect(page.locator('#album-photo-later')).toBeFocused();
        await page.locator('#album-photo-later').click();
        await expect(page.locator('#album-photo-position')).toHaveText(
          `Position 3 of 4 — after “${names[2]}”, before “${names[3]}”`,
        );
        await expect(page.locator('#album-photo-later')).toBeFocused();
        const cells = page.locator('#album-photo-strip > *');
        await expect(cells).toHaveCount(4);
        await expect(cells.nth(2)).toHaveClass(/is-current/);
        await expect(page.locator('#album-photo-strip .is-current')).toHaveCount(1);

        // Its caption and words, stored as typed; Done only closes.
        await page.locator('#album-photo-caption').fill(`Renamed ${stamp}`);
        await page.locator('#album-photo-alt').fill(`New words ${stamp}`);
        await clickSettled(page, '#album-photo-done');
        await expect(popup).toHaveCount(0);
        await expect.poll(order).toEqual([keys[1], keys[2], keys[0], keys[3]]);
        await expect(tiles.nth(2)).toHaveAccessibleName(`Renamed ${stamp}, photo 3 of 4`);

        // Preview is the public renderer over the copy.
        await clickSettled(page, '#preview-draft');
        await page.waitForURL(new RegExp(`/admin/pages/${slug}/preview$`));
        await expect(page.locator('.section-gallery figcaption', { hasText: `Renamed ${stamp}` })).toHaveCount(1);
        await expect(page.locator(`.section-gallery img[alt="New words ${stamp}"]`)).toHaveCount(1);
        // Not on the site yet.
        expect(await publicGallery(browser, slug)).toEqual(names.map((n) => `Words for ${n}`));

        // Remove from album asks, the photo leaves the grid, and Undo puts it back.
        await openPageEditor(page, slug, title);
        await openSection(page, prefix);
        await clickSettled(page, tiles.nth(3));
        await expect(popup).toBeVisible();
        await clickSettled(page, '#album-photo-remove');
        await expect(page.locator('#album-remove-explanation')).toBeVisible();
        await expect(page.locator('#album-remove-safe')).toBeFocused();
        await clickSettled(page, '#album-remove-action');
        await expect(page.locator('dialog[open]')).toHaveCount(0);
        await expect(tiles).toHaveCount(3);
        const removed = page.locator(`#${prefix}-album-removed`);
        await expect(removed).toContainText('1 photo removed, still on the site until published');
        await removed.locator('summary').click();
        await expect(removed.locator('.album-removed-name')).toHaveText(names[3]);
        await clickSettled(page, `#${prefix}-album-undo-1`);
        await expect(tiles).toHaveCount(4);
        await expect(page.locator(`#${prefix}-album-removed`)).toHaveCount(0);

        // A photo's words cleared, Decorative unticked: Publish refuses it, naming it.
        await clickSettled(page, tiles.nth(0));
        await expect(popup).toBeVisible();
        await page.locator('#album-photo-alt').fill('');
        await clickSettled(page, '#album-photo-done');
        await expect(popup).toHaveCount(0);
        await expectAllSaved(page);
        await clickSettled(page, '#publish-page');
        await expect(page.getByText(`“${names[1]}” has no description. Describe this photo, or tick Decorative.`).first()).toBeVisible();
        await expect(page.locator('#publish-confirm')).toHaveCount(0);
        // Described again, it publishes, in the new order with the new words.
        await openPageEditor(page, slug, title);
        await clickSettled(page, tiles.nth(0));
        await page.locator('#album-photo-alt').fill(`Words for ${names[1]}`);
        await clickSettled(page, '#album-photo-done');
        await expectAllSaved(page);
        await clickSettled(page, '#publish-page');
        await expect(page.locator('#publish-confirm')).toBeVisible();
        await clickSettled(page, '#publish-confirm');
        await expectToastContaining(page, 'Published.');
        expect(await publicGallery(browser, slug)).toEqual([
          `Words for ${names[1]}`,
          `Words for ${names[2]}`,
          `New words ${stamp}`,
          `Words for ${names[3]}`,
        ]);
      } finally {
        try {
          await removeAlbumPage(page, made);
        } finally {
          await coach.close();
        }
      }
    });

    test("without JavaScript the album photo's page moves it, saves its caption and Decorative, and removes it", async ({
      browser,
    }) => {
      test.setTimeout(180_000);
      const { context: coach, page } = await coachBrowser(browser);
      const plain = await coachBrowser(browser, { javaScriptEnabled: false });
      const stamp = Date.now().toString(36);
      let made: Awaited<ReturnType<typeof publishedAlbumPage>> | undefined;
      try {
        made = await publishedAlbumPage(page, stamp, 3);
        const { slug, title, prefix, keys, names } = made;
        const section = prefix.replace(/^section-/, '');
        const p = plain.page;

        // A tile is a link to its photo's page.
        await openPageEditor(p, slug, title);
        const second = p.locator(`#${prefix}-album-photos ul.album-grid > li > a.album-tile`).nth(1);
        await expect(second).toHaveAttribute('href', new RegExp(`/admin/pages/${slug}/album/${section}/2$`));
        await gotoSettled(p, `/admin/pages/${slug}/album/${section}/2`);
        await expect(p.locator('#album-photo-key')).toHaveText(keys[1]);

        // Move earlier lands on the photo's new page.
        await clickSettled(p, '#album-photo-earlier');
        await expect(p).toHaveURL(new RegExp(`/album/${section}/1$`));
        await expect(p.locator('#album-photo-position')).toHaveText(`Position 1 of 3 — first, before “${names[0]}”`);

        // Its caption, and Decorative with its alt text cleared, saved together.
        await setForm(p, [
          ['#album-photo-caption', `Plain caption ${stamp}`],
          ['#album-photo-decorative', { checked: true }],
          ['#album-photo-alt', ''],
        ]);
        await clickSettled(p, '#album-photo-save');
        await expect(p.getByText('Saved.').first()).toBeAttached();
        await gotoSettled(p, `/admin/pages/${slug}/album/${section}/1`);
        await expect(p.locator('#album-photo-caption')).toHaveValue(`Plain caption ${stamp}`);
        await expect(p.locator('#album-photo-decorative')).toBeChecked();

        // Remove the last photo, asked in place.
        await gotoSettled(p, `/admin/pages/${slug}/album/${section}/3`);
        await expect(p.locator('#album-photo-key')).toHaveText(keys[2]);
        await clickSettled(p, '#album-photo-remove');
        await expect(p.locator('#album-remove-safe')).toBeVisible();
        await clickSettled(p, '#album-remove-action');
        // Back to the editor with the gallery's section drawn open, at its album.
        await expect(p).toHaveURL(new RegExp(`/admin/pages/${slug}/open/${section}#${prefix}-album$`));
        await expect(p.locator(`#${prefix}-album-photos ul.album-grid > li > a.album-tile`)).toHaveCount(2);

        await publishDraft(p, slug);
        const anonymous = await browser.newContext();
        try {
          const visitor = await anonymous.newPage();
          await gotoSettled(visitor, `/${slug}`);
          const imgs = visitor.locator('.section-gallery img');
          await expect(imgs).toHaveCount(2);
          // Decorative: an empty alt, its caption still shown.
          await expect(imgs.nth(0)).toHaveAttribute('alt', '');
          await expect(visitor.locator('.section-gallery figcaption').first()).toHaveText(`Plain caption ${stamp}`);
          await expect(imgs.nth(1)).toHaveAttribute('alt', `Words for ${names[0]}`);
        } finally {
          await anonymous.close();
        }
      } finally {
        try {
          await removeAlbumPage(page, made);
        } finally {
          await plain.context.close();
          await coach.close();
        }
      }
    });

    test("a draft in the old form opens as the album with its change, and publishes it", async ({ browser }) => {
      test.setTimeout(180_000);
      const { context: coach, page } = await coachBrowser(browser);
      const stamp = Date.now().toString(36);
      let made: Awaited<ReturnType<typeof publishedAlbumPage>> | undefined;
      try {
        made = await publishedAlbumPage(page, stamp, 3);
        const { slug, title, album, prefix, keys, names } = made;
        // A draft of the page, then its album changes written as a build
        // before this one wrote them: a list of changes, removing photo 2.
        await openPageEditor(page, slug, title);
        await setForm(page, [['#page-meta-description', `Old form ${stamp}`]]);
        await clickSettled(page, '#save-draft');
        await expect(page.locator('#draft-banner-preview')).toBeAttached();
        expect(plantLegacyAlbumDraft(slug, JSON.stringify([{ album, key: keys[1], add: false }]))).toBe(1);

        await openPageEditor(page, slug, title);
        const tiles = page.locator(`#${prefix}-album-photos ul.album-grid > li > button[data-album-key]`);
        await expect(tiles).toHaveCount(2);
        await expect(page.locator(`#${prefix}-album-removed`)).toContainText('1 photo removed');
        await clickSettled(page, '#publish-page');
        await expect(page.locator('#publish-confirm')).toBeVisible();
        await clickSettled(page, '#publish-confirm');
        await expectToastContaining(page, 'Published.');
        expect(await publicGallery(browser, slug)).toEqual([`Words for ${names[0]}`, `Words for ${names[2]}`]);
      } finally {
        try {
          await removeAlbumPage(page, made);
        } finally {
          await coach.close();
        }
      }
    });

    // ── The library (/admin/media) ──
    test('the library: a search by words, each chip, Used in, Replace file, and Delete naming the places', async ({
      browser,
    }) => {
      test.setTimeout(180_000);
      const { context: coach, page } = await coachBrowser(browser);
      const stamp = Date.now().toString(36);
      const unused = `e2e-library-${stamp}`;
      let made: Awaited<ReturnType<typeof publishedAlbumPage>> | undefined;
      try {
        made = await publishedAlbumPage(page, stamp, 1);
        const { slug, album, keys, names } = made;
        const inAlbum = keys[0];
        await uploadImage(page, unused);
        const tile = (key: string) => page.locator(`#media-tile-${assetIdPart(key)}`);

        // The toolbar: the search and the sort each labelled above, their
        // controls' bottoms level on a wide screen, and the chips below both.
        for (const width of [1280, 390]) {
          await page.setViewportSize({ width, height: 900 });
          await gotoSettled(page, '/admin/media');
          await expect(page.locator('label[for="media-search"]')).toBeVisible();
          const search = (await page.locator('#media-search').boundingBox())!;
          const sort = (await page.locator('#media-sort').boundingBox())!;
          const chips = (await page.locator('.media-chips-group').boundingBox())!;
          if (width === 1280) {
            expect(Math.abs(search.y + search.height - (sort.y + sort.height))).toBeLessThanOrEqual(2);
          }
          expect(chips.y).toBeGreaterThanOrEqual(Math.max(search.y + search.height, sort.y + sort.height));
          await page.locator('.media-toolbar').screenshot({ path: test.info().outputPath(`media-toolbar-${width}.png`) });
          await page.screenshot({ path: test.info().outputPath(`media-library-${width}.png`) });
        }
        await page.setViewportSize({ width: 1280, height: 720 });

        // A search by the words one place wrote for the image finds it alone.
        await gotoSettled(page, '/admin/media');
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await page.locator('#media-search').fill(`words for ${names[0].toLowerCase()}`);
        await expect(tile(inAlbum)).toBeVisible();
        await expect(page.locator('#media-grid > li')).toHaveCount(1);
        await page.locator('#media-search').press('Enter');
        await expect(page).toHaveURL(/\/admin\/media\/find\//);

        // Each chip shows its own images: an album photo, a page section's
        // image (the seeded home page's logo), a robot's hero, and one nothing uses.
        const chips: [string, string[], string[]][] = [
          // (A seeded image may be in more than one, so only this test's own
          // two are ever expected missing.)
          ['/admin/media/in/albums', [inAlbum], [unused]],
          ['/admin/media/in/pages', ['logo.site'], [unused, inAlbum]],
          ['/admin/media/in/items', ['robot.guido-2015.hero'], [unused, inAlbum]],
          ['/admin/media/in/unused', [unused], [inAlbum, 'logo.site']],
        ];
        for (const [path, shown, hidden] of chips) {
          // Each key searched for under the chip, so no page of other
          // workers' images hides a tile.
          for (const key of shown) {
            await gotoSettled(page, `${path}/find/${encodeURIComponent(key)}`);
            await expect(tile(key), `${path} shows ${key}`).toHaveCount(1);
          }
          for (const key of hidden) {
            await gotoSettled(page, `${path}/find/${encodeURIComponent(key)}`);
            await expect(page.locator('#media-chip-all')).toBeVisible();
            await expect(tile(key), `${path} hides ${key}`).toHaveCount(0);
          }
        }

        // The popup's Used in links to the page editor, in a new tab.
        await gotoSettled(page, `/admin/media/find/${inAlbum}`);
        await clickSettled(page, tile(inAlbum));
        await expect(page.locator('dialog#media-image-dialog[open]')).toBeVisible();
        const use = page.locator('#media-image-uses > li').filter({ hasText: `Album ${album}` });
        await expect(use).toContainText(`Alt: Words for ${names[0]}`);
        const [editorTab] = await Promise.all([page.context().waitForEvent('page'), use.getByRole('link').click()]);
        await editorTab.waitForLoadState();
        expect(new URL(editorTab.url()).pathname).toBe(`/admin/pages/${slug}`);
        await editorTab.close();

        // Replace file: the same key serves the new file's bytes.
        const address = `/asset/img/${unused}.png`;
        const before = await (await page.request.get(address)).body();
        await gotoSettled(page, `/admin/media/find/${unused}`);
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await clickSettled(page, tile(unused));
        await clickSettled(page, '#media-replace-open');
        await expect(page.locator('#replace-key')).toHaveValue(unused);
        await page.locator('#media-replace input[type="file"]').setInputFiles({
          name: 'replacement.png',
          mimeType: 'image/png',
          buffer: REPLACEMENT_PNG,
        });
        await clickSettled(page, '#replace-submit');
        await expect(page.getByText(`Replaced the file for ${unused}.`).first()).toBeAttached({ timeout: 20_000 });
        const servedAfter = (await page.request.get(address));
        expect(servedAfter.status()).toBe(200);
        expect((await servedAfter.body()).equals(before)).toBe(false);

        // Delete… names the places that stop showing it, then the tile goes.
        await page.keyboard.press('Escape');
        await gotoSettled(page, `/admin/media/find/${inAlbum}`);
        await clickSettled(page, tile(inAlbum));
        await clickSettled(page, `#asset-delete-${assetIdPart(inAlbum)}`);
        const question = page.locator('dialog#media-confirm[open]');
        await expect(question).toContainText('Every place below stops showing it.');
        await expect(question.locator('.media-delete-places > li')).toHaveText([new RegExp(`Album ${album}`)]);
        await clickSettled(page, `#asset-delete-confirm-${assetIdPart(inAlbum)}-action`);
        await expect(tile(inAlbum)).toHaveCount(0);
        expect(await publicGallery(browser, slug)).toEqual([]);
      } finally {
        try {
          await removeAlbumPage(page, made);
          await deleteListedImage(page, unused);
        } finally {
          await coach.close();
        }
      }
    });
  });
});

test.describe('the editing cycle', () => {
  test.describe.configure({ mode: 'default', retries: 0 });

  test('without JavaScript Choose image… and Add image are sentences', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser, { javaScriptEnabled: false });
    try {
      await gotoPersonPage(page, 'alumni', 'Fixture Graduate');
      await expect(page.locator('#alumni-asset-0-choose')).toHaveCount(0);
      await expect(page.locator('.picker-open-slot .script-needed').first()).toContainText(
        'Choosing an image needs JavaScript',
      );
      await gotoSettled(page, '/admin/worklists/missing');
      const row = page.locator('#dashboard-missing > ul > li').filter({ hasText: MISSING_ALUMNI_PHOTO });
      await expect(row.getByRole('button')).toHaveCount(0);
      await expect(row.locator('.script-needed')).toContainText('needs JavaScript');
    } finally {
      await context.close();
    }
  });

  test('an SVG uploaded through /admin/media says what the cleaner removed', async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    const key = 'e2e-svg-upload';
    try {
      await gotoSettled(page, '/admin/media');
      await openAddImage(page);
      // The file chooser is steered toward all four formats; the bytes, not
      // this, decide what is accepted.
      await expect(page.locator('input[type="file"]')).toHaveAttribute(
        'accept',
        /image\/webp,image\/svg\+xml/,
      );
      await page.locator('#upload-key').fill(key);
      await page.locator('input[type="file"]').setInputFiles({
        name: 'drawing.svg',
        mimeType: 'image/svg+xml',
        buffer: Buffer.from(
          '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10">' +
            '<image href="#nowhere" width="4" height="4"/><rect width="10" height="10" fill="#0b3d91"/></svg>',
        ),
      });
      await clickSettled(page, '#upload-submit');
      await expectToastContaining(page, `Uploaded the image for ${key}.`, { timeout: 20_000 });
      // What the cleaner removed is a note that stays once the toast fades.
      await expect(page.locator('#media-editor-summary-note')).toHaveText(
        'Removed from the SVG: an embedded picture.',
      );
      await expect(page.locator(`#media-tile-${assetIdPart(key)}`)).toBeVisible();
    } finally {
      // A listed image nothing uses, left behind, moves the dashboard's
      // Unused count that other workers read.
      try {
        await removeUnusedImage(page, key);
      } finally {
        await coach.close();
      }
    }
  });

  test('an image uploaded through /admin/media renders on a public page', async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);

    const key = 'e2e-cms-upload';
    const alt = 'An e2e fixture image uploaded through the admin media screen';

    await gotoSettled(page, '/admin/media');
    await openAddImage(page);
    await page.locator('#upload-key').fill(key);
    // The real <input type=file>, whichever element WFileUpload wraps it in
    // under Ajax — see media_editor.cpp's comment on why the id it renders
    // is not simply "upload-file" and why this screen does not rely on it.
    await page.locator('input[type="file"]').setInputFiles({
      name: 'fixture.png',
      mimeType: 'image/png',
      buffer: UPLOAD_FIXTURE_PNG,
    });
    await clickSettled(page, '#upload-submit');
    await expect(page.locator(`#media-tile-${assetIdPart(key)}`)).toBeVisible({ timeout: 20_000 });

    const live = await createPage(page, { slug: 'e2e-cms-media-upload', title: 'E2E Media Upload' });
    await clickSettled(page, '#add-section');
    const sectionTypes = page.locator('select[id^="section-"][id$="-type"]');
    await expect(sectionTypes).toHaveCount(1);
    // Reloaded before it is touched, for the reason createPage's own comment
    // records: the "Add section" response reports and rebuilds in one
    // message, and navigating away from the half-applied update is what
    // escapes it.
    await openPageEditor(page, live, 'E2E Media Upload');

    const sectionTypeIds = await sectionTypes.evaluateAll((nodes) => nodes.map((n) => n.id));
    const [sectionPrefix] = sectionTypeIds.map((id) => id.replace(/-type$/, ''));

    // A freshly added section defaults to type "hero"
    // (content::section_types.front()), which uses asset_key — so nothing
    // here has to touch the type picker.
    // The key, then its words here: the image brought none of its own.
    await setForm(page, [[`#${sectionPrefix}-asset-key`, key]]);
    await page.locator(`#${sectionPrefix}-asset-key`).press('Tab');
    await waitForDomQuiet(page);
    await expect(page.locator(`#${sectionPrefix}-alt`)).toHaveValue('');
    await saveForm(
      page,
      [
        [`#${sectionPrefix}-heading`, 'Uploaded image'],
        [`#${sectionPrefix}-asset-key`, key],
        [`#${sectionPrefix}-alt`, alt],
      ],
      '#save-draft',
    );
    await publishDraft(page, live);

    const anonymous = await browser.newContext();
    const visitor = await anonymous.newPage();
    await gotoSettled(visitor, '/e2e-cms-media-upload');
    const img = visitor.locator(`main img[alt="${alt}"]`);
    await expect(img).toBeVisible();
    await expect
      .poll(() => img.evaluate((el) => (el as HTMLImageElement).naturalWidth), { timeout: 10_000 })
      .toBeGreaterThan(0);

    await anonymous.close();
    await coach.close();
  });

  test('deleting a staff member through /admin/media/people removes them and their photo from the public site without a restart', async ({
    browser,
  }) => {
    // Fixture Mentor, not Fixture Coach: routes.spec.ts asserts Fixture
    // Coach is visible on /frc as its own proof that the tier-2 fixtures
    // actually rendered, and this suite runs eight workers against ONE
    // shared server — permanently deleting the person that assertion
    // depends on would make routes.spec.ts fail or pass depending on
    // scheduling luck. Fixture Mentor is the same shape of fixture and
    // nothing else in the suite names it, so the takedown is real without
    // being destructive to a different spec file.
    //
    // The mentor is given a photo of their own first (uploaded here, so
    // nothing else names it), and the takedown takes it with them: "Also
    // delete their photo" is ticked by default, and once they are gone the
    // photo's public address answers 404. The finally removes the image if
    // the takedown never got as far as deleting it.
    const key = 'e2e-takedown-photo';
    const alt = 'An e2e photograph of a mentor who asked to be removed';
    const anonymous = await browser.newContext();
    const { context: coach, page } = await coachBrowser(browser);
    try {
      const visitor = await anonymous.newPage();
      await gotoSettled(visitor, '/frc');
      await expect(visitor.getByRole('heading', { name: 'Fixture Mentor' })).toBeVisible();

      await gotoSettled(page, '/admin/media');
      await openAddImage(page);
      await page.locator('#upload-key').fill(key);
      await page.locator('input[type="file"]').setInputFiles({
        name: 'mentor.png',
        mimeType: 'image/png',
        buffer: UPLOAD_FIXTURE_PNG,
      });
      await clickSettled(page, '#upload-submit');
      await expect(page.locator(`#media-tile-${assetIdPart(key)}`)).toBeVisible({ timeout: 20_000 });

      // Index 1: global-setup.ts writes staff as [Fixture Coach, Fixture
      // Mentor, ...] in that order, manifest_document.cpp parses the JSON
      // array in file order, and nothing before this test adds or removes a
      // staff row.
      await gotoPersonPage(page, 'staff', 'Fixture Mentor');
      await expect(page.locator('#staff-name-1')).toHaveValue('Fixture Mentor');
      await typePhotoKey(page, '#staff-asset-1', key, '#staff-photo-1-alt');
      await saveForm(page, [['#staff-asset-1', key], ['#staff-photo-1-alt', PERSON_PHOTO_WORDS]], '#staff-save-1');

      await gotoSettled(visitor, '/frc');
      const card = visitor.locator('.staff-card').filter({ has: visitor.getByRole('heading', { name: 'Fixture Mentor' }) });
      const src = await card.locator('img').getAttribute('src');
      expect(src).toMatch(/\/asset\/img\//);
      const photoUrl = new URL(src!, visitor.url()).toString();
      expect((await anonymous.request.get(photoUrl)).status()).toBe(200);

      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await openPerson(page, 'staff', 'Fixture Mentor');
      await expect(page.locator('#staff-name-1')).toHaveValue('Fixture Mentor');
      await clickSettled(page, '#staff-delete-1');
      // Asked first, with "Also delete their photo" ticked in the question;
      // Cancel removes nobody and returns to the Delete that asked.
      const question = page.locator('dialog#people-confirm[open]');
      await expect(question.getByRole('heading', { name: 'Delete Fixture Mentor?' })).toBeVisible();
      await expect(question).toContainText(
        'This removes their name, role and note from the site at once and cannot be undone.',
      );
      await expect(question.getByLabel('Also delete their photo')).toBeChecked();
      await expect(page.locator('#staff-delete-confirm-1-safe')).toBeFocused();
      await clickSettled(page, '#staff-delete-confirm-1-safe');
      await expect(question).toHaveCount(0);
      await expect(page.locator('#staff-delete-1')).toBeFocused();
      await expect(page.locator('#staff-name-1')).toHaveValue('Fixture Mentor');
      await clickSettled(page, '#staff-delete-1');
      await clickSettled(page, '#staff-delete-confirm-1-action');
      await expect(question).toHaveCount(0);
      // The person's popup closed with them, and the screen says it.
      await expect(page.locator('dialog#person-dialog[open]')).toHaveCount(0);
      await expectToast(page, 'Removed Fixture Mentor and their photo.');
      await expect(page.locator('#people-staff-heading')).toBeFocused();
      await expect(personCard(page, 'staff', 'Fixture Mentor')).toHaveCount(0);

      // No restart: the same running server, re-reading the manifest it
      // already reloaded as part of this save. media::scan's survives-a-
      // restart half is covered at the unit level instead — see the plan.
      await gotoSettled(visitor, '/frc');
      await expect(visitor.getByRole('heading', { name: 'Fixture Mentor' })).toHaveCount(0);
      expect((await anonymous.request.get(photoUrl)).status()).toBe(404);
    } finally {
      try {
        // A failure before the takedown leaves the mentor holding the photo,
        // which keeps it off the Unused list: clear it first.
        await gotoSettled(page, '/admin/media/people');
        if (
          (await personCard(page, 'staff', 'Fixture Mentor').count()) === 1 &&
          (await gotoPersonPage(page, 'staff', 'Fixture Mentor')) === 1 &&
          (await page.locator('#staff-asset-1').inputValue()) === key
        ) {
          await saveForm(page, [['#staff-asset-1', '']], '#staff-save-1');
        }
        await removeUnusedImage(page, key);
      } finally {
        await anonymous.close();
        await coach.close();
      }
    }
  });

  // Renamed from "...and the media screen explains why upload does not": the
  // body below only asserts #upload-nojs is visible, never what it says or
  // that upload itself is unavailable — a name claiming more than the test
  // checks.
  test("the core editing flow works with JavaScript disabled, and the media screen's no-JS upload notice is visible", async ({
    browser,
  }) => {
    // Its own message, filed by a scripted visitor and deleted in the
    // finally by a scripted coach: the no-JS session is the thing under test,
    // not the fixture's plumbing.
    const name = 'E2E NoJS Inbox';
    const visitorContext = await browser.newContext();
    await submitContactMessage(await visitorContext.newPage(), {
      name,
      email: 'nojs-inbox@example.invalid',
      body: 'Marked handled without JavaScript.',
    });
    await visitorContext.close();

    const { context, page } = await coachBrowser(browser, { javaScriptEnabled: false });
    try {
      await gotoSettled(page, '/admin/inbox');
      await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());

      await expect(page.locator('#inbox-status')).toHaveText('Unhandled');
      await clickSettled(page, '#inbox-mark-handled');
      await expect(page.locator('#inbox-status')).toHaveText('Handled');

      // The people editor: a plain form post, same as every other admin
      // control's no-JS path. Fixture Coach's row (index 0, see the takedown
      // test above for why the index is stable) rather than Fixture Mentor's,
      // so this and the takedown test never touch the same row.
      await gotoPersonPage(page, 'staff', 'Fixture Coach');
      await expect(page.locator('#staff-name-0')).toHaveValue('Fixture Coach');
      await saveForm(page, [['#staff-role-0', 'Head coach (edited without JavaScript)']], '#staff-save-0');

      // Only checks the notice is visible, not what it says — see the test's
      // own name and the comment on its declaration above for why this stops
      // here (that no upload form is offered is checked by the test below).
      // This visibility check is still what would have caught Task 13's label defect had it been on
      // the axe sweep from the start: the finding this task exists to close.
      await gotoSettled(page, '/admin/media/new');
      await expect(page.locator('#upload-nojs')).toBeVisible();
    } finally {
      await context.close();
      const cleaner = await coachBrowser(browser);
      try {
        await deleteContactMessages(cleaner.page, name);
      } finally {
        await cleaner.context.close();
      }
    }
  });

  // Review Focus 3, both directions. The upload control needs scripting; a
  // visitor without it must get the instructions and no control that cannot
  // work, and a scripted visitor must get the form and no instructions left
  // over from the plain-HTML first response.
  test('the media screen shows the upload form with JavaScript and only the instructions without', async ({
    browser,
  }) => {
    const scripted = await coachBrowser(browser);
    await gotoSettled(scripted.page, '/admin/media');
    await openAddImage(scripted.page);
    await expect(scripted.page.locator('#upload-key')).toBeVisible();
    // No words are asked: each place the image is shown describes it there.
    await expect(scripted.page.locator('#upload-alt')).toHaveCount(0);
    await expect(scripted.page.locator('#upload-submit')).toBeVisible();
    await expect(scripted.page.locator('input[type="file"]')).toHaveCount(1);
    await expect(scripted.page.locator('#upload-nojs')).toHaveCount(0);
    await scripted.context.close();

    const plain = await coachBrowser(browser, { javaScriptEnabled: false });
    await gotoSettled(plain.page, '/admin/media');
    // "+ Add an image" is a link to the add page without scripts.
    await expect(plain.page.locator('a#media-add')).toHaveAttribute('href', /\/admin\/media\/new$/);
    await clickSettled(plain.page, '#media-add');
    await expect(plain.page).toHaveURL(/\/admin\/media\/new$/);
    await expect(plain.page.locator('#upload-nojs')).toBeVisible();
    await expect(plain.page.locator('#upload-nojs')).toContainText('needs JavaScript, which is off');
    await expect(plain.page.locator('#upload-key')).toHaveCount(0);
    await expect(plain.page.locator('#upload-alt')).toHaveCount(0);
    await expect(plain.page.locator('#upload-submit')).toHaveCount(0);
    await expect(plain.page.locator('input[type="file"]')).toHaveCount(0);
    await plain.context.close();
  });

  // Review Focus 3, the direct landing. A scripted visitor's FIRST response is
  // plain HTML (Wt's progressive bootstrap) and says nothing about scripting, so
  // the no-JS instructions are in it. They must not be SEEN: nav.js marks <html>
  // from <head> before first paint and the stylesheet hides them. Wt's upgrade
  // request is blocked so the page stays in exactly that first-response state.
  test('a scripted direct landing on /admin/media/new never shows the no-JavaScript instructions', async ({
    browser,
  }) => {
    const { context, page } = await coachBrowser(browser);
    await page.route(
      (url) => url.searchParams.get('request') === 'script',
      (route) => route.abort(),
    );
    const response = await page.goto('/admin/media/new', { waitUntil: 'domcontentloaded' });
    const html = await response!.text();
    // The premise: still the plain first response, instructions present, and
    // nav.js a synchronous script ahead of the body.
    await expect(page.locator('#upload-nojs')).toHaveCount(1);
    await expect(page.locator('#upload-key')).toHaveCount(0);
    const navTag = html.match(/<script[^>]*src="?\/js\/nav\.js[^>]*>/);
    expect(navTag, 'nav.js script tag in the first response').not.toBeNull();
    expect(navTag![0]).not.toMatch(/\b(async|defer)\b/);
    expect(html.indexOf('/js/nav.js')).toBeLessThan(html.indexOf('<body'));
    // The point.
    await expect(page.locator('#upload-nojs')).toBeHidden();
    await context.close();
  });

  // The "Image file" caption sat flush against its control: .field label does
  // not match a <label class="field"> that is itself the label.
  // ...and then, once fixed, sat a blank line BELOW it: WFileUpload's hidden
  // upload iframe opened a line box of its own above the control (33px at
  // desktop). The gap must match the other fields' label-to-control gap.
  test('the "Image file" label sits the same distance above its control as every other label', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    await page.setViewportSize({ width: 1280, height: 900 });
    await gotoSettled(page, '/admin/media');
    await openAddImage(page);
    const caption = await page.getByText('Image file', { exact: true }).boundingBox();
    const box = await page.locator('input[type="file"]').boundingBox();
    const keyLabel = await page.locator('label[for="upload-key"]').boundingBox();
    const keyBox = await page.locator('#upload-key').boundingBox();
    expect(caption).not.toBeNull();
    expect(box).not.toBeNull();
    expect(keyLabel).not.toBeNull();
    expect(keyBox).not.toBeNull();
    const gap = box!.y - (caption!.y + caption!.height);
    const keyGap = keyBox!.y - (keyLabel!.y + keyLabel!.height);
    expect(gap, `caption bottom to control top: ${gap}px`).toBeGreaterThanOrEqual(4);
    expect(Math.abs(gap - keyGap), `"Image file" gap ${gap}px vs "Key" gap ${keyGap}px`).toBeLessThanOrEqual(2);
    await context.close();
  });
});

// ── Accessibility ───────────────────────────────────────────────────────────

// Seven scans that used to be the tail of a ten-test serial chain, and were
// therefore the first thing lost whenever anything ahead of them flaked.
//
// They never actually depended on the editing tests — only on the SCREENS
// being populated, which is a different and much weaker requirement. So this
// group populates them itself, and the dependency is gone rather than merely
// documented.
test.describe('accessibility across the admin surface', () => {
  test.describe.configure({ mode: 'default', retries: 0 });

  const A11Y_INBOX_FIXTURE = 'E2E A11y Inbox Fixture';

  test.afterAll(async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await deleteContactMessages(page, A11Y_INBOX_FIXTURE);
    } finally {
      await context.close();
    }
  });

  // Setup, not an assertion — so this one may retry internally, through the
  // same saveForm the editing tests use. The scans below do not.
  test.beforeAll(async ({ browser }) => {
    // Two form round trips against a racy surface, under load. The hook does
    // not inherit the per-test budget set in beforeEach.
    test.setTimeout(180_000);

    const { context, page } = await coachBrowser(browser);
    // A page with a draft, so /admin/pages lists a Draft pill. It records no
    // revision (only a Publish changes the live page); createEvent's save
    // below is what puts rows on /admin/history. Not on the site on purpose: a
    // live one would add a nav entry that other specs see in another worker.
    await createPage(page, {
      slug: 'e2e-cms-a11y',
      title: 'E2E A11y Fixture',
    });
    // content/events.json ships EMPTY, so nothing else would put a row on
    // /admin/events.
    await createEvent(page, 'E2E A11y Fixture Event');
    // /admin/inbox needs at least one row, so this group files its own and
    // the afterAll below deletes it. It used to reuse whatever rows the
    // editing cycle left, because the contact form's 5-per-hour cap was one
    // bucket for the whole suite; playwright.config.ts now lifts that cap for
    // the suite's server, and every test's message is deleted after it.
    await submitContactMessage(page, {
      name: A11Y_INBOX_FIXTURE,
      email: 'a11y-inbox@example.invalid',
      body: 'A fixture message so /admin/inbox is scanned populated, not empty.',
    });

    // /admin/media/tasks, populated by this hook and by nothing else.
    //
    // THIS IS THE POINT OF THE SCREEN'S SCAN, not a detail of it. An empty
    // attachment list renders one paragraph saying there is nothing to
    // review — no <img>, no figure, no caption, no Remove button — and axe
    // reports nothing whatever about an element that is absent. A scan of
    // that state would pass over a thumbnail with no alt attribute at all.
    // docs/known-issues.md records three controls this sweep has already
    // missed in exactly that shape (the password-reset form, the task
    // digest's time select, the claim-link QR): each renders on a route the
    // sweep does visit, in a state the sweep never puts the page into.
    //
    // So this uploads a real file through the real control, and the scan
    // below asserts the thumbnail's `alt` attribute directly as well as
    // running axe — because "axe found no violations" and "the row is not
    // there" are indistinguishable outcomes otherwise.
    //
    // The sequence below is tasks.spec.ts's own uploadAttachment, copied
    // rather than reasoned about afresh, and the copying is deliberate: the
    // first version of this fixture reached the editor straight off
    // perform_create()'s internal-path change AND set the alt field through
    // fillStable, and the file uploaded with alt="" every time. The row was
    // there and the thumbnail was there; only the alt text was lost, which is
    // exactly the failure this whole scan exists to catch, arriving in the
    // fixture instead of the code.
    //
    // TWO variables changed between that version and this one, and which of
    // them mattered was never established. Do not read this as a bug in
    // fillStable — the more likely culprit is the other one: perform_create
    // (board_view.cpp) ends in setInternalPath(..., true), which swaps the
    // board out for the editor client-side, and a value written into a
    // control that rebuild is about to replace is exactly the loss this
    // file's header describes. setForm's write-then-verify loop would have
    // re-queried and confirmed the value BEFORE that rebuild landed, and
    // reported true. The helper is not known to be at fault and no
    // investigation should start there.
    //
    // So: reach the editor by clicking its card from an already-settled
    // board, plain fill on the alt field, then the file, then the submit —
    // and then assert the alt text really landed, in the hook, rather than
    // discovering it two tests later. Containment, not a diagnosis.
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    await submitForm(page, [['#task-title', A11Y_ATTACHMENT_TASK]], '#task-create-open');
    // "Create and open" sets the internal path straight to the new task's own
    // editor — a client-side path change applied over the existing session,
    // not a navigation, so this waits for THAT rather than trusting the click.
    await waitForDomQuiet(page);
    await expect(page.locator('.task-editor')).toBeVisible();

    await gotoSettled(page, '/tasks');
    // .first(), for the same reason the scan below uses it: Playwright
    // restarts the worker after ANY failure in this group, which re-runs this
    // beforeAll against the same already-seeded server and creates a SECOND
    // card with this title. Without .first() this click then fails on a
    // strict-mode violation instead — masking the original failure behind a
    // locator error that has nothing to do with it. That is the exact
    // cascade tasks.spec.ts's own test.fail() comment documents having been
    // bitten by — two board-cards, then three, failing sibling tests that had
    // nothing to do with the original break.
    // Its page, by the title's href: a plain click opens the quick look.
    const href = await page
      .locator('.board-card', { hasText: A11Y_ATTACHMENT_TASK })
      .locator('.card-title')
      .first()
      .getAttribute('href');
    await gotoSettled(page, new URL(href!, page.url()).pathname);
    await waitForDomQuiet(page);
    await expect(page.locator('.task-editor')).toBeVisible();

    await page.locator('#attachment-alt').fill(A11Y_ATTACHMENT_ALT);
    // WFileUpload's own <input type="file">, wherever its Ajax upgrade wraps
    // it — the same reason the /admin/media upload above does not address it
    // by id.
    await page
      .locator('.attachment-form input[type="file"]')
      .setInputFiles({ name: A11Y_ATTACHMENT_FILE, mimeType: 'image/png', buffer: UPLOAD_FIXTURE_PNG });
    await clickSettled(page, '#attachment-submit');
    await expect(page.locator('.attachment', { hasText: A11Y_ATTACHMENT_FILE })).toBeVisible({
      timeout: 20_000,
    });
    // The alt text, on the thread's own rendering of it. Without this the
    // hook would happily hand the scan below a row whose alt attribute is
    // empty — present and valid, and useless as evidence that a real one
    // survives the round trip.
    await expect(page.locator(`img[alt="${A11Y_ATTACHMENT_ALT}"]`)).toBeVisible();

    await context.close();
  });

  // Every implemented admin route that this sweep can populate on its own.
  // /admin/media, /admin/media/people and /admin/inbox all shipped in Part B
  // and are implemented:true in admin_routes.hpp — the earlier comment here
  // claiming otherwise was stale the moment those screens landed. /admin/media
  // and /admin/media/people are populated by global-setup.ts's own tier-2
  // fixtures (the assets, the gallery entry, the staff and the alumni) —
  // nothing in THIS group needs to create them, the same way the pages,
  // robots and sponsors lists below are already populated by the seeded
  // fixtures rather than by this beforeAll. /admin/inbox is the one screen
  // whose population is real runtime data rather than a fixture file, so
  // this group's beforeAll files a contact-form submission for it above.
  //
  // This is what closes the finding Task 17 fixed for the public tier-2
  // pages: an admin screen scanned in its empty state proves close to
  // nothing, and until now these three were scanned not at all.
  const adminRoutes = [
    '/admin',
    '/admin/pages',
    // A seeded page with real sections of several types, not one this spec made:
    // an editor rendering two empty hero blocks exercises almost none of the
    // markup a coach actually meets.
    '/admin/pages/frc',
    '/admin/robots',
    '/admin/sponsors',
    '/admin/events',
    '/admin/history',
    '/admin/media',
    '/admin/media/people',
    // The Add pages without JavaScript's form (a scripted browser can open
    // them too).
    '/admin/media/people/staff/new',
    '/admin/media/people/alumni/new',
    // Scanned with ROWS ON SCREEN, never empty — see the upload in this
    // group's beforeAll for why that is the whole point of this entry.
    '/admin/media/tasks',
    '/admin/inbox',
    // The overview's worklist pages, each under the tiles. The image lists'
    // rows and popups are scanned populated in a11y-states.spec.ts.
    '/admin/worklists/missing',
    '/admin/worklists/unlisted',
    '/admin/worklists/unused',
    '/admin/worklists/needs-input',
    '/admin/worklists/problems',
  ];

  // The editors under the lists, which no route above reaches (review #37):
  // a sponsor's tier, website and logo key; an event's Starts and Ends; and a
  // contact message's facts table, Message heading and actions. Each is
  // reached from its list, as a coach does, so the ids are never guessed.
  test('a sponsor editor, an event editor and a contact message have no accessibility violations', async ({
    browser,
  }) => {
    test.setTimeout(120_000);
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/sponsors');
      await clickSettled(page, page.locator('table.admin-table tbody tr a[href*="/admin/sponsors/"]').first());
      await expect(page.locator('main h1')).toHaveCount(1);
      await expect(page.locator('#sponsor-name')).toBeVisible();
      await scanBothSchemes(page, 'a sponsor editor');

      await gotoSettled(page, '/admin/events');
      await clickSettled(page, page.getByRole('link', { name: 'E2E A11y Fixture Event' }).first());
      await expect(page.locator('main h1')).toHaveCount(1);
      await expect(page.locator('#event-date')).toBeVisible();
      await scanBothSchemes(page, 'an event editor');

      await gotoSettled(page, '/admin/inbox/all');
      await clickSettled(
        page,
        page.getByRole('link', { name: messageLinkName(A11Y_INBOX_FIXTURE) }).first(),
      );
      await expect(page.locator('#inbox-email')).toBeVisible();
      await scanBothSchemes(page, 'a contact message');
    } finally {
      await coach.close();
    }
  });

  for (const route of adminRoutes) {
    test(`${route} has no accessibility violations for a coach`, async ({ browser }) => {
      const { context: coach, page } = await coachBrowser(browser);
      await gotoSettled(page, route);

      // Populated, every one of them: the pages, robots and sponsors lists come
      // from the seeded fixtures, and the history and events screens are filled
      // by this group's OWN beforeAll. That is the point — these scans depend
      // on no other group and on no ordering, so a flake anywhere else cannot
      // take them with it. Nothing here relies on serial mode, and reaching for
      // it to "guarantee" the population would undo exactly that. A scan of an
      // empty table proves close to nothing, the same lesson
      // docs/known-issues.md records about the tier-2 renderers.
      await expect(page.locator('main h1')).toHaveCount(1);
      // /admin/media is a grid of tiles and /admin/media/people rows of
      // plain "admin-form" blocks, never a <table>, so the generic table-row
      // check below does not apply to them; their own items stand in for it.
      if (route === '/admin/media') {
        await expect(page.locator('#media-grid > li')).not.toHaveCount(0);
        // The upload form is in "+ Add an image"'s popup: opened for the
        // iframe check below, and closed again so the scan reads the library.
        await openAddImage(page);

        // Direct evidence that media_editor.cpp's MutationObserver patch
        // actually ran, not an inference from "axe found nothing" — a
        // violation that disappears because the scan ran before the patch
        // landed would look identical to one that was genuinely fixed. This
        // targets the exact element the first populated scan flagged
        // ("Frames must have an accessible name"): WFileUpload's hidden
        // upload-response iframe.
        const uploadIframe = page.locator('#upload-file iframe, form#upload-file iframe');
        await expect(uploadIframe).toHaveAttribute('aria-hidden', 'true', { timeout: 15_000 });
        await expect(uploadIframe).toHaveAttribute('tabindex', '-1');
        await page.keyboard.press('Escape');
        await expect(page.locator('dialog#media-add-dialog[open]')).toHaveCount(0);
      } else if (route === '/admin/media/people') {
        await expect(page.locator('[data-people-grid] .tile-button, .people-grid .person-card')).not.toHaveCount(0);
      } else if (route.startsWith('/admin/media/people/')) {
        await expect(page.locator('#staff-add-form, #alumni-add-form')).toBeVisible();
      } else if (route === '/admin/media/tasks') {
        // attachment_review.cpp renders rows as "admin-form
        // attachment-review-row" blocks, never a <table>, the same as the two
        // media screens above.
        await expect(page.locator('.attachment-review-row')).not.toHaveCount(0);

        // The direct assertion, and it is NOT redundant with the axe scan
        // below: axe's image-alt rule reports nothing about an <img> that is
        // not on the page, so a scan that reached an empty list — or a row
        // whose thumbnail failed to render at all — would be just as green as
        // this one. This asserts the attribute is present AND carries what
        // the uploader typed. Scoped to this file's own fixture row, because
        // tasks.spec.ts uploads to the same board from another worker and one
        // of its images deliberately has no alt text at all.
        //
        // .first() because the list is newest-first and a worker restart
        // after any failure in this group re-runs the beforeAll above, which
        // would attach a second copy of the same file; the newest row is
        // this run's own.
        const thumb = page
          .locator('.attachment-review-row', { hasText: A11Y_ATTACHMENT_FILE })
          .locator('img')
          .first();
        await expect(thumb).toHaveAttribute('alt', A11Y_ATTACHMENT_ALT);
      } else if (route.startsWith('/admin/worklists/')) {
        // Lists and tiles, never a <table>: the tiles at least are always
        // there, since the seeded content's NEEDS-INPUT markers keep one.
        await expect(page.locator('.admin-tiles .admin-tile')).not.toHaveCount(0);
      } else if (route !== '/admin' && !route.startsWith('/admin/pages/')) {
        await expect(page.locator('table.admin-table tbody tr')).not.toHaveCount(0);
      }

      // No rule-tag filter and no exclusions, matching a11y.spec.ts. A screen
      // that only passes a narrowed scan has not passed.
      //
      // A named function rather than one inline scan, because one route below
      // is scanned in TWO states and both deserve the same reporting. `what`
      // goes in the console line so a failure says which state produced it.
      const scan = (what: string) => scanBothSchemes(page, `${route} (${what})`);

      await scan('as first rendered');

      if (route === '/admin/media/tasks') {
        // THE SECOND STATE, and the reason it is here: pressing Remove builds
        // a whole block that the list state does not contain — a
        // .delete-warning box, a <strong> inside its paragraph, a WLineEdit
        // with its own <label for>, and two more buttons. Scanning only the
        // list said exactly nothing about any of it, which is the same blind
        // spot docs/known-issues.md records four earlier instances of: axe
        // reports no violations for elements that are not on the page, so a
        // green scan of the state before the control is pressed reads
        // identically to a green scan of the control itself.
        //
        // Scoped to this file's own fixture row for the reason the alt-text
        // assertion above gives: tasks.spec.ts uploads to the same board from
        // another worker, and a worker restart re-runs this group's beforeAll.
        const row = page
          .locator('.attachment-review-row', { hasText: A11Y_ATTACHMENT_FILE })
          .first();
        const rowId = await row.getAttribute('id');
        // "attachment-row-<id>" — attachment_review.cpp builds every control
        // in the row from that same <id>.
        const attachmentId = (rowId ?? '').replace('attachment-row-', '');
        expect(attachmentId).not.toBe('');

        await clickSettled(page, `#attachment-remove-${attachmentId}`);

        // Direct evidence the question really opened, NOT an inference from
        // "axe found nothing" — a scan that reached a row whose popup failed
        // to open would be just as green as this one. With JavaScript it is
        // the screen's confirmation popup.
        const confirm = page.locator('#attachment-review-confirm');
        await expect(confirm).toBeVisible();
        await expect(page.locator('#attachment-review-confirm-title')).toHaveText('Remove this file?');
        await expect(page.locator(`#attachment-remove-warning-${attachmentId}`)).toBeVisible();
        await expect(page.locator(`#attachment-remove-confirm-${attachmentId}-action`)).toBeVisible();
        await expect(page.locator(`#attachment-remove-confirm-${attachmentId}-safe`)).toBeFocused();
        // The reason field and its label, which is what carries the
        // "everyone on the board reads this, permanently" copy — an input
        // with no associated label is precisely what this second scan exists
        // to be able to catch.
        const reason = page.locator(`#attachment-remove-reason-${attachmentId}`);
        await expect(reason).toBeVisible();
        await expect(
          page.locator(`label[for="attachment-remove-reason-${attachmentId}"]`),
        ).toContainText('every member of the task board can read this');

        await scan('with the Remove question open');

        // Left as found, so nothing this scan did can affect another test:
        // Cancel closes the question without touching the row or the file,
        // and focus is back on Remove.
        await clickSettled(page, `#attachment-remove-confirm-${attachmentId}-safe`);
        await expect(confirm).toBeHidden();
        await expect(page.locator(`#attachment-remove-${attachmentId}`)).toBeFocused();

        // THE THIRD STATE: the task's name opens it in the quick look, over
        // this page, with the task's editor in it.
        await clickSettled(page, `#attachment-task-${attachmentId}`);
        const look = page.locator('#attachments-task-dialog');
        await expect(look).toBeVisible();
        await expect(look.locator('.task-editor')).toBeVisible();
        await expect(look.locator('#attachments-task-dialog-title')).toHaveText(A11Y_ATTACHMENT_TASK);
        await scan('with a task open in the quick look');
        await page.keyboard.press('Escape');
        await expect(look).toBeHidden();
        await expect(page.locator(`#attachment-task-${attachmentId}`)).toBeFocused();
      }

      await coach.close();
    });
  }
});

// ── Save in every editor knows when there is nothing to save ────────────────

// The same cycle for each editor kind: disabled and reading Save on a clean
// form, enabled once something is typed, "Saved ✓" and disabled straight after
// a save, and Save again after the next change. What is typed is the field's
// own value plus a trailing space, which every one of these saves trims, so
// the stored data never changes.
async function expectSaveCycle(page: Page, field: string, save: string) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  const button = page.locator(save);
  await expect(button).toBeDisabled();
  await expect(button).toHaveText('Save');
  const input = page.locator(field);
  const before = await input.inputValue();
  await input.pressSequentially(' ');
  await expect(button).toBeEnabled();
  await expect(button).toHaveText('Save');
  await clickSettled(page, button);
  await expect(button).toHaveText('Saved ✓');
  await expect(button).toBeDisabled();
  await expect(input).toHaveValue(before);
  await input.pressSequentially(' ');
  await expect(button).toBeEnabled();
  await expect(button).toHaveText('Save');
}

async function expectPickedImageEnablesSave(page: Page, choose: string, field: string, save: string) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  const button = page.locator(save);
  await expect(button).toBeDisabled();
  await clickSettled(page, choose);
  const dialog = page.locator('dialog#picker-dialog[open]');
  await expect(dialog).toBeVisible();
  await page.locator('#picker-search').fill('fixture.svg');
  await waitForDomQuiet(page);
  await clickSettled(page, dialog.locator('.picker-grid > li > button', { hasText: 'fixture.svg' }));
  await clickSettled(page, dialog.getByRole('button', { name: 'Use fixture.svg' }));
  await expect(dialog).toHaveCount(0);
  await expect(page.locator(field)).toHaveValue('fixture.svg');
  await expect(button).toBeEnabled();
  await expect(button).toHaveText('Save');
}

// Ends the shared coach's working copy on the editor `page` shows, so the
// seeded item is as it was for every other test.
async function discardMine(page: Page) {
  if (!(await page.locator('#discard-mine').isVisible())) return;
  await clickSettled(page, '#discard-mine');
  await clickSettled(page, '#discard-mine-confirm');
  await expect(page.locator('#discard-mine')).toBeHidden();
}

test.describe('Save buttons follow the form', () => {
  test.describe.configure({ mode: 'default', retries: 0 });

  // The robot editor's bar is the drafts frame's (page-drafts.spec.ts and
  // robot-drafts.spec.ts drive its saves). The drafted editors store as the
  // person goes (working-copy spec): each test here ends the shared coach's
  // copy, so the seeded robot keeps none.
  test('the robot editor stores typing as it goes, and typed back the copy ends', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await openSeededRobotEditor(page);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(page.locator('#save-draft')).toHaveText('Submit for review');
      await expect(page.locator('#discard-mine')).toBeHidden();
      await page.locator('#robot-season').pressSequentially('x');
      await expect(page.locator('#editor-bar-status')).toHaveText('Saving…');
      await expect(page.locator('#discard-mine')).toBeVisible({ timeout: 15_000 });
      await expect(page.locator('#editor-bar-status')).toHaveText('All changes saved');
      await page.locator('#robot-season').press('Backspace');
      await expect(page.locator('#discard-mine')).toBeHidden({ timeout: 15_000 });
    } finally {
      await discardMine(page);
      await context.close();
    }
  });

  // The hero's key is a placed image field, whose change the server hears
  // of: typed and left it is stored at once, typed back the copy ends.
  test("a robot's hero key typed and left is stored at once, and typed back the copy ends", async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await openSeededRobotEditor(page);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const key = page.locator('#robot-hero-asset-key');
      const loaded = await key.inputValue();
      await key.click();
      await key.press('End');
      await key.press('x');
      await key.press('Tab');
      await expect(page.locator('#discard-mine')).toBeVisible();
      await key.click();
      await key.press('End');
      await key.press('Backspace');
      await expect(key).toHaveValue(loaded);
      await key.press('Tab');
      await expect(page.locator('#discard-mine')).toBeHidden();
    } finally {
      await discardMine(page);
      await context.close();
    }
  });

  test('a refused robot Submit keeps the typing stored', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await openSeededRobotEditor(page);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#robot-name').fill('');
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#robot-editor-summary')).toContainText('The draft was not saved: the robot needs a name.');
      await expect(page.locator('#discard-mine')).toBeVisible();
      await expect(page.locator('#robot-name')).toHaveValue('');
      await expect(page.locator('#discard-draft')).toHaveCount(0);
    } finally {
      await discardMine(page);
      await context.close();
    }
  });

  test('with JavaScript off the robot Submit for review is enabled', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser, { javaScriptEnabled: false });
    try {
      await openSeededRobotEditor(page);
      await expect(page.locator('#save-draft')).toBeEnabled();
      await expect(page.locator('#save-draft')).toHaveText('Submit for review');
    } finally {
      await context.close();
    }
  });

  test('a picked robot hero is stored at once, with no typing', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await openSeededRobotEditor(page);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(page.locator('#discard-mine')).toBeHidden();
      await clickSettled(page, '#robot-hero-asset-key-choose');
      const dialog = page.locator('dialog#picker-dialog[open]');
      await expect(dialog).toBeVisible();
      await page.locator('#picker-search').fill('fixture.svg');
      await waitForDomQuiet(page);
      const tile = dialog.locator('.picker-grid > li > button', { hasText: 'fixture.svg' });
      await clickSettled(page, tile);
      await clickSettled(page, dialog.getByRole('button', { name: 'Use fixture.svg' }));
      // The hero's placement step: its words here (an image has none of its own),
      // then Done.
      if ((await page.locator('#placement-alt').inputValue()) === '') {
        await page.locator('#placement-alt').fill('Described where it is used');
      }
      await clickSettled(page, '#placement-done');
      await expect(dialog).toHaveCount(0);
      await expect(page.locator('#robot-hero-asset-key')).toHaveValue('fixture.svg');
      await expect(page.locator('#discard-mine')).toBeVisible();
    } finally {
      await discardMine(page);
      await context.close();
    }
  });

  // The sponsor editor's bar is the drafts frame's too (sponsor-drafts.spec.ts
  // drives its saves).
  test('the sponsor editor stores typing as it goes', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/sponsors');
      const href = await page.locator('main a[href*="/admin/sponsors/"]').first().getAttribute('href');
      expect(href, 'no sponsor to edit').toBeTruthy();
      await gotoSettled(page, new URL(href!, page.url()).pathname);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(page.locator('#save-draft')).toHaveText('Submit for review');
      await page.locator('#sponsor-name').pressSequentially('x');
      await expect(page.locator('#discard-mine')).toBeVisible({ timeout: 15_000 });
      await expect(page.locator('#editor-bar-status')).toHaveText('All changes saved');
    } finally {
      await discardMine(page);
      await context.close();
    }
  });

  test('a picked sponsor logo is stored at once, with no typing', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/sponsors');
      const href = await page.locator('main a[href*="/admin/sponsors/"]').first().getAttribute('href');
      expect(href, 'no sponsor to edit').toBeTruthy();
      await gotoSettled(page, new URL(href!, page.url()).pathname);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(page.locator('#discard-mine')).toBeHidden();
      await clickSettled(page, '#sponsor-logo-asset-key-choose');
      const dialog = page.locator('dialog#picker-dialog[open]');
      await expect(dialog).toBeVisible();
      await page.locator('#picker-search').fill('fixture.svg');
      await waitForDomQuiet(page);
      await clickSettled(page, dialog.locator('.picker-grid > li > button', { hasText: 'fixture.svg' }));
      await clickSettled(page, dialog.getByRole('button', { name: 'Use fixture.svg' }));
      // The logo's placement step: its words here (an image has none of its own),
      // then Done.
      if ((await page.locator('#placement-alt').inputValue()) === '') {
        await page.locator('#placement-alt').fill('Described where it is used');
      }
      await clickSettled(page, '#placement-done');
      await expect(dialog).toHaveCount(0);
      await expect(page.locator('#sponsor-logo-asset-key')).toHaveValue('fixture.svg');
      await expect(page.locator('#discard-mine')).toBeVisible();
    } finally {
      await discardMine(page);
      await context.close();
    }
  });

  test('a picked image enables a coach\'s Save with no typing', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await openPerson(page, 'staff', 'Fixture Coach');
      await expectPickedImageEnablesSave(page, '#staff-asset-0-choose', '#staff-asset-0', '#staff-save-0');
    } finally {
      await context.close();
    }
  });

  // A change undone is no change, for an image key too: typed, left (its
  // change reaches the server) and typed back, the row has nothing to save.
  test('a staff photo key typed back is no change: Save is disabled again', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await openPerson(page, 'staff', 'Fixture Coach');
      const field = page.locator('#staff-asset-0');
      const save = page.locator('#staff-save-0');
      const loaded = await field.inputValue();
      await expect(save).toBeDisabled();
      await field.click();
      await field.press('End');
      await field.press('x');
      await field.press('Tab');
      await waitForDomQuiet(page);
      await expect(save).toBeEnabled();
      await field.click();
      await field.press('End');
      await field.press('Backspace');
      await expect(field).toHaveValue(loaded);
      await field.press('Tab');
      await waitForDomQuiet(page);
      await expect(save).toBeDisabled();
      await expect(save).toHaveText('Save');
    } finally {
      await context.close();
    }
  });

  // A pick is a change the server marks, whatever the field then holds: the
  // picked key typed back to what it was still leaves the row to save.
  test('a picked staff photo typed back stays a change: Save stays enabled', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await openPerson(page, 'staff', 'Fixture Coach');
      const field = page.locator('#staff-asset-0');
      const save = page.locator('#staff-save-0');
      const loaded = await field.inputValue();
      expect(loaded).not.toBe('fixture.svg');
      await expectPickedImageEnablesSave(page, '#staff-asset-0-choose', '#staff-asset-0', '#staff-save-0');
      await field.fill(loaded);
      await field.press('Tab');
      await waitForDomQuiet(page);
      await expect(field).toHaveValue(loaded);
      await expect(save).toBeEnabled();
      await expect(save).toHaveText('Save');
    } finally {
      await context.close();
    }
  });

  // The same rule for an alumnus's picker, which marks the form too.
  test('a picked alumni photo typed back stays a change: Save stays enabled', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await openPerson(page, 'alumni', 'Fixture Graduate');
      const field = page.locator('#alumni-asset-0');
      const save = page.locator('#alumni-save-0');
      const loaded = await field.inputValue();
      expect(loaded).not.toBe('fixture.svg');
      await expectPickedImageEnablesSave(page, '#alumni-asset-0-choose', '#alumni-asset-0', '#alumni-save-0');
      await field.fill(loaded);
      await field.press('Tab');
      await waitForDomQuiet(page);
      await expect(field).toHaveValue(loaded);
      await expect(save).toBeEnabled();
    } finally {
      await context.close();
    }
  });

  test('the event editor stores typing as it goes, and Submit for review ends the copy', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await createEvent(page, 'E2E Save Button Event');
      await gotoSettled(page, new URL(page.url()).pathname);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const save = page.locator('#save-draft');
      await expect(save).toHaveText('Submit for review');
      await page.locator('#event-title').pressSequentially(' x');
      await expect(page.locator('#discard-mine')).toBeVisible({ timeout: 15_000 });
      await expect(page.locator('#editor-bar-status')).toHaveText('All changes saved');
      await clickSettled(page, save);
      await expectToast(page, 'Submitted for review.');
      await expect(page.locator('#discard-mine')).toBeHidden();
      await clickSettled(page, '#delete-event');
      await clickSettled(page, '#delete-event-confirm');
      await page.waitForURL(/\/admin\/events(\?|$)/);
    } finally {
      await context.close();
    }
  });

  test("a person's Save follows their form in the popup", async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await openPerson(page, 'staff', 'Fixture Coach');
      await expectSaveCycle(page, '#staff-role-0', '#staff-save-0');
      // One person's form at a time: no other Save is on the page.
      await expect(page.locator('button[id^="staff-save-"]')).toHaveCount(1);
    } finally {
      await context.close();
    }
  });

  test('a media image has no Save: an image has no words of its own', async ({ browser }) => {
    const { context, page } = await coachBrowser(browser);
    const key = 'e2e-save-button';
    try {
      await uploadImage(page, key);
      await openImagePopup(page, key);
      await expect(page.locator('#media-image-file')).toHaveText(`img/${key}.png`);
      await expect(page.locator('dialog#media-image-dialog').getByRole('button', { name: 'Save' })).toHaveCount(0);
      await expect(page.locator('dialog#media-image-dialog input[id$="-alt"]')).toHaveCount(0);
    } finally {
      try {
        await removeUnusedImage(page, key);
      } finally {
        await context.close();
      }
    }
  });
});

// ── The task attachments page: Remove asks in a popup, a task opens in the quick look ──

test.describe('the task attachments page', () => {
  // A task and a file of this test's own, on the shared board.
  async function taskWithFile(page: Page, title: string, file: string): Promise<{ path: string; id: string }> {
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    await submitForm(page, [['#task-title', title]], '#task-create-open');
    await waitForDomQuiet(page);
    await expect(page.locator('.task-editor')).toBeVisible();
    const path = new URL(page.url()).pathname;
    await gotoSettled(page, path);
    await waitForDomQuiet(page);
    await page
      .locator('.attachment-form input[type="file"]')
      .setInputFiles({ name: file, mimeType: 'text/plain', buffer: Buffer.from('Attachments page fixture.', 'utf8') });
    await clickSettled(page, '#attachment-submit');
    await expect(page.locator('.attachment', { hasText: file })).toBeVisible({ timeout: 20_000 });
    await gotoSettled(page, '/admin/media/tasks');
    const row = page.locator('.attachment-review-row', { hasText: file }).first();
    const id = ((await row.getAttribute('id')) ?? '').replace('attachment-row-', '');
    expect(id).not.toBe('');
    return { path, id };
  }

  test('a live task opens in the quick look; Remove asks in a popup; an archived task is its page', async ({
    browser,
  }) => {
    const { context, page } = await coachBrowser(browser);
    const stamp = Date.now();
    const title = `E2E Attachments Quick Look ${stamp}`;
    const file = `e2e-attachments-quick-look-${stamp}.txt`;
    try {
      const { path, id } = await taskWithFile(page, title, file);
      const taskId = path.split('/').pop()!;
      await waitForDomQuiet(page);

      // The name is still the task page's link, for a new tab and no
      // JavaScript; a plain click opens the quick look over this page.
      const name = page.locator(`#attachment-task-${id}`);
      await expect(name).toHaveAttribute('href', new RegExp(`(^|/)tasks/${taskId}$`));
      await clickSettled(page, name);
      const look = page.locator('#attachments-task-dialog');
      await expect(look).toBeVisible();
      await expect(look.locator('.task-editor')).toBeVisible();
      await expect(page).toHaveURL(/\/admin\/media\/tasks(\?[^#]*)?$/);

      // Inside it, Revert changes… asks over it: two dialogs open, "Keep
      // changes" focused, and keeping them leaves the quick look as it was.
      await look.locator('#task-editor-title').fill(`${title}, typed`);
      await look.locator('#task-editor-title').blur();
      await expect(look.locator('#task-revert')).toBeVisible();
      await clickSettled(page, look.locator('#task-revert'));
      await expect(page.locator('dialog[open]')).toHaveCount(2);
      await expect(page.locator('#attachment-review-confirm-title')).toHaveText('Revert your changes to Title?');
      await expect(page.locator('#task-revert-safe')).toBeFocused();
      await clickSettled(page, '#task-revert-action');
      await expect(page.locator('dialog[open]')).toHaveCount(1);
      await expect(look.locator('#task-editor-title')).toHaveValue(title);

      await page.keyboard.press('Escape');
      await expect(look).toBeHidden();
      await expect(name).toBeFocused();

      // Remove: the screen's popup, Cancel focused, and Cancel returns to it.
      await clickSettled(page, `#attachment-remove-${id}`);
      await expect(page.locator('#attachment-review-confirm')).toBeVisible();
      await expect(page.locator(`#attachment-remove-confirm-${id}-safe`)).toBeFocused();
      await clickSettled(page, `#attachment-remove-confirm-${id}-safe`);
      await expect(page.locator('#attachment-review-confirm')).toBeHidden();
      await expect(page.locator(`#attachment-remove-${id}`)).toBeFocused();

      // Archived, its name is only the task page's link.
      await gotoSettled(page, path);
      await archiveTask(page);
      await gotoSettled(page, '/admin/media/tasks');
      await waitForDomQuiet(page);
      await expect(page.locator(`#attachment-row-${id}`)).toContainText('Archived');
      await clickSettled(page, `#attachment-task-${id}`);
      await expect(page).toHaveURL(new RegExp(`/tasks/${taskId}(\\?[^#]*)?$`));
      await expect(page.locator('h1')).toHaveText(title);

      // Removed through the popup's own action.
      await gotoSettled(page, '/admin/media/tasks');
      await waitForDomQuiet(page);
      await clickSettled(page, `#attachment-remove-${id}`);
      await clickSettled(page, `#attachment-remove-confirm-${id}-action`);
      await expect(page.locator('#attachment-review-confirm')).toBeHidden();
      await expect(page.locator(`#attachment-row-${id}`)).toHaveCount(0);
      await expect(page.locator('#attachment-review-list-heading')).toBeFocused();
    } finally {
      await context.close();
    }
  });

  test('without JavaScript, Remove asks in the row, with the same ids', async ({ browser }) => {
    const scripted = await coachBrowser(browser);
    const stamp = Date.now();
    const file = `e2e-attachments-plain-${stamp}.txt`;
    let id = '';
    try {
      id = (await taskWithFile(scripted.page, `E2E Attachments Plain ${stamp}`, file)).id;
    } finally {
      await scripted.context.close();
    }
    const { context, page } = await coachBrowser(browser, { javaScriptEnabled: false });
    try {
      await gotoSettled(page, '/admin/media/tasks');
      await page.locator(`#attachment-remove-${id}`).click();
      const box = page.locator(`#attachment-remove-confirm-box-${id}`);
      await expect(box).toBeVisible();
      await expect(box).toContainText('Remove this file?');
      await expect(page.locator(`#attachment-remove-confirm-${id}-safe`)).toHaveText('Cancel');
      await page.locator(`#attachment-remove-confirm-${id}-safe`).click();
      await expect(box).toHaveCount(0);
      await page.locator(`#attachment-remove-${id}`).click();
      await page.locator(`#attachment-remove-confirm-${id}-action`).click();
      await expect(page.locator(`#attachment-row-${id}`)).toHaveCount(0);
    } finally {
      await context.close();
    }
  });
});

// Every ui::form_checkbox inside a .field draws its box beside its label, on
// the label's first line, and the box is a box, not a full-width input
// (test-drive feedback, spec section 3). The generic `.field input` rule had
// made a box inside a <label> (a WCheckBox given text) or inside a row of its
// own (the documents form's roles) 100% wide, its glyph centred above its
// own words.
//
// Screens with one (grep form_checkbox): a place's fields (page editor
// section images, a robot's hero, a sponsor's logo, /admin/media's gallery
// rows, /admin/media/people's photo rows, an album's no-JavaScript add, the
// picker's placement step), the event editor's All day / Has an end time /
// Ends on a later day, People's photo questions' boxes, and the
// documents form's roles. My account's task preferences, Board settings'
// permissions, /notifications' "Show read notifications" and the assignee
// picker's no-JavaScript list are not in a .field and have layouts of their
// own.

// Each visible checkbox inside a .field under `scope`: its box narrower than
// 2rem, and its vertical center within the first line of its label's words.
async function expectBesideLabels(scope: Locator, atLeast: number) {
  const found = await scope.evaluate((root) => {
    const out: { id: string; isSwitch: boolean; width: number; center: number; top: number; bottom: number }[] = [];
    for (const box of root.querySelectorAll<HTMLInputElement>('.field input[type="checkbox"]')) {
      const r = box.getBoundingClientRect();
      if (r.width === 0 && r.height === 0) continue;
      // The words: a <label for>, or the <label> it sits in (its <span>).
      const words =
        (box.id ? root.ownerDocument.querySelector<HTMLElement>(`label[for="${box.id}"]`) : null) ??
        box.closest('label')?.querySelector<HTMLElement>('span') ??
        null;
      if (words === null) continue;
      const range = root.ownerDocument.createRange();
      range.selectNodeContents(words);
      const first = range.getClientRects()[0] ?? words.getBoundingClientRect();
      out.push({
        id: box.id,
        isSwitch: box.getAttribute('role') === 'switch',
        width: r.width,
        center: r.top + r.height / 2,
        top: first.top,
        bottom: first.bottom,
      });
    }
    return out;
  });
  expect(found.length, 'checkboxes found').toBeGreaterThanOrEqual(atLeast);
  const rem = await scope.evaluate(() => parseFloat(getComputedStyle(document.documentElement).fontSize));
  for (const f of found) {
    // A switch (2.75rem) is wider than a box, never a full-width input.
    const limit = f.isSwitch ? 3 : 2;
    expect(f.width, `${f.id}: the box is narrower than ${limit}rem`).toBeLessThan(limit * rem);
    if (f.isSwitch) {
      expect(f.width, `${f.id}: the switch is drawn at its full width`).toBeGreaterThan(2.5 * rem);
    }
    expect(f.center, `${f.id}: the box is on its label's first line`).toBeGreaterThanOrEqual(f.top);
    expect(f.center, `${f.id}: the box is on its label's first line`).toBeLessThanOrEqual(f.bottom);
  }
}

test.describe('checkboxes beside their labels', () => {
  for (const width of [390, 1280]) {
    test.describe(`at ${width}px`, () => {
      test.use({ viewport: { width, height: 900 } });

      test("a page section image's place fields: Decorative only first, its box beside its label", async ({
        browser,
      }) => {
        const { context, page } = await coachBrowser(browser);
        try {
          await gotoSettled(page, '/admin/pages/ftc-1');
          await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
          const fields = page.locator('[id^="section-"][id$="-placement"]').first();
          await revealSection(page, fields);
          await expect(fields).toBeVisible();
          // No working copy left by an earlier run: the box starts unticked.
          await expect(page.locator('#discard-mine')).toBeHidden();
          await expectBesideLabels(fields, 1);

          // In order: the box, its hint, Alt text, its hint, then Credit.
          const ids = await fields.evaluate((el) =>
            [...el.querySelectorAll('[id]')].map((e) => e.id.replace(/^section-[^-]+-/, '')),
          );
          const order = ['decorative', 'decorative-hint', 'alt', 'alt-hint', 'credit'].map((id) => ids.indexOf(id));
          expect(order.every((i) => i >= 0)).toBe(true);
          expect([...order].sort((a, b) => a - b)).toEqual(order);
          const box = fields.getByRole('switch', { name: 'Decorative only' });
          // The visible hint, then the help button's text (ui::add_field_help).
          await expect(box).toHaveAccessibleDescription(/^Screen readers skip this image here\. Tick this when the image is only decoration/);

          // Ticked, Alt text and its hint go from under the box, which stays
          // where it was; Credit, outside that group, closes up under it.
          const credit = fields.locator('input[id$="-credit"]');
          // Measured from the top of the fields, since ticking scrolls.
          const offset = async (l: Locator) => (await l.boundingBox())!.y - (await fields.boundingBox())!.y;
          const boxBefore = await offset(box);
          const before = await offset(credit);
          await box.check();
          // The tick is stored as the coach's working copy: wait for it, so
          // the finally below ends it.
          await expect(page.locator('#discard-mine')).toBeVisible();
          await expect(fields.locator('input[id$="-alt"]')).toBeHidden();
          await expect(fields.locator('[id$="-alt-hint"]')).toBeHidden();
          await expect(credit).toBeVisible();
          expect(await offset(box)).toBe(boxBefore);
          expect(await offset(credit)).toBeLessThan(before);
          await expectBesideLabels(fields, 1);
        } finally {
          // Ticking stored a working copy: end it.
          if (await page.locator('#discard-mine').isVisible()) {
            await clickSettled(page, '#discard-mine');
            await clickSettled(page, '#discard-mine-confirm');
            await expect(page.locator('#discard-mine')).toBeHidden();
          }
          await context.close();
        }
      });

      test("the event editor's boxes sit beside their labels", async ({ browser }) => {
        const { context, page } = await coachBrowser(browser);
        try {
          // Its own event: the first one listed may be another worker's,
          // deleted between reading the list and opening it.
          await gotoSettled(page, '/admin/events');
          await clickSettled(page, '#new-event');
          await page.waitForURL(/\/admin\/events\/[^/?]+/);
          await gotoSettled(page, new URL(page.url()).pathname);
          await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
          await expect(page.locator('#event-editor-form')).toBeVisible();
          await expectBesideLabels(page.locator('#event-editor-form'), 2);
          await clickSettled(page, '#delete-event');
          await clickSettled(page, '#delete-event-confirm');
          await page.waitForURL(/\/admin\/events(\?|$)/);
        } finally {
          await context.close();
        }
      });

      test("People's photo boxes sit beside their labels", async ({ browser }) => {
        const { context, page } = await coachBrowser(browser);
        try {
          await gotoSettled(page, '/admin/media/people');
          await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
          // A coach with a photo: Decorative only on the form, and Also
          // delete their photo in the Delete question.
          const i = await openPerson(page, 'staff', 'Fixture Assistant');
          await expectBesideLabels(page.locator('dialog#person-dialog'), 1);
          await clickSettled(page, `#staff-delete-${i}`);
          await expectBesideLabels(page.locator('dialog#people-confirm[open]'), 1);
          await clickSettled(page, `#staff-delete-confirm-${i}-safe`);
        } finally {
          await context.close();
        }
      });

      test("the documents form's role boxes sit beside their labels", async ({ browser }) => {
        // A document of its own, under a suite heading, to open the edit form
        // over (its roles are the same five boxes the add form asks).
        const doc = seedDocument({
          heading: `E2E checkbox layout ${width}`,
          title: `E2E checkbox layout ${width}`,
          roles: ['coach'],
          bytes: pdfBytes(`checkbox-layout-${width}`),
        });
        const { context, page } = await coachBrowser(browser, { javaScriptEnabled: false });
        try {
          await gotoSettled(page, `/admin/documents/${doc.id}`);
          const form = page.locator('#documents-form');
          await expect(form).toBeVisible();
          await expectBesideLabels(form, 5);
        } finally {
          await context.close();
          removeSeededDocument(doc);
        }
      });
    });
  }
});

// ── Adding a coach or an alumnus (spec 2026-12-11-add-people-design.md) ─────

test.describe('adding people', () => {
  test.describe.configure({ mode: 'default', retries: 0 });

  // Deletes the person named `name` from their own page, answering the
  // question, and never their photo: the picked one is a fixture's.
  async function deletePerson(page: Page, kind: 'staff' | 'alumni', name: string) {
    await gotoSettled(page, '/admin/media/people');
    if ((await personCard(page, kind, name).count()) === 0) {
      return;
    }
    const i = await gotoPersonPage(page, kind, name);
    await clickSettled(page, `#${kind}-delete-${i}`);
    await expect(page.locator(`#${kind}-delete-confirm-${i}-action`)).toBeVisible();
    const photoBox = page.locator('#person-delete-photo');
    if ((await photoBox.count()) > 0 && (await photoBox.isChecked())) {
      await photoBox.uncheck();
    }
    await clickSettled(page, `#${kind}-delete-confirm-${i}-action`);
    await expect(page).toHaveURL(/\/admin\/media\/people(\?wtd=[^&]*)?$/);
    await expect(personCard(page, kind, name)).toHaveCount(0);
  }

  test('a coach added through the popup is on the Staff page once published', async ({ browser }) => {
    const name = 'E2E Added Coach';
    const photoKey = 'e2e-added-coach-photo';
    const { context: coach, page } = await coachBrowser(browser);
    const anonymous = await browser.newContext();
    try {
      await gotoSettled(page, '/admin/media/people');
      await expect(page.locator('html')).toHaveAttribute('data-scripted', /.*/);
      await clickSettled(page, '#staff-add');
      const dialog = page.locator('dialog#staff-add-dialog[open]');
      await expect(dialog).toBeVisible();
      await expect(page.locator('#staff-add-name')).toBeFocused();
      await page.locator('#staff-add-name').fill(name);
      await page.locator('#staff-add-role').fill('E2E role');

      // The picker opens over the popup, fills the field and closes alone.
      // Its own photo, uploaded here: borrowing a fixture's would make that
      // photo shared while this runs, which another test reads.
      await clickSettled(page, '#staff-add-asset-choose');
      const picker = page.locator('dialog#picker-dialog[open]');
      await expect(picker).toBeVisible();
      await clickSettled(page, '#picker-tab-add');
      await page.locator('#picker-upload-key').fill(photoKey);
      await picker.locator('input[type="file"]').setInputFiles({
        name: 'added-coach.png',
        mimeType: 'image/png',
        buffer: UPLOAD_FIXTURE_PNG,
      });
      await clickSettled(page, '#picker-upload-submit');
      await expect(picker).toHaveCount(0, { timeout: 20_000 });
      await expect(dialog).toBeVisible();
      await expect(page.locator('#staff-add-name')).toHaveValue(name);
      await expect(page.locator('#staff-add-asset')).toHaveValue(photoKey);

      // A listed photo is described, or the Add is refused in the popup.
      await clickSettled(page, '#staff-add-save');
      await expect(page.locator('#staff-add-summary')).toHaveText('Describe this image, or tick Decorative.');
      await expect(dialog).toBeVisible();
      await page.locator('#staff-add-photo-alt').fill(PERSON_PHOTO_WORDS);
      await clickSettled(page, '#staff-add-save');

      await expect(page.locator('dialog#staff-add-dialog')).not.toHaveAttribute('open', /.*/);
      await expectToast(page, `Added ${name}. They are not on the site until you publish them.`);
      // The new person's card takes the focus.
      const i = await personIndex(page, 'staff', name);
      await expect(page.locator(`#staff-card-${i}`)).toBeFocused();
      await expect(page.locator(`#staff-card-${i}-off`)).toHaveText('Not on site');

      const visitor = await anonymous.newPage();
      await gotoSettled(visitor, '/frc');
      await expect(visitor.locator('.staff-card').filter({ has: visitor.getByRole('heading', { name }) })).toHaveCount(0);

      await openPerson(page, 'staff', name);
      await expect(page.locator(`#staff-on-site-${i}`)).not.toBeChecked();
      await clickSettled(page, `#staff-on-site-${i}`);
      await expect(page.locator(`#staff-on-site-${i}`)).toBeChecked();
      await expect(page.locator(`#staff-card-${i}-off`)).toHaveCount(0);
      await gotoSettled(visitor, '/frc');
      const card = visitor.locator('.staff-card').filter({ has: visitor.getByRole('heading', { name }) });
      await expect(card).toHaveCount(1);
      await expect(card.locator('img')).toHaveAttribute('alt', PERSON_PHOTO_WORDS);
    } finally {
      try {
        await deletePerson(page, 'staff', name);
        await deleteListedImage(page, photoKey);
      } finally {
        await anonymous.close();
        await coach.close();
      }
    }
  });

  test('an alumnus added without JavaScript is listed in its place', async ({ browser }) => {
    const name = 'E2E Added Alumnus';
    const { context: coach, page } = await coachBrowser(browser, { javaScriptEnabled: false });
    try {
      await gotoSettled(page, '/admin/media/people');
      await clickSettled(page, '#alumni-add');
      await expect(page).toHaveURL(/\/admin\/media\/people\/alumni\/new$/);
      await expect(page.locator('main h1')).toHaveText('Add an alumnus');

      await clickSettled(page, '#alumni-add-save');
      await expect(page.locator('#people-editor-summary')).toHaveText('Not added: a name is required.');

      await page.locator('#alumni-add-name').fill(name);
      await page.locator('#alumni-add-year').fill('2010');
      await clickSettled(page, '#alumni-add-save');

      // Back in this session (navigate_now's 302), so the list can say what
      // was added: the address may carry Wt's session id.
      await expect(page).toHaveURL(/\/admin\/media\/people(\?wtd=[^&]*)?$/);
      await expect(page.locator('main h1')).toHaveText('Staff and alumni');
      await expectToast(page, `Added ${name}. They are not on the site until you publish them.`);
      // The last card of its year's group (a year no other spec uses; older
      // years, people-drag's 1990 and 1991, follow it), and focused.
      const cards = page.locator('#people-alumni-grid-2010 [id^="alumni-card-"]:not([id$="-off"])');
      await expect(cards.last()).toHaveAttribute('aria-label', `${name}, Class of 2010`);
      const i = await personIndex(page, 'alumni', name);
      await expect(page.locator(`#alumni-card-${i}`)).toBeFocused();
    } finally {
      await deletePerson(page, 'alumni', name);
      await coach.close();
    }
  });

  // Adds a person through the screen's Add popup, scripted; answers nothing.
  async function addPerson(page: Page, kind: 'staff' | 'alumni', name: string, year?: string) {
    await gotoSettled(page, '/admin/media/people');
    // The Add button exists only once Wt has upgraded the page (a
    // scripted_slot): before that `#<kind>-add` is a link to the add page,
    // which loads and upgrades in its turn and drops a name typed into it
    // first, so the Add is refused and says nothing. data-scripted is no
    // sign of the upgrade (nav.js sets it as the page loads).
    await expect(page.locator(`button#${kind}-add`)).toBeVisible();
    await clickSettled(page, `#${kind}-add`);
    await expect(page.locator(`#${kind}-add-name`)).toBeFocused();
    await page.locator(`#${kind}-add-name`).fill(name);
    if (year !== undefined) {
      await page.locator(`#${kind}-add-year`).fill(year);
    }
    await clickSettled(page, `#${kind}-add-save`);
    await expectToast(page, `Added ${name}. They are not on the site until you publish them.`);
  }

  test("a coach's card opens their popup: a role saved there reaches the Staff page, and Close returns to the card", async ({
    browser,
  }) => {
    const name = 'E2E Card Coach';
    const { context: coach, page } = await coachBrowser(browser);
    const anonymous = await browser.newContext();
    try {
      await addPerson(page, 'staff', name);
      const i = await openPerson(page, 'staff', name);
      await expect(page.locator('#person-dialog-title')).toHaveText(name);
      await expect(page.locator('#person-position')).toHaveText(/^Position (\d+) of \1 — last, after “.+”$/);
      await page.locator(`#staff-role-${i}`).fill('E2E card role');
      await clickSettled(page, `#staff-save-${i}`);
      await expectToast(page, 'Saved.');
      await expect(page.locator(`#staff-on-site-${i}`)).not.toBeChecked();
      await clickSettled(page, `#staff-on-site-${i}`);
      await expect(page.locator(`#staff-on-site-${i}`)).toBeChecked();
      await page.keyboard.press('Escape');
      await expect(page.locator('dialog#person-dialog[open]')).toHaveCount(0);
      await expect(page.locator(`#staff-card-${i}`)).toBeFocused();
      await expect(page.locator(`#staff-card-${i}-off`)).toHaveCount(0);

      const visitor = await anonymous.newPage();
      await gotoSettled(visitor, '/frc');
      const card = visitor.locator('.staff-card').filter({ has: visitor.getByRole('heading', { name }) });
      await expect(card).toContainText('E2E card role');
    } finally {
      try {
        await deletePerson(page, 'staff', name);
      } finally {
        await anonymous.close();
        await coach.close();
      }
    }
  });

  // The person form's last row: what is on the left (the "On the site" switch,
  // or Publish without JavaScript) and Save and Delete at the right edge.
  // The form-actions rule (spec 2026-12-17-forms-polish): "On the site" and
  // Delete, which loses something, at the far left of the row; Save, the act,
  // last at its right edge.
  async function expectOnSiteLeftButtonsRight(page: Page, left: Locator, i: number, shot: string, wide: boolean) {
    const row = (await page.locator('.person-actions').boundingBox())!;
    const leftBox = (await left.boundingBox())!;
    const save = (await page.locator(`#staff-save-${i}`).boundingBox())!;
    const remove = (await page.locator(`#staff-delete-${i}`).boundingBox())!;
    await left.scrollIntoViewIfNeeded();
    await page.screenshot({ path: `test-results/${shot}.png` });
    expect(Math.abs(leftBox.x - row.x)).toBeLessThanOrEqual(1);
    expect(Math.abs(save.x + save.width - (row.x + row.width))).toBeLessThanOrEqual(1);
    if (Math.abs(save.y - remove.y) <= 1) {
      // One line: Delete after On the site, a gap, then Save at the right.
      expect(remove.x).toBeGreaterThanOrEqual(leftBox.x + leftBox.width);
      expect(save.x - (remove.x + remove.width)).toBeGreaterThan(16);
    } else {
      // Wrapped (a phone): Save on the line below, still at the right.
      expect(wide, `${shot}: wrapped on a wide screen`).toBe(false);
      expect(save.y).toBeGreaterThan(remove.y);
    }
  }

  test('a person\'s "On the site" and Delete are at the left of the buttons\' row, Save at its right, with and without scripts', async ({
    browser,
  }) => {
    const name = 'E2E Layout Coach';
    const { context: coach, page } = await coachBrowser(browser);
    const plain = await coachBrowser(browser, { javaScriptEnabled: false });
    try {
      await addPerson(page, 'staff', name);
      for (const width of [1280, 390]) {
        await page.setViewportSize({ width, height: 900 });
        await gotoSettled(page, '/admin/media/people');
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        const i = await openPerson(page, 'staff', name);
        const onSite = page.locator(`.person-actions .switch-row:has(#staff-on-site-${i})`);
        await expectOnSiteLeftButtonsRight(page, onSite, i, `person-actions-popup-${width}`, width > 390);
        await page.keyboard.press('Escape');
        await expect(page.locator('dialog#person-dialog[open]')).toHaveCount(0);

        await plain.page.setViewportSize({ width, height: 900 });
        const n = await gotoPersonPage(plain.page, 'staff', name);
        await expectOnSiteLeftButtonsRight(
          plain.page,
          plain.page.locator(`#staff-publish-${n}`),
          n,
          `person-actions-page-${width}`,
          width > 390,
        );
      }
    } finally {
      try {
        await deletePerson(page, 'staff', name);
      } finally {
        await plain.context.close();
        await coach.close();
      }
    }
  });

  test("an alumnus's year changed in the popup moves their card to that year's group", async ({ browser }) => {
    const name = 'E2E Moving Alumnus';
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await addPerson(page, 'alumni', name, '2011');
      await expect(page.locator('#people-alumni-grid-2011').getByRole('button', { name: `${name}, Class of 2011` })).toBeVisible();
      const i = await openPerson(page, 'alumni', name);
      await page.locator(`#alumni-year-${i}`).fill('2012');
      await clickSettled(page, `#alumni-save-${i}`);
      await expectToast(page, 'Saved.');
      await page.keyboard.press('Escape');
      await expect(page.locator('dialog#person-dialog[open]')).toHaveCount(0);
      await expect(page.locator('#people-alumni-year-2012')).toHaveText('Class of 2012');
      await expect(page.locator('#people-alumni-grid-2012').getByRole('button', { name: `${name}, Class of 2012` })).toBeVisible();
      await expect(page.locator('#people-alumni-grid-2011')).toHaveCount(0);
    } finally {
      try {
        await deletePerson(page, 'alumni', name);
      } finally {
        await coach.close();
      }
    }
  });

  test("a long name is cut on its card, whole in the tooltip, and the card keeps its size", async ({ browser }) => {
    const name = 'E2E Coach With A Very Long Name That Will Not Fit On One Card';
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await addPerson(page, 'staff', name);
      const i = await personIndex(page, 'staff', name);
      const card = page.locator(`#staff-card-${i}`);
      const words = card.locator('.person-card-name');
      expect(await words.evaluate((el) => el.scrollWidth > el.clientWidth)).toBe(true);
      const first = page.locator('#staff-card-0');
      const [mine, theirs] = await Promise.all([card.boundingBox(), first.boundingBox()]);
      expect(Math.round(mine!.width)).toBe(Math.round(theirs!.width));
      expect(Math.round(mine!.height)).toBe(Math.round(theirs!.height));
      await card.focus();
      const tip = page.locator(`li.person-card-slot:has(#staff-card-${i}) > .icon-tooltip`);
      await expect(tip).toBeVisible();
      await expect(tip).toHaveText(name);
      await page.keyboard.press('Escape');
      await expect(tip).toBeHidden();
      await expect(card).toBeFocused();
    } finally {
      try {
        await deletePerson(page, 'staff', name);
      } finally {
        await coach.close();
      }
    }
  });

  test('a person page without JavaScript: Move earlier, Save, and Delete asked in place', async ({ browser }) => {
    const name = 'E2E Page Coach';
    const { context: coach, page } = await coachBrowser(browser, { javaScriptEnabled: false });
    try {
      await gotoSettled(page, '/admin/media/people/staff/new');
      await page.locator('#staff-add-name').fill(name);
      await page.locator('#staff-add-role').fill('E2E page role');
      await clickSettled(page, '#staff-add-save');
      await expectToast(page, `Added ${name}. They are not on the site until you publish them.`);

      const i = await gotoPersonPage(page, 'staff', name);
      await expect(page.locator('#person-heading')).toHaveText(name);
      await expect(page.locator('#person-back')).toHaveText('Back to people');
      // Added last: the last coach.
      const position = page.locator('#person-position');
      await expect(position).toHaveText(/^Position (\d+) of \1 — last, after “.+”$/);
      const before = /^Position (\d+)/.exec((await position.textContent()) ?? '')![1];

      await clickSettled(page, '#person-earlier');
      await expectToast(page, `Position ${Number(before) - 1} of ${before}.`);
      await expect(position).toHaveText(new RegExp(`^Position ${Number(before) - 1} of ${before} — after “.+”, before “.+”$`));
      await expect(page.locator('#person-earlier')).toBeFocused();

      await page.locator(`#staff-role-${i}`).fill('E2E changed role');
      await clickSettled(page, `#staff-save-${i}`);
      await expectToast(page, 'Saved.');
      await expect(page.locator(`#staff-role-${i}`)).toHaveValue('E2E changed role');

      await clickSettled(page, `#staff-delete-${i}`);
      // In place, in the person's form, as a row's was.
      const question = page.locator(`#staff-form-${i} .inline-confirmation`);
      await expect(question).toBeVisible();
      await expect(question).toContainText(`Delete ${name}?`);
      await clickSettled(page, `#staff-delete-confirm-${i}-action`);
      await expect(page).toHaveURL(/\/admin\/media\/people(\?wtd=[^&]*)?$/);
      await expectToast(page, 'Removed. Their details are gone from the site and from every backup.');
      await expect(page.locator('#people-staff-heading')).toBeFocused();
    } finally {
      await deletePerson(page, 'staff', name);
      await coach.close();
    }
  });

  // A Delete in the popup that keeps the photo says so in the summary's note,
  // which toast.js empties a moment and writes again (ntrToast.note). The
  // focus never lands on it empty: a screen reader would land on nothing.
  test('a popup Delete that keeps the photo never puts the focus on an empty note', async ({ browser }) => {
    const leaving = 'E2E Note Leaving Coach';
    const sharing = 'E2E Note Sharing Coach';
    const key = 'e2e-note-kept-photo';
    const { context: coach, page } = await coachBrowser(browser);
    const { context: other, page: otherPage } = await coachBrowser(browser);
    try {
      await uploadImage(page, key);
      await addPerson(page, 'staff', leaving);
      await addPerson(page, 'staff', sharing);
      const l = await gotoPersonPage(page, 'staff', leaving);
      await typePhotoKey(page, `#staff-asset-${l}`, key, `#staff-photo-${l}-alt`);
      await saveForm(page, [[`#staff-asset-${l}`, key], [`#staff-photo-${l}-alt`, PERSON_PHOTO_WORDS]], `#staff-save-${l}`);

      // Asked with the photo's box ticked: the photo is theirs alone.
      await gotoSettled(page, '/admin/media/people');
      const i = await openPerson(page, 'staff', leaving);
      await clickSettled(page, `#staff-delete-${i}`);
      const question = page.locator('dialog#people-confirm[open]');
      await expect(question.locator('#person-delete-photo')).toBeChecked();

      // Meanwhile another coach gives the same photo to someone else.
      const s = await gotoPersonPage(otherPage, 'staff', sharing);
      await typePhotoKey(otherPage, `#staff-asset-${s}`, key, `#staff-photo-${s}-alt`);
      await saveForm(
        otherPage,
        [[`#staff-asset-${s}`, key], [`#staff-photo-${s}-alt`, PERSON_PHOTO_WORDS]],
        `#staff-save-${s}`,
      );

      // Every element the focus lands on, with its words at that moment.
      await page.evaluate(() => {
        const seen: { id: string; text: string }[] = [];
        (window as unknown as { focusSeen: typeof seen }).focusSeen = seen;
        document.addEventListener('focusin', (e) => {
          const t = e.target as HTMLElement;
          seen.push({ id: t.id, text: (t.textContent ?? '').trim() });
        });
      });
      await clickSettled(page, `#staff-delete-confirm-${i}-action`);
      await expect(page.locator('dialog#person-dialog[open]')).toHaveCount(0);
      await expect(page.locator('#people-editor-summary-note')).toHaveText(
        'Their photo is now also used elsewhere, so it was kept.',
      );
      await expect(page.locator('#people-staff-heading')).toBeFocused();
      const seen = await page.evaluate(
        () => (window as unknown as { focusSeen: { id: string; text: string }[] }).focusSeen,
      );
      expect(seen.length).toBeGreaterThan(0);
      for (const f of seen) {
        expect(f.text, `the focus landed on #${f.id} while it held no words`).not.toBe('');
      }
    } finally {
      try {
        await deletePerson(page, 'staff', leaving);
        await deletePerson(page, 'staff', sharing);
        await removeUnusedImage(page, key);
      } finally {
        await other.close();
        await coach.close();
      }
    }
  });
});

test.describe('Used in lands on the spot', () => {
  // The seeded content marks only pages' own fields (a meta description), so
  // the landing checked here is Page details; a section's is the same script
  // and anchor, covered by the unit tests and the Used in test below.
  test("a Needs input Edit on a page's fields lands on Page details, highlighted", async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await page.setViewportSize({ width: 1280, height: 600 });
      await gotoSettled(page, '/admin/worklists/needs-input');
      const edit = page.locator('#dashboard-needs-input a[href$="#page-details"]').first();
      await expect(edit).toBeVisible();
      await Promise.all([page.waitForURL(/#page-details$/), edit.click()]);
      await expect(page.locator('#page-details')).toHaveClass(/use-highlight/, { timeout: 10_000 });
    } finally {
      await coach.close();
    }
  });

  test("a Missing descriptions Edit lands on the place", async ({ browser }) => {
    const name = 'E2E undescribed landing robot';
    const id = plantUndescribedRobot(name, 'e2e-undescribed-landing', 'robot.robbie-2014.hero');
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await gotoSettled(page, '/admin/worklists/descriptions');
      const row = page.locator('#dashboard-descriptions > ul > li').filter({ hasText: `Robot: ${name} (2030)` });
      await Promise.all([page.waitForURL(/#robot-hero-image$/), row.getByRole('link', { name: /^Edit / }).click()]);
      await expect(page.locator('#robot-hero-image')).toHaveClass(/use-highlight/, { timeout: 10_000 });
    } finally {
      removeRobotRow(id);
      await coach.close();
    }
  });

  test('a Used in link opens the editor scrolled to the section, highlighted, then not', async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    try {
      await page.setViewportSize({ width: 1280, height: 600 });
      // The FRC page's first section shows frc.about.photo, below the
      // editor's page fields.
      const key = 'frc.about.photo';
      await gotoSettled(page, `/admin/media/find/${key}`);
      await clickSettled(page, page.locator(`#media-tile-${assetIdPart(key)}`));
      await expect(page.locator('dialog#media-image-dialog[open]')).toBeVisible();
      const link = page.locator('#media-image-uses > li a').filter({ hasText: 'Page: ' }).first();
      const href = (await link.getAttribute('href')) ?? '';
      const anchor = /#(section-\d+)$/.exec(href)?.[1];
      expect(anchor, `the link names its section: ${href}`).toBeTruthy();

      const [editor] = await Promise.all([page.context().waitForEvent('page'), link.click()]);
      await editor.setViewportSize({ width: 1280, height: 600 });
      const errors: string[] = [];
      editor.on('pageerror', (e) => errors.push(e.message));
      const target = editor.locator(`#${anchor}`);
      await expect(target).toHaveClass(/use-highlight/, { timeout: 10_000 });
      await editor.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect
        .poll(async () => (await target.boundingBox())?.y ?? -1, { message: 'the section is at the top of the view' })
        .toBeLessThan(100);
      expect((await target.boundingBox())!.y).toBeGreaterThanOrEqual(0);
      expect(await editor.evaluate(() => window.scrollY)).toBeGreaterThan(0);
      // The focus is not moved.
      expect(await editor.evaluate(() => document.activeElement === document.body)).toBe(true);
      await expect(target).not.toHaveClass(/use-highlight/, { timeout: 5_000 });
      expect(errors).toEqual([]);
      const address = editor.url();
      await editor.close();

      // The highlight in both palettes, wide and narrow, held still (reduced
      // motion: shown for 2 s, no fade) so the picture shows it.
      for (const colorScheme of ['light', 'dark'] as const) {
        for (const width of [1280, 390]) {
          const look = await coach.newPage();
          await look.emulateMedia({ colorScheme, reducedMotion: 'reduce' });
          await look.setViewportSize({ width, height: 700 });
          await look.goto(address);
          const spot = look.locator(`#${anchor}`);
          await expect(spot).toHaveClass(/use-highlight/, { timeout: 10_000 });
          const outline = await spot.evaluate((el) => {
            const style = getComputedStyle(el);
            return { width: style.outlineWidth, style: style.outlineStyle, color: style.outlineColor };
          });
          expect(outline.style).toBe('solid');
          expect(outline.width).toBe('3px');
          await look.screenshot({ path: test.info().outputPath(`used-in-landing-${colorScheme}-${width}.png`) });
          // Under reduced motion it goes after 2 s, unfaded.
          await expect(spot).not.toHaveClass(/use-highlight/, { timeout: 5_000 });
          await look.close();
        }
      }
    } finally {
      await coach.close();
    }
  });

  test('an anchor naming nothing opens the editor at its top', async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    try {
      const errors: string[] = [];
      page.on('pageerror', (e) => errors.push(e.message));
      await page.setViewportSize({ width: 1280, height: 600 });
      await gotoSettled(page, '/admin/pages/frc#section-999999');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.waitForTimeout(1_000);
      await expect(page.locator('.use-highlight')).toHaveCount(0);
      expect(await page.evaluate(() => window.scrollY)).toBe(0);
      expect(errors).toEqual([]);
    } finally {
      await coach.close();
    }
  });
});
