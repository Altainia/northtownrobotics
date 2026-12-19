import { test, expect, type Browser, type CDPSession, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import * as path from 'node:path';

import {
  a11yAdminClaimLinkFile,
  a11yAdminCredentials,
  a11yAdminStateFile,
  a11yCoachCredentials,
  a11yCoachStateFile,
  a11yParentCredentials,
  a11yParentStateFile,
  mediaDir,
  serverStderrLog,
} from '../playwright.config';
import { expectScheme, scanPage } from '../axe-scan';
import { claimAccount } from '../claim-flow';
import { useGoogleIdentity } from '../fake-google';
import { ALUMNUS_WITH_SHARED_PHOTO, GALLERY_PAGE, STAFF_WITH_PHOTO } from '../global-setup';
import { removeUnusedImage } from '../media-cleanup';
import { gotoPersonPage, openPerson } from '../people';
import { pdfBytes, removeSeededDocument, seedDocument, type SeededDocument } from '../document-fixtures';
import {
  allowWorkingCopyStores,
  attributePageDraftTo,
  corruptUnsavedCopiesOf,
  plantUndescribedRobot,
  refuseWorkingCopyStores,
  removeRobotRow,
  storedUsesOfKey,
  trayCard,
  trayPhotosOf,
} from '../draft-fixtures';
import { openSeededRobotEditor } from '../robot-editor';
import { addAssignee, archiveTask, openNewTaskPopup, openTaskMenu } from '../task-board';
import { E2E_SENDER_DOMAIN, deleteContactMessages, messageLinkName, submitContactMessage } from '../contact-fixtures';
import {
  clickSettled,
  gotoSettled,
  holdLiveTicks,
  markUnscripted,
  setForm,
  submitForm,
  waitForDomQuiet,
} from '../wt-helpers';
import { openSection, revealSection, sectionIds } from '../sections';
import { expectToast, expectToastContaining, holdToasts, raiseToast } from '../toasts';
import {
  ACCOUNT_CONFIRM,
  ACCOUNT_DIALOG,
  accountId,
  accountRow,
  allowAttendanceEditing,
  createAccount,
  deleteAccountIfPresent,
  manageStatus,
  openManagePage,
  openManagePopup,
  setAttendanceNumber,
} from '../accounts';
import { openRegisterTerminal, registerTerminalInPopup } from '../terminals';
import {
  addExtraCredit,
  addMeeting,
  assignStudent,
  deleteScheduleIfPresent,
  newSchedule,
  openScheduleFold,
} from '../schedules';

// THE STATE SWEEP — the companion to a11y.spec.ts's route sweep, and the
// answer to a gap that shipped five times.
//
// a11y.spec.ts scans PATHS: goto, analyze, once per published route. Five
// separate controls have now been missed identically by that shape, every one
// of them caught by a human reviewer and never by the gate. All five are
// written up in docs/known-issues.md; the shape they share is one sentence:
//
//   a control that renders on a route the sweep DOES visit, in a state the
//   sweep never puts the page into.
//
// Axe reports nothing whatever about an element that is not on the page. A
// green scan of /members with the reset form unrendered and a green scan of
// the reset form itself are the same green, and nothing in the output tells
// them apart. Two of the five were hidden by CONFIGURATION (mail unconfigured,
// now fixed for the whole suite by playwright.config.ts's webServer `env`);
// three were hidden by STATE — a button nobody pressed.
//
// So this file sweeps named STATES. Each entry says which session it needs,
// how to reach the state, and what must be ON SCREEN before the scan is
// allowed to mean anything. The presence assertions are not decoration and not
// redundant with the scan: without them a setup that silently failed to reach
// the state would report exactly the same green as one that reached it.
//
// ── ADDING A STATE ──────────────────────────────────────────────────────
//
// Add an entry to `states` below. That is the whole procedure. If you have
// built a control that only appears after a click, a toggle, a mint, an
// upload, or a configuration flag, it belongs here — not in a spec file of its
// own, and NOT covered by the fact that the route it lives on is already in
// the route sweep, because that is precisely the reasoning that failed five
// times.
//
// A state that cannot be reached by driving the UI at all — the orphan report
// below, which exists precisely because nothing in the application creates an
// orphan — may plant a fixture on the server in reach(), and must then undo it
// in cleanup(). Every spec file in this suite shares ONE server, so a fixture
// left planted is a change to what every other file sees.
//
// Every click goes through clickSettled. Wt rebuilds the DOM in pieces at
// moments the test does not control and a click issued into a half-applied
// rebuild is lost rather than rejected — see wt-helpers.ts's header — and this
// file runs with retries: 0, so a lost click is a hard failure, not a retry.

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;

// The board card this file creates, opens, and comments on, and the two
// comments on it. The admin's is what makes the coach's notification panel
// non-empty: unread_for excludes a viewer's own actions, so a thread the coach
// alone wrote would leave that panel showing its empty-state sentence.
const FIXTURE_TASK = 'A11y state fixture';
const COACH_COMMENT = 'Checked the mount points.';
const ADMIN_COMMENT = 'Looks right to me.';
// A dated task the coach creates, assigned to the admin, and the window of
// the timeline it is drawn in: a year no other spec dates a task in, so
// nothing else on the shared board lands in it.
const TIMELINE_TASK = 'A11y timeline fixture';
const TIMELINE_WINDOW = '/tasks/timeline/from/2032-03-01';
// A student account the fixture creates, so the admin-only number field has a
// row to render on.
const A11Y_STUDENT = 'e2e-a11y-student';
// The student a review draft is credited to: holds the drafting grant, because
// Send back is offered only to an author who can still draft. Its own account,
// so the Manage states that look at A11Y_STUDENT's grants never change it.
const A11Y_REVIEW_AUTHOR = 'e2e-a11y-review-author';
// The password the bell state's student claims their account with.
const A11Y_BELL_STUDENT_PASSWORD = 'northtown-a11y-bell-student';

// Which signed-in session a state needs. 'signed out' is a state in its own
// right here, not the absence of one: the reset form renders ONLY when nobody
// is signed in, so it is unreachable from any of the sessions below.
//
// 'admin' is for the few controls only an admin is shown (the attendance-editor
// grant on /members): a coach session would scan a page without them.
//
// 'parent' is /documents as a parent sees it: no task board, no Site admin,
// only the documents a parent's role may open.
type Session = 'signed out' | 'coach' | 'admin' | 'parent';

// Which LANE a state runs in. The sweep is over five hundred scans and takes
// about three quarters of an hour run one after another, which made it the
// whole suite's critical path; so each lane is one worker's queue, run in
// order, and the lanes run side by side (the sweep's describe below).
//
// The rule for choosing one: two states that touch the same mutable thing
// share a lane, because two lanes run AT THE SAME TIME. "The same thing" is
// anything the states below write, plant or read the exact state of: the
// coach's working copy of one item (ftc-1, the Media page, the gallery page,
// the seeded robot, King Scott, Gene Haas), the coach's tray (uploadTrayPhoto
// counts it), whether fixture.svg is unused (a key typed into a working copy
// puts it in use), the fixture task's unread notifications (viewing the task
// reads them), the coach's own settings, the planted orphan and unlisted
// files. A new state goes in the lane of the states it shares those with,
// which is usually the lane of the states beside it in this file; one that
// shares nothing may go in any lane, the shortest preferably.
//
//   accounts    /admin/accounts and its Manage popup, A11Y_STUDENT's grants
//   attendance  the terminals and attendance screens (their own students)
//   members     My account, the claim and verify pages, Google sign-in, the
//               public gallery and /resources
//   tasks       the board, the task page, the timeline, Board settings, the
//               bell and /notifications, the coach's task preferences, the
//               task attachments page
//   drafts      ftc-1's and the gallery page's editor, King Scott, Gene Haas,
//               the a11y events, the coach's tray
//   media       the worklists, the review popups, the picker on the seeded
//               robot, /admin/media, the Media page's album, fixture.svg
//   people      /admin/media/people and the staff section
//   site        the theme switch, the inbox and mail icon, documents, the
//               Pages and Sponsors drags, toasts
//
// Listed longest first (by measured time), because Playwright hands out the
// queues in this order. A lane exists only by being in this list, so no state
// can name one that never runs.
const LANES = ['drafts', 'members', 'tasks', 'attendance', 'media', 'accounts', 'site', 'people'] as const;
type Lane = (typeof LANES)[number];

// The document "documents page, with documents" seeds, per scheme, for its
// cleanup().
const seededDocuments = new Map<string, SeededDocument>();

// The documents admin states each seed a heading and a document of their own,
// per state and scheme, and remove them in cleanup().
const adminDocuments = new Map<string, SeededDocument>();

// `highlighted`: highlighted now, and ticked for no role, so the highlight
// counts for nobody's bell or Documents link (document-highlights.spec.ts
// reads its parents' exactly). A highlight with no role rows is a
// fixture-only shape: through the app a document always has a role ticked,
// and its highlight a row for each. It is enough for the coach's side, which
// reads only the document's own columns.
function seedAdminDocument(
  state: string,
  scheme: Scheme,
  highlighted = false,
  url?: string,
): SeededDocument {
  const doc = seedDocument({
    ...(url !== undefined ? { url } : {}),
    heading: `E2E a11y documents admin ${state} (${scheme})`,
    title: `E2E a11y admin document ${state} (${scheme})`,
    roles: highlighted ? [] : ['parent'],
    bytes: pdfBytes(`a11y admin ${state} ${scheme}`),
    ...(highlighted ? { highlight: {} } : {}),
  });
  adminDocuments.set(`${state} ${scheme}`, doc);
  return doc;
}

function removeAdminDocument(state: string, scheme: Scheme) {
  removeSeededDocument(adminDocuments.get(`${state} ${scheme}`));
  adminDocuments.delete(`${state} ${scheme}`);
}

// The highlight reader states (document highlights): a Parents document of
// their own, highlighted, and a parent of their own who has never opened
// /documents, per state and scheme. The highlight is dated long ago, so it
// reaches only a parent who has never looked: every other spec's parent who
// has opened /documents since sees no new bell row (document-highlights.spec.ts
// asserts its parents' bells exactly once they have looked).
const highlightDocuments = new Map<string, SeededDocument>();
const LONG_AGO = new Date('2020-01-06T12:00:00Z');

// The document the highlight state now running seeded, for its `present`
// getter: a lane runs its states one after another in one worker, so this is
// that state's own document, never another worker's.
let reachedHighlight: SeededDocument | undefined;

function highlightReader(what: string, scheme: Scheme): string {
  return `e2e-a11y-hl-${what}-${scheme}`;
}

// The document, then the parent, claimed and signed in on this page. With
// `role` 'mentor', a Mentors document and a mentor (who holds the task board,
// so /notifications): dated long ago too, it reaches only a mentor who has
// never opened /documents, and no spec asserts a mentor's bell exactly.
async function highlightedForNewParent(
  page: Page,
  what: string,
  scheme: Scheme,
  role: 'parent' | 'mentor' = 'parent',
): Promise<SeededDocument> {
  const doc = seedDocument({
    heading: `E2E a11y highlights ${what} (${scheme})`,
    title: `E2E a11y highlighted form ${what} (${scheme})`,
    description: 'Sign and return before the trip.',
    roles: [role],
    bytes: pdfBytes(`a11y highlight ${what} ${scheme}`),
    highlight: { since: LONG_AGO },
  });
  highlightDocuments.set(`${what} ${scheme}`, doc);
  const username = highlightReader(what, scheme);
  const claim = await asAdmin(page, async (admin) => {
    await deleteAccountIfPresent(admin, username);
    return createAccount(admin, username, username, role === 'mentor' ? 'Mentor' : 'Parent');
  });
  await claimAccount(page, claim, A11Y_BELL_STUDENT_PASSWORD, { spentAfterPendingIsClaimed: true });
  await signIn(page, { username, password: A11Y_BELL_STUDENT_PASSWORD });
  return doc;
}

async function removeHighlightReader(page: Page, what: string, scheme: Scheme) {
  await asAdmin(page, (admin) => deleteAccountIfPresent(admin, highlightReader(what, scheme)));
}

function removeHighlightDocument(what: string, scheme: Scheme) {
  removeSeededDocument(highlightDocuments.get(`${what} ${scheme}`));
  highlightDocuments.delete(`${what} ${scheme}`);
}

// The finger the phone mid-drag state keeps down between reach() and undo().
let heldFinger: CDPSession | null = null;

// Every scan in this file runs in both colour schemes.
type Scheme = 'light' | 'dark';

interface PageState {
  /** Appears in the test name and in a failing scan's console line. */
  name: string;
  session: Session;
  /** The worker queue it runs in: see Lane above. */
  lane: Lane;
  /**
   * Put the page into the state. Must leave the state's controls on screen.
   * `scheme` is which colour-scheme run this is: every state is reached once
   * per scheme, in one worker, against one server, so anything reach()
   * CREATES must be named per scheme or the second run finds the first run's
   * rows under the same name.
   */
  reach: (page: Page, scheme: Scheme) => Promise<void>;
  /**
   * Selectors that must be VISIBLE before scanning. Attribute selectors are
   * welcome and encouraged — `svg[role="img"]`, `[aria-describedby="..."]`,
   * `label[for="..."]` — because the association is usually the thing worth
   * pinning, and a scan alone cannot tell "correct" from "absent".
   */
  present: string[];
  /**
   * Undo whatever reach() had to put on the SERVER to produce this state —
   * files written into the fixture media tree, and nothing else. Runs in a
   * finally, so a failed scan still cleans up. Optional: almost every state
   * here is reached by clicking, which leaves nothing behind.
   */
  cleanup?: (scheme: Scheme) => void;
  /**
   * Undo, through the app, whatever reach() wrote that cleanup() cannot take
   * out of the media tree by hand — an image reach() put in the image list.
   * Runs in the same finally, before cleanup(), on the same page. Optional,
   * and for the few states whose controls exist only after a write.
   */
  undo?: (page: Page, scheme: Scheme) => Promise<void>;
  /**
   * The palette this state FORCES, whatever the device scheme: a state reached
   * through the footer's theme switch puts data-theme on <html>, so its page is
   * that palette in both runs, and the scan's scheme check is against this
   * instead. Omitted, the page follows the run's device scheme, as every
   * other state does.
   */
  palette?: Scheme;
  /**
   * false for a state only a browser WITHOUT JavaScript can reach: openFor
   * builds its context with scripting off (and marks it so, for the waits in
   * wt-helpers.ts), and runState scans a script-free snapshot of what it
   * reached (scanUnscripted: axe cannot run in a page with scripting off).
   * Omitted, the context runs scripts, as every other state's does.
   */
  scripted?: boolean;
  /**
   * true for an unscripted state reached by a plain form post (an in-place
   * question drawn by a press). Every no-JavaScript response after the first
   * carries Wt's own session keep-alive, <meta http-equiv="refresh"
   * content="200"> (docs/known-issues.md), which axe flags as meta-refresh
   * whatever the page holds; that one tag, exactly, is taken out of the
   * snapshot with the scripts, so the scan is of the controls the post drew.
   * Nothing else is removed, and a state not marked keeps it. Only with
   * scripted: false.
   */
  posted?: boolean;
  /**
   * true for a state a finger reaches: openFor builds a 390 x 844 context
   * with touch, as a phone has (the drop bar below 48rem is drawn only
   * there, and a long press needs touch events).
   */
  phone?: boolean;
}

// The stray files the orphan state below plants under <mediaDir>/tasks/, and
// the shape each one is planted for. Named at module scope so cleanup() can
// remove exactly these and nothing else — never the directory, which holds the
// real attachments other spec files upload from other workers.
const ORPHAN_SERVED = '999000001.jpeg';
const ORPHAN_UNRECOGNISED = 'a11y-half-an-upload.tmp';

function orphanPath(name: string): string {
  return path.join(mediaDir, 'tasks', name);
}

// The robot rows the Missing descriptions state plants, by scheme.
const undescribedRobots: Partial<Record<Scheme, number>> = {};

// The stray image the dashboard state below plants under <mediaDir>/img/, so
// the "Image files not in the image list" worklist renders a row. One name,
// removed by that state's cleanup() and by nothing else.
const UNLISTED_IMAGE = 'a11y-state-unlisted.png';

function unlistedImagePath(): string {
  return path.join(mediaDir, 'img', UNLISTED_IMAGE);
}

// The review popups' states plant a real PNG per scheme under these names, so
// the popup offers Add to image list and draws its picture, and remove exactly
// that file again. Never a manifest edit: see the dashboard state below.
const REVIEW_PNG = Buffer.from(
  'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==',
  'base64',
);

function reviewFile(state: string, scheme: Scheme): string {
  return `img/a11y-review-${state}-${scheme}.png`;
}

function plantReviewFile(state: string, scheme: Scheme) {
  mkdirSync(path.join(mediaDir, 'img'), { recursive: true });
  writeFileSync(path.join(mediaDir, reviewFile(state, scheme)), REVIEW_PNG);
}

// This scheme's file only: the other scheme's run of the same state may be
// under way in another worker.
function removeReviewFile(state: string, scheme: Scheme) {
  rmSync(path.join(mediaDir, reviewFile(state, scheme)), { force: true });
}

// Opens the review popup on the planted file's row.
async function openUnlistedReview(page: Page, file: string) {
  await gotoSettled(page, '/admin/worklists/unlisted');
  const row = page.locator('#dashboard-unlisted > ul > li').filter({ hasText: file });
  await clickSettled(page, row.getByRole('button', { name: /^Review/ }));
  await expect(page.locator('dialog#review-dialog[open]')).toBeVisible();
}

const REVIEW_DIALOG = 'dialog#review-dialog[open][aria-labelledby="review-dialog-title"]';
// The question asked over it: the dashboard's ui::confirm_popup.
const REVIEW_CONFIRM = 'dialog#review-confirmation[open][aria-labelledby="review-confirmation-title"]';

// The image picker (admin/image_picker.cpp), opened from a seeded robot's
// hero-image field (openSeededRobotEditor, which says why it is not the first
// robot). Nothing here is ever saved: choosing only fills the field, and none
// of these states presses the editor's Save.
async function openRobotPicker(page: Page) {
  await openSeededRobotEditor(page);
  // The drafted editors store as the person goes: a state before this one
  // that typed a key left the coach's working copy, which this one must not
  // start from.
  await discardMineIfAny(page);
  await clickSettled(page, '#robot-hero-asset-key-choose');
  await expect(page.locator('dialog#picker-dialog[open]')).toBeVisible();
}

// A seeded robot's editor, without opening the picker.
async function openRobotEditor(page: Page) {
  await openSeededRobotEditor(page);
  // As openRobotPicker: never start from an earlier state's working copy.
  await discardMineIfAny(page);
}

// The gallery fixture page's slug, which has several sections to drag between.
const GALLERY_SLUG = GALLERY_PAGE.replace(/^\//, '');

const PICKER_DIALOG = 'dialog#picker-dialog[open][aria-labelledby="picker-dialog-title"]';

// The page editor on drafts: a page's editor after a page load, once scripts
// run (the bar's states are the browser's: form_dirty.js).
async function openPageEditorScripted(page: Page, slug: string) {
  await gotoSettled(page, `/admin/pages/${slug}`);
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await expect(page.locator('#editor-bar')).toBeVisible();
}

// Saves a draft of `slug` with this meta description (and title, if given).
async function savePageDraft(page: Page, slug: string, meta: string, title?: string) {
  await openPageEditorScripted(page, slug);
  const entries: [string, string][] = [['#page-meta-description', meta]];
  if (title) entries.push(['#page-title', title]);
  await setForm(page, entries);
  await page.locator('#save-draft').click();
  await expectToast(page, 'Submitted for review.');
}

// A draft of ftc-1 submitted and sent back to the a11y review author (so it has a
// review task), then its submission's changes view opened from the task's
// description: where "Comment on this change" is offered.
async function openReviewChanges(page: Page, scheme: string) {
  await discardUnsavedCopy(page, 'ftc-1');
  await savePageDraft(page, 'ftc-1', `A11y review ${scheme}`);
  expect(attributePageDraftTo('ftc-1', A11Y_REVIEW_AUTHOR)).toBe(1);
  await openPageEditorScripted(page, 'ftc-1');
  await clickSettled(page, '#send-back');
  await expect(page.locator('dialog#send-back-dialog[open]')).toBeVisible();
  await clickSettled(page, '#send-back-confirm-action');
  await expectToastContaining(page, 'Sent back to ');
  const task = (await page.locator('#sent-back-task').getAttribute('href')) ?? '';
  await gotoSettled(page, `/tasks/${task.match(/(\d+)$/)![1]}`);
  // Absolute, on the site's address, which in the suite is not the test server's.
  const changes = (await page.getByRole('link', { name: 'See what this draft changes' }).getAttribute('href')) ?? '';
  await gotoSettled(page, new URL(changes).pathname);
  await expect(page.locator('#change-item-description a.changes-comment')).toBeVisible();
}

// Discards `slug`'s draft, if it has one.
async function discardPageDraft(page: Page, slug: string) {
  await openPageEditorScripted(page, slug);
  await discardMineIfAny(page);
  if ((await page.locator('#discard-draft').count()) === 0) return;
  await clickSettled(page, '#discard-draft');
  await clickSettled(page, '#discard-draft-confirm');
  await expect(page.locator('#discard-draft')).toHaveCount(0);
}

// Types `meta` into `slug`'s editor and presses Preview, which stores it as
// this person's working copy, then opens the editor again (it loads the copy).
async function keepUnsavedCopy(page: Page, slug: string, meta: string) {
  await openPageEditorScripted(page, slug);
  await setForm(page, [['#page-meta-description', meta]]);
  await clickSettled(page, '#preview-draft');
  await page.waitForURL(new RegExp(`/admin/pages/${slug}/preview$`));
  await openPageEditorScripted(page, slug);
  await expect(page.locator('#unsaved-note')).toBeVisible();
}

// Discards this person's unsaved copy of `slug`, if they have one. Every
// ftc-1 state starts with it: a copy a failed state left behind would load
// into every later state's editor.
async function discardUnsavedCopy(page: Page, slug: string) {
  await openPageEditorScripted(page, slug);
  await discardMineIfAny(page);
}

// Ends this person's working copy on the editor `page` shows, if any.
async function discardMineIfAny(page: Page) {
  if (!(await page.locator('#discard-mine').isVisible())) return;
  await clickSettled(page, '#discard-mine');
  await clickSettled(page, '#discard-mine-confirm');
  await expect(page.locator('#discard-mine')).toBeHidden();
}

// The robot editor on drafts, on the seeded King Scott robot, which no other
// spec edits. Every state that saves a draft discards it in undo().
async function openRobotDraftEditor(page: Page) {
  await gotoSettled(page, '/admin/robots');
  const href = await page.locator('main a', { hasText: /^King Scott$/ }).getAttribute('href');
  expect(href, 'no King Scott on /admin/robots').toBeTruthy();
  await gotoSettled(page, new URL(href!, page.url()).pathname);
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await expect(page.locator('#editor-bar')).toBeVisible();
}

async function saveRobotDraft(page: Page, season: string) {
  await openRobotDraftEditor(page);
  await setForm(page, [['#robot-season', season]]);
  await page.locator('#save-draft').click();
  await expectToast(page, 'Submitted for review.');
}

async function discardRobotDraft(page: Page) {
  await openRobotDraftEditor(page);
  await discardMineIfAny(page);
  if ((await page.locator('#discard-draft').count()) === 0) return;
  await clickSettled(page, '#discard-draft');
  await clickSettled(page, '#discard-draft-confirm');
  await expect(page.locator('#discard-draft')).toHaveCount(0);
}

// The sponsor editor on drafts, on the seeded Gene Haas Foundation, which no
// other spec edits. Every state that saves a draft discards it in undo().
async function openSponsorDraftEditor(page: Page) {
  await gotoSettled(page, '/admin/sponsors');
  const href = await page.locator('main a', { hasText: /^Gene Haas Foundation$/ }).getAttribute('href');
  expect(href, 'no Gene Haas Foundation on /admin/sponsors').toBeTruthy();
  await gotoSettled(page, new URL(href!, page.url()).pathname);
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await expect(page.locator('#editor-bar')).toBeVisible();
}

async function saveSponsorDraft(page: Page, name: string) {
  await openSponsorDraftEditor(page);
  await setForm(page, [['#sponsor-name', name]]);
  await page.locator('#save-draft').click();
  await expectToast(page, 'Submitted for review.');
}

async function discardSponsorDraft(page: Page) {
  await openSponsorDraftEditor(page);
  await discardMineIfAny(page);
  if ((await page.locator('#discard-draft').count()) === 0) return;
  await clickSettled(page, '#discard-draft');
  await clickSettled(page, '#discard-draft-confirm');
  await expect(page.locator('#discard-draft')).toHaveCount(0);
}

// The event editor on drafts. content/events.json seeds no event, so each
// state makes its own (Not on site, so no public page changes) and its undo()
// deletes it, by the editor path remembered here under its title.
const a11yEventPaths = new Map<string, string>();

function a11yEventTitle(what: string, scheme: Scheme) {
  return `E2E A11y ${what} event (${scheme})`;
}

// A new event, its title saved in a draft; the editor is open on a page load.
async function createA11yEvent(page: Page, title: string) {
  await gotoSettled(page, '/admin/events');
  await clickSettled(page, '#new-event');
  await page.waitForURL(/\/admin\/events\/\d+$/);
  const editor = new URL(page.url()).pathname;
  a11yEventPaths.set(title, editor);
  await openA11yEvent(page, title);
  await setForm(page, [['#event-title', title]]);
  await page.locator('#save-draft').click();
  await expectToast(page, 'Submitted for review.');
  await openA11yEvent(page, title);
}

async function openA11yEvent(page: Page, title: string) {
  const editor = a11yEventPaths.get(title);
  expect(editor, `no event made for ${title}`).toBeTruthy();
  await gotoSettled(page, editor!);
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await expect(page.locator('#editor-bar')).toBeVisible();
}

async function deleteA11yEvent(page: Page, title: string) {
  const editor = a11yEventPaths.get(title);
  if (!editor) return;
  await gotoSettled(page, editor);
  if ((await page.locator('#delete-event').count()) > 0) {
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await clickSettled(page, '#delete-event');
    await clickSettled(page, '#delete-event-confirm');
    await page.waitForURL(/\/admin\/events(\?|$)/);
  }
  a11yEventPaths.delete(title);
}

// A gallery section's album controls (page_editor.cpp), on the seeded Media
// page: the one gallery section whose album global-setup.ts gave a photo
// ("2025"). Nothing here presses Add to album, so no gallery entry is written.
async function openAlbumSection(page: Page) {
  await gotoSettled(page, '/admin/pages/media');
  const section = page.locator('[data-section-list] > [data-section-index]').filter({ has: page.locator('img.album-tile-thumb') }).first();
  await openSection(page, (await section.getAttribute('id'))!);
  await expect(section).toBeVisible();
  return section;
}

// In the coach's working copy of the Media page, the gallery's one photo
// removed and e2e-gallery.tall added in its place, so the changes view draws
// a Replaced card. That image is already in a published album, so the copy
// changes no Unused list another state or spec reads (fixture.svg's, say).
// Undone by discardUnsavedCopy(page, 'media').
async function replaceMediaAlbumPhoto(page: Page) {
  await discardUnsavedCopy(page, 'media');
  await openPageEditorScripted(page, 'media');
  const photos = page.locator('[id$="-album-photos"]').first();
  await revealSection(page, photos);
  await clickSettled(page, photos.locator('ul.album-grid > li > button').first());
  await expect(page.locator('dialog#album-photo-dialog[open]')).toBeVisible();
  await clickSettled(page, '#album-photo-remove');
  await clickSettled(page, '#album-remove-action');
  await expect(page.locator('dialog#album-photo-dialog[open]')).toHaveCount(0);
  await clickSettled(page, page.locator('[id$="-album-add"]').first());
  const dialog = page.locator('dialog#picker-dialog[open]');
  await expect(dialog).toBeVisible();
  await clickSettled(page, dialog.locator('.picker-grid > li > button', { hasText: 'e2e-gallery.tall' }));
  await clickSettled(page, dialog.getByRole('button', { name: 'Use e2e-gallery.tall' }));
  await page.locator('#placement-alt').fill('A11y replaced photo');
  await clickSettled(page, '#placement-done');
  await expect(page.locator('dialog#picker-dialog[open]')).toHaveCount(0);
  await expect(page.locator('#editor-bar-status')).toHaveText('All changes saved');
}

// /attendance/terminals fixtures. Named per state and per scheme, since every
// state runs once in each scheme against one server, and revoked in undo():
// there is no deleting a terminal, so each run leaves revoked rows behind.
function terminalFixtureName(what: string, scheme: Scheme): string {
  return `A11y terminal ${what} ${scheme}`;
}

async function registerTerminal(page: Page, name: string, options: { keepOpen?: boolean } = {}): Promise<string> {
  await gotoSettled(page, '/attendance/terminals');
  return registerTerminalInPopup(page, name, options);
}

async function revokeTerminal(page: Page, name: string) {
  await gotoSettled(page, '/attendance/terminals');
  const revoke = page.getByRole('button', { name: `Revoke ${name}`, exact: true });
  if ((await revoke.count()) === 0) return;
  await clickSettled(page, revoke);
  await clickSettled(page, page.getByRole('button', { name: `Revoke ${name} now`, exact: true }));
  await expectToastContaining(page, `Revoked ${name}.`);
}

// The attendance screens' fixtures (attendance spec §5): a student per state
// and per scheme, created by the admin (who holds edit_attendance), with a
// forgotten sign-out two days ago and, the day before that, an entry set
// aside — both made as corrections, since the terminal refuses entries from
// before it was registered. Deleted in undo(), which takes every attendance
// row of theirs with them.
function chicagoDay(at: Date): string {
  return new Intl.DateTimeFormat('en-CA', { timeZone: 'America/Chicago' }).format(at);
}

// "HH:MM" on a 24-hour clock, in the team's time zone.
function chicagoClock(at: Date): string {
  return new Intl.DateTimeFormat('en-GB', {
    timeZone: 'America/Chicago',
    hour: '2-digit',
    minute: '2-digit',
    hourCycle: 'h23',
  }).format(at);
}

// Inside 23:50 to 00:05 in the team's time zone, where "a minute ago" and
// "a few seconds from now" may not both be today.
function nearChicagoMidnight(at: Date): boolean {
  const [hour, minute] = chicagoClock(at).split(':').map(Number);
  const minutes = hour * 60 + minute;
  return minutes >= 23 * 60 + 50 || minutes < 5;
}

function daysBefore(day: string, days: number): string {
  const [y, m, d] = day.split('-').map(Number);
  return new Date(Date.UTC(y, m - 1, d - days)).toISOString().slice(0, 10);
}

function attendanceStudent(what: string, scheme: Scheme): string {
  return `e2e-a11y-att-${what}-${scheme}`;
}

interface PlantedRecord {
  id: string;
  forgotten: string;
  setAside: string;
  range: string;
  /** The student's claim link, shown once right after the account is made. */
  claim: string;
}

// The season a YYYY-MM-DD falls in, by its first year: it runs 1 August to
// 31 July (attendance spec), and the bell's notices are this season's only.
function seasonOf(day: string): number {
  const [y, m] = day.split('-').map(Number);
  return m >= 8 ? y : y - 1;
}

async function plantAttendanceRecord(page: Page, username: string): Promise<PlantedRecord> {
  const claim = await createAccount(page, username, username, 'Student');
  const id = (await accountId(page, username)) ?? '';
  expect(id).toMatch(/^\d+$/);

  const today = chicagoDay(new Date());
  const forgotten = daysBefore(today, 2);
  const setAside = daysBefore(today, 3);
  const range = `/range/${setAside}/${today}`;
  // Through each day's page (correct_day.cpp), which needs no popup.
  for (const day of [forgotten, setAside]) {
    await addOnDayPage(page, id, day, '15:00');
  }
  await setForm(page, [['.correct-void input', 'Pressed for a friend']]);
  await clickSettled(page, '.correct-void button');
  await expectToast(page, 'Set aside.');
  return { id, forgotten, setAside, range, claim };
}

// Adds an entry at `time` on one day of a student's record, through the day
// page.
async function addOnDayPage(page: Page, id: string, day: string, time: string) {
  await gotoSettled(page, `/attendance/student/${id}/day/${day}`);
  await submitForm(page, [['#correct-add-time', time]], '#correct-add');
  // Two steps on the page: what the day becomes, then Confirm.
  await clickSettled(page, '#correct-add-confirm');
  await expectToast(page, 'Added.');
}

// Opens the record's correction popup on one day ("Correct this day").
async function openCorrection(page: Page, planted: PlantedRecord, day: string) {
  await gotoSettled(page, `/attendance/student/${planted.id}${planted.range}/days`);
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await clickSettled(page, `#correct-${day}`);
  await expect(page.locator('dialog#correct-dialog[open]')).toBeVisible();
}

const CORRECT_DIALOG = 'dialog#correct-dialog[open][aria-labelledby="correct-dialog-title"]';

// The students the signed-out-notice states sign in as, one per state and
// scheme.
function signedOutStudent(what: string, scheme: Scheme): string {
  return `e2e-a11y-soe-${what}-${scheme}`;
}

const A11Y_SIGNED_OUT_SECOND_PASSWORD = 'northtown-a11y-second-secret';

// A student the admin makes for this state, claimed and signed in on this
// page, which is left on My account.
async function signedInOnMembers(page: Page, username: string) {
  const claim = await asAdmin(page, async (admin) => {
    await deleteAccountIfPresent(admin, username);
    return createAccount(admin, username, username, 'Student');
  });
  await claimAccount(page, claim, A11Y_BELL_STUDENT_PASSWORD, { spentAfterPendingIsClaimed: true });
  await signIn(page, { username, password: A11Y_BELL_STUDENT_PASSWORD });
}

// My account's Change password popup, opened from the Signing in card. The
// button is built on the Ajax upgrade, so it is what to wait for.
async function openChangePassword(page: Page) {
  if (!page.url().endsWith('/members')) {
    await gotoSettled(page, '/members');
  }
  await expect(page.locator('#change-password-open')).toBeVisible();
  await clickSettled(page, '#change-password-open');
  await expect(page.locator('dialog#change-password-dialog[open]')).toBeVisible();
}

const CHANGE_PASSWORD_DIALOG =
  'dialog#change-password-dialog[open][aria-labelledby="change-password-dialog-title"]';
const CHANGE_PASSWORD_DONE =
  "Password changed. You've been signed out everywhere else; tabs in this browser stay signed in.";

// My account's Change name popup, opened from the Signing in card. The
// button is built on the Ajax upgrade, so it is what to wait for. Nothing is
// ever saved: the coach's name stays as it is.
async function openChangeName(page: Page) {
  if (!page.url().endsWith('/members')) {
    await gotoSettled(page, '/members');
  }
  await expect(page.locator('#change-name-open')).toBeVisible();
  await clickSettled(page, '#change-name-open');
  await expect(page.locator('dialog#change-name-dialog[open]')).toBeVisible();
}

const CHANGE_NAME_DIALOG = 'dialog#change-name-dialog[open][aria-labelledby="change-name-dialog-title"]';

// Manage's display-name popup, stacked over Manage.
const MANAGE_NAME_DIALOG = 'dialog#account-name-dialog[open][aria-labelledby="account-name-dialog-title"]';

// The student a coach renames for the name history's state, one per scheme.
function renamedStudent(scheme: Scheme): string {
  return `e2e-a11y-rename-${scheme}`;
}

// The student whose name permission the admin removed, one per scheme.
function permissionStudent(scheme: Scheme): string {
  return `e2e-a11y-perm-${scheme}`;
}

function draftingStudent(scheme: Scheme): string {
  return `e2e-a11y-drafting-${scheme}`;
}

function noNameStudent(scheme: Scheme): string {
  return `e2e-a11y-noname-${scheme}`;
}

// The students the claim page's name states make, one per state and scheme.
function claimNameStudent(what: 'field' | 'none' | 'mismatch', scheme: Scheme): string {
  return `e2e-a11y-claimname-${what}-${scheme}`;
}

// The students the Google claim states make, one per state and scheme.
function googleClaimStudent(what: string, scheme: Scheme): string {
  return `e2e-a11y-gclaim-${what}-${scheme}`;
}

// The students My account's ways-in states make, one per state and scheme.
function waysStudent(what: string, scheme: Scheme): string {
  return `e2e-a11y-ways-${what}-${scheme}`;
}

// A student of its own, signed in on /members with a Google account linked
// through My account: the popup with scripts, the page without.
async function linkedStudent(page: Page, username: string, scripted: boolean) {
  await signedInOnMembers(page, username);
  await useGoogleIdentity(page.context(), {
    sub: `sub-${username}-${randomUUID().slice(0, 8)}`,
    email: `${username}@school.example`,
  });
  if (scripted) {
    await clickSettled(page, '#google-link-open');
    await page.locator('#google-link-current').fill(A11Y_BELL_STUDENT_PASSWORD);
    await clickSettled(page, '#google-link-submit');
    await expectToast(page, 'Google account linked.');
  } else {
    await gotoSettled(page, '/account/google/link');
    await submitForm(page, [['#google-link-current', A11Y_BELL_STUDENT_PASSWORD]], '#google-link-submit');
    await expect(page.locator('#method-change-done')).toHaveText('Google account linked.');
    await gotoSettled(page, '/members');
  }
  await expect(page.locator('#signin-google-status')).toContainText('Linked to');
}

function changePasswordStudent(what: string, scheme: Scheme): string {
  return `e2e-a11y-cpw-${what}-${scheme}`;
}

async function deleteAttendanceStudent(page: Page, username: string) {
  await deleteAccountIfPresent(page, username);
}

// For the coach's states: the admin plants, in a context of its own, what the
// coach (who may see attendance but not correct it) is then shown.
async function asAdmin<T>(page: Page, work: (admin: Page) => Promise<T>): Promise<T> {
  const context = await page.context().browser()!.newContext({ storageState: a11yAdminStateFile });
  try {
    return await work(await context.newPage());
  } finally {
    await context.close();
  }
}

// A student the notification list's states make, one per scheme.
function notificationsStudent(what: string, scheme: Scheme): string {
  return `e2e-a11y-notif-${what}-${scheme}`;
}

// The admin, in its own context: a new student, then a task of the admin's
// with the student assigned to it in a save of its own (the student's
// `assigned` row, and their watch on the task), then `comments` comments, each
// one more row for the student. Returns the student's claim link.
async function plantNotifications(page: Page, username: string, comments: number): Promise<string> {
  return asAdmin(page, async (admin) => {
    await deleteAccountIfPresent(admin, username);
    const claim = await createAccount(admin, username, username, 'Student');
    await gotoSettled(admin, '/tasks');
    await openNewTaskPopup(admin);
    await submitForm(admin, [['#task-title', `A11y notifications for ${username} ${randomUUID().slice(0, 8)}`]], '#task-create-open');
    await waitForDomQuiet(admin);
    await expect(admin.locator('.task-editor')).toBeVisible();
    await gotoSettled(admin, new URL(admin.url()).pathname);
    await readyToComment(admin);
    await addAssignee(admin, username);
    await clickSettled(admin, '#save-task');
    await expectToastContaining(admin, 'Saved.');
    for (let i = 1; i <= comments; i++) {
      const body = `Notification row ${i} of ${comments}.`;
      await submitForm(admin, [['#comment-body', body]], '#comment-post');
      await expect(admin.locator('.comment-body', { hasText: body })).toBeVisible();
    }
    return claim;
  });
}

// The student claims the account in this page, signs in, and opens the list.
async function onNotificationsAs(page: Page, username: string, claim: string) {
  await claimAccount(page, claim, A11Y_BELL_STUDENT_PASSWORD, { spentAfterPendingIsClaimed: true });
  await signIn(page, { username, password: A11Y_BELL_STUDENT_PASSWORD });
  await gotoSettled(page, '/notifications');
  await expect(page.locator('#notifications-heading')).toBeVisible();
}

// The tray photos this file's states have uploaded and whose rows are not yet
// gone. The states of this file run one after another in one worker, so the
// photos a state's undo() finds here are the ones its own reach() added. A
// photo an undo failed to delete is reported by that undo and then forgotten,
// so one stuck photo fails one state, not every tray state after it.
let uploadedTrayPhotos: { id: number; key: string; file: string }[] = [];

// A one-pixel photo uploaded to the tray through its own control, leaving the
// page on /admin/photos with the card showing; the photo is the one row the
// upload added to the coach's tray (its key and file), never "the newest". The
// tray is global to the shared server, so these states put every photo they
// add back through deleteTrayPhotos.
async function uploadTrayPhoto(page: Page): Promise<{ key: string; file: string }> {
  const before = new Set(trayPhotosOf(a11yCoachCredentials.username).map((p) => p.id));
  await gotoSettled(page, '/admin/photos');
  await page.locator('#photo-tray-file-group input[type="file"]').setInputFiles({
    name: 'a11y-state.png',
    mimeType: 'image/png',
    buffer: REVIEW_PNG,
  });
  await clickSettled(page, '#photo-tray-submit');
  await expectToastContaining(page, 'Added 1 photo.', { timeout: 20_000 });
  const added = trayPhotosOf(a11yCoachCredentials.username).filter((p) => !before.has(p.id));
  uploadedTrayPhotos.push(...added);
  expect(added, 'the upload added exactly one photo to the coach\'s tray').toHaveLength(1);
  return { key: added[0].key, file: added[0].file };
}

// Deletes the photos this state uploaded, each by its own card, and nothing
// else: another state's or another spec's photo is never this undo's to take.
// A photo counts as deleted when its row is gone from the tray (trayPhotosOf),
// never only when its card is: every photo is tried even when one fails, and a
// stored photo whose card the page does not show fails here rather than
// leaking silently. One error at the end names them all; each photo is
// reported once and then no longer tracked, so a later state's undo does not
// fail again for the same photo.
async function deleteTrayPhotos(page: Page) {
  if (uploadedTrayPhotos.length === 0) return;
  await gotoSettled(page, '/admin/photos');
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  const stored = () => new Set(trayPhotosOf(a11yCoachCredentials.username).map((p) => p.id));
  const failures: string[] = [];
  for (const photo of [...uploadedTrayPhotos]) {
    let threw = false;
    if (stored().has(photo.id)) {
      try {
        await deleteTrayCard(page, photo);
      } catch (error) {
        threw = true;
        failures.push((error as Error).message);
      }
    }
    if (stored().has(photo.id) && !threw) {
      failures.push(`the tray photo ${photo.key} (${photo.file}) left its card but its row is still stored`);
    }
    uploadedTrayPhotos = uploadedTrayPhotos.filter((p) => p.id !== photo.id);
  }
  if (failures.length > 0) {
    throw new Error(`${failures.length} tray photo(s) not deleted:\n${failures.join('\n')}`);
  }
}

// Deletes the tray photo stored as `file` through its card's Delete and the
// confirmation, and fails, when the card stays, with what the screen said and
// which drafts or unsaved copies name its key.
async function deleteTrayCard(page: Page, { key, file }: { key: string; file: string }) {
  const card = trayCard(page, file);
  const text = async (selector: string) =>
    (await page.locator(selector).count()) > 0 ? (await page.locator(selector).first().innerText()) || '(empty)' : '(absent)';
  // A card in use has no Delete: say by what, rather than time out on a click.
  if ((await card.locator('button[id^="photo-delete-"]').count()) === 0) {
    throw new Error(
      `the tray photo ${key} (${file}) offers no Delete.\n` +
        `  card says: ${await text(`li.photo-tray-card:has(img[src$="/${file}"]) [id^="photo-uses-"]`)}\n` +
        `  stored uses of the key: ${storedUsesOfKey(key).join('; ') || 'none'}`,
    );
  }
  await clickSettled(page, card.locator('button[id^="photo-delete-"]'));
  await clickSettled(page, '#photo-delete-action');
  try {
    await expect(card).toHaveCount(0);
  } catch (error) {
    throw new Error(
      `the tray photo ${key} (${file}) was not deleted.\n` +
        `  summary: ${await text('#photo-tray-summary')}\n` +
        `  live: ${await text('#toasts-live')}\n` +
        `  card says: ${await text(`li.photo-tray-card:has(img[src$="/${file}"]) [id^="photo-uses-"]`)}\n` +
        `  confirmation still open: ${(await page.locator('dialog#photo-tray-dialog[open]').count()) > 0}\n` +
        `  stored uses of the key: ${storedUsesOfKey(key).join('; ') || 'none'}\n` +
        `  the coach's tray now: ${JSON.stringify(trayPhotosOf(a11yCoachCredentials.username))}\n` +
        `  (nothing said and nothing stored: look for "fatal error" in ${serverStderrLog}, a session the delete ended)\n` +
        `  ${(error as Error).message}`,
    );
  }
}

// The image picker's placement step (drafts spec §4) for `key`, from the
// Choose image… beside the image-key field `field` (its DOM id).
async function openPlacementStep(page: Page, field: string, key: string) {
  await clickSettled(page, `#${field}-choose`);
  const picker = page.locator('dialog#picker-dialog[open]');
  await expect(picker).toBeVisible();
  await clickSettled(page, picker.locator('.picker-grid > li > button', { hasText: key }));
  await clickSettled(page, '#picker-use');
  await expect(picker.locator('#placement-alt')).toBeVisible();
}

// A new section on `slug`'s draft, adding it and opening the editor again; the
// new section's DOM id prefix ("section-new-<n>").
async function addDraftSection(page: Page, slug: string): Promise<string> {
  await openPageEditorScripted(page, slug);
  await clickSettled(page, '#add-section');
  const added = page.locator('select[id^="section-new-"][id$="-type"]').last();
  await expect(added).toBeVisible();
  const prefix = (await added.getAttribute('id'))!.replace(/-type$/, '');
  await openPageEditorScripted(page, slug);
  // Drawn closed on the fresh load: opened, as a person would.
  await openSection(page, prefix);
  return prefix;
}

// A draft of `slug` whose new section shows a photo uploaded to the tray now,
// placed through the picker with `alt`; the other fields as given. Undo with
// discardPageDraft, then deleteTrayPhotos.
async function draftWithTrayPhoto(page: Page, slug: string, alt: string, fields: [string, string][]) {
  const photo = await uploadTrayPhoto(page);
  const prefix = await addDraftSection(page, slug);
  await setForm(
    page,
    fields.map(([id, value]) => [id.replace('<new>', prefix), value] as [string, string]),
  );
  await openPlacementStep(page, `${prefix}-asset-key`, photo.key);
  await page.locator('#placement-alt').fill(alt);
  await clickSettled(page, '#placement-done');
  await expect(page.locator('dialog#picker-dialog[open]')).toHaveCount(0);
  await page.locator('#save-draft').click();
  await expectToast(page, 'Submitted for review.');
}

// The lettering states' fixtures (lettering spec, the schedules screens and
// the card): a schedule per state and scheme, `A11y lettering <what>
// (<scheme>)`, made by the admin through the schedule screens, and a Student
// `e2e-a11y-let-<what>-<scheme>`. With `meetings`, two meetings 3:00–6:00 pm
// that have ended (three and two days ago) and one to come (in five days);
// with `assign`, the student assigned from three days ago, and two days ago a
// sign-in at 3:00 pm never signed out, so the card has a credited figure, a
// "Needs a sign-out" row and a Correct… on it. Removed by removeLettering
// (the schedule, then the student), whatever reach() got to.
interface LetteringFixture {
  /** The schedule's id. */
  id: string;
  name: string;
  /** The student's account id. */
  student: string;
  username: string;
  /** The first meeting's id, or '' without `meetings`. */
  meeting: string;
  /** A day with a meeting 3:00–6:00 pm, or '' without `meetings`. */
  meetingDay: string;
  /** The student's claim link. */
  claim: string;
}

function letteringName(what: string, scheme: Scheme): string {
  return `A11y lettering ${what} (${scheme})`;
}

function letteringStudent(what: string, scheme: Scheme): string {
  return `e2e-a11y-let-${what}-${scheme}`;
}

async function letteringSchedule(
  page: Page,
  what: string,
  scheme: Scheme,
  {
    meetings = true,
    assign = true,
    tab = 'students',
  }: { meetings?: boolean; assign?: boolean; tab?: 'students' | 'dates' } = {},
): Promise<LetteringFixture> {
  const name = letteringName(what, scheme);
  const username = letteringStudent(what, scheme);
  await deleteScheduleIfPresent(page, name);
  await deleteAccountIfPresent(page, username);
  const claim = await createAccount(page, username, `A11y ${what} ${scheme}`, 'Student');
  const student = (await accountId(page, username)) ?? '';
  expect(student).toMatch(/^\d+$/);
  const id = await newSchedule(page, name);
  const today = chicagoDay(new Date());
  const days = { first: daysBefore(today, 3), forgotten: daysBefore(today, 2), toCome: daysBefore(today, -5) };
  let meeting = '';
  if (meetings) {
    for (const day of [days.first, days.forgotten, days.toCome]) {
      await addMeeting(page, day, '15:00', '18:00');
    }
    meeting =
      ((await page.locator('#attendance-meetings table tbody tr').first().getAttribute('id')) ?? '').match(
        /^attendance-meeting-(\d+)$/,
      )?.[1] ?? '';
    expect(meeting).toMatch(/^\d+$/);
  }
  if (assign) {
    await assignStudent(page, student, days.first);
    if (meetings) {
      await addOnDayPage(page, student, days.forgotten, '15:00');
    }
  }
  // A direct load of the schedule, never the internal-path change Create
  // landed on: a scan after one reports the false `region` on the skip link
  // ("a student's own record" says why).
  await gotoSettled(page, `/attendance/schedules/${id}${tab === 'dates' ? '/dates' : ''}`);
  return { id, name, student, username, meeting, meetingDay: meetings ? days.first : '', claim };
}

async function removeLettering(page: Page, what: string, scheme: Scheme) {
  await deleteScheduleIfPresent(page, letteringName(what, scheme));
  await deleteAccountIfPresent(page, letteringStudent(what, scheme));
}

// For a state whose own page cannot plant (no scripts, or the student's
// session): the admin plants and removes in a context of its own.
function removeLetteringAsAdmin(what: string) {
  return async (page: Page, scheme: Scheme) => asAdmin(page, (admin) => removeLettering(admin, what, scheme));
}

// Opens one of the schedule page's popups by its opener, scripts running.
async function openSchedulePopup(page: Page, opener: string) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await clickSettled(page, opener);
  await expect(page.locator('dialog#attendance-schedule-dialog[open]')).toBeVisible();
}

// Asks one of the schedule page's questions, scripts running.
async function askScheduleQuestion(page: Page, opener: string) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  await clickSettled(page, opener);
  await expect(page.locator('dialog#attendance-schedule-confirm[open]')).toBeVisible();
}

const SCHEDULE_DIALOG = 'dialog#attendance-schedule-dialog[open]';
const SCHEDULE_CONFIRM = 'dialog#attendance-schedule-confirm[open]';

const states: PageState[] = [
  {
    // The attendance number field in a student's Manage popup (attendance
    // spec §1-2), drawn only for a viewer holding edit_attendance: the
    // fixture's admin grants it to themselves and creates the student. Not
    // saved: the field and its button are the state.
    name: '/admin/accounts, the Manage popup with an attendance number field',
    session: 'admin',
    lane: 'accounts',
    reach: async (page) => openManagePopup(page, A11Y_STUDENT),
    present: [
      `${ACCOUNT_DIALOG} input.attendance-number`,
      `${ACCOUNT_DIALOG} button.attendance-number-save`,
      `${ACCOUNT_DIALOG} label.attendance-number-label`,
      `${ACCOUNT_DIALOG} #account-delete-sentence`,
    ],
  },
  {
    // A number refused in the popup because another student holds it: the
    // summary's alert exists only after the Save. The holder is made and
    // numbered here; the fixture student's number is never changed.
    name: '/admin/accounts, the Manage popup with a number refused as already held',
    session: 'admin',
    lane: 'accounts',
    reach: async (page, scheme) => {
      const holder = attendanceStudent('number-holder', scheme);
      const number = scheme === 'light' ? '910010' : '910020';
      await createAccount(page, holder, holder, 'Student');
      await setAttendanceNumber(page, holder, number);
      await openManagePopup(page, A11Y_STUDENT);
      await setForm(page, [[`${ACCOUNT_DIALOG} input.attendance-number`, number]]);
      await clickSettled(page, `${ACCOUNT_DIALOG} button.attendance-number-save`);
      await expect(page.locator('#account-manage-summary')).toContainText(`That number already belongs to ${holder}.`);
    },
    present: ['#account-manage-summary', `${ACCOUNT_DIALOG} input.attendance-number`],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('number-holder', scheme)),
  },
  {
    // The edit_attendance grant control (attendance spec §1). Admin-only, and
    // only for coaches and admins, so the coach session every other accounts
    // state uses never renders it. Not pressed: granting would change what
    // the shared coach fixture may do for every later state.
    name: '/admin/accounts, the Manage popup with the attendance-editor control',
    session: 'admin',
    lane: 'accounts',
    reach: async (page) => openManagePopup(page, a11yCoachCredentials.username),
    present: [`${ACCOUNT_DIALOG} [id^="attendance-editor-switch-"]`],
  },
  {
    // The upload_photos and draft_content grant rows (drafts spec §1): for a
    // viewer holding manage_users, on a student, mentor or parent. Not
    // pressed, so the shared student fixture keeps its grants.
    name: '/admin/accounts, the Manage popup with the photo and drafting grant rows',
    session: 'admin',
    lane: 'accounts',
    reach: async (page) => openManagePopup(page, A11Y_STUDENT),
    present: [
      `${ACCOUNT_DIALOG} [id^="content-drafter-switch-"]`,
      `${ACCOUNT_DIALOG} [id^="photo-uploader-switch-"]`,
    ],
  },
  {
    // Every row of the one-grid Manage popup at once: the viewer is the
    // fixture admin, who has granted attendance editing to themselves (so the
    // number row shows), on a student with no drafting yet (so the permission
    // rows, with Yes/No values and the short buttons, all show).
    name: '/admin/accounts, the Manage popup with every permission row',
    session: 'admin',
    lane: 'accounts',
    reach: async (page) => openManagePopup(page, A11Y_STUDENT),
    present: [
      `${ACCOUNT_DIALOG} .account-manage-controls h3`,
      `${ACCOUNT_DIALOG} input.attendance-number`,
      `${ACCOUNT_DIALOG} [id^="content-drafter-switch-"]`,
      `${ACCOUNT_DIALOG} [id^="photo-uploader-switch-"]`,
    ],
  },
  {
    // The display-name and task-grant permissions: "Allow changing their own
    // name" (Yes) and "Allow creating, assigning and archiving tasks" (No),
    // on a student seen by the admin. Not pressed, so the shared student
    // fixture keeps its grants.
    name: '/admin/accounts, the Manage popup showing both new permissions',
    session: 'admin',
    lane: 'accounts',
    reach: async (page) => openManagePopup(page, A11Y_STUDENT),
    present: [
      `${ACCOUNT_DIALOG} [id^="name-self-service-switch-"]`,
      `${ACCOUNT_DIALOG} [id^="task-creator-switch-"]`,
    ],
  },
  {
    // Drafting turned on for a student of its own: uploading photos follows,
    // checked and disabled, with its reason beside it.
    name: '/admin/accounts, Manage, drafting on and uploading included with it',
    session: 'admin',
    lane: 'accounts',
    reach: async (page, scheme) => {
      const username = draftingStudent(scheme);
      await deleteAccountIfPresent(page, username);
      await createAccount(page, username, username, 'Student');
      await openManagePopup(page, username);
      const id = (await accountRow(page, username).getAttribute('id'))!.slice('account-row-'.length);
      await clickSettled(page, `#content-drafter-switch-${id}`);
      await expect(page.locator(`#photo-uploader-switch-${id}`)).toBeDisabled();
    },
    present: [
      `${ACCOUNT_DIALOG} [id^="content-drafter-switch-"]`,
      `${ACCOUNT_DIALOG} [id^="photo-uploader-switch-"]`,
      `${ACCOUNT_DIALOG} [id^="photo-uploader-included-"]`,
    ],
    undo: async (page, scheme) => asAdmin(page, (admin) => deleteAccountIfPresent(admin, draftingStudent(scheme))),
  },
  {
    // A permission switch pressed in a Manage popup that is out of date: another
    // browser made the student a parent, so the task grant cannot be held. The
    // press is refused, the summary says so, and the switches that remain
    // (their own name) stand as stored.
    name: '/admin/accounts, Manage, a permission switch refused and put back',
    session: 'admin',
    lane: 'accounts',
    reach: async (page, scheme) => {
      const username = permissionStudent(scheme);
      await deleteAccountIfPresent(page, username);
      await createAccount(page, username, username, 'Student');
      await openManagePopup(page, username);
      const id = (await accountRow(page, username).getAttribute('id'))!.slice('account-row-'.length);
      await asAdmin(page, async (admin) => {
        await openManagePage(admin, username);
        await admin.locator(`#role-select-${id}`).focus();
        await setForm(admin, [[`#role-select-${id}`, { option: 'Parent' }]]);
        await clickSettled(admin, `#apply-role-${id}`);
        await expect(manageStatus(admin)).toContainText('Parent');
      });
      await clickSettled(page, `#task-creator-switch-${id}`);
      await expect(page.locator('#account-manage-summary')).toContainText('You cannot change whether');
      await expect(page.locator(`#name-self-service-switch-${id}`)).toBeChecked();
    },
    present: [`${ACCOUNT_DIALOG} [id^="name-self-service-switch-"]`, `${ACCOUNT_DIALOG} #account-manage-summary`],
    undo: async (page, scheme) => asAdmin(page, (admin) => deleteAccountIfPresent(admin, permissionStudent(scheme))),
  },
  {
    // Delete account… pressed: "Delete this account?" open over Manage (two
    // open popups), with the username typed so the destructive action is
    // enabled and its colours are measured. Never confirmed.
    name: '/admin/accounts, the delete confirmation over Manage, the username typed',
    session: 'coach',
    lane: 'accounts',
    reach: async (page) => {
      await openManagePopup(page, A11Y_STUDENT);
      // By its id: the popup's close question holds a destructive Discard too.
      await clickSettled(page, `${ACCOUNT_DIALOG} button[id^="delete-user-"]`);
      await expect(page.locator(ACCOUNT_CONFIRM)).toBeVisible();
      await expect(page.locator('dialog[open]')).toHaveCount(2);
      await page.locator('#delete-account-typed').fill(A11Y_STUDENT);
      await expect(page.locator('#delete-account-action')).toBeEnabled();
    },
    present: [
      ACCOUNT_DIALOG,
      `${ACCOUNT_CONFIRM} .confirm-explanation`,
      `${ACCOUNT_CONFIRM} #delete-account-typed`,
      '#delete-account-safe',
      '#delete-account-action',
    ],
  },
  {
    // "New claim link…" pressed on an account already set up: the question
    // open over Manage. Never confirmed. The admin's row, which the coach may
    // manage and which is set up by this file's fixture.
    name: '/admin/accounts, the new claim link confirmation over Manage',
    session: 'coach',
    lane: 'accounts',
    reach: async (page) => {
      await openManagePopup(page, a11yAdminCredentials.username);
      await clickSettled(page, `${ACCOUNT_DIALOG} .new-claim-link`);
      await expect(page.locator(ACCOUNT_CONFIRM)).toBeVisible();
      await expect(page.locator('dialog[open]')).toHaveCount(2);
    },
    present: [ACCOUNT_DIALOG, `${ACCOUNT_CONFIRM} .confirm-explanation`, '#account-claim-safe', '#account-claim-action'],
  },
  {
    // The coach's override (accounts-names spec): Manage's "Change…" opens
    // the name form over Manage, which shows a Name history row only after a
    // rename. The student is renamed once on its page, then the popup is
    // opened over Manage and left unsaved.
    name: '/admin/accounts, Manage with the name form open and a history',
    session: 'coach',
    lane: 'accounts',
    reach: async (page, scheme) => {
      const username = renamedStudent(scheme);
      await deleteAccountIfPresent(page, username);
      await createAccount(page, username, username, 'Student');
      const id = await openManagePage(page, username);
      await gotoSettled(page, `/admin/accounts/${id}/name`);
      await page.locator('#manage-name-field').fill(`${username} renamed`);
      await clickSettled(page, '#manage-name-save');
      await expect(manageStatus(page)).toContainText(`Changed the display name for '${username}'`);
      await openManagePopup(page, username);
      await expect(page.locator(`${ACCOUNT_DIALOG} #manage-name-history-list li`)).toHaveCount(1);
      await clickSettled(page, `${ACCOUNT_DIALOG} #manage-name-open-${id}`);
      await expect(page.locator(MANAGE_NAME_DIALOG)).toBeVisible();
      await expect(page.locator('dialog[open]')).toHaveCount(2);
    },
    present: [
      ACCOUNT_DIALOG,
      `${ACCOUNT_DIALOG} #manage-name-history-list li`,
      `${ACCOUNT_DIALOG} [id^="manage-name-value-"]`,
      MANAGE_NAME_DIALOG,
      'label[for="manage-name-field"]',
      '#manage-name-hint',
      '#manage-name-save',
      '#manage-name-cancel',
    ],
    undo: async (page, scheme) => deleteAccountIfPresent(page, renamedStudent(scheme)),
  },
  {
    // The name popup's refusal: a name another account holds. Never saved.
    name: '/admin/accounts, the name form over Manage refusing a name in use',
    session: 'coach',
    lane: 'accounts',
    reach: async (page) => {
      await openManagePopup(page, A11Y_STUDENT);
      await clickSettled(page, `${ACCOUNT_DIALOG} [id^="manage-name-open-"]`);
      await expect(page.locator(MANAGE_NAME_DIALOG)).toBeVisible();
      await page.locator('#manage-name-field').fill(a11yCoachCredentials.username);
      await clickSettled(page, '#manage-name-save');
      await expect(page.locator('#manage-name-summary')).toHaveText('That name is already in use. Choose another.');
    },
    present: [MANAGE_NAME_DIALOG, '#manage-name-summary', '#manage-name-field[aria-invalid="true"]', '#manage-name-field-error'],
  },
  {
    // Without JavaScript, /admin/accounts/<id>/name: the form in place of
    // the sections, with "No changes." nowhere (the sections are replaced).
    // Never saved.
    name: '/admin/accounts/<id>/name without JavaScript',
    session: 'coach',
    lane: 'accounts',
    scripted: false,
    reach: async (page) => {
      const id = await openManagePage(page, A11Y_STUDENT);
      await gotoSettled(page, `/admin/accounts/${id}/name`);
      await expect(page.locator('#manage-name-field')).toBeVisible();
    },
    present: ['#account-manage-heading', 'label[for="manage-name-field"]', '#manage-name-hint', '#manage-name-save', '#manage-name-cancel'],
  },
  {
    // Without JavaScript, /admin/accounts/<id>/delete: the same question in
    // place, asking for the username. Never confirmed.
    name: '/admin/accounts/<id>/delete without JavaScript',
    session: 'coach',
    lane: 'accounts',
    scripted: false,
    reach: async (page) => {
      const id = await openManagePage(page, A11Y_STUDENT);
      await gotoSettled(page, `/admin/accounts/${id}/delete`);
      await expect(page.locator('#delete-account-question')).toBeVisible();
    },
    present: [
      '.inline-confirmation #delete-account-question',
      '.inline-confirmation .confirm-explanation',
      'label[for="delete-account-typed"]',
      '#delete-account-safe',
      '#delete-account-action',
    ],
  },
  {
    // The same page's refusal, reached WITH scripts: a plain-HTML answer to
    // a post carries Wt's own <meta http-equiv="refresh"> (see the
    // /account/password refusal below), which axe calls a violation. With
    // scripts confirm.js holds the action disabled until the username is
    // typed, so the press is forged: the wrong text, the disabled attribute
    // removed, as a hand-made post would arrive. The server refuses it.
    name: '/admin/accounts/<id>/delete, the username refused',
    session: 'coach',
    lane: 'accounts',
    reach: async (page) => {
      const id = await openManagePage(page, A11Y_STUDENT);
      await gotoSettled(page, `/admin/accounts/${id}/delete`);
      const action = page.locator('#delete-account-action');
      await page.locator('#delete-account-typed').fill(A11Y_STUDENT.toUpperCase());
      await expect(action).toBeDisabled();
      await action.evaluate((button) => button.removeAttribute('disabled'));
      await clickSettled(page, action);
      await expect(page.locator('#delete-account-typed-error')).toHaveText('What you typed does not match.');
    },
    present: [
      '.inline-confirmation #delete-account-question',
      '#delete-account-typed[aria-invalid="true"]',
      '#delete-account-typed-error',
      '#delete-account-safe',
      '#delete-account-action',
    ],
  },
  {
    // Without JavaScript, /admin/accounts/<id>/claim-link for an account
    // already set up: the question in place. Never confirmed.
    name: '/admin/accounts/<id>/claim-link without JavaScript',
    session: 'coach',
    lane: 'accounts',
    scripted: false,
    reach: async (page) => {
      const id = await openManagePage(page, a11yAdminCredentials.username);
      await gotoSettled(page, `/admin/accounts/${id}/claim-link`);
      await expect(page.locator('#account-claim-question')).toBeVisible();
    },
    present: [
      '.inline-confirmation #account-claim-question',
      '.inline-confirmation .confirm-explanation',
      '#account-claim-safe',
      '#account-claim-action',
    ],
  },
  {
    // + Create account, submitted: the claim link and its QR in the popup.
    name: '/admin/accounts, the create popup with its claim link and QR',
    session: 'coach',
    lane: 'accounts',
    reach: async (page, scheme) => {
      const username = attendanceStudent('created', scheme);
      await gotoSettled(page, '/admin/accounts');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, '#accounts-create');
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await submitForm(
        page,
        [
          ['#new-user-username', username],
          ['#new-user-display-name', username],
        ],
        '#new-user-submit',
      );
      await expect(page.locator(`${ACCOUNT_DIALOG} .claim-link`)).toBeVisible();
    },
    present: [
      `${ACCOUNT_DIALOG} .claim-link`,
      `${ACCOUNT_DIALOG} #claim-qr svg[role="img"]`,
      `${ACCOUNT_DIALOG} #claim-qr svg[aria-label="QR code for this claim link"]`,
    ],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('created', scheme)),
  },
  {
    // The same popup after creating: the link with its Copy button.
    name: 'Accounts: claim link with Copy',
    session: 'coach',
    lane: 'accounts',
    reach: async (page, scheme) => {
      const username = attendanceStudent('copied', scheme);
      await gotoSettled(page, '/admin/accounts');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, '#accounts-create');
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await submitForm(
        page,
        [
          ['#new-user-username', username],
          ['#new-user-display-name', username],
        ],
        '#new-user-submit',
      );
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link-copy`)).toBeVisible();
    },
    present: ['#claim-link-copy'],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('copied', scheme)),
  },
  {
    // After Create account: the result view in place of the form.
    name: 'Accounts: created account result',
    session: 'coach',
    lane: 'accounts',
    reach: async (page, scheme) => {
      const username = attendanceStudent('result', scheme);
      await gotoSettled(page, '/admin/accounts');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, '#accounts-create');
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await submitForm(
        page,
        [
          ['#new-user-username', username],
          ['#new-user-display-name', username],
        ],
        '#new-user-submit',
      );
      await expect(page.locator('#account-created')).toBeVisible();
    },
    present: ['#account-created', '#account-create-another', '#account-created-manage'],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('result', scheme)),
  },
  {
    // The table narrowed by a role chip (its own address) and by typing.
    name: '/admin/accounts filtered to students and searched',
    session: 'coach',
    lane: 'accounts',
    reach: async (page) => {
      await gotoSettled(page, '/admin/accounts/role/student');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#accounts-search').pressSequentially(A11Y_STUDENT.slice(0, 8));
      await expect(accountRow(page, A11Y_STUDENT)).toBeVisible();
    },
    present: ['#accounts-chip-student.is-current', 'table.accounts-table', '#accounts-search'],
  },
  {
    // The Set up header's help button pressed: its bubble pinned on screen,
    // which exists only after a hover, a keyboard focus or a press.
    name: '/admin/accounts, the Set up help bubble pinned open',
    session: 'coach',
    lane: 'accounts',
    reach: async (page) => {
      await gotoSettled(page, '/admin/accounts');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#accounts-set-up-help-button').click();
      await expect(page.locator('#accounts-set-up-help-button')).toHaveAttribute('aria-expanded', 'true');
    },
    present: ['#accounts-set-up-help-button[aria-expanded="true"] .icon-tooltip'],
  },
  {
    // A search nobody matches: the table goes and says so.
    name: '/admin/accounts with a search that matches nobody',
    session: 'coach',
    lane: 'accounts',
    reach: async (page) => {
      await gotoSettled(page, '/admin/accounts/find/nobody-by-this-name');
      await expect(page.locator('#accounts-matches')).toHaveText('No accounts match.');
    },
    present: ['#accounts-matches', '#accounts-chip-all'],
  },
  {
    // Register terminal's popup (admin/terminals_view.cpp), open only once
    // its button is pressed: the name field, Cancel and Register.
    name: 'terminals screen with Register terminal\'s popup open',
    session: 'admin',
    lane: 'attendance',
    reach: async (page) => {
      await gotoSettled(page, '/attendance/terminals');
      await openRegisterTerminal(page);
    },
    present: [
      'dialog#terminal-dialog[open][aria-labelledby="terminal-dialog-title"]',
      'dialog#terminal-dialog[open] label[for="terminal-name"]',
      'dialog#terminal-dialog[open] #terminal-cancel',
      'dialog#terminal-dialog[open] #terminal-register',
    ],
  },
  {
    // The popup right after Register: the one-time key (admin/terminals_view
    // .cpp) exists only in it, with Copy and Done, and the terminal's row with
    // its Revoke button, behind it, only once one is registered.
    name: 'terminals screen with a freshly shown key',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      await registerTerminal(page, terminalFixtureName('key', scheme), { keepOpen: true });
    },
    present: [
      'dialog#terminal-dialog[open] #terminal-key-panel',
      'dialog#terminal-dialog[open] code#terminal-key',
      'dialog#terminal-dialog[open] #terminal-key-copy',
      'dialog#terminal-dialog[open] #terminal-key-done',
      '#terminals-table caption',
      '#terminals-table button.terminal-revoke',
    ],
    undo: async (page, scheme) => revokeTerminal(page, terminalFixtureName('key', scheme)),
  },
  {
    // Without JavaScript Register terminal stays in the page, and its key in
    // a panel above it, drawn only by the post that registered it.
    name: 'terminals screen without JavaScript with a freshly shown key',
    session: 'admin',
    lane: 'attendance',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      await gotoSettled(page, '/attendance/terminals');
      await page.locator('#terminal-name').fill(terminalFixtureName('plain key', scheme));
      await page.locator('#terminal-register').click();
      await expect(page.locator('#terminal-key')).not.toBeEmpty();
    },
    present: ['#terminal-key-panel h2', 'code#terminal-key', 'label[for="terminal-name"]', '#terminal-register'],
    undo: async (page, scheme) => revokeTerminal(page, terminalFixtureName('plain key', scheme)),
  },
  {
    // The refused-entries table exists only once a terminal has sent
    // something the site would not record: here, a clock reset to 1970 and
    // one an hour fast, posted with the fixture terminal's own key.
    name: 'terminals screen with refused entries',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const name = terminalFixtureName('refusals', scheme);
      const key = await registerTerminal(page, name);
      const response = await page.request.post('/attendance/terminal', {
        headers: { Authorization: `Bearer ${key}`, 'Content-Type': 'application/json' },
        data: JSON.stringify({
          roster_after: 0,
          entries: [
            { id: randomUUID(), number: '123400', at: '1970-01-01T00:00:07Z' },
            { id: randomUUID(), number: '123400', at: new Date(Date.now() + 3_600_000).toISOString() },
          ],
        }),
      });
      expect(response.status()).toBe(200);
      await gotoSettled(page, '/attendance/terminals');
      await expect(page.locator('#refusals-table .refusal-row', { hasText: name })).toHaveCount(2);
    },
    present: ['#refusals-table caption', '#refusals-table .refusal-row .refusal-reason', '#terminals-table'],
    undo: async (page, scheme) => revokeTerminal(page, terminalFixtureName('refusals', scheme)),
  },
  {
    // Revoke's question, asked in the screen's popup only after Revoke is
    // pressed.
    name: 'terminals screen asking to confirm a revoke',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const name = terminalFixtureName('confirm', scheme);
      await registerTerminal(page, name);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, page.getByRole('button', { name: `Revoke ${name}`, exact: true }));
      await expect(page.locator('dialog#terminal-confirm[open]')).toBeVisible();
    },
    present: [
      'dialog#terminal-confirm[open][aria-labelledby="terminal-confirm-title"]',
      'dialog#terminal-confirm[open] .confirm-explanation',
      'dialog#terminal-confirm[open] #terminal-revoke-safe',
      'dialog#terminal-confirm[open] #terminal-revoke-action',
    ],
    undo: async (page, scheme) => revokeTerminal(page, terminalFixtureName('confirm', scheme)),
  },
  {
    // Register terminal pressed with no name: the field's error and the
    // screen's summary exist only after the refusal.
    name: 'terminals screen refusing a terminal with no name',
    session: 'admin',
    lane: 'attendance',
    reach: async (page) => {
      await gotoSettled(page, '/attendance/terminals');
      await openRegisterTerminal(page);
      await clickSettled(page, '#terminal-register');
      await expect(page.locator('#terminal-name-error')).not.toBeEmpty();
    },
    present: [
      'dialog#terminal-dialog[open] #terminal-dialog-summary',
      '#terminal-name[aria-describedby="terminal-name-error"]',
      '#terminal-name-error',
    ],
  },
  {
    // The coach table (/attendance), with a row: drawn only once someone has
    // entries in the range. Seen by the coach, who holds view_attendance but
    // not edit_attendance; planted by the admin.
    name: 'coach attendance table',
    session: 'coach',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await asAdmin(page, (admin) =>
        plantAttendanceRecord(admin, attendanceStudent('table', scheme)),
      );
      await gotoSettled(page, `/attendance${planted.range}/sort/hours-desc`);
      await expect(page.locator(`#attendance-row-${planted.id}`)).toBeVisible();
    },
    present: [
      '#students-table caption',
      '#students-table th[aria-sort="descending"] a#sort-hours',
      '#students-table a#sort-name',
      '#students-table .attendance-row th[scope="row"] a',
      'nav[aria-label="Attendance views"] a[aria-current="page"]',
      'label[for="range-from"]',
      '#range-season',
    ],
    undo: async (page, scheme) => asAdmin(page, (admin) => deleteAttendanceStudent(admin, attendanceStudent('table', scheme))),
  },
  {
    // Team by day with the table open: the /days form a chart bar links to.
    // The chart and the two tables exist only once someone came in the
    // range, and the per-day table is collapsed (hidden, unscanned) unless
    // opened. A bar is keyboard-focused so its tooltip shows.
    name: 'Team by day with the table open',
    session: 'coach',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await asAdmin(page, (admin) =>
        plantAttendanceRecord(admin, attendanceStudent('by-day', scheme)),
      );
      await gotoSettled(page, `/attendance/by-day${planted.range}/days`);
      await expect(page.locator(`#by-day-count-${planted.forgotten}`)).toBeVisible();
      const bar = page.locator(`#by-day-chart a.chart-bar[href$="#day-${planted.forgotten}"]`);
      await bar.focus();
      await page.keyboard.press('Shift+Tab');
      await page.keyboard.press('Tab');
      await expect(bar).toBeFocused();
    },
    present: [
      '#by-day-chart .chart[role="group"][aria-label]',
      '#by-day-chart a.chart-bar:focus .icon-tooltip',
      '#by-day-chart .chart-y',
      '#by-day-chart .chart-months span',
      '#by-day-chart-legend .chart-swatch-weekend',
      '#by-day-days-holder > details[open] > summary',
      '#by-day-table caption',
      '#by-day-table th[scope="row"]',
      '#weekday-table caption',
      '#weekday-average-monday',
    ],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAttendanceStudent(admin, attendanceStudent('by-day', scheme))),
  },
  {
    // A record with a forgotten sign-out and a set-aside entry, as the coach
    // sees it (no correction controls), with "Show each day" open: the
    // record's /days form, which the calendar's squares and the bell link to.
    // Closed, every day in it is hidden and unscanned.
    name: "a student's record with Show each day open",
    session: 'coach',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await asAdmin(page, (admin) =>
        plantAttendanceRecord(admin, attendanceStudent('record', scheme)),
      );
      await gotoSettled(page, `/attendance/student/${planted.id}${planted.range}/days`);
      await expect(page.locator(`#day-${planted.forgotten}`)).toContainText('never signed out');
      await expect(page.locator('.record-correct')).toHaveCount(0);
    },
    present: [
      '#record-day-list > details[open] > summary',
      '.record-day h3',
      '.record-visit',
      '.record-hours-unknown',
      '.record-entry s',
      '.record-set-aside',
      '#record-totals .record-figure-value',
      '#record-calendar .cal[role="group"][aria-label]',
      '#record-calendar a.cal-square.cal-forgot',
      '#record-calendar-legend',
      '#record-back',
    ],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAttendanceStudent(admin, attendanceStudent('record', scheme))),
  },
  {
    // The calendar with the two squares only some days have: a forgotten
    // sign-out (striped) and an open visit today (here now, an outline), the
    // latter keyboard-focused so its tooltip shows. The admin plants the
    // student and adds an arrival a minute ago; the coach looks.
    name: 'the record of a student with a forgotten sign-out and an open visit today',
    session: 'coach',
    lane: 'attendance',
    //
    // The arrival is "a minute ago, today" as the server reckons it, so it
    // is read off the clock AFTER the planting (an account and two
    // corrections, tens of seconds under load), never before it: computed
    // first, a midnight passing during the planting made it "yesterday
    // 11:58 pm", which the server calls "never signed out". And the whole
    // state is skipped near midnight in Chicago (23:50 to 00:05), so the
    // seconds left after the arrival is read cannot cross it either.
    reach: async (page, scheme) => {
      test.skip(nearChicagoMidnight(new Date()), 'too close to midnight in Chicago');
      const planted = await asAdmin(page, async (admin) => {
        const record = await plantAttendanceRecord(admin, attendanceStudent('here-now', scheme));
        const now = new Date();
        test.skip(nearChicagoMidnight(now), 'reached the midnight window while planting');
        await addOnDayPage(admin, record.id, chicagoDay(now), chicagoClock(new Date(now.getTime() - 60_000)));
        await expect(admin.locator('#correct-now')).toContainText('still signed in');
        return record;
      });
      await gotoSettled(page, `/attendance/student/${planted.id}${planted.range}`);
      const here = page.locator('#record-calendar a.cal-square.cal-here-now');
      await expect(here).toBeVisible();
      await here.focus();
      await page.keyboard.press('Shift+Tab');
      await page.keyboard.press('Tab');
      await expect(here).toBeFocused();
    },
    present: [
      '#record-calendar a.cal-square.cal-here-now .icon-tooltip',
      '#record-calendar a.cal-square.cal-forgot',
      '#record-calendar .cal[role="group"][aria-label]',
      '#record-calendar-legend .cal-here-now',
      '#record-day-list > details > summary',
    ],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAttendanceStudent(admin, attendanceStudent('here-now', scheme))),
  },
  {
    // The same record for a holder of edit_attendance: "Correct this day" on
    // each day, "Add a missing day", and the correction log, none of which a
    // coach without the grant is shown.
    name: 'correction controls',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await plantAttendanceRecord(page, attendanceStudent('controls', scheme));
      await gotoSettled(page, `/attendance/student/${planted.id}${planted.range}/days`);
      await expect(page.locator(`#correct-${planted.forgotten}`)).toBeVisible();
      // The corrections, collapsed under their count until opened.
      await page.locator('#correction-log summary').click();
      await expect(page.locator('#correction-log > details')).toHaveAttribute('open', /.*/);
    },
    present: [
      `button.record-correct[aria-describedby$="-heading"]`,
      '#add-missing-day',
      '#correction-log caption',
    ],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('controls', scheme)),
  },
  {
    // "Correct this day", pressed: the popup, titled with the day, listing
    // its sign-ins and sign-outs with "Set aside…" on each, and the add form.
    name: 'the correction popup open on a day',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await plantAttendanceRecord(page, attendanceStudent('popup', scheme));
      await openCorrection(page, planted, planted.forgotten);
    },
    present: [
      CORRECT_DIALOG,
      '#correct-dialog-title',
      '#correct-now',
      '#correct-entries-heading',
      'li.correct-entry button[aria-expanded="false"][aria-describedby]',
      'label[for="correct-add-time"]',
      '#correct-add-time[type="time"]',
      '#correct-add',
    ],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('popup', scheme)),
  },
  {
    // One row's "Set aside…" open: its reason field, Set aside and Cancel,
    // and what the day becomes without that entry. Pressed with the reason
    // empty, so the field's error and the popup's own alert show too.
    name: 'the correction popup with a Set aside row open and refused without a reason',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await plantAttendanceRecord(page, attendanceStudent('void-row', scheme));
      await openCorrection(page, planted, planted.forgotten);
      await clickSettled(page, page.locator('li.correct-entry').first().getByRole('button', { name: 'Set aside…' }));
      await expect(page.locator('.correct-void').first()).toBeVisible();
      await clickSettled(page, page.locator('.correct-void').first().getByRole('button', { name: 'Set aside', exact: true }));
      await expect(page.locator('#correct-dialog-summary')).toHaveText('Give a reason for setting this aside.');
    },
    present: [
      CORRECT_DIALOG,
      '#correct-dialog-summary',
      'li.correct-entry button[aria-expanded="true"]',
      '.correct-void label',
      '.correct-void input[aria-invalid="true"]',
      '.correct-void .field-error:not(:empty)',
      '[id^="correct-void-after-"]',
      '[id^="correct-void-cancel-"]',
    ],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('void-row', scheme)),
  },
  {
    // The add form's preview, warning that the time leaves a sign-in that
    // never signs out: on the day whose only entry was set aside, any time
    // does.
    name: 'the correction popup previewing an addition, with its warning',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await plantAttendanceRecord(page, attendanceStudent('preview', scheme));
      await openCorrection(page, planted, planted.setAside);
      await setForm(page, [['#correct-add-time', '16:00']]);
      await expect(page.locator('#correct-add-warning')).toHaveText(
        'This leaves the day with a sign-in that never signs out.',
      );
    },
    present: [
      CORRECT_DIALOG,
      '#correct-add-preview[aria-live="polite"]',
      '#correct-add-after',
      '#correct-add-warning',
      'li.correct-entry s',
      '.correct-entry-reason',
    ],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('preview', scheme)),
  },
  {
    // A refused addition inside the popup: no time given. The field's error
    // and the popup's alert exist only after the press; nothing is added.
    name: 'the correction popup refusing an addition with no time',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await plantAttendanceRecord(page, attendanceStudent('refused', scheme));
      await openCorrection(page, planted, planted.forgotten);
      await clickSettled(page, '#correct-add');
      await expect(page.locator('#correct-dialog-summary')).toContainText('Nothing was added');
    },
    present: [
      CORRECT_DIALOG,
      '#correct-dialog-summary',
      '#correct-add-time[aria-invalid="true"]',
      '#correct-add-time-error:not(:empty)',
    ],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('refused', scheme)),
  },
  {
    // "Add a missing day", pressed: the same popup with its date field first.
    name: 'the Add a missing day popup',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await plantAttendanceRecord(page, attendanceStudent('missing-day', scheme));
      await gotoSettled(page, `/attendance/student/${planted.id}${planted.range}`);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, '#add-missing-day');
      await expect(page.locator('dialog#correct-dialog[open]')).toBeVisible();
    },
    present: [CORRECT_DIALOG, 'label[for="correct-date"]', '#correct-date[type="date"]'],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('missing-day', scheme)),
  },
  {
    // The day page, which a browser without JavaScript corrects on (the
    // record's "Correct this day" is a link to it there): every row's Set
    // aside form open, with what the day becomes, a set-aside entry struck
    // through, the add form, and the link back.
    name: 'the day page for correcting a day without JavaScript',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await plantAttendanceRecord(page, attendanceStudent('day-page', scheme));
      // A second entry on the set-aside day, so the page has a row of each.
      await addOnDayPage(page, planted.id, planted.setAside, '17:00');
    },
    present: [
      '.correct-page h2',
      '#correct-back',
      '#correct-now',
      '.correct-void label',
      '[id^="correct-void-after-"]',
      'li.correct-entry s',
      'label[for="correct-add-time"]',
      '#correct-add',
    ],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('day-page', scheme)),
  },
  {
    // The day page's first step of Add, which a browser without JavaScript
    // sees instead of a live preview: what the day becomes, with its
    // warning (the set-aside day has nothing counted, so any time leaves a
    // sign-in open), and Confirm. Nothing is saved.
    name: "the day page's Add showing what the day becomes, before Confirm",
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await plantAttendanceRecord(page, attendanceStudent('page-preview', scheme));
      await gotoSettled(page, `/attendance/student/${planted.id}/day/${planted.setAside}`);
      await submitForm(page, [['#correct-add-time', '16:00']], '#correct-add');
      await expect(page.locator('#correct-add-warning')).toHaveText(
        'This leaves the day with a sign-in that never signs out.',
      );
    },
    present: [
      '#correct-add-preview',
      '#correct-add-after',
      '#correct-add-warning',
      '#correct-add-confirm[aria-describedby="correct-add-after correct-add-warning"]',
    ],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('page-preview', scheme)),
  },
  {
    // The day page without a day: its date field and Continue.
    name: 'the day page asking for a day',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const planted = await plantAttendanceRecord(page, attendanceStudent('ask-day', scheme));
      await gotoSettled(page, `/attendance/student/${planted.id}/day`);
    },
    present: ['.correct-page h2', 'label[for="correct-date"]', '#correct-date[type="date"]', '#correct-continue'],
    undo: async (page, scheme) => deleteAttendanceStudent(page, attendanceStudent('ask-day', scheme)),
  },
  {
    // The range form's refusal on the coach table: a range that ends before
    // it starts gets the To field's error and the screen's alert, and the
    // range shown does not change. Only after pressing Show.
    name: 'coach table range refused as ending before it starts',
    session: 'coach',
    lane: 'attendance',
    reach: async (page) => {
      await gotoSettled(page, '/attendance/');
      const today = chicagoDay(new Date());
      await submitForm(
        page,
        [
          ['#range-from', today],
          ['#range-to', daysBefore(today, 7)],
        ],
        '#range-show',
      );
      await expect(page.locator('#attendance-summary')).toContainText('that range ends before it starts');
    },
    present: ['#attendance-summary', '#range-to[aria-invalid="true"]', '#range-to-error', 'label[for="range-to"]'],
  },
  {
    // A student's own record, "Your attendance", as the student reaches it:
    // from /attendance/me, with their member link's Attendance marked
    // current. The admin plants the student; they claim and sign in here.
    name: "a student's own record",
    session: 'signed out',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const username = attendanceStudent('own', scheme);
      const planted = await asAdmin(page, (admin) => plantAttendanceRecord(admin, username));
      expect(planted.claim, `no claim link shown for ${username}`).toMatch(CLAIM_LINK);
      await claimAccount(page, planted.claim, A11Y_BELL_STUDENT_PASSWORD, { spentAfterPendingIsClaimed: true });
      await signIn(page, { username, password: A11Y_BELL_STUDENT_PASSWORD });
      await gotoSettled(page, '/attendance/me');
      await expect(page).toHaveURL(new RegExp(`/attendance/student/${planted.id}$`));
      // Then a DIRECT load of the record's own path, which is what is
      // scanned: the redirect above is an internal-path change, and scanning
      // after one reports the FALSE `region` violation on the site-wide
      // skip-link that the task-editor state's comment describes. The link
      // must say aria-current on the direct load too.
      await gotoSettled(page, `/attendance/student/${planted.id}`);
      await expect(page.getByRole('heading', { level: 2, name: 'Your attendance' })).toBeVisible();
      await expect(
        page.getByRole('navigation', { name: 'Member' }).getByRole('link', { name: 'Attendance' }),
      ).toHaveAttribute('aria-current', 'page');
    },
    present: [
      '#record-totals',
      'nav.member-area a[aria-current="page"]',
      'label[for="range-from"]',
      '#record-calendar a.cal-square',
      '#record-day-list > details:not([open]) > summary',
    ],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAttendanceStudent(admin, attendanceStudent('own', scheme))),
  },
  {
    // The Schedules tab (attendance/schedules_view.cpp) with a schedule in
    // its table: the table and its caption exist only once there is one.
    name: 'the schedules list',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      await letteringSchedule(page, 'list', scheme, { meetings: false, assign: false });
      await gotoSettled(page, '/attendance/schedules');
      await expect(page.getByRole('link', { name: letteringName('list', scheme), exact: true })).toBeVisible();
    },
    present: ['#attendance-tab-schedules[aria-current="page"]', 'table caption', '#attendance-schedule-new-open'],
    undo: async (page, scheme) => removeLettering(page, 'list', scheme),
  },
  {
    // "+ New schedule", pressed: the popup with its name and threshold.
    // Nothing is created.
    name: 'the New schedule popup',
    session: 'admin',
    lane: 'attendance',
    reach: async (page) => {
      await gotoSettled(page, '/attendance/schedules');
      await openSchedulePopup(page, '#attendance-schedule-new-open');
      await expect(page.locator('#attendance-schedule-name')).toBeFocused();
    },
    present: [
      'dialog#attendance-schedule-dialog[open]',
      'label[for="attendance-schedule-name"]',
      '#attendance-schedule-threshold',
      '#attendance-schedule-create',
    ],
  },
  {
    // A schedule with meetings and an assigned student, its Students tab: At
    // risk opened (drawn closed: the student Can't reach, nobody is Close),
    // its counts in the summary, the at-risk table and its standing pill, and
    // the Students table, each drawn only once there is something in it.
    name: 'a schedule page',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'page', scheme);
      await openScheduleFold(page, 'attendance-at-risk-fold');
      await expect(page.locator(`#attendance-at-risk-${made.student}`)).toBeVisible();
    },
    present: [
      '#attendance-schedule-heading',
      '#attendance-schedule-tab-students[aria-current="page"]',
      '#attendance-at-risk-fold > details[open] #attendance-at-risk-heading',
      '#attendance-at-risk-counts .lettering-standing',
      '#attendance-at-risk table caption',
      '#attendance-at-risk table .lettering-standing',
      '#attendance-students table caption',
    ],
    undo: async (page, scheme) => removeLettering(page, 'page', scheme),
  },
  {
    // The same schedule's Dates tab: a month of meetings.
    name: "a schedule's Dates tab",
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      await letteringSchedule(page, 'dates', scheme, { assign: false, tab: 'dates' });
      await expect(page.locator('#attendance-meetings h4').first()).toBeVisible();
    },
    present: [
      '#attendance-schedule-heading',
      '#attendance-schedule-tab-dates[aria-current="page"]',
      '#attendance-pattern-open',
      '#attendance-meetings h4',
      // Today's month is drawn open, with no meeting today: its row says so.
      '#attendance-meetings-today',
    ],
    undo: async (page, scheme) => removeLettering(page, 'dates', scheme),
  },
  {
    // The Dates tab with an extra-credit window today and no meeting: the
    // window's row is today's (tinted, tagged Today), and no "Today — no
    // meeting" row is drawn in its place.
    name: "a schedule's Dates tab with a window today",
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'window-today', scheme, {
        meetings: false,
        assign: false,
        tab: 'dates',
      });
      const today = chicagoDay(new Date());
      await addExtraCredit(page, today, '10:00', '11:00');
      await gotoSettled(page, `/attendance/schedules/${made.id}/dates`);
      await openScheduleFold(page, `attendance-meetings-${today.slice(0, 7)}-fold`);
      await expect(page.locator('#attendance-meetings-today')).toHaveCount(0);
    },
    present: [
      '#attendance-meetings tr[id^="attendance-extra-"].attendance-meeting-today .attendance-today-tag',
      '#attendance-meetings tr[id^="attendance-extra-"].attendance-meeting-today .attendance-extra-tag',
    ],
    undo: async (page, scheme) => removeLettering(page, 'window-today', scheme),
  },
  {
    // A past month on the Dates tab, drawn closed and opened by its summary:
    // its count beside the month and its meetings' table.
    name: "a schedule's past month opened",
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'past-month', scheme, {
        meetings: false,
        assign: false,
        tab: 'dates',
      });
      const day = daysBefore(chicagoDay(new Date()), 45);
      await addMeeting(page, day, '15:00', '18:00');
      await gotoSettled(page, `/attendance/schedules/${made.id}/dates`);
      const fold = `attendance-meetings-${day.slice(0, 7)}-fold`;
      await expect(page.locator(`#${fold} > details`)).not.toHaveAttribute('open', /.*/);
      await openScheduleFold(page, fold);
    },
    present: [
      '#attendance-meetings details[open] h4',
      '#attendance-meetings details[open] .attendance-fold-count',
      '#attendance-meetings details[open] table caption',
    ],
    undo: async (page, scheme) => removeLettering(page, 'past-month', scheme),
  },
  {
    // A student's /notifications with the Attendance group: the lettering
    // fixture's sign-in two days ago, never signed out, worded and linked as
    // in the bell. The admin plants; the student claims and signs in here.
    name: '/notifications with the Attendance group',
    session: 'signed out',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const today = chicagoDay(new Date());
      // A notice is the current school year's (1 August to 31 July).
      const schoolYear = (day: string) => Number(day.slice(0, 4)) - (Number(day.slice(5, 7)) >= 8 ? 0 : 1);
      test.skip(schoolYear(daysBefore(today, 2)) !== schoolYear(today), 'two days ago was last school year');
      const made = await asAdmin(page, (admin) => letteringSchedule(admin, 'notices', scheme));
      expect(made.claim, `no claim link shown for ${made.username}`).toMatch(CLAIM_LINK);
      await claimAccount(page, made.claim, A11Y_BELL_STUDENT_PASSWORD, { spentAfterPendingIsClaimed: true });
      await signIn(page, { username: made.username, password: A11Y_BELL_STUDENT_PASSWORD });
      await gotoSettled(page, '/notifications');
      await expect(page.locator('#notifications-attendance-heading')).toHaveText('Attendance');
    },
    present: [
      'h2#notifications-attendance-heading',
      // A notice's row: a link in the group's list, named by its day, never
      // the group's heading.
      '#notifications-attendance li > a[id^="notifications-attendance-"]:not([id$="-heading"])',
    ],
    undo: removeLetteringAsAdmin('notices'),
  },
  {
    // A schedule whose one meeting has ended with the student there
    // throughout: Met, the solid pill with its hidden check, in At risk's
    // summary and, opened, in its table.
    name: 'a schedule page with a Met student',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'met', scheme, { meetings: false, assign: false });
      const day = daysBefore(chicagoDay(new Date()), 3);
      await addMeeting(page, day, '15:00', '18:00');
      await assignStudent(page, made.student, day);
      await addOnDayPage(page, made.student, day, '14:50');
      await addOnDayPage(page, made.student, day, '18:10');
      await gotoSettled(page, `/attendance/schedules/${made.id}`);
      await expect(page.locator('#attendance-at-risk-counts')).toContainText('1 Met');
      await openScheduleFold(page, 'attendance-at-risk-fold');
      await expect(page.locator(`#attendance-at-risk-${made.student} .lettering-standing-met`)).toBeVisible();
    },
    present: [
      '#attendance-at-risk-counts .lettering-standing-met',
      '#attendance-at-risk table .lettering-standing-met .lettering-standing-check[aria-hidden="true"]',
    ],
    undo: async (page, scheme) => removeLettering(page, 'met', scheme),
  },
  {
    // Add meetings from a pattern, past Next: the weekday switches and the
    // count of what Add would add. Nothing is added.
    name: 'the pattern popup, its count shown',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      await letteringSchedule(page, 'pattern', scheme, { meetings: false, assign: false, tab: 'dates' });
      await openSchedulePopup(page, '#attendance-pattern-open');
      const today = chicagoDay(new Date());
      await setForm(page, [
        ['#attendance-pattern-day-mon', { checked: true }],
        ['#attendance-pattern-day-wed', { checked: true }],
        ['#attendance-pattern-start', '15:00'],
        ['#attendance-pattern-end', '18:00'],
        ['#attendance-pattern-first', daysBefore(today, -7)],
        ['#attendance-pattern-last', daysBefore(today, -35)],
      ]);
      await clickSettled(page, '#attendance-pattern-next');
      await expect(page.locator('#attendance-pattern-count')).toContainText('This adds');
    },
    present: [
      'fieldset#attendance-pattern-days',
      '[id^="attendance-pattern-day-"][role="switch"]',
      '#attendance-pattern-count',
      '#attendance-pattern-add',
    ],
    undo: async (page, scheme) => removeLettering(page, 'pattern', scheme),
  },
  {
    // Next pressed with no day ticked: the popup's own alert and the days'
    // error, only after the refusal.
    name: 'a refused pattern',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      await letteringSchedule(page, 'pattern-refused', scheme, { meetings: false, assign: false, tab: 'dates' });
      await openSchedulePopup(page, '#attendance-pattern-open');
      await clickSettled(page, '#attendance-pattern-next');
      await expect(page.locator('#attendance-schedule-dialog-summary')).not.toBeEmpty();
    },
    present: ['#attendance-schedule-dialog-summary[role="alert"]', '#attendance-pattern-days'],
    undo: async (page, scheme) => removeLettering(page, 'pattern-refused', scheme),
  },
  {
    // Add one meeting, overlapping one already on that day: refused on
    // Starts at, naming the meeting it runs into.
    name: "one meeting's popup, an overlap refused",
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'overlap', scheme, { assign: false, tab: 'dates' });
      await openSchedulePopup(page, '#attendance-meeting-new-open');
      await setForm(page, [
        ['#attendance-meeting-date', made.meetingDay],
        ['#attendance-meeting-start', '17:00'],
        ['#attendance-meeting-end', '19:00'],
      ]);
      await clickSettled(page, '#attendance-meeting-add');
      await expect(page.locator('#attendance-meeting-start-error')).toContainText('overlaps another meeting');
    },
    present: [SCHEDULE_DIALOG, '#attendance-meeting-start[aria-invalid="true"]', '#attendance-meeting-add'],
    undo: async (page, scheme) => removeLettering(page, 'overlap', scheme),
  },
  {
    // A meeting's Remove, pressed: the schedule's question over the page,
    // safe answer first. Never answered.
    name: "a meeting's Remove question",
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'meeting-remove', scheme, { assign: false, tab: 'dates' });
      // Its month may be the last one (early in a month), drawn closed.
      await openScheduleFold(page, `attendance-meetings-${made.meetingDay.slice(0, 7)}-fold`);
      await askScheduleQuestion(page, `#attendance-meeting-${made.meeting}-remove`);
      await expect(page.locator('#attendance-meeting-remove-safe')).toBeFocused();
    },
    present: [
      SCHEDULE_CONFIRM,
      '#attendance-meeting-remove-explanation',
      '#attendance-meeting-remove-safe',
      '#attendance-meeting-remove-action',
    ],
    undo: async (page, scheme) => removeLettering(page, 'meeting-remove', scheme),
  },
  {
    // Assign students…, pressed: a switch per student not yet assigned and
    // the from date with its hint. Nothing is assigned.
    name: 'the Assign students popup',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'assign', scheme, { meetings: false, assign: false });
      await openSchedulePopup(page, '#attendance-assign-open');
      await expect(page.locator(`#attendance-assign-student-${made.student}`)).toBeVisible();
    },
    present: [
      '#attendance-assign-list',
      '#attendance-assign-list legend',
      '[id^="attendance-assign-student-"][role="switch"]',
      '#attendance-assign-from[aria-describedby]',
      '#attendance-assign-from-hint',
      '#attendance-assign-save',
    ],
    undo: async (page, scheme) => removeLettering(page, 'assign', scheme),
  },
  {
    // A student's Change…, pressed: their from date alone. Nothing is saved.
    name: 'the Change from date popup',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'change-from', scheme, { meetings: false });
      await openSchedulePopup(page, `#attendance-assigned-${made.student}-change`);
      await expect(page.locator('#attendance-assigned-from')).toBeFocused();
    },
    present: [SCHEDULE_DIALOG, 'label[for="attendance-assigned-from"]', '#attendance-assigned-from', '#attendance-assigned-save'],
    undo: async (page, scheme) => removeLettering(page, 'change-from', scheme),
  },
  {
    // A student's Remove, pressed from the Students table: the question,
    // safe answer first. Never answered.
    name: "a student's Remove question",
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'student-remove', scheme, { meetings: false });
      await askScheduleQuestion(page, `#attendance-assigned-${made.student}-remove`);
      await expect(page.locator('#attendance-assignment-remove-safe')).toBeFocused();
    },
    present: [
      SCHEDULE_CONFIRM,
      '#attendance-assignment-remove-explanation',
      '#attendance-assignment-remove-safe',
      '#attendance-assignment-remove-action',
    ],
    undo: async (page, scheme) => removeLettering(page, 'student-remove', scheme),
  },
  {
    // Delete schedule…, pressed: the question in the spec's words. Never
    // answered.
    name: "Delete schedule's question",
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      await letteringSchedule(page, 'delete', scheme, { meetings: false, assign: false });
      await askScheduleQuestion(page, '#attendance-schedule-delete-open');
      await expect(page.locator('#attendance-schedule-delete-safe')).toBeFocused();
    },
    present: [SCHEDULE_CONFIRM, '#attendance-schedule-delete-safe', '#attendance-schedule-delete-action'],
    undo: async (page, scheme) => removeLettering(page, 'delete', scheme),
  },
  {
    // A student's record, as a holder of edit_attendance sees it, with a
    // lettering card: its figures, the running chart in its region, the
    // standing pill, a Correct… on the meeting with the forgotten sign-out
    // and "Show all N meetings" (closed).
    name: 'a record with a lettering card',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'card', scheme);
      await gotoSettled(page, `/attendance/student/${made.student}`);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(page.locator(`#lettering-${made.id}-heading`)).toHaveText(`Lettering: ${made.name}`);
    },
    present: [
      '.lettering-card',
      '.lettering-chart',
      '[role="region"][aria-labelledby$="-chart-heading"]',
      '[id$="-standing"]',
      '[id*="-correct-"]',
      '[id^="lettering-"][id$="-all"] details',
    ],
    undo: async (page, scheme) => removeLettering(page, 'card', scheme),
  },
  {
    // Add extra credit…, pressed on the Dates tab: the day and its times.
    // Nothing is added.
    name: 'the extra-credit popup',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      await letteringSchedule(page, 'extra-popup', scheme, { meetings: false, assign: false, tab: 'dates' });
      await openSchedulePopup(page, '#attendance-extra-new-open');
      await expect(page.locator('#attendance-extra-date')).toBeFocused();
    },
    present: [
      SCHEDULE_DIALOG,
      'label[for="attendance-extra-date"]',
      'label[for="attendance-extra-start"]',
      'label[for="attendance-extra-end"]',
      '#attendance-extra-save',
    ],
    undo: async (page, scheme) => removeLettering(page, 'extra-popup', scheme),
  },
  {
    // A Dates month holding extra-credit windows beside the meetings: one
    // tagged Extra credit, and one a meeting added later covers, with its
    // note; the month's count names both kinds.
    name: 'a Dates month holding extra credit',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'extra-dates', scheme, { assign: false, tab: 'dates' });
      const today = chicagoDay(new Date());
      const yesterday = daysBefore(today, 1);
      const covered = daysBefore(today, -6);
      await addExtraCredit(page, yesterday, '10:00', '11:00');
      await addExtraCredit(page, covered, '10:00', '11:00');
      await addMeeting(page, covered, '09:00', '12:00');
      await gotoSettled(page, `/attendance/schedules/${made.id}/dates`);
      for (const day of [yesterday, covered]) {
        await openScheduleFold(page, `attendance-meetings-${day.slice(0, 7)}-fold`);
      }
      await expect(page.locator('#attendance-meetings .attendance-extra-note')).toBeVisible();
    },
    present: [
      '#attendance-meetings tr[id^="attendance-extra-"] .attendance-extra-tag',
      '#attendance-meetings .attendance-extra-note',
      '#attendance-meetings details[open] .attendance-fold-count',
      '[id^="attendance-extra-"][id$="-edit"]',
      '[id^="attendance-extra-"][id$="-remove"]',
    ],
    undo: async (page, scheme) => removeLettering(page, 'extra-dates', scheme),
  },
  {
    // A record whose lettering card counts extra credit: the window's row
    // in Recent meetings with its Correct…, the "Includes …" line and the
    // chart's legend line.
    name: 'a record with extra credit on its lettering card',
    session: 'admin',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await letteringSchedule(page, 'extra-card', scheme);
      const yesterday = daysBefore(chicagoDay(new Date()), 1);
      await addExtraCredit(page, yesterday, '10:00', '11:00');
      await addOnDayPage(page, made.student, yesterday, '10:00');
      await addOnDayPage(page, made.student, yesterday, '11:00');
      await gotoSettled(page, `/attendance/student/${made.student}`);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(page.locator(`#lettering-${made.id}-extra`)).toHaveText('Includes 1 h of extra credit.');
    },
    present: ['[id^="lettering-"][id$="-extra"]', '[id*="-correct-extra-"]', '.lettering-chart'],
    undo: async (page, scheme) => removeLettering(page, 'extra-card', scheme),
  },
  {
    // The student's own record with Lettering requirements opened: drawn
    // closed on every visit, so only a press shows the card and the note.
    // The admin plants; the student claims and signs in here.
    name: "a student's record, Lettering requirements opened",
    session: 'signed out',
    lane: 'attendance',
    reach: async (page, scheme) => {
      const made = await asAdmin(page, (admin) => letteringSchedule(admin, 'own', scheme));
      expect(made.claim, `no claim link shown for ${made.username}`).toMatch(CLAIM_LINK);
      await claimAccount(page, made.claim, A11Y_BELL_STUDENT_PASSWORD, { spentAfterPendingIsClaimed: true });
      await signIn(page, { username: made.username, password: A11Y_BELL_STUDENT_PASSWORD });
      await gotoSettled(page, '/attendance/me');
      await expect(page).toHaveURL(new RegExp(`/attendance/student/${made.student}$`));
      // A direct load of the record, as "a student's own record" scans: a
      // scan after the internal-path change reports the false `region`.
      await gotoSettled(page, `/attendance/student/${made.student}`);
      const fold = page.locator('#lettering details.record-lettering');
      await expect(fold).not.toHaveAttribute('open', /.*/);
      await fold.locator('> summary').click();
      await expect(fold).toHaveAttribute('open', /.*/);
    },
    present: ['#lettering details[open]', '#lettering-note', '.lettering-card'],
    undo: removeLetteringAsAdmin('own'),
  },
  {
    // The schedule page without JavaScript, its Students tab: every popup's
    // opener a link to its page, Delete schedule… a post.
    name: 'a schedule page without scripts',
    session: 'admin',
    lane: 'attendance',
    scripted: false,
    reach: async (page, scheme) => {
      const made = await asAdmin(page, (admin) => letteringSchedule(admin, 'plain', scheme));
      await gotoSettled(page, `/attendance/schedules/${made.id}`);
      await expect(page.locator('#attendance-schedule-heading')).toHaveText(made.name);
    },
    present: ['#attendance-schedule-delete-open', '#attendance-assign-open', '#attendance-students table caption'],
    undo: removeLetteringAsAdmin('plain'),
  },
  {
    // Its Dates tab without JavaScript: the meetings' openers links to their
    // pages.
    name: "a schedule's Dates tab without scripts",
    session: 'admin',
    lane: 'attendance',
    scripted: false,
    reach: async (page, scheme) => {
      const made = await asAdmin(page, (admin) =>
        letteringSchedule(admin, 'plain-dates', scheme, { assign: false }),
      );
      await gotoSettled(page, `/attendance/schedules/${made.id}/dates`);
      await expect(page.locator('#attendance-schedule-heading')).toHaveText(made.name);
    },
    present: [
      '#attendance-schedule-tab-dates[aria-current="page"]',
      '#attendance-pattern-open',
      '#attendance-meeting-new-open',
      '#attendance-meetings h4',
    ],
    undo: removeLetteringAsAdmin('plain-dates'),
  },
  {
    // The pattern's page after Next, without JavaScript: the count, and Add.
    name: 'the pattern page after Next, without scripts',
    session: 'admin',
    lane: 'attendance',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      const made = await asAdmin(page, (admin) =>
        letteringSchedule(admin, 'plain-pattern', scheme, { meetings: false, assign: false }),
      );
      await gotoSettled(page, `/attendance/schedules/${made.id}/meetings/pattern`);
      const today = chicagoDay(new Date());
      await submitForm(
        page,
        [
          ['#attendance-pattern-day-tue', { checked: true }],
          ['#attendance-pattern-start', '18:00'],
          ['#attendance-pattern-end', '20:00'],
          ['#attendance-pattern-first', daysBefore(today, -7)],
          ['#attendance-pattern-last', daysBefore(today, -35)],
        ],
        '#attendance-pattern-next',
      );
      await expect(page.locator('#attendance-pattern-count')).toContainText('This adds');
    },
    present: ['#attendance-pattern-count', '#attendance-pattern-add'],
    undo: removeLetteringAsAdmin('plain-pattern'),
  },
  {
    // Delete schedule… without JavaScript: the question in place, its safe
    // answer autofocused. Never answered.
    name: 'Delete schedule asked in place, without scripts',
    session: 'admin',
    lane: 'attendance',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      const made = await asAdmin(page, (admin) =>
        letteringSchedule(admin, 'plain-delete', scheme, { meetings: false, assign: false }),
      );
      await gotoSettled(page, `/attendance/schedules/${made.id}`);
      await page.locator('#attendance-schedule-delete-open').click();
      await expect(page.locator('#attendance-schedule-delete-safe')).toHaveAttribute('autofocus', /.*/);
    },
    present: ['#attendance-schedule-delete-safe[autofocus]', '#attendance-schedule-delete-action'],
    undo: removeLetteringAsAdmin('plain-delete'),
  },
  {
    // A meeting's Remove without JavaScript: asked in place, safe answer
    // autofocused. Never answered.
    name: "a meeting's Remove asked in place, without scripts",
    session: 'admin',
    lane: 'attendance',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      const made = await asAdmin(page, (admin) =>
        letteringSchedule(admin, 'plain-meeting-remove', scheme, { assign: false }),
      );
      await gotoSettled(page, `/attendance/schedules/${made.id}/dates`);
      await openScheduleFold(page, `attendance-meetings-${made.meetingDay.slice(0, 7)}-fold`);
      await page.locator(`#attendance-meeting-${made.meeting}-remove`).click();
      await expect(page.locator('#attendance-meeting-remove-safe')).toHaveAttribute('autofocus', /.*/);
    },
    present: [
      '#attendance-meeting-remove-explanation',
      '#attendance-meeting-remove-safe[autofocus]',
      '#attendance-meeting-remove-action',
    ],
    undo: removeLetteringAsAdmin('plain-meeting-remove'),
  },
  {
    // A student's Remove without JavaScript: asked in place, safe answer
    // autofocused. Never answered.
    name: "a student's Remove asked in place, without scripts",
    session: 'admin',
    lane: 'attendance',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      const made = await asAdmin(page, (admin) =>
        letteringSchedule(admin, 'plain-student-remove', scheme, { meetings: false }),
      );
      await gotoSettled(page, `/attendance/schedules/${made.id}`);
      await page.locator(`#attendance-assigned-${made.student}-remove`).click();
      await expect(page.locator('#attendance-assignment-remove-safe')).toHaveAttribute('autofocus', /.*/);
    },
    present: [
      '#attendance-assignment-remove-explanation',
      '#attendance-assignment-remove-safe[autofocus]',
      '#attendance-assignment-remove-action',
    ],
    undo: removeLetteringAsAdmin('plain-student-remove'),
  },
  {
    // The bell's Attendance group (attendance spec §6): it exists only for a
    // student with a forgotten sign-out they have not yet seen, and only
    // once the bell is pressed. The admin plants the student and the day;
    // the student claims the account in this page and opens the bell, never
    // the record (which would mark the day seen and empty the group).
    name: 'bell with an Attendance notice',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const username = attendanceStudent('bell', scheme);
      const planted = await asAdmin(page, (admin) => plantAttendanceRecord(admin, username));
      // On 1 or 2 August the planted day is last season's, which no notice
      // is shown for: there is no state to reach.
      test.skip(
        seasonOf(planted.forgotten) !== seasonOf(chicagoDay(new Date())),
        'the planted forgotten day falls in last season',
      );
      expect(planted.claim, `no claim link shown for ${username}`).toMatch(CLAIM_LINK);
      await claimAccount(page, planted.claim, A11Y_BELL_STUDENT_PASSWORD, { spentAfterPendingIsClaimed: true });
      await signIn(page, { username, password: A11Y_BELL_STUDENT_PASSWORD });
      await gotoSettled(page, '/');
      await clickSettled(page, '#notification-toggle');
      await expect(page.locator('#notification-panel')).toBeVisible();
      await expect(page.locator(`#notification-attendance-${planted.forgotten}`)).toContainText(
        'Ask a coach to add your departure time.',
      );
    },
    present: [
      '#notification-toggle[aria-expanded="true"]',
      '#notification-panel .notification-attendance-group[role="group"][aria-labelledby="notification-attendance-heading"]',
      '#notification-attendance-heading',
      '#notification-panel .notification-attendance-row a.notification-attendance-link',
    ],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAttendanceStudent(admin, attendanceStudent('bell', scheme))),
  },
  {
    // /members as a tab whose sign-in ended elsewhere reaches it: "You've been
    // signed out. Sign in again." above the sign-in form. A student is signed
    // in on My account, an admin mints a new claim link and another browser
    // redeems it, and the tab's next navigation lands here. Only an
    // in-session navigation gets here (a page load is a new session, which a
    // dead cookie simply leaves signed out): the header's Tasks link, from My
    // account.
    name: '/members with the signed-out notice',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const username = signedOutStudent('ended', scheme);
      await signedInOnMembers(page, username);
      const claim = await asAdmin(page, async (admin) => {
        const id = await openManagePage(admin, username);
        // Set up, so the new link asks first.
        await clickSettled(admin, `#new-claim-link-${id}`);
        await clickSettled(admin, '#account-claim-action');
        await expect(manageStatus(admin)).toContainText(`New claim link for '${username}'`);
        return ((await admin.locator('.claim-link').textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
      });
      expect(claim).toMatch(CLAIM_LINK);
      const elsewhere = await page.context().browser()!.newContext();
      try {
        await claimAccount(await elsewhere.newPage(), claim, A11Y_SIGNED_OUT_SECOND_PASSWORD);
      } finally {
        await elsewhere.close();
      }
      await clickSettled(page, page.locator('nav.member-area a', { hasText: /^Tasks$/ }));
      await expect(
        page.locator('.section-members [role="status"]', { hasText: "You've been signed out. Sign in again." }),
      ).toBeVisible();
    },
    present: [
      '.section-members [role="status"][aria-live="polite"]',
      'label[for="signin-username"]',
      '#signin-username',
    ],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, signedOutStudent('ended', scheme))),
  },
  {
    // The same page when the account itself was deleted while the tab was
    // open: the notice says so instead.
    name: '/members with the account-gone notice',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const username = signedOutStudent('gone', scheme);
      await signedInOnMembers(page, username);
      await asAdmin(page, (admin) => deleteAccountIfPresent(admin, username));
      await clickSettled(page, page.locator('nav.member-area a', { hasText: /^Tasks$/ }));

      await expect(
        page.locator('.section-members [role="status"]', {
          hasText: "This account no longer exists, so you've been signed out.",
        }),
      ).toBeVisible();
    },
    present: [
      '.section-members [role="status"][aria-live="polite"]',
      'label[for="signin-username"]',
      '#signin-username',
    ],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, signedOutStudent('gone', scheme))),
  },
  {
    // The preview beside an image-key field (admin/image_picker.cpp), for a key
    // no image has. Typed and left, never saved.
    name: 'image-key preview with a missing key',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await openRobotEditor(page);
      await page.locator('#robot-hero-asset-key').fill('e2e.no.such.key');
      await page.locator('#robot-hero-asset-key').blur();
      await expect(page.locator('#robot-hero-asset-key-preview')).toContainText('No image has this key yet.');
    },
    present: ['#robot-hero-asset-key-preview[aria-live="polite"]', '#robot-hero-asset-key-preview .field-help'],
    // The key typed was stored in the coach's working copy (and would hold
    // its image in use): openRobotEditor discards it.
    undo: async (page) => {
      await openRobotEditor(page);
    },
  },
  {
    // The same preview for a key that names an image: thumbnail and caption.
    name: 'image-key preview with an image',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await openRobotEditor(page);
      await page.locator('#robot-hero-asset-key').fill('fixture.svg');
      await page.locator('#robot-hero-asset-key').blur();
      await expect(page.locator('#robot-hero-asset-key-preview img.worklist-thumb')).toBeVisible();
    },
    present: ['#robot-hero-asset-key-preview img.worklist-thumb', '#robot-hero-asset-key-preview .key-preview-caption'],
    // The key typed was stored in the coach's working copy (and would hold
    // its image in use): openRobotEditor discards it.
    undo: async (page) => {
      await openRobotEditor(page);
    },
  },
  // The gallery page (global-setup.ts's GALLERY_PAGE): the route sweep scans
  // it at the desktop width, where Automatic with five photos is a grid.
  {
    // Below 48rem Automatic with five and eight photos is a strip: each a
    // region named by its heading, with Previous and Next under it.
    name: 'the gallery page at phone width, its strips with Previous and Next',
    session: 'signed out',
    lane: 'members',
    reach: async (page) => {
      await page.setViewportSize({ width: 390, height: 844 });
      await gotoSettled(page, GALLERY_PAGE);
    },
    present: [
      `.gallery[data-display="automatic"].gallery-some .gallery-track[role="region"][tabindex="0"][aria-labelledby]`,
      `.gallery[data-display="strip"] .gallery-controls [data-gallery-step="1"][aria-controls]`,
      '.gallery[data-display="grid"] .gallery-photo.is-contain img',
    ],
  },
  {
    // Next pressed: the strip moved one photo, so Previous is no longer
    // aria-disabled.
    name: 'a gallery strip moved on by Next',
    session: 'signed out',
    lane: 'members',
    reach: async (page) => {
      await gotoSettled(page, GALLERY_PAGE);
      const strip = page.locator('.gallery[data-display="strip"]').first();
      await strip.locator('[data-gallery-step="1"]').click();
      await expect(strip.locator('[data-gallery-step="-1"]')).not.toHaveAttribute('aria-disabled', 'true');
    },
    present: [
      '.gallery[data-display="strip"] [data-gallery-step="-1"]:not([aria-disabled])',
      '.gallery[data-display="strip"] .gallery-track li.is-current:nth-child(2)',
    ],
  },
  {
    // Without JavaScript a strip is the same region, and no Previous or Next.
    name: 'the gallery page without JavaScript',
    session: 'signed out',
    lane: 'members',
    scripted: false,
    reach: async (page) => {
      await gotoSettled(page, GALLERY_PAGE);
      await expect(page.locator('[data-gallery-step]')).toHaveCount(0);
    },
    present: ['.gallery[data-display="strip"] .gallery-track[role="region"]'],
  },
  {
    // A gallery section's Display select in the page editor, with its help.
    name: "page editor, a gallery section's Display select",
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/pages/media');
      await revealSection(page, 'select[id$="-display"][aria-describedby]');
    },
    present: ['select[id$="-display"][aria-describedby]', '[id$="-display-help-button"]'],
  },
  {
    // The external-link tooltip (widgets/external_links.hpp). Like the eye's, it
    // shows only on hover or keyboard focus, so a route scan never sees it.
    name: '/resources with an external link\'s tooltip showing',
    session: 'signed out',
    lane: 'members',
    reach: async (page) => {
      await gotoSettled(page, '/resources');
      const link = page.locator('a[href="https://www.firstinspires.org/"]').first();
      await link.focus();
      await page.keyboard.press('Shift+Tab');
      await page.keyboard.press('Tab');
      await expect(link).toBeFocused();
    },
    present: [
      'a[href="https://www.firstinspires.org/"][target="_blank"][rel="noopener noreferrer"]',
      'a[href="https://www.firstinspires.org/"] .external-link-icon, a[href="https://www.firstinspires.org/"] svg',
      'a[href="https://www.firstinspires.org/"] .icon-tooltip',
    ],
  },
  {
    // BLIND SPOT 1 of the five. members_section.cpp's build_reset_form()
    // returns immediately when mail::config::configured() is false, and until
    // playwright.config.ts gained its webServer `env` key the whole suite ran
    // with no NORTHTOWN_SMTP_HOST — so no spec in this repository had ever
    // rendered this form. Its markup was checked by hand, once.
    name: '/members signed out, with the password-reset form rendered',
    session: 'signed out',
    lane: 'members',
    reach: async (page) => {
      await gotoSettled(page, '/members');
    },
    present: [
      '.reset-form',
      '#reset-username',
      // setBuddy()'s output. An input with no associated label is exactly the
      // violation this state exists to be able to catch.
      'label[for="reset-username"]',
      '#reset-request',
      // The signed-out page really is signed out: the reset form does not
      // render for a member who is already in.
      '#signin-username',
    ],
  },
  {
    // The Show/Hide password toggle (form_field.cpp's add_password_field).
    // Two reasons it needs its own state rather than riding on the /members
    // route sweep: the toggle exists only after Wt's progressive bootstrap
    // has upgraded the page (it is withheld without JavaScript), and the
    // SHOWN state — input type="text", button relabelled "Hide password" —
    // exists only after a press nobody else makes.
    name: '/members signed out, with the sign-in password shown by its toggle',
    session: 'signed out',
    lane: 'members',
    reach: async (page) => {
      await gotoSettled(page, '/members');
      await clickSettled(page, '#signin-password-toggle');
      await expect(page.locator('#signin-password')).toHaveAttribute('type', 'text');
    },
    present: [
      '#signin-password[type="text"]',
      // The association is the thing worth pinning: a toggle that names no
      // field is a button a screen reader cannot relate to anything.
      '#signin-password-toggle[aria-controls="signin-password"]',
      // The tooltip shows because the pointer is still over the button after
      // the click — hover, not focus: a mouse click does not set :focus-visible.
      '#signin-password-toggle .icon-tooltip',
      'label[for="signin-password"]',
    ],
  },
  {
    // BLIND SPOT 2 of the five: the task digest's time select, gated on the
    // same m_mail.configured() — plus the account email panel, which shares
    // the gate and had never been scanned either. Both are SIGNED-IN, so no
    // amount of route sweeping reaches them: a11y.spec.ts signs nobody in.
    name: '/members signed in, with the digest select and the email panel rendered',
    session: 'coach',
    lane: 'members',
    reach: async (page) => {
      await gotoSettled(page, '/members');
      await expect(page.locator('.account-panel')).toBeVisible();
    },
    present: [
      // build_task_preferences()'s select and its <label for> ...
      '#task-pref-digest-at',
      'label[for="task-pref-digest-at"]',
      // ...and the note tied to it by aria-describedby rather than merely
      // sitting near it. This fixture account has no verified address, which
      // is the branch that renders the note.
      '#task-pref-digest-note',
      '#task-pref-digest-at[aria-describedby="task-pref-digest-note"]',
      // build_email_panel(), whole.
      '.account-email',
      '#email-address',
      'label[for="email-address"]',
      '#email-save',
    ],
  },
  {
    // "Remove my email"'s question, asked in My account's popup: it exists
    // only after the coach has an address and has pressed the button. The
    // address is the coach's own and is taken off again in undo(), so every
    // other state sees the coach with none, as before.
    name: '/members signed in, asking before removing the email address',
    session: 'coach',
    lane: 'members',
    reach: async (page) => {
      await gotoSettled(page, '/members');
      await expect(page.locator('.account-panel')).toBeVisible();
      await submitForm(page, [['#email-address', 'a11y-coach@example.invalid']], '#email-save');
      // The save's own update first: a press on the button it replaces is lost.
      await expect(page.locator('#email-status')).toContainText('not confirmed');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, '#email-remove');
      await expect(page.locator('dialog#account-page-confirm[open]')).toBeVisible();
    },
    present: [
      'dialog#account-page-confirm[open][aria-labelledby="account-page-confirm-title"]',
      'dialog#account-page-confirm[open] .confirm-explanation',
      'dialog#account-page-confirm[open] #email-remove-safe',
      'dialog#account-page-confirm[open] #email-remove-action',
    ],
    undo: async (page) => {
      // From a fresh load, whatever reach() got as far as: a new session has
      // no question open, so there is the button (an address was saved) or
      // nothing to undo. Each step waits for its own update: a count taken
      // straight after a press reads the page from before it.
      await gotoSettled(page, '/members');
      await expect(page.locator('#email-address')).toBeVisible();
      if ((await page.locator('#email-remove').count()) === 0) return;
      await clickSettled(page, '#email-remove');
      await expect(page.locator('#email-remove-action')).toBeVisible();
      await clickSettled(page, '#email-remove-action');
      await expect(page.locator('#email-remove')).toHaveCount(0);
      await expect(page.locator('#email-address')).toHaveValue('');
    },
  },
  {
    // My account as a Student sees it (students-no-email spec): no email
    // panel and no daily summary, and the Signing in card's line saying who
    // to ask instead. A student of its own, made for this state.
    name: 'My account, as a student',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      await signedInOnMembers(page, `e2e-a11y-noemail-${scheme}`);
      await expect(page.locator('#signin-student-note')).toBeVisible();
      await expect(page.locator('#email-address')).toHaveCount(0);
      await expect(page.locator('#task-pref-digest-at')).toHaveCount(0);
    },
    present: ['#signin-card #signin-student-note', '.task-preferences h2'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, `e2e-a11y-noemail-${scheme}`)),
  },
  {
    // The Dates and times section with its "Saved." showing: the status
    // region is empty until a save, so a scan of the plain signed-in page
    // never sees it. It saves the defaults, which leaves the coach's setting
    // as every other state expects it.
    name: '/members, the Dates and times section after a save',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/members');
      await expect(page.locator('.display-preferences')).toBeVisible();
      // With JavaScript a select saves as it changes; there is no Save.
      await setForm(page, [
        ['#prefs-clock', { option: '12-hour (5:57 pm)' }],
        ['#prefs-date-order', { option: 'Match my browser' }],
      ]);
      await expectToast(page, 'Saved.');
    },
    present: [
      '.display-preferences h2',
      '#prefs-clock',
      'label[for="prefs-clock"]',
      '#prefs-date-order',
      'label[for="prefs-date-order"]',
      '.display-preferences .card-saved-note',
    ],
  },
  {
    // A Task board notifications checkbox, changed: its card's "Saved." is
    // empty until then. Put back afterwards, so the coach's preference is
    // what every other state expects.
    name: '/members, a Task board notifications checkbox after it saved',
    session: 'coach',
    lane: 'tasks',
    // The card saves on change, and only once Wt has upgraded the page: a
    // click in the plain-HTML window flips the native box with no listener
    // wired, so nothing is sent and "Saved." never comes. "Saved as you
    // change it." is built by scripted_slot ON the upgrade, in the same
    // update that wires the box, so it is the marker to wait for.
    reach: async (page) => {
      await gotoSettled(page, '/members');
      await expect(page.locator('.task-preferences .card-saved-note')).toBeVisible();
      const box = page.locator('#task-pref-watch-on-create');
      const before = await box.isChecked();
      await clickSettled(page, box);
      await expect(box).toBeChecked({ checked: !before });
      await expectToast(page, 'Saved.');
    },
    undo: async (page) => {
      await gotoSettled(page, '/members');
      await expect(page.locator('.task-preferences .card-saved-note')).toBeVisible();
      const box = page.locator('#task-pref-watch-on-create');
      if (!(await box.isChecked())) {
        await clickSettled(page, box);
        await expect(box).toBeChecked();
        await expectToast(page, 'Saved.');
      }
    },
    present: [
      '.task-preferences h2',
      'label[for="task-pref-watch-on-create"]',
      '.task-preferences .card-saved-note',
    ],
  },
  // My account as a coach sees it (layout overhaul spec §5): the header card
  // with its initials, Site admin and Sign out, and the three cards, on
  // a phone and on a desktop. At 390 the cards are one column.
  ...([390, 1280] as const).map(
    (width): PageState => ({
      name: `/members signed in, My account at ${width}px`,
      session: 'coach',
      lane: 'members',
      reach: async (page) => {
        await page.setViewportSize({ width, height: 900 });
        await gotoSettled(page, '/members');
        await expect(page.locator('h1')).toHaveText('My account');
        expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(width);
      },
      present: [
        '.account-header .account-initials[aria-hidden="true"]',
        '.account-header h2.account-identity',
        '.account-header .account-summary',
        '.account-header a.account-site-admin',
        '.account-header .account-sign-out',
        '#signin-card h2',
        '#display-preferences h2',
        '#task-preferences h2',
      ],
    }),
  ),
  // My account's Change password (the change-password spec, goal 1): the
  // popup exists only after its button is pressed, its error only after a
  // refused press, and its confirmation only after a change. The popup's
  // refusal is the mismatch, which is checked before anything else and
  // spends no sign-in attempt, so the coach's account is untouched.
  {
    name: '/members, the Change password popup open',
    session: 'coach',
    lane: 'members',
    reach: async (page) => {
      await openChangePassword(page);
    },
    present: [
      CHANGE_PASSWORD_DIALOG,
      '#change-password-dialog-title',
      'label[for="change-password-current"]',
      '#change-password-current[autocomplete="current-password"]',
      'label[for="change-password-new"]',
      '#change-password-new[autocomplete="new-password"]',
      'label[for="change-password-again"]',
      '#change-password-submit',
      '#change-password-cancel',
    ],
  },
  {
    name: '/members, the Change password popup refusing new passwords that do not match',
    session: 'coach',
    lane: 'members',
    reach: async (page) => {
      await openChangePassword(page);
      await page.locator('#change-password-current').fill('not-checked-before-the-match');
      await page.locator('#change-password-new').fill('northtown-a11y-one-phrase');
      await page.locator('#change-password-again').fill('northtown-a11y-another-phrase');
      await clickSettled(page, '#change-password-submit');
      await expect(page.locator('#change-password-summary')).toHaveText("The new passwords don't match.");
    },
    present: [
      CHANGE_PASSWORD_DIALOG,
      '#change-password-summary',
      '#change-password-again[aria-invalid="true"]',
      '#change-password-again-error',
    ],
  },
  {
    // A student of its own, since a change signs out every other browser.
    name: '/members after a password change, the popup closed and the change confirmed',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const username = changePasswordStudent('popup', scheme);
      await signedInOnMembers(page, username);
      await openChangePassword(page);
      await page.locator('#change-password-current').fill(A11Y_BELL_STUDENT_PASSWORD);
      await page.locator('#change-password-new').fill(A11Y_SIGNED_OUT_SECOND_PASSWORD);
      await page.locator('#change-password-again').fill(A11Y_SIGNED_OUT_SECOND_PASSWORD);
      await clickSettled(page, '#change-password-submit');
      await expect(page.locator('dialog#change-password-dialog')).toBeHidden();
      await expectToast(page, CHANGE_PASSWORD_DONE);
    },
    present: ['#change-password-open'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, changePasswordStudent('popup', scheme))),
  },
  {
    // Without JavaScript the card links to /account/password instead.
    name: '/account/password without JavaScript',
    session: 'coach',
    lane: 'members',
    scripted: false,
    reach: async (page) => {
      await gotoSettled(page, '/members');
      await page.locator('#change-password-link').click();
      await expect(page).toHaveURL(/\/account\/password$/);
      await expect(page.locator('h1')).toHaveText('Change password');
    },
    present: [
      '.change-password-page h1',
      'label[for="change-password-current"]',
      'label[for="change-password-new"]',
      'label[for="change-password-again"]',
      '#change-password-submit',
      '#change-password-back',
    ],
  },
  {
    // The page's refusal, reached WITH scripts although the page is the
    // no-JavaScript twin: a plain-HTML answer within an existing Wt session
    // carries Wt's own <meta http-equiv="refresh" content="200"> (Plain.html,
    // site-wide and older than this page), which axe calls a critical
    // meta-refresh violation. Same server markup for the error either way.
    name: '/account/password, refusing new passwords that do not match',
    session: 'coach',
    lane: 'members',
    reach: async (page) => {
      await gotoSettled(page, '/account/password');
      await submitForm(
        page,
        [
          ['#change-password-current', 'not-checked-before-the-match'],
          ['#change-password-new', 'northtown-a11y-one-phrase'],
          ['#change-password-again', 'northtown-a11y-another-phrase'],
        ],
        '#change-password-submit',
      );
      await expect(page.locator('#change-password-summary')).toHaveText("The new passwords don't match.");
    },
    present: ['#change-password-summary', '#change-password-again[aria-invalid="true"]', '#change-password-again-error'],
  },
  // Changing your own name (accounts-names spec): the popup exists only after
  // its button is pressed, its refusal only after a refused Save, the page
  // without JavaScript only through the card's link, and the coach sentence
  // only for an account whose permission was removed.
  {
    name: "/members, My account's Change name popup",
    session: 'coach',
    lane: 'members',
    reach: async (page) => {
      await openChangeName(page);
    },
    present: [
      CHANGE_NAME_DIALOG,
      '#change-name-dialog-title',
      'label[for="change-name-field"]',
      '#change-name-field[aria-describedby="change-name-hint change-name-field-error"]',
      '#change-name-hint',
      '#change-name-save',
      '#change-name-cancel',
    ],
  },
  {
    name: '/members, the Change name popup refusing a name with @',
    session: 'coach',
    lane: 'members',
    reach: async (page) => {
      await openChangeName(page);
      await page.locator('#change-name-field').fill('coach@example.org');
      await clickSettled(page, '#change-name-save');
      await expect(page.locator('#change-name-summary')).toHaveText('A name cannot contain @.');
    },
    present: [CHANGE_NAME_DIALOG, '#change-name-summary', '#change-name-field[aria-invalid="true"]', '#change-name-field-error'],
  },
  {
    // Without JavaScript the card links to /account/name instead.
    name: '/account/name without JavaScript',
    session: 'coach',
    lane: 'members',
    scripted: false,
    reach: async (page) => {
      await gotoSettled(page, '/members');
      await page.locator('#change-name-link').click();
      await expect(page).toHaveURL(/\/account\/name$/);
      await expect(page.locator('h1')).toHaveText('Change name');
    },
    present: ['.change-name-page h1', 'label[for="change-name-field"]', '#change-name-hint', '#change-name-save', '#change-name-cancel'],
  },
  {
    // A student of its own, whose "Allow changing their own name" the admin
    // removed before the claim: the page answers the sentence and no form.
    name: '/account/name without the permission',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const username = noNameStudent(scheme);
      const claim = await asAdmin(page, async (admin) => {
        await deleteAccountIfPresent(admin, username);
        const link = await createAccount(admin, username, username, 'Student');
        const id = await openManagePage(admin, username);
        await clickSettled(admin, `#name-self-service-switch-${id}`);
        await expect(manageStatus(admin)).toContainText('can no longer change their own name');
        await expect(admin.locator(`#name-self-service-switch-${id}`)).not.toBeChecked();
        return link;
      });
      await claimAccount(page, claim, A11Y_BELL_STUDENT_PASSWORD, { spentAfterPendingIsClaimed: true });
      await signIn(page, { username, password: A11Y_BELL_STUDENT_PASSWORD });
      await expect(page.locator('#change-name-coach-note')).toHaveText('Your name can be changed by a coach.');
      await gotoSettled(page, '/account/name');
      await expect(page.locator('h1')).toHaveText('Change name');
    },
    present: ['.change-name-page h1', '#change-name-coach-note', '#change-name-done-back'],
    undo: async (page, scheme) => asAdmin(page, (admin) => deleteAccountIfPresent(admin, noNameStudent(scheme))),
  },
  {
    // Choosing a name when claiming: a new student's claim link, opened, the
    // Display name field pre-filled, with its hint. Google is on for the
    // suite, so this is also the claim page offering both ways: the name
    // first (shared by both), "Set up with a password", then "or set up with
    // Google".
    name: 'the claim page with the name field',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const username = claimNameStudent('field', scheme);
      const claim = await asAdmin(page, async (admin) => {
        await deleteAccountIfPresent(admin, username);
        return createAccount(admin, username, username, 'Student');
      });
      await gotoSettled(page, claim);
      await expect(page.locator('#claim-name-field')).toHaveValue(username);
    },
    present: [
      '#claim-password',
      '#claim-password-again',
      'label[for="claim-name-field"]',
      '#claim-name-hint',
      '#claim-name-field',
      'h2#claim-password-heading',
      'button#claim-google',
    ],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, claimNameStudent('field', scheme))),
  },
  {
    // The verify page's invalid-link state, a form page since the layout fix:
    // its heading and the column under it.
    name: 'the verify page with an invalid link',
    session: 'signed out',
    lane: 'members',
    reach: async (page) => {
      await gotoSettled(page, `/verify/${'0'.repeat(64)}`);
      await expect(page.locator('.verify-page h1')).toHaveText('That link is no longer valid');
    },
    present: ['.verify-page.form-page', '.verify-page p'],
  },
  {
    // The same page for a student whose "Allow changing their own name" was
    // removed first: no field, only the name they will be called.
    name: 'the claim page without the name permission',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const username = claimNameStudent('none', scheme);
      const claim = await asAdmin(page, async (admin) => {
        await deleteAccountIfPresent(admin, username);
        const link = await createAccount(admin, username, username, 'Student');
        const id = await openManagePage(admin, username);
        await clickSettled(admin, `#name-self-service-switch-${id}`);
        await expect(manageStatus(admin)).toContainText('can no longer change their own name');
        await expect(admin.locator(`#name-self-service-switch-${id}`)).not.toBeChecked();
        return link;
      });
      await gotoSettled(page, claim);
      await expect(page.locator('#claim-name-note')).toHaveText(`Your name on the site: ${username}.`);
    },
    present: ['#claim-password', '#claim-password-again', '#claim-name-note'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, claimNameStudent('none', scheme))),
  },
  {
    // A repeated password that differs: refused on the repeat, the name kept.
    name: 'the claim page, repeated password not matching',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const username = claimNameStudent('mismatch', scheme);
      const claim = await asAdmin(page, async (admin) => {
        await deleteAccountIfPresent(admin, username);
        return createAccount(admin, username, username, 'Student');
      });
      await gotoSettled(page, claim);
      await submitForm(
        page,
        [
          ['#claim-password', A11Y_BELL_STUDENT_PASSWORD],
          ['#claim-password-again', `${A11Y_BELL_STUDENT_PASSWORD}x`],
        ],
        '.claim-submit',
      );
      await expect(page.locator('#claim-summary')).toHaveText("The new passwords don't match.");
    },
    present: ['#claim-summary', '#claim-password', '#claim-password-again'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, claimNameStudent('mismatch', scheme))),
  },
  {
    // Sign in with Google refused (spec 2026-12-08-google-sign-in): this
    // browser is signed in to a Google account no account here is linked to
    // (the fake Google's per-context identity), so the sign-in form's
    // summary says so, after the round trip to Google and back.
    name: '/members, Sign in with Google refused for an unlinked account',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      await useGoogleIdentity(page.context(), {
        sub: `sub-a11y-unlinked-${scheme}-${randomUUID().slice(0, 8)}`,
        email: 'a11y-unlinked@school.example',
      });
      await gotoSettled(page, '/members');
      await clickSettled(page, '#signin-google');
      await expect(page.locator('#signin-summary')).toContainText("That Google account isn't linked");
    },
    present: ['#signin-google', '#signin-summary', '#signin-username'],
  },
  {
    // The same refusal without JavaScript: the page comes back from Google as
    // Wt's refresh to this session, a response after the first, so it carries
    // Wt's keep-alive refresh (posted).
    name: '/members without JavaScript, Sign in with Google refused for an unlinked account',
    session: 'signed out',
    lane: 'members',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      await useGoogleIdentity(page.context(), {
        sub: `sub-a11y-unlinked-nojs-${scheme}-${randomUUID().slice(0, 8)}`,
        email: 'a11y-unlinked@school.example',
      });
      await gotoSettled(page, '/members');
      await clickSettled(page, '#signin-google');
      await expect(page.locator('#signin-summary')).toContainText("That Google account isn't linked");
    },
    present: ['#signin-google', '#signin-summary', '#signin-username'],
  },
  {
    // Cancel at Google: back on the sign-in page, which says so.
    name: '/members, Sign in with Google cancelled',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      await useGoogleIdentity(page.context(), {
        sub: `sub-a11y-cancel-${scheme}-${randomUUID().slice(0, 8)}`,
        email: 'a11y-cancel@school.example',
        refuse: true,
      });
      await gotoSettled(page, '/members');
      await clickSettled(page, '#signin-google');
      await expect(page.locator('#signin-summary')).toContainText('Google sign-in was cancelled.');
    },
    present: ['#signin-google', '#signin-summary', '#signin-username'],
  },
  {
    name: '/members without JavaScript, Sign in with Google cancelled',
    session: 'signed out',
    lane: 'members',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      await useGoogleIdentity(page.context(), {
        sub: `sub-a11y-cancel-nojs-${scheme}-${randomUUID().slice(0, 8)}`,
        email: 'a11y-cancel@school.example',
        refuse: true,
      });
      await gotoSettled(page, '/members');
      await clickSettled(page, '#signin-google');
      await expect(page.locator('#signin-summary')).toContainText('Google sign-in was cancelled.');
    },
    present: ['#signin-google', '#signin-summary', '#signin-username'],
  },
  {
    // My account's Link Google sign-in popup (spec 2026-12-08-google-sign-in,
    // Task 4): the current password, then Continue to Google. A student of
    // its own, so nothing the coach holds changes.
    name: '/members, the Link Google sign-in popup',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      await signedInOnMembers(page, waysStudent('linkpopup', scheme));
      await clickSettled(page, '#google-link-open');
      await expect(page.locator('dialog#signin-method-dialog[open]')).toBeVisible();
    },
    present: [
      'dialog#signin-method-dialog[open][aria-labelledby="signin-method-dialog-title"]',
      'label[for="google-link-current"]',
      '#google-link-submit',
      '#google-link-cancel',
    ],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, waysStudent('linkpopup', scheme))),
  },
  {
    // The same popup refusing a wrong password, on its field.
    name: '/members, the Link Google sign-in popup refusing a wrong password',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      await signedInOnMembers(page, waysStudent('linkwrong', scheme));
      await clickSettled(page, '#google-link-open');
      await page.locator('#google-link-current').fill('not-the-right-one');
      await clickSettled(page, '#google-link-submit');
      await expect(page.locator('#google-link-current-error')).toHaveText("That isn't your current password.");
    },
    present: ['#google-link-summary', '#google-link-current-error', '#google-link-current[aria-invalid="true"]'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, waysStudent('linkwrong', scheme))),
  },
  {
    // Linked: the card's Google row says so and offers Remove Google sign-in and
    // Remove password; Unlink asked, its question stacked over the popup.
    name: '/members, the Remove Google sign-in question over its popup',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      await linkedStudent(page, waysStudent('unlink', scheme), true);
      await expect(page.locator('#password-remove-open')).toBeVisible();
      await clickSettled(page, '#google-unlink-open');
      await page.locator('#google-unlink-current').fill(A11Y_BELL_STUDENT_PASSWORD);
      await clickSettled(page, '#google-unlink-submit');
      await expect(page.locator('dialog#account-page-confirm[open]')).toBeVisible();
    },
    present: [
      'dialog#signin-method-dialog[open]',
      'dialog#account-page-confirm[open] #google-unlink-safe',
      'dialog#account-page-confirm[open] #google-unlink-action',
    ],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, waysStudent('unlink', scheme))),
  },
  {
    // After Remove password: a Google-only card, no Change password, the
    // line saying how to add a password, and the change announced.
    name: '/members after removing the password, the card Google-only',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      await linkedStudent(page, waysStudent('removed', scheme), true);
      await clickSettled(page, '#password-remove-open');
      await page.locator('#password-remove-current').fill(A11Y_BELL_STUDENT_PASSWORD);
      await clickSettled(page, '#password-remove-submit');
      await expect(page.locator('#password-remove-action')).toBeVisible();
      await page.waitForTimeout(1_100);
      await clickSettled(page, '#password-remove-action');
      await expect(page.locator('#signin-add-password-note')).toBeVisible();
    },
    present: ['#signin-add-password-note', '#signin-google-status'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, waysStudent('removed', scheme))),
  },
  {
    // A link refused after the trip to Google (Cancel at Google here): the
    // card's summary says so, focused, and the card is as it was.
    name: '/members, a refused Link Google sign-in said on the card',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const username = waysStudent('linkrefused', scheme);
      await signedInOnMembers(page, username);
      await useGoogleIdentity(page.context(), {
        sub: `sub-${username}-${randomUUID().slice(0, 8)}`,
        email: `${username}@school.example`,
        refuse: true,
      });
      await clickSettled(page, '#google-link-open');
      await page.locator('#google-link-current').fill(A11Y_BELL_STUDENT_PASSWORD);
      await clickSettled(page, '#google-link-submit');
      await expect(page.locator('#signin-card-summary')).toContainText('Google sign-in was cancelled.');
    },
    present: ['#signin-card-summary', '#google-link-open', '#signin-google-status'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, waysStudent('linkrefused', scheme))),
  },
  {
    // /account/google/link without JavaScript, done: the sentence and the
    // link back.
    name: '/account/google/link without JavaScript, linked',
    session: 'signed out',
    lane: 'members',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      const username = waysStudent('linkdone', scheme);
      await signedInOnMembers(page, username);
      await useGoogleIdentity(page.context(), {
        sub: `sub-${username}-${randomUUID().slice(0, 8)}`,
        email: `${username}@school.example`,
      });
      await gotoSettled(page, '/account/google/link');
      await submitForm(page, [['#google-link-current', A11Y_BELL_STUDENT_PASSWORD]], '#google-link-submit');
      await expect(page.locator('#method-change-done')).toHaveText('Google account linked.');
    },
    present: ['#method-change-done[role="status"]', '#method-change-back'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, waysStudent('linkdone', scheme))),
  },
  {
    // Without JavaScript the card links to /account/google/link.
    name: '/account/google/link without JavaScript',
    session: 'signed out',
    lane: 'members',
    scripted: false,
    reach: async (page, scheme) => {
      await signedInOnMembers(page, waysStudent('linkpage', scheme));
      await page.locator('#google-link-page').click();
      await expect(page).toHaveURL(/\/account\/google\/link$/);
      await expect(page.locator('h1')).toHaveText('Link Google sign-in');
    },
    present: ['.method-change-page h1', 'label[for="google-link-current"]', '#google-link-submit', '#google-link-back'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, waysStudent('linkpage', scheme))),
  },
  {
    // /account/password/remove without JavaScript, its question in place.
    name: '/account/password/remove without JavaScript, the question in place',
    session: 'signed out',
    lane: 'members',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      await linkedStudent(page, waysStudent('removepage', scheme), false);
      await gotoSettled(page, '/account/password/remove');
      await submitForm(page, [['#password-remove-current', A11Y_BELL_STUDENT_PASSWORD]], '#password-remove-submit');
      await expect(page.locator('#password-remove-ask')).toBeVisible();
    },
    present: ['#password-remove-ask', '#password-remove-question', '#password-remove-safe', '#password-remove-action'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, waysStudent('removepage', scheme))),
  },
  {
    // "or set up with Google", then Cancel at Google: the claim page says so,
    // the typed name kept.
    name: 'the claim page, setting up with Google cancelled',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const username = googleClaimStudent('cancel', scheme);
      const claim = await asAdmin(page, async (admin) => {
        await deleteAccountIfPresent(admin, username);
        return createAccount(admin, username, username, 'Student');
      });
      await useGoogleIdentity(page.context(), { sub: `sub-${username}`, email: `${username}@school.example`, refuse: true });
      await gotoSettled(page, claim);
      await submitForm(page, [['#claim-name-field', `${username} typed`]], '#claim-google');
      await expect(page.locator('#claim-summary')).toContainText('Google sign-in was cancelled.');
    },
    present: ['#claim-summary', '#claim-name-field', 'button#claim-google'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, googleClaimStudent('cancel', scheme))),
  },
  {
    // Setting up with a Google account another account here already uses:
    // refused in the summary, naming nobody, the typed name kept.
    name: 'the claim page refusing a Google account linked elsewhere',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const first = googleClaimStudent('first', scheme);
      const second = googleClaimStudent('second', scheme);
      const [firstClaim, secondClaim] = await asAdmin(page, async (admin) => {
        await deleteAccountIfPresent(admin, first);
        await deleteAccountIfPresent(admin, second);
        return [
          await createAccount(admin, first, first, 'Student'),
          await createAccount(admin, second, second, 'Student'),
        ];
      });
      const google = { sub: `sub-${first}-${randomUUID().slice(0, 8)}`, email: `${first}@school.example` };
      const setup = await page.context().browser()!.newContext();
      try {
        await useGoogleIdentity(setup, google);
        const setupPage = await setup.newPage();
        await gotoSettled(setupPage, firstClaim);
        await clickSettled(setupPage, '#claim-google');
        await expectToast(setupPage, 'Your account is set up with Google, and you are signed in.');
      } finally {
        await setup.close();
      }
      await useGoogleIdentity(page.context(), google);
      await gotoSettled(page, secondClaim);
      await submitForm(page, [['#claim-name-field', `${second} typed`]], '#claim-google');
      await expect(page.locator('#claim-summary')).toBeVisible();
    },
    present: ['#claim-summary', '#claim-name-field', 'button#claim-google'],
    undo: async (page, scheme) =>
      asAdmin(page, async (admin) => {
        await deleteAccountIfPresent(admin, googleClaimStudent('first', scheme));
        await deleteAccountIfPresent(admin, googleClaimStudent('second', scheme));
      }),
  },
  {
    // A claim set up with Google lands on My account in a new session,
    // which says so in a toast.
    name: 'My account just after setting up with Google',
    session: 'signed out',
    lane: 'members',
    reach: async (page, scheme) => {
      const username = googleClaimStudent('done', scheme);
      const claim = await asAdmin(page, async (admin) => {
        await deleteAccountIfPresent(admin, username);
        return createAccount(admin, username, username, 'Student');
      });
      await useGoogleIdentity(page.context(), {
        sub: `sub-${username}-${randomUUID().slice(0, 8)}`,
        email: `${username}@school.example`,
      });
      await gotoSettled(page, claim);
      await clickSettled(page, '#claim-google');
      // The finish step's redirect is itself a full page load of a new
      // session, so this is a direct load; the notice is shown once, so it
      // is scanned here and never reloaded.
      await expectToast(page, 'Your account is set up with Google, and you are signed in.');
      await holdToasts(page);
    },
    present: ['#toast-list .toast', '.account-panel'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, googleClaimStudent('done', scheme))),
  },
  {
    // BLIND SPOT 3 of the five, and the first hidden by state rather than by
    // configuration: the claim link and its QR exist only after somebody
    // presses "New claim link". Every scan of the accounts panel ran with
    // m_last_claim_path empty.
    //
    // Minted on this file's own student, named explicitly rather than taken
    // with .first(): re-issuing replaces any live link for the account it
    // names, spec files run in parallel workers against one shared server,
    // and other files hold single-use links of their own. Nobody holds this
    // student's link, and it is not set up, so it mints at once (nobody may
    // mint one for their own account).
    name: '/admin/accounts signed in as a coach, with a claim link minted and its QR on screen',
    session: 'coach',
    lane: 'accounts',
    reach: async (page) => {
      await openManagePopup(page, A11Y_STUDENT);
      await clickSettled(page, `${ACCOUNT_DIALOG} .new-claim-link`);
      await expect(page.locator('.claim-link')).toBeVisible();
    },
    present: [
      '.claim-link',
      // role and accessible name asserted as selectors, so "the QR rendered
      // but unnamed" fails here rather than passing the scan silently.
      '#claim-qr svg[role="img"]',
      '#claim-qr svg[aria-label="QR code for this claim link"]',
    ],
  },
  {
    // A task editor, open on a populated task. Reached by clicking a card, the
    // way a member reaches it. The editor carries controls the board does not
    // — the watch toggle, the archive toggle, and the archive-reason textarea
    // whose accessible name comes from aria-label with its explanation tied on
    // by aria-describedby, none of which exist anywhere else in the app.
    name: 'the task board with a task editor open',
    session: 'coach',
    lane: 'tasks',
    // Reached by a DIRECT LOAD, never by clicking the card.
    //
    // Measured, not preferred: reaching this editor by an internal-path click
    // and then scanning reports a FALSE `region` violation on the site-wide
    // skip-link — "Some page content is not contained by landmarks", against
    // the identical skip-link, in the identical off-screen state, that passes
    // on every other page in this suite. It was the first result this state
    // produced, and it is the same false positive tasks.spec.ts's own comment
    // records having compared both ways back to back. A genuine gotoSettled()
    // does not produce it.
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await expect(page.locator('.task-editor')).toBeVisible();
    },
    present: [
      '.task-editor',
      'nav[aria-label="Breadcrumb"]',
      'h1.task-page-heading',
      '.task-meta .task-status-pill',
      '#watch-toggle[aria-pressed]',
      '#task-more[aria-expanded="false"]',
      'aside[aria-label="Details"]',
      'label[for="task-status"]',
      '#task-status',
      'label[for="task-editor-start-date"]',
      '#task-editor-start-date[type="date"]',
      '#task-editor-assignees-search[aria-label="Add a person"]',
      '[role="tablist"] #task-description-write-tab[aria-selected="true"]',
      '#task-description-toolbar[role="toolbar"]',
      '#task-save-bar',
      '#task-unsaved',
      '#save-task',
    ],
  },
  {
    // The task page's "⋯" pressed: its menu, holding "Archive this task…".
    name: 'the task page with its ⋯ menu open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await openTaskMenu(page);
    },
    present: ['#task-more[aria-expanded="true"]', '#task-more-menu', '#archive-toggle'],
  },
  {
    // "Archive this task…" pressed: the popup, asking for the optional
    // reason. Nothing is archived; the popup is closed by the sweep's reload.
    name: 'the task page with the archive popup open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await openTaskMenu(page);
      await clickSettled(page, '#archive-toggle');
      await expect(page.locator('#archive-dialog')).toBeVisible();
    },
    present: [
      '#archive-dialog[aria-labelledby="archive-dialog-title"]',
      'label[for="archive-reason"]',
      '#archive-reason[aria-describedby="archive-reason-help archive-reason-error"]',
      '#archive-reason-help',
      '#archive-confirm',
      '#archive-cancel',
    ],
  },
  {
    // The "⋯" menu with "Copy…" first, before "Archive this task…".
    name: 'the task menu with Copy…',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await gotoSettled(page, await checklistTaskPath(page, scheme));
      await openTaskMenu(page);
    },
    present: ['#task-more[aria-expanded="true"]', '#task-copy'],
  },
  {
    // "Copy…" pressed: the popup, with the Checklists switch of a task that has
    // one. Nothing is copied; the sweep's reload closes it.
    name: 'the Copy task popup',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await gotoSettled(page, await checklistTaskPath(page, scheme));
      await openTaskMenu(page);
      await clickSettled(page, '#task-copy');
      await expect(page.locator('#task-copy-dialog')).toBeVisible();
    },
    present: [
      '#task-copy-dialog[open]',
      '#copy-title',
      '[id="copy-checklists"][role="switch"]',
      '#copy-create',
      '#copy-create-open',
      '#copy-cancel',
    ],
  },
  {
    // The popup refusing a blank title: its alert and the field's aria-invalid.
    name: 'the Copy task popup with a blank title refused',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await gotoSettled(page, await checklistTaskPath(page, scheme));
      await openTaskMenu(page);
      await clickSettled(page, '#task-copy');
      await expect(page.locator('#task-copy-dialog')).toBeVisible();
      await submitForm(page, [['#copy-title', '']], '#copy-create');
      await expect(page.locator('#copy-title')).toHaveAttribute('aria-invalid', 'true');
    },
    present: ['#task-copy-summary[role="alert"]', '#copy-title[aria-invalid="true"]'],
  },
  {
    // /tasks/<id>/copy for a browser without JavaScript.
    name: 'the copy page without scripts',
    session: 'coach',
    lane: 'tasks',
    scripted: false,
    reach: async (page, scheme) => {
      const path = await checklistTaskPath(page, scheme);
      await gotoSettled(page, `${path}/copy`);
      await expect(page.locator('#copy-title')).toBeVisible();
    },
    present: ['#copy-title[autofocus]', '#copy-create'],
  },
  {
    // A plain click on a board card's title: the task's whole editor in the
    // board's wide popup, labelled by its own h2 (no h1, no breadcrumb), with
    // "Open full page" marked as opening a new tab.
    name: 'task quick look open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await openFixtureQuickLook(page);
    },
    present: [
      '#board-dialog',
      '#board-dialog-title',
      '#board-dialog[aria-labelledby="board-dialog-title"].modal-dialog-wide',
      '#board-dialog .task-editor',
      '#board-dialog #task-open-full-page[target="_blank"]',
      '#board-dialog #task-editor-title',
      '#board-dialog #task-status',
      '#board-dialog #task-more[aria-expanded="false"]',
      '#board-dialog #save-task',
    ],
  },
  {
    // The quick look's "⋯" → "Archive this task…": the editor's own archive
    // popup, open over the quick look. Nothing is archived; the sweep's
    // reload closes both.
    name: 'task quick look with the archive confirmation',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await openFixtureQuickLook(page);
      await openTaskMenu(page);
      await clickSettled(page, '#archive-toggle');
      await expect(page.locator('#archive-dialog')).toBeVisible();
    },
    present: [
      '#archive-dialog',
      '#board-dialog #archive-dialog[aria-labelledby="archive-dialog-title"]',
      'label[for="archive-reason"]',
      '#archive-reason',
      '#archive-confirm',
    ],
  },
  {
    // /tasks/<id>/archive: the same body as a page, for a browser without
    // JavaScript (reachable with it too, by its URL).
    name: 'the archive page for a task',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, `${await fixtureTaskPath(page)}/archive`);
      await expect(page.locator('.archive-task-page')).toBeVisible();
    },
    present: ['.archive-task-page', 'label[for="archive-reason"]', '#archive-confirm', '#archive-back'],
  },
  {
    // The description's Preview tab chosen: the server's rendering in place
    // of the field and its toolbar (ui::md_editor).
    name: 'the task page with the description on Preview',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#task-editor-description').fill('**Bold** and [a link](https://example.org).');
      await clickSettled(page, '#task-description-preview-tab');
      await expect(page.locator('#task-description-preview .md-preview-body strong')).toBeVisible();
    },
    present: [
      '#task-description-preview-tab[aria-selected="true"]',
      '#task-description-preview[role="tabpanel"]',
      '#task-description-preview .md-preview-body a.external-link',
    ],
  },
  {
    // Preview of an empty field: words, not an empty box.
    name: 'the task page with an empty description on Preview',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#task-editor-description').fill('');
      await clickSettled(page, '#task-description-preview-tab');
      await expect(page.locator('#task-description-preview')).toHaveText('Nothing to preview.');
    },
    present: ['#task-description-preview[role="tabpanel"] .md-preview-empty'],
  },
  {
    // The toolbar's Link: the popup, opened over the page.
    name: 'the link popup, open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#task-editor-description').focus();
      await clickSettled(page, '#task-description-link');
      await expect(page.locator('#link-dialog')).toBeVisible();
    },
    present: ['dialog#link-dialog[open]', '#link-text', '#link-address', '#link-insert', '#link-cancel'],
  },
  {
    // The link popup refusing an address that is not one.
    name: 'the link popup, refusing an address',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#task-editor-description').focus();
      await clickSettled(page, '#task-description-link');
      await page.locator('#link-address').fill('javascript:alert(1)');
      await page.locator('#link-insert').click();
      await expect(page.locator('#link-address-error')).not.toHaveText('');
    },
    present: ['dialog#link-dialog[open]', '#link-address[aria-invalid="true"]', '#link-address-error'],
  },
  {
    // Without scripts: the field's own Preview button, the rendering below.
    name: 'the task page without JavaScript, the description previewed below',
    session: 'coach',
    lane: 'tasks',
    scripted: false,
    posted: true,
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await clickSettled(page, '#task-description-preview-button');
      await expect(page.locator('#task-description-preview')).toBeVisible();
    },
    present: ['#task-description-preview-button', '#task-description-preview[data-md-shown]'],
  },
  {
    // Something typed into "Add a person…": the matching people, each a
    // button, and the count.
    name: 'the task page with Add a person… listing matches',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await page.locator('#task-editor-assignees-search').fill('e2e');
      await expect(page.locator('#task-editor-assignees-matches button').first()).toBeVisible();
    },
    present: [
      '#task-editor-assignees-matches button[aria-label^="Add "]',
      '#task-editor-assignees-match-count:not(:empty)',
    ],
  },
  {
    // Without JavaScript a card's "⋯" (a button that would post nothing) is
    // "Move…", a link to the task page whose Status select moves it.
    name: 'the board without JavaScript, with each card offering Move…',
    session: 'coach',
    lane: 'tasks',
    scripted: false,
    reach: async (page) => {
      await gotoSettled(page, '/tasks');
      await expect(page.locator('.card-move-slot > button')).toHaveCount(0);
    },
    present: ['.board-card a.card-title', '.board-card a.card-move-link[aria-label^="Move… "]'],
  },
  // The timeline, in the states its links, select and names put it in. Each
  // is reached on TIMELINE_WINDOW, a window of its own in which the fixture's
  // dated task (assigned to the admin) draws a name and a bar.
  {
    name: 'the timeline filtered to a person',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, TIMELINE_WINDOW);
      await page.selectOption('#timeline-person', { label: a11yAdminCredentials.username });
      await clickSettled(page, '#timeline-person-show');
      await expect(page).toHaveURL(/\/tasks\/timeline\/person\/\d+\/from\/2032-03-01$/);
      // Then loaded: a scan straight after an internal-path change reports
      // the false `region` violation on the skip link (see the task editor
      // state above).
      await gotoSettled(page, new URL(page.url()).pathname);
      await expect(page.locator('.timeline-table caption')).toContainText(`${a11yAdminCredentials.username}'s tasks`);
    },
    present: [`.timeline-table caption:has-text("'s tasks")`, '#timeline-person', '.timeline-task-link'],
  },
  {
    name: 'the timeline at 30 days',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      // Loaded, not pressed: see the person state just above.
      await gotoSettled(page, `${TIMELINE_WINDOW}/days/30`);
      await expect(page.locator('.timeline-table thead th')).toHaveCount(31);
    },
    present: ['#timeline-days-30[aria-current="page"]', '.timeline-bar'],
  },
  {
    // Below 48rem each task is a name over its bar, the days across the
    // whole width.
    name: 'the timeline at phone width',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await page.setViewportSize({ width: 390, height: 844 });
      await gotoSettled(page, TIMELINE_WINDOW);
    },
    present: ['.timeline-task-link', '.timeline-bar'],
  },
  {
    // This week's window, so today's column is drawn (its tint and its
    // "Today" label), at phone width where the label sits above the day.
    // The 2032 window above never holds today.
    name: "the timeline at phone width with today's column",
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await page.setViewportSize({ width: 390, height: 844 });
      await gotoSettled(page, '/tasks/timeline');
    },
    present: ['.timeline-day.timeline-today', '.timeline-today-label'],
  },
  {
    // Without JavaScript the person select's Show posts the form.
    name: 'the timeline without JavaScript',
    session: 'coach',
    lane: 'tasks',
    scripted: false,
    reach: async (page) => {
      await gotoSettled(page, TIMELINE_WINDOW);
    },
    present: ['#timeline-person-show', '#timeline-person', '.timeline-task-link'],
  },
  {
    // A name, plainly clicked: the task's editor in the timeline's popup.
    name: "the timeline with a task's quick look open",
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, TIMELINE_WINDOW);
      await clickSettled(page, page.locator('a.timeline-task-link', { hasText: TIMELINE_TASK }));
      await expect(page.locator('#timeline-dialog .task-editor')).toBeVisible();
      await waitForDomQuiet(page);
    },
    present: ['#timeline-dialog[open]', '#timeline-dialog .task-editor', '#task-editor-title'],
  },
  {
    // Without JavaScript the assignees are a <details> of checkboxes, one
    // per person, saved with the task (assignee_picker.cpp's unscripted
    // side). Closed, its checkboxes are hidden and unscanned; this opens it.
    name: "the task page's assignee list without JavaScript, opened",
    session: 'coach',
    lane: 'tasks',
    scripted: false,
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await expect(page.locator('.assignee-picker-group')).toHaveCount(0);
      await page.locator('details.assignee-picker-list > summary').click();
      await expect(page.locator('details.assignee-picker-list')).toHaveAttribute('open', /.*/);
    },
    present: [
      '.assignee-picker-list[open] input[type=checkbox]',
      '.assignee-picker-list label',
    ],
  },
  {
    // A field changed and Revert changes… pressed: the page's popup asks
    // first, naming what is unsaved, Keep changes focused. Nothing is saved.
    name: 'the task page asking before it reverts unsaved changes',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await page.locator('#task-editor-end-date').fill('2026-12-18');
      await page.locator('#task-editor-end-date').blur();
      await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: End.');
      await clickSettled(page, '#task-revert');
      await expect(page.locator('#task-confirm')).toBeVisible();
      await expect(page.locator('#task-revert-safe')).toBeFocused();
    },
    present: [
      '#task-confirm[open][aria-labelledby="task-confirm-title"]',
      '#task-confirm-title',
      '#task-revert-safe',
      '#task-revert-action',
    ],
  },
  // A task's checklists (spec 2026-12-17-checklists-copy-search-design.md),
  // on the checklist task of this scheme (checklistTaskPath): a ticked item,
  // an unticked one and a 200-character one, so the grips are drawn and the
  // long text wraps. No state here writes: a refused add writes nothing and
  // the delete question is never answered.
  {
    name: 'a task page with checklists',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await openChecklistTask(page, scheme);
      // The grips' words, visually hidden (so not in present[]), scanned with
      // the page.
      await expect(page.locator('#checklist-grip-help')).toHaveCount(1);
    },
    present: [
      '#task-checklists[aria-labelledby="task-checklists-heading"]',
      '[id^="checklist-item-"][id$="-box"][aria-describedby]',
      'label[for$="-box"]',
      '.checklist-count',
      '[id$="-new"][data-checklist-add]',
      'label[for$="-new"]',
      '[id$="-grip"][aria-describedby="checklist-grip-help"]',
    ],
  },
  {
    // The board behind it: the card's "☑ 1/3" count, an image with its name.
    name: "the board card's checklist count",
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await checklistTaskPath(page, scheme);
      await expect(
        page.locator('.board-card', { hasText: checklistTaskTitle(scheme) }).locator('span.card-checklist'),
      ).toBeVisible();
    },
    present: ['.board-card span.card-checklist[role="img"]'],
  },
  {
    name: "a checklist's ⋯ menu open",
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const cid = await openChecklistTask(page, scheme);
      await clickSettled(page, `#checklist-${cid}-more`);
      await expect(page.locator(`#checklist-${cid}-menu`)).toBeVisible();
    },
    present: ['[id$="-more"][aria-expanded="true"]', '[id^="checklist-"][id$="-menu"]'],
  },
  {
    name: 'a checklist item being edited',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const cid = await openChecklistTask(page, scheme);
      const row = page.locator(`#checklist-${cid}-items > li`, { hasText: CHECKLIST_UNTICKED });
      const iid = (await row.getAttribute('id'))!.replace('checklist-item-', '');
      await clickSettled(page, `#checklist-item-${iid}-edit`);
      await expect(page.locator(`#checklist-item-${iid}-field`)).toBeFocused();
    },
    present: ['[data-checklist-edit]', '[id^="checklist-item-"][id$="-save"]', '[id^="checklist-item-"][id$="-cancel"]'],
  },
  {
    // An item added and not yet saved (checklist polish, decision 1): its
    // "Not saved" pill and Remove at the end of its checklist, and the save
    // bar naming it. Nothing is written; the next state's load drops it.
    name: 'a pending checklist item',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const cid = await openChecklistTask(page, scheme);
      await page.locator(`#checklist-${cid}-new`).fill('Spare battery strap');
      await clickSettled(page, `#checklist-${cid}-add`);
      await expect(page.locator(`#checklist-${cid}-items > li.checklist-item-pending-row`)).toHaveCount(1);
      await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: 1 checklist item.');
    },
    present: [
      'li.checklist-item-pending-row',
      'li.checklist-item-pending-row .checklist-item-pending',
      '[id^="checklist-pending-"][id$="-remove"]',
      '#save-task:not([disabled])',
    ],
  },
  {
    name: "Add checklist's name form open",
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await openChecklistTask(page, scheme);
      await clickSettled(page, '#checklist-add-open');
      await expect(page.locator('#checklist-add-name')).toBeFocused();
    },
    present: ['label[for="checklist-add-name"]', '#checklist-add-name', '#checklist-add-confirm'],
  },
  {
    // Asked, never answered: the next state's reload closes it.
    name: "Delete checklist's question",
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const cid = await openChecklistTask(page, scheme);
      await clickSettled(page, `#checklist-${cid}-more`);
      await clickSettled(page, `#checklist-${cid}-delete`);
      await expect(page.locator('#checklist-delete-safe')).toBeFocused();
    },
    present: ['#task-confirm[open]', '#checklist-delete-safe', '#checklist-delete-action'],
  },
  {
    // Add checklist with no name: refused on the field and in the panel's
    // summary; nothing is written.
    name: 'a refused checklist add',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await openChecklistTask(page, scheme);
      await clickSettled(page, '#checklist-add-open');
      await expect(page.locator('#checklist-add-name')).toBeFocused();
      await clickSettled(page, '#checklist-add-confirm');
      await expect(page.locator('#checklist-add-name')).toHaveAttribute('aria-invalid', 'true');
    },
    present: [
      '#task-checklists-summary[role="alert"]',
      '#checklist-add-name[aria-invalid="true"]',
      '#checklist-add-name-error:not(:empty)',
    ],
  },
  {
    name: 'the quick look with checklists',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await checklistTaskPath(page, scheme);
      await clickSettled(page, checklistTaskCard(page, scheme));
      await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
      await waitForDomQuiet(page);
    },
    present: ['#board-dialog #task-checklists', '#board-dialog [id$="-box"]'],
  },
  {
    // The quick look's grips (checklist polish, decision 2): drawn there as on
    // the task page, each named by the grip help inside the popup, and each
    // item's Move up over Move down as one stack.
    name: 'the quick look with a checklist grip',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await checklistTaskPath(page, scheme);
      await clickSettled(page, checklistTaskCard(page, scheme));
      await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
      await waitForDomQuiet(page);
      // The grips' words, visually hidden (so not in present[]).
      await expect(page.locator('#board-dialog #checklist-grip-help')).toHaveCount(1);
    },
    present: [
      '#board-dialog [id$="-grip"][data-checklist-grip][aria-describedby="checklist-grip-help"]',
      '#board-dialog .checklist-move-stack > [id$="-down"]',
    ],
  },
  {
    // Without scripts: a Save ticks per checklist and the header's actions as
    // plain buttons, the "+ Add checklist" form drawn open.
    name: 'checklists without scripts',
    session: 'coach',
    lane: 'tasks',
    scripted: false,
    reach: async (page, scheme) => {
      await gotoSettled(page, await checklistTaskPath(page, scheme));
      await expect(page.locator('[id$="-more"]')).toHaveCount(0);
    },
    present: ['[id$="-save-ticks"]', '[id^="checklist-"][id$="-rename"]', '#checklist-add-name'],
  },
  {
    // Delete… pressed without scripts: the question in place, its safe
    // answer autofocused. Never answered.
    name: "a checklist's delete question without scripts",
    session: 'coach',
    lane: 'tasks',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      await gotoSettled(page, await checklistTaskPath(page, scheme));
      const cid = await checklistIdOn(page);
      await clickSettled(page, `#checklist-${cid}-delete`);
      await expect(page.locator('#checklist-delete-safe')).toBeVisible();
    },
    present: ['#checklist-delete-safe[autofocus]', '#checklist-delete-action'],
  },
  {
    // The same question asked from the board's quick look: a second open
    // dialog over it, the board's confirmation popup.
    name: 'the quick look asking before it reverts unsaved changes',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await openFixtureQuickLook(page);
      const look = page.locator('#board-dialog');
      await look.locator('#task-editor-end-date').fill('2026-12-18');
      await look.locator('#task-editor-end-date').blur();
      await expect(look.locator('#task-unsaved')).toHaveText('Unsaved changes: End.');
      await clickSettled(page, look.locator('#task-revert'));
      await expect(page.locator('dialog[open]')).toHaveCount(2);
      await expect(page.locator('#task-revert-safe')).toBeFocused();
    },
    present: ['#board-dialog[open]', '#board-confirm[open]', '#board-confirm-title', '#task-revert-safe', '#task-revert-action'],
  },
  {
    // Leaving with unsaved typing (form_dirty.js): a same-tab link from a
    // dirty task page is held and asked about in the site's own popup,
    // #leave-dialog, built by site_shell on every page and opened only by the
    // script. Keep editing is focused. Nothing is saved or left.
    name: 'leave question open over a dirty editor',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#task-editor-end-date').fill('2026-12-19');
      await expect(page.locator('#task-form')).toHaveAttribute('data-dirty', '1');
      await page.getByRole('navigation', { name: 'Breadcrumb' }).getByRole('link', { name: 'Task board' }).click();
      await expect(page.locator('#leave-keep')).toBeFocused();
    },
    present: [
      'dialog#leave-dialog[open][aria-labelledby="leave-dialog-title"]',
      '#leave-dialog-title',
      '#leave-keep',
      '#leave-discard',
    ],
  },
  {
    // A stale save: someone else saved the task in another tab first, so the
    // "What changed / Theirs / Yours" panel shows above the save bar. A task
    // of its own per scheme, so the fixture task's text is never touched.
    name: 'the task page with a save conflict',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const path = await createTask(page, `A11y-states conflict, ${scheme}`);
      await gotoSettled(page, path);
      const other = await page.context().newPage();
      try {
        await gotoSettled(other, path);
        await other.locator('#task-editor-description').fill('Theirs.');
        await clickSettled(other, '#save-task');
        await expectToast(other, 'Saved.');
      } finally {
        await other.close();
      }
      await page.locator('#task-editor-description').fill('Mine.');
      await clickSettled(page, '#save-task');
      await expect(page.locator('#task-conflict')).toContainText('What changed');
    },
    present: ['#task-editor-summary', '#task-conflict h2', '#task-conflict dl', '#task-save-bar'],
  },
  {
    // A phone: the side panel collapsed under "Details", then opened.
    name: 'the task page on a phone with Details open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await page.setViewportSize({ width: 390, height: 844 });
      await gotoSettled(page, await fixtureTaskPath(page));
      await clickSettled(page, '#task-details-toggle');
      await expect(page.locator('#task-details-toggle')).toHaveAttribute('aria-expanded', 'true');
    },
    present: ['#task-details-toggle[aria-expanded="true"][aria-controls="task-details-body"]', '#task-status'],
  },
  {
    // The board's "+ New task", pressed: the popup, with "Add a person…"
    // typed into so its matches are on screen too. None of this exists until
    // the button is pressed.
    name: 'the task board with the New task popup open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks');
      await openNewTaskPopup(page);
      await page.locator('#task-assignees-search').fill('e2e');
      await expect(page.locator('#task-assignees-matches button').first()).toBeVisible();
    },
    present: [
      '#board-dialog[aria-labelledby="board-dialog-title"]',
      'label[for="task-title"]',
      '#task-title',
      'label[for="task-column"]',
      '#task-start[type="date"]',
      '#task-end[type="date"]',
      '#task-assignees-search[aria-label="Add a person"]',
      '#task-assignees-matches button[aria-label^="Add "]',
      '#task-create',
      '#task-create-open',
    ],
  },
  {
    // The popup refusing a blank title: the field's error, aria-invalid, and
    // the popup's own alert.
    name: 'the New task popup refusing a blank title',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks');
      await openNewTaskPopup(page, '#board-add-review');
      await clickSettled(page, '#task-create');
      await expect(page.locator('#task-title-error')).toHaveText('Title is required.');
    },
    present: [
      '#board-dialog-summary',
      '#task-title[aria-invalid="true"]',
      '#task-title-error:not(:empty)',
    ],
  },
  {
    // /tasks/new: the same form as a page, for a browser without JavaScript.
    name: 'the New task page',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks/new/review');
      await expect(page.locator('.new-task-page')).toBeVisible();
    },
    present: ['.new-task-page', '.new-task-back', 'label[for="task-title"]', '#task-create', '#task-create-open'],
  },
  {
    // Board settings: "+ Add a type" pressed — Name, the color picker, the
    // hex code and the chip previewing them, in the screen's one popup.
    name: '/tasks/settings with the Add a type popup open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks/settings');
      await clickSettled(page, '#tasks-settings-add-type');
      await expect(page.locator('#type-dialog')).toBeVisible();
    },
    present: [
      '#type-dialog[aria-labelledby="type-dialog-title"]',
      'label[for="type-form-name"]',
      'label[for="type-form-color"]',
      '#type-form-color[type="color"]',
      '#type-form-hex[aria-describedby="type-form-hex-error type-form-hex-help-text"]',
      '#type-form-hex-help-button',
      '.type-form-preview .settings-type-chip',
      '#type-form-save',
      '#type-form-cancel',
    ],
  },
  {
    // The Edit popup refusing a blank name: the field's error and the
    // popup's own alert.
    name: '/tasks/settings with the Edit type popup refusing a blank name',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      const id = await settingsTypeId(page);
      await clickSettled(page, `#tasks-settings-edit-${id}`);
      await expect(page.locator('#type-dialog')).toBeVisible();
      await submitForm(page, [['#type-form-name', '']], '#type-form-save');
      await expect(page.locator('#type-form-name-error')).toHaveText('Enter a name.');
    },
    present: ['#type-dialog-summary', '#type-form-name[aria-invalid="true"]', '#type-form-name-error:not(:empty)'],
  },
  {
    // "Delete…" pressed: the screen's confirmation popup asks first, naming
    // how many tasks use the type, Cancel focused.
    name: '/tasks/settings with the Delete type confirmation open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      const id = await settingsTypeId(page);
      await clickSettled(page, `#tasks-settings-delete-${id}`);
      await expect(page.locator('#type-confirm')).toBeVisible();
      await expect(page.locator('#type-delete-safe')).toBeFocused();
    },
    present: ['#type-confirm[open] .confirm-explanation', '#type-delete-safe', '#type-delete-action'],
  },
  {
    // Board settings with the attachment limit: the Attachments card's
    // field, its ceiling beside it, refusing a limit out of range (nothing
    // is saved, so the shared board's limit is left as it was).
    name: 'Board settings with the attachment limit',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks/settings');
      await expect(page.locator('#tasks-settings-max-attachment-help')).toContainText("this server's limit");
      await submitForm(page, [['#tasks-settings-max-attachment', '0']], '#tasks-settings-attachments-save');
      await expect(page.locator('#tasks-settings-max-attachment-error')).toHaveText(
        /^Enter a whole number of MB from 1 to \d+\.$/,
      );
    },
    present: [
      '#tasks-settings-attachments .settings-card-note',
      'label[for="tasks-settings-max-attachment"]',
      '#tasks-settings-max-attachment[type="number"][aria-invalid="true"]',
      '#tasks-settings-max-attachment-help',
      '#tasks-settings-max-attachment-error:not(:empty)',
      '#tasks-settings-attachments-save',
    ],
  },
  {
    // The change log opened, with at least one change in it.
    name: '/tasks/settings with the change log open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks/settings');
      // Two saves that cancel out: the log has rows, the settings do not change.
      const box = '#tasks-settings-allow_abandon';
      const before = await page.locator(box).isChecked();
      const summary = page.locator('#tasks-settings-log summary');
      const count = Number(/\((\d+)\)/.exec(await summary.innerText())![1]);
      let n = count;
      for (const checked of [!before, before]) {
        await submitForm(page, [[box, { checked }]], '#tasks-settings-save');
        n += 1;
        await expect(summary).toHaveText(`Change log (${n})`);
      }
      await clickSettled(page, '#tasks-settings-log summary');
      await expect(page.locator('#tasks-settings-log details')).toHaveAttribute('open', /.*/);
    },
    present: ['#tasks-settings-log details[open] table caption', '#tasks-settings-log tbody tr'],
  },
  {
    // The Add and Edit popup as a page, for a browser without JavaScript.
    name: 'the Edit type page',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      const id = await settingsTypeId(page);
      await gotoSettled(page, `/tasks/settings/types/${id}`);
      await expect(page.locator('.type-page')).toBeVisible();
    },
    present: ['.type-page', 'label[for="type-form-name"]', '#type-form-color[type="color"]', '#type-form-save', '#type-form-back'],
  },
  {
    // The Delete confirmation as a page.
    name: 'the Delete type page',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      const id = await settingsTypeId(page);
      await gotoSettled(page, `/tasks/settings/types/${id}/delete`);
      await expect(page.locator('.type-page')).toBeVisible();
    },
    present: [
      '.inline-confirmation[role="group"][aria-labelledby="type-delete-question"]',
      '#type-delete-question',
      '.inline-confirmation .confirm-explanation',
      '#type-delete-safe',
      '#type-delete-action',
    ],
  },
  {
    // A filtered board: Unassigned, its chip the current page, the type
    // select beside it.
    name: 'the task board filtered to Unassigned',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks/unassigned');
      await expect(page.locator('.board-card').first()).toBeVisible();
    },
    present: [
      '.board-filters[role="group"][aria-labelledby="board-filters-label"]',
      '.board-filter-chips a[aria-current="page"]',
      'label[for="board-type-filter"]',
      '.board-card',
      '[id^="board-add-"]',
    ],
  },
  {
    // A card's initials hovered: the tooltip naming its people
    // (ui::add_tooltip_group). A task of this state's own, assigned to the
    // coach, so a card with initials is on the board whatever else is.
    name: "the task board with a card's initials hovered, showing their names",
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const title = `A11y-states initials card, ${scheme}`;
      await gotoSettled(page, '/tasks');
      await openNewTaskPopup(page);
      await page.locator('#task-title').fill(title);
      await addAssignee(page, a11yCoachCredentials.username, '#task-assignees');
      await clickSettled(page, '#task-create');
      await expect(page.locator('#board-dialog')).toBeHidden();
      await gotoSettled(page, '/tasks');
      const people = page.locator('.board-card', { hasText: title }).locator('.card-people');
      await people.hover();
      await expect(people.locator('.icon-tooltip')).toBeVisible();
    },
    // :hover, so `present` names the hovered card's tooltip, not another
    // card's hidden one (the other scheme's run leaves its card behind).
    present: ['.card-people.tooltip-group[tabindex="0"][role="img"][aria-labelledby]:hover', '.card-people:hover .icon-tooltip', '.card-initial'],
  },
  {
    // A card's "⋯" pressed: the move menu open, in its new place on the card.
    name: 'the task board with a card\'s move menu open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks');
      await clickSettled(page, page.locator('.board-card').first().locator('.card-move-slot > button'));
      await expect(page.locator('.card-move-menu li').first()).toBeVisible();
    },
    present: ['.card-move-slot > button[aria-expanded="true"]', '.card-move-menu li', '.card-move-menu button'],
  },
  {
    // A card held mid-drag with a mouse: the lifted copy, the origin's ghost,
    // every column a drop target and the one under the pointer marked. None
    // of it exists until the press has moved past the lift threshold. Let go
    // with Escape afterwards, so the card stays where it was.
    name: 'the task board mid-drag (desktop)',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks');
      const card = page.locator('.board-card').first();
      await expect(card).toBeVisible();
      const home = await card.getAttribute('data-status');
      const other = page.locator(`.board-column:not([data-status="${home}"])`).first();
      const from = await card.boundingBox();
      const to = await other.boundingBox();
      expect(from && to, 'no card or no other column').toBeTruthy();
      await page.mouse.move(from!.x + 6, from!.y + 6);
      await page.mouse.down();
      await page.mouse.move(from!.x + 20, from!.y + 20, { steps: 3 });
      await page.mouse.move(to!.x + to!.width / 2, Math.max(to!.y, 0) + 60, { steps: 10 });
    },
    present: ['.board-column.is-drop-target', '.board-column.is-drop-over', '.board-drag-copy', '.board-card.is-drag-origin'],
    undo: async (page) => {
      await page.keyboard.press('Escape');
      await page.mouse.up();
    },
  },
  {
    // The same on a phone: a long press lifts, and the drop bar names every
    // column at the bottom of the window. The finger stays down (a CDP
    // session kept for undo) and ends over "Drop here to cancel".
    name: 'the task board mid-drag, with the drop bar (phone)',
    session: 'coach',
    lane: 'tasks',
    phone: true,
    reach: async (page) => {
      await gotoSettled(page, '/tasks');
      const card = page.locator('.board-card').first();
      await card.scrollIntoViewIfNeeded();
      const box = await card.boundingBox();
      expect(box, 'no card').toBeTruthy();
      heldFinger = await page.context().newCDPSession(page);
      const at = { x: box!.x + 8, y: box!.y + 8 };
      await heldFinger.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [at] });
      await page.waitForTimeout(600);
      for (let step = 1; step <= 4; step += 1) {
        await heldFinger.send('Input.dispatchTouchEvent', {
          type: 'touchMove',
          touchPoints: [{ x: at.x + step * 3, y: at.y + step * 3 }],
        });
      }
    },
    present: ['.board-drop-bar', '.board-drop-bar-target.is-current', '.board-drop-bar-cancel'],
    undo: async (page) => {
      const finger = heldFinger;
      heldFinger = null;
      if (!finger) return;
      const cancel = await page.locator('.board-drop-bar-cancel').boundingBox();
      if (cancel) {
        await finger.send('Input.dispatchTouchEvent', {
          type: 'touchMove',
          touchPoints: [{ x: cancel.x + cancel.width / 2, y: cancel.y + cancel.height / 2 }],
        });
      }
      await finger.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
      await finger.detach();
    },
  },
  {
    // A filter nothing matches: its sentence and the link back to All. A type
    // id that names no type, so nothing else in this file can make it match.
    name: 'the task board with a filter nothing matches',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks/mine/type/999999');
      await expect(page.locator('.board-no-match-text')).toBeVisible();
    },
    present: ['.board-no-match-text', '.board-no-match-link', '.board-filter-chips a[aria-current="page"]'],
  },
  {
    // A comment in the task page's Activity with its EDIT form open: a
    // textarea, its own <label for>, and two more buttons, none of which
    // exist until somebody presses Edit.
    name: 'a comment thread with its edit form open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      // A direct load, for the reason the task-editor state above gives.
      await gotoSettled(page, await fixtureTaskPath(page));
      await expect(page.locator('.comment-thread li')).not.toHaveCount(0);
      // button[...], not [id^=...]: add_form_field gives the edit textarea a
      // sibling error <div> whose id is the textarea's own plus "-error", so
      // the bare prefix matches two elements once the form is open.
      await clickSettled(page, page.locator('button[id^="comment-edit-"]').first());
      await expect(page.locator('textarea[id^="comment-edit-input-"]')).toBeVisible();
    },
    present: [
      'textarea[id^="comment-edit-input-"]',
      // add_form_field's <label for> on the edit textarea.
      'label[for^="comment-edit-input-"]',
      'button[id^="comment-save-"]',
      'button[id^="comment-cancel-"]',
    ],
  },
  {
    // "@" and the start of a name typed into the comment box: the list of
    // names mention_suggest.js builds (a listbox of options, one active) and
    // the box's aria-controls / aria-activedescendant naming it. Every board
    // account here is named e2e-…, so "@e2e" lists some.
    name: 'the comment box with the suggestion list open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await waitForDomQuiet(page);
      const box = page.locator('#comment-body');
      await box.click();
      await box.pressSequentially('Ask @e2e');
      await expect(page.locator('#mention-list [role="option"]').first()).toBeVisible();
    },
    present: [
      '#mention-list[role="listbox"]',
      '#mention-list [role="option"][aria-selected="true"]',
      '#comment-body[aria-controls="mention-list"][aria-activedescendant="mention-option-0"]',
    ],
  },
  {
    // A new SVG attachment's row saying what the cleaner removed
    // ("Removed from the SVG: an embedded picture."), shown only on the row
    // just added. A task of its own per scheme, so the fixture task's
    // attachments, which the /admin/media/tasks states count on, are untouched.
    name: 'a new SVG attachment with the cleaner\'s notice',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const path = await createTask(page, `A11y-states SVG attachment, ${scheme}`);
      await gotoSettled(page, path);
      await readyToComment(page);
      const name = `a11y-state-${scheme}.svg`;
      await page.locator('.attachment-form input[type="file"]').setInputFiles({
        name,
        mimeType: 'image/svg+xml',
        buffer: Buffer.from(
          '<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="10" height="10">' +
            '<image width="1" height="1" xlink:href="data:image/png;base64,AAAA"/>' +
            '<rect width="10" height="10" fill="#36c"/></svg>',
          'utf8',
        ),
      });
      await clickSettled(page, '#attachment-submit');
      const row = page.locator('.activity-list > li', { hasText: name });
      await expect(row.locator('.attachment-notice')).toHaveText('Removed from the SVG: an embedded picture.', {
        timeout: 20_000,
      });
      await waitForDomQuiet(page);
    },
    present: ['.activity-list > li .attachment-notice', '.activity-list > li figure.attachment'],
  },
  {
    // The same Activity with a comment's Delete pressed: the page's popup
    // asks (a question naming what goes, Cancel and Delete comment), which
    // exists only after the press. Nothing is deleted.
    name: 'a comment asking to confirm its deletion',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await expect(page.locator('.comment-actions .activity-delete')).not.toHaveCount(0);
      await clickSettled(page, page.locator('.comment-actions .activity-delete').first());
      await expect(page.locator('#task-confirm')).toBeVisible();
    },
    present: [
      '#task-confirm[open] .confirm-explanation',
      '#task-confirm button[id^="comment-delete-confirm-"][id$="-safe"]',
      '#task-confirm button[id^="comment-delete-confirm-"][id$="-action"]',
    ],
  },
  {
    // A comment's Delete pressed inside the board's quick look: the board's
    // confirmation popup, a second open dialog over it.
    name: 'the quick look asking to confirm a comment deletion',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await openFixtureQuickLook(page);
      const look = page.locator('#board-dialog');
      await expect(look.locator('.comment-actions .activity-delete')).not.toHaveCount(0);
      await clickSettled(page, look.locator('.comment-actions .activity-delete').first());
      await expect(page.locator('dialog[open]')).toHaveCount(2);
    },
    present: [
      '#board-dialog[open]',
      '#board-confirm[open] .confirm-explanation',
      '#board-confirm button[id^="comment-delete-confirm-"][id$="-safe"]',
    ],
  },
  {
    // /admin/media/tasks with a live task's name pressed: the task in the
    // quick look over the page (its own dialog, built with the screen).
    name: '/admin/media/tasks with a task open in the quick look',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await reachAttachmentsPage(page);
      await clickSettled(page, page.locator('a[data-in-place][id^="attachment-task-"]').first());
      await expect(page.locator('#attachments-task-dialog')).toBeVisible();
      await expect(page.locator('#attachments-task-dialog .task-editor')).toBeVisible();
      await waitForDomQuiet(page);
    },
    present: ['#attachments-task-dialog[open] .task-editor', '#attachments-task-dialog-title'],
    undo: async (page) => removeFixtureAttachment(page),
  },
  {
    // /admin/media/tasks with Remove pressed: the screen's popup, with the
    // warning and the reason field.
    name: '/admin/media/tasks with the Remove question open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await reachAttachmentsPage(page);
      await clickSettled(page, page.locator('button[id^="attachment-remove-"]').first());
      await expect(page.locator('#attachment-review-confirm')).toBeVisible();
    },
    present: [
      '#attachment-review-confirm[open] [id^="attachment-remove-warning-"]',
      '#attachment-review-confirm label[for^="attachment-remove-reason-"]',
      '#attachment-review-confirm button[id^="attachment-remove-confirm-"][id$="-safe"]',
      '#attachment-review-confirm button[id^="attachment-remove-confirm-"][id$="-action"]',
    ],
    undo: async (page) => removeFixtureAttachment(page),
  },
  {
    // /admin/photos with a photo in the tray (admin/photo_tray_view.cpp): the
    // card grid, its thumbnail, the uploader and date, and Delete. The empty
    // tray renders one sentence, which is all the route sweep ever saw of it.
    // The photo is uploaded through the real control and removed again in
    // undo(), because the tray is global to the shared server.
    name: 'photo tray with photos',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await uploadTrayPhoto(page);
    },
    // ...and the upload's progress status, which says "Sent." once it is in.
    present: [
      'li.photo-tray-card img[alt^="Uploaded photo"]',
      'li.photo-tray-card button[id^="photo-delete-"]',
      '#photo-tray-progress-status:has-text("Sent.")',
    ],
    undo: async (page) => {
      await deleteTrayPhotos(page);
    },
  },
  {
    // /admin/pages/<slug>/preview with no draft: the live page under the
    // "There is no draft; this is the live page" note. No screen makes a
    // draft yet; the page editor's Save draft (Task 8) adds the
    // "page preview of a draft" state.
    name: 'page preview with no draft',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await gotoSettled(page, '/admin/pages/frc/preview');
    },
    present: ['[role="note"]#preview-note h2', '#preview-back', 'h1.page-title'],
  },
  // The page editor on drafts (drafts spec §7), on the seeded ftc-1 page,
  // which page-drafts.spec.ts (on frc) never touches. Every one that saves a
  // draft discards it in undo(), so the page is left with none.
  {
    // A draft's banner, its Preview link and the bar with Discard draft…, on
    // a page load of an editor that has a draft.
    name: 'page editor with a draft banner',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await savePageDraft(page, 'ftc-1', `A11y banner ${scheme}`);
      await openPageEditorScripted(page, 'ftc-1');
    },
    present: ['#draft-banner[role="status"]', '#draft-banner-preview', '#editor-bar', '#discard-draft', '#this-page'],
    undo: async (page) => {
      await discardPageDraft(page, 'ftc-1');
    },
  },
  {
    // The changes view (draft changes and review spec): a draft's changed
    // field, its words struck and underlined, and the unchanged section
    // folded and opened to show it as it is.
    name: 'draft changes view',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await savePageDraft(page, 'ftc-1', `A11y changes ${scheme}`);
      await gotoSettled(page, '/admin/pages/ftc-1/changes/draft');
      await page.locator('#changes-unchanged-1 summary').click();
      await expect(page.locator('#changes-unchanged-1 details')).toHaveJSProperty('open', true);
    },
    present: [
      'h1#changes-heading',
      '#changes-back',
      '.changes-item .changes-tag',
      '.changes-item .changes-text s',
      '.changes-item .changes-text u',
      '#changes-unchanged-1 details[open] .changes-unchanged-section h2',
    ],
    undo: async (page) => {
      await discardPageDraft(page, 'ftc-1');
    },
  },
  {
    // Send back… pressed (draft changes and review spec, call 5): the coach's
    // question over the editor, its explanation and the optional note for
    // the student whose draft it is.
    name: 'send back question open',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await savePageDraft(page, 'ftc-1', `A11y send back ${scheme}`);
      expect(attributePageDraftTo('ftc-1', A11Y_REVIEW_AUTHOR)).toBe(1);
      await openPageEditorScripted(page, 'ftc-1');
      await clickSettled(page, '#send-back');
      await expect(page.locator('dialog#send-back-dialog[open]')).toBeVisible();
      await page.locator('#send-back-note').fill('A11y note');
    },
    present: [
      'dialog#send-back-dialog[open] #send-back-confirm-explanation',
      'dialog#send-back-dialog[open] label[for="send-back-note"]',
      'dialog#send-back-dialog[open] textarea#send-back-note',
      '#send-back-confirm-safe',
      '#send-back-confirm-action',
    ],
    undo: async (page) => {
      await discardPageDraft(page, 'ftc-1');
    },
  },
  {
    // A draft sent back: the editor's banner says who sent it back and links
    // the review task (the discard in undo() archives it).
    name: 'editor banner sent back',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await savePageDraft(page, 'ftc-1', `A11y sent back ${scheme}`);
      expect(attributePageDraftTo('ftc-1', A11Y_REVIEW_AUTHOR)).toBe(1);
      await openPageEditorScripted(page, 'ftc-1');
      await clickSettled(page, '#send-back');
      await expect(page.locator('dialog#send-back-dialog[open]')).toBeVisible();
      await clickSettled(page, '#send-back-confirm-action');
      await expectToastContaining(page, 'Sent back to ');
      await expect(page.locator('#sent-back-note')).toBeVisible();
    },
    present: ['#draft-banner[role="status"] #sent-back-note', '#sent-back-task[href*="tasks/"]'],
    undo: async (page) => {
      await discardPageDraft(page, 'ftc-1');
    },
  },
  {
    // A review's submission view (draft changes and review spec, call 3):
    // each change's "Comment on this change" link to the review task.
    name: 'draft changes: comment on this change links',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await openReviewChanges(page, scheme);
    },
    present: ['#draft-changes', '#change-item-description a.changes-comment[href*="/comment/"]'],
    undo: async (page) => {
      await discardPageDraft(page, 'ftc-1');
    },
  },
  {
    // "Comment on this change" followed: the review task's page, locked to
    // its draft (the reason beside Status), the comment box holding the
    // quote and the link, focused, with the team-wide note under it.
    name: 'review task page, comment prefilled',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await openReviewChanges(page, scheme);
      await clickSettled(page, '#change-item-description a.changes-comment');
      await expect(page.locator('#comment-body')).toBeFocused();
      await expect(page.locator('#comment-body')).toHaveValue(/^> Description — /);
    },
    present: ['#task-review-locked', '#comment-review-note', '#comment-body', '.task-description-preview'],
    undo: async (page) => {
      await discardPageDraft(page, 'ftc-1');
    },
  },
  {
    // The changes view's album (draft changes and review spec, mockup A): the
    // header line, a Replaced card with its two pictures side by side, and
    // the whole album as it will be in its own region, the changed tile
    // outlined and labelled.
    name: 'draft changes: album cards',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await replaceMediaAlbumPhoto(page);
      await gotoSettled(page, '/admin/pages/media/changes');
      await expect(page.locator('.changes-photo-replaced')).toBeVisible();
    },
    present: [
      '.changes-album .changes-album-header',
      '.changes-photo-replaced h3 .changes-tag',
      '.changes-photo-replaced .changes-pair .changes-side a.changes-picture img',
      '.changes-photo-replaced .changes-field .changes-text u',
      '.changes-strip-region[role="region"] .changes-strip-tile[data-change="replaced"] .changes-strip-label',
    ],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'media');
    },
  },
  {
    // A Replaced card's picture pressed: the full-screen viewer, Before
    // pressed so the photo on the site shows.
    name: 'draft changes: photo viewer open',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await replaceMediaAlbumPhoto(page);
      await gotoSettled(page, '/admin/pages/media/changes');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, page.locator('.changes-photo-replaced .changes-side a.changes-picture').last());
      await expect(page.locator('dialog#changes-photo-dialog[open]')).toBeVisible();
      await clickSettled(page, '#changes-photo-first');
      await expect(page.locator('#changes-photo-first')).toHaveAttribute('aria-pressed', 'true');
    },
    present: [
      'dialog#changes-photo-dialog[open] #changes-photo-dialog-title',
      '#changes-photo-first[aria-pressed="true"]',
      '#changes-photo-second[aria-pressed="false"]',
      'dialog#changes-photo-dialog[open] img.changes-viewer-picture',
      'dialog#changes-photo-dialog[open] .changes-viewer-caption',
    ],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'media');
    },
  },
  {
    // /admin/worklists/drafts with a row in it (drafts spec §9): the tiles
    // with Drafts waiting for review current, and the table of drafts. With
    // no draft anywhere the page is one sentence, so reach() saves one.
    name: 'drafts worklist',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await savePageDraft(page, 'ftc-1', `A11y drafts list ${scheme}`);
      await gotoSettled(page, '/admin/worklists/drafts');
    },
    present: [
      '#tile-drafts[aria-current="page"]',
      '#dashboard-drafts table caption',
      '#dashboard-drafts tr[id^="draft-row-"] th a',
      // Each row's Preview of the submitted draft (/preview/draft).
      '#dashboard-drafts a[id^="draft-preview-page-"]',
    ],
    undo: async (page) => {
      await discardPageDraft(page, 'ftc-1');
    },
  },
  {
    // Typed and stored as the coach's working copy (working-copy spec): the
    // bar's plain-text status says so, and Discard my changes… is shown.
    name: 'page editor with a stored working copy',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await openPageEditorScripted(page, 'ftc-1');
      await setForm(page, [['#page-meta-description', `A11y stored ${scheme}`]]);
      await expect(page.locator('#discard-mine')).toBeVisible({ timeout: 15_000 });
      await expect(page.locator('#editor-bar-status')).toHaveText('All changes saved');
    },
    present: ['#editor-bar-status', '#discard-mine', '#save-draft', '#publish-page', '#preview-draft'],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // A store the database refused: the failure in the bar and the screen's
    // summary, and Try again shown. undo() lets stores through again and
    // discards whatever copy was stored.
    name: 'page editor after a failed store, with Try again',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await openPageEditorScripted(page, 'ftc-1');
      refuseWorkingCopyStores(a11yCoachCredentials.username);
      await setForm(page, [['#page-meta-description', `A11y failed store ${scheme}`]]);
      await expect(page.locator('#working-retry')).toBeVisible({ timeout: 15_000 });
    },
    present: ['#working-retry', '#editor-bar-status', '#page-editor-summary'],
    undo: async (page) => {
      allowWorkingCopyStores(a11yCoachCredentials.username);
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // Leaving after a failed store: the leave question in its working-copy
    // words, "Your last changes aren't saved yet. Leave anyway?".
    name: 'leave question after a failed store',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await openPageEditorScripted(page, 'ftc-1');
      refuseWorkingCopyStores(a11yCoachCredentials.username);
      await setForm(page, [['#page-meta-description', `A11y failed leave ${scheme}`]]);
      await expect(page.locator('#working-retry')).toBeVisible({ timeout: 15_000 });
      await page.locator('a.site-brand').click();
      await expect(page.locator('dialog#leave-dialog[open] #leave-dialog-title')).toHaveText(
        "Your last changes aren't saved yet. Leave anyway?",
      );
    },
    present: ['dialog#leave-dialog[open] #leave-keep', 'dialog#leave-dialog[open] #leave-discard'],
    undo: async (page) => {
      await page.locator('#leave-keep').click();
      allowWorkingCopyStores(a11yCoachCredentials.username);
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // A second tab of the same person: its store finds the first tab's copy
    // and it stops, saying so in the bar and the summary.
    name: 'page editor in a second tab',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await openPageEditorScripted(page, 'ftc-1');
      const first = await page.context().newPage();
      try {
        await openPageEditorScripted(first, 'ftc-1');
        await setForm(first, [['#page-meta-description', `A11y first tab ${scheme}`]]);
        await expect(first.locator('#discard-mine')).toBeVisible({ timeout: 15_000 });
      } finally {
        await first.close();
      }
      await setForm(page, [['#page-meta-description', `A11y second tab ${scheme}`]]);
      await expect(page.locator('#page-editor-summary')).toHaveText(
        "You're editing this in another tab or window. Reload this page to continue here.",
        { timeout: 15_000 },
      );
    },
    present: ['#page-editor-summary', '#editor-bar-status'],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // Right after Submit for review: the draft banner, no copy.
    name: 'page editor after Submit for review',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await savePageDraft(page, 'ftc-1', `A11y saved ${scheme}`);
    },
    present: ['#save-draft', '#editor-bar-status', '#draft-banner'],
    undo: async (page) => {
      await discardPageDraft(page, 'ftc-1');
    },
  },
  {
    // A page section open (accordion spec §3): its summary bar, its fields,
    // and the move buttons with First and Move earlier disabled on the first
    // section. On ftc-1; nothing is saved.
    name: 'page editor, a section open',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await openPageEditorScripted(page, 'ftc-1');
      const [first] = await sectionIds(page);
      await openSection(page, first);
      await expect(page.locator(`#${first}-first`)).toBeDisabled();
    },
    present: [
      '[data-section-list] > [data-section-index="0"] > details[open] > summary',
      '[data-section-index="0"] [id$="-type"]',
      '[data-section-index="0"] [id$="-later"]',
    ],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // A page editor's field help pressed: the Slug field's bubble pinned on
    // screen, which exists only after a hover, a focus or a press.
    name: 'page editor, a field help bubble pinned open',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await openPageEditorScripted(page, 'ftc-1');
      const button = page.locator('#page-slug-help-button');
      await button.click();
      await expect(button).toHaveAttribute('aria-expanded', 'true');
    },
    present: ['#page-slug-help-button[aria-expanded="true"] .icon-tooltip'],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // A page section mid-drag on a phone: a long press lifts it, the orange
    // drop bar shows where it would land. The finger stays down (a CDP
    // session kept for undo) and is cancelled, never lifted, so nothing
    // moves.
    name: 'page editor, a section mid-drag (phone)',
    session: 'coach',
    lane: 'drafts',
    phone: true,
    reach: async (page) => {
      await discardUnsavedCopy(page, GALLERY_SLUG);
      await openPageEditorScripted(page, GALLERY_SLUG);
      const ids = await sectionIds(page);
      const bar = page.locator(`#${ids[0]} > details > summary`);
      await bar.scrollIntoViewIfNeeded();
      const box = await bar.boundingBox();
      expect(box, 'no section bar').toBeTruthy();
      heldFinger = await page.context().newCDPSession(page);
      const at = { x: box!.x + box!.width / 2, y: box!.y + box!.height / 2 };
      await heldFinger.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [at] });
      await page.waitForTimeout(650);
      // Over the lower part of the second section's bar: the drop bar
      // shows only where a drop would change something.
      const second = await page.locator(`#${ids[1]} > details > summary`).boundingBox();
      expect(second, 'no second section bar').toBeTruthy();
      const to = { x: at.x, y: second!.y + second!.height * 0.8 };
      for (let step = 1; step <= 6; step += 1) {
        await heldFinger.send('Input.dispatchTouchEvent', {
          type: 'touchMove',
          touchPoints: [{ x: at.x, y: at.y + ((to.y - at.y) * step) / 6 }],
        });
      }
    },
    present: ['body > .section-drop-bar', '.is-drag-origin'],
    undo: async (page) => {
      const finger = heldFinger;
      heldFinger = null;
      if (finger) {
        // Cancel, never lift: a touchEnd over this slot would drop the
        // section and store a reordered working copy. touchCancel puts
        // everything back and sends nothing (section_drag.js).
        await finger.send('Input.dispatchTouchEvent', { type: 'touchCancel', touchPoints: [] });
        await finger.detach();
      }
      await expect(page.locator('body > .section-drop-bar')).toHaveCount(0);
      await discardUnsavedCopy(page, GALLERY_SLUG);
    },
  },
  {
    // A section image's place fields (alt text per use) as they open:
    // "Decorative only" first, unticked, with its hint, then Alt text and its
    // hint, then Credit. On ftc-1's seeded image section; nothing is saved.
    name: 'page editor, section image with Decorative only unticked',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await openPageEditorScripted(page, 'ftc-1');
      const fields = page.locator('[id^="section-"][id$="-placement"]').first();
      await revealSection(page, '[id^="section-"][id$="-placement"]');
      await expect(fields).toBeVisible();
      await expect(fields.getByRole('switch', { name: 'Decorative only' })).not.toBeChecked();
      await expect(fields.locator('input[id$="-alt"]')).toBeVisible();
    },
    present: [
      '[id^="section-"][id$="-placement"] .place-decorative-box input[type="checkbox"]:not(:checked)',
      '[id^="section-"][id$="-placement"] [id$="-decorative-hint"]',
      '[id^="section-"][id$="-placement"] input[id$="-alt"]',
      '[id^="section-"][id$="-placement"] [id$="-alt-hint"]',
      '[id^="section-"][id$="-placement"] input[id$="-credit"]',
    ],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // A section image's place fields (alt text per use) with Decorative
    // only ticked: Alt text hidden and cleared, the ticked box and its hint
    // and Credit shown. On ftc-1's seeded image section; nothing is saved.
    name: 'page editor, section image with Decorative ticked',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await openPageEditorScripted(page, 'ftc-1');
      const fields = page.locator('[id^="section-"][id$="-placement"]').first();
      await revealSection(page, '[id^="section-"][id$="-placement"]');
      await expect(fields).toBeVisible();
      await fields.locator('input[type="checkbox"]').check();
      await expect(fields.locator('input[id$="-alt"]')).toBeHidden();
    },
    present: [
      '[id^="section-"][id$="-placement"] .place-decorative-box input[type="checkbox"]:checked',
      '[id^="section-"][id$="-placement"] [id$="-decorative-hint"]',
      '[id^="section-"][id$="-placement"] input[id$="-credit"]',
    ],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // The same fields after Save draft found the image with no description:
    // the refusal on Alt text and in the editor's summary. Nothing is saved.
    name: 'page editor, section image refused for a missing description',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await openPageEditorScripted(page, 'ftc-1');
      const alt = page.locator('[id^="section-"][id$="-placement"] input[id$="-alt"]').first();
      await revealSection(page, '[id^="section-"][id$="-placement"]');
      await setForm(page, [[`#${await alt.getAttribute('id')}`, '']]);
      await clickSettled(page, '#save-draft');
      await expect(page.locator('[id^="section-"][id$="-alt-error"]').first()).toHaveText(
        'Describe this image, or tick Decorative.',
      );
    },
    present: [
      '[id^="section-"][id$="-placement"] input[id$="-alt"][aria-invalid="true"]',
      '[id^="section-"][id$="-alt-error"]',
      '[id^="section-"][id$="-alt-hint"]',
      '#page-editor-summary',
    ],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // Discard draft…'s question, in the editor's popup.
    name: 'discard draft confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await savePageDraft(page, 'ftc-1', `A11y discard ${scheme}`);
      await clickSettled(page, '#discard-draft');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: ['dialog#editor-dialog[open] #discard-draft-confirm', 'dialog#editor-dialog[open] #confirm-keep'],
    undo: async (page) => {
      await clickSettled(page, '#discard-draft-confirm');
      await expect(page.locator('#discard-draft')).toHaveCount(0);
    },
  },
  // The coach's working copy, the editor opened again over it: the note
  // ("Your changes from … aren't submitted yet.") and Discard my changes….
  // undo() discards the copy.
  {
    name: 'page editor with a working copy note',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await keepUnsavedCopy(page, 'ftc-1', `A11y unsaved copy ${scheme}`);
    },
    present: ['#unsaved-note', '#unsaved-note-text', '#discard-mine', '#editor-bar-status'],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // Discard my changes…'s question, in the editor's popup.
    name: 'discard my changes confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await keepUnsavedCopy(page, 'ftc-1', `A11y discard copy ${scheme}`);
      await clickSettled(page, '#discard-mine');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: ['dialog#editor-dialog[open] #discard-mine-confirm', 'dialog#editor-dialog[open] #confirm-keep'],
    undo: async (page) => {
      await clickSettled(page, '#discard-mine-confirm');
      await expect(page.locator('#unsaved-note')).toHaveCount(0);
    },
  },
  {
    // /admin/pages/<slug>/preview with a working copy of this person's: the
    // copy drawn as the page, under "Preview of your changes — not on the
    // site" and Back to the editor. undo() discards the copy.
    name: 'preview of your changes',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await openPageEditorScripted(page, 'ftc-1');
      await setForm(page, [['#page-title', `A11y unsaved title ${scheme}`]]);
      await clickSettled(page, '#preview-draft');
      await page.waitForURL(/\/admin\/pages\/ftc-1\/preview$/);
      // Loaded, not reached in the session: a page reached in place keeps
      // the first document's base for its skip link.
      await gotoSettled(page, '/admin/pages/ftc-1/preview');
      await expect(page.locator('#preview-note h2')).toHaveText('Preview of your changes — not on the site');
      await expect(page.locator('h1.page-title')).toHaveText(`A11y unsaved title ${scheme}`);
    },
    present: ['[role="note"]#preview-note h2', '#preview-back', 'h1.page-title'],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // A copy whose snapshot no longer reads: the note says so over what is
    // saved. undo() discards it from the editor's note.
    name: 'preview of your changes that could not be read',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await keepUnsavedCopy(page, 'ftc-1', `A11y unreadable copy ${scheme}`);
      expect(corruptUnsavedCopiesOf(a11yCoachCredentials.username, 'page')).toBeGreaterThan(0);
      await gotoSettled(page, '/admin/pages/ftc-1/preview');
      await expect(page.locator('#preview-note-copy')).toContainText('could not be read');
    },
    present: ['[role="note"]#preview-note h2', '#preview-note-copy', 'h1.page-title'],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
    },
  },
  {
    // /admin/pages/<slug>/preview/draft, the submitted draft's own preview
    // (the drafts list and the editor's banner link it): a changed title, and
    // a new section showing a photo from the tray, placed through the picker
    // with its alt text, drawn through /unlisted/tray/.
    name: 'page preview of a draft',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await draftWithTrayPhoto(page, 'ftc-1', 'A photo from the tray, in a preview', [
        ['#page-title', 'A11y drafted title'],
        ['#<new>-body', `A11y preview ${scheme}`],
      ]);
      await gotoSettled(page, '/admin/pages/ftc-1/preview/draft');
      await expect(page.locator('h1.page-title')).toHaveText('A11y drafted title');
    },
    present: [
      '[role="note"]#preview-note h2',
      '#preview-back',
      'h1.page-title',
      'img[alt="A photo from the tray, in a preview"][src*="/unlisted/tray/"]',
    ],
    undo: async (page) => {
      await discardPageDraft(page, 'ftc-1');
      await deleteTrayPhotos(page);
    },
  },
  {
    // The picker's placement step (drafts spec §4) for a photo still in the
    // tray: "Not yet on the site", alt text as used here (refused empty, so
    // its error shows), credit, Back and Use this image. On ftc-1, a draft
    // section added for it; nothing is chosen. Undo closes the picker,
    // discards the draft and empties the tray.
    name: 'picker placement step',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
      const photo = await uploadTrayPhoto(page);
      const prefix = await addDraftSection(page, 'ftc-1');
      await openPlacementStep(page, `${prefix}-asset-key`, photo.key);
      await clickSettled(page, '#placement-done');
      await expect(page.locator('#placement-alt-error')).toHaveText('Describe this image, or tick Decorative.');
    },
    present: [
      'dialog#picker-dialog[open] #placement-heading',
      'dialog#picker-dialog[open] #placement-picture',
      'dialog#picker-dialog[open] #placement-tray-note',
      'dialog#picker-dialog[open] #placement-alt[aria-invalid="true"]',
      'dialog#picker-dialog[open] #placement-alt-error',
      'dialog#picker-dialog[open] #placement-credit',
      'dialog#picker-dialog[open] #placement-back',
      'dialog#picker-dialog[open] #placement-done',
    ],
    undo: async (page) => {
      await page.keyboard.press('Escape');
      await expect(page.locator('dialog#picker-dialog[open]')).toHaveCount(0);
      await discardPageDraft(page, 'ftc-1');
      await deleteTrayPhotos(page);
    },
  },
  {
    // Publish…'s question (drafts spec §3): the summary, the list of fields
    // still saying NEEDS-INPUT, and a photo from the tray going on the site.
    // On ftc-1, a draft adding a section that shows a tray photo, placed
    // through the picker with its alt text, and a NEEDS-INPUT body. Nothing is
    // published: undo keeps editing, discards the draft and empties the tray.
    name: 'publish confirmation with NEEDS-INPUT and new photos',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await draftWithTrayPhoto(page, 'ftc-1', 'A photo from the tray, going on the site', [
        ['#<new>-body', `NEEDS-INPUT: a11y ${scheme}`],
      ]);
      await openPageEditorScripted(page, 'ftc-1');
      await clickSettled(page, '#publish-page');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: [
      'dialog#editor-dialog[open] #publish-summary',
      'dialog#editor-dialog[open] #publish-see-changes',
      'dialog#editor-dialog[open] #publish-needs-input li',
      'dialog#editor-dialog[open] #publish-photos img[alt]',
      // The alt text written for the photo, as visible words beside it.
      'dialog#editor-dialog[open] #publish-photos .publish-photo-words p',
      'dialog#editor-dialog[open] #publish-confirm',
      'dialog#editor-dialog[open] #confirm-keep',
    ],
    undo: async (page) => {
      await clickSettled(page, '#confirm-keep');
      await discardPageDraft(page, 'ftc-1');
      await deleteTrayPhotos(page);
    },
  },
  {
    // The robot editor on drafts: a draft's banner, its Preview link, the bar
    // with Discard draft…, the gallery and "This robot", on a page load.
    name: 'robot editor with a draft banner',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await saveRobotDraft(page, `A11y robot banner ${scheme}`);
      await openRobotDraftEditor(page);
    },
    present: [
      '#draft-banner[role="status"]',
      '#draft-banner-preview',
      '#editor-bar',
      '#discard-draft',
      '#robot-gallery-album-photos',
      '#this-robot',
      '#unpublish-robot',
    ],
    undo: async (page) => {
      await discardRobotDraft(page);
    },
  },
  {
    // The hero's placement fields under its key (Alt text, as used here, and
    // Credit), shown once the key names a photo in the tray: a coach types a
    // tray photo's key. Nothing is saved; undo empties the tray.
    name: 'robot editor hero placement fields',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      const photo = await uploadTrayPhoto(page);
      await openRobotDraftEditor(page);
      await page.locator('#robot-hero-asset-key').fill(photo.key);
      await page.locator('#robot-hero-asset-key').blur();
      await expect(page.locator('#robot-hero-placement')).toBeVisible();
    },
    present: ['#robot-hero-placement', '#robot-hero-alt', '#robot-hero-credit'],
    undo: async (page) => {
      // The key typed was stored in the coach's working copy, which counts
      // as a use of the photo: the copy goes first.
      await openRobotDraftEditor(page);
      await discardMineIfAny(page);
      await deleteTrayPhotos(page);
    },
  },
  {
    // The same hero placement (placed_image_field) with "Decorative only"
    // ticked: Alt text hidden and cleared, the ticked box, its hint and
    // Credit shown, as a page section's image is. Nothing is saved; undo
    // empties the tray.
    name: 'robot editor hero placement with Decorative ticked',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      const photo = await uploadTrayPhoto(page);
      await openRobotDraftEditor(page);
      await page.locator('#robot-hero-asset-key').fill(photo.key);
      await page.locator('#robot-hero-asset-key').blur();
      await expect(page.locator('#robot-hero-placement')).toBeVisible();
      await page.locator('#robot-hero-decorative').check();
      await expect(page.locator('#robot-hero-alt')).toBeHidden();
    },
    present: [
      '#robot-hero-placement .place-decorative-box input#robot-hero-decorative:checked',
      '#robot-hero-decorative-hint',
      '#robot-hero-credit',
    ],
    undo: async (page) => {
      await openRobotDraftEditor(page);
      await discardMineIfAny(page);
      await deleteTrayPhotos(page);
    },
  },
  {
    // Publish…'s question for a robot's draft, with its summary. Answered
    // Keep editing; the draft is discarded.
    name: 'robot publish confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await saveRobotDraft(page, `NEEDS-INPUT: a11y robot ${scheme}`);
      await openRobotDraftEditor(page);
      await clickSettled(page, '#publish-robot');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: [
      'dialog#editor-dialog[open] #publish-summary',
      'dialog#editor-dialog[open] #publish-see-changes',
      'dialog#editor-dialog[open] #publish-needs-input li',
      'dialog#editor-dialog[open] #publish-confirm',
      'dialog#editor-dialog[open] #confirm-keep',
    ],
    undo: async (page) => {
      await clickSettled(page, '#confirm-keep');
      await discardRobotDraft(page);
    },
  },
  {
    // Delete robot…'s question, in the editor's popup. Answered Keep
    // editing: the robot stays.
    name: 'robot delete confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await openRobotDraftEditor(page);
      await clickSettled(page, '#delete-robot');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: ['dialog#editor-dialog[open] #delete-robot-confirm', 'dialog#editor-dialog[open] #confirm-keep'],
    undo: async (page) => {
      await clickSettled(page, '#confirm-keep');
      await expect(page.locator('dialog#editor-dialog[open]')).toHaveCount(0);
    },
  },
  {
    // The sponsor editor on drafts: a draft's banner, its Preview link, the
    // bar with Discard draft… and "This sponsor", on a page load.
    name: 'sponsor editor with a draft banner',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await saveSponsorDraft(page, `Gene Haas Foundation (a11y ${scheme})`);
      await openSponsorDraftEditor(page);
    },
    present: [
      '#draft-banner[role="status"]',
      '#draft-banner-preview',
      '#editor-bar',
      '#discard-draft',
      '#this-sponsor',
      '#unpublish-sponsor',
    ],
    undo: async (page) => {
      await discardSponsorDraft(page);
    },
  },
  {
    // The logo's placement fields under its key (Alt text, as used here, and
    // Credit), shown once the key names a photo in the tray: a coach types a
    // tray photo's key. Nothing is saved; undo empties the tray.
    name: 'sponsor editor logo placement fields',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      const photo = await uploadTrayPhoto(page);
      await openSponsorDraftEditor(page);
      await page.locator('#sponsor-logo-asset-key').fill(photo.key);
      await page.locator('#sponsor-logo-asset-key').blur();
      await expect(page.locator('#sponsor-logo-placement')).toBeVisible();
    },
    present: ['#sponsor-logo-placement', '#sponsor-logo-alt', '#sponsor-logo-credit'],
    undo: async (page) => {
      // The key typed was stored in the coach's working copy, which counts
      // as a use of the photo: the copy goes first.
      await openSponsorDraftEditor(page);
      await discardMineIfAny(page);
      await deleteTrayPhotos(page);
    },
  },
  {
    // Publish…'s question for a sponsor's draft, with its summary and the
    // NEEDS-INPUT list. Answered Keep editing; the draft is discarded.
    name: 'sponsor publish confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await saveSponsorDraft(page, `NEEDS-INPUT: a11y sponsor ${scheme}`);
      await openSponsorDraftEditor(page);
      await clickSettled(page, '#publish-sponsor');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: [
      'dialog#editor-dialog[open] #publish-summary',
      'dialog#editor-dialog[open] #publish-see-changes',
      'dialog#editor-dialog[open] #publish-needs-input li',
      'dialog#editor-dialog[open] #publish-confirm',
      'dialog#editor-dialog[open] #confirm-keep',
    ],
    undo: async (page) => {
      await clickSettled(page, '#confirm-keep');
      await discardSponsorDraft(page);
    },
  },
  {
    // Delete sponsor…'s question, in the editor's popup. Answered Keep
    // editing: the sponsor stays.
    name: 'sponsor delete confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await openSponsorDraftEditor(page);
      await clickSettled(page, '#delete-sponsor');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: ['dialog#editor-dialog[open] #delete-sponsor-confirm', 'dialog#editor-dialog[open] #confirm-keep'],
    undo: async (page) => {
      await clickSettled(page, '#confirm-keep');
      await expect(page.locator('dialog#editor-dialog[open]')).toHaveCount(0);
    },
  },
  {
    // Unpublish…'s question for a robot, in the editor's popup. Answered
    // Keep editing: the robot stays live.
    name: 'robot unpublish confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await openRobotDraftEditor(page);
      await clickSettled(page, '#unpublish-robot');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: ['dialog#editor-dialog[open] #unpublish-confirm', 'dialog#editor-dialog[open] #confirm-keep'],
    undo: async (page) => {
      await clickSettled(page, '#confirm-keep');
      await expect(page.locator('dialog#editor-dialog[open]')).toHaveCount(0);
    },
  },
  {
    // Unpublish…'s question for a sponsor, in the editor's popup. Answered
    // Keep editing: the sponsor stays live.
    name: 'sponsor unpublish confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await openSponsorDraftEditor(page);
      await clickSettled(page, '#unpublish-sponsor');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: ['dialog#editor-dialog[open] #unpublish-confirm', 'dialog#editor-dialog[open] #confirm-keep'],
    undo: async (page) => {
      await clickSettled(page, '#confirm-keep');
      await expect(page.locator('dialog#editor-dialog[open]')).toHaveCount(0);
    },
  },
  {
    // The event editor on drafts: a draft's banner, its Preview link, the
    // bar with Discard draft… and "This event", on a page load.
    name: 'event editor with a draft banner',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await createA11yEvent(page, a11yEventTitle('banner', scheme));
    },
    present: [
      '#draft-banner[role="status"]',
      '#draft-banner-preview',
      '#editor-bar',
      '#discard-draft',
      '#this-event',
      '#delete-event',
    ],
    undo: async (page, scheme) => {
      await deleteA11yEvent(page, a11yEventTitle('banner', scheme));
    },
  },
  {
    // The event editor with All day ticked (saved, and opened on a page
    // load): the start and end time fields hidden, the date and the boxes
    // shown.
    name: 'event editor, all day',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      const title = a11yEventTitle('all day', scheme);
      await createA11yEvent(page, title);
      await setForm(page, [['#event-all-day', { checked: true }]]);
      await page.locator('#save-draft').click();
      await expectToast(page, 'Submitted for review.');
      await openA11yEvent(page, title);
      await expect(page.locator('#event-start-time')).toBeHidden();
    },
    present: ['#event-date', '#event-all-day', '#event-ends-later-day'],
    undo: async (page, scheme) => {
      await deleteA11yEvent(page, a11yEventTitle('all day', scheme));
    },
  },
  {
    // The event editor with an end time on a later day: every picker and
    // every box shown.
    name: 'event editor with end time and later day',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      const title = a11yEventTitle('end time', scheme);
      await createA11yEvent(page, title);
      await setForm(page, [
        ['#event-has-end-time', { checked: true }],
        ['#event-ends-later-day', { checked: true }],
      ]);
      await setForm(page, [
        ['#event-end-time', '17:00'],
        ['#event-end-date', '2099-04-20'],
      ]);
      await page.locator('#save-draft').click();
      await expectToast(page, 'Submitted for review.');
      await openA11yEvent(page, title);
    },
    present: ['#event-start-time', '#event-has-end-time', '#event-end-time', '#event-end-date'],
    undo: async (page, scheme) => {
      await deleteA11yEvent(page, a11yEventTitle('end time', scheme));
    },
  },
  {
    // The event editor refusing its End date: a later day before the start.
    // Save draft refuses, the field marked invalid with its error, and the
    // summary says so. Never saved; undo deletes the event.
    name: 'event editor refusing an end date before the start',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      const title = a11yEventTitle('end date refused', scheme);
      await createA11yEvent(page, title);
      await setForm(page, [
        ['#event-date', '2099-04-18'],
        ['#event-ends-later-day', { checked: true }],
      ]);
      await setForm(page, [['#event-end-date', '2099-04-10']]);
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#event-end-date')).toHaveAttribute('aria-invalid', 'true');
    },
    present: [
      '#event-editor-summary',
      '#event-end-date[aria-invalid="true"]',
      '#event-end-date-error:not(:empty)',
    ],
    undo: async (page, scheme) => {
      await deleteA11yEvent(page, a11yEventTitle('end date refused', scheme));
    },
  },
  {
    // Upcoming Events with an event happening now: one published here, all
    // day from yesterday to tomorrow (UTC dates, so on now in any team zone),
    // drawn under "Happening now" above "Coming up". Undo deletes it.
    name: 'Upcoming Events with an event happening now',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      const title = a11yEventTitle('happening now', scheme);
      const iso = (offset: number) => new Date(Date.now() + offset * 86_400_000).toISOString().slice(0, 10);
      await createA11yEvent(page, title);
      await setForm(page, [
        ['#event-all-day', { checked: true }],
        ['#event-date', iso(-1)],
        ['#event-ends-later-day', { checked: true }],
      ]);
      await setForm(page, [['#event-end-date', iso(1)]]);
      await clickSettled(page, '#publish-event');
      await clickSettled(page, page.locator('dialog#editor-dialog[open] #publish-confirm'));
      await expectToastContaining(page, 'Published.');
      await gotoSettled(page, '/upcoming-events');
      await expect(page.locator('main li.event').filter({ hasText: title })).toBeVisible();
    },
    present: ['main h2:text-is("Happening now")', 'main h2:text-is("Coming up")', 'main li.event time'],
    undo: async (page, scheme) => {
      await deleteA11yEvent(page, a11yEventTitle('happening now', scheme));
    },
  },
  {
    // Publish…'s question for an event's draft, with its summary and the
    // NEEDS-INPUT list (a marker in the description). Answered Keep editing;
    // the event is deleted.
    name: 'event publish confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      const title = a11yEventTitle('publish', scheme);
      await createA11yEvent(page, title);
      await setForm(page, [['#event-description', `NEEDS-INPUT: a11y event ${scheme}`]]);
      await page.locator('#save-draft').click();
      await expectToast(page, 'Submitted for review.');
      await openA11yEvent(page, title);
      await clickSettled(page, '#publish-event');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: [
      'dialog#editor-dialog[open] #publish-summary',
      'dialog#editor-dialog[open] #publish-see-changes',
      'dialog#editor-dialog[open] #publish-needs-input li',
      'dialog#editor-dialog[open] #publish-confirm',
      'dialog#editor-dialog[open] #confirm-keep',
    ],
    undo: async (page, scheme) => {
      await clickSettled(page, '#confirm-keep');
      await deleteA11yEvent(page, a11yEventTitle('publish', scheme));
    },
  },
  {
    // Delete event…'s question, in the editor's popup. Answered Keep
    // editing; undo then deletes the event for real.
    name: 'event delete confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      await createA11yEvent(page, a11yEventTitle('delete', scheme));
      await clickSettled(page, '#delete-event');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: ['dialog#editor-dialog[open] #delete-event-confirm', 'dialog#editor-dialog[open] #confirm-keep'],
    undo: async (page, scheme) => {
      await clickSettled(page, '#confirm-keep');
      await expect(page.locator('dialog#editor-dialog[open]')).toHaveCount(0);
      await deleteA11yEvent(page, a11yEventTitle('delete', scheme));
    },
  },
  {
    // Unpublish…'s question for a live event (published here, in the past
    // so Upcoming Events never shows it), in the editor's popup. Answered
    // Keep editing; undo deletes the event.
    name: 'event unpublish confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page, scheme) => {
      const title = a11yEventTitle('unpublish', scheme);
      await createA11yEvent(page, title);
      await setForm(page, [['#event-date', '2001-03-12'], ['#event-start-time', '08:30']]);
      await clickSettled(page, '#publish-event');
      await clickSettled(page, page.locator('dialog#editor-dialog[open] #publish-confirm'));
      await expectToastContaining(page, 'Published.');
      await openA11yEvent(page, title);
      await clickSettled(page, '#unpublish-event');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: ['dialog#editor-dialog[open] #unpublish-confirm', 'dialog#editor-dialog[open] #confirm-keep'],
    undo: async (page, scheme) => {
      await clickSettled(page, '#confirm-keep');
      await deleteA11yEvent(page, a11yEventTitle('unpublish', scheme));
    },
  },
  {
    // Unpublish…'s question, in the editor's popup, on the live ftc-1 page.
    // Answered Keep editing: the page stays live.
    name: 'unpublish confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      await discardUnsavedCopy(page, 'ftc-1');
      await openPageEditorScripted(page, 'ftc-1');
      await clickSettled(page, '#unpublish-page');
      await expect(page.locator('dialog#editor-dialog[open]')).toBeVisible();
    },
    present: ['dialog#editor-dialog[open] #unpublish-confirm', 'dialog#editor-dialog[open] #confirm-keep'],
    undo: async (page) => {
      await clickSettled(page, '#confirm-keep');
      await expect(page.locator('dialog#editor-dialog[open]')).toHaveCount(0);
    },
  },
  {
    // The Delete confirmation, the screen's ui::confirm_popup over the grid.
    name: 'photo tray delete confirmation',
    session: 'coach',
    lane: 'drafts',
    reach: async (page) => {
      const photo = await uploadTrayPhoto(page);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, trayCard(page, photo.file).locator('button[id^="photo-delete-"]'));
      await expect(page.locator('dialog#photo-tray-dialog[open]')).toBeVisible();
    },
    present: [
      'dialog#photo-tray-dialog[open][aria-labelledby="photo-tray-dialog-title"]',
      'dialog#photo-tray-dialog[open] .confirm-explanation',
      'dialog#photo-tray-dialog[open] #photo-delete-safe',
      'dialog#photo-tray-dialog[open] #photo-delete-action',
    ],
    undo: async (page) => {
      // The popup is still open: Cancel it, then remove the photo.
      await clickSettled(page, '#photo-delete-safe');
      await deleteTrayPhotos(page);
    },
  },
  {
    // /admin/media/tasks with its ORPHAN REPORT in its noisy state.
    //
    // Same shape as the five recorded blind spots: the route is already in
    // admin.spec.ts's sweep, but only ever with disk and database in
    // agreement, which renders ONE quiet sentence. The state that matters
    // renders a warning paragraph, up to three <h3> sections and a <ul> under
    // each — none of which any scan in this suite had ever seen. Heading order
    // is the specific risk: those <h3>s sit under this section's own <h2> and
    // ABOVE the attachment rows' <h3>s under a second <h2>, and
    // attachment_review.cpp's own comments record that axe has caught a
    // skipped level on this very screen before.
    //
    // Reached by writing files rather than by clicking, because there is no
    // control anywhere in the application that creates an orphan — which is
    // the point of the feature. A hand edit to the folder is exactly what
    // docs/known-issues.md describes an operator having done.
    name: 'the task attachment review with orphan files reported',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      mkdirSync(path.join(mediaDir, 'tasks'), { recursive: true });
      // A name the serving route WOULD hand out, with no row behind it: the
      // severe direction. The id is far above anything this suite creates, so
      // it cannot collide with a real attachment from another worker.
      writeFileSync(orphanPath(ORPHAN_SERVED), 'not-really-a-jpeg');
      // And a name nothing here writes at all, for the third section.
      writeFileSync(orphanPath(ORPHAN_UNRECOGNISED), 'partial');

      await gotoSettled(page, '/admin/media/tasks');
    },
    present: [
      '#attachment-orphans-summary',
      '#attachment-orphans-files li',
      '#attachment-orphans-unrecognised li',
    ],
    cleanup: () => {
      // The two planted files ONLY, never the directory: other workers upload
      // real attachments into it, and this suite shares one server.
      rmSync(orphanPath(ORPHAN_SERVED), { force: true });
      rmSync(orphanPath(ORPHAN_UNRECOGNISED), { force: true });
    },
  },
  {
    // The overview's three image worklists, each on its own page and every
    // one of them POPULATED. The route scans in admin.spec.ts see whatever
    // the run happens to have left, and the unlisted list in particular is
    // usually its empty-state sentence there — so its rows, and the
    // thumbnails and View links of the other two, would otherwise go
    // unscanned in exactly the way this file's header describes.
    //
    // Missing and unused are populated by global-setup.ts for the whole run (an
    // unpublished alumni entry whose photo key nothing provides, and
    // fixture.svg, which nothing refers to), so only the unlisted file is
    // planted: an image-list entry planted by hand would mean editing the
    // manifest under a running server, whose writer refuses its next save as
    // "changed on disk" — a failure in another worker's upload test, not here.
    name: '/admin/worklists/missing with its rows',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/worklists/missing');
    },
    present: [
      '#dashboard-missing > ul > li',
      // A use's View link, with the label after "View" in its name.
      '#dashboard-missing > ul > li a[href$="admin/media/people"]',
      // Its own tile, marked as the page open below the tiles.
      '#tile-missing[aria-current="page"]',
    ],
  },
  {
    name: '/admin/worklists/unlisted with its rows',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      mkdirSync(path.join(mediaDir, 'img'), { recursive: true });
      writeFileSync(unlistedImagePath(), 'not-really-a-png');
      await gotoSettled(page, '/admin/worklists/unlisted');
    },
    present: [
      `#dashboard-unlisted > ul > li:has-text("img/${UNLISTED_IMAGE}")`,
      // The planted file's bytes are no image, so its row carries the text
      // badge; global-setup.ts's unlisted PNG carries a preview thumbnail.
      `#dashboard-unlisted > ul > li:has-text("img/${UNLISTED_IMAGE}") .worklist-badge`,
      '#dashboard-unlisted > ul > li img.worklist-thumb[alt=""]',
      '#tile-unlisted[aria-current="page"]',
    ],
    cleanup: () => {
      rmSync(unlistedImagePath(), { force: true });
    },
  },
  {
    name: '/admin/worklists/unused with its rows',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/worklists/unused');
    },
    present: [
      // The decorative thumbnail: alt="" with the key and file name beside it.
      '#dashboard-unused > ul > li img.worklist-thumb[alt=""]',
      '#tile-unused[aria-current="page"]',
    ],
  },
  {
    // The new list (layout overhaul spec §7): each place a NEEDS-INPUT
    // marker is, with an Edit link whose name tells it from the others.
    // The seeded content carries thirty-odd markers.
    name: '/admin/worklists/needs-input with its rows',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/worklists/needs-input');
    },
    present: [
      '#dashboard-needs-input > ul > li',
      '#dashboard-needs-input > ul > li a.button',
      '#tile-needs-input[aria-current="page"]',
    ],
  },
  {
    // Missing descriptions (alt text per use): a place showing an image with
    // no words. The shared server has none of its own (the migration gave every
    // place its image's old words), so one robot, Not on site, is planted per
    // scheme with a listed hero and no place, and removed again.
    name: '/admin/worklists/descriptions with its rows',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      undescribedRobots[scheme] = plantUndescribedRobot(
        `A11y undescribed robot ${scheme}`,
        `a11y-undescribed-robot-${scheme}`,
        'robot.robbie-2014.hero',
      );
      await gotoSettled(page, '/admin/worklists/descriptions');
    },
    present: [
      `#dashboard-descriptions > ul > li:has-text("A11y undescribed robot")`,
      '#dashboard-descriptions > ul > li a.button',
      '#tile-descriptions[aria-current="page"]',
    ],
    cleanup: (scheme) => {
      const id = undescribedRobots[scheme];
      if (id !== undefined) removeRobotRow(id);
      delete undescribedRobots[scheme];
    },
  },
  {
    // The tab bar at a phone's width: one row that scrolls sideways, the
    // page itself not, scrolled to its far end so the Inbox tab is on screen.
    // With an unhandled message, so the Inbox tab carries its badge and the
    // visually-hidden " unhandled" — absolutely positioned spans that, with
    // the row unpositioned, escaped its clipping and widened the whole
    // document (825px for an admin at 390px). The whole document is
    // measured, never a part of it.
    name: 'the admin tab bar at 390px with an unhandled message, scrolled to its end',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      await submitContactMessage(page, {
        name: inboxFixtureName('tab bar', scheme),
        email: 'a11y-tab-bar@example.invalid',
        body: 'Unhandled, so the Inbox tab has its count.',
      });
      await page.setViewportSize({ width: 390, height: 800 });
      await gotoSettled(page, '/admin');
      await expect(page.locator('.admin-nav-inbox .admin-nav-count')).toBeVisible();
      expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(390);
      await page.locator('.admin-nav-inbox a').scrollIntoViewIfNeeded();
      expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(390);
    },
    present: [
      'nav[aria-label="Admin sections"] ul',
      '.admin-nav-inbox a .admin-nav-count',
      '.admin-tiles .admin-tile',
    ],
    undo: async (page, scheme) => deleteContactMessages(page, inboxFixtureName('tab bar', scheme)),
  },
  {
    // The admin bar inside Content: the top row with Content marked as the
    // current section (aria-current="true"), and the second row, Pages to
    // People, each in its own named region, with People the current page.
    // No route outside Content draws the second row.
    name: 'the admin bar inside Content',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media/people');
      await expect(page.locator('#admin-tab-content')).toHaveAttribute('aria-current', 'true');
    },
    present: [
      '#admin-nav-top[role="region"] #admin-tab-content.is-active',
      '#admin-nav-content[role="region"] #admin-tab-people[aria-current="page"]',
      '#admin-nav-content #admin-tab-pages',
    ],
  },
  {
    // The review popup for an unlisted image file, open (admin/media_review.cpp).
    // A native <dialog> shown modally by dialog.js, so no route scan has ever
    // seen it: it is display:none until a Review button is pressed.
    name: '/admin/worklists/unlisted with the review popup open on an unlisted image',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      plantReviewFile('open', scheme);
      await openUnlistedReview(page, reviewFile('open', scheme));
    },
    present: [
      REVIEW_DIALOG,
      '#review-dialog-title',
      '#review-dialog-close',
      'dialog[open] img.review-picture[alt=""]',
      'dialog[open] dl.review-facts',
      '#review-delete',
      '#review-adopt',
    ],
    cleanup: (scheme) => removeReviewFile('open', scheme),
  },
  {
    // The same popup on a file the upload rules refuse: Delete only, and the
    // sentence saying why. global-setup.ts's .DS_Store is that file.
    name: 'a worklist page with the review popup open on a file that can only be deleted',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await openUnlistedReview(page, 'img/.DS_Store');
    },
    present: [REVIEW_DIALOG, '#review-only-delete', '#review-delete'],
  },
  {
    // The question is a popup of its own (the dashboard's ui::confirm_popup)
    // over the review, which stays open underneath: two dialogs at once.
    name: 'a worklist page with the review popup asking to confirm a delete',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      plantReviewFile('delete', scheme);
      await openUnlistedReview(page, reviewFile('delete', scheme));
      await clickSettled(page, '#review-delete');
      await expect(page.locator('dialog[open]')).toHaveCount(2);
    },
    present: [
      REVIEW_DIALOG,
      REVIEW_CONFIRM,
      `${REVIEW_CONFIRM} .confirm-explanation`,
      '#review-confirm-safe',
      '#review-confirm-action',
    ],
    cleanup: (scheme) => removeReviewFile('delete', scheme),
  },
  {
    name: 'a worklist page with the review popup showing the Add to image list form',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      plantReviewFile('form', scheme);
      await openUnlistedReview(page, reviewFile('form', scheme));
      await clickSettled(page, '#review-adopt');
    },
    present: [
      REVIEW_DIALOG,
      'label[for="review-adopt-key-select"]',
      '#review-adopt-key-select[aria-describedby="review-adopt-key-select-error"]',
      '#review-adopt-continue',
    ],
    cleanup: (scheme) => removeReviewFile('form', scheme),
  },
  {
    // "Another key…" chosen: the text field the chooser reveals
    // (admin/key_chooser.cpp) exists only after that choice.
    name: 'a worklist page with the review popup showing the key chooser with Another key revealed',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      plantReviewFile('chooser', scheme);
      await openUnlistedReview(page, reviewFile('chooser', scheme));
      await clickSettled(page, '#review-adopt');
      await setForm(page, [['#review-adopt-key-select', { option: 'Another key…' }]]);
    },
    present: [
      REVIEW_DIALOG,
      '#review-adopt-key-select',
      '[id$="-key-other"]',
      'label[for="review-adopt-key-other"]',
    ],
    cleanup: (scheme) => removeReviewFile('chooser', scheme),
  },
  {
    // The adopt confirmation, then confirmed under a key the image list
    // already has (global-setup.ts's fixture.svg): refused BEFORE anything is
    // written, so the refusal is reached without changing the manifest.
    name: 'a worklist page with the review popup asking to confirm an adoption',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      plantReviewFile('adopt', scheme);
      await openUnlistedReview(page, reviewFile('adopt', scheme));
      await clickSettled(page, '#review-adopt');
      await setForm(page, [['#review-adopt-key-select', { option: 'Another key…' }]]);
      await submitForm(
        page,
        [
          ['#review-adopt-key-other', 'fixture.svg'],
        ],
        '#review-adopt-continue',
      );
    },
    present: [REVIEW_DIALOG, REVIEW_CONFIRM, '#review-confirm-safe', '#review-confirm-action'],
    cleanup: (scheme) => removeReviewFile('adopt', scheme),
  },
  {
    name: 'a worklist page with a refusal inside the review popup',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      plantReviewFile('refusal', scheme);
      await openUnlistedReview(page, reviewFile('refusal', scheme));
      await clickSettled(page, '#review-adopt');
      await setForm(page, [['#review-adopt-key-select', { option: 'Another key…' }]]);
      await submitForm(
        page,
        [
          ['#review-adopt-key-other', 'fixture.svg'],
        ],
        '#review-adopt-continue',
      );
      await clickSettled(page, '#review-confirm-action');
      await expect(page.locator('#review-summary')).toContainText('already has an image called "fixture.svg"');
    },
    present: [REVIEW_DIALOG, '#review-summary', '#review-adopt-key-select', '#review-adopt-key-other'],
    cleanup: (scheme) => removeReviewFile('refusal', scheme),
  },
  {
    // The review popup opened on a file deleted after the dashboard drew its
    // row: it opens onto the refusal with no actions at all, which is a
    // state no click inside the popup reaches.
    name: 'a worklist page with the review popup opened on a file that is already gone',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      plantReviewFile('gone', scheme);
      const file = reviewFile('gone', scheme);
      await gotoSettled(page, '/admin/worklists/unlisted');
      const row = page.locator('#dashboard-unlisted > ul > li').filter({ hasText: file });
      await expect(row).toBeVisible();
      removeReviewFile('gone', scheme);
      await clickSettled(page, row.getByRole('button', { name: /^Review/ }));
      await expect(page.locator('#review-summary')).toContainText('no longer there');
    },
    present: [REVIEW_DIALOG, '#review-summary', '#review-dialog-close'],
    cleanup: (scheme) => removeReviewFile('gone', scheme),
  },
  {
    // The unused-image popup and its Remove confirmation, on fixture.svg,
    // which nothing uses. Never confirmed: the scan is of the question.
    name: 'a worklist page with the unused-image review asking to confirm a removal',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/worklists/unused');
      const row = page.locator('#dashboard-unused > ul > li').filter({ hasText: 'fixture.svg' });
      await clickSettled(page, row.getByRole('button', { name: /^Review/ }));
      await expect(page.locator('dialog#review-dialog[open]')).toBeVisible();
      await clickSettled(page, '#review-remove');
    },
    present: [REVIEW_DIALOG, 'dialog[open] dl.review-facts', REVIEW_CONFIRM, '#review-confirm-safe', '#review-confirm-action'],
  },
  {
    // Below 48rem the dialog IS the screen (_dialog.scss): a layout no other
    // state draws, with the heading and Close button squeezed to 320px.
    name: 'a worklist page with the review popup open at 320px, filling the viewport',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      await page.setViewportSize({ width: 320, height: 640 });
      plantReviewFile('narrow', scheme);
      await openUnlistedReview(page, reviewFile('narrow', scheme));
      const box = await page.locator('dialog#review-dialog').boundingBox();
      expect(box).not.toBeNull();
      expect(box!.x).toBe(0);
      expect(box!.y).toBe(0);
      expect(box!.width).toBe(320);
      expect(box!.height).toBe(640);
    },
    present: [REVIEW_DIALOG, '#review-dialog-close', '#review-adopt'],
    cleanup: (scheme) => removeReviewFile('narrow', scheme),
  },
  {
    // The picker on its Choose tab with a tile picked, so the Use button is
    // on screen too: a tablist, two tabs, a tabpanel, a search box and a
    // grid of toggle buttons, none of which exists until Choose image… is
    // pressed.
    name: 'a robot editor with the image picker open on Choose, a tile picked',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await openRobotPicker(page);
      await clickSettled(page, page.locator('.picker-grid > li > button', { hasText: 'fixture.svg' }));
      await expect(page.locator('#picker-use')).toHaveText('Use fixture.svg');
    },
    present: [
      PICKER_DIALOG,
      '[role="tablist"][aria-label]',
      '#picker-tab-choose[role="tab"][aria-selected="true"][aria-controls="picker-panel-choose"]',
      '#picker-tab-add[role="tab"][aria-selected="false"][tabindex="-1"]',
      '#picker-panel-choose[role="tabpanel"][aria-labelledby="picker-tab-choose"]',
      'label[for="picker-search"]',
      '.picker-grid > li > button[aria-pressed="true"] img[alt]',
      '.picker-grid > li > button[aria-pressed="false"]',
      '#picker-use',
    ],
  },
  {
    // The Add tab, reached by the arrow key rather than a click, so the scan
    // is of the panel the tab pattern's keyboard path shows.
    name: 'a robot editor with the image picker on its Add tab',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await openRobotPicker(page);
      await page.locator('#picker-tab-choose').focus();
      await page.keyboard.press('ArrowRight');
      await expect(page.locator('#picker-tab-add')).toBeFocused();
      await expect(page.locator('#picker-tab-add')).toHaveAttribute('aria-selected', 'true');
      await waitForDomQuiet(page);
    },
    present: [
      PICKER_DIALOG,
      '#picker-panel-add[role="tabpanel"]',
      'label[for="picker-upload-key"]',
      '#picker-upload-submit',
    ],
  },
  {
    // A file chosen in an upload form (admin/upload_form.cpp): the preview
    // the browser draws from the local file, which only a choice makes.
    name: 'upload form with a preview',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media');
      await clickSettled(page, '#media-add');
      await expect(page.locator('dialog#media-add-dialog[open]')).toBeVisible();
      await page.locator('#upload-file-group input[type="file"]').setInputFiles({
        name: 'preview.png',
        mimeType: 'image/png',
        buffer: Buffer.from(
          'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==',
          'base64',
        ),
      });
      await expect(page.locator('#upload-preview img')).toBeVisible();
    },
    present: ['[id$="-preview"] img', '#upload-preview .upload-preview-name', '#upload-submit'],
  },
  {
    // The same preview when the browser cannot decode the chosen file: the
    // sentence replaces the picture.
    name: 'upload form with a preview that fell back to its sentence',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media');
      await clickSettled(page, '#media-add');
      await expect(page.locator('dialog#media-add-dialog[open]')).toBeVisible();
      await page.locator('#upload-file-group input[type="file"]').setInputFiles({
        name: 'not-an-image.png',
        mimeType: 'image/png',
        buffer: Buffer.from('plain text'),
      });
      await expect(page.locator('#upload-preview .upload-preview-fallback')).toBeVisible();
    },
    present: ['#upload-preview[role="status"] .upload-preview-fallback', '#upload-submit'],
  },
  {
    // Photos chosen on /admin/photos (admin/photo_tray_view.cpp): one preview
    // per file, drawn by the browser, with nothing uploaded yet.
    name: '/admin/photos with two chosen photos previewed',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      const png = Buffer.from(
        'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==',
        'base64',
      );
      await gotoSettled(page, '/admin/photos');
      await page.locator('#photo-tray-file-group input[type="file"]').setInputFiles([
        { name: 'first.png', mimeType: 'image/png', buffer: png },
        { name: 'second.png', mimeType: 'image/png', buffer: png },
      ]);
      await expect(page.locator('#photo-tray-preview .upload-preview-item img')).toHaveCount(2);
    },
    present: [
      '#photo-tray-preview[role="status"] .upload-preview-item:nth-child(2) img',
      '#photo-tray-preview .upload-preview-name',
      '#photo-tray-submit',
    ],
  },
  {
    // /admin/media's library (admin/media_library_view.cpp) searched for
    // nothing it holds: no tiles, and the polite "No images match." in their
    // place, which only typing makes.
    name: '/admin/media, a search that matches nothing',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#media-search').fill('zzz-no-such-image-anywhere');
      await expect(page.locator('#media-empty')).toHaveText('No images match.');
    },
    present: ['#media-empty[role="status"]', 'label[for="media-search"]', '#media-chip-all[aria-current="true"]'],
  },
  {
    // An image's popup, opened from its tile: the picture, its facts, Used
    // in, Replace file… and Delete…, built only by the press.
    name: '/admin/media, an image open in its popup',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      // global-setup's fixture.svg, which no spec deletes or replaces: the
      // newest tile is another spec's upload, deleted at any moment on the
      // shared server, and a press on it finds the image gone.
      await gotoSettled(page, '/admin/media/find/fixture.svg');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, page.locator('#media-grid > li > button', { hasText: 'fixture.svg' }));
      await expect(page.locator('dialog#media-image-dialog[open]')).toBeVisible();
    },
    present: [
      'dialog#media-image-dialog[open] .media-image-facts',
      'dialog#media-image-dialog[open] #media-image-key',
      'dialog#media-image-dialog[open] #media-replace-open',
      'dialog#media-image-dialog[open] [id^="asset-delete-"]',
    ],
  },
  {
    // The same popup's Replace file…: the upload form under it, its key
    // given and read-only.
    name: '/admin/media, an image popup with Replace file open',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      // global-setup's fixture.svg, which no spec deletes or replaces: the
      // newest tile is another spec's upload, deleted at any moment on the
      // shared server, and a press on it finds the image gone.
      await gotoSettled(page, '/admin/media/find/fixture.svg');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, page.locator('#media-grid > li > button', { hasText: 'fixture.svg' }));
      await expect(page.locator('dialog#media-image-dialog[open]')).toBeVisible();
      await clickSettled(page, '#media-replace-open');
      await expect(page.locator('#media-replace')).toBeVisible();
    },
    present: ['#media-replace-open[aria-expanded="true"]', '#media-replace #replace-key', '#media-replace #replace-submit'],
  },
  {
    // An image's Delete… asks first, in the screen's ui::confirm_popup,
    // stacked over the image's popup. Cancel is all the scan presses.
    name: '/admin/media, an image asking to confirm its deletion',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      // global-setup's fixture.svg, which no spec deletes or replaces: the
      // newest tile is another spec's upload, deleted at any moment on the
      // shared server, and a press on it finds the image gone.
      await gotoSettled(page, '/admin/media/find/fixture.svg');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, page.locator('#media-grid > li > button', { hasText: 'fixture.svg' }));
      await expect(page.locator('dialog#media-image-dialog[open]')).toBeVisible();
      await clickSettled(page, page.locator('dialog#media-image-dialog [id^="asset-delete-"]'));
      await expect(page.locator('dialog#media-confirm[open]')).toBeVisible();
    },
    present: [
      'dialog#media-confirm[open][aria-labelledby="media-confirm-title"]',
      'dialog#media-confirm[open] .confirm-explanation',
      'dialog#media-confirm[open] [id^="asset-delete-confirm-"][id$="-safe"]',
      'dialog#media-confirm[open] [id^="asset-delete-confirm-"][id$="-action"]',
    ],
  },
  {
    // Without JavaScript a tile is a link to the image's own page
    // (/admin/media/image/<key>): the same facts and Used in.
    name: "/admin/media without JavaScript, an image's own page",
    session: 'coach',
    lane: 'media',
    scripted: false,
    reach: async (page) => {
      await gotoSettled(page, '/admin/media');
      await clickSettled(page, page.locator('#media-grid > li > a').first());
      await expect(page).toHaveURL(/\/admin\/media\/image\//);
    },
    present: ['.media-image-facts', '#media-image-key', '#media-back', '#media-replace-nojs', '[id^="asset-delete-"]'],
  },
  {
    // Its Delete… without JavaScript: the question in place of the button
    // (ui::add_inline_confirmation), with the same ids. Never answered, so
    // nothing is deleted.
    name: "/admin/media without JavaScript, an image's page asking in place",
    session: 'coach',
    lane: 'media',
    scripted: false,
    posted: true,
    reach: async (page) => {
      await gotoSettled(page, '/admin/media');
      await clickSettled(page, page.locator('#media-grid > li > a').first());
      await expect(page).toHaveURL(/\/admin\/media\/image\//);
      await clickSettled(page, page.getByRole('button', { name: 'Delete…' }).first());
      await expect(page.locator('[id^="asset-delete-confirm-"][id$="-question"]')).toBeVisible();
    },
    present: [
      '.inline-confirmation[role="group"][aria-labelledby^="asset-delete-confirm-"]',
      '[id^="asset-delete-confirm-"][id$="-question"]',
      '.inline-confirmation .confirm-explanation',
      '[id^="asset-delete-confirm-"][id$="-safe"]',
      '[id^="asset-delete-confirm-"][id$="-action"]',
    ],
  },
  {
    // The Choose tab's second group, "Files not in the image list yet"
    // (admin/image_picker.cpp): built only when an unlisted file sniffs as an
    // image, so a real PNG is planted for this scheme's run and removed again.
    name: 'a robot editor with the image picker showing its unlisted group',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      plantReviewFile('picker-group', scheme);
      await openRobotPicker(page);
      await expect(
        page.locator('#picker-unlisted .picker-grid > li > button', { hasText: reviewFile('picker-group', scheme) }),
      ).toBeVisible();
    },
    present: [
      PICKER_DIALOG,
      '#picker-unlisted[role="group"][aria-labelledby="picker-unlisted-heading"]',
      '#picker-unlisted-heading',
      '#picker-unlisted-help',
      '#picker-unlisted .picker-grid > li > button[aria-pressed="false"] img.picker-thumb[alt=""]',
    ],
    cleanup: (scheme) => removeReviewFile('picker-group', scheme),
  },
  {
    // Picking an unlisted file: the adopt form in place of the panels. Never
    // submitted, so nothing is adopted and the planted file is removed again.
    name: 'a robot editor with the image picker showing the adopt form',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      plantReviewFile('picker-adopt', scheme);
      await openRobotPicker(page);
      await clickSettled(
        page,
        page.locator('#picker-unlisted .picker-grid > li > button', { hasText: reviewFile('picker-adopt', scheme) }),
      );
      await expect(page.locator('#picker-adopt')).toBeVisible();
    },
    present: [
      PICKER_DIALOG,
      '#picker-adopt-heading',
      '#picker-adopt img.review-picture[alt=""]',
      'label[for="picker-adopt-key-select"]',
      '#picker-adopt-submit',
      '#picker-adopt-back',
    ],
    cleanup: (scheme) => removeReviewFile('picker-adopt', scheme),
  },
  {
    // The same form submitted with no key: the field's error under it,
    // aria-invalid on it, and the refusal in the picker's summary.
    // "Another key…" with its field emptied, so the revealed New key field is
    // what carries the key's error. Refused, so nothing is adopted.
    name: 'a robot editor with the image picker\'s adopt form showing field errors',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      plantReviewFile('picker-adopt-errors', scheme);
      await openRobotPicker(page);
      await clickSettled(
        page,
        page.locator('#picker-unlisted .picker-grid > li > button', { hasText: reviewFile('picker-adopt-errors', scheme) }),
      );
      await expect(page.locator('#picker-adopt')).toBeVisible();
      await setForm(page, [['#picker-adopt-key-select', { option: 'Another key…' }]]);
      await expect(page.locator('#picker-adopt-key-other')).toBeVisible();
      await submitForm(page, [['#picker-adopt-key-other', '']], '#picker-adopt-submit');
      await expect(page.locator('#picker-summary')).toContainText('Choose a key');
    },
    present: [
      PICKER_DIALOG,
      '#picker-summary',
      'label[for="picker-adopt-key-other"]',
      '#picker-adopt-key-other[aria-invalid="true"]',
      '#picker-adopt-key-other-error',
    ],
    cleanup: (scheme) => removeReviewFile('picker-adopt-errors', scheme),
  },
  {
    // Under a saved gallery section's Album field: the album's photos as a
    // grid of numbered tiles, each a button opening the photo popup, and Add
    // image to this album. Rendered only for a section saved as a gallery.
    name: 'gallery photo list',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await openAlbumSection(page);
    },
    present: [
      '[id$="-album-photos"][data-album-editor] ul.album-grid > li > button[data-album-key][aria-label*=", photo 1 of "]',
      '[id$="-album-photos"] ul.album-grid > li > button .album-tile-number',
      '[id$="-album-add"][aria-haspopup="dialog"]',
    ],
  },
  {
    // A tile pressed: the photo popup, its picture, the position block (the
    // strip, the sentence, First / Move earlier / Move later / Last), the
    // caption and the place's words, Remove from album and Done. The album
    // here holds one photo, so the moves are disabled (the moves' own states
    // are unit-tested). Nothing typed, so no copy.
    name: 'gallery photo popup with its position block',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await discardUnsavedCopy(page, 'media');
      await openPageEditorScripted(page, 'media');
      const photos = page.locator('[id$="-album-photos"]').first();
      await revealSection(page, photos);
      await clickSettled(page, photos.locator('ul.album-grid > li > button').first());
      await expect(page.locator('dialog#album-photo-dialog[open]')).toBeVisible();
    },
    present: [
      'dialog#album-photo-dialog[open] [role="group"] #album-photo-position',
      '#album-photo-strip .is-current',
      '#album-photo-first',
      '#album-photo-last',
      'label[for="album-photo-caption"]',
      '#album-photo-alt',
      '#album-photo-remove',
      '#album-photo-done',
    ],
  },
  {
    // Remove from album pressed: the question stacked over the photo popup,
    // Keep it first and focused. Never answered, so nothing is removed.
    name: 'gallery photo popup asking to remove the photo',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await discardUnsavedCopy(page, 'media');
      await openPageEditorScripted(page, 'media');
      const photos = page.locator('[id$="-album-photos"]').first();
      await revealSection(page, photos);
      await clickSettled(page, photos.locator('ul.album-grid > li > button').first());
      await expect(page.locator('dialog#album-photo-dialog[open]')).toBeVisible();
      await clickSettled(page, '#album-photo-remove');
      await expect(page.locator('#album-remove-safe')).toBeFocused();
    },
    present: ['dialog#album-photo-dialog[open]', '#album-remove-safe', '#album-remove-action', '#album-remove-explanation'],
  },
  {
    // A live photo removed in the coach's working copy, through the photo
    // popup's Remove from album: it leaves the grid and is listed under it,
    // "1 photo removed, still on the site until published", with Undo.
    name: 'gallery photo list with a photo removed in the working copy',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await discardUnsavedCopy(page, 'media');
      await openPageEditorScripted(page, 'media');
      const photos = page.locator('[id$="-album-photos"]').first();
      await revealSection(page, photos);
      await clickSettled(page, photos.locator('ul.album-grid > li > button').first());
      await expect(page.locator('dialog#album-photo-dialog[open]')).toBeVisible();
      await clickSettled(page, '#album-photo-remove');
      await expect(page.locator('#album-remove-action')).toBeVisible();
      await clickSettled(page, '#album-remove-action');
      await expect(page.locator('dialog#album-photo-dialog[open]')).toHaveCount(0);
      const removed = photos.locator('[id$="-album-removed"]');
      await expect(removed).toContainText('1 photo removed, still on the site until published');
      await removed.locator('summary').click();
      await expect(removed.locator('button[id*="-album-undo-"]')).toBeVisible();
    },
    present: ['[id$="-album-removed"] details[open] button[id*="-album-undo-"][aria-label^="Undo removing "]'],
    undo: async (page) => {
      await discardUnsavedCopy(page, 'media');
    },
  },
  {
    // Without JavaScript a gallery section's album gets a plain form under
    // its list in place of Add image to this album: a key, alt text as used
    // here, credit and caption. Never submitted, so the page has no draft.
    name: 'gallery album form without JavaScript',
    session: 'coach',
    lane: 'media',
    scripted: false,
    reach: async (page) => {
      await gotoSettled(page, '/admin/pages/media');
      await revealSection(page, '[id$="-album-new"]');
      await expect(page.locator('[id$="-album-new"]').first()).toBeVisible();
    },
    present: [
      '[id$="-album-new"] h5',
      'label[for$="-album-new-key"]',
      'label[for$="-album-new-alt"]',
      'label[for$="-album-new-credit"]',
      'label[for$="-album-new-caption"]',
      '[id$="-album-new-submit"]',
    ],
  },
  {
    // Without JavaScript a tile is a link to the photo's own page
    // (/admin/pages/<slug>/album/<section>/<n>): the picture, the position
    // block with its moves, the caption and the place's words with Save,
    // Remove from album and Back to the editor. Nothing pressed.
    name: 'gallery photo page without JavaScript',
    session: 'coach',
    lane: 'media',
    scripted: false,
    reach: async (page) => {
      await gotoSettled(page, '/admin/pages/media');
      const tile = page.locator('[id$="-album-photos"] ul.album-grid > li > a.album-tile').first();
      await revealSection(page, tile);
      await expect(tile).toBeVisible();
      await gotoSettled(page, (await tile.getAttribute('href')) ?? '');
      await expect(page.locator('#album-photo-page')).toBeVisible();
    },
    present: [
      '#album-photo-page h3#album-photo-heading',
      '#album-photo-position',
      '#album-photo-first',
      'label[for="album-photo-caption"]',
      '#album-photo-alt',
      '#album-photo-save',
      '#album-photo-remove',
      '#album-photo-back',
    ],
  },
  {
    // The photo page's Remove from album pressed without JavaScript: the
    // question in place, Keep it first. Never answered, so nothing is removed.
    name: 'gallery photo page asking to remove the photo, without JavaScript',
    session: 'coach',
    lane: 'media',
    scripted: false,
    posted: true,
    reach: async (page) => {
      await gotoSettled(page, '/admin/pages/media');
      const tile = page.locator('[id$="-album-photos"] ul.album-grid > li > a.album-tile').first();
      await revealSection(page, tile);
      await expect(tile).toBeVisible();
      await gotoSettled(page, (await tile.getAttribute('href')) ?? '');
      await clickSettled(page, '#album-photo-remove');
      await expect(page.locator('#album-remove-safe')).toBeVisible();
    },
    present: ['#album-remove-question', '#album-remove-safe', '#album-remove-action'],
  },
  {
    // The picker's placement step for an album, after Use: the picture, alt
    // text as used here, credit, Caption and Use this image. Never confirmed,
    // so the page has no draft.
    name: 'add-to-album step',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      const section = await openAlbumSection(page);
      await clickSettled(page, section.locator('[id$="-album-add"]'));
      const dialog = page.locator('dialog#picker-dialog[open]');
      await expect(dialog).toBeVisible();
      await clickSettled(page, dialog.locator('.picker-grid > li > button', { hasText: 'fixture.svg' }));
      await clickSettled(page, dialog.getByRole('button', { name: 'Use fixture.svg' }));
      await expect(page.locator('#placement-done')).toBeVisible();
    },
    present: [
      PICKER_DIALOG,
      '#picker-review',
      '#placement-picture[alt]',
      'label[for="placement-alt"]',
      'label[for="placement-caption"]',
      '#placement-caption',
      '#placement-back',
      '#placement-done',
    ],
  },
  {
    // The same finish step reached by adopting an unlisted file from the
    // album's picker: the lead line saying the image is in the list now,
    // which only an upload or an adopt draws. Never confirmed, so the album
    // is unchanged; the adopted image is removed again through the
    // dashboard, which takes its file with it.
    name: 'add-to-album step after an adopt',
    session: 'coach',
    lane: 'media',
    reach: async (page, scheme) => {
      plantReviewFile('album-adopt', scheme);
      const section = await openAlbumSection(page);
      await clickSettled(page, section.locator('[id$="-album-add"]'));
      const dialog = page.locator('dialog#picker-dialog[open]');
      await expect(dialog).toBeVisible();
      await clickSettled(
        page,
        dialog.locator('#picker-unlisted .picker-grid > li > button', { hasText: reviewFile('album-adopt', scheme) }),
      );
      await expect(page.locator('#picker-adopt')).toBeVisible();
      await clickSettled(page, '#picker-adopt-submit');
      await expect(page.locator('#placement-lead')).toContainText('is now in the image list');
    },
    present: [
      PICKER_DIALOG,
      '#picker-review',
      '#placement-lead',
      '#placement-picture[alt]',
      'label[for="placement-caption"]',
      '#placement-done',
    ],
    // The key the adopt form suggested from the file's name.
    undo: async (page, scheme) => {
      await removeUnusedImage(page, `a11y-review-album-adopt-${scheme}`);
    },
    cleanup: (scheme) => removeReviewFile('album-adopt', scheme),
  },
  {
    // A missing row's Add image (dashboard_view.cpp): the picker with no
    // tabs at all, opened on Add with the missing key already in its field.
    // global-setup.ts's unpublished alumni photo is that row; it is never
    // uploaded here, so the row stays for every other state.
    name: 'a worklist page with Add image open on a missing key',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/worklists/missing');
      const row = page.locator('#dashboard-missing > ul > li').filter({ hasText: 'fixture.alumni.missing-photo' });
      await clickSettled(page, row.getByRole('button', { name: /^Add image/ }));
      await expect(page.locator('dialog#review-dialog[open]')).toBeVisible();
      await expect(page.locator('#picker-upload-key')).toHaveValue('fixture.alumni.missing-photo');
    },
    present: [
      'dialog#review-dialog[open][aria-labelledby="review-dialog-title"]',
      '#picker-panel-add',
      'label[for="picker-upload-key"]',
      '#picker-upload-submit',
    ],
  },
  {
    // The close question (widgets/modal_dialog.hpp): typed work in a popup,
    // then Escape. Its own <dialog>, nested in the popup and opened over it
    // by script, with focus on Keep editing. Never discarded here, so
    // nothing changes.
    name: 'popup discard confirmation',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/worklists/missing');
      const row = page.locator('#dashboard-missing > ul > li').filter({ hasText: 'fixture.alumni.missing-photo' });
      await clickSettled(page, row.getByRole('button', { name: /^Add image/ }));
      await expect(page.locator('dialog#review-dialog[open]')).toBeVisible();
      await waitForDomQuiet(page);
      await page.locator('#picker-upload-key').fill('typed.and.not.yet.uploaded');
      await page.keyboard.press('Escape');
      await expect(page.locator('#review-dialog-keep')).toBeFocused();
    },
    present: [
      'dialog#review-dialog[open][aria-labelledby="review-dialog-title"]',
      'dialog#review-dialog[open] > dialog#review-dialog-confirm[open][aria-labelledby="review-dialog-confirm-q"]',
      'h2#review-dialog-confirm-q',
      '#review-dialog-keep',
      '#review-dialog-discard',
    ],
  },
  {
    // The same row's Choose tab, an image picked and Use pressed: the
    // re-point question (dashboard_view.cpp), a popup over the picker with
    // every place it changes. Never confirmed here, so the row stays.
    name: 'a worklist page with the re-point summary for a missing key',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await gotoSettled(page, '/admin/worklists/missing');
      const row = page.locator('#dashboard-missing > ul > li').filter({ hasText: 'fixture.alumni.missing-photo' });
      await clickSettled(page, row.getByRole('button', { name: /^Add image/ }));
      const dialog = page.locator('dialog#review-dialog[open]');
      await expect(dialog).toBeVisible();
      await clickSettled(page, '#picker-tab-choose');
      await page.locator('#picker-search').fill('fixture.svg');
      await waitForDomQuiet(page);
      await clickSettled(page, dialog.locator('.picker-grid > li > button', { hasText: 'fixture.svg' }));
      await clickSettled(page, dialog.getByRole('button', { name: 'Use fixture.svg' }));
      await expect(page.locator('dialog#repoint-confirmation[open]')).toBeVisible();
      await expect(page.locator('dialog[open]')).toHaveCount(2);
      await waitForDomQuiet(page);
    },
    present: [
      'dialog#review-dialog[open][aria-labelledby="review-dialog-title"]',
      'dialog#repoint-confirmation[open][aria-labelledby="repoint-confirmation-title"]',
      'dialog#repoint-confirmation[open] .confirm-explanation',
      '#repoint-uses li',
      '#repoint-confirm-safe',
      '#repoint-confirm-action',
    ],
  },
  {
    // A search that matches nothing: the grid empties and a sentence in a
    // polite live region says so.
    name: 'the image picker with a search that matches nothing',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await openRobotPicker(page);
      await page.locator('#picker-search').fill('no-image-is-called-this');
      await expect(page.locator('#picker-matches')).toContainText('No image');
      await waitForDomQuiet(page);
    },
    present: [PICKER_DIALOG, '#picker-search', '#picker-matches[role="status"][aria-live="polite"]'],
  },
  {
    // Below 48rem the dialog fills the viewport, and the grid and the tabs
    // reflow into 320px.
    name: 'the image picker open at 320px, filling the viewport',
    session: 'coach',
    lane: 'media',
    reach: async (page) => {
      await page.setViewportSize({ width: 320, height: 640 });
      await openRobotPicker(page);
      const box = await page.locator('dialog#picker-dialog').boundingBox();
      expect(box).not.toBeNull();
      expect(box!.x).toBe(0);
      expect(box!.width).toBe(320);
      // Nothing inside it runs wider than the screen.
      const overflow = await page
        .locator('dialog#picker-dialog')
        .evaluate((el) => el.scrollWidth - el.clientWidth);
      expect(overflow).toBeLessThanOrEqual(0);
    },
    present: [PICKER_DIALOG, '#picker-tab-choose', '#picker-tab-add', '.picker-grid > li > button'],
  },
  {
    // A coach card's "Email <name>" link keyboard-focused: its ring is drawn
    // on the card's surface, which the route sweep of /frc, scanning with
    // nothing focused, never shows axe.
    name: '/frc with a staff email link focused',
    session: 'signed out',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/frc');
      await page.locator('.staff-email').first().focus();
      // focus() from script is not always :focus-visible; a key press makes it so.
      await page.keyboard.press('Shift');
    },
    present: ['.staff-email:focus-visible'],
  },
  {
    // A person whose photo nothing else uses: their popup, opened from their
    // card, with the Position block (the photo's boxes are in the Save and
    // Delete questions now, below). Rendered only after a card is pressed, so
    // the route sweep of /admin/media/people never had it. global-setup.ts's
    // Fixture Assistant has a photo for the whole run; nothing is written.
    name: 'person popup with its position',
    session: 'coach',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await openPerson(page, 'staff', STAFF_WITH_PHOTO);
    },
    present: [
      'dialog#person-dialog[open] #person-position',
      'dialog#person-dialog[open] [role="group"][aria-labelledby="person-position"]',
    ],
  },
  {
    // "+ Add coach" opens its popup: the Add form's fields and buttons.
    // Nothing is written.
    name: 'person Add popup, open',
    session: 'coach',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media/people');
      await clickSettled(page, '#staff-add');
      await expect(page.locator('dialog#staff-add-dialog[open]')).toBeVisible();
      await expect(page.locator('#staff-add-name')).toBeFocused();
    },
    present: ['dialog#staff-add-dialog[open] #staff-add-name', 'dialog#staff-add-dialog[open] #staff-add-save'],
  },
  {
    // "+ Add alumnus" opens its popup: the year and note fields as well.
    // Nothing is written.
    name: 'person Add popup for an alumnus, open',
    session: 'coach',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media/people');
      await clickSettled(page, '#alumni-add');
      await expect(page.locator('dialog#alumni-add-dialog[open]')).toBeVisible();
      await expect(page.locator('#alumni-add-name')).toBeFocused();
    },
    present: [
      'dialog#alumni-add-dialog[open] #alumni-add-name',
      'dialog#alumni-add-dialog[open] #alumni-add-year',
      'dialog#alumni-add-dialog[open] #alumni-add-save',
    ],
  },
  {
    // The popup refusing: a year that is not one, marked on its field and
    // said in the popup's summary. Nothing is written.
    name: 'person Add popup showing a refusal',
    session: 'coach',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media/people');
      await clickSettled(page, '#alumni-add');
      await expect(page.locator('#alumni-add-name')).toBeFocused();
      await page.locator('#alumni-add-name').fill('A11y Refused Alumnus');
      await page.locator('#alumni-add-year').fill('twenty');
      await clickSettled(page, '#alumni-add-save');
      await expect(page.locator('#alumni-add-summary')).toHaveText(
        'Enter the graduation year as a number, like 2024.',
      );
    },
    present: [
      'dialog#alumni-add-dialog[open] #alumni-add-summary',
      'dialog#alumni-add-dialog[open] #alumni-add-year-error',
    ],
  },
  {
    // The Add page without JavaScript after a refused post: the screen's
    // summary and the Name field's error. Nothing is written.
    name: '/admin/media/people/staff/new without JavaScript, a refused Add',
    session: 'coach',
    lane: 'people',
    scripted: false,
    posted: true,
    reach: async (page) => {
      await gotoSettled(page, '/admin/media/people/staff/new');
      await clickSettled(page, '#staff-add-save');
      await expect(page.locator('#people-editor-summary')).toHaveText('Not added: a name is required.');
    },
    present: ['#people-editor-summary', '#staff-add-name-error', '#staff-add-name'],
  },
  {
    // A person's photo is described in their own popup (alt text per use): Alt
    // text with its hint, Credit and Decorative beside the photo. Fixture
    // Assistant again; nothing is written.
    name: "person popup with its photo's words",
    session: 'coach',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await openPerson(page, 'staff', STAFF_WITH_PHOTO);
      await expect(page.locator('dialog#person-dialog input[id^="staff-photo-"][id$="-alt"]')).toBeVisible();
    },
    present: [
      'dialog#person-dialog[open] label[for^="staff-photo-"][for$="-alt"]',
      'dialog#person-dialog[open] [id^="staff-photo-"][id$="-alt-hint"]',
      'dialog#person-dialog[open] label[for^="staff-photo-"][for$="-credit"]',
      'dialog#person-dialog[open] [id^="staff-photo-"][id$="-placement"] .place-decorative-box input[type="checkbox"]',
    ],
  },
  {
    // A Save that changes the photo asks first (people_editor.cpp's
    // ask_save_photos): "Save <name>'s changes?" over the person's popup, the
    // previous photo named, "Also delete their previous photo" ticked with
    // its backups hint, Cancel then Save. The photo cleared is the change, so
    // no words are asked for. Fixture Assistant again; never answered, so
    // nothing is written.
    name: "person popup, a photo-changing Save asks",
    session: 'coach',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const i = await openPerson(page, 'staff', STAFF_WITH_PHOTO);
      await page.locator(`#staff-asset-${i}`).fill('');
      await page.locator(`#staff-asset-${i}`).blur();
      await clickSettled(page, `#staff-save-${i}`);
      const question = page.locator('dialog#people-confirm[open]');
      await expect(question.getByRole('heading', { name: `Save ${STAFF_WITH_PHOTO}'s changes?` })).toBeVisible();
      await expect(question.getByLabel('Also delete their previous photo')).toBeChecked();
    },
    present: [
      'dialog#people-confirm[open] #person-save-photo-explanation',
      'dialog#people-confirm[open] input[type="checkbox"]#person-save-photo-previous',
      'dialog#people-confirm[open] label[for="person-save-photo-previous"]',
      'dialog#people-confirm[open] #person-save-photo-previous-hint',
      'dialog#people-confirm[open] #person-save-photo-safe',
      'dialog#people-confirm[open] #person-save-photo-action',
    ],
  },
  {
    // The Save question's second box: a photo uploaded into the person's
    // field through its picker in this edit, then replaced (here, cleared),
    // is offered too, "Also delete the photo you replaced before saving
    // (<key>)", ticked. Fixture Assistant again; never answered, so the
    // person is unchanged, and the upload, which nothing uses, is removed
    // again through the dashboard.
    name: 'person popup, a Save asks about a photo replaced before saving',
    session: 'coach',
    lane: 'people',
    reach: async (page, scheme) => {
      const key = `a11y-person-replaced-${scheme}`;
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const i = await openPerson(page, 'staff', STAFF_WITH_PHOTO);
      await clickSettled(page, `#staff-asset-${i}-choose`);
      const picker = page.locator('dialog#picker-dialog[open]');
      await expect(picker).toBeVisible();
      await clickSettled(page, '#picker-tab-add');
      await page.locator('#picker-upload-key').fill(key);
      await picker.locator('input[type="file"]').setInputFiles({
        name: `${key}.png`,
        mimeType: 'image/png',
        buffer: REVIEW_PNG,
      });
      await clickSettled(page, '#picker-upload-submit');
      await expect(page.locator(`#staff-asset-${i}`)).toHaveValue(key, { timeout: 20_000 });
      await page.locator(`#staff-asset-${i}`).fill('');
      await page.locator(`#staff-asset-${i}`).blur();
      await clickSettled(page, `#staff-save-${i}`);
      const question = page.locator('dialog#people-confirm[open]');
      await expect(question.getByRole('heading', { name: `Save ${STAFF_WITH_PHOTO}'s changes?` })).toBeVisible();
      await expect(
        question.getByLabel(`Also delete the photo you replaced before saving (${key})`),
      ).toBeChecked();
    },
    present: [
      'dialog#people-confirm[open] input[type="checkbox"]#person-save-photo-replaced',
      'dialog#people-confirm[open] label[for="person-save-photo-replaced"]',
      'dialog#people-confirm[open] input[type="checkbox"]#person-save-photo-previous',
      'dialog#people-confirm[open] #person-save-photo-safe',
      'dialog#people-confirm[open] #person-save-photo-action',
    ],
    undo: async (page, scheme) => {
      await removeUnusedImage(page, `a11y-person-replaced-${scheme}`);
    },
  },
  {
    // The same Save question without JavaScript: on the person's own page,
    // in place of the form's buttons, with the same ids. Fixture Assistant
    // again; never answered, so nothing is written.
    name: 'a person page without JavaScript, a photo-changing Save asks in place',
    session: 'coach',
    lane: 'people',
    scripted: false,
    posted: true,
    reach: async (page) => {
      const i = await gotoPersonPage(page, 'staff', STAFF_WITH_PHOTO);
      await page.locator(`#staff-asset-${i}`).fill('');
      await clickSettled(page, `#staff-save-${i}`);
      await expect(page.locator('#person-save-photo-question')).toHaveText(`Save ${STAFF_WITH_PHOTO}'s changes?`);
    },
    present: [
      '[id^="staff-form-"] .inline-confirmation[role="group"][aria-labelledby="person-save-photo-question"]',
      '.inline-confirmation input[type="checkbox"]#person-save-photo-previous',
      '.inline-confirmation label[for="person-save-photo-previous"]',
      '#person-save-photo-previous-hint',
      '#person-save-photo-safe',
      '#person-save-photo-action',
    ],
  },
  {
    // A person's Delete asks first (people_editor.cpp's ask_delete), in the
    // screen's ui::confirm_popup over the person's popup, with "Also delete
    // their photo", ticked, for a photo nothing else uses. Fixture Assistant
    // again; never confirmed, so nothing is written.
    name: '/admin/media/people, deleting a person asks',
    session: 'coach',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await openPerson(page, 'staff', STAFF_WITH_PHOTO);
      const popup = page.locator('dialog#person-dialog');
      await clickSettled(page, popup.getByRole('button', { name: 'Delete', exact: true }));
      const question = page.locator('dialog#people-confirm[open]');
      await expect(question.getByRole('heading', { name: `Delete ${STAFF_WITH_PHOTO}?` })).toBeVisible();
      await expect(question.getByLabel('Also delete their photo')).toBeChecked();
    },
    present: [
      'dialog#people-confirm[open][aria-labelledby="people-confirm-title"]',
      'dialog#people-confirm[open] .confirm-explanation',
      'dialog#people-confirm[open] input[type="checkbox"]#person-delete-photo',
      'dialog#people-confirm[open] label[for="person-delete-photo"]',
      'dialog#people-confirm[open] [id^="staff-delete-confirm-"][id$="-safe"]',
      'dialog#people-confirm[open] [id^="staff-delete-confirm-"][id$="-action"]',
    ],
  },
  {
    // The same Delete without JavaScript: the question on the person's own
    // page, in place of its buttons, with the same ids. Fixture Assistant
    // again; never answered, so nothing is written.
    name: 'a person page without JavaScript, deleting a person asks in place',
    session: 'coach',
    lane: 'people',
    scripted: false,
    posted: true,
    reach: async (page) => {
      await gotoPersonPage(page, 'staff', STAFF_WITH_PHOTO);
      await clickSettled(page, page.getByRole('button', { name: 'Delete', exact: true }));
      await expect(page.locator('[id^="staff-delete-confirm-"][id$="-question"]')).toHaveText(
        `Delete ${STAFF_WITH_PHOTO}?`,
      );
    },
    present: [
      '[id^="staff-form-"] .inline-confirmation[role="group"][aria-labelledby^="staff-delete-confirm-"]',
      '[id^="staff-delete-confirm-"][id$="-question"]',
      '.inline-confirmation .confirm-explanation',
      '.inline-confirmation input[type="checkbox"]#person-delete-photo',
      '[id^="staff-delete-confirm-"][id$="-safe"]',
      '[id^="staff-delete-confirm-"][id$="-action"]',
    ],
  },
  {
    // A person whose photo something else also shows: the sentence in
    // place of the checkbox. global-setup.ts's unpublished Shared Photo
    // Graduate names the gallery's image; nothing is written.
    name: 'person popup with the used elsewhere sentence',
    session: 'coach',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await openPerson(page, 'alumni', ALUMNUS_WITH_SHARED_PHOTO);
      const row = page.locator('dialog#person-dialog');
      await expect(row.locator('[id^="alumni-photo-kept-"]')).toHaveText(
        'Their photo is also used elsewhere, so it will be kept.',
      );
      await expect(row.locator('[id^="alumni-delete-photo-"]')).toHaveCount(0);
    },
    present: ['[id^="alumni-photo-kept-"]'],
  },
  {
    // A person's own page without JavaScript (/admin/media/people/staff/<n>):
    // the heading, their fields, the Position block with Move earlier and
    // Move later, and Back to people. Fixture Assistant; nothing is written.
    name: 'a person page without JavaScript',
    session: 'coach',
    lane: 'people',
    scripted: false,
    reach: async (page) => {
      await gotoPersonPage(page, 'staff', STAFF_WITH_PHOTO);
    },
    present: [
      '#person-heading',
      '#person-position',
      '[role="group"][aria-labelledby="person-position"]',
      '#person-back',
      'input[id^="staff-name-"]',
    ],
  },
  {
    // An editor opened at a "Used in" address (the library's popup links to
    // <editor>#section-<id>): scrolled to the section and outlined by
    // scroll_to_use.js's .use-highlight, which fades after a moment, so only
    // a page loaded at that address ever shows it. Nothing is written.
    name: 'an editor scrolled to a highlighted use',
    session: 'coach',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/admin/pages/frc');
      const anchor = await page.evaluate(() => {
        const block = Array.from(document.querySelectorAll('[id^="section-"]')).find((el) => /^section-\d+$/.test(el.id));
        return block ? block.id : null;
      });
      expect(anchor, 'the FRC page editor has a section').toBeTruthy();
      // Away and back: a hash-only change on the same page is no page load.
      await gotoSettled(page, '/admin');
      await gotoSettled(page, `/admin/pages/frc#${anchor}`);
      await expect(page.locator(`#${anchor}`)).toHaveClass(/use-highlight/, { timeout: 10_000 });
    },
    present: ['.use-highlight'],
  },
  {
    // A card's name cut short shows the whole name in its tooltip on focus
    // (tooltip.js, `.person-card-slot`); only a focus or a hover draws it.
    name: "a person card's tooltip, shown on focus",
    session: 'coach',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/admin/media/people');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const card = page.locator('[id^="staff-card-"][aria-label]').first();
      await card.focus();
      await expect(page.locator('.person-card-slot:focus-within > .icon-tooltip')).toBeVisible();
    },
    present: ['.person-card-slot:focus-within > .icon-tooltip', '[data-people-grid]'],
  },
  {
    // A coach's photo on their staff card (staff_section.cpp), before the
    // name. global-setup.ts gives one fixture coach a photo for the whole
    // run, so this state is reached by visiting and writes nothing.
    name: 'staff section with a photo',
    session: 'signed out',
    lane: 'people',
    reach: async (page) => {
      await gotoSettled(page, '/frc');
      const card = page.locator('.staff-card').filter({ has: page.getByRole('heading', { name: STAFF_WITH_PHOTO }) });
      await expect(card.locator('img')).toHaveAttribute('alt', 'A fixture photograph of an assistant coach');
      // Before the name, as on an alumni card.
      await expect(card.locator('> :first-child')).toHaveJSProperty('tagName', 'IMG');
    },
    present: ['.staff-card img[alt]', '.staff-card h3'],
  },
  {
    // The notification list with "Show read notifications" on: read rows
    // (quieter, no dot, "Mark unread") and unread ones ("Unread:" in hidden
    // text, the dot, "Mark read") side by side. Off by default, and a read row
    // exists only after a mark, so no route visit has either.
    name: '/notifications, Show read on with read and unread rows',
    session: 'signed out',
    lane: 'tasks',
    reach: async (page, scheme) => {
      test.setTimeout(120_000);
      const username = notificationsStudent('read', scheme);
      const claim = await plantNotifications(page, username, 1);
      await onNotificationsAs(page, username, claim);
      const assigned = page.locator('li.notification-row', { hasText: 'assigned you to this task' });
      await clickSettled(page, assigned.locator('.notification-mark'));
      await expectToast(page, 'Marked read.');
      await page.locator('#notifications-show-read').check();
      // The read row coming back is the save's answer; nothing is said.
      await expect(assigned.locator('.notification-mark')).toHaveText('Mark unread');
    },
    present: [
      '#notifications-show-read:checked',
      'li.notification-read .notification-mark',
      'li.notification-unread .notification-dot',
      'li.notification-unread .notification-mark',
    ],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, notificationsStudent('read', scheme))),
  },
  {
    // The list after "Show older notifications": fifty rows, then the press
    // appends the next page in place. The 51st row exists only after it.
    name: '/notifications, after Show older notifications',
    session: 'signed out',
    lane: 'tasks',
    reach: async (page, scheme) => {
      test.setTimeout(240_000);
      const username = notificationsStudent('older', scheme);
      const claim = await plantNotifications(page, username, 50);
      await onNotificationsAs(page, username, claim);
      await expect(page.locator('li.notification-row')).toHaveCount(50);
      await clickSettled(page, '#notifications-older');
      await expect(page.locator('li.notification-row')).toHaveCount(51);
      await expect(page.locator('#notifications-older')).toHaveCount(0);
    },
    present: ['.notification-rows > li.notification-row:nth-child(51)', '.notification-rows > li.notification-row:nth-child(51) .notification-mark'],
    undo: async (page, scheme) =>
      asAdmin(page, (admin) => deleteAccountIfPresent(admin, notificationsStudent('older', scheme))),
  },
  {
    // The notification badge's dropdown, open and POPULATED.
    //
    // Not one of the five recorded blind spots — a sixth of the same shape,
    // found while building this registry. The panel is built hidden in
    // notification_badge's constructor and shown by a click, so every axe scan
    // in this suite has run against a display:none subtree; and it renders a
    // <ul> of <li> rows with an anchor and a detail line per row, none of
    // which a closed panel contains at all. It appears in the header of EVERY
    // page for every signed-in member with use_task_board, which is what makes
    // it worth its own entry.
    //
    // Populated, never empty: the fixture below has the bootstrap admin
    // comment on a task the coach created (and therefore auto-watches), so
    // this coach has a genuine unread row. An empty panel renders one
    // sentence and no list, which passes axe trivially — the same trap this
    // project has now recorded learning three times.
    name: 'the notification badge panel, open and populated',
    session: 'coach',
    lane: 'tasks',
    // Its own unread row, written now: the fixture's comment is read by the
    // time this runs, because the task editor states above view the fixture
    // task as the coach, and viewing a task reads every row on it.
    reach: async (page, scheme) => {
      const path = await fixtureTaskPath(page);
      await asAdmin(page, async (admin) => {
        const body = `A bell row for the ${scheme} scan, ${randomUUID().slice(0, 8)}.`;
        await gotoSettled(admin, path);
        await readyToComment(admin);
        await submitForm(admin, [['#comment-body', body]], '#comment-post');
        await expect(admin.locator('.comment-body', { hasText: body })).toBeVisible();
      });
      await gotoSettled(page, '/tasks');
      await expect(page.locator('#notification-toggle')).toBeVisible();
      await clickSettled(page, '#notification-toggle');
      await expect(page.locator('#notification-panel')).toBeVisible();
    },
    present: [
      '#notification-toggle[aria-expanded="true"]',
      '#notification-panel',
      '#notification-panel ul li a',
    ],
  },
  {
    // The header's member area at 320px with the Menu open. The route sweep
    // runs signed out, where the area is hidden and empty; signed in it holds
    // "Tasks", "Admin" and the bell, on a tinted panel, and the open-menu
    // reflow (resources/scss/_layout.scss) only happens after a click.
    name: 'the header\'s member area, signed in, at 320px with the menu open',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await page.setViewportSize({ width: 320, height: 640 });
      await gotoSettled(page, '/');
      const toggle = page.getByRole('button', { name: 'Menu' });
      await toggle.click();
      await expect(toggle).toHaveAttribute('aria-expanded', 'true');
    },
    present: [
      'nav.member-area[aria-label="Member"] a[href$="/tasks"]',
      'nav.member-area[aria-label="Member"] a[href$="/admin"]',
      '#notification-toggle',
      '#site-nav[data-open="true"]',
    ],
  },
  {
    // The bell's tooltip, which is display:none until the bell is hovered or
    // keyboard-focused — so no other scan has ever seen its colours or box.
    name: 'the notification bell with its tooltip showing',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/');
      await page.locator('#notification-toggle').focus();
      // focus() from script is not always :focus-visible; a key press makes it so.
      await page.keyboard.press('Shift');
    },
    present: ['#notification-toggle:focus-visible .icon-tooltip'],
  },
  {
    // The board's blocked badge. Not covered by the route sweep over
    // /tasks: a card only carries `.is-blocked` while a real blocker LINK
    // exists AND that blocker is itself unfinished (task_db::live_blockers,
    // task_db.cpp treats a Done or archived blocker as no longer in the
    // way), and no fixture on any swept route has ever been in that state.
    //
    // Two fresh tasks, deliberately not FIXTURE_TASK: a blocker link left on
    // the shared fixture would leak into every OTHER spec file's own view of
    // the board — every spec here shares one server, across separate worker
    // processes, with no ordering guarantee between them (this file's own
    // header, around line 376). Titled distinctively enough that no other
    // spec's locator could ever match them.
    //
    // The badge is a flex row of an aria-hidden <svg> and its own text
    // ("N blockers"), which is a shape nothing else on the board has —
    // and the aria-hidden is itself worth pinning: board_view.cpp's own
    // comment is that the badge's TEXT is the accessible signal, so the
    // icon must not be announced a second time.
    name: 'the task board with a blocked card',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const blockedPath = await createTask(page, `A11y-states blocked-badge card, ${scheme}`);
      await createTask(page, `A11y-states blocked-badge blocker, ${scheme}`);

      // A fresh load, not the internal path the creation click just left
      // us on — matching the task-editor state's own discipline above,
      // though this is not strictly the reach() the false-positive note
      // concerns (that one is about reaching an editor by clicking a
      // card's own link); done anyway, since it costs nothing and keeps
      // every editor load in this file reached the identical way.
      await gotoSettled(page, blockedPath);
      await submitForm(
        page,
        [['#blocker-add', { option: `A11y-states blocked-badge blocker, ${scheme}` }]],
        '#blocker-add-submit',
      );
      // A genuine ROW, not the fieldset's own text — see
      // tasks.spec.ts's identical assertion for the mechanism: the
      // "Add a blocker" <select> lists every unlinked candidate by name
      // regardless of whether this submit actually landed, so a bare
      // toContainText check against the whole fieldset is a vacuous match
      // that also races ahead of the add_blocker request it is meant to
      // confirm — Wt serializes one request per session, and the fresh
      // gotoSettled() just above can still have a passive "load" ack in
      // flight when this submit fires, queuing the real request behind it.
      // Polling for the row gives that queued request time to flush instead
      // of racing past it into the /tasks reload below.
      await expect(
        page.locator('.task-editor-blocker', { hasText: `A11y-states blocked-badge blocker, ${scheme}` }),
      ).toBeVisible();

      await gotoSettled(page, '/tasks');
      await expect(
        page.locator('.board-card', { hasText: `A11y-states blocked-badge card, ${scheme}` }),
      ).toHaveClass(/is-blocked/);
    },
    present: [
      '.board-card.is-blocked',
      '.board-card.is-blocked .card-blocked',
      '.card-blocked svg[aria-hidden="true"]',
      '.card-holding-up',
      '.card-holding-up svg[aria-hidden="true"]',
    ],
  },
  {
    // The editor's Blocked-by fieldset, POPULATED. The task-editor state
    // above already scans an open editor, but on a task with no blocker at
    // all: rebuild_blockers() (task_editor.cpp) renders no rows and no
    // Remove buttons until a link exists, and a <fieldset> whose <legend>
    // names a set of per-row controls is exactly the association a scan of
    // the empty state cannot check. Own tasks, for the identical reason the
    // blocked-badge state above gives.
    name: 'the task editor with a populated Blocked-by fieldset',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const blockedPath = await createTask(page, `A11y-states blockers-fieldset card, ${scheme}`);
      await createTask(page, `A11y-states blockers-fieldset blocker, ${scheme}`);

      // A DIRECT load, for the reason the task-editor state's own comment
      // gives: reaching this editor by an internal-path click reports a
      // FALSE `region` violation on the site-wide skip-link that a genuine
      // gotoSettled() does not produce.
      await gotoSettled(page, blockedPath);
      await submitForm(
        page,
        [['#blocker-add', { option: `A11y-states blockers-fieldset blocker, ${scheme}` }]],
        '#blocker-add-submit',
      );
      await expect(page.locator('.task-editor-blocker').first()).toBeVisible();
    },
    present: [
      '.task-editor-blockers legend',
      '.task-editor-blocker',
      '.task-editor-blocker button[aria-label^="Remove blocker "]',
      '#blocker-add',
      'label[for="blocker-add"]',
      '#blocker-add-submit',
    ],
  },
  {
    // The cycle refusal. Reachable only by adding a blocker that would
    // close a loop, so nothing before this scanned the fieldset while it
    // was reporting an error at all.
    //
    // Own tasks, not FIXTURE_TASK, and NOT the plan's original narration
    // either: "link A to B, then open B and add A" is the IDENTICAL edge
    // just created, which task_db::add_blocker (task_db.cpp) refuses as
    // blocker_exists — checked BEFORE blocker_cycle in its own refusal
    // order — so that scenario never reaches the cycle refusal this state
    // exists to scan at all. A genuine cycle needs the REVERSE edge on the
    // SAME pair: "first" blocked by "second", then an attempt to make
    // "second" blocked by "first" too — a different (blocked, blocker) row
    // in task_blocker, refused only because "first" already transitively
    // depends on "second".
    name: 'the Blocked-by fieldset showing a cycle refusal',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const firstPath = await createTask(page, `A11y-states cycle first, ${scheme}`);
      const secondPath = await createTask(page, `A11y-states cycle second, ${scheme}`);

      await gotoSettled(page, firstPath);
      await submitForm(
        page,
        [['#blocker-add', { option: `A11y-states cycle second, ${scheme}` }]],
        '#blocker-add-submit',
      );
      // The row, not the fieldset's own text — see the blocked-badge
      // state's own comment above for why.
      await expect(
        page.locator('.task-editor-blocker', { hasText: `A11y-states cycle second, ${scheme}` }),
      ).toBeVisible();

      // Now the other way round, which must be refused.
      await gotoSettled(page, secondPath);
      await submitForm(
        page,
        [['#blocker-add', { option: `A11y-states cycle first, ${scheme}` }]],
        '#blocker-add-submit',
      );
      // The alert summary, not the polite live region a cycle refusal
      // used to be announced through — see perform_add_blocker's own
      // comment (task_editor.cpp) for why that changed. Scoped to the
      // editor's own summary by id: this page also carries the comment
      // thread's attachment-upload error summary, another role="alert"
      // div, so a bare role selector is ambiguous here. The field error
      // under the picker (#blocker-add-error) is the other half, and is
      // itself a control that exists only in this refused state, which is
      // exactly what present[] below is for.
      await expect(page.locator('#task-editor-summary')).toContainText('could not be added');
      await expect(page.locator('#blocker-add-error')).toContainText('block each other');
    },
    present: ['#task-editor-summary', '#blocker-add-error', '.task-editor-blockers'],
  },
  {
    // The footer's theme switch with Dark CHOSEN, through the switch itself
    // (theme.js, no reload). In the light run this is the forced
    // data-theme="dark" scan: the dark palette reached by the override path
    // rather than by the device scheme, which no other scan here takes.
    name: 'the footer theme switch with Dark chosen',
    session: 'signed out',
    lane: 'site',
    palette: 'dark',
    reach: async (page) => {
      await chooseTheme(page, 'dark');
    },
    present: ['.theme-switch', '[data-theme-choice="dark"][aria-current="true"]'],
  },
  {
    // The same with Light chosen. Its dark run is Light under a dark device
    // scheme: the explicit choice beating prefers-color-scheme.
    name: 'the footer theme switch with Light chosen',
    session: 'signed out',
    lane: 'site',
    palette: 'light',
    reach: async (page) => {
      await chooseTheme(page, 'light');
    },
    present: ['.theme-switch', '[data-theme-choice="light"][aria-current="true"]'],
  },
  {
    // The Inbox list with a row this coach has not opened: the tinted row and
    // its "New" tag (admin/inbox_view.cpp) exist only on an unhandled message
    // the viewer has not read, so the route sweep's scan — of whatever the
    // inbox happened to hold — may never have seen one. (The inbox with
    // contact not set up is not reachable on this server, which publishes
    // /contact; glance-empty.spec.ts scans it on its own.)
    name: 'the inbox with a New row',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const name = inboxFixtureName('New row', scheme);
      await submitContactMessage(page, {
        name,
        email: 'a11y-new-row@example.invalid',
        body: 'Unopened, so it carries the New tag.',
      });
      await gotoSettled(page, '/admin/inbox');
      await expect(inboxRow(page, name).locator('.inbox-new')).toHaveText('New');
    },
    present: ['table.admin-table tr.inbox-row-new .inbox-new', '#inbox-view-toggle', '.admin-nav-inbox a'],
    undo: async (page, scheme) => deleteContactMessages(page, inboxFixtureName('New row', scheme)),
  },
  {
    // A message's "Delete this message permanently…" asks in the screen's
    // popup (admin/inbox_view.cpp), built only by the press. The message is
    // the scan's own and is deleted again in undo().
    name: 'an inbox message asking to confirm its deletion',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const name = inboxFixtureName('delete question', scheme);
      await submitContactMessage(page, {
        name,
        email: 'a11y-delete-question@example.invalid',
        subject: 'Disposable',
        body: 'Filed for the delete question scan.',
      });
      await gotoSettled(page, '/admin/inbox');
      await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, '#inbox-delete');
      await expect(page.locator('dialog#inbox-confirm[open]')).toBeVisible();
    },
    present: [
      'dialog#inbox-confirm[open][aria-labelledby="inbox-confirm-title"]',
      'dialog#inbox-confirm[open] .confirm-explanation',
      'dialog#inbox-confirm[open] #inbox-delete-confirm-safe',
      'dialog#inbox-confirm[open] #inbox-delete-confirm-action',
    ],
    undo: async (page, scheme) => deleteContactMessages(page, inboxFixtureName('delete question', scheme)),
  },
  {
    // The same question without JavaScript: in place of the button, with
    // the same ids. The message is the scan's own and is deleted again in
    // undo(), through the same question in place.
    name: 'an inbox message without JavaScript asking to confirm its deletion in place',
    session: 'coach',
    lane: 'site',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      const name = inboxFixtureName('delete question in place', scheme);
      await submitContactMessage(page, {
        name,
        email: 'a11y-delete-in-place@example.invalid',
        subject: 'Disposable',
        body: 'Filed for the in-place delete question scan.',
      });
      await gotoSettled(page, '/admin/inbox');
      await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());
      await clickSettled(page, '#inbox-delete');
      await expect(page.locator('#inbox-delete-confirm-question')).toBeVisible();
    },
    present: [
      '.inline-confirmation[role="group"][aria-labelledby="inbox-delete-confirm-question"]',
      '#inbox-delete-confirm-question',
      '.inline-confirmation .confirm-explanation',
      '#inbox-delete-confirm-safe',
      '#inbox-delete-confirm-action',
    ],
    undo: async (page, scheme) => deleteContactMessages(page, inboxFixtureName('delete question in place', scheme)),
  },
  {
    // The mail icon's panel with new messages: the Contact messages group,
    // its rows (a one-line, ellipsised subject over the sender and a <time>)
    // and "View inbox" exist only while this reader has an unread, unhandled
    // message, and only once the icon is pressed. The panel with none new is
    // a global state (no unhandled message anywhere), scanned in
    // serial-after-all/empty-inbox.spec.ts.
    name: 'the mail panel, open, with new messages',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const name = inboxFixtureName('mail panel', scheme);
      await submitContactMessage(page, {
        name,
        email: 'a11y-mail-panel@example.invalid',
        subject: `A11y mail panel ${scheme} ` + 'with a subject long enough to be cut short '.repeat(3),
        body: "Unopened, so it is in this coach's mail panel.",
      });
      await gotoSettled(page, '/');
      await clickSettled(page, '#mail-toggle');
      await expect(page.locator('#mail-panel')).toBeVisible();
    },
    present: [
      '#mail-toggle[aria-expanded="true"]',
      '#mail-panel .mail-group[role="group"][aria-labelledby="mail-heading"]',
      '#mail-heading',
      '#mail-panel .mail-row a.mail-subject',
      '#mail-panel .mail-row .mail-sender',
      '#mail-panel .mail-row time.mail-time',
      '#mail-view-inbox',
    ],
    undo: async (page, scheme) => deleteContactMessages(page, inboxFixtureName('mail panel', scheme)),
  },
  {
    // /admin/inbox/all, with a handled message on it: the Handled status and
    // the "Show only unhandled messages" link exist only in this view.
    name: 'the inbox showing handled messages',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const name = inboxFixtureName('handled', scheme);
      await submitContactMessage(page, {
        name,
        email: 'a11y-handled@example.invalid',
        body: 'Marked handled, so it shows only in the full list.',
      });
      await gotoSettled(page, '/admin/inbox');
      await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());
      await clickSettled(page, '#inbox-mark-handled');
      await expect(page.locator('#inbox-status')).toHaveText('Handled');
      await gotoSettled(page, '/admin/inbox/all');
      await expect(inboxRow(page, name).locator('td').nth(3)).toHaveText('Handled');
      await expect(page.locator('#inbox-view-toggle')).toHaveText('Show only unhandled messages');
    },
    present: ['table.admin-table', '#inbox-view-toggle'],
    undo: async (page, scheme) => deleteContactMessages(page, inboxFixtureName('handled', scheme)),
  },
  {
    // A handled row in the full list: muted, its Handled tag and the
    // Unhandled tag beside it (admin/inbox_view.cpp).
    name: 'inbox list with handled rows',
    session: 'admin',
    lane: 'site',
    reach: async (page, scheme) => {
      const name = inboxFixtureName('handled rows', scheme);
      await submitContactMessage(page, {
        name,
        email: 'a11y-handled-rows@example.invalid',
        body: 'Marked handled, so its row is muted.',
      });
      await gotoSettled(page, '/admin/inbox');
      await clickSettled(page, page.getByRole('link', { name: messageLinkName(name) }).first());
      await clickSettled(page, '#inbox-mark-handled');
      await expect(page.locator('#inbox-status')).toHaveText('Handled');
      await gotoSettled(page, '/admin/inbox/all');
    },
    present: ['.inbox-row-handled .inbox-status-handled'],
    undo: async (page, scheme) => deleteContactMessages(page, inboxFixtureName('handled rows', scheme)),
  },
  {
    // "Opening this page…": a link to a signed-in-only path followed from
    // another site arrives without the Strict session cookie, and is answered
    // with this notice while its meta refresh reloads the address from the
    // site itself. It lasts a moment, so the reload is answered here with a
    // 204, which leaves the notice on screen to scan.
    name: 'a link from another site, the "Opening this page" notice',
    session: 'signed out',
    lane: 'site',
    reach: async (page) => {
      const webmail = 'https://webmail.example.invalid/inbox';
      await page.route(webmail, (route) =>
        route.fulfill({
          contentType: 'text/html',
          body: '<!doctype html><title>Webmail</title><a id="mailed" href="http://localhost:9120/tasks">Open it</a>',
        }),
      );
      let loads = 0;
      await page.route('http://localhost:9120/tasks', (route) =>
        ++loads === 1 ? route.continue() : route.fulfill({ status: 204 }),
      );
      await page.goto(webmail);
      await page.locator('#mailed').click();
      await expect(page.locator('#same-site-continue')).toBeVisible();
      await waitForDomQuiet(page);
    },
    present: ['h1', '#same-site-continue'],
  },
  {
    // /documents as a parent sees it, with a document to download: an h2 per
    // heading, the list, the description and the type-and-size line. The
    // document is seeded straight into the server (../document-fixtures.ts)
    // under a heading of its own, and removed again in cleanup().
    name: 'documents page, with documents',
    session: 'parent',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedDocument({
        heading: `E2E a11y documents (${scheme})`,
        title: `E2E a11y permission slip (${scheme})`,
        description: 'Sign and return by Friday.',
        roles: ['parent'],
        bytes: pdfBytes(`a11y ${scheme}`),
      });
      seededDocuments.set(scheme, doc);
      await gotoSettled(page, '/documents');
      // Every heading starts closed: this one opened, as a reader does.
      await expect(page.locator(`#documents-group-count-${doc.headingId}`)).toBeVisible();
      await page.locator(`#documents-group-${doc.headingId}`).click();
      await expect(page.locator(`#documents-group-fold-${doc.headingId} details`)).toHaveAttribute('open', /.*/);
      await expect(page.locator(`#document-link-${doc.id}`)).toBeVisible();
    },
    present: ['#documents-heading', '.documents-group h2', '.documents-group-count', '.documents-list a.document-title', '.document-description', '.document-meta', '#member-documents'],
    cleanup: (scheme) => {
      removeSeededDocument(seededDocuments.get(scheme));
      seededDocuments.delete(scheme);
    },
  },
  {
    // /documents with a link: the title opens in a new tab and the meta line
    // names its host. A Parents link under a heading of its own.
    name: 'documents page, with a link',
    session: 'parent',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedDocument({
        heading: `E2E a11y documents link (${scheme})`,
        title: `E2E a11y link (${scheme})`,
        roles: ['parent'],
        bytes: Buffer.alloc(0),
        url: 'https://example.org/a11y-link',
      });
      seededDocuments.set(`link ${scheme}`, doc);
      await gotoSettled(page, '/documents');
      await expect(page.locator(`#documents-group-count-${doc.headingId}`)).toBeVisible();
      await page.locator(`#documents-group-${doc.headingId}`).click();
      await expect(page.locator(`#documents-group-fold-${doc.headingId} details`)).toHaveAttribute('open', /.*/);
      await expect(page.locator(`#document-link-${doc.id}`)).toBeVisible();
    },
    present: ['.documents-list a.document-title.external-link', '.document-meta'],
    cleanup: (scheme) => {
      removeSeededDocument(seededDocuments.get(`link ${scheme}`));
      seededDocuments.delete(`link ${scheme}`);
    },
  },
  // The Site admin Documents tab's popups, and the add form as a page. Each
  // seeds a heading and a document of its own (an add needs a heading; the
  // delete question and the rename need something to ask about).
  {
    name: 'documents admin, add dialog open',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('add', scheme);
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-add-${doc.headingId}`);
      await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
    },
    present: [
      'dialog#documents-dialog[open]',
      '#documents-file-group input[type="file"]',
      '#documents-upload-note',
      'label[for="documents-title"]',
      'label[for="documents-description"]',
      'label[for="documents-heading-select"]',
      'fieldset#documents-roles legend',
      'label[for="documents-role-parent"]',
      '#documents-roles-first',
      '#documents-roles-second',
      '#documents-save',
      '#documents-cancel',
    ],
    cleanup: (scheme) => removeAdminDocument('add', scheme),
  },
  {
    // All pressed: the five switches ticked by the script, the focus on All.
    name: 'documents admin, add dialog with All pressed',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('all', scheme);
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-add-${doc.headingId}`);
      await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
      await page.locator('#documents-roles-first').click();
      await expect(page.locator('#documents-role-admin')).toBeChecked();
    },
    present: ['#documents-roles-first:focus', '#documents-roles-second', '#documents-role-student:checked'],
    cleanup: (scheme) => removeAdminDocument('all', scheme),
  },
  {
    name: 'documents admin, add dialog open with a refusal',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('refusal', scheme);
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-add-${doc.headingId}`);
      await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
      await submitForm(page, [['#documents-title', 'E2E a11y refused']], '#documents-save');
      await expect(page.locator('#documents-file-error')).toHaveText('Choose a file to upload.');
    },
    present: ['#documents-dialog-summary', '#documents-file-error', '#documents-roles-error', '#documents-save'],
    cleanup: (scheme) => removeAdminDocument('refusal', scheme),
  },
  {
    name: 'documents admin, delete question open',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('delete', scheme);
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-delete-${doc.id}`);
      await expect(page.locator('dialog#documents-confirm[open]')).toBeVisible();
    },
    present: ['dialog#documents-confirm[open]', '#documents-delete-document-safe', '#documents-delete-document-action'],
    cleanup: (scheme) => removeAdminDocument('delete', scheme),
  },
  {
    name: 'documents admin, add dialog with A link chosen',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('link-add', scheme);
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-add-${doc.headingId}`);
      await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
      await page.locator('#documents-source-link').check();
      await expect(page.locator('#documents-url')).toBeVisible();
    },
    present: [
      '#documents-source-link:checked',
      'fieldset#documents-source legend',
      'label[for="documents-url"]',
      '#documents-url',
      '#documents-url-note',
    ],
    cleanup: (scheme) => removeAdminDocument('link-add', scheme),
  },
  {
    name: 'documents admin, a refused link address',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('link-refused', scheme);
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-add-${doc.headingId}`);
      await expect(page.locator('dialog#documents-dialog[open]')).toBeVisible();
      await page.locator('#documents-source-link').check();
      await submitForm(
        page,
        [
          ['#documents-title', 'E2E a11y refused link'],
          ['#documents-url', 'javascript:alert(1)'],
        ],
        '#documents-save',
      );
      await expect(page.locator('#documents-url-error')).toBeVisible();
    },
    present: [
      '#documents-dialog-summary',
      '#documents-url-error',
      '#documents-url[aria-describedby="documents-url-note documents-url-error"]',
    ],
    cleanup: (scheme) => removeAdminDocument('link-refused', scheme),
  },
  {
    name: 'documents admin, editing a link',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('link-edit', scheme, false, 'https://example.org/a11y-link');
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-edit-${doc.id}`);
      await expect(page.locator('dialog#documents-dialog[open] #documents-url')).toBeVisible();
    },
    present: ['dialog#documents-dialog[open] #documents-url', '#documents-url-note'],
    cleanup: (scheme) => removeAdminDocument('link-edit', scheme),
  },
  {
    name: "documents admin, a link's delete question",
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('link-delete', scheme, false, 'https://example.org/a11y-link');
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-delete-${doc.id}`);
      await expect(page.locator('dialog#documents-confirm[open]')).toBeVisible();
    },
    present: ['dialog#documents-confirm[open]', '#documents-delete-document-action'],
    cleanup: (scheme) => removeAdminDocument('link-delete', scheme),
  },
  {
    name: 'documents admin, heading rename dialog open',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('rename', scheme);
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-heading-rename-${doc.headingId}`);
      await expect(page.locator('dialog#documents-heading-dialog[open]')).toBeVisible();
    },
    present: ['dialog#documents-heading-dialog[open]', 'label[for="documents-heading-title"]', '#documents-heading-save'],
    cleanup: (scheme) => removeAdminDocument('rename', scheme),
  },
  {
    name: 'documents admin, the add page without JavaScript',
    session: 'coach',
    lane: 'site',
    scripted: false,
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('page', scheme);
      await gotoSettled(page, `/admin/documents/new/${doc.headingId}`);
      await expect(page.locator('#documents-file')).toBeVisible();
    },
    present: [
      '#documents-file',
      '#documents-source-file',
      '#documents-source-link',
      '#documents-url',
      '#documents-upload-note',
      'label[for="documents-title"]',
      'fieldset#documents-roles legend',
      '#documents-save',
      '#documents-back',
    ],
    cleanup: (scheme) => removeAdminDocument('page', scheme),
  },
  // Highlighting a document (spec 2026-12-15-document-highlights-design.md):
  // the coach's popup in each of its states, its page without JavaScript, and
  // what a parent it is for meets (the glowing Documents link, the bell's
  // documents row, /documents' Highlighted section with a dot), each with a
  // document of its own; the readers with a parent of their own.
  {
    name: 'documents admin, highlight popup open',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('highlight', scheme);
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-highlight-${doc.id}`);
      await expect(page.locator('dialog#documents-highlight-dialog[open]')).toBeVisible();
      await expect(page.locator('#documents-highlight-indefinitely')).toBeChecked();
    },
    present: [
      'dialog#documents-highlight-dialog[open]',
      'fieldset.documents-highlight-choice legend',
      'label[for="documents-highlight-indefinitely"]',
      'label[for="documents-highlight-for"]',
      'label[for="documents-highlight-until"]',
      '#documents-highlight-save',
      '#documents-highlight-cancel',
    ],
    cleanup: (scheme) => removeAdminDocument('highlight', scheme),
  },
  {
    // Until chosen: its date field and the hint under it shown.
    name: 'documents admin, highlight popup with Until chosen',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('highlight-until', scheme);
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-highlight-${doc.id}`);
      await expect(page.locator('dialog#documents-highlight-dialog[open]')).toBeVisible();
      await page.locator('#documents-highlight-until').check();
      await expect(page.locator('#documents-highlight-date')).toBeVisible();
    },
    present: [
      '#documents-highlight-until:checked',
      '#documents-highlight-date[type="date"][aria-describedby~="documents-highlight-date-hint"]',
      '#documents-highlight-date-hint',
    ],
    cleanup: (scheme) => removeAdminDocument('highlight-until', scheme),
  },
  {
    // A day already past, refused on its field; the popup stays open.
    name: 'documents admin, highlight popup with a refusal',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('highlight-refusal', scheme);
      await gotoSettled(page, '/admin/documents');
      await clickSettled(page, `#documents-highlight-${doc.id}`);
      await expect(page.locator('dialog#documents-highlight-dialog[open]')).toBeVisible();
      await page.locator('#documents-highlight-until').check();
      await page.locator('#documents-highlight-date').fill('2020-01-06');
      await clickSettled(page, '#documents-highlight-save');
      await expect(page.locator('#documents-highlight-date-error')).toHaveText('Choose today or a later date.');
    },
    present: [
      '#documents-highlight-date[aria-invalid="true"]',
      '#documents-highlight-date-error',
      'dialog#documents-highlight-dialog[open]',
    ],
    cleanup: (scheme) => removeAdminDocument('highlight-refusal', scheme),
  },
  {
    // On a document highlighted now: Stop highlighting offered, and behind
    // the popup the row's Highlighted pill and when it ends.
    name: 'documents admin, highlight popup with Stop highlighting',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('highlight-stop', scheme, true);
      await gotoSettled(page, '/admin/documents');
      await expect(page.locator(`#documents-highlighted-${doc.id}`)).toHaveText('Highlighted');
      await clickSettled(page, `#documents-highlight-${doc.id}`);
      await expect(page.locator('dialog#documents-highlight-dialog[open]')).toBeVisible();
    },
    present: ['#documents-highlight-stop', '#documents-highlight-save', 'dialog#documents-highlight-dialog[open]'],
    cleanup: (scheme) => removeAdminDocument('highlight-stop', scheme),
  },
  {
    // The list itself with a document highlighted: the pill and its end.
    name: 'documents admin, a highlighted document in the list',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('highlight-list', scheme, true);
      reachedHighlight = doc;
      await gotoSettled(page, '/admin/documents');
      await expect(page.locator(`#documents-highlight-end-${doc.id}`)).toContainText('indefinitely');
    },
    get present() {
      const id = reachedHighlight?.id;
      return [
        `#documents-row-${id} .documents-admin-highlight #documents-highlighted-${id}.state-pill-highlighted`,
        `#documents-highlight-end-${id}`,
      ];
    },
    cleanup: (scheme) => removeAdminDocument('highlight-list', scheme),
  },
  {
    name: 'documents admin, the highlight page without JavaScript',
    session: 'coach',
    lane: 'site',
    scripted: false,
    reach: async (page, scheme) => {
      const doc = seedAdminDocument('highlight-page', scheme, true);
      await gotoSettled(page, `/admin/documents/${doc.id}/highlight`);
      await expect(page.locator('#documents-highlight-heading')).toBeVisible();
    },
    present: [
      '#documents-highlight-heading',
      'label[for="documents-highlight-indefinitely"]',
      '#documents-highlight-count',
      '#documents-highlight-unit',
      '#documents-highlight-date',
      '#documents-highlight-stop',
      '#documents-highlight-save',
      '#documents-highlight-cancel',
    ],
    cleanup: (scheme) => removeAdminDocument('highlight-page', scheme),
  },
  {
    // /documents for a parent the highlight is for, before they have looked:
    // the Highlighted section open, the document in it and under its own
    // heading, each with the dot and its words.
    name: 'documents page, a highlighted document with its dot',
    session: 'signed out',
    lane: 'site',
    reach: async (page, scheme) => {
      const doc = await highlightedForNewParent(page, 'page', scheme);
      reachedHighlight = doc;
      await gotoSettled(page, '/documents');
      await expect(page.locator('#documents-highlighted details')).toHaveAttribute('open', /.*/);
      await expect(page.locator(`#highlighted-document-unseen-${doc.id}`)).toBeVisible();
      // Its heading opened too, as a reader does, so its dot is on screen.
      await page.locator(`#documents-group-${doc.headingId}`).click();
      await expect(page.locator(`#document-unseen-${doc.id}`)).toBeVisible();
    },
    get present() {
      const id = reachedHighlight?.id;
      return [
        '#documents-highlighted-heading',
        '#documents-highlighted-count',
        `#documents-highlighted-list #highlighted-document-link-${id}[aria-describedby="highlighted-document-unseen-text-${id}"]`,
        `#documents-highlighted-list #highlighted-document-unseen-${id}.document-unseen-dot`,
        `#documents-highlighted-list #highlighted-document-under-${id}`,
        `#documents-group-fold-${reachedHighlight?.headingId} details[open] #document-unseen-${id}.document-unseen-dot`,
      ];
    },
    undo: (page, scheme) => removeHighlightReader(page, 'page', scheme),
    cleanup: (scheme) => removeHighlightDocument('page', scheme),
  },
  {
    // The member area's Documents link with its steady glow.
    name: 'the glowing Documents link',
    session: 'signed out',
    lane: 'site',
    reach: async (page, scheme) => {
      await highlightedForNewParent(page, 'link', scheme);
      await gotoSettled(page, '/');
      await expect(page.locator('#member-documents')).toHaveAccessibleName(/^Documents, \d+ highlighted$/);
    },
    present: ['#member-documents.member-link-highlighted'],
    undo: (page, scheme) => removeHighlightReader(page, 'link', scheme),
    cleanup: (scheme) => removeHighlightDocument('link', scheme),
  },
  {
    // A parent's bell, open, holding the documents row and no "View all
    // notifications".
    name: "a parent's bell open with the documents row",
    session: 'signed out',
    lane: 'site',
    reach: async (page, scheme) => {
      await highlightedForNewParent(page, 'bell', scheme);
      await gotoSettled(page, '/');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, '#notification-toggle');
      await expect(page.locator('#notification-panel')).toBeVisible();
      await expect(page.locator('#notifications-view-all')).toHaveCount(0);
    },
    present: [
      '#notification-toggle[aria-expanded="true"]',
      '#notification-panel .notification-documents-row a#notification-documents',
    ],
    undo: (page, scheme) => removeHighlightReader(page, 'bell', scheme),
    cleanup: (scheme) => removeHighlightDocument('bell', scheme),
  },
  {
    // A mentor's /notifications with the Documents group: the highlight
    // notice the bell holds, an h2 group of its own before any task's. Why a
    // Mentors document dated LONG_AGO (highlightedForNewParent): a document
    // highlighted now would put a row in the bell of every Mentor on the
    // shared server, whose bells other specs count exactly; dated long ago,
    // it is "unseen" only for an account that has never opened /documents,
    // which is this state's own new mentor (and any other spec's mentor that
    // has never looked, whose bell no spec asserts exactly). A mentor rather
    // than a parent, because a parent has no /notifications page.
    name: '/notifications with the Documents group',
    session: 'signed out',
    lane: 'site',
    reach: async (page, scheme) => {
      await highlightedForNewParent(page, 'notifications', scheme, 'mentor');
      await gotoSettled(page, '/notifications');
      await expect(page.locator('#notifications-documents-heading')).toHaveText('Documents');
    },
    present: ['h2#notifications-documents-heading', '#notifications-documents a#notifications-documents-row'],
    undo: (page, scheme) => removeHighlightReader(page, 'notifications', scheme),
    cleanup: (scheme) => removeHighlightDocument('notifications', scheme),
  },
  {
    // A document lifted by its grip from the keyboard (documents_drag.js):
    // Space lifts it and Down moves the orange bar into the next heading, a
    // second seeded one. Escape puts it back, so nothing moves.
    name: 'documents drag bar shown',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const a = seedAdminDocument('drag-a', scheme);
      seedAdminDocument('drag-b', scheme);
      await gotoSettled(page, '/admin/documents');
      const grip = page.locator(`#documents-grip-${a.id}`);
      await grip.focus();
      await page.keyboard.press('Space');
      await expect(page.locator(`#documents-row-${a.id}.is-drag-origin`)).toBeVisible();
      await page.keyboard.press('ArrowDown');
      await expect(page.locator('body > .documents-drop-bar')).toBeVisible();
    },
    present: ['body > .documents-drop-bar', '#documents-admin-list tr.is-drag-origin', '[data-documents-grip]'],
    undo: async (page) => {
      await page.keyboard.press('Escape');
      await expect(page.locator('body > .documents-drop-bar')).toHaveCount(0);
    },
    cleanup: (scheme) => {
      removeAdminDocument('drag-a', scheme);
      removeAdminDocument('drag-b', scheme);
    },
  },
  {
    // A heading lifted by its grip from the keyboard
    // (document_headings_drag.js): Space lifts it and Down moves the orange
    // bar past the next heading, a second seeded one. Escape puts it back, so
    // nothing moves.
    name: 'documents heading drag bar shown',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const a = seedAdminDocument('heading-drag-a', scheme);
      seedAdminDocument('heading-drag-b', scheme);
      await gotoSettled(page, '/admin/documents');
      const grip = page.locator(`#documents-heading-grip-${a.headingId}`);
      await grip.focus();
      await page.keyboard.press('Space');
      await expect(page.locator(`#documents-heading-${a.headingId}.is-drag-origin`)).toBeVisible();
      await page.keyboard.press('ArrowDown');
      await expect(page.locator('body > .documents-headings-drop-bar')).toBeVisible();
    },
    present: [
      'body > .documents-headings-drop-bar',
      '#documents-admin-list > section.is-drag-origin',
      '[data-headings-grip]',
    ],
    undo: async (page) => {
      await page.keyboard.press('Escape');
      await expect(page.locator('body > .documents-headings-drop-bar')).toHaveCount(0);
    },
    cleanup: (scheme) => {
      removeAdminDocument('heading-drag-a', scheme);
      removeAdminDocument('heading-drag-b', scheme);
    },
  },
  {
    // A heading folded by its summary: only its bar shows, the grip and the
    // controls beside the summary, its documents hidden (two seeded headings,
    // so the grip is drawn).
    name: 'documents admin, a heading folded',
    session: 'coach',
    lane: 'site',
    reach: async (page, scheme) => {
      const a = seedAdminDocument('folded', scheme);
      // A second heading: a heading alone has no grip.
      seedAdminDocument('folded-other', scheme);
      await gotoSettled(page, '/admin/documents');
      const details = page.locator(`#documents-heading-fold-${a.headingId} > details`);
      await details.locator(':scope > summary').click();
      await expect(details).toHaveJSProperty('open', false);
    },
    present: [
      '[data-documents-fold] > details:not([open]) > summary h2',
      '[data-headings-grip]',
      '[id^="documents-heading-rename-"]',
    ],
    cleanup: (scheme) => {
      removeAdminDocument('folded', scheme);
      removeAdminDocument('folded-other', scheme);
    },
  },
  {
    // A page lifted by its grip on the Pages list from the keyboard
    // (pages_drag.js): Space lifts the first page and Down moves the orange
    // bar one place. Escape puts it back, so the menu's order never changes.
    name: 'pages drag bar shown',
    session: 'coach',
    lane: 'site',
    reach: async (page) => {
      await gotoSettled(page, '/admin/pages');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const grip = page.locator('[data-pages-grip]').first();
      await grip.focus();
      await page.keyboard.press('Space');
      await expect(page.locator('#pages-admin-list tr.is-drag-origin')).toBeVisible();
      await page.keyboard.press('ArrowDown');
      await expect(page.locator('body > .pages-drop-bar')).toBeVisible();
    },
    present: ['body > .pages-drop-bar', '#pages-admin-list tr.is-drag-origin', '[data-pages-grip]', '#pages-order-note'],
    undo: async (page) => {
      await page.keyboard.press('Escape');
      await expect(page.locator('body > .pages-drop-bar')).toHaveCount(0);
    },
  },
  {
    // A sponsor lifted by its grip on the Sponsors list from the keyboard
    // (sponsors_drag.js): Space lifts the first Business sponsor and Down
    // moves the orange bar one place. Escape puts it back, so the order on
    // the sponsors page never changes.
    name: 'sponsors drag bar shown',
    session: 'coach',
    lane: 'site',
    reach: async (page) => {
      await gotoSettled(page, '/admin/sponsors');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const grip = page.locator('#sponsors-tier-business [data-sponsors-grip]').first();
      await grip.focus();
      await page.keyboard.press('Space');
      await expect(page.locator('#sponsors-tier-business tr.is-drag-origin')).toBeVisible();
      await page.keyboard.press('ArrowDown');
      await expect(page.locator('body > .sponsors-drop-bar')).toBeVisible();
    },
    present: [
      'body > .sponsors-drop-bar',
      '#sponsors-tier-business tr.is-drag-origin',
      '[data-sponsors-grip]',
      '#sponsors-order-note',
    ],
    undo: async (page) => {
      await page.keyboard.press('Escape');
      await expect(page.locator('body > .sponsors-drop-bar')).toHaveCount(0);
    },
  },
  {
    // The toast area (src/widgets/toast.hpp) holding as many as it shows.
    // Raised in the browser (ntrToast.show), the same element the server draws.
    name: 'three toasts shown',
    session: 'signed out',
    lane: 'site',
    reach: async (page) => {
      await gotoSettled(page, '/');
      for (const words of ['Saved.', 'Added Sam.', 'Published the page.']) await raiseToast(page, words);
      await holdToasts(page);
      await expect(page.locator('#toast-list .toast:not([hidden])')).toHaveCount(3);
    },
    present: ['#toasts .toast:nth-child(3)', '#toasts .toast:nth-child(3) .toast-dismiss button'],
  },
  {
    // A server toast without JavaScript: drawn with the page a form post
    // returns (the contact form's confirmation), its X a submit.
    name: 'a toast without JavaScript, after the contact form sends',
    session: 'signed out',
    lane: 'site',
    scripted: false,
    posted: true,
    reach: async (page, scheme) => {
      await page.goto('/contact');
      await page.fill('#contact-name', `A11y toast ${scheme}`);
      await page.fill('#contact-email', `a11y-toast${E2E_SENDER_DOMAIN}`);
      await page.fill('#contact-body', 'A toast drawn with the page.');
      await page.waitForTimeout(3500);
      await page.locator('main .button-primary').click();
      await expect(page.locator('#toast-list .toast')).toHaveCount(1);
    },
    present: ['#toast-list .toast .toast-text', '#toast-list .toast .toast-dismiss button'],
  },
  {
    // Dynamic updates: a card another browser added, drawn by a tick with its
    // tint (.board-card-updated, the board-updated role). The other browser is
    // the coach's own second context, so nobody's bell changes, and the view is
    // the coach's /tasks/mine. The tint is the browser's to take off after two
    // seconds, and a scan takes longer, so it is held on (holdTint) and the
    // ticks stopped once it is drawn.
    name: '/tasks/mine with a card another browser added, tinted',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await gotoSettled(page, '/tasks/mine');
      await holdTint(page, 'board-card-updated');
      const title = liveTaskTitle('tinted', scheme);
      liveTaskIds.set(`tinted ${scheme}`, await asCoachElsewhere(page, (other) => createOwnTask(other, title)));
      await expect(page.locator('.board-card.board-card-updated', { hasText: title })).toBeVisible(LIVE_TICK);
      await holdLiveTicks(page);
    },
    present: ['.board-card.board-card-updated', '.board-card.board-card-updated a.card-title'],
    undo: async (page, scheme) => archiveLiveTask(page, `tinted ${scheme}`),
  },
  {
    // The quick look's note when its task was changed elsewhere since it
    // opened (#quick-look-changed, a polite region, and Reload).
    name: 'the quick look with its task changed elsewhere',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const id = await openLiveQuickLook(page, 'changed', scheme);
      await asCoachElsewhere(page, async (other) => {
        await gotoSettled(other, `/tasks/${id}`);
        await setForm(other, [['#task-editor-description', 'Changed in another browser.']]);
        await clickSettled(other, '#save-task');
        await expectToastContaining(other, 'Saved.');
      });
      await expect(page.locator('#quick-look-changed')).toHaveText(
        'This task was changed since you opened it. Reload it to see the change.',
        LIVE_TICK,
      );
    },
    present: ['#board-dialog #quick-look-changed', '#board-dialog #quick-look-reload'],
    undo: async (page, scheme) => archiveLiveTask(page, `changed ${scheme}`),
  },
  {
    // ...and archived elsewhere: the note and its Close.
    name: 'the quick look with its task archived elsewhere',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      const id = await openLiveQuickLook(page, 'archived', scheme);
      await asCoachElsewhere(page, async (other) => {
        await gotoSettled(other, `/tasks/${id}`);
        await archiveTask(other);
      });
      await expect(page.locator('#quick-look-archived')).toHaveText(
        'This task was archived since you opened it.',
        LIVE_TICK,
      );
    },
    present: ['#board-dialog #quick-look-archived', '#board-dialog #quick-look-archived-close'],
  },
  {
    // An account another browser created, drawn in the open Accounts search
    // by a tick with its tint (.account-row-updated, the account-updated role),
    // held on for the scan as the board's is.
    name: '/admin/accounts with a row another browser added, tinted',
    session: 'admin',
    lane: 'accounts',
    reach: async (page, scheme) => {
      const username = liveAccount('row', scheme);
      await deleteAccountIfPresent(page, username);
      await gotoSettled(page, `/admin/accounts/find/${username}`);
      await holdTint(page, 'account-row-updated');
      await asAdmin(page, (admin) => createAccount(admin, username, username, 'Student'));
      await expect(accountRow(page, username)).toHaveClass(/account-row-updated/, LIVE_TICK);
      await holdLiveTicks(page);
    },
    present: ['tr.account-row.account-row-updated', 'tr.account-row.account-row-updated .account-manage-button'],
    undo: async (page, scheme) => deleteAccountIfPresent(page, liveAccount('row', scheme)),
  },
  {
    // Manage open on an account another browser deleted: the note and Close
    // in place of the sections.
    name: '/admin/accounts, Manage on an account deleted elsewhere',
    session: 'admin',
    lane: 'accounts',
    reach: async (page, scheme) => {
      const username = liveAccount('deleted', scheme);
      await deleteAccountIfPresent(page, username);
      await createAccount(page, username, username, 'Student');
      await openManagePopup(page, username);
      await asAdmin(page, (admin) => deleteAccountIfPresent(admin, username));
      await expect(page.locator('#account-manage-deleted')).toHaveText('This account was deleted.', LIVE_TICK);
    },
    present: [`${ACCOUNT_DIALOG} #account-manage-deleted`, `${ACCOUNT_DIALOG} #account-manage-deleted-close`],
  },
  {
    // Manage still showing the claim link it made, which a browser of its own
    // has since used: "This link has been used." under it.
    name: '/admin/accounts, Manage with its claim link used elsewhere',
    session: 'admin',
    lane: 'accounts',
    reach: async (page, scheme) => {
      const username = liveAccount('used', scheme);
      await deleteAccountIfPresent(page, username);
      await createAccount(page, username, username, 'Student');
      await openManagePopup(page, username);
      await clickSettled(page, `${ACCOUNT_DIALOG} .new-claim-link`);
      const claim = ((await page.locator('#claim-link').textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
      expect(claim).toMatch(CLAIM_LINK);
      const claimer = await page.context().browser()!.newContext();
      try {
        await claimAccount(await claimer.newPage(), claim, A11Y_BELL_STUDENT_PASSWORD);
      } finally {
        await claimer.close();
      }
      await expect(page.locator('#claim-link-used')).toHaveText('This link has been used.', LIVE_TICK);
    },
    present: [`${ACCOUNT_DIALOG} #claim-link-used`, `${ACCOUNT_DIALOG} #claim-link`],
    undo: async (page, scheme) => deleteAccountIfPresent(page, liveAccount('used', scheme)),
  },
  {
    // Task search (spec 2026-12-17-checklists-copy-search-design.md, Part 3):
    // the board filtered in place by a word held only by the checklist
    // task's item; the other columns say "No matching tasks.".
    name: 'the board searched, in place',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await checklistTaskPath(page, scheme);
      await gotoSettled(page, '/tasks');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#board-search').pressSequentially('Gaffer');
      await expect(page.locator('#board-search-status')).not.toBeEmpty();
    },
    present: ['#board-search', '#board-search-status:not(:empty)', '.board-column-empty:visible'],
  },
  {
    name: 'the board searched with no match',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks/find/zqnomatch');
    },
    present: ['.board-no-match-text'],
  },
  {
    name: 'the archive searched',
    session: 'coach',
    lane: 'tasks',
    reach: async (page, scheme) => {
      await ensureArchivedSearchTask(page, scheme);
      await gotoSettled(page, '/tasks/archive/find/archived');
    },
    present: ['#archive-search', '[id^="archive-found-"]', '#archive-search-status:not(:empty)'],
  },
  {
    name: 'the archive searched with no match',
    session: 'coach',
    lane: 'tasks',
    reach: async (page) => {
      await gotoSettled(page, '/tasks/archive/find/zqnomatch');
    },
    present: ['#archive-no-match'],
  },
  {
    name: 'the board search without scripts',
    session: 'coach',
    lane: 'tasks',
    scripted: false,
    reach: async (page) => {
      await gotoSettled(page, '/tasks');
      await expect(page.locator('#board-search-submit')).toBeVisible();
    },
    present: ['#board-search', '#board-search-submit'],
  },
  {
    name: 'the archive search without scripts',
    session: 'coach',
    lane: 'tasks',
    scripted: false,
    reach: async (page) => {
      await gotoSettled(page, '/tasks/archive');
      await expect(page.locator('#archive-search-submit')).toBeVisible();
    },
    present: ['#archive-search-submit'],
  },
  // "documents page, empty" is not here: a parent with nothing to open is
  // global state that documents.spec.ts changes from another worker. It is
  // scanned by the serial-after-all project (empty-documents.spec.ts).
  //
  // The EMPTY inbox is not here: "no unhandled messages" is global state that
  // the other workers change at any moment. It is scanned by the
  // serial-after-all project (e2e/serial-after-all/), which runs alone after
  // every other spec.
  //
  // "At a glance empty" is not here either: the shared server's seeded content
  // and media fixtures always leave something to do, by design. It is scanned
  // by specs/glance-empty.spec.ts, against a server of its own that has
  // nothing to do.
];

// The dynamic-update states (spec 2026-12-15-dynamic-updates-design.md): a
// tick within the board's and Accounts' five seconds, its round trip and the
// page holding still.
const LIVE_TICK = { timeout: 20_000 };

// The tasks those states make, per state and scheme, for their undo().
const liveTaskIds = new Map<string, string>();

function liveTaskTitle(what: string, scheme: Scheme): string {
  return `A11y live ${what} (${scheme}) ${randomUUID().slice(0, 8)}`;
}

function liveAccount(what: string, scheme: Scheme): string {
  return `e2e-a11y-live-${what}-${scheme}`;
}

// The same coach in a browser of its own: a change made there is another
// browser's to the page under scan (the tick draws any change this tab did not
// make), and it notifies nobody.
async function asCoachElsewhere<T>(page: Page, work: (other: Page) => Promise<T>): Promise<T> {
  const context = await page.context().browser()!.newContext({ storageState: a11yCoachStateFile });
  try {
    return await work(await context.newPage());
  } finally {
    await context.close();
  }
}

// A task assigned to the coach, made in the New task popup; its id.
// An archived task of this scheme, made once and reused: "A11y archived search".
async function ensureArchivedSearchTask(page: Page, scheme: Scheme): Promise<void> {
  const title = `A11y archived search (${scheme})`;
  await gotoSettled(page, '/tasks/archive/find/archived');
  if ((await page.locator('[id^="archive-found-"]', { hasText: title }).count()) > 0) {
    return;
  }
  const id = await createOwnTask(page, title);
  await gotoSettled(page, `/tasks/${id}`);
  await archiveTask(page);
}

async function createOwnTask(page: Page, title: string): Promise<string> {
  await gotoSettled(page, '/tasks');
  await openNewTaskPopup(page);
  await addAssignee(page, a11yCoachCredentials.username, '#task-assignees');
  await submitForm(page, [['#task-title', title]], '#task-create');
  await expect(page.locator('#board-dialog')).toBeHidden();
  await expectToast(page, 'Created.');
  const href = await page.locator('.board-card', { hasText: title }).locator('a.card-title').getAttribute('href');
  const id = new URL(href!, page.url()).pathname.match(/\/tasks\/(\d+)$/)?.[1];
  expect(id, `no task id in the ${title} card's href`).toBeTruthy();
  return id!;
}

// A task of the coach's own, opened in the quick look over /tasks/mine; its id.
async function openLiveQuickLook(page: Page, what: string, scheme: Scheme): Promise<string> {
  const title = liveTaskTitle(what, scheme);
  const id = await createOwnTask(page, title);
  liveTaskIds.set(`${what} ${scheme}`, id);
  await gotoSettled(page, '/tasks/mine');
  await clickSettled(page, page.locator('.board-card', { hasText: title }).locator('a.card-title'));
  await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
  await waitForDomQuiet(page);
  return id;
}

async function archiveLiveTask(page: Page, key: string) {
  const id = liveTaskIds.get(key);
  liveTaskIds.delete(key);
  if (id === undefined) return;
  await gotoSettled(page, `/tasks/${id}`);
  await archiveTask(page);
}

// Keeps `cls` on every element that has had it from now on: a tick's tint is
// taken off by the browser after two seconds, and a scan in two palettes
// takes longer than that. Only the class the server drew is held.
async function holdTint(page: Page, cls: string) {
  await page.evaluate((name) => {
    const held = new WeakSet<Element>();
    new MutationObserver((records) => {
      document.querySelectorAll(`.${name}`).forEach((el) => held.add(el));
      for (const record of records) {
        const el = record.target as Element;
        if (record.type === 'attributes' && held.has(el) && !el.classList.contains(name)) el.classList.add(name);
      }
    }).observe(document.body, { subtree: true, childList: true, attributes: true, attributeFilter: ['class'] });
  }, cls);
}

// Per scheme, because each state runs once per scheme against one server.
function inboxFixtureName(what: string, scheme: Scheme): string {
  return `E2E A11y Inbox ${what} ${scheme}`;
}

function inboxRow(page: Page, name: string) {
  return page
    .locator('table.admin-table tbody tr')
    .filter({ has: page.getByRole('link', { name: messageLinkName(name) }) })
    .first();
}

async function chooseTheme(page: Page, choice: 'dark' | 'light') {
  await gotoSettled(page, '/');
  await page.locator(`.site-footer [data-theme-choice="${choice}"]`).click();
  await expect(page.locator('html')).toHaveAttribute('data-theme', choice);
  await waitForDomQuiet(page);
}

function readBootstrapClaimPath(): string {
  const output = readFileSync(a11yAdminClaimLinkFile, 'utf8');
  const match = output.match(CLAIM_LINK);
  if (!match) {
    throw new Error(`e2e: no claim link in --create-admin output:\n${output}`);
  }
  return match[0];
}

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

// The checklist states' task (spec 2026-12-17-checklists-copy-search-design.md):
// one per scheme, A11y checklists (<scheme>), holding the checklist "Packing"
// with a ticked item, an unticked one and one of the longest a checklist item
// may be (200 characters). Made through the board's New task popup and the
// panel's own controls, in a scripted browser of the coach's own (an
// unscripted state's page cannot drive the popup), the first time a state
// asks for it; read off /tasks/mine after that. Assigned to the coach, so it
// is never one of the shared board's unassigned tasks.
const CHECKLIST_NAME = 'Packing';
const CHECKLIST_TICKED = 'Gaffer tape';
const CHECKLIST_UNTICKED = 'Zip ties';
const CHECKLIST_LONG = `Spare battery ${'charged, labelled and strapped down '.repeat(6)}`.slice(0, 200);

function checklistTaskTitle(scheme: Scheme): string {
  return `A11y checklists (${scheme})`;
}

function checklistTaskCard(page: Page, scheme: Scheme) {
  return page.locator('.board-card', { hasText: checklistTaskTitle(scheme) }).locator('a.card-title');
}

async function checklistTaskPath(page: Page, scheme: Scheme): Promise<string> {
  const title = checklistTaskTitle(scheme);
  await gotoSettled(page, '/tasks/mine');
  const found = await checklistTaskCard(page, scheme).count();
  expect(found, `more than one ${title} card on /tasks/mine`).toBeLessThanOrEqual(1);
  if (found === 0) {
    await asCoachElsewhere(page, async (maker) => {
      await gotoSettled(maker, '/tasks/mine');
      await openNewTaskPopup(maker);
      await addAssignee(maker, a11yCoachCredentials.username, '#task-assignees');
      await submitForm(maker, [['#task-title', title]], '#task-create');
      await expect(maker.locator('#board-dialog')).toBeHidden();
      await expectToast(maker, 'Created.');
      await gotoSettled(maker, await cardPath(maker, scheme));
      await maker.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(maker, '#checklist-add-open');
      const name = maker.locator('#checklist-add-name');
      await expect(name).toBeFocused();
      await name.fill(CHECKLIST_NAME);
      await name.press('Enter');
      await expectToast(maker, `Added the checklist “${CHECKLIST_NAME}”.`);
      const cid = await checklistIdOn(maker);
      await maker.locator(`#checklist-${cid}-new`).fill([CHECKLIST_TICKED, CHECKLIST_UNTICKED, CHECKLIST_LONG].join('\n'));
      await clickSettled(maker, `#checklist-${cid}-add`);
      // Added items wait for Save changes (checklist polish, decision 1).
      await expect(maker.locator(`#checklist-${cid}-items > li.checklist-item-pending-row`)).toHaveCount(3);
      await clickSettled(maker, '#save-task');
      await expectToast(maker, 'Saved.');
      await expect(maker.locator(`#checklist-${cid}-items > li[data-checklist-item]`)).toHaveCount(3);
      await maker
        .locator(`#checklist-${cid}-items > li`, { hasText: CHECKLIST_TICKED })
        .locator('input[type="checkbox"]')
        .check();
      await expect(maker.locator(`#checklist-${cid}-count`)).toHaveText('1 of 3');
    });
    await gotoSettled(page, '/tasks/mine');
  }
  return cardPath(page, scheme);
}

async function cardPath(page: Page, scheme: Scheme): Promise<string> {
  const href = await checklistTaskCard(page, scheme).getAttribute('href');
  const found = href === null ? undefined : new URL(href, page.url()).pathname;
  expect(found, `no task path on the ${checklistTaskTitle(scheme)} card`).toMatch(/^\/tasks\/\d+$/);
  return found!;
}

// The "Packing" checklist's id on the page now showing its task.
async function checklistIdOn(page: Page, scope = ''): Promise<string> {
  const block = page.locator(`${scope} .checklist`.trim(), {
    has: page.locator('.checklist-name', { hasText: CHECKLIST_NAME }),
  });
  const cid = (await block.first().getAttribute('id'))?.match(/^checklist-(\d+)$/)?.[1];
  expect(cid, `no id on the ${CHECKLIST_NAME} checklist`).toBeTruthy();
  return cid!;
}

// The checklist task's page, loaded, with the panel's scripts in place.
async function openChecklistTask(page: Page, scheme: Scheme): Promise<string> {
  await gotoSettled(page, await checklistTaskPath(page, scheme));
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  return checklistIdOn(page);
}

// The fixture task's own path, read off the board rather than carried in a
// module-level variable.
//
// Not a stylistic preference. Playwright discards the worker after ANY failure
// and runs the remaining tests in a fresh one, which re-imports this module —
// so a path stashed by the fixture test above is an empty string for every
// test that runs after the first failure, and each of them then fails on a
// cause that has nothing to do with the one that started it. The board knows
// the path; ask it.
async function fixtureTaskPath(page: Page): Promise<string> {
  await gotoSettled(page, '/tasks');
  // A real <a> with an internal-path href (board_view.cpp's build_card), so
  // the path is readable without clicking anything. .first() because a
  // worker restart can re-run a fixture and leave two cards with this title.
  const card = page.locator('.board-card', { hasText: FIXTURE_TASK }).locator('.card-title').first();
  await expect(card).toBeVisible();
  const href = await card.getAttribute('href');
  expect(href, `no href on the ${FIXTURE_TASK} card`).toBeTruthy();
  return new URL(href!, page.url()).pathname;
}

// The fixture task's quick look, opened from the board as a member opens it:
// a page load first (a popup reached only through an Ajax update never meets
// the page-load hazards), then a plain click on the card's title.
async function openFixtureQuickLook(page: Page) {
  await gotoSettled(page, '/tasks');
  await clickSettled(page, page.locator('.board-card', { hasText: FIXTURE_TASK }).locator('.card-title').first());
  await expect(page.locator('#board-dialog')).toBeVisible();
  await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
  await waitForDomQuiet(page);
}

// Takes the attachment reachAttachmentsPage planted off the board again, the
// way a coach does: Remove, then the confirmation's action. Rows are told
// apart by the fixture's own file name, so another worker's files stay.
async function removeFixtureAttachment(page: Page) {
  await gotoSettled(page, '/admin/media/tasks');
  const row = page.locator('.attachment-review-row', { hasText: A11Y_STATE_ATTACHMENT });
  for (let left = await row.count(); left > 0; left--) {
    await clickSettled(page, row.first().locator('button[id^="attachment-remove-"]'));
    await clickSettled(page, '#attachment-review-confirm button[id$="-action"]');
    await expect(row).toHaveCount(left - 1);
  }
}

const A11Y_STATE_ATTACHMENT = 'a11y-state-attachment.txt';

// /admin/media/tasks with at least one live task's attachment on it: one is
// attached to the fixture task (a text file; the two /admin/media/tasks
// states' `undo` removes it again) the first time no row offers a quick
// look.
async function reachAttachmentsPage(page: Page) {
  await gotoSettled(page, '/admin/media/tasks');
  if ((await page.locator('a[data-in-place][id^="attachment-task-"]').count()) === 0) {
    await gotoSettled(page, await fixtureTaskPath(page));
    await readyToComment(page);
    await page.locator('.attachment-form input[type="file"]').setInputFiles({
      name: A11Y_STATE_ATTACHMENT,
      mimeType: 'text/plain',
      buffer: Buffer.from('An a11y state fixture.', 'utf8'),
    });
    await clickSettled(page, '#attachment-submit');
    await expect(page.locator('.attachment', { hasText: A11Y_STATE_ATTACHMENT })).toBeVisible({
      timeout: 20_000,
    });
    await gotoSettled(page, '/admin/media/tasks');
  }
  await expect(page.locator('a[data-in-place][id^="attachment-task-"]').first()).toBeVisible();
  await waitForDomQuiet(page);
}

// The id of this file's own task type on /tasks/settings, adding it through
// the Add a type popup the first time. Left on the settings screen.
const A11Y_TYPE = 'A11y state type';
async function settingsTypeId(page: Page): Promise<string> {
  await gotoSettled(page, '/tasks/settings');
  const row = page.locator('#tasks-settings-types tbody tr', { hasText: A11Y_TYPE }).first();
  if ((await row.count()) === 0) {
    await clickSettled(page, '#tasks-settings-add-type');
    await expect(page.locator('#type-dialog')).toBeVisible();
    await submitForm(page, [['#type-form-name', A11Y_TYPE], ['#type-form-hex', '#2e9e6b']], '#type-form-save');
    await expect(row).toBeVisible();
  }
  const id = (await row.getAttribute('id'))!.replace('tasks-settings-type-', '');
  expect(id).toMatch(/^\d+$/);
  return id;
}

// Creates a task through the board's own New task popup and returns its
// editor's own path (not its id — every caller below only ever navigates
// back to it). Used only by the three blocking states: each needs tasks
// nothing else in this file touches, per those states' own comments on why
// FIXTURE_TASK is not the right target for a blocker link.
async function createTask(page: Page, title: string): Promise<string> {
  await gotoSettled(page, '/tasks');
  await openNewTaskPopup(page);
  await submitForm(page, [['#task-title', title]], '#task-create-open');
  // "Create and open" sets the internal path straight to the new task's own
  // editor — a client-side path change Wt applies over the existing
  // session, not a full navigation — so this waits for THAT to land rather
  // than trusting the click alone. Identical reasoning to tasks.spec.ts's
  // own createTask, and to group 3's beforeAll fixture there.
  await waitForDomQuiet(page);
  await expect(page.locator('.task-editor')).toBeVisible();
  return new URL(page.url()).pathname;
}

// ── The fixtures ─────────────────────────────────────────────────────────
//
// Its own bootstrap administrator and its own single-use claim link, for the
// reason playwright.config.ts spells out at a11yAdminCredentials: spec files
// run in separate worker processes against ONE shared server with no ordering
// between them, so reaching for another file's account or its saved storage
// state is a race that fails whichever way it falls.
//
// serial + retries: 0. A claim link works exactly once, so a retry would
// re-run the claim against an already-spent link and fail on a cause that has
// nothing to do with the failure that triggered it.
//
// Tagged @setup: playwright.config.ts runs it in the `setup` project, before
// `main` starts, because the sweep's lanes run in other workers at once and
// every one of them needs the accounts this writes. `main` leaves it out.
test.describe('a11y state fixtures', { tag: '@setup' }, () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('provisions a coach, a task, and an unread notification', async ({ page, context }, testInfo) => {
    // A claim, an account create, a second claim, two sign-ins, a task and two
    // comments. The suite's 30s default was budgeted for "load a page, assert
    // an h1".
    test.setTimeout(150_000);
    const pageErrors: string[] = [];
    const recordErrors = (who: string, p: Page) => {
      p.on('pageerror', (error) => pageErrors.push(`${who} pageerror: ${error.message}`));
      p.on('console', (message) => {
        if (message.type() === 'error') pageErrors.push(`${who} console: ${message.text()}`);
      });
    };
    // When this fixture fails every state below fails with it, so its own
    // failure must name its cause: a trace of each context, kept only on a
    // failure, and every page error from both. (Started by hand: a
    // test.use({ trace }) inside a describe would force a new worker.)
    recordErrors('admin', page);
    await context.tracing.start({ screenshots: true, snapshots: true });
    let adminDone = false;
    try {
      // spentAfterPendingIsClaimed: this fixture is the suite's worst exposure
      // to the claim race — two single-use claims, two contexts and a dozen Wt
      // round trips, against one server shared with two other workers — and when
      // it loses, all six accessibility sweeps below go down with it. It is
      // provisioning, not a test of the claim screen. See ../claim-flow.ts.
      await claimAccount(page, readBootstrapClaimPath(), a11yAdminCredentials.password, {
        spentAfterPendingIsClaimed: true,
      });
      await signIn(page, a11yAdminCredentials);
      const coachClaimPath = await createAccount(page, a11yCoachCredentials.username, a11yCoachCredentials.username, 'Coach');

      // Claimed in its own context, signed out, exactly as a real member would.
      const coachContext = await context.browser()!.newContext();
      await coachContext.tracing.start({ screenshots: true, snapshots: true });
      const coachPage = await coachContext.newPage();
      recordErrors('coach', coachPage);
      let coachDone = false;
      let taskPath = '';
      try {
        await claimAccount(coachPage, coachClaimPath, a11yCoachCredentials.password, {
          spentAfterPendingIsClaimed: true,
        });
        await signIn(coachPage, a11yCoachCredentials);
        await expect(coachPage.getByRole('link', { name: 'Site admin' })).toBeVisible();

        // The task, created BY THE COACH — which is what makes the coach a
        // watcher of it (task_db::create's consider_auto_watch on create;
        // watch_on_create defaults true), and therefore what makes the admin's
        // comment below land in the coach's notification panel.
        await gotoSettled(coachPage, '/tasks');
        await openNewTaskPopup(coachPage);
        await submitForm(coachPage, [['#task-title', FIXTURE_TASK]], '#task-create-open');
        // "Create and open" sets the internal path straight to the new task's own
        // editor — a client-side path change applied over the existing session,
        // not a navigation — so this waits for THAT rather than trusting the click.
        await waitForDomQuiet(coachPage);
        await expect(coachPage.locator('.task-editor')).toBeVisible();
        taskPath = new URL(coachPage.url()).pathname;

        // The coach's own comment, so the thread is non-empty and carries an Edit
        // button the state sweep can press.
        //
        // The assertion names the comment's OWN TEXT rather than checking the
        // thread is non-empty, and that is a fix rather than a flourish: submitForm
        // resolves when the click is dispatched, not when the server has answered
        // it, and this hook goes on to close the context — which cancels whatever
        // is still in flight. The first run of this fixture lost the admin's
        // comment below exactly that way, and a "the thread has at least one row"
        // assertion passed anyway, because the coach's comment was already in it.
        //
        // The post is sent only once the page can take it (readyToComment), and
        // its acknowledgement is the server's own: post() rebuilds an EMPTY
        // comment box only when the comment was stored.
        await readyToComment(coachPage);
        await submitForm(coachPage, [['#comment-body', COACH_COMMENT]], '#comment-post');
        await expect(coachPage.locator('#comment-body')).toHaveValue('');
        await expect(coachPage.getByText(COACH_COMMENT)).toBeVisible();

        // The timeline states' task: dated inside TIMELINE_WINDOW and assigned
        // to the admin, made in the New task popup.
        await gotoSettled(coachPage, '/tasks');
        await openNewTaskPopup(coachPage);
        await addAssignee(coachPage, a11yAdminCredentials.username, '#task-assignees');
        await submitForm(
          coachPage,
          [
            ['#task-title', TIMELINE_TASK],
            ['#task-start', '2032-03-02'],
            ['#task-end', '2032-03-05'],
          ],
          '#task-create',
        );
        await expect(coachPage.locator('#board-dialog')).toBeHidden();
        await expectToast(coachPage, 'Created.');

        // Saved AFTER the fixture work, so nothing below re-signs this account in
        // — the per-username sign-in limiter caps attempts at ten, process-wide
        // and outliving a session, and this file's sweep has six states to run.
        await coachContext.storageState({ path: a11yCoachStateFile });
        coachDone = true;
      } finally {
        if (coachDone) {
          await coachContext.tracing.stop();
        } else {
          const tracePath = testInfo.outputPath('coach-trace.zip');
          await coachContext.tracing.stop({ path: tracePath });
          await testInfo.attach('coach-trace', { path: tracePath, contentType: 'application/zip' });
        }
        await coachContext.close();
      }

      // The admin comments on the coach's task: a DIFFERENT actor on a task the
      // coach watches, which is the only way an unread notification exists for
      // the coach at all (unread_for excludes a viewer's own actions).
      await gotoSettled(page, taskPath);
      await readyToComment(page);
      await submitForm(page, [['#comment-body', ADMIN_COMMENT]], '#comment-post');
      await expect(page.locator('#comment-body')).toHaveValue('');
      // By its own text — see the coach's comment above for what a weaker
      // assertion here cost.
      await expect(page.getByText(ADMIN_COMMENT)).toBeVisible();

      // For "members list with an attendance number field": a student row, and
      // this admin holding edit_attendance — granted to themselves, the way an
      // admin grants it to anyone — so the field renders. The coach the other
      // states sign in as is left without it.
      await createAccount(page, A11Y_STUDENT, A11Y_STUDENT, 'Student');
      await allowAttendanceEditing(page, a11yAdminCredentials.username);

      // The review states' draft author, a student who drafts.
      await createAccount(page, A11Y_REVIEW_AUTHOR, A11Y_REVIEW_AUTHOR, 'Student');
      const authorId = await openManagePage(page, A11Y_REVIEW_AUTHOR);
      await clickSettled(page, `#content-drafter-switch-${authorId}`);
      await expect(manageStatus(page)).toContainText('can now draft site content.');

      // A parent, for the documents states: claimed and signed in in a
      // context of its own, and saved, so nothing after signs it in again.
      const parentClaimPath = await createAccount(
        page,
        a11yParentCredentials.username,
        a11yParentCredentials.username,
        'Parent',
      );
      const parentContext = await context.browser()!.newContext();
      try {
        const parentPage = await parentContext.newPage();
        recordErrors('parent', parentPage);
        await claimAccount(parentPage, parentClaimPath, a11yParentCredentials.password, {
          spentAfterPendingIsClaimed: true,
        });
        await signIn(parentPage, a11yParentCredentials);
        await expect(parentPage.locator('#member-documents')).toHaveText('Documents');
        await parentContext.storageState({ path: a11yParentStateFile });
      } finally {
        await parentContext.close();
      }

      // Last, for the same reason the coach's is: nothing after this signs the
      // admin in again.
      await context.storageState({ path: a11yAdminStateFile });
      adminDone = true;
    } finally {
      if (adminDone) {
        await context.tracing.stop();
      } else {
        const tracePath = testInfo.outputPath('admin-trace.zip');
        await context.tracing.stop({ path: tracePath });
        await testInfo.attach('admin-trace', { path: tracePath, contentType: 'application/zip' });
      }
      if (pageErrors.length > 0) {
        await testInfo.attach('page errors', { body: pageErrors.join('\n'), contentType: 'text/plain' });
      }
    }
  });
});

// A task page that will take a comment: upgraded, with no popup still
// closing over it, and holding still.
//
// A full load (the admin's gotoSettled) renders plain HTML first, and a post
// clicked before Wt's upgrade has bound the button reaches nothing. The save
// bar's Revert changes… is built by ui::scripted_slot ON that upgrade, so its being
// in the document says the page's handlers are bound. "Create and open" (the
// coach's) closes the New task popup and changes the path in one response,
// and the browser's report of that close is a second round trip after it:
// so no dialog may still be open, and the document must have stopped moving.
async function readyToComment(page: Page) {
  await expect(page.locator('.task-editor')).toBeVisible();
  await expect(page.locator('#task-revert')).toBeAttached();
  await expect(page.locator('dialog[open]')).toHaveCount(0);
  await expect(page.locator('#comment-post')).toBeEnabled();
  await waitForDomQuiet(page);
}

// ── The sweep ────────────────────────────────────────────────────────────

test.describe('accessibility, by page state', () => {
  // retries: 0, and deliberately NOT serial. A scan that fails is a finding,
  // not a flake to be retried away: it is reported, and the lane carries on.
  // (The fixture group above runs in the `setup` project, so a retry here no
  // longer re-runs it; it once did, claiming a spent link a second time.)
  // Serial mode is refused: one flake would report every remaining scan in its
  // lane as "did not run", and a run that silently skipped the accessibility
  // gate looks almost exactly like a green one.
  //
  // Parallel, by lane (see Lane above): each lane is a 'default' group, its
  // states one after another in one worker (a failure restarts the worker and
  // the lane carries on, as the whole sweep used to), and the lanes run side by
  // side. Each state runs in both colour schemes, one after the other.
  test.describe.configure({ mode: 'parallel', retries: 0 });

  // Both colour schemes, as in a11y.spec.ts. test.use() would not reach these
  // pages: openFor() builds its own context, and a context built by hand takes
  // none of the file's `use` options. So the scheme is passed to it, and
  // runState() checks it actually took before scanning.
  for (const lane of LANES) {
    test.describe(`${lane} lane`, () => {
      test.describe.configure({ mode: 'default', retries: 0 });

      for (const state of states.filter((s) => s.lane === lane)) {
        for (const scheme of ['light', 'dark'] as const satisfies readonly Scheme[]) {
          test(`${state.name} has no accessibility violations (${scheme})`, async ({ browser }) => {
            const { context, page } = await openFor(browser, state.session, scheme, state.scripted ?? true, state.phone ?? false);

            try {
              await runState(state, page, scheme);
            } finally {
              // Server-side fixtures come back out even when the scan failed: this
              // suite shares one server across parallel workers, and a state left
              // planted changes what every OTHER spec sees on that screen.
              try {
                await state.undo?.(page, scheme);
              } finally {
                state.cleanup?.(scheme);
                await context.close();
              }
            }
          });
        }
      }
    });
  }
});

async function runState(state: PageState, page: Page, scheme: Scheme) {
  await state.reach(page, scheme);

  // toBeVisible(), NOT .not.toHaveCount(0) — and the difference is the
  // whole point of this loop rather than a nicety. The notification
  // panel's rows exist inside the CLOSED panel too: they are built in the
  // constructor and merely hidden, so an existence check would pass over a
  // display:none subtree, which is precisely the failure these assertions
  // exist to prevent. That state is saved today by its own reach()
  // asserting the panel visible, but a future entry copied from this
  // pattern would get no protection at all.
  //
  // Consequence for anyone adding a state: `present[]` must name elements
  // that are genuinely on screen in it. A control that is deliberately
  // present-but-hidden belongs in reach()'s own assertions, not here.
  for (const selector of state.present) {
    await expect(
      page.locator(selector).first(),
      `${state.name}: ${selector} is not visible, so scanning it proves nothing`,
    ).toBeVisible();
  }

  expect(
    !state.posted || state.scripted === false,
    `${state.name}: posted: true only means something with scripted: false (the snapshot is what takes the keep-alive refresh out)`,
  ).toBe(true);
  if (state.scripted === false) {
    await scanUnscripted(page, state, scheme);
    return;
  }
  await expectScheme(page, state.palette ?? scheme);
  await scanPage(page, `${state.name} (${scheme})`);
}

// Axe runs IN the page, asynchronously, and a context with JavaScript off
// never settles its promise ("Resulting promise was garbage collected"), so a
// page that only an unscripted browser sees is scanned as a snapshot: the
// document exactly as that browser holds it (a <details> it opened included),
// with every <script> removed, loaded into a scripted page of the same size
// and scheme under a <base> of the real address so its stylesheets and fonts
// load. No script of the site's runs there, so nothing upgrades it and
// html[data-scripted] is never set: what axe reads is what the visitor got.
async function scanUnscripted(page: Page, state: PageState, scheme: Scheme) {
  let html = (await page.content()).replace(/<script\b[\s\S]*?<\/script>/gi, '');
  if (state.posted) {
    const keepAlive = '<meta http-equiv="refresh" content="200">';
    expect(html, `${state.name}: no Wt keep-alive refresh to take out; is it really posted?`).toContain(keepAlive);
    html = html.replace(keepAlive, '');
  }
  html = html.replace(/<head([^>]*)>/i, `<head$1><base href="${page.url()}">`);
  const viewer = await page.context().browser()!.newContext({
    colorScheme: scheme,
    viewport: page.viewportSize() ?? undefined,
  });
  try {
    const snapshot = await viewer.newPage();
    await snapshot.setContent(html, { waitUntil: 'load' });
    for (const selector of state.present) {
      await expect(
        snapshot.locator(selector).first(),
        `${state.name}: ${selector} is not visible in the snapshot, so scanning it proves nothing`,
      ).toBeVisible();
    }
    await expectScheme(snapshot, state.palette ?? scheme);
    await scanPage(snapshot, `${state.name} (${scheme})`);
  } finally {
    await viewer.close();
  }
}

async function openFor(browser: Browser, session: Session, scheme: Scheme = 'light', scripted = true, phone = false) {
  // The state file is written by the fixture test above, at the END of its
  // work. When that test fails, all six coach states fail here instead — and
  // they used to fail with an ENOENT raised from inside browser.newContext(),
  // whose stack points at this line and names a path, saying nothing about the
  // test that was supposed to produce it. Six identical stack traces pointing
  // at the wrong file is an hour of investigation every time it happens.
  //
  // This does NOT make the gate optional: it still fails, loudly, six times.
  // It only says which failure to read first.
  const stateFiles: Partial<Record<Session, string>> = {
    coach: a11yCoachStateFile,
    admin: a11yAdminStateFile,
    parent: a11yParentStateFile,
  };
  const stateFile = stateFiles[session];
  if (stateFile !== undefined && !existsSync(stateFile)) {
    throw new Error(
      `e2e: the a11y fixture did not run — no ${session} storage state at ` +
        `${stateFile}. ` +
        `This is a CONSEQUENCE, not the failure: read "provisions a coach, a task, and an ` +
        `unread notification" in the beforeAll-style fixture test above, which writes this ` +
        `file as its last act. Nothing here was scanned, and nothing here is broken.`,
    );
  }

  const context = await browser.newContext({
    colorScheme: scheme,
    javaScriptEnabled: scripted,
    ...(phone ? { viewport: { width: 390, height: 844 }, hasTouch: true, isMobile: true } : {}),
    ...(stateFile !== undefined ? { storageState: stateFile } : {}),
  });
  if (!scripted) markUnscripted(context);
  return { context, page: await context.newPage() };
}

// Review Focus 3: a tooltip must stay inside a 320px viewport, not run off
// it. The bounding box is what matters — a max-width rule can be satisfied by
// a box that is still positioned off-screen. (This was the staff envelope's,
// until the coach cards' email became a visible text link with no tooltip.)
const TOOLTIP_LINK = 'a.external-link[href="https://www.firstinspires.org/"]';

test('an external link tooltip stays inside a 320px viewport', async ({ page }) => {
  await page.setViewportSize({ width: 320, height: 640 });
  await gotoSettled(page, '/resources');
  const link = page.locator(TOOLTIP_LINK).first();
  await link.focus();
  await page.keyboard.press('Shift');
  const tip = link.locator('.icon-tooltip');
  await expect(tip).toBeVisible();
  const box = await tip.boundingBox();
  expect(box).not.toBeNull();
  expect(box!.x).toBeGreaterThanOrEqual(0);
  expect(box!.x + box!.width).toBeLessThanOrEqual(320);
  const scrollWidth = await page.evaluate(() => document.documentElement.scrollWidth);
  expect(scrollWidth).toBeLessThanOrEqual(320);
});

// Review Focus 5: under Windows high contrast the tooltip keeps a visible
// border and icons stay visible. Axe does not evaluate forced-colors rendering
// (it reads the authored colours, #ded7f0 on white, and reports a contrast
// failure the browser never paints), so this is deliberately NOT an entry in
// the `states` registry: that scan has zero exclusions and would be red for a
// reason that is not real. This reads the computed style instead.
async function expectForcedColoursSafe(page: Page, control: string) {
  await page.emulateMedia({ forcedColors: 'active' });
  const link = page.locator(control).first();
  await link.focus();
  await page.keyboard.press('Shift');
  const tip = link.locator('.icon-tooltip');
  await expect(tip).toBeVisible();
  const border = await tip.evaluate((el) => {
    const cs = getComputedStyle(el);
    return { style: cs.borderTopStyle, width: parseFloat(cs.borderTopWidth) };
  });
  expect(border.style, `${control} tooltip border`).not.toBe('none');
  expect(border.width, `${control} tooltip border`).toBeGreaterThan(0);

  const icon = link.locator('svg').first();
  await expect(icon).toBeVisible();
  const paint = await icon.evaluate((el) => {
    const opaque = (c: string) => !/^rgba\(.*,\s*0\)$/.test(c) && c !== 'transparent';
    // The colour the icon sits on: the nearest opaque ancestor background,
    // else the system Canvas colour that forced-colors paints beneath the page.
    // The page's own backgrounds are transparent, so the fallback is a probe
    // painted with the system Canvas keyword, which the browser resolves.
    const probe = document.createElement('div');
    probe.style.backgroundColor = 'Canvas';
    document.body.appendChild(probe);
    let bg = getComputedStyle(probe).backgroundColor;
    probe.remove();
    for (let n: Element | null = el.parentElement; n; n = n.parentElement) {
      const c = getComputedStyle(n).backgroundColor;
      if (opaque(c)) { bg = c; break; }
    }
    const cs = getComputedStyle(el);
    return { stroke: cs.stroke, color: cs.color, bg };
  });
  // Stroke is currentColor, so it must be the forced text colour and must not
  // be the colour of what it is drawn on (an icon that vanishes into Canvas).
  // A transparent bg would make the next comparison pass vacuously.
  expect(paint.bg, `${control}: ${JSON.stringify(paint)}`).toMatch(/^rgb\(/);
  expect(paint.stroke, JSON.stringify(paint)).toBe(paint.color);
  expect(paint.stroke, JSON.stringify(paint)).not.toBe(paint.bg);
}

test('under forced colours an external link tooltip has a border and its icon contrasts with Canvas', async ({ page }) => {
  await gotoSettled(page, '/resources');
  await expectForcedColoursSafe(page, TOOLTIP_LINK);
});

test('under forced colours the bell tooltip has a border and its icon contrasts with Canvas', async ({ browser }) => {
  const { context, page } = await openFor(browser, 'coach');
  try {
    await gotoSettled(page, '/');
    await expectForcedColoursSafe(page, '#notification-toggle');
  } finally {
    await context.close();
  }
});

// WCAG 1.4.13's "dismissible": Escape hides the tooltip that is SHOWING,
// without moving focus, and the dismissal lasts until the person has left the
// control both ways (focus and pointer). resources/js/tooltip.js is the whole
// of this; with it not loaded, every assertion after the first Escape fails.
// Not a `states` entry: a dismissed tooltip is an absence, and axe has
// nothing to say about an element that is not shown.
test('Escape dismisses a keyboard-focused tooltip until focus leaves the control', async ({ page }) => {
  await gotoSettled(page, '/resources');
  const link = page.locator(TOOLTIP_LINK).first();
  const tip = link.locator('.icon-tooltip');
  await link.focus();
  await page.keyboard.press('Shift');
  await expect(tip).toBeVisible();

  await page.keyboard.press('Escape');
  await expect(tip).toBeHidden();
  await expect(link).toBeFocused();

  // A pointer passing over and off the still-focused control must not undo a
  // keyboard dismissal.
  await link.hover();
  await expect(tip).toBeHidden();
  await page.mouse.move(0, 0);
  await expect(tip).toBeHidden();
  await expect(link).toBeFocused();

  // Leaving and coming back is a new visit: the tooltip shows again.
  await page.keyboard.press('Tab');
  await expect(link).not.toBeFocused();
  await page.keyboard.press('Shift+Tab');
  await expect(link).toBeFocused();
  await expect(tip).toBeVisible();
});

// The reviewer's repro. A mouse click focuses the bell WITHOUT :focus-visible,
// so the bell's tooltip is hidden once the pointer moves off it, while the
// hovered external link's is the one on screen. Escape must hide that one.
test('Escape dismisses the hovered tooltip, not the hidden one of the focused control', async ({ browser }) => {
  const { context, page } = await openFor(browser, 'coach');
  try {
    await gotoSettled(page, '/resources');
    const bell = page.locator('#notification-toggle');
    const panel = page.locator('#notification-panel');
    await clickSettled(page, bell);
    await expect(panel).toBeVisible();
    await clickSettled(page, bell);
    await expect(panel).toBeHidden();
    await expect(bell).toBeFocused();

    const link = page.locator(TOOLTIP_LINK).first();
    const tip = link.locator('.icon-tooltip');
    await link.hover();
    await expect(tip).toBeVisible();
    await expect(bell.locator('.icon-tooltip')).toBeHidden();

    await page.keyboard.press('Escape');
    await expect(tip).toBeHidden();
    await expect(bell).toBeFocused();

    // Pointer off and back on: a new visit for the link.
    await page.mouse.move(0, 0);
    await link.hover();
    await expect(tip).toBeVisible();
  } finally {
    await context.close();
  }
});

// The contrast gate checks DECLARED pairs, not what an element is painted
// with: an email link drawn in $text-link (the pair computed for white) on the
// staff card's $surface passes the gate and is still the wrong pair. Pin the
// painted colours to $pair-link-surface's, resolved through the same custom
// properties the gate reads.
test('the staff email link is painted with the link pair computed for its card', async ({ page }) => {
  await gotoSettled(page, '/frc');
  const paint = await page.locator('.staff-email').first().evaluate((el) => {
    const resolve = (prop: 'color' | 'backgroundColor', value: string) => {
      const probe = document.createElement('div');
      probe.style[prop] = value;
      document.body.appendChild(probe);
      const resolved = getComputedStyle(probe)[prop];
      probe.remove();
      return resolved;
    };
    return {
      color: getComputedStyle(el).color,
      card: getComputedStyle(el.closest('.staff-card')!).backgroundColor,
      fg: resolve('color', 'var(--pair-link-surface-fg)'),
      bg: resolve('backgroundColor', 'var(--pair-link-surface-bg)'),
      plainLink: resolve('color', 'var(--pair-link-fg)'),
    };
  });
  // The two link colours must differ, or this test could not tell them apart.
  expect(paint.fg, JSON.stringify(paint)).not.toBe(paint.plainLink);
  expect(paint.card, JSON.stringify(paint)).toBe(paint.bg);
  expect(paint.color, JSON.stringify(paint)).toBe(paint.fg);
});

// The member links carry aria-current the way the main nav's do — the only
// non-visual signal of where the visitor already is — and lose it on an
// internal navigation away, within the same session.
test('the member area marks Tasks as the current page on /tasks, and clears it on leaving', async ({ browser }) => {
  const { context, page } = await openFor(browser, 'coach');
  try {
    await gotoSettled(page, '/tasks');
    const tasks = page.getByRole('navigation', { name: 'Member' }).getByRole('link', { name: 'Tasks' });
    await expect(tasks).toHaveAttribute('aria-current', 'page');

    await clickSettled(page, page.locator('#site-nav').getByRole('link', { name: 'FRC' }).first());
    await expect(page).toHaveURL(/\/frc$/);
    await expect(tasks).toHaveAttribute('aria-current', 'false');

    await clickSettled(page, tasks);
    await expect(page).toHaveURL(/\/tasks$/);
    await expect(tasks).toHaveAttribute('aria-current', 'page');
  } finally {
    await context.close();
  }
});
