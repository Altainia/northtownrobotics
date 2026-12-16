import { test, expect, type Browser, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import { scanBothSchemes } from '../axe-scan';

import {
  studentCredentials,
  studentStateFile,
  taskCoachCredentials,
  taskCoachStateFile,
  tasksAdminClaimLinkFile,
  tasksAdminCredentials,
  tasksAdminStateFile,
} from '../playwright.config';
import {
  answerLeave,
  clickSettled,
  gotoSettled,
  holdLiveTicks,
  markUnscripted,
  nativeDialogs,
  setForm,
  submitForm,
  waitForDomQuiet,
  type FormEntry,
  expectTabAt,
} from '../wt-helpers';
import { accountId, createAccount, deleteAccountIfPresent, manageStatus, openManagePage } from '../accounts';
import { freshMembers, newContext } from '../fresh-member';
import { claimAccount } from '../claim-flow';
import { addAssignee, archiveTask, openNewTaskPopup, openTaskMenu, unarchiveTask } from '../task-board';
import { expectTabsKeepTheirBoxesOnHover } from '../tab-hover';
import { expectTabKeepsPlace, furthestScroll, letScrollSettle, watchScroll } from '../scroll-watch';
import { deleteContactMessages, messageLinkName, submitContactMessage } from '../contact-fixtures';
import { expectToast, expectToastContaining } from '../toasts';

// NOTE ON STRUCTURE, following admin.spec.ts's own header comment: this file
// is four independent groups, and only the second is serial. A single serial
// chain over the whole file would mean one flake anywhere reports every axe
// scan below as "did not run" — a run that silently skipped the entire
// accessibility gate looks almost exactly like a green one, which is the
// specific failure admin.spec.ts records discovering the hard way.
//
//   1. the signed-out /tasks 404        — needs nothing at all
//   2. fixture accounts                 — SERIAL (single-use claim links)
//   3. the board, populated, as a coach — needs only group 2; populates its
//                                          own screens in beforeAll, exactly
//                                          as admin.spec.ts's accessibility
//                                          group does
//   4. a student                        — needs only group 2
//
// **The fixtures are the deliverable, not the scans.** An empty board passes
// axe trivially — docs/known-issues.md records that exact hole for the
// tier-2 renderers, closed only once the fixtures were populated. Every axe
// test below asserts real content is on screen before scanning it.

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;

// A 1x1 transparent PNG, identical to global-setup.ts's own fixture pixel and
// admin.spec.ts's UPLOAD_FIXTURE_PNG — real PNG magic bytes, which is what
// media::sniff() (attachment_guard's own type check, run on the BYTES, never
// the filename) needs to accept it as an image regardless of what the
// uploading test names the file.
const FIXTURE_PNG = Buffer.from(
  'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==',
  'base64',
);

// A 4x4 WebP from libvips (VP8 with an EXIF block, which the upload strips):
// real WebP bytes, which media::sniff and shrink_image need.
const FIXTURE_WEBP = Buffer.from(
  'UklGRvgAAABXRUJQVlA4WAoAAAAIAAAAAwAAAwAAVlA4IBgAAAAwAQCdASoEAAQAAUAmJaQAA3AA/twQAABFWElGugAAAEV4aWYAAElJKgAIAAAABgASAQMAAQAAAAEAAAAaAQUAAQAAAFYAAAAbAQUAAQAAAF4AAAAoAQMAAQAAAAIAAAATAgMAAQAAAAEAAABphwQAAQAAAGYAAAAAAAAAOGMAAOgDAAA4YwAA6AMAAAYAAJAHAAQAAAAwMjEwAZEHAAQAAAABAgMAAKAHAAQAAAAwMTAwAaADAAEAAAD//wAAAqAEAAEAAAAEAAAAA6AEAAEAAAAEAAAAAAAAAA==',
  'base64',
);

type Credentials = { username: string; password: string };

// Someone to mention: created with the other two but never claimed or signed
// in, so no test counts their bell (a mention of the student would land in
// the bell the student's notification tests count, and a self-mention is not
// a mention at all).
const mentionedCredentials: Credentials = { username: 'e2e-task-mentioned', password: '' };

function readTasksBootstrapClaimPath(): string {
  const output = readFileSync(tasksAdminClaimLinkFile, 'utf8');
  const match = output.match(CLAIM_LINK);
  if (!match) {
    throw new Error(`e2e: no claim link in --create-admin output:\n${output}`);
  }
  return match[0];
}

// Reaches a task's editor by clicking its card from the board — an
// internal-path navigation, rather than a fresh gotoSettled() straight to
// /tasks/<id>.
//
// Originally REQUIRED, not merely tidier, and found the hard way:
// comment_thread.cpp's build_post_form() used to tag its own container
// <form> inside Wt's page-level global form. A page.on('pageerror')
// listener during this task's own development caught the fresh-load half of
// it directly — a FRESH ajax session's bootstrap script
// (window.WtLoadWidgetTree) threw reproducibly while wiring up a task
// editor that already had a comment thread: "TypeError: Cannot set
// properties of null (setting 'onfocus')", because the nested <form>'s own
// id was never a real DOM node for that handler to attach to. That throw
// aborted the rest of the SAME script, silently dropping whatever
// client-side wiring the script had not reached yet — observed concretely
// as a Save button that accepted a real click but never issued a request,
// with the failure surfacing much later as a plain timeout on an unrelated
// assertion. An internal-path click from an ALREADY-ajax-active session
// never calls WtLoadWidgetTree at all (that function runs exactly once, at
// bootstrap), so it never tripped this.
//
// Fixed in comment_thread.cpp as of this task (the <form> tag is gone; see
// build_post_form()'s own comment for the full mechanism and the SECOND,
// distinct crash the same tag caused on a rebuild), so a direct
// gotoSettled() would work here too now. Kept anyway: reaching a page by
// clicking, where cheap, is this suite's own stated preference, and it
// costs nothing now that it is no longer load-bearing.
//
// Since the quick look, a plain click on a card's title opens the task in the
// board's popup rather than its page, so this follows the title's href: the
// callers want the task page itself.
async function openTaskByTitle(page: Page, title: string) {
  await gotoSettled(page, '/tasks');
  const href = await page.locator('.board-card', { hasText: title }).locator('.card-title').getAttribute('href');
  expect(href, `no href on the ${title} card`).toBeTruthy();
  await gotoSettled(page, new URL(href!, page.url()).pathname);
  await waitForDomQuiet(page);
  await expect(page.locator('.task-editor')).toBeVisible();
}

// The bell's unread count, from the toggle's whole text: its visually hidden
// name ("Notifications: 3 unread", or "No unread notifications" at 0), with
// the aria-hidden numeral and the tooltip beside it. Not the accessible name
// itself, which Playwright offers only as an assertion (toHaveAccessibleName),
// and the name's words are the only "<n> unread" in that text.
async function bellCount(page: Page): Promise<number> {
  const text = (await page.locator('#notification-toggle').textContent()) ?? '';
  const m = /(\d+) unread/.exec(text);
  return m ? Number(m[1]) : 0;
}

// Review tasks notify every coach and admin of each drafter's Submit for
// review (draft changes and review spec, "Review on the task board"), from
// whichever spec submits alongside this file, at any moment. For an account
// on no other task (the tasks admin), that is the whole of its bell: every
// unread notification must be on a "Review: " task, and once those are
// marked read it has none. Retried as a whole, so a review arriving between
// the mark and the checks is marked too; a notification on any other task
// fails it every time.
async function expectNoUnreadButReviews(page: Page, checks: () => Promise<void>) {
  await expect(async () => {
    await gotoSettled(page, '/notifications');
    for (const title of await page.locator('.notification-task-link').allTextContents()) {
      expect(title).toMatch(/^Review: /);
    }
    const markAll = page.locator('#notifications-mark-all');
    if ((await markAll.count()) > 0) {
      await clickSettled(page, markAll);
    }
    await checks();
  }).toPass({ timeout: 60_000 });
}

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

// ── 1. The signed-out 404 ────────────────────────────────────────────────

test.describe('the signed-out 404', () => {
  test('/tasks is not disclosed to a signed-out visitor', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    // A 404, not a 403 and not a sign-in prompt: both of those disclose that
    // the surface exists, the same rule /admin and /claim/<unknown> already
    // follow. This is the ONLY coverage try_tasks_path's capability refusal
    // gets — it needs a live application to route a request, so no unit
    // test can reach it (Task 6's own report says this outright rather than
    // claiming coverage it does not have).
    await expect(page.locator('h1')).toHaveText('Page not found');
  });
});

// ── 2. Fixture accounts ──────────────────────────────────────────────────

// A dedicated bootstrap administrator and its own single-use claim link —
// see tasksAdminCredentials in playwright.config.ts for why this is not
// admin.spec.ts's cmsAdminCredentials. Two spec files racing for one claim
// link fails whichever way the race falls, and different spec files run in
// different worker processes against the one shared server, with no
// ordering guarantee between them.
test.describe('fixture accounts', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('provisions a task-board coach and a student through the accounts panel', async ({
    page,
    context,
  }) => {
    await claimAccount(page, readTasksBootstrapClaimPath(), tasksAdminCredentials.password);
    await signIn(page, tasksAdminCredentials);
    await expect(page.getByRole('link', { name: 'Site admin' })).toBeVisible();

    // Saved now, before this context goes on to create the coach and student
    // accounts below — none of THOSE actions touch the admin's own cookie, so
    // snapshotting here is safe, and it is what lets the "zero unread
    // notifications" fixture (tasksAdminStateFile) exist without a second
    // sign-in spending more of the per-username attempt budget.
    await context.storageState({ path: tasksAdminStateFile });

    const claims: Record<string, string> = {};
    let previous = '';

    for (const [who, roleLabel] of [
      [taskCoachCredentials, 'Coach'],
      [studentCredentials, 'Student'],
      [mentionedCredentials, 'Student'],
    ] as Array<[Credentials, string]>) {
      // A fresh load per account, deliberately — admin.spec.ts's identical
      // step records why: a create-then-rebuild response lands in pieces,
      // and typing the second username straight after the first account's
      // summary appears races that half-applied update.
      const path = await createAccount(page, who.username, who.username, roleLabel);
      expect(path, 'each account must get its own claim link').not.toBe(previous);
      claims[who.username] = path;
      previous = path;
    }

    // Claimed in their own contexts, signed out, exactly as a real member
    // would.
    for (const who of [taskCoachCredentials, studentCredentials]) {
      const fresh = await context.browser()!.newContext();
      const freshPage = await fresh.newPage();
      await claimAccount(freshPage, claims[who.username], who.password);
      await fresh.close();
    }

    // The student's session, saved once for group 4 to reuse.
    const studentContext = await context.browser()!.newContext();
    const studentPage = await studentContext.newPage();
    await signIn(studentPage, studentCredentials);
    // A student is not a coach: no accounts panel, the same capability
    // boundary admin.spec.ts's mentor fixture pins for /admin.
    await expect(studentPage.getByRole('link', { name: 'Manage accounts' })).toHaveCount(0);
    await expect(studentPage.getByRole('link', { name: 'Site admin' })).toHaveCount(0);
    await studentContext.storageState({ path: studentStateFile });
    await studentContext.close();

    // The coach's session, saved once for group 3 to reuse. The per-username
    // sign-in limiter caps attempts at ten and is process-wide, so signing
    // in fresh for every test in that group would spend a budget this
    // fixture was never meant to touch.
    const coachContext = await context.browser()!.newContext();
    const coachPage = await coachContext.newPage();
    await signIn(coachPage, taskCoachCredentials);
    await expect(coachPage.getByRole('link', { name: 'Site admin' })).toBeVisible();
    await coachContext.storageState({ path: taskCoachStateFile });
    await coachContext.close();
  });
});

// ── 3. The board, populated, as a coach ──────────────────────────────────

test.describe('the board, signed in as a coach', () => {
  // retries: 0, matching 'fixture accounts' above and for the identical
  // reason: a retried test here re-runs THIS describe's own beforeAll in a
  // fresh worker, against the SAME already-seeded server — duplicating
  // every fixture task beforeAll creates ("Dated and assigned" ends up
  // matching two, then three, board-cards across repeated retries).
  // Reproduced directly while developing this file's own fixtures; see
  // this task's own report. mode: 'serial' so one failure here skips the
  // rest of THIS group rather than running them against whatever
  // partially-duplicated state a retry would otherwise have left behind.
  test.describe.configure({ mode: 'serial', retries: 0 });
  test.use({ storageState: taskCoachStateFile });

  // Set by beforeAll, read by the dedicated task-editor axe scan below.
  let linkedTaskPath = '';

  // Set by beforeAll, read by the comment-thread axe scan and the
  // /attachment/ over-the-wire tests below. The focus-after-post keyboard
  // test reaches the same task by title instead (openTaskByTitle), not by
  // URL — see that helper's own comment for why a fresh gotoSettled()
  // straight to a task editor's URL, immediately followed by an
  // INTERACTION, is unsafe once the task carries a comment thread. A
  // read-only visit (axe scanning the DOM as rendered, never clicking
  // anything afterward) has no such hazard — confirmed directly: axe
  // reported a false "region" violation on the skip-link specifically when
  // this same task was reached via an internal-path click instead of a
  // fresh load, with zero violations either way once the load is a genuine
  // gotoSettled(). See this task's own report for the comparison.
  let commentTaskPath = '';
  // The archived fixture's own path. Held for the axe scan below, which must
  // reach it by a direct load rather than by clicking the archive's link —
  // see that test's comment.
  let archivedTaskPath = '';
  let imageWithAltUrl = '';
  let imageNoAltUrl = '';
  let nonImageUrl = '';

  test.beforeAll(async ({ browser }) => {
    // This hook's own timeout, not the whole file's (test.setTimeout() inside
    // a hook scopes to that hook) — the 30s default was sized for the
    // original five-task fixture; the comment/notification/attachment/purge
    // fixture below adds a full account create-and-delete cycle, four
    // comment round trips and three real uploads on top of it.
    test.setTimeout(120_000);
    const page = await browser.newPage({ storageState: taskCoachStateFile });

    // A task type, so the border-only colour treatment is on screen for
    // every scan below, and the settings screen's own type list is
    // non-empty when it gets scanned.
    await gotoSettled(page, '/tasks/settings');
    await clickSettled(page, '#tasks-settings-add-type');
    await expect(page.locator('#type-dialog')).toBeVisible();
    await submitForm(
      page,
      [
        ['#type-form-name', 'Mechanical'],
        ['#type-form-hex', '#8b0000'],
      ],
      '#type-form-save',
    );
    // Wait for the add's OWN announcement before navigating: createTask's
    // first step is a hard navigation, which cancels a click Wt's client has
    // not sent yet. See docs/known-issues.md, "A click followed immediately
    // by a hard navigation is a race".
    await expectToastContaining(page, 'Type added.');

    async function createTask(title: string): Promise<string> {
      await gotoSettled(page, '/tasks');
      await openNewTaskPopup(page);
      await submitForm(page, [['#task-title', title]], '#task-create-open');
      // "Create and open" sets the internal path straight to the new task's
      // own editor — a client-side path change Wt applies over the existing
      // session, not a full navigation, so this waits for THAT to land
      // rather than trusting the click alone.
      await waitForDomQuiet(page);
      await expect(page.locator('.task-editor')).toBeVisible();
      return page.url();
    }

    // Fills the editor's fields and saves — and, unlike a plain submitForm
    // call, waits for the save's own round trip to land before returning.
    // submitForm's click resolves as soon as the click event is dispatched,
    // not once the server has answered it, and every caller here follows a
    // save with a hard navigation (moveTo's gotoSettled) that would cancel
    // an in-flight request outright. Caught directly: the very first run of
    // this fixture never recorded an "edited" history event at all, because
    // the save that would have produced one had been cancelled by the move
    // that immediately followed it.
    async function saveTaskEditor(entries: FormEntry[]) {
      await submitForm(page, entries, '#save-task');
      await expectToastContaining(page, 'Saved.');
    }

    // Clicking Save straight after typing lands the field's first blur in
    // the same browser tick as the click, which Wt's client batches into ONE
    // request: a raw capture of that POST once showed
    // `task-editor-description=` empty at the top level, with the text only
    // inside the batched change event's own parameters, so the save read an
    // empty description and still said "Saved.". So the change round trip is
    // waited for first: the server names the field in the save bar's status
    // (refresh_unsaved, on the field's changed()) only once it has heard it.
    async function saveTaskDescription(description: string) {
      await setForm(page, [['#task-editor-description', description]]);
      await page.keyboard.press('Tab');
      await expect(page.locator('#task-unsaved')).toContainText('Description');
      await clickSettled(page, '#save-task');
      await expectToastContaining(page, 'Saved.');
    }

    async function moveTo(title: string, destinationLabel: string) {
      await gotoSettled(page, '/tasks');
      const card = page.locator('.board-card', { hasText: title });
      await clickSettled(page, card.locator('.card-move-slot > button'));
      await clickSettled(page, card.locator('.card-move-menu button', { hasText: destinationLabel }));
      // Every caller follows a move with a hard navigation; wait for the
      // move's own announcement (board_view.cpp's perform_move) first — same
      // race as the add-type step above.
      await expectToastContaining(page, `${title} moved to ${destinationLabel}.`);
    }

    // A card the keyboard tests further down are free to move without ever
    // emptying the "To do" column the axe scans below need populated.
    // Created FIRST, deliberately: every task lands in "To do" on creation
    // (board_view.cpp's perform_create hard-codes status::todo), ties within
    // a column sort by id ascending, and this is the lowest id on the board
    // — so it is `.board-card` first() on the page until a keyboard test
    // moves it elsewhere.
    await createTask('Keyboard move fixture');

    // Column 1, To do — stays exactly as created: no dates, no assignee.
    await createTask('Undated, unassigned');

    // Column 2, In progress — dated, typed, and assigned to the coach.
    // "With and without dates" and "with and without assignees" both need a
    // positive example, not only the negative one above.
    await createTask('Dated and assigned');
    // The assignee first, on its own round trip (the picker's "Add a
    // person…"), then the fields and Save in one submission.
    await addAssignee(page, taskCoachCredentials.username);
    await saveTaskEditor([
      ['#task-editor-start-date', '2026-03-01'],
      ['#task-editor-end-date', '2026-03-10'],
      ['#task-editor-type', { option: 'Mechanical' }],
    ]);
    await moveTo('Dated and assigned', 'In progress');

    // Column 3, Review — a markdown link in the DESCRIPTION, not the title:
    // titles render TextFormat::Plain (board_view.cpp's build_card, and the
    // comment on why), so a link typed into one would show as literal
    // brackets, never an anchor. The description goes through
    // content::markdown_to_html, and is what both axe and the dedicated
    // editor scan below actually need populated.
    const linkedTaskUrl = await createTask('Has a linked description');
    await saveTaskDescription('See the drawing: [reference](https://grabcad.com/model).');
    linkedTaskPath = new URL(linkedTaskUrl).pathname;
    await moveTo('Has a linked description', 'Review');

    // Column 4, Done.
    await createTask('Finished last week');
    await moveTo('Finished last week', 'Done');

    // ── The comment thread, attachments, and the notification chain ───────
    //
    // One task, doing three jobs at once: comment_thread's own axe scan
    // needs a THREAD, never an empty one — docs/known-issues.md's tier-2 axe
    // hole (an empty renderer passes trivially and proves nothing) is fully
    // available here too, closed the same way Task 17 closed it there:
    // populate first, then scan. The /attachment/ over-the-wire tests below
    // need real ids to request. And notifications_view::verb_phrase renders
    // eight `kind` values; before this task only two ("commented",
    // "mentioned") had ever been exercised.
    //
    // "archived" is produced further down, through the editor's own
    // Archive button — the real app path, not a direct database write. That
    // was not true when this fixture was first written: archiving had
    // data-layer support and no screen, so neither kind was reachable at
    // all.
    //
    // "unarchived" is now produced too, by the unarchive test below — but it
    // still reaches nobody's notification list, and so still does not
    // exercise verb_phrase's branch for it: the coach performs that restore,
    // and unread_for excludes a viewer's own actions. Reaching it needs a
    // second account watching the task across the restore.
    commentTaskPath = new URL(await createTask('Comment and notification fixture')).pathname;

    // Assigning the student writes them an "assigned" notification, in the
    // save's own transaction, and makes them a watcher (consider_auto_watch on
    // assign, task_db_collab.cpp — watch_on_assign defaults to true), so each
    // step below writes them a row of its own. No sleeps between the steps:
    // a notification is a stored row ordered by its id, not a comparison of
    // second-resolution times against a watermark.
    //
    // "created" notifies nobody: inside create_task's transaction no one
    // watches the task yet (the auto-watch follows the commit), so
    // notifications_view::verb_phrase's "created" branch has no live caller.
    await addAssignee(page, studentCredentials.username);
    await saveTaskEditor([]);

    // A second fixture account, created ONLY to be removed a few steps down
    // — never claimed, never signed in as. auth::user_db::list_users_with_capability
    // does not filter on claimed state, so an unclaimed account is already a
    // real, assignable task-board member the moment it is created — the same
    // account-creation path group 2 used for the coach and student above.
    const purgeUsername = 'e2e-task-purge-target';
    await createAccount(page, purgeUsername, purgeUsername, 'Student');

    // The assignee change and the date both go in ONE save: two SEPARATE
    // saveTaskEditor calls on the same loaded editor, with nothing between
    // them to re-settle on, raced task_editor's own report-then-rebuild
    // response against this file's next round of field-reads — caught
    // directly, as a save that silently reported "Saved." while actually
    // dropping the assignee change back to its pre-save value. One
    // submission is what setForm's own verify-then-submit-immediately
    // discipline is built for.
    await openTaskByTitle(page, 'Comment and notification fixture');
    await addAssignee(page, purgeUsername);
    await saveTaskEditor([['#task-editor-start-date', '2026-05-01']]);

    // A move ("moved") — the coach's own action, so the student (not the
    // coach) is who ends up with the notification.
    await moveTo('Comment and notification fixture', 'In progress');

    // `visibleText` defaults to the posted body, which is right for a plain
    // comment; the markdown-link comment below overrides it, because
    // content::markdown_to_html turns its "[reference](url)" syntax into a
    // real anchor — the raw markdown text never appears in the rendered DOM
    // at all, only "reference" as the link's own text.
    //
    // Reached via a FRESH openTaskByTitle before EVERY single one of these.
    // This USED TO be a required workaround, not tidiness: comment_thread's
    // build_post_form() used to tag its own container <form>, and Wt's
    // server refused the INCREMENTAL client-side instruction that would
    // recreate a <form>-tagged element on an already-rendered widget —
    // confirmed directly via a page.on('pageerror') listener during this
    // task's own development, reproducing "DomElement::createElement():
    // Cannot create custom ('OTHER') element with tag 'form'" server-side
    // and "InvalidCharacterError: Failed to execute 'createElement' … tag
    // name provided ('')" client-side, thrown from inside the SAME response
    // that was rebuilding comment_thread after its FIRST post — aborting
    // every statement after it, including the ones that create and wire
    // #comment-body for the NEXT post. That is fixed now (the <form> tag is
    // gone; see build_post_form()'s own comment), so a second post on the
    // same load would work too. Kept anyway, at essentially no cost: this
    // pattern still exercises the real navigation a member uses, and
    // leaving it in place means these fixtures do not depend on the fix
    // holding forever.
    async function postComment(body: string, visibleText: string = body) {
      await openTaskByTitle(page, 'Comment and notification fixture');
      await submitForm(page, [['#comment-body', body]], '#comment-post');
      await expect(page.locator('.comment-thread').getByText(visibleText, { exact: false }).first()).toBeVisible();
    }

    await postComment('Great work on the mechanism.');
    // A markdown link IN A COMMENT — not the task DESCRIPTION the
    // linkedTaskPath fixture above already covers. comment_thread.cpp runs
    // the identical content::markdown_to_html path, through its OWN
    // TextFormat::XHTML call site (build_comment_row), so an empty thread
    // here would be a real coverage gap, not a redundant one.
    await postComment('Check the drawing: [reference](https://grabcad.com/model).', 'Check the drawing:');
    // A mention: "@<display name>", matched against the roster
    // parse_mentions is given (list_users_with_capability). Fixture accounts
    // are created with display_name === username (group 2, above), so the
    // student's own username is also their mention target.
    await postComment(`@${studentCredentials.username} please look at this.`);
    // Deleted immediately after, so the thread carries a genuine
    // soft-deleted row ("Comment deleted", keeps its place) rather than a
    // hand-picked absence.
    await postComment('This comment will be deleted.');
    await openTaskByTitle(page, 'Comment and notification fixture');
    await clickSettled(
      page,
      page
        .locator('.comment-thread li', { hasText: 'This comment will be deleted.' })
        .locator('[id^="comment-delete-"]'),
    );
    // Delete asks first, in the task page's popup.
    await clickSettled(page, page.locator('#task-confirm [id^="comment-delete-confirm-"][id$="-action"]'));
    // Wait for the delete's OWN round trip before navigating away. clickSettled
    // resolves once the click is dispatched, not once Wt's client has sent it,
    // and the hard navigation below cancels anything still unsent. Wt 4.15's
    // reworked client event queue (queueEvent/encodingEvent in Wt.js) sends a
    // click a few milliseconds later than 4.13 did, and that was enough: the
    // navigation, 35ms after the click, won every time — reproduced
    // deterministically with a11y-states.spec.ts running first, and traced to
    // the click producing no request at all. The in-place "Comment deleted"
    // is perform_delete's own rebuild, so it only appears once the server has
    // handled the click. It is the readiness signal here, not the assertion:
    // the reload below still confirms from a server-rendered document.
    // .comment-deleted, not the words: the confirmation's own question names
    // "Comment deleted" too, and is on the page before the server has deleted
    // anything.
    await expect(page.locator('.comment-thread .comment-deleted')).toBeVisible();
    // A fresh reload to CONFIRM the delete, rather than trusting perform_delete's
    // own in-place rebuild() — see postComment's comment just above for why
    // that rebuild is exactly the unsafe one.
    await openTaskByTitle(page, 'Comment and notification fixture');
    await expect(page.locator('.comment-thread .comment-deleted')).toBeVisible();

    // Two images — one WITH alt text, one WITHOUT, both required by this
    // task's brief, exercising comment_thread.cpp's unconditional
    // alt="" call — and one non-image, all through the real upload control
    // (WFileUpload's own <input type="file">, wherever its Ajax upgrade
    // wraps it — see admin.spec.ts's identical comment on the same widget).
    // Each call opens the task FRESH first, matching postComment's own
    // pattern above — no longer load-bearing (handle_attachment_uploaded()
    // also calls rebuild(), which hit the same now-fixed <form> defect),
    // kept for the same reason postComment's comment gives.
    async function uploadAttachment(
      filename: string,
      mimeType: string,
      buffer: Buffer,
      alt: string,
      isImage: boolean,
    ): Promise<string> {
      await openTaskByTitle(page, 'Comment and notification fixture');
      if (alt) {
        await page.locator('#attachment-alt').fill(alt);
      }
      await page
        .locator('.attachment-form input[type="file"]')
        .setInputFiles({ name: filename, mimeType, buffer });
      await clickSettled(page, '#attachment-submit');
      const figure = page.locator('.attachment', { hasText: filename });
      await expect(figure).toBeVisible({ timeout: 20_000 });
      const src = isImage
        ? await figure.locator('img').getAttribute('src')
        : await figure.locator('a').getAttribute('href');
      expect(src, `no ${isImage ? 'img src' : 'anchor href'} found for attachment "${filename}"`).toBeTruthy();
      return src ?? '';
    }

    imageWithAltUrl = await uploadAttachment(
      'diagram.png',
      'image/png',
      FIXTURE_PNG,
      'A hand-drawn diagram of the intake mechanism.',
      true,
    );
    imageNoAltUrl = await uploadAttachment('photo.png', 'image/png', FIXTURE_PNG, '', true);
    nonImageUrl = await uploadAttachment(
      'notes.txt',
      'text/plain',
      Buffer.from('Fixture attachment content.', 'utf8'),
      '',
      false,
    );

    // The purge: removing the throwaway account through the real accounts
    // panel. purge_assignments_on (installed as auth::user_db's removal
    // hook) deletes its task_assignee row, bumps the task's version, and
    // appends a task_event of type "assignee_purged" with actor_id 0 ("the
    // system") — which is why the coach, who is watching this task as its
    // creator, ends up with an unread notification for their OWN click here:
    // the event's actor is never the coach, so unread_for's "never your own
    // actions" guard does not exclude them.
    // ── "archived" and "unarchived", as the student sees them ────────────
    //
    // Performed by the COACH on the task the student watches, and that is
    // the whole point: unread_for excludes a viewer's own actions, so an
    // archive the student performed themselves would produce nothing for
    // them to read. This is the only way verb_phrase's last two branches
    // reach a real notifications screen.
    //
    // Archived and restored, in that order, leaving the task LIVE — every
    // test above that loads this task expects its comment form and its
    // attachment form to be there.
    await openTaskByTitle(page, 'Comment and notification fixture');
    await archiveTask(page);
    await unarchiveTask(page);

    // ── The archive fixture ───────────────────────────────────────────────
    //
    // Archived LAST, and through the editor's own Archive button rather than
    // a database write, so /tasks/archive has something real to render. The
    // axe scan of an empty archive would pass trivially and prove nothing —
    // the same hole docs/known-issues.md records for the tier-2 renderers.
    //
    // A task of its own, never one of the four column fixtures: archiving
    // removes it from the board, and emptying a column the board's own axe
    // scan needs populated would break that test instead.
    archivedTaskPath = new URL(await createTask('Retired jig')).pathname;
    await archiveTask(page, 'Superseded by the new jig.');

    // A SECOND archived task, for the unarchive test alone. 'Retired jig'
    // cannot serve: three tests above depend on it still being archived, and
    // a test that restores it would break them depending on ordering — the
    // exact coupling this suite's own structure notes warn about.
    await createTask('Temporarily shelved');
    await archiveTask(page);

    await deleteAccountIfPresent(page, purgeUsername);
    expect(await accountId(page, purgeUsername)).toBeNull();

    await page.close();
  });

  test('a task board tab changes the screen in place: the page keeps its place, focus stays on the tab', async ({
    page,
    browser,
  }) => {
    // As the partner reached it: the member area's Tasks link, then the
    // sub-nav, from a scrolled page.
    await page.setViewportSize({ width: 1024, height: 360 });
    await gotoSettled(page, '/');
    await clickSettled(page, 'nav.member-area a[href="/tasks"]');
    await expect(page.locator('#tasks-tab-board')).toHaveAttribute('aria-current', 'page');
    for (const [tab, url] of [
      ['#tasks-tab-timeline', /\/tasks\/timeline$/],
      ['#tasks-tab-board', /\/tasks$/],
      ['#tasks-tab-settings', /\/tasks\/settings$/],
      ['#tasks-tab-board', /\/tasks$/],
    ] as const) {
      await expectTabKeepsPlace(page, tab, url);
    }

    // A Ctrl-click is the browser's: a new tab at the tab's address.
    const here = page.url();
    const [opened] = await Promise.all([
      page.context().waitForEvent('page'),
      page.locator('#tasks-tab-archive').click({ modifiers: ['Control'] }),
    ]);
    await expectTabAt(opened, /\/tasks\/archive$/);
    await opened.close();
    await page.waitForTimeout(500);
    expect(page.url()).toBe(here);

    // Without JavaScript each is a page link that works.
    const plain = await browser.newContext({ javaScriptEnabled: false, storageState: taskCoachStateFile });
    markUnscripted(plain);
    try {
      const plainPage = await plain.newPage();
      await gotoSettled(plainPage, '/tasks');
      await plainPage.locator('#tasks-tab-timeline').click();
      await expect(plainPage).toHaveURL(/\/tasks\/timeline$/);
      await expect(plainPage.locator('#tasks-tab-timeline')).toHaveAttribute('aria-current', 'page');
    } finally {
      await plain.close();
    }
  });

  test('hovering any task board tab leaves every other tab\'s bounding box unchanged', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await expectTabsKeepTheirBoxesOnHover(page, '.tasks-nav');
  });

  test('the populated board has no accessibility violations', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    // Asserted before scanning, not after: a scan of an empty board passes
    // axe trivially and proves nothing, which is the exact hole
    // docs/known-issues.md records for the tier-2 renderers before it was
    // closed.
    await expect(page.locator('.board-card')).not.toHaveCount(0);

    await scanBothSchemes(page, 'the populated board has no accessibility violations');
  });

  test('the populated timeline has no accessibility violations', async ({ page }) => {
    await gotoSettled(page, '/tasks/timeline');
    await expect(page.locator('table caption')).toBeVisible();

    await scanBothSchemes(page, 'the populated timeline has no accessibility violations');
  });

  test('the settings screen has no accessibility violations', async ({ page }) => {
    await gotoSettled(page, '/tasks/settings');
    await expect(page.locator('#tasks-settings-types tbody tr')).not.toHaveCount(0);

    await scanBothSchemes(page, 'the settings screen has no accessibility violations');
  });

  test('the populated archive has no accessibility violations', async ({ page }) => {
    await gotoSettled(page, '/tasks/archive');
    // Asserted before scanning, for the reason the board's own scan states:
    // an empty archive renders one sentence and no list, which passes axe
    // trivially.
    await expect(page.locator('.archive-view li')).not.toHaveCount(0);

    await scanBothSchemes(page, 'the populated archive has no accessibility violations');
  });

  test('an archived task leaves the board and appears in the archive', async ({ page }) => {
    // The behaviour the archive screen exists for, not just "axe is silent":
    // list_tasks(include_archived=false) is what the board renders, so an
    // archived card must be gone from it and findable here instead.
    await gotoSettled(page, '/tasks');
    await expect(page.locator('.board-card', { hasText: 'Retired jig' })).toHaveCount(0);

    await gotoSettled(page, '/tasks/archive');
    const link = page.locator('.archive-task-link', { hasText: 'Retired jig' });
    await expect(link).toBeVisible();

    // And the link goes to the task's own editor, which still opens.
    await clickSettled(page, link);
    await expect(page.locator('#task-editor-title')).toHaveValue('Retired jig');
    // Where the menu now offers the way back.
    await openTaskMenu(page);
    await expect(page.locator('#archive-toggle')).toHaveText('Unarchive this task');
  });

  test('an archived task is read-only, and says so', async ({ page }) => {
    await gotoSettled(page, '/tasks/archive');
    await clickSettled(page, page.locator('.archive-task-link', { hasText: 'Retired jig' }));

    // The notice comes first, before the controls whose absence it explains.
    await expect(page.locator('#task-archived-notice')).toBeVisible();
    // No Save, no comment form, no attachment form — for a coach, who holds
    // every permission the board has.
    await expect(page.locator('#save-task')).toHaveCount(0);
    await expect(page.locator('#comment-post')).toHaveCount(0);
    await expect(page.locator('#attachment-submit')).toHaveCount(0);
    // The title field is present but not editable.
    await expect(page.locator('#task-editor-title')).toBeDisabled();
    // Unarchive is the one thing still on offer.
    await openTaskMenu(page);
    await expect(page.locator('#archive-toggle')).toHaveText('Unarchive this task');
  });

  test('the archiving reason is posted as a comment by the archiver', async ({ page }) => {
    await gotoSettled(page, '/tasks/archive');
    await clickSettled(page, page.locator('.archive-task-link', { hasText: 'Retired jig' }));

    // Written before the flag flipped — which is not cosmetic: an archived
    // task refuses comments, so a reason posted afterwards could not exist.
    await expect(
      page.locator('.comment-thread').getByText('Superseded by the new jig.'),
    ).toBeVisible();
    await expect(page.locator('.activity-comment .activity-byline').first()).toContainText(
      taskCoachCredentials.username,
    );
  });

  test('the frozen archive screen has no accessibility violations on the task itself', async ({
    page,
  }) => {
    // The read-only editor is a different DOM from the live one every other
    // editor scan covers: disabled fields, a notice, and a thread with no
    // forms under it. Scanned on its own for that reason.
    //
    // A direct load, deliberately — NOT the archive screen's own link. That
    // was tried first and reproduced exactly the FALSE axe "region" violation
    // on the site-wide skip-link that the comment-thread scan below already
    // documents: reaching a page by an internal-path click trips it, a
    // genuine gotoSettled() does not, and the skip-link is unrelated to
    // anything on this page. The link itself is exercised by the
    // leaves-the-board test above, which does not scan.
    await gotoSettled(page, archivedTaskPath);
    await expect(page.locator('#task-archived-notice')).toBeVisible();

    await scanBothSchemes(page, 'the frozen archive screen has no accessibility violations on the task itself');
  });

  test('unarchiving restores a task to the board and makes it editable again', async ({ page }) => {
    // The other half of the archive lifecycle, and the half that had no
    // browser exercise at all until now — docs/known-issues.md recorded that
    // gap explicitly.
    await gotoSettled(page, '/tasks/archive');
    const link = page.locator('.archive-task-link', { hasText: 'Temporarily shelved' });
    await expect(link).toBeVisible();
    await clickSettled(page, link);

    // Frozen on arrival.
    await expect(page.locator('#task-archived-notice')).toBeVisible();
    await expect(page.locator('#save-task')).toHaveCount(0);

    await unarchiveTask(page);

    // The freeze lifts in place: the notice goes, and the controls come back
    // without a reload.
    await expect(page.locator('#task-archived-notice')).toHaveCount(0);
    await expect(page.locator('#save-task')).toBeVisible();
    await expect(page.locator('#task-editor-title')).toBeEnabled();
    await expect(page.locator('#comment-post')).toBeVisible();
    // And the menu offers the way back again.
    await openTaskMenu(page);
    await expect(page.locator('#archive-toggle')).toHaveText('Archive this task…');

    // Gone from the archive, back on the board.
    await gotoSettled(page, '/tasks/archive');
    await expect(page.locator('.archive-task-link', { hasText: 'Temporarily shelved' })).toHaveCount(0);
    await gotoSettled(page, '/tasks');
    await expect(page.locator('.board-card', { hasText: 'Temporarily shelved' })).toHaveCount(1);
  });

  test('a task editor has no accessibility violations, and its markdown link renders as a real anchor', async ({
    page,
  }) => {
    await gotoSettled(page, linkedTaskPath);
    // Not just "axe is silent" — the actual behaviour the description field
    // exists for: Markdown in, a real <a href> out, in its Preview.
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await clickSettled(page, '#task-description-preview-tab');
    await expect(page.locator('#task-description-preview .md-preview-body a')).toHaveAttribute(
      'href',
      'https://grabcad.com/model',
    );

    await scanBothSchemes(page, 'a task editor has no accessibility violations, and its markdown link renders as a real anchor');
  });

  test('a Preview pressed before the Ajax upgrade is not left busy, and is asked once the upgrade defines it', async ({
    page,
  }) => {
    await gotoSettled(page, linkedTaskPath);
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    // The state before the upgrade: md_editor.js is loaded, the editor's
    // ntrMdPreview entry (md_editor.cpp's) is not yet defined.
    await page.evaluate(() => {
      const w = window as unknown as { ntrMdPreview: Record<string, unknown>; heldPreview: unknown };
      w.heldPreview = w.ntrMdPreview['task-description-editor'];
      delete w.ntrMdPreview['task-description-editor'];
    });
    await page.locator('#task-description-preview-tab').click();
    const panel = page.locator('#task-description-preview');
    await expect(panel).not.toHaveAttribute('aria-busy', 'true');
    await expect(panel).not.toHaveAttribute('data-md-loading', '');
    // The entry arrives, as the upgrade sends it: the pending Preview is asked.
    await page.evaluate(() => {
      const w = window as unknown as {
        ntrMdPreview: Record<string, unknown>;
        heldPreview: unknown;
        ntrMd: { ready: (id: string) => void };
      };
      w.ntrMdPreview['task-description-editor'] = w.heldPreview;
      w.ntrMd.ready('task-description-editor');
    });
    await expect(page.locator('#task-description-preview .md-preview-body a')).toHaveAttribute(
      'href',
      'https://grabcad.com/model',
    );
    await expect(panel).toHaveAttribute('aria-busy', 'false');
  });

  test('settings can be saved twice across request boundaries, and the audit log stays correct', async ({
    page,
  }) => {
    // The regression this test exists to catch: settings_view's actor-lookup
    // wiring once captured render_context by reference, so the FIRST save
    // worked and a later one — in a genuinely separate request — dereferenced
    // an already-destroyed object (fixed in 526bb9b). Only a real second
    // save across request boundaries reliably reaches that class of bug; a
    // unit fixture cannot, because stack reuse after the first call is
    // nondeterministic. Two real submitForm round trips, not one call twice.
    await gotoSettled(page, '/tasks/settings');

    const toggleId = '#tasks-settings-allow_abandon';
    const before = await page.locator(toggleId).isChecked();

    // toHaveCount is a polling assertion; a one-shot .count() read here would
    // be a race of its own, since the live region can still be showing
    // "Settings saved." from the FIRST save at the exact moment the SECOND
    // save's own response is still in flight — the text alone does not
    // prove which save produced it.
    const logRows = page.locator('#tasks-settings-log tbody tr');
    const already = await logRows.count();
    await submitForm(page, [[toggleId, { checked: !before }]], '#tasks-settings-save');
    await expectToastContaining(page, 'Permissions saved.');
    await expect(logRows).toHaveCount(already + 1);

    await submitForm(page, [[toggleId, { checked: before }]], '#tasks-settings-save');
    await expectToastContaining(page, 'Permissions saved.');
    await expect(logRows).toHaveCount(already + 2);
    await expect(page.locator('#tasks-settings-log summary')).toHaveText(`Change log (${already + 2})`);

    // The log itself stays legible after the second save, not just present:
    // newest first, the change in words, and who made it.
    await page.locator('#tasks-settings-log summary').click();
    const newest = logRows.first();
    await expect(newest).toContainText('Members may remove themselves from a task:');
    await expect(newest).toContainText(before ? 'Not allowed → Allowed' : 'Allowed → Not allowed');
    await expect(newest).not.toContainText('allow_abandon');
  });

  test('Save permissions is disabled until a box changes', async ({ page }) => {
    await gotoSettled(page, '/tasks/settings');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const save = page.locator('#tasks-settings-save');
    const toggle = page.locator('#tasks-settings-allow_abandon');
    const before = await toggle.isChecked();
    await expect(save).toBeDisabled();
    await expect(save).toHaveText('Save permissions');

    await toggle.setChecked(!before);
    await expect(save).toBeEnabled();
    await clickSettled(page, save);
    await expectToast(page, 'Permissions saved.');
    await expect(save).toHaveText('Saved ✓');
    await expect(save).toBeDisabled();
    await expect(page.locator('#tasks-settings-permissions-heading')).toBeFocused();

    // Put back, which is a change again.
    await toggle.setChecked(before);
    await expect(save).toBeEnabled();
    await expect(save).toHaveText('Save permissions');
    await clickSettled(page, save);
    await expect(save).toHaveText('Saved ✓');
    await gotoSettled(page, '/tasks/settings');
    await expect(page.locator('#tasks-settings-allow_abandon')).toBeChecked({ checked: before });
  });

  test('Save type is disabled until the type form changes', async ({ page }) => {
    // A name of its own, and deleted however the test ends, so a failed run
    // leaves nothing in Board settings for the next one to trip over.
    const name = `E2E Save Type ${Date.now()}`;
    let id: string | undefined;
    try {
      await gotoSettled(page, '/tasks/settings');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const dialog = page.locator('#type-dialog');
      const save = page.locator('#type-form-save');

      await clickSettled(page, '#tasks-settings-add-type');
      await expect(dialog).toBeVisible();
      await expect(save).toBeDisabled();
      await expect(save).toHaveText('Add type');
      await page.locator('#type-form-name').pressSequentially(name);
      await expect(save).toBeEnabled();
      await clickSettled(page, save);
      await expect(dialog).toBeHidden();
      const row = page.locator('#tasks-settings-types tbody tr', { hasText: name });
      id = (await row.getAttribute('id'))!.replace('tasks-settings-type-', '');

      await clickSettled(page, `#tasks-settings-edit-${id}`);
      await expect(dialog).toBeVisible();
      await expect(save).toBeDisabled();
      await expect(save).toHaveText('Save type');
      await page.locator('#type-form-hex').fill('#2e9e6b');
      await expect(save).toBeEnabled();
      await clickSettled(page, save);
      await expect(dialog).toBeHidden();
      await expectToast(page, 'Type saved.');

      await clickSettled(page, `#tasks-settings-delete-${id}`);
      await clickSettled(page, '#type-delete-action');
      await expect(page.locator(`#tasks-settings-type-${id}`)).toHaveCount(0);
    } finally {
      // Still there after a failure: delete it on a fresh load.
      await gotoSettled(page, '/tasks/settings');
      const left = page.locator('#tasks-settings-types tbody tr', { hasText: name });
      if ((await left.count()) > 0) {
        const leftId = id ?? (await left.getAttribute('id'))!.replace('tasks-settings-type-', '');
        await clickSettled(page, `#tasks-settings-delete-${leftId}`);
        await clickSettled(page, '#type-delete-action');
        await expect(page.locator(`#tasks-settings-type-${leftId}`)).toHaveCount(0);
      }
    }
  });

  test('board settings: the permission card in its own words, and a type added, renamed, recolored and deleted', async ({
    page,
  }) => {
    await gotoSettled(page, '/tasks/settings');
    const perms = page.locator('#tasks-settings-permissions');
    await expect(perms.getByRole('heading', { name: 'What members may do' })).toBeVisible();
    await expect(perms).toContainText('Coaches and admins can always do all of these.');
    await expect(perms.getByLabel('Move tasks between columns')).toHaveAccessibleDescription(
      'Drag a card to another column, or use ⋯ on it or Status on the task.',
    );
    await expect(perms.locator('#tasks-settings-save')).toHaveText('Save permissions');
    await expect(page.locator('body')).not.toContainText(/colour/i);

    // Add: the picker and the hex code follow each other, the chip both.
    await clickSettled(page, '#tasks-settings-add-type');
    const dialog = page.locator('#type-dialog');
    await expect(dialog).toBeVisible();
    await expect(dialog.locator('#type-dialog-title')).toHaveText('Add a type');
    await page.locator('#type-form-name').fill('E2E Settings Type');
    await page.locator('#type-form-hex').fill('#2e9e6b');
    await expect(page.locator('#type-form-color')).toHaveValue('#2e9e6b');
    const chip = dialog.locator('.type-form-preview .settings-type-chip');
    await expect(chip).toHaveText('E2E Settings Type');
    await expect(chip).toHaveAttribute('style', /--card-type-color: #2e9e6b/);
    await clickSettled(page, '#type-form-save');
    await expect(dialog).toBeHidden();
    await expectToast(page, 'Type added.');
    const row = page.locator('#tasks-settings-types tbody tr', { hasText: 'E2E Settings Type' });
    await expect(row).toContainText('0 tasks');
    const id = (await row.getAttribute('id'))!.replace('tasks-settings-type-', '');

    // Edit: renamed and recolored, through the picker this time.
    await clickSettled(page, `#tasks-settings-edit-${id}`);
    await expect(dialog.locator('#type-dialog-title')).toHaveText('Edit type');
    await expect(page.locator('#type-form-name')).toHaveValue('E2E Settings Type');
    await page.locator('#type-form-name').fill('E2E Settings Renamed');
    await page.locator('#type-form-color').fill('#d68a1f');
    await expect(page.locator('#type-form-hex')).toHaveValue('#d68a1f');
    await clickSettled(page, '#type-form-save');
    await expect(dialog).toBeHidden();
    await expectToast(page, 'Type saved.');
    await expect(page.locator(`#tasks-settings-edit-${id}`)).toBeFocused();

    // A full load: it was saved.
    await gotoSettled(page, '/tasks/settings');
    const renamed = page.locator(`#tasks-settings-type-${id}`);
    await expect(renamed).toContainText('E2E Settings Renamed');
    await expect(renamed.locator('.settings-type-chip')).toHaveAttribute('style', /--card-type-color: #d68a1f/);

    // Delete… asks first, in the confirmation popup, Cancel focused; Cancel
    // keeps it and focus returns to Delete…. Its name starts with the words
    // on it (WCAG 2.5.3).
    await expect(page.locator(`#tasks-settings-delete-${id}`)).toHaveAccessibleName('Delete… E2E Settings Renamed');
    await clickSettled(page, `#tasks-settings-delete-${id}`);
    const confirm = page.locator('#type-confirm');
    await expect(confirm).toBeVisible();
    await expect(confirm.locator('#type-confirm-title')).toHaveText('Delete this type?');
    await expect(confirm.locator('.confirm-explanation')).toHaveText(
      'No task uses “E2E Settings Renamed”. Deleting it removes it from the list of types.',
    );
    await expect(page.locator('#type-delete-safe')).toBeFocused();
    await expect(page.locator('#type-delete-safe')).toHaveText('Cancel');
    await expect(page.locator('#type-delete-action')).toHaveText('Delete type');
    await clickSettled(page, '#type-delete-safe');
    await expect(confirm).toBeHidden();
    await expect(page.locator(`#tasks-settings-delete-${id}`)).toBeFocused();
    await expect(renamed).toBeVisible();

    await clickSettled(page, `#tasks-settings-delete-${id}`);
    await clickSettled(page, '#type-delete-action');
    await expect(confirm).toBeHidden();
    await expect(page.locator('#tasks-settings-add-type')).toBeFocused();
    await expectToast(page, 'Type deleted.');
    await expect(renamed).toHaveCount(0);
  });

  test('board settings: the delete confirmation names how many tasks use the type', async ({ page }) => {
    await gotoSettled(page, '/tasks/settings');
    const row = page.locator('#tasks-settings-types tbody tr', { hasText: 'Mechanical' }).first();
    const uses = (await row.locator('.tasks-settings-usage').innerText()).trim();
    expect(uses).toMatch(/^[1-9]\d* tasks?(, \d+ archived)?$/);
    const id = (await row.getAttribute('id'))!.replace('tasks-settings-type-', '');
    await clickSettled(page, `#tasks-settings-delete-${id}`);
    await expect(page.locator('#type-confirm .confirm-explanation')).toContainText(
      `“Mechanical” is used by ${uses}.`,
    );
    await clickSettled(page, '#type-delete-safe');
    await expect(page.locator('#type-confirm')).toBeHidden();
    await expect(row).toBeVisible();
  });

  test('board settings fit a 390px screen, popup included', async ({ page }) => {
    await page.setViewportSize({ width: 390, height: 844 });
    await gotoSettled(page, '/tasks/settings');
    const fits = () => page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth);
    expect(await fits()).toBe(true);
    await page.locator('#tasks-settings-log summary').click();
    expect(await fits()).toBe(true);
    await clickSettled(page, '#tasks-settings-add-type');
    await expect(page.locator('#type-dialog')).toBeVisible();
    expect(await fits()).toBe(true);
  });

  test('without JavaScript, a type is added, renamed and deleted on pages of their own', async ({ browser }) => {
    const plain = await browser.newContext({ javaScriptEnabled: false, storageState: taskCoachStateFile });
    markUnscripted(plain);
    try {
      const page = await plain.newPage();
      await gotoSettled(page, '/tasks/settings');
      const add = page.locator('a#tasks-settings-add-type');
      await expect(add).toHaveAttribute('href', /(^|\/)tasks\/settings\/types\/new$/);
      await add.click();
      await expect(page.locator('h1')).toHaveText('Add a type');
      await page.locator('#type-form-name').fill('E2E Plain Type');
      await page.locator('#type-form-hex').fill('#123456');
      await page.locator('#type-form-save').click();
      await expect(page).toHaveURL(/\/tasks\/settings(\?[^#]*)?$/);
      const row = page.locator('#tasks-settings-types tbody tr', { hasText: 'E2E Plain Type' });
      await expect(row).toContainText('0 tasks');
      await expect(row.locator('.settings-type-chip')).toHaveAttribute('style', /--card-type-color: #123456/);
      const id = (await row.getAttribute('id'))!.replace('tasks-settings-type-', '');

      // Refused: a blank name, said on the page.
      await page.locator(`a#tasks-settings-edit-${id}`).click();
      await expect(page.locator('h1')).toHaveText('Edit type');
      await page.locator('#type-form-name').fill('');
      await page.locator('#type-form-save').click();
      await expect(page.locator('#type-form-name-error')).toHaveText('Enter a name.');

      // Renamed, and recolored with the picker alone.
      await page.locator('#type-form-name').fill('E2E Plain Renamed');
      await page.locator('#type-form-color').fill('#654321');
      await page.locator('#type-form-save').click();
      await expect(page).toHaveURL(/\/tasks\/settings(\?[^#]*)?$/);
      const renamed = page.locator(`#tasks-settings-type-${id}`);
      await expect(renamed).toContainText('E2E Plain Renamed');
      await expect(renamed.locator('.settings-type-chip')).toHaveAttribute('style', /--card-type-color: #654321/);

      // Delete… is a page that asks first, and its no-JS link still carries
      // its family class once its own is gone.
      await expect(page.locator(`a#tasks-settings-delete-${id}`)).toHaveClass(/(^|\s)text-button-danger(\s|$)/);
      await page.locator(`a#tasks-settings-delete-${id}`).click();
      await expect(page.locator('h1')).toHaveText('Delete this type?');
      await expect(page.locator('.inline-confirmation .confirm-explanation')).toContainText('“E2E Plain Renamed”');
      await expect(page.locator('#type-delete-safe')).toHaveText('Cancel');
      await page.locator('#type-delete-action').click();
      await expect(page).toHaveURL(/\/tasks\/settings(\?[^#]*)?$/);
      await expect(page.locator(`#tasks-settings-type-${id}`)).toHaveCount(0);

      // The change log opens without JavaScript: it is a <details>.
      await page.locator('#tasks-settings-log summary').click();
      await expect(page.locator('#tasks-settings-log details')).toHaveAttribute('open', /.*/);
    } finally {
      await plain.close();
    }
  });

  test('a card can be moved by keyboard alone, and focus follows it', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    // After a page load the upgrade replaces each card's "Move…" link with
    // the "⋯" (progressive bootstrap renders plain HTML first).
    await expect(page.locator('.board-card').first().locator('.card-move-slot > button')).toBeVisible();
    await expect(page.locator('a.card-move-link')).toHaveCount(0);

    const card = page.locator('.board-card').first();
    const title = await card.locator('.card-title').innerText();
    const move = card.locator('.card-move-slot > button');

    // Reached by keyboard, not by click. axe cannot see any of this.
    await move.focus();
    await expect(move).toBeFocused();
    await expect(move).toHaveAttribute('aria-expanded', 'false');

    await page.keyboard.press('Enter');
    await expect(move).toHaveAttribute('aria-expanded', 'true');

    const choice = page.locator('.card-move-menu button').first();
    const destination = await choice.innerText();
    await choice.focus();
    await page.keyboard.press('Enter');

    // The live region announced the move...
    await expectToastContaining(page, `moved to ${destination}`);

    // ...and focus is on the SAME card's move button, in its new column —
    // not at the top of the document, which is where an unrestored focus
    // lands after Wt rebuilds the board.
    const moved = page.locator('.board-card', { hasText: title }).locator('.card-move-slot > button');
    await expect(moved).toBeFocused();
  });

  test('the move menu closes on Escape and returns focus', async ({ page }) => {
    await gotoSettled(page, '/tasks');

    const move = page.locator('.board-card').first().locator('.card-move-slot > button');
    await move.focus();
    await page.keyboard.press('Enter');
    await expect(move).toHaveAttribute('aria-expanded', 'true');

    await page.keyboard.press('Escape');
    await expect(move).toHaveAttribute('aria-expanded', 'false');
    await expect(move).toBeFocused();
  });

  test("the move menu closes on a press outside it, and never covers another card's ⋯", async ({ page }) => {
    await gotoSettled(page, '/tasks');
    // Two cards one above the other: the upper one's open menu is what used
    // to sit over the lower one's "⋯".
    const columns = page.locator('.board-column');
    let column = columns.first();
    let found = false;
    for (let i = 0; i < (await columns.count()); ++i) {
      if ((await columns.nth(i).locator('.board-card').count()) >= 2) {
        column = columns.nth(i);
        found = true;
        break;
      }
    }
    expect(found, 'a column with two cards').toBe(true);
    const upperCard = column.locator('.board-card').nth(0);
    const lowerCard = column.locator('.board-card').nth(1);
    const upper = upperCard.locator('.card-move-slot > button');
    const lower = lowerCard.locator('.card-move-slot > button');
    await expect(upper).toBeVisible();

    // A press outside closes it, and focus stays where the press put it.
    await clickSettled(page, upper);
    await expect(upper).toHaveAttribute('aria-expanded', 'true');
    await expect(upperCard.locator('.card-move-menu')).toBeVisible();
    await page.locator('h1').click();
    await expect(upperCard.locator('.card-move-menu')).toBeHidden();
    await expect(upper).toHaveAttribute('aria-expanded', 'false');
    await expect(upper).not.toBeFocused();

    // Open again: the lower card's "⋯" is still what a press there reaches,
    // and pressing it closes the first menu and opens its own.
    await clickSettled(page, upper);
    await expect(upperCard.locator('.card-move-menu')).toBeVisible();
    const box = (await lower.boundingBox())!;
    const reached = await page.evaluate(
      ([x, y]) => {
        const hit = document.elementFromPoint(x, y);
        return hit?.closest('.card-move-slot > button')?.id ?? hit?.className ?? '';
      },
      [box.x + box.width / 2, box.y + box.height / 2],
    );
    expect(reached).toBe(await lower.getAttribute('id'));
    await clickSettled(page, lower);
    await expect(upperCard.locator('.card-move-menu')).toBeHidden();
    await expect(upper).toHaveAttribute('aria-expanded', 'false');
    await expect(lowerCard.locator('.card-move-menu')).toBeVisible();
    await expect(lower).toHaveAttribute('aria-expanded', 'true');

    // Escape still returns focus to the "⋯".
    await page.keyboard.press('Escape');
    await expect(lowerCard.locator('.card-move-menu')).toBeHidden();
    await expect(lower).toBeFocused();
  });

  test('a populated comment thread has no accessibility violations, and renders every fixture state', async ({
    page,
  }) => {
    // A direct load, deliberately — NOT openTaskByTitle. This test never
    // interacts with the page after loading it (it only reads state and
    // scans), so the crash openTaskByTitle's own comment documents (an
    // in-place rebuild breaking a LATER interaction) does not apply here.
    // Reaching it by an internal-path click instead was tried and rejected:
    // it reproduced a FALSE axe "region" violation on the site-wide
    // skip-link (unrelated to this page's own content — the identical
    // skip-link, in the identical off-screen state, passes on every other
    // page in this suite) that a genuine gotoSettled() does not, confirmed
    // by running axe against this exact task both ways back to back.
    await gotoSettled(page, commentTaskPath);

    // Asserted before scanning, not after — the same discipline the board
    // scan above follows, and the reason: a scan of an empty thread passes
    // axe trivially and proves nothing.
    await expect(page.locator('.comment-thread li')).not.toHaveCount(0);

    // The soft-deleted comment keeps its place and renders exactly this
    // text, never a body.
    // .first(): the focus test below deletes a comment of its own on this task.
    await expect(page.getByText('Comment deleted').first()).toBeVisible();
    // The "Mentioned: …" line — its presence, not merely axe's silence,
    // proves the mention actually resolved to the student's own name.
    await expect(page.getByText(`Mentioned: ${studentCredentials.username}`)).toBeVisible();
    // The markdown link rendered as a real anchor, not literal brackets.
    await expect(page.locator('.comment-body a')).toHaveAttribute('href', 'https://grabcad.com/model');
    // Both attachment states this task's brief names explicitly: an image
    // WITH alt text, and one with an explicit, present, empty alt="" —
    // never a missing attribute — whose figcaption names the file instead.
    await expect(
      page.locator('img[alt="A hand-drawn diagram of the intake mechanism."]'),
    ).toBeVisible();
    // Located by the URL beforeAll actually captured at upload time
    // (imageNoAltUrl), not by re-deriving it from the filename a second
    // time — a stronger assertion target, since it ties this check back to
    // the exact row uploadAttachment() reported succeeding.
    expect(imageNoAltUrl, 'no image-without-alt attachment URL captured by the beforeAll fixture').toMatch(
      /^\/attachment\/\d+\.png$/,
    );
    const noAltImage = page.locator(`img[src="${imageNoAltUrl}"]`);
    await expect(noAltImage).toHaveAttribute('alt', '');
    // The non-image attachment: a download link, never an <img>.
    await expect(page.locator('.attachment', { hasText: 'notes.txt' }).locator('a')).toBeVisible();

    await scanBothSchemes(page, 'a populated comment thread has no accessibility violations, and renders every fixture state');
  });

  // One of the things axe cannot see. Every comment action rebuilds the whole
  // thread (comment_thread::rebuild()), which destroys the control that had
  // focus; with nothing focused afterward, focus fell back to <body> and a
  // keyboard or screen-reader user was thrown to the top of the page. Each
  // action now says where focus goes, and this walks all six of them.
  test('every comment action leaves focus somewhere sensible, never on <body>', async ({ page }) => {
    await openTaskByTitle(page, 'Comment and notification fixture');

    // Post: focus moves to the new comment, so its text is what is read next.
    const body = `Keyboard focus fixture comment ${Date.now()}.`;
    await submitForm(page, [['#comment-body', body]], '#comment-post');
    const item = page.locator('.comment-thread li', { hasText: body });
    await expect(item).toBeVisible();
    await expect(item).toBeFocused();
    const id = (await item.getAttribute('id'))!.replace('comment-', '');

    // Edit: focus moves into the edit box.
    await clickSettled(page, page.locator(`#comment-edit-${id}`));
    await expect(page.locator(`#comment-edit-input-${id}`)).toBeFocused();

    // Cancel: back to the Edit button that opened it.
    await clickSettled(page, page.locator(`#comment-cancel-${id}`));
    await expect(page.locator(`#comment-edit-${id}`)).toBeFocused();

    // Save: to the comment, now showing the edited text.
    await clickSettled(page, page.locator(`#comment-edit-${id}`));
    await expect(page.locator(`#comment-edit-input-${id}`)).toBeFocused();
    const edited = `${body} Edited.`;
    await page.locator(`#comment-edit-input-${id}`).fill(edited);
    await clickSettled(page, page.locator(`#comment-save-${id}`));
    await expect(page.locator(`#comment-${id}`)).toContainText('Edited.');
    await expect(page.locator(`#comment-${id}`)).toBeFocused();

    // Delete: asks first in the page's popup, with focus on the safe
    // answer; Cancel goes back to Delete.
    await clickSettled(page, page.locator(`#comment-delete-${id}`));
    await expect(page.locator('#task-confirm')).toBeVisible();
    await expect(page.locator('#task-confirm-title')).toHaveText('Delete this comment?');
    await expect(page.locator(`#comment-delete-confirm-${id}-safe`)).toBeFocused();
    await clickSettled(page, page.locator(`#comment-delete-confirm-${id}-safe`));
    await expect(page.locator('#task-confirm')).toBeHidden();
    await expect(page.locator(`#comment-delete-${id}`)).toBeFocused();
    // Delete comment: to the comment's place in the list, which now says so.
    await clickSettled(page, page.locator(`#comment-delete-${id}`));
    await clickSettled(page, page.locator(`#comment-delete-confirm-${id}-action`));
    await expect(page.locator(`#comment-${id} .comment-deleted`)).toBeVisible();
    await expect(page.locator(`#comment-${id}`)).toBeFocused();

    // Add attachment: to the new attachment's row.
    const filename = `focus-check-${Date.now()}.txt`;
    await page
      .locator('.attachment-form input[type="file"]')
      .setInputFiles({ name: filename, mimeType: 'text/plain', buffer: Buffer.from('focus check') });
    await clickSettled(page, '#attachment-submit');
    const row = page.locator('.activity-list > li', { hasText: filename });
    await expect(row).toBeVisible({ timeout: 20_000 });
    await expect(row).toBeFocused();
  });

  // The site's image types: a WebP and an SVG attach as images, shown inline
  // and served as what they are under the media CSP, and the SVG's row says
  // what the cleaner removed, as /admin/media's upload does.
  test('a WebP and an SVG attach as images, and both appear', async ({ page }) => {
    await openTaskByTitle(page, 'Comment and notification fixture');
    // What may be attached is the File field's help, a circled "?", never a
    // paragraph under the field.
    await expect(page.locator('.attachment-limits')).toHaveCount(0);
    const help = page.getByRole('button', { name: 'About File' });
    await expect(help).toBeVisible();
    await expect(help).toHaveAccessibleDescription(/^Images \(JPEG, PNG, WebP or SVG\) up to 40 MB/);
    const fileInput = page.locator('.attachment-form input[type="file"]');
    await expect(fileInput).toHaveAccessibleName('File');
    // The help's words describe the control too, as every field's help does.
    await expect(fileInput).toHaveAccessibleDescription(/^Images \(JPEG, PNG, WebP or SVG\) up to 40 MB/);
    // The visible word is the control's label: clicking it opens the chooser.
    const chooser = page.waitForEvent('filechooser', { timeout: 5_000 });
    await page.locator('.attachment-file-head').getByText('File', { exact: true }).click();
    await chooser;
    // The File label sits apart from its box as the comment box's label does
    // from what follows it.
    const gapBelow = (label: string) =>
      page.locator(label).evaluate((el, which) => {
        const next = which === 'file' ? document.querySelector('.attachment-form input[type="file"]')! : el.nextElementSibling!;
        return Math.round(next.getBoundingClientRect().top - el.getBoundingClientRect().bottom);
      }, label === '.attachment-file-head' ? 'file' : 'next');
    const fileGap = await gapBelow('.attachment-file-head');
    expect(fileGap).toBeGreaterThan(0);
    expect(Math.abs(fileGap - (await gapBelow('label[for="comment-body"]')))).toBeLessThanOrEqual(1);

    const stamp = Date.now();
    const attach = async (name: string, mimeType: string, buffer: Buffer) => {
      await page.locator('.attachment-form input[type="file"]').setInputFiles({ name, mimeType, buffer });
      await clickSettled(page, '#attachment-submit');
      const row = page.locator('.activity-list > li', { hasText: name });
      await expect(row).toBeVisible({ timeout: 20_000 });
      return row;
    };

    const webpRow = await attach(`shop-${stamp}.webp`, 'image/webp', FIXTURE_WEBP);
    const webpSrc = await webpRow.locator('img').getAttribute('src');
    expect(webpSrc).toMatch(/^\/attachment\/\d+\.webp$/);

    const svg = Buffer.from(
      '<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="10" height="10">' +
        '<image width="1" height="1" xlink:href="data:image/png;base64,AAAA"/>' +
        '<rect width="10" height="10" fill="#36c"/></svg>',
      'utf8',
    );
    const svgRow = await attach(`layout-${stamp}.svg`, 'image/svg+xml', svg);
    const svgSrc = await svgRow.locator('img').getAttribute('src');
    expect(svgSrc).toMatch(/^\/attachment\/\d+\.svg$/);
    await expect(svgRow.locator('.attachment-notice')).toHaveText('Removed from the SVG: an embedded picture.');

    for (const [src, type] of [
      [webpSrc!, 'image/webp'],
      [svgSrc!, 'image/svg+xml'],
    ]) {
      const response = await page.request.get(src);
      expect(response.status()).toBe(200);
      expect(response.headers()['content-type']).toBe(type);
      expect(response.headers()['content-disposition']).toBeUndefined();
      expect(response.headers()['content-security-policy']).toBe(
        "default-src 'none'; style-src 'unsafe-inline'; sandbox",
      );
      expect(response.headers()['x-content-type-options']).toBe('nosniff');
    }
    // The stored SVG is the cleaner's rebuild, not what was sent.
    const stored = await (await page.request.get(svgSrc!)).text();
    expect(stored).not.toContain('<image');
    expect(stored).toContain('<rect');

    // Both draw: a decoded image has a natural width.
    for (const row of [webpRow, svgRow]) {
      await expect
        .poll(() => row.locator('img').evaluate((img: HTMLImageElement) => img.complete && img.naturalWidth))
        .toBeGreaterThan(0);
    }
  });

  test('without JavaScript, the File label and its help reach the file control', async ({ browser }) => {
    const plain = await browser.newContext({ javaScriptEnabled: false, storageState: taskCoachStateFile });
    markUnscripted(plain);
    try {
      const page = await plain.newPage();
      await openTaskByTitle(page, 'Comment and notification fixture');
      const fileInput = page.locator('.attachment-form input[type="file"]');
      await expect(fileInput).toHaveAccessibleName('File');
      await expect(fileInput).toHaveAccessibleDescription(/^Images \(JPEG, PNG, WebP or SVG\) up to 40 MB/);
      const chooser = page.waitForEvent('filechooser', { timeout: 5_000 });
      await page.locator('.attachment-file-head').getByText('File', { exact: true }).click();
      await chooser;
    } finally {
      await plain.close();
    }
  });

  // The regression gate for comment_thread.cpp's own <form>-tag fix
  // (build_post_form()'s comment has the full mechanism). Deliberately the
  // OPPOSITE of openTaskByTitle's own per-action reopening above: ONE page
  // load, TWO consecutive interactions that each trigger comment_thread's
  // own rebuild() — the exact condition the incremental-createElement
  // crash needs (a container being patched, not freshly painted).
  //
  // The pageerror check on the SECOND post runs BEFORE the UI visibility
  // check, deliberately — mutation-tested directly: with
  // setHtmlTagName("form") reintroduced, #comment-body never gets
  // recreated after the crash, so a plain "expect it to become visible"
  // ordering just times out 10 seconds later with no indication why (the
  // ORIGINAL symptom this whole investigation started from). Checking
  // pageErrors first, right after the click, surfaces the actual
  // "InvalidCharacterError … tag name provided ('')" immediately — the
  // signal that actually named the mechanism during this task's own
  // investigation — rather than relying on that downstream timeout to
  // notice anything went wrong at all.
  test('posting two comments in a row, without navigating away, does not throw client-side', async ({ page }) => {
    const pageErrors: string[] = [];
    page.on('pageerror', (err) => pageErrors.push(String(err)));

    await openTaskByTitle(page, 'Comment and notification fixture');

    await submitForm(page, [['#comment-body', 'First back-to-back comment.']], '#comment-post');
    await expect(
      page.locator('.comment-thread').getByText('First back-to-back comment.', { exact: false }).first(),
    ).toBeVisible();
    expect(pageErrors, `client-side page errors after the first post: ${pageErrors.join('; ')}`).toEqual([]);

    // The second post, on the SAME load, with no intervening navigation —
    // comment_thread's SECOND rebuild() in this session, the exact
    // condition build_post_form()'s own comment names.
    await setForm(page, [['#comment-body', 'Second back-to-back comment.']]);
    await page.locator('#comment-post').click();
    // A fixed wait, not a UI assertion — the whole point of this ordering
    // is to observe pageErrors BEFORE trusting anything about the DOM.
    await page.waitForTimeout(1000);
    expect(pageErrors, `client-side page errors after the second post: ${pageErrors.join('; ')}`).toEqual([]);
    await expect(
      page.locator('.comment-thread').getByText('Second back-to-back comment.', { exact: false }).first(),
    ).toBeVisible();
  });

  // ── /attachment/ over the wire ─────────────────────────────────────────
  //
  // The carried-forward gap this task's brief names directly: the unit test
  // asserts hardened_headers() == hardened_headers(), which stays green even
  // if header emission were deleted outright (docs/known-issues.md records
  // the identical wall for media_resource — Wt 4.13.1 gives test code no way
  // to construct a Wt::Http::Response at all). These are the real requests
  // that wall blocks at the unit level.
  test('a stored image attachment is served inline with the hardened headers', async ({ page }) => {
    expect(imageWithAltUrl, 'no image attachment URL captured by the beforeAll fixture').toMatch(
      /^\/attachment\/\d+\.png$/,
    );
    const response = await page.request.get(imageWithAltUrl);
    expect(response.status()).toBe(200);
    expect(response.headers()['content-type']).toBe('image/png');
    // Inline, not a download: no Content-Disposition header at all for an
    // image kind (attachment_resource::disposition_for_kind).
    expect(response.headers()['content-disposition']).toBeUndefined();
    expect(response.headers()['content-security-policy']).toBe(
      "default-src 'none'; style-src 'unsafe-inline'; sandbox",
    );
    expect(response.headers()['x-content-type-options']).toBe('nosniff');
    expect(response.headers()['cache-control']).toBe('no-store, private');
  });

  test('a stored non-image attachment is served as a download, with the hardened headers', async ({ page }) => {
    expect(nonImageUrl, 'no non-image attachment URL captured by the beforeAll fixture').toMatch(
      /^\/attachment\/\d+\.txt$/,
    );
    const response = await page.request.get(nonImageUrl);
    expect(response.status()).toBe(200);
    expect(response.headers()['content-type']).toBe('text/plain');
    expect(response.headers()['content-disposition']).toBe('attachment');
    expect(response.headers()['content-security-policy']).toBe(
      "default-src 'none'; style-src 'unsafe-inline'; sandbox",
    );
    expect(response.headers()['x-content-type-options']).toBe('nosniff');
  });

  test('a signed-out request for a real attachment gets the site\'s ordinary 404, indistinguishable from an unknown id', async ({
    browser,
  }) => {
    // A FRESH, cookie-less context — never the coach's storageState this
    // whole describe block otherwise uses. This is the membership gate
    // itself: docs/known-issues.md records this exact regression already
    // having happened once for /asset/, closed there by asset.spec.ts's own
    // 200-and-404 pair.
    //
    // storageState is passed EXPLICITLY and non-empty ({cookies:[],
    // origins:[]}), not omitted. Confirmed directly, the hard way: this
    // describe block's own `test.use({ storageState: taskCoachStateFile })`
    // is not scoped to the `context`/`page` fixtures alone — a plain
    // `browser.newContext()` with NO arguments, called from a test inside
    // this block, inherits that SAME storageState as its default, so the
    // "anonymous" context still carried the coach's real session cookie.
    // Caught by printing `anonymous.cookies()`: it named
    // northtown_session with the exact value stored in
    // task-coach-storage-state.json, and the "signed-out" request the
    // gate was meant to test was, in fact, signed in — reaching the file
    // and returning 200 for a real attachment, which read as this
    // resource's membership gate being bypassed until the cookie jar was
    // inspected directly. It is not: the app-side check is unchanged and
    // correct (see attachment_resource.cpp's authorized()); this was
    // entirely a test-construction defect, now fixed by overriding
    // storageState explicitly rather than relying on omission to mean
    // "none".
    expect(nonImageUrl, 'no non-image attachment URL captured by the beforeAll fixture').toMatch(
      /^\/attachment\/\d+\.txt$/,
    );

    const anonymous = await browser.newContext({ storageState: { cookies: [], origins: [] } });

    const known = await anonymous.request.get(nonImageUrl);
    const unknown = await anonymous.request.get('/attachment/999999999.png');

    for (const response of [known, unknown]) {
      expect(response.status()).toBe(404);
      expect(response.headers()['content-security-policy']).toBe(
        "default-src 'none'; style-src 'unsafe-inline'; sandbox",
      );
      expect(response.headers()['x-content-type-options']).toBe('nosniff');
    }

    // Not merely "both 404" — genuinely indistinguishable, the same
    // guarantee /tasks itself makes for a signed-out visitor: a valid id
    // behind the membership gate must read exactly like one that was never
    // valid at all, never as a 403 or a sign-in prompt that would disclose
    // which is which.
    expect(await known.text()).toBe(await unknown.text());

    await anonymous.close();
  });

  // A signed-in account without use_task_board: a parent, the one signed-in
  // role that holds no capability at all. The signed-out refusals above would
  // still pass a gate weakened to "signed in", which is what this pins
  // (review #35 and #36): the board, its timeline, a task and an attachment
  // are each the ordinary 404 for them.
  test('a signed-in parent gets the ordinary 404 for the board, a task and an attachment', async ({ page, browser }) => {
    test.setTimeout(90_000);
    expect(nonImageUrl, 'no non-image attachment URL captured by the beforeAll fixture').toMatch(
      /^\/attachment\/\d+\.txt$/,
    );
    const parent: Credentials = { username: `e2e-parent-${randomUUID().slice(0, 8)}`, password: 'parent-e2e-passphrase-1' };
    const claim = await createAccount(page, parent.username, parent.username, 'Parent');
    const context = await browser.newContext({ storageState: { cookies: [], origins: [] } });
    try {
      const parentPage = await context.newPage();
      await claimAccount(parentPage, claim, parent.password);
      await signIn(parentPage, parent);
      expect(commentTaskPath, 'no task path captured by the beforeAll fixture').toMatch(/^\/tasks\/\d+$/);
      for (const route of ['/tasks', '/tasks/timeline', '/notifications', commentTaskPath]) {
        await gotoSettled(parentPage, route);
        await expect(parentPage.locator('h1').first(), route).toHaveText('Page not found');
      }
      const known = await context.request.get(nonImageUrl);
      const unknown = await context.request.get('/attachment/999999999.png');
      expect(known.status()).toBe(404);
      expect(await known.text()).toBe(await unknown.text());
    } finally {
      await context.close();
      await deleteAccountIfPresent(page, parent.username);
    }
  });

  // ── The layout overhaul's board: the New task popup, filters, cards ─────
  //
  // Last in this serial group on purpose: each adds a card, and the keyboard
  // tests above rely on "Keyboard move fixture" being the board's first.

  test('"+ New task" opens the popup; Create stays on the board, adds the card and says Created.', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    // The board no longer starts with a form.
    await expect(page.locator('#task-title')).toHaveCount(0);
    await openNewTaskPopup(page);
    await expect(page.locator('#task-column option:checked')).toHaveText('To do');
    await setForm(page, [['#task-title', 'Made in the popup']]);
    await clickSettled(page, '#task-create');

    await expect(page.locator('#board-dialog')).toBeHidden();
    await expectToast(page, 'Created.');
    await expect(page).toHaveURL(/\/tasks$/);
    await expect(
      page.locator('.board-column').first().locator('.board-card', { hasText: 'Made in the popup' }),
    ).toBeVisible();
    await expect(page.locator('#board-new-task')).toBeFocused();
  });

  test("a column's \"+ Add\" opens the popup with that column chosen, and focus comes back to it", async ({
    page,
  }) => {
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page, '#board-add-review');
    await expect(page.locator('#task-column option:checked')).toHaveText('Review');
    await setForm(page, [['#task-title', 'Added straight to Review']]);
    await clickSettled(page, '#task-create');

    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(
      page.locator('.board-column').nth(2).locator('.board-card', { hasText: 'Added straight to Review' }),
    ).toBeVisible();
    await expect(page.locator('#board-add-review')).toBeFocused();
  });

  test('a blank title is refused in the popup with the board\'s own words, and nothing is created', async ({
    page,
  }) => {
    await gotoSettled(page, '/tasks');
    const before = await page.locator('.board-card').count();
    await openNewTaskPopup(page);
    await clickSettled(page, '#task-create');
    await expect(page.locator('#board-dialog')).toBeVisible();
    await expect(page.locator('#task-title-error')).toHaveText('Title is required.');
    await expect(page.locator('#task-title')).toHaveAttribute('aria-invalid', 'true');
    await page.keyboard.press('Escape');
    await expect(page.locator('#board-dialog')).toBeHidden();
    await expect(page.locator('.board-card')).toHaveCount(before);
  });

  test('typing in New task then Escape opens the question as a second open dialog; Keep editing leaves New task open with the typing; Discard closes both', async ({
    page,
  }) => {
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    const title = page.locator('#task-title');
    const question = page.locator('dialog#board-dialog-confirm');
    await title.fill('Typed, then asked about');
    await expect(page.locator('dialog[open]')).toHaveCount(1);

    // The question is a popup of its own, over New task, and nested in it.
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog[open]')).toHaveCount(2);
    await expect(question).toHaveAttribute('open', '');
    expect(await question.evaluate((q) => q.matches(':modal') && q.parentElement!.closest('dialog')!.id)).toBe(
      'board-dialog',
    );
    await expect(page.getByRole('dialog', { name: "Discard what you've entered?" })).toBeVisible();
    await expect(page.locator('#board-dialog-keep')).toBeFocused();

    // Keep editing closes only the question; the typing and the focus stay.
    await page.locator('#board-dialog-keep').click();
    await expect(page.locator('dialog[open]')).toHaveCount(1);
    await expect(page.locator('#board-dialog')).toBeVisible();
    await expect(title).toHaveValue('Typed, then asked about');
    await expect(title).toBeFocused();

    // Escape inside the question is Keep editing too.
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog[open]')).toHaveCount(2);
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog[open]')).toHaveCount(1);
    await expect(title).toBeFocused();

    // Discard closes both, and focus is back on "+ New task".
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog[open]')).toHaveCount(2);
    await clickSettled(page, '#board-dialog-discard');
    await expect(page.locator('dialog[open]')).toHaveCount(0);
    await expect(page.locator('#board-new-task')).toBeFocused();
  });

  // A popup asks only when a field differs from what it held when it opened.
  test('a title typed and erased in New task is no change: Escape closes it without the question', async ({
    page,
  }) => {
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    const title = page.locator('#task-title');
    await title.click();
    await title.pressSequentially('Gone again');
    for (let i = 0; i < 'Gone again'.length; ++i) await title.press('Backspace');
    await expect(title).toHaveValue('');
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog[open]')).toHaveCount(0);
    await expect(page.locator('#board-new-task')).toBeFocused();
  });

  // A box counts as a popup's work the way it counts in an editor's form
  // (resources/js/field_value.js): ticked, closing asks; ticked and unticked
  // again, nothing has changed and closing asks nothing. No popup draws a
  // checkbox with JavaScript today, so the test adds one to New task's form.
  test('a box ticked in a popup is work; ticked and unticked again is no change', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    await page.evaluate(() => {
      const title = document.getElementById('task-title')!;
      const label = document.createElement('label');
      const box = document.createElement('input');
      box.type = 'checkbox';
      box.id = 'e2e-popup-box';
      label.append(box, ' A box');
      title.closest('.modal-dialog-body')!.append(label);
    });
    const box = page.locator('#e2e-popup-box');

    await box.check();
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog[open]')).toHaveCount(2);
    await clickSettled(page, '#board-dialog-keep');
    await expect(page.locator('dialog[open]')).toHaveCount(1);

    await box.uncheck();
    await page.keyboard.press('Escape');
    await expect(page.locator('dialog[open]')).toHaveCount(0);
    await expect(page.locator('#board-new-task')).toBeFocused();
  });

  test("the New task popup keeps its size while Assignees' matches come and go", async ({ page }) => {
    for (const [width, height] of [
      [1280, 800],
      [390, 844],
    ] as const) {
      await page.setViewportSize({ width, height });
      await gotoSettled(page, '/tasks');
      await openNewTaskPopup(page);
      const dialog = page.locator('#board-dialog');
      const search = page.locator('#task-assignees-search');
      const matches = page.locator('#task-assignees-matches');
      const count = page.locator('#task-assignees-match-count');
      await expect(search).toBeVisible();

      // The box, and how tall its content is: at 390 the popup fills the
      // screen, so a count that wraps shows only in what scrolls inside it.
      // `below` is where the Create button sits in the popup's content: what
      // follows the picker moves if any part of the picker grows.
      const box = async () => ({
        ...(await dialog.boundingBox())!,
        content: await dialog.evaluate((d) => d.scrollHeight),
        below: await dialog.evaluate(
          (d) => document.querySelector('#task-create')!.getBoundingClientRect().top - d.getBoundingClientRect().top + d.scrollTop,
        ),
      });
      const same = (a: Awaited<ReturnType<typeof box>>, b: typeof a) => {
        for (const k of ['x', 'y', 'width', 'height', 'content', 'below'] as const) {
          expect(Math.abs(a[k] - b[k]), `${width}px: dialog ${k}: ${a[k]} then ${b[k]}`).toBeLessThanOrEqual(2);
        }
      };
      const before = await box();

      // "a": most fixture accounts (…admin, …coach, …tasks…), so a full list.
      await search.pressSequentially('a');
      await expect(matches.locator('button').first()).toBeVisible();
      await expect(count).not.toHaveText('');
      same(before, await box());

      // The list is a dropdown under the field, drawn whole: not clipped by
      // the popup's scrolling, and what a press at its first match reaches.
      const field = (await search.boundingBox())!;
      const list = (await matches.boundingBox())!;
      expect(list.y).toBeGreaterThanOrEqual(field.y + field.height - 1);
      expect(list.y + list.height).toBeLessThanOrEqual(height);
      const first = matches.locator('button').first();
      const at = (await first.boundingBox())!;
      const hit = await page.evaluate(
        ([x, y]) => document.elementFromPoint(x, y)?.closest('.assignee-matches > li > button')?.id ?? '',
        [at.x + at.width / 2, at.y + at.height / 2],
      );
      expect(hit).toBe(await first.getAttribute('id'));
      // Tab still goes from the field to the first match.
      await search.focus();
      await page.keyboard.press('Tab');
      await expect(first).toBeFocused();

      // "av": fewer, or nobody, and the count says which.
      const countBefore = await count.textContent();
      await search.focus();
      await search.press('End');
      await search.pressSequentially('v');
      await expect(count).not.toHaveText(countBefore ?? '');
      same(before, await box());

      // The longest message there is, which wrapped onto a second line.
      await search.fill('');
      await search.pressSequentially('a name nobody on this team has');
      await expect(count).toContainText('Nobody else matches');
      same(before, await box());

      await search.fill('');
      await search.dispatchEvent('input');
      await expect(count).toHaveText('');
      await expect(matches).toBeHidden();
      same(before, await box());

      await page.keyboard.press('Escape');
      await expect(dialog).toBeHidden();
    }
  });

  test("Assignees' matches close on a press outside them and on Escape, and the popup stays open", async ({ page }) => {
    await page.setViewportSize({ width: 1280, height: 800 });
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    const dialog = page.locator('#board-dialog');
    const search = page.locator('#task-assignees-search');
    const matches = page.locator('#task-assignees-matches');
    const strip = page.locator('#board-dialog-confirm');
    const open = async () => {
      await search.focus();
      await search.pressSequentially('a');
      await expect(matches.locator('button').first()).toBeVisible();
    };

    // A press elsewhere in the popup closes the list, and only the list;
    // what was typed stays, and typing again opens it again.
    await open();
    await page.locator('#task-title').click();
    await expect(matches).toBeHidden();
    await expect(dialog).toBeVisible();
    await expect(page.locator('#task-title')).toBeFocused();
    await expect(search).toHaveValue('a');
    await search.focus();
    await search.press('End');
    await search.pressSequentially('d');
    await expect(matches.locator('button').first()).toBeVisible();

    // A press outside the popup with the list open closes the list, not the
    // popup.
    const box = (await dialog.boundingBox())!;
    await page.mouse.click(box.x / 2, box.y + box.height / 2);
    await expect(matches).toBeHidden();
    await page.waitForTimeout(300);
    await expect(dialog).toBeVisible();

    // Leaving the field and its list by keyboard closes the list: Shift+Tab
    // back out of the field, and Tab on from the last match. Moving between
    // the field and its matches does not.
    await search.fill('');
    await open();
    await page.keyboard.press('Tab');
    expect(await matches.evaluate((list) => list.contains(document.activeElement))).toBe(true);
    await search.focus();
    await expect(matches.locator('button').first()).toBeVisible();
    await page.keyboard.press('Shift+Tab');
    await expect(matches).toBeHidden();
    await expect(dialog).toBeVisible();
    await search.focus();
    await search.press('End');
    await search.pressSequentially('d');
    await expect(matches.locator('button').first()).toBeVisible();
    await waitForDomQuiet(page);
    await matches.locator('button').last().focus();
    await page.keyboard.press('Tab');
    await expect(matches).toBeHidden();
    expect(await page.evaluate(() => !document.activeElement?.closest('.assignee-picker-field'))).toBe(true);

    // Escape with the list open closes the list, keeps focus in the field,
    // and the popup stays; Escape again closes the popup.
    await search.fill('');
    await open();
    await page.keyboard.press('Escape');
    await expect(matches).toBeHidden();
    await page.waitForTimeout(300);
    await expect(dialog).toBeVisible();
    await expect(search).toBeFocused();
    // From the list, the same: the list closes and focus is back in the
    // field. Tab reaches the first match, in Firefox too (the list scrolls,
    // and its tabindex="-1" keeps Firefox from making the list a stop).
    await search.pressSequentially('d');
    await expect(matches.locator('button').first()).toBeVisible();
    // The list drawn for the last letter, not one replaced under the Tab.
    await waitForDomQuiet(page);
    await page.keyboard.press('Tab');
    await expect(matches.locator('button').first()).toBeFocused();
    await page.keyboard.press('Escape');
    await expect(matches).toBeHidden();
    await expect(search).toBeFocused();
    await page.waitForTimeout(300);
    await expect(dialog).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(dialog).toBeHidden();

    // Two Escapes in quick succession, faster than the server answers the
    // first: the first closes the list, the second the popup. The list is
    // marked closed in the browser at the first press, so the second is not
    // swallowed while the server's empty list is still on its way.
    await openNewTaskPopup(page);
    await open();
    await page.route(/\?wtd=/, async (route) => {
      await new Promise((resolve) => setTimeout(resolve, 600));
      await route.continue();
    });
    await page.keyboard.press('Escape');
    await page.keyboard.press('Escape');
    await expect(dialog).toBeHidden();
    // Wait for every request still held (a board tick among them): removing the
    // route under one fails its continue() and loses that request's answer.
    await page.unrouteAll({ behavior: 'wait' });
    await waitForDomQuiet(page);

    // With work typed: Escape with the list open still closes only the list,
    // never asking; Escape again asks whether to discard.
    await openNewTaskPopup(page);
    await page.locator('#task-title').fill('Typed, not saved');
    await open();
    await page.keyboard.press('Escape');
    await expect(matches).toBeHidden();
    await page.waitForTimeout(300);
    await expect(strip).toBeHidden();
    await expect(dialog).toBeVisible();
    await expect(search).toBeFocused();
    await page.keyboard.press('Escape');
    await expect(strip).toBeVisible();
    await clickSettled(page, '#board-dialog-discard');
    await expect(dialog).toBeHidden();
  });

  test("on the task page, Assignees' matches close on Escape and on a press outside them", async ({ page }) => {
    // The seeded task, by name: the shared board's first card is whatever
    // another spec planted last.
    // Its page, by the title's href: a plain click opens the quick look.
    await gotoSettled(page, '/tasks');
    const href = await page.locator('.board-card', { hasText: 'Dated and assigned' }).locator('a.card-title').getAttribute('href');
    await gotoSettled(page, new URL(href!, page.url()).pathname);
    const search = page.locator('#task-editor-assignees-search');
    const matches = page.locator('#task-editor-assignees-matches');
    await expect(search).toBeVisible();
    await search.focus();
    await search.pressSequentially('a');
    await expect(matches.locator('button').first()).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(matches).toBeHidden();
    await expect(search).toBeFocused();
    await search.pressSequentially('d');
    await expect(matches.locator('button').first()).toBeVisible();
    await page.locator('h1').click();
    await expect(matches).toBeHidden();
    await expect(search).toHaveValue('ad');
  });

  test("Assignees' matches stay in what can be seen: above the field over a keyboard, hidden when scrolled away", async ({
    page,
  }) => {
    // A phone's on-screen keyboard shrinks the visual viewport, not the
    // window. Playwright cannot open one, so the page gets a visualViewport
    // whose height the test sets, as the keyboard would.
    await page.addInitScript(() => {
      const target = new EventTarget();
      const w = window as unknown as { __vvHeight?: number };
      Object.defineProperties(target, {
        height: { get: () => w.__vvHeight ?? window.innerHeight },
        width: { get: () => window.innerWidth },
        offsetTop: { get: () => 0 },
        offsetLeft: { get: () => 0 },
        scale: { get: () => 1 },
      });
      Object.defineProperty(window, 'visualViewport', { value: target, configurable: true });
    });
    await page.setViewportSize({ width: 1280, height: 800 });
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    const search = page.locator('#task-assignees-search');
    const matches = page.locator('#task-assignees-matches');
    // Typed once the popup has stopped updating, and again if a late update
    // still wiped the field: addAssignee's reason (e2e/task-board.ts).
    await expect(async () => {
      await waitForDomQuiet(page);
      await search.fill('');
      await search.pressSequentially('a');
      await expect(matches.locator('button').first()).toBeVisible({ timeout: 3_000 });
    }).toPass({ timeout: 20_000 });

    // The keyboard comes up to just under the field: the list goes above it.
    const field = (await search.boundingBox())!;
    await page.evaluate((h) => {
      (window as unknown as { __vvHeight?: number }).__vvHeight = h;
      window.visualViewport!.dispatchEvent(new Event('resize'));
    }, field.y + field.height + 60);
    await expect
      .poll(async () => {
        const list = (await matches.boundingBox())!;
        return list.y + list.height <= field.y + 1;
      })
      .toBe(true);

    // And it goes away again: back under the field.
    await page.evaluate(() => {
      (window as unknown as { __vvHeight?: number }).__vvHeight = undefined;
      window.visualViewport!.dispatchEvent(new Event('resize'));
    });
    await expect.poll(async () => (await matches.boundingBox())!.y >= field.y + field.height - 1).toBe(true);
    await page.keyboard.press('Escape');

    // A short window, so the popup scrolls: with the field scrolled out of
    // the popup's view the list is hidden, and back in view it shows again.
    await page.setViewportSize({ width: 1280, height: 420 });
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    await search.scrollIntoViewIfNeeded();
    await search.pressSequentially('a');
    await expect(matches.locator('button').first()).toBeVisible();
    const hidden = await page.locator('#board-dialog').evaluate((d) => {
      const field = document.querySelector('#task-assignees-search')!;
      for (const top of [0, d.scrollHeight]) {
        d.scrollTop = top;
        const f = field.getBoundingClientRect();
        const c = d.getBoundingClientRect();
        if (f.bottom <= c.top || f.top >= c.bottom) return true;
      }
      return false;
    });
    expect(hidden, 'the popup does not scroll far enough to hide the field').toBe(true);
    await expect(matches).toBeHidden();
    await search.scrollIntoViewIfNeeded();
    await expect(matches).toBeVisible();

    // Hidden like that, the list is not open as far as the popup is
    // concerned: a press outside the popup closes the popup, rather than a
    // list nobody can see.
    await page.locator('#board-dialog').evaluate((d) => {
      const field = document.querySelector('#task-assignees-search')!;
      for (const top of [0, d.scrollHeight]) {
        d.scrollTop = top;
        const f = field.getBoundingClientRect();
        const c = d.getBoundingClientRect();
        if (f.bottom <= c.top || f.top >= c.bottom) return;
      }
    });
    await expect(matches).toBeHidden();
    await expect(matches.locator('button').first()).toBeAttached();
    const box = (await page.locator('#board-dialog').boundingBox())!;
    await page.mouse.click(box.x / 2, box.y + box.height / 2);
    await expect(page.locator('#board-dialog')).toBeHidden();
  });

  test("the Type filter's select is in the page's font and as tall as Apply beside it", async ({ page }) => {
    await gotoSettled(page, '/tasks');
    const look = (selector: string) =>
      page.locator(selector).evaluate((e) => {
        const style = getComputedStyle(e);
        return { size: style.fontSize, family: style.fontFamily, height: e.getBoundingClientRect().height };
      });
    const select = await look('.board-type-filter select');
    const apply = await look('#board-type-apply');
    // A browser's own control font was 13.33px Arial beside 16px Open Sans.
    expect(select.size).toBe(apply.size);
    expect(select.family).toBe(apply.family);
    expect(Math.abs(select.height - apply.height)).toBeLessThanOrEqual(1);
  });

  test('cards say when, and who in words', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    const dated = page.locator('.board-card', { hasText: 'Dated and assigned' });
    // Ended 2026-03-10 and still In progress.
    await expect(dated.locator('.card-due.is-overdue')).toHaveText('Overdue · Mar 10');
    await expect(dated.locator('.card-type')).toHaveText('Mechanical');
    await expect(dated.locator('.card-initials')).toHaveAttribute('aria-hidden', 'true');
    await expect(dated.locator('.card-people .visually-hidden')).toHaveText(/^Assigned to /);
    await expect(page.locator('.board-card', { hasText: 'Finished last week' }).locator('.card-due')).toHaveText(
      /^Finished /,
    );
    // "⋯", named for its card.
    await expect(dated.getByRole('button', { name: 'Move Dated and assigned', exact: true })).toBeVisible();
  });

  test('every card puts its date on a line of its own, at 1280 and 390', async ({ page }, testInfo) => {
    for (const [width, height] of [
      [1280, 900],
      [390, 844],
    ] as const) {
      await page.setViewportSize({ width, height });
      await gotoSettled(page, '/tasks');
      const lines = await page.locator('.board-card:has(.card-due)').evaluateAll((cards) =>
        cards.map((card) => {
          const due = card.querySelector('.card-due')!.getBoundingClientRect();
          const others = [...card.querySelectorAll('.card-meta > :not(.card-due)')].map((el) => el.getBoundingClientRect());
          return {
            title: card.querySelector('.card-title')?.textContent ?? '',
            alone: others.every((r) => r.bottom <= due.top + 1),
            last: card.querySelector('.card-meta > :last-child')!.classList.contains('card-due'),
          };
        }),
      );
      expect(lines.length).toBeGreaterThan(0);
      for (const line of lines) {
        expect(line.alone, `${width}px: "${line.title}"'s date shares a line`).toBe(true);
        expect(line.last, `${width}px: "${line.title}"'s date is not last`).toBe(true);
      }
      await page.screenshot({ path: testInfo.outputPath(`board-${width}.png`), fullPage: true });
    }
  });

  test("a task's date fields leave room for the whole date beside the picker's button, at 1280 and 390", async ({
    page,
  }, testInfo) => {
    // Room for "00 / 00 / 0000" (Firefox spaces the slashes; Chromium's
    // "00/00/0000" is narrower) and the calendar button both draw inside the
    // field: without it Firefox's button covered the year's last digit.
    const roomy = (selector: string) =>
      page.locator(selector).evaluate((input) => {
        const style = getComputedStyle(input);
        const context = document.createElement('canvas').getContext('2d')!;
        context.font = style.font;
        const text = context.measureText('00 / 00 / 0000').width;
        const em = parseFloat(style.fontSize);
        const inner = input.clientWidth - parseFloat(style.paddingLeft) - parseFloat(style.paddingRight);
        return { inner: Math.round(inner), needed: Math.round(text + 2.5 * em) };
      });
    for (const [width, height] of [
      [1280, 900],
      [390, 844],
    ] as const) {
      await page.setViewportSize({ width, height });
      await gotoSettled(page, '/tasks');
      const href = await page.locator('.board-card', { hasText: 'Dated and assigned' }).locator('a.card-title').getAttribute('href');
      await gotoSettled(page, new URL(href!, page.url()).pathname);
      // On a phone the details start collapsed.
      await expect(page.locator('#task-editor-end-date')).toBeAttached();
      if (await page.locator('#task-details-toggle').isVisible()) await page.locator('#task-details-toggle').click();
      await expect(page.locator('#task-editor-end-date')).toBeVisible();
      for (const field of ['#task-editor-start-date', '#task-editor-end-date']) {
        const { inner, needed } = await roomy(field);
        expect(inner, `${width}px: ${field} is ${inner}px inside, needs ${needed}`).toBeGreaterThanOrEqual(needed);
      }
      await page.locator('#task-editor-end-date').screenshot({ path: testInfo.outputPath(`task-end-${width}.png`) });

      await gotoSettled(page, '/tasks');
      await openNewTaskPopup(page);
      await page.locator('#task-end').fill('2026-12-31');
      for (const field of ['#task-start', '#task-end']) {
        const { inner, needed } = await roomy(field);
        expect(inner, `${width}px: ${field} is ${inner}px inside, needs ${needed}`).toBeGreaterThanOrEqual(needed);
      }
      await page.locator('#task-end').screenshot({ path: testInfo.outputPath(`new-end-${width}.png`) });
      await page.keyboard.press('Escape');
    }
  });

  test("a card's initials name their people in a tooltip, on hover and on keyboard focus, heard once", async ({
    page,
  }) => {
    await page.setViewportSize({ width: 1280, height: 800 });
    await gotoSettled(page, '/tasks');
    const dated = page.locator('.board-card', { hasText: 'Dated and assigned' });
    const people = dated.locator('.card-people');
    const tip = people.locator('.icon-tooltip');
    const sentence = (await people.locator('.visually-hidden').textContent()) ?? '';
    expect(sentence).toMatch(/^Assigned to /);
    await expect(tip).toBeHidden();
    // No title attribute anywhere on the badges.
    expect(await people.evaluate((el) => el.querySelectorAll('[title]').length + (el.hasAttribute('title') ? 1 : 0))).toBe(0);

    // Hover: the names.
    await people.hover();
    await expect(tip).toBeVisible();
    await expect(tip).toHaveText(sentence);
    await expect(tip).toHaveAttribute('aria-hidden', 'true');
    await page.mouse.move(0, 0);
    await expect(tip).toBeHidden();

    // The keyboard: one stop for the group, whatever the number of badges,
    // the tooltip shown while it has focus and dismissed by Escape.
    await expect(people.locator('[tabindex]')).toHaveCount(0);
    await people.evaluate((el) => {
      const before = [...document.querySelectorAll<HTMLElement>('a[href], button, [tabindex="0"]')]
        .filter((e) => e.compareDocumentPosition(el) & Node.DOCUMENT_POSITION_FOLLOWING && e.checkVisibility())
        .pop();
      before?.focus();
    });
    await page.keyboard.press('Tab');
    await expect(people).toBeFocused();
    // Focus says who: an image named by the sentence, not a nameless span.
    await expect(people).toHaveAttribute('role', 'img');
    await expect(people).toHaveAccessibleName(sentence);
    await expect(tip).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(tip).toBeHidden();
    await expect(people).toBeFocused();

    // Heard once: the group's accessible text is the sentence, with neither
    // the letters nor the tooltip repeating it, and no description.
    expect(await people.getAttribute('aria-describedby')).toBeNull();
    const snapshot = await people.ariaSnapshot();
    expect(snapshot.split(sentence).length - 1, snapshot).toBe(1);
  });

  test('the filters are URLs: /tasks/mine opened directly, Unassigned by its chip, Type by its select', async ({
    page,
  }) => {
    await gotoSettled(page, '/tasks/mine');
    await expect(page.locator('.board-filter-chips a[aria-current="page"]')).toHaveText('Mine');
    await expect(page.locator('.board-card', { hasText: 'Dated and assigned' })).toBeVisible();
    await expect(page.locator('.board-card', { hasText: 'Undated, unassigned' })).toHaveCount(0);

    await clickSettled(page, page.locator('.board-filter-chips a', { hasText: 'Unassigned' }));
    await expect(page).toHaveURL(/\/tasks\/unassigned$/);
    await expect(page.locator('.board-filter-chips a[aria-current="page"]')).toHaveText('Unassigned');
    await expect(page.locator('.board-card', { hasText: 'Undated, unassigned' })).toBeVisible();
    await expect(page.locator('.board-card', { hasText: 'Dated and assigned' })).toHaveCount(0);

    // Unassigned and Mechanical: the one Mechanical task is assigned.
    // Choosing alone changes nothing; Apply goes there.
    await page.selectOption('#board-type-filter', { label: 'Mechanical' });
    await expect(page).toHaveURL(/\/tasks\/unassigned$/);
    await clickSettled(page, '#board-type-apply');
    await expect(page).toHaveURL(/\/tasks\/unassigned\/type\/\d+$/);
    await expect(page.locator('.board-no-match-text')).toHaveText('No tasks match these filters.');
    await clickSettled(page, page.locator('.board-no-match-link'));
    await expect(page).toHaveURL(/\/tasks$/);
    await expect(page.locator('.board-filter-chips a[aria-current="page"]')).toHaveText('All');
    await expect(page.locator('.board-card', { hasText: 'Dated and assigned' })).toBeVisible();
  });

  test('the Type select can be stepped through by keyboard without the board redrawing, then applied', async ({
    page,
  }) => {
    await gotoSettled(page, '/tasks');
    const select = page.locator('#board-type-filter');
    // A marker on the live board: a redraw would replace this element.
    await page.locator('.board-columns').evaluate((el) => el.setAttribute('data-e2e-marker', 'kept'));
    // Down to Mechanical, back one, and onto it again, counted from where
    // Mechanical is rather than assuming it is the first type or the last:
    // the list is sorted by name and holds whatever types the specs running
    // alongside this one have made at that moment (a11y-states.spec.ts's,
    // no-sideways-scroll.spec.ts's "E2E overflow type"). A fixed Down, Down,
    // Up, Down ended on "E2E overflow type" with two of them before it.
    const labels = await select.locator('option').allTextContents();
    const at = labels.indexOf('Mechanical');
    expect(at, 'Mechanical is a type, after "All types"').toBeGreaterThan(0);
    expect(await select.evaluate((el) => (el as HTMLSelectElement).selectedIndex)).toBe(0);
    await select.focus();
    for (let i = 0; i < at; ++i) await page.keyboard.press('ArrowDown');
    await page.keyboard.press('ArrowUp');
    await page.keyboard.press('ArrowDown');
    await waitForDomQuiet(page);
    await expect(select).toBeFocused();
    await expect(page).toHaveURL(/\/tasks$/);
    await expect(page.locator('.board-columns[data-e2e-marker="kept"]')).toHaveCount(1);
    await expect(page.locator('#board-type-filter option:checked')).toHaveText('Mechanical');

    await page.keyboard.press('Tab');
    await expect(page.locator('#board-type-apply')).toBeFocused();
    await page.keyboard.press('Enter');
    await expect(page).toHaveURL(/\/tasks\/type\/\d+$/);
    await expect(page.locator('.board-card', { hasText: 'Dated and assigned' })).toBeVisible();
    await expect(page.locator('.board-card', { hasText: 'Undated, unassigned' })).toHaveCount(0);
  });

  test('without JavaScript, "+ New task" and "+ Add" are links to /tasks/new, with both buttons', async ({
    browser,
  }) => {
    const plain = await browser.newContext({ javaScriptEnabled: false, storageState: taskCoachStateFile });
    markUnscripted(plain);
    try {
      const page = await plain.newPage();
      await gotoSettled(page, '/tasks');
      // Page links: no ?wtd= session id, so they open in a new tab too.
      await expect(page.locator('a#board-new-task')).toHaveAttribute('href', /(^|\/)tasks\/new$/);
      await expect(page.locator('a#board-add-done')).toHaveAttribute('href', /(^|\/)tasks\/new\/done$/);
      // The no-JS link still carries its family class once its own is gone.
      await expect(page.locator('a#board-add-done')).toHaveClass(/(^|\s)add-link-button(\s|$)/);
      for (const href of await page
        .locator('a#board-new-task, a[id^="board-add-"], .board-filter-chips a, a.card-title, a.card-move-link')
        .evaluateAll((links) => links.map((a) => a.getAttribute('href') ?? ''))) {
        expect(href).not.toContain('wtd=');
      }
      const reviewHref = await page.locator('a#board-add-review').getAttribute('href');
      const tab = await plain.newPage();
      const opened = await tab.goto(new URL(reviewHref!, page.url()).toString());
      expect(opened?.status()).toBe(200);
      await expect(tab.locator('h1')).toHaveText('New task');
      await expect(tab.locator('a.new-task-back')).toHaveAttribute('href', /(^|\/)tasks$/);
      await tab.close();

      await page.locator('a#board-add-review').click();
      await expect(page).toHaveURL(/\/tasks\/new\/review(\?[^#]*)?$/);
      await expect(page.locator('h1')).toHaveText('New task');
      await expect(page.locator('#task-column option:checked')).toHaveText('Review');

      // Create: stays, empties the title, says so.
      await page.locator('#task-title').fill('Created without JavaScript');
      await page.locator('#task-create').click();
      await expectToast(page, 'Created.');
      await expect(page.locator('#task-title')).toHaveValue('');

      // A blank title, refused in the same words.
      await page.locator('#task-create').click();
      await expect(page.locator('#task-title-error')).toHaveText('Title is required.');

      // Create and open: the new task's page.
      await page.locator('#task-title').fill('Opened without JavaScript');
      await page.locator('#task-create-open').click();
      await expect(page.locator('.task-editor')).toBeVisible();

      await gotoSettled(page, '/tasks');
      const created = page
        .locator('.board-column')
        .nth(2)
        .locator('.board-card', { hasText: 'Created without JavaScript' })
        .first();
      await expect(created).toBeVisible();

      // No "⋯" that cannot work: "Move…", a page link to the task, whose
      // Status select moves it without JavaScript.
      await expect(page.locator('.card-move-slot > button, .card-move-menu')).toHaveCount(0);
      const moveLink = created.locator('a.card-move-link');
      await expect(moveLink).toHaveText('Move…');
      await expect(moveLink).toHaveAccessibleName('Move… Created without JavaScript');
      expect(await moveLink.getAttribute('href')).not.toContain('wtd=');
      await moveLink.click();
      await expect(page).toHaveURL(/\/tasks\/\d+$/);
      await expect(page.locator('h1')).toHaveText('Created without JavaScript');
      await expect(page.locator('#task-status')).toBeVisible();
      await gotoSettled(page, '/tasks');

      // The type filter without JavaScript: the select, then Apply.
      await page.selectOption('#board-type-filter', { label: 'Mechanical' });
      await page.locator('#board-type-apply').click();
      // Apply's post redirects, so the address bar names the filter.
      await expect(page).toHaveURL(/\/tasks\/type\/\d+$/);
      await expect(page.locator('.board-card', { hasText: 'Dated and assigned' })).toBeVisible();
      await expect(page.locator('.board-card', { hasText: 'Created without JavaScript' })).toHaveCount(0);

      // From a deeper board path the redirect is absolute: resolved against
      // /tasks/mine a relative one would land on /tasks/tasks/... (the 404).
      const origin = new URL(page.url()).origin;
      const escapedOrigin = origin.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
      await gotoSettled(page, '/tasks/mine');
      await page.selectOption('#board-type-filter', { label: 'Mechanical' });
      await page.locator('#board-type-apply').click();
      await expect(page).toHaveURL(new RegExp(`^${escapedOrigin}/tasks/mine/type/\\d+$`));
      await expect(page.locator('#board-type-filter option:checked')).toHaveText('Mechanical');
    } finally {
      await plain.close();
    }
  });

  test('the board and the popup fit a 390px screen without scrolling sideways', async ({ page }) => {
    await page.setViewportSize({ width: 390, height: 844 });
    await gotoSettled(page, '/tasks');
    const fits = () => page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth);
    expect(await fits()).toBe(true);
    await openNewTaskPopup(page);
    expect(await fits()).toBe(true);
  });

  // ── The task page (layout overhaul, goal 3) ───────────────────────────────

  // A task of its own for each test below that changes one, made through
  // the popup and opened by a full page load of its URL.
  async function freshTask(page: Page, title: string): Promise<string> {
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    await submitForm(page, [['#task-title', title]], '#task-create-open');
    await waitForDomQuiet(page);
    await expect(page.locator('.task-editor')).toBeVisible();
    const path = new URL(page.url()).pathname;
    await gotoSettled(page, path);
    return path;
  }

  test('the task page: its title as the heading, a breadcrumb, and the line under it', async ({ page }) => {
    await gotoSettled(page, linkedTaskPath);
    await expect(page.getByRole('heading', { level: 1 })).toHaveText('Has a linked description');
    await expect(page.locator('h1')).toHaveCount(1);
    const crumbs = page.getByRole('navigation', { name: 'Breadcrumb' });
    await expect(crumbs.getByRole('link', { name: 'Task board' })).toHaveAttribute('href', /(^|\/)tasks$/);
    await expect(crumbs.locator('[aria-current="page"]')).toHaveText('Has a linked description');
    await expect(page.locator('.task-meta .task-status-pill').first()).toHaveText('Review');
    // Status, Type, Start, End and the rest in the side panel.
    await expect(page.locator('aside[aria-label="Details"] #task-status')).toBeVisible();
    await expect(page.locator('#task-editor-start-date')).toHaveAttribute('type', 'date');
  });

  test('Watch reads "Watching ✓" or "Watch", with aria-pressed', async ({ page }) => {
    await freshTask(page, 'Task page watch fixture');
    const watch = page.locator('#watch-toggle');
    // The creator watches what they create.
    await expect(watch).toHaveText('Watching ✓');
    await expect(watch).toHaveAttribute('aria-pressed', 'true');
    await clickSettled(page, watch);
    await expect(watch).toHaveText('Watch');
    await expect(watch).toHaveAttribute('aria-pressed', 'false');
  });

  test('Status moves the task at once, to the end of that column', async ({ page }) => {
    await freshTask(page, 'Task page status fixture');
    await page.selectOption('#task-status', { label: 'Review' });
    await expectToast(page, 'Moved to Review.');
    await expect(page.locator('.task-meta .task-status-pill').first()).toHaveText('Review');
    await gotoSettled(page, '/tasks');
    // A drafter's Submit for review (another spec's, at any moment) appends
    // a "Site review" task to Review too: the last of the others is this one.
    const review = page.locator('.board-column').nth(2);
    const ours = review
      .locator('.board-card')
      .filter({ hasNot: page.locator('.card-type', { hasText: 'Site review' }) });
    await expect(ours.last()).toContainText('Task page status fixture');
  });

  test('the save bar names what is unsaved, and Revert changes… asks in a popup before restoring it', async ({
    page,
  }) => {
    await freshTask(page, 'Task page save bar fixture');
    await expect(page.locator('#task-unsaved')).toHaveText('No unsaved changes.');
    await expect(page.locator('#task-revert')).toBeHidden();

    await page.locator('#task-editor-title').fill('Task page save bar fixture, edited');
    await page.locator('#task-editor-end-date').fill('2026-12-18');
    await page.locator('#task-editor-end-date').blur();
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: Title and End.');
    await expect(page.locator('#task-revert')).toHaveText('Revert changes…');

    // Asked in the page's popup, "Keep changes" first and focused; keeping
    // them changes nothing and returns to Revert changes….
    await clickSettled(page, '#task-revert');
    const confirm = page.locator('#task-confirm');
    await expect(confirm).toBeVisible();
    await expect(page.locator('#task-confirm-title')).toHaveText('Revert your changes to Title and End?');
    await expect(page.locator('#task-revert-safe')).toHaveText('Keep changes');
    await expect(page.locator('#task-revert-safe')).toBeFocused();
    await expect(page.locator('#task-revert-action')).toHaveText('Revert changes');
    await clickSettled(page, '#task-revert-safe');
    await expect(confirm).toBeHidden();
    await expect(page.locator('#task-revert')).toBeFocused();
    await expect(page.locator('#task-editor-title')).toHaveValue('Task page save bar fixture, edited');

    await clickSettled(page, '#task-revert');
    await clickSettled(page, '#task-revert-action');
    await expect(confirm).toBeHidden();
    await expect(page.locator('#task-editor-title')).toHaveValue('Task page save bar fixture');
    await expect(page.locator('#task-editor-title')).toBeFocused();
    await expect(page.locator('#task-unsaved')).toHaveText('No unsaved changes.');
    await expect(page.locator('#save-task')).toBeDisabled();

    await page.locator('#task-editor-title').fill('Task page save bar fixture, saved');
    await clickSettled(page, '#save-task');
    await expectToast(page, 'Saved.');
    await expect(page.locator('h1')).toHaveText('Task page save bar fixture, saved');
  });

  // Revert changes… writes the loaded values back and cleans the form, and
  // what was written back is the baseline: a keystroke typed straight after
  // it is a change, and Save changes says so.
  test('a keystroke at once after Revert changes… enables Save changes', async ({ page }) => {
    await freshTask(page, 'Task page revert then type fixture');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const title = page.locator('#task-editor-title');
    await title.fill('Task page revert then type fixture, edited');
    await title.blur();
    await expect(page.locator('#task-revert')).toBeVisible();
    await clickSettled(page, '#task-revert');
    await page.locator('#task-revert-action').click();
    await expect(title).toHaveValue('Task page revert then type fixture');
    await expect(title).toBeFocused();
    await page.keyboard.type('x');
    await expect(title).toHaveValue('Task page revert then type fixturex');
    await expect(page.locator('#save-task')).toBeEnabled();
    await expect(page.locator('#task-unsaved')).toHaveText(/^Unsaved changes/);
    await page.keyboard.press('Backspace');
    await expect(page.locator('#save-task')).toBeDisabled();
  });

  // Save changes follows the task page's form (admin polish spec §3):
  // disabled on a clean form, enabled once a field Save changes saves is
  // changed, "Saved ✓" straight after a save.
  test('Save changes is disabled until a field changes', async ({ page }) => {
    await freshTask(page, 'Task page save button fixture');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const save = page.locator('#save-task');
    await expect(save).toBeDisabled();
    await expect(save).toHaveText('Save changes');

    await page.locator('#task-editor-title').fill('Task page save button fixture, edited');
    await expect(save).toBeEnabled();
    await expect(save).toHaveText('Save changes');
    await clickSettled(page, save);
    await expectToast(page, 'Saved.');
    await expect(save).toHaveText('Saved ✓');
    await expect(save).toBeDisabled();
    // Focus left the disabled button for the bar's own words, never <body>.
    await expect(page.locator('#task-unsaved')).toBeFocused();

    // The next change: Save changes again. On the task page (not a popup)
    // leaving now asks first.
    await page.locator('#task-editor-title').fill('Task page save button fixture, edited again');
    await expect(save).toBeEnabled();
    await expect(save).toHaveText('Save changes');
    await page.getByRole('navigation', { name: 'Breadcrumb' }).getByRole('link', { name: 'Task board' }).click();
    await answerLeave(page, 'keep');
    await expect(page.locator('#task-editor-title')).toHaveValue('Task page save button fixture, edited again');
  });

  // The breadcrumb is a plain page link (ui::page_link, no data-in-session):
  // Discard lets the held click through and the browser loads the board,
  // with no Leave page? prompt after it (the marks are cleared first).
  test('Discard on a plain page link loads its address, asking nothing more', async ({ page }) => {
    const path = await freshTask(page, 'Task page leave by breadcrumb fixture');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const asked = nativeDialogs(page);
    await page.locator('#task-editor-title').fill('Task page leave by breadcrumb fixture, never saved');
    await expect(page.locator('#task-form')).toHaveAttribute('data-dirty', '1');

    const crumb = page.getByRole('navigation', { name: 'Breadcrumb' }).getByRole('link', { name: 'Task board' });
    await expect(crumb).not.toHaveAttribute('data-in-session', /.*/);
    await crumb.click();
    await answerLeave(page, 'discard');
    await page.waitForURL(/\/tasks\/?$/);
    await expect(page.locator('#task-editor-title')).toHaveCount(0);
    expect(asked).toEqual([]);

    await gotoSettled(page, path);
    await expect(page.locator('#task-editor-title')).toHaveValue('Task page leave by breadcrumb fixture');
  });

  // form_dirty.js's Back guard, on the task page, which keeps it (the drafted
  // editors store as they go and have none since the working copy): a Back
  // lands on the guard's copy of this entry and asks in #leave-dialog.
  test('the Back question: Escape, Close or a click outside keep editing; Back during a link question keeps the guard; Discard goes back', async ({
    page,
  }) => {
    // Counts popstate events ahead of form_dirty.js's own listener (which
    // stops the event), so the test knows a Back has been handled.
    await page.addInitScript(() => {
      window.addEventListener(
        'popstate',
        () => {
          (window as unknown as { e2ePops: number }).e2ePops =
            ((window as unknown as { e2ePops?: number }).e2ePops ?? 0) + 1;
        },
        true,
      );
    });
    const path = await freshTask(page, 'Task page Back question fixture');
    // An entry of its own before the task page, for Discard to go back to.
    await gotoSettled(page, '/tasks/archive');
    await gotoSettled(page, path);
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const typed = 'Task page Back question fixture, never saved';
    const title = page.locator('#task-editor-title');
    const open = page.locator('dialog#leave-dialog[open]');
    // A task's path is /tasks/<digits>: nothing in it needs escaping.
    const taskUrl = new RegExp(`${path}$`);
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
    const asked = nativeDialogs(page);
    await title.fill(typed);
    await expect(page.locator('#task-form')).toHaveAttribute('data-dirty', '1');
    await guardBack();

    // Each way of closing the Back question other than Discard is Keep
    // editing: still here, still typed, and the next Back asks again.
    for (const [how, dismiss] of [
      ['Escape', () => page.keyboard.press('Escape')],
      ['Close', () => page.locator('#leave-dialog-close').click()],
      ['a click outside', () => page.mouse.click(4, 4)],
    ] as const) {
      await back();
      await expect(open, how).toBeVisible();
      await expect(page.locator('#leave-dialog-title'), how).toHaveText("Discard what you've entered?");
      await expect(page.locator('#leave-keep'), how).toBeFocused();
      await dismiss();
      await expect(open, how).toHaveCount(0);
      await guardBack();
      await expect(page, how).toHaveURL(taskUrl);
      await expect(title, how).toHaveValue(typed);
      await expect(page.locator('#task-form'), how).toHaveAttribute('data-dirty', '1');
    }

    // Back while a link's question is open: the question stays the link's,
    // and Keep editing leaves the history guard in place, so the next Back
    // still asks rather than leaving the page.
    await page.getByRole('navigation', { name: 'Breadcrumb' }).getByRole('link', { name: 'Task board' }).click();
    await expect(open).toBeVisible();
    await back();
    await expect(open).toBeVisible();
    await answerLeave(page, 'keep');
    await expect(page).toHaveURL(taskUrl);
    await guardBack();
    await back();
    await answerLeave(page, 'keep');
    await expect(page).toHaveURL(taskUrl);
    await expect(title).toHaveValue(typed);

    // And Discard from there goes back, asking nothing more.
    await guardBack();
    await back();
    await answerLeave(page, 'discard');
    await expect(page).toHaveURL(/\/tasks\/archive$/);
    await waitForDomQuiet(page);
    await expect(open).toHaveCount(0);
    expect(asked).toEqual([]);

    // Nothing was saved.
    await gotoSettled(page, path);
    await expect(page.locator('#task-editor-title')).toHaveValue('Task page Back question fixture');
  });

  test('a field typed and put back leaves Save changes disabled', async ({ page }) => {
    await freshTask(page, 'Task page revert fixture');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const save = page.locator('#save-task');
    const title = page.locator('#task-editor-title');
    await title.fill('Task page revert fixture, edited');
    await title.blur();
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: Title.');
    await expect(save).toBeEnabled();

    // Back as loaded: the server's "No unsaved changes." and the form agree,
    // so Save changes is disabled again and leaving does not ask.
    await title.fill('Task page revert fixture');
    await title.blur();
    await expect(page.locator('#task-unsaved')).toHaveText('No unsaved changes.');
    await expect(save).toBeDisabled();
    await expect(save).toHaveText('Save changes');
    await expect(page.locator('#task-form')).not.toHaveAttribute('data-dirty', '1');
  });

  // A change undone is no change (confirmation popups spec): the browser
  // compares each field with what it held when the form was loaded or last
  // saved, so a character typed and erased, never leaving the field, is
  // clean at once. Save changes and the status line follow the same mark,
  // so they are read in one go and must agree at every step.
  test('a character typed and erased in Title is no change: Save changes and the status line agree', async ({
    page,
  }) => {
    await freshTask(page, 'Task page undone fixture');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const bar = () =>
      page.evaluate(() => ({
        disabled: (document.getElementById('save-task') as HTMLButtonElement).disabled,
        status: document.getElementById('task-unsaved')!.textContent,
      }));
    await expect.poll(bar).toEqual({ disabled: true, status: 'No unsaved changes.' });

    const title = page.locator('#task-editor-title');
    await title.click();
    await title.press('End');
    await title.press('x');
    await expect.poll(bar).toEqual({ disabled: false, status: 'Unsaved changes.' });
    await title.press('Backspace');
    await expect.poll(bar).toEqual({ disabled: true, status: 'No unsaved changes.' });
    await expect(page.locator('#task-form')).not.toHaveAttribute('data-dirty', '1');
    await expect(title).toHaveValue('Task page undone fixture');
  });

  test('a Type chosen and chosen back is no change', async ({ page }) => {
    await freshTask(page, 'Task page type undone fixture');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const type = page.locator('#task-editor-type');
    const loaded = await type.inputValue();
    const other = await type.evaluate(
      (select: HTMLSelectElement, value) => Array.from(select.options).find((o) => o.value !== value)!.value,
      loaded,
    );
    await type.selectOption(other);
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: Type.');
    await expect(page.locator('#save-task')).toBeEnabled();
    await type.selectOption(loaded);
    await expect(page.locator('#task-unsaved')).toHaveText('No unsaved changes.');
    await expect(page.locator('#save-task')).toBeDisabled();
    await expect(page.locator('#task-form')).not.toHaveAttribute('data-dirty', '1');
  });

  test('typing in another field while a revert is on its way keeps the form dirty', async ({ page }) => {
    await freshTask(page, 'Task page revert race fixture');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const save = page.locator('#save-task');
    const title = page.locator('#task-editor-title');
    await title.fill('Task page revert race fixture, edited');
    await title.blur();
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: Title.');

    // Hold the request that carries the revert, type in the description
    // while it is held (the form is already dirty, so that typing marks
    // nothing new), then let it through. The server finds nothing unsaved in
    // what it was sent; the browser must not take that as clean.
    let release: () => void = () => {};
    const gate = new Promise<void>((resolve) => (release = resolve));
    let heldOne: () => void = () => {};
    const held = new Promise<void>((resolve) => (heldOne = resolve));
    await page.route(/\?wtd=/, async (route) => {
      if (route.request().method() === 'POST') {
        heldOne();
        await gate;
      }
      await route.continue();
    });
    try {
      await title.fill('Task page revert race fixture');
      await title.blur();
      await held;
      await page.locator('#task-editor-description').pressSequentially('Typed during the round trip');
    } finally {
      release();
    }
    // The server's answer is in when the named words give way to the
    // generic ones: it found nothing unsaved in what it was sent, but the
    // words follow the browser's mark, which the description keeps dirty.
    // Its settle must not have cleaned that typing away.
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes.');
    await page.unroute(/\?wtd=/);
    await expect(page.locator('#task-form')).toHaveAttribute('data-dirty', '1');
    await expect(save).toBeEnabled();
    await expect(save).toHaveText('Save changes');

    await page.getByRole('navigation', { name: 'Breadcrumb' }).getByRole('link', { name: 'Task board' }).click();
    await answerLeave(page, 'keep');
    await expect(page.locator('#task-editor-description')).toHaveValue('Typed during the round trip');
    // Its own change has now reached the server.
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: Description.');
  });

  test('typing a comment does not enable Save changes', async ({ page }) => {
    await freshTask(page, 'Task page comment box fixture');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await page.locator('#comment-body').pressSequentially('Not a change to the task');
    await expect(page.locator('#comment-body')).toHaveValue('Not a change to the task');
    await expect(page.locator('#task-form')).not.toHaveAttribute('data-dirty', '1');
    await expect(page.locator('#save-task')).toBeDisabled();
  });

  test('changing Status does not enable Save changes', async ({ page }) => {
    await freshTask(page, 'Task page status save fixture');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await page.selectOption('#task-status', { label: 'Review' });
    await expectToast(page, 'Moved to Review.');
    await expect(page.locator('#task-form')).not.toHaveAttribute('data-dirty', '1');
    await expect(page.locator('#save-task')).toBeDisabled();
  });

  test("a comment's Save edit is disabled until its text changes, and is its own form", async ({ page }) => {
    await freshTask(page, 'Task page comment edit fixture');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await submitForm(page, [['#comment-body', 'A comment to edit.']], '#comment-post');
    const item = page.locator('.comment-thread li', { hasText: 'A comment to edit.' });
    await expect(item).toBeVisible();
    const id = (await item.getAttribute('id'))!.replace('comment-', '');

    await clickSettled(page, `#comment-edit-${id}`);
    const saveEdit = page.locator(`#comment-save-${id}`);
    await expect(saveEdit).toBeDisabled();
    await expect(saveEdit).toHaveText('Save edit');
    await page.locator(`#comment-edit-input-${id}`).fill('A comment to edit. Edited.');
    await expect(saveEdit).toBeEnabled();
    // Typing in the edit marks the edit's form, not the task's.
    await expect(page.locator('#save-task')).toBeDisabled();
    await clickSettled(page, saveEdit);
    await expect(page.locator(`#comment-${id}`)).toContainText('A comment to edit. Edited.');
    await expect(saveEdit).toHaveCount(0);
  });

  test("a refused comment edit keeps what was typed, and Save edit stays enabled", async ({ page }) => {
    await freshTask(page, 'Task page comment edit refusal fixture');
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await submitForm(page, [['#comment-body', 'A comment to blank.']], '#comment-post');
    const item = page.locator('.comment-thread li', { hasText: 'A comment to blank.' });
    await expect(item).toBeVisible();
    const id = (await item.getAttribute('id'))!.replace('comment-', '');

    await clickSettled(page, `#comment-edit-${id}`);
    const input = page.locator(`#comment-edit-input-${id}`);
    await input.fill('   ');
    const saveEdit = page.locator(`#comment-save-${id}`);
    await expect(saveEdit).toBeEnabled();
    await clickSettled(page, saveEdit);
    // Refused: the form is rebuilt with what was typed, still unsaved, so
    // Save edit can be pressed again.
    await expect(page.locator(`#comment-${id}`)).toContainText("A comment can't be empty.");
    await expect(input).toHaveValue('   ');
    await expect(saveEdit).toBeEnabled();
    await expect(saveEdit).toHaveText('Save edit');
  });

  test('assignees are chips: Add a person… adds one, Remove takes them off', async ({ page }) => {
    await freshTask(page, 'Task page assignee fixture');
    await addAssignee(page, studentCredentials.username);
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: Assignees.');
    // A chip is a change for Save changes; the search typed to find it is not.
    await expect(page.locator('#save-task')).toBeEnabled();
    await clickSettled(page, '#save-task');
    await expectToast(page, 'Saved.');

    await gotoSettled(page, new URL(page.url()).pathname);
    const chip = page.locator('#task-editor-assignees-chips .assignee-chip', { hasText: studentCredentials.username });
    await expect(chip).toBeVisible();
    await clickSettled(page, chip.getByRole('button', { name: `Remove ${studentCredentials.username}` }));
    await expect(chip).toHaveCount(0);
    await expect(page.locator('#task-unsaved')).toHaveText('Unsaved changes: Assignees.');
  });

  test('adding and removing an assignee by click leaves a scrolled task page where it was', async ({ page }) => {
    await page.setViewportSize({ width: 1280, height: 420 });
    await freshTask(page, 'Task page assignee scroll fixture');
    const search = page.locator('#task-editor-assignees-search');
    // The field a third of the way down, clear of the save bar pinned at the
    // bottom (so the press needs no scrolling of Playwright's own), and the
    // page left there. Placed again until it stays: Firefox scrolls a
    // control it has just focused into view a frame later, over a scroll
    // made in between. Then the watch starts, from where the page really is.
    const place = async () => {
      let y = 0;
      for (let attempt = 0; attempt < 4; ++attempt) {
        const target = await search.evaluate((el) => {
          const to = Math.round(window.scrollY + el.getBoundingClientRect().top - window.innerHeight / 3);
          window.scrollTo(0, to);
          return to;
        });
        await letScrollSettle(page);
        y = await page.evaluate(() => window.scrollY);
        if (Math.abs(y - target) <= 1) break;
      }
      expect(y, 'the page does not scroll far enough to test keeping its place').toBeGreaterThan(40);
      await watchScroll(page);
      return y;
    };
    const kept = async (y: number, what: string) => {
      await waitForDomQuiet(page);
      expect(await furthestScroll(page), `furthest the page moved for ${what}`).toBeLessThanOrEqual(2);
      expect(Math.abs((await page.evaluate(() => window.scrollY)) - y), `scroll after ${what}`).toBeLessThanOrEqual(2);
      await expect(search).toBeFocused();
    };

    // A control at the top had focus first (the title, edited), so Wt's own
    // focus history holds something far from the picker; then the name is
    // typed, and the match pressed from a scrolled page.
    await page.locator('#task-editor-title').focus();
    await search.focus();
    await search.pressSequentially(studentCredentials.username);
    const match = page.locator('#task-editor-assignees-matches').getByRole('button', {
      name: `Add ${studentCredentials.username}`,
      exact: true,
    });
    await expect(match).toBeVisible();
    await waitForDomQuiet(page);
    let y = await place();
    await clickSettled(page, match);
    await expect(page.locator('#task-editor-assignees-chips')).toContainText(studentCredentials.username);
    await kept(y, 'an add');

    await page.locator('#task-editor-title').focus();
    y = await place();
    await clickSettled(
      page,
      page.locator('#task-editor-assignees-chips').getByRole('button', { name: `Remove ${studentCredentials.username}` }),
    );
    await expect(page.locator('#task-editor-assignees-chips')).not.toContainText(studentCredentials.username);
    await kept(y, 'a removal');
  });

  test('Archive this task… is in the ⋯ menu, and its popup asks for the reason', async ({ page }) => {
    await freshTask(page, 'Task page archive fixture');
    // No reason box on the page itself any more.
    await expect(page.locator('#archive-reason')).toHaveCount(0);
    await openTaskMenu(page);
    await expect(page.locator('#task-more')).toHaveAttribute('aria-expanded', 'true');
    await clickSettled(page, '#archive-toggle');
    await expect(page.locator('#archive-dialog')).toBeVisible();
    await expect(page.locator('#archive-reason')).toBeFocused();

    // Cancel with nothing typed closes it, and archives nothing.
    await clickSettled(page, '#archive-cancel');
    await expect(page.locator('#archive-dialog')).toBeHidden();
    await expect(page.locator('#task-archived-notice')).toHaveCount(0);

    await archiveTask(page, 'Shelved by the task page test.');
    await expect(page.locator('#task-archived-notice')).toBeVisible();
    await expect(page.locator('.comment-thread')).toContainText('Shelved by the task page test.');
  });

  test('the ⋯ menu closes on a press outside it, its own button closes it, and its item still works', async ({ page }) => {
    await freshTask(page, 'Task page outside press fixture');
    await openTaskMenu(page);
    await expect(page.locator('#task-more-menu')).toBeVisible();
    // A press on the page's heading, outside the menu.
    await page.locator('h1').first().click();
    await expect(page.locator('#task-more-menu')).toBeHidden();
    await expect(page.locator('#task-more')).toHaveAttribute('aria-expanded', 'false');

    // Its own button: closed, and it stays closed (no close-then-reopen).
    await openTaskMenu(page);
    await clickSettled(page, '#task-more');
    await expect(page.locator('#task-more-menu')).toBeHidden();
    await page.waitForTimeout(300);
    await expect(page.locator('#task-more-menu')).toBeHidden();

    // A press on the item inside is not "outside".
    await openTaskMenu(page);
    await clickSettled(page, '#archive-toggle');
    await expect(page.locator('#archive-dialog')).toBeVisible();
    await clickSettled(page, '#archive-cancel');
  });

  test('Activity: a Status move, a comment with a mention and a file, in one list in time order', async ({
    page,
  }) => {
    const path = await freshTask(page, 'Task page activity fixture');
    const items = page.locator('.task-activity .activity-list > li');
    await expect(items.first()).toContainText('created this task');

    // The move shows at once, without a reload.
    await page.selectOption('#task-status', { label: 'Review' });
    await expectToast(page, 'Moved to Review.');
    await expect(page.locator('.task-activity')).toContainText('moved this to Review');

    const body = `@${mentionedCredentials.username} the drawings are attached.`;
    await submitForm(page, [['#comment-body', body]], '#comment-post');
    const comment = page.locator('.activity-comment', { hasText: 'the drawings are attached.' });
    await expect(comment).toBeVisible();
    await expect(comment).toContainText(`Mentioned: ${mentionedCredentials.username}`);

    // "Attach a file" is inside the comment box.
    const box = page.locator('.comment-box');
    await expect(box.locator('legend')).toHaveText('Attach a file');
    const filename = `activity-${Date.now()}.txt`;
    await box.locator('input[type="file"]').setInputFiles({
      name: filename,
      mimeType: 'text/plain',
      buffer: Buffer.from('activity'),
    });
    await clickSettled(page, '#attachment-submit');
    await expect(page.locator('.activity-attachment', { hasText: filename })).toBeVisible({ timeout: 20_000 });

    // A full load: the same order, from the server, and no second list.
    await gotoSettled(page, path);
    const texts = await items.allInnerTexts();
    const at = (needle: string) => texts.findIndex((t) => t.includes(needle));
    expect(at('created this task')).toBe(0);
    expect(at('moved this to Review')).toBeGreaterThan(at('created this task'));
    expect(at('the drawings are attached.')).toBeGreaterThan(at('moved this to Review'));
    expect(at(filename)).toBeGreaterThan(at('the drawings are attached.'));
    expect(texts[at(filename)]).toContain('attached a file');
    await expect(page.getByRole('heading', { name: 'Attachments' })).toHaveCount(0);
    await expect(page.getByRole('heading', { name: 'History' })).toHaveCount(0);
    await expect(page.locator('.task-activity ol')).toHaveCount(1);
  });

  test('without JavaScript, a comment is posted, edited and deleted (with its confirmation)', async ({ browser }) => {
    const scripted = await browser.newPage({ storageState: taskCoachStateFile });
    const path = await freshTask(scripted, 'Task page comments without JavaScript');
    await scripted.close();

    const plain = await browser.newContext({ javaScriptEnabled: false, storageState: taskCoachStateFile });
    markUnscripted(plain);
    try {
      const page = await plain.newPage();
      await gotoSettled(page, path);
      await page.locator('#comment-body').fill('Posted without JavaScript.');
      await page.locator('#comment-post').click();
      const item = page.locator('.activity-comment', { hasText: 'Posted without JavaScript.' });
      await expect(item).toBeVisible();
      const id = (await item.getAttribute('id'))!.replace('comment-', '');

      await page.locator(`#comment-edit-${id}`).click();
      await page.locator(`#comment-edit-input-${id}`).fill('Posted, and edited, without JavaScript.');
      await page.locator(`#comment-save-${id}`).click();
      await expect(page.locator(`#comment-${id}`)).toContainText('Posted, and edited, without JavaScript.');

      await page.locator(`#comment-delete-${id}`).click();
      await expect(page.locator(`#comment-${id}`)).toContainText('Delete this comment?');
      await expect(page.locator(`#comment-delete-confirm-${id}-safe`)).toHaveText('Cancel');
      await page.locator(`#comment-delete-confirm-${id}-action`).click();
      await gotoSettled(page, path);
      await expect(page.locator(`#comment-${id} .comment-deleted`)).toBeVisible();
    } finally {
      await plain.close();
    }
  });

  test('the task page fits a 390px screen, with Details collapsed', async ({ page }) => {
    await page.setViewportSize({ width: 390, height: 844 });
    await gotoSettled(page, linkedTaskPath);
    const fits = () => page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth);
    expect(await fits()).toBe(true);
    const toggle = page.locator('#task-details-toggle');
    await expect(toggle).toHaveAttribute('aria-expanded', 'false');
    await expect(page.locator('#task-status')).toBeHidden();
    await clickSettled(page, toggle);
    await expect(toggle).toHaveAttribute('aria-expanded', 'true');
    await expect(page.locator('#task-status')).toBeVisible();
    expect(await fits()).toBe(true);
  });

  test('without JavaScript, the task page saves, moves and archives', async ({ browser }) => {
    const scripted = await browser.newPage({ storageState: taskCoachStateFile });
    const path = await freshTask(scripted, 'Task page without JavaScript');
    await scripted.close();

    const plain = await browser.newContext({ javaScriptEnabled: false, storageState: taskCoachStateFile });
    markUnscripted(plain);
    try {
      const page = await plain.newPage();
      await gotoSettled(page, path);
      await expect(page.locator('h1')).toHaveText('Task page without JavaScript');
      // A plain Save: no list of unsaved fields, no Revert changes….
      await expect(page.locator('#save-task')).toHaveText('Save changes');
      await expect(page.locator('#task-unsaved')).toHaveCount(0);
      await expect(page.locator('#task-revert')).toHaveCount(0);
      // Assignees: a checkbox list inside a closed disclosure.
      await expect(page.locator('#task-editor-assignees details')).not.toHaveAttribute('open', /.*/);
      await expect(
        page.locator(`#task-editor-assignees label:has-text("${studentCredentials.username}")`),
      ).toHaveCount(1);

      await page.locator('#task-editor-title').fill('Task page without JavaScript, saved');
      await page.locator('#save-task').click();
      await expectToast(page, 'Saved.');
      await expect(page.locator('h1')).toHaveText('Task page without JavaScript, saved');

      // A Status chosen and then Save changes (not Move): the task moves and
      // the fields save, in one reply.
      await page.selectOption('#task-status', { label: 'Review' });
      await page.locator('#task-editor-title').fill('Task page without JavaScript, moved');
      await page.locator('#save-task').click();
      await expectToast(page, 'Saved, and moved to Review.');
      await gotoSettled(page, path);
      await expect(page.locator('.task-meta .task-status-pill').first()).toHaveText('Review');
      await expect(page.locator('#task-status option:checked')).toHaveText('Review');
      await expect(page.locator('h1')).toHaveText('Task page without JavaScript, moved');

      // Status: the select, then Move.
      await page.selectOption('#task-status', { label: 'In progress' });
      await page.locator('#task-status-apply').click();
      await expectToast(page, 'Moved to In progress.');

      // "Archive this task…" stands in for the "⋯" menu: a link to the same
      // form as a page.
      await expect(page.locator('#task-more')).toHaveCount(0);
      const archive = page.locator('a#archive-toggle');
      await expect(archive).toHaveAttribute('href', /(^|\/)tasks\/\d+\/archive$/);
      await archive.click();
      await expect(page.locator('h1')).toHaveText('Archive this task?');
      await page.locator('#archive-reason').fill('Archived without JavaScript.');
      await page.locator('#archive-confirm').click();
      await expect(page).toHaveURL(new RegExp(`^https?://[^/]+${path}(\\?[^#]*)?$`));
      await expect(page.locator('#task-archived-notice')).toBeVisible();
      await expect(page.locator('.comment-thread')).toContainText('Archived without JavaScript.');
    } finally {
      await plain.close();
    }
  });
});

// ── The timeline, as a coach ─────────────────────────────────────────────
//
// Two dated tasks of its own in a window of its own (from 2031-03-03, a
// Monday; no other spec dates a task in 2031), so what the table shows there
// is these two and nothing another worker made, and a type of its own.
//
// retries: 0 and serial, as group 3: a retry would make each task twice.
test.describe('the timeline, as a coach', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });
  test.use({ storageState: taskCoachStateFile });

  const FROM = '2031-03-03';
  const VIEW = `/tasks/timeline/from/${FROM}`;
  const TYPE = 'Timeline e2e type';
  const TYPED = 'Timeline e2e, typed and mine';
  const STUDENTS = "Timeline e2e, the student's";

  const nameLink = (page: Page, title: string) => page.locator('a.timeline-task-link', { hasText: title });
  const caption = (page: Page) => page.locator('.timeline-table caption');
  const at = (path: string) => new RegExp(`^https?://[^/]+${path}$`);

  test.beforeAll(async ({ browser }) => {
    test.setTimeout(60_000);
    const page = await browser.newPage({ storageState: taskCoachStateFile });
    await gotoSettled(page, '/tasks/settings');
    await clickSettled(page, '#tasks-settings-add-type');
    await expect(page.locator('#type-dialog')).toBeVisible();
    await submitForm(page, [['#type-form-name', TYPE]], '#type-form-save');
    await expectToastContaining(page, 'Type added.');
    const create = async (title: string, start: string, end: string, who: string, type?: string) => {
      await gotoSettled(page, '/tasks');
      await openNewTaskPopup(page);
      await addAssignee(page, who, '#task-assignees');
      const entries: FormEntry[] = [
        ['#task-title', title],
        ['#task-start', start],
        ['#task-end', end],
      ];
      if (type) entries.push(['#task-type', { option: type }]);
      await submitForm(page, entries, '#task-create');
      await expect(page.locator('#board-dialog')).toBeHidden();
      await expectToast(page, 'Created.');
    };
    await create(TYPED, '2031-03-04', '2031-03-06', taskCoachCredentials.username, TYPE);
    await create(STUDENTS, '2031-03-05', '2031-03-09', studentCredentials.username);
    await page.close();
  });

  test("a task's bar is under its type's group heading", async ({ page }) => {
    await gotoSettled(page, VIEW);
    const typed = page.locator('tbody.timeline-section', { has: nameLink(page, TYPED) });
    await expect(typed.locator('tr.timeline-group')).toHaveText(new RegExp(`^\\s*${TYPE} \\(1\\)\\s*$`));
    await expect(typed.locator('tr.timeline-row', { has: nameLink(page, TYPED) }).locator('td.timeline-bar')).toHaveCount(1);
    const untyped = page.locator('tbody.timeline-section', { has: nameLink(page, STUDENTS) });
    await expect(untyped.locator('tr.timeline-group')).toHaveText(/^\s*No type \(1\)\s*$/);
    await expect(untyped.locator('tr.timeline-row', { has: nameLink(page, STUDENTS) }).locator('td.timeline-bar')).toHaveCount(1);
  });

  test('a name opens the quick look over the timeline, with no history entry, and closing returns to the name', async ({
    page,
  }) => {
    await gotoSettled(page, VIEW);
    const before = await page.evaluate(() => history.length);
    const name = nameLink(page, TYPED);
    await clickSettled(page, name);
    const dialog = page.locator('#timeline-dialog');
    await expect(dialog).toBeVisible();
    await expect(page.locator('#timeline-dialog-title')).toHaveText(TYPED);
    await expect(dialog.locator('.task-editor')).toBeVisible();
    await waitForDomQuiet(page);
    expect(await page.evaluate(() => history.length), 'the quick look made a history entry').toBe(before);
    await expect(page).toHaveURL(at(VIEW));

    await page.keyboard.press('Escape');
    await expect(dialog).toBeHidden();
    await expect(nameLink(page, TYPED)).toBeFocused();
    await waitForDomQuiet(page);
    expect(await page.evaluate(() => history.length)).toBe(before);
    await expect(page).toHaveURL(at(VIEW));
  });

  // A press from a scrolled page, as a reader makes it: the link 24 px below
  // the top of a short window, the scroll left to settle, then pressed. The
  // address is `url`, the table has changed (`changed`), the page never
  // moved, and the pressed link (its successor, by id) has the focus.
  //
  // The body gets a viewport of room below it first: a view with fewer rows
  // makes the document shorter, and the browser then clamps the scroll to
  // the new bottom, which is not the jump this measures.
  async function pressKeepsPlace(page: Page, link: string, url: RegExp, changed: () => Promise<void>) {
    await page.addStyleTag({ content: 'body { padding-bottom: 100vh; }' });
    const y = await page.evaluate((selector) => {
      const element = document.querySelector(selector)!;
      window.scrollTo(0, window.scrollY + element.getBoundingClientRect().top - 24);
      return window.scrollY;
    }, link);
    expect(y, `the page does not scroll far enough to test keeping its place at ${link}`).toBeGreaterThan(20);
    await letScrollSettle(page);
    await watchScroll(page);
    const was = await caption(page).textContent();
    const rows = await page.locator('.timeline-table thead th').count();
    await clickSettled(page, link);
    await expect(page).toHaveURL(url);
    await changed();
    expect([await caption(page).textContent(), await page.locator('.timeline-table thead th').count()]).not.toEqual([
      was,
      rows,
    ]);
    await waitForDomQuiet(page);
    expect(await furthestScroll(page), `furthest the page moved for ${link}`).toBeLessThanOrEqual(4);
    expect(Math.abs((await page.evaluate(() => window.scrollY)) - y), `scroll after ${link}`).toBeLessThanOrEqual(4);
    await expect(page.locator(link)).toBeFocused();
  }

  test('Next, 30 days and Mine change the table and the address in place, after a page load', async ({ page }) => {
    await page.setViewportSize({ width: 1024, height: 360 });
    await gotoSettled(page, VIEW);
    await pressKeepsPlace(page, '#timeline-days-30', at(`${VIEW}/days/30`), async () => {
      await expect(page.locator('.timeline-table thead th')).toHaveCount(31);
      await expect(page.locator('#timeline-days-30')).toHaveAttribute('aria-current', 'page');
    });
    await pressKeepsPlace(page, '#timeline-who-mine', at(`/tasks/timeline/mine/from/${FROM}/days/30`), async () => {
      await expect(caption(page)).toContainText(', your tasks');
      await expect(nameLink(page, TYPED)).toBeVisible();
      await expect(nameLink(page, STUDENTS)).toHaveCount(0);
    });
    await pressKeepsPlace(page, '#timeline-next', at('/tasks/timeline/mine/from/2031-04-02/days/30'), async () => {
      await expect(nameLink(page, TYPED)).toHaveCount(0);
    });
  });

  test('Next, 30 days and Mine change the table and the address in place, after an Ajax link', async ({ page }) => {
    await page.setViewportSize({ width: 1024, height: 360 });
    await gotoSettled(page, '/tasks');
    await clickSettled(page, '#tasks-tab-timeline');
    await expect(page).toHaveURL(/\/tasks\/timeline$/);
    await expect(caption(page)).toBeVisible();
    await waitForDomQuiet(page);
    await pressKeepsPlace(page, '#timeline-next', /\/tasks\/timeline\/from\/\d{4}-\d{2}-\d{2}$/, async () => {
      await expect(page.locator('#timeline-days-14')).toHaveAttribute('aria-current', 'page');
    });
    await pressKeepsPlace(page, '#timeline-days-30', /\/tasks\/timeline\/from\/\d{4}-\d{2}-\d{2}\/days\/30$/, async () => {
      await expect(page.locator('.timeline-table thead th')).toHaveCount(31);
    });
    await pressKeepsPlace(page, '#timeline-who-mine', /\/tasks\/timeline\/mine\/from\/\d{4}-\d{2}-\d{2}\/days\/30$/, async () => {
      await expect(caption(page)).toContainText(', your tasks');
    });
  });

  test("the person select and Show reach that person's timeline", async ({ page }) => {
    await gotoSettled(page, VIEW);
    await page.selectOption('#timeline-person', { label: studentCredentials.username });
    await clickSettled(page, '#timeline-person-show');
    await expect(page).toHaveURL(new RegExp(`^https?://[^/]+/tasks/timeline/person/\\d+/from/${FROM}$`));
    await expect(caption(page)).toContainText(`, ${studentCredentials.username}'s tasks`);
    await expect(nameLink(page, STUDENTS)).toBeVisible();
    await expect(nameLink(page, TYPED)).toHaveCount(0);
    await expect(page.locator('#timeline-person option:checked')).toHaveText(studentCredentials.username);
    // The redraw replaced the button: focus is on its successor, not on
    // whatever Wt.js's focus history held.
    await expect(page.locator('#timeline-person-show')).toBeFocused();
  });

  test('without JavaScript, Next, a size, a chip and Show each load their view', async ({ browser }) => {
    const plain = await browser.newContext({ javaScriptEnabled: false, storageState: taskCoachStateFile });
    markUnscripted(plain);
    try {
      const page = await plain.newPage();
      await gotoSettled(page, VIEW);
      await page.locator('#timeline-next').click();
      await expect(page).toHaveURL(at('/tasks/timeline/from/2031-03-17'));
      await page.locator('#timeline-days-7').click();
      await expect(page).toHaveURL(at('/tasks/timeline/from/2031-03-17/days/7'));
      await expect(page.locator('.timeline-table thead th')).toHaveCount(8);
      await page.locator('#timeline-previous').click();
      await expect(page).toHaveURL(at('/tasks/timeline/from/2031-03-10/days/7'));
      await page.locator('#timeline-previous').click();
      await expect(page).toHaveURL(at(`${VIEW}/days/7`));
      await page.locator('#timeline-who-mine').click();
      await expect(page).toHaveURL(at(`/tasks/timeline/mine/from/${FROM}/days/7`));
      await expect(caption(page)).toContainText(', your tasks');
      await expect(nameLink(page, TYPED)).toBeVisible();
      await page.selectOption('#timeline-person', { label: studentCredentials.username });
      await page.locator('#timeline-person-show').click();
      await expect(page).toHaveURL(new RegExp(`^https?://[^/]+/tasks/timeline/person/\\d+/from/${FROM}/days/7$`));
      await expect(caption(page)).toContainText(`, ${studentCredentials.username}'s tasks`);
      await expect(nameLink(page, STUDENTS)).toBeVisible();
    } finally {
      await plain.close();
    }
  });
});

// ── 4. A student ──────────────────────────────────────────────────────────

// ── A link from another site ─────────────────────────────────────────────

// The session cookie is SameSite=Strict, so the browser leaves it off a
// navigation another site started: a digest's /tasks link opened in webmail
// arrived signed out and showed the 404 to a signed-in member. The fake
// webmail page is served by route() on a host of its own, which is what makes
// the click cross-site.
const WEBMAIL = 'https://webmail.example.invalid/inbox';

async function followLinkFromWebmail(page: Page, path: string) {
  await page.route(WEBMAIL, (route) =>
    route.fulfill({
      contentType: 'text/html',
      body: `<!doctype html><title>Webmail</title><a id="mailed" href="http://localhost:9120${path}">Open it</a>`,
    }),
  );
  await page.goto(WEBMAIL);
  await page.locator('#mailed').click();
}

test.describe('a link from another site', () => {
  test.describe.configure({ retries: 0 });

  test('a signed-in member following a mailed /tasks link lands on the board, not the 404', async ({ browser }) => {
    const context = await browser.newContext({ storageState: taskCoachStateFile });
    const page = await context.newPage();
    try {
      await followLinkFromWebmail(page, '/tasks');
      await expect(page).toHaveURL(/localhost:9120\/tasks$/);
      await expect(page.locator('.board')).toBeVisible();
      await expect(page.locator('h1')).not.toHaveText('Page not found');
    } finally {
      await context.close();
    }
  });

  test('without JavaScript too: the reload is a meta refresh, not a script', async ({ browser }) => {
    const context = await browser.newContext({ storageState: taskCoachStateFile, javaScriptEnabled: false });
    markUnscripted(context);
    const page = await context.newPage();
    try {
      await followLinkFromWebmail(page, '/tasks');
      await expect(page).toHaveURL(/localhost:9120\/tasks$/);
      await expect(page.locator('.board')).toBeVisible();
    } finally {
      await context.close();
    }
  });

  test('a signed-out visitor following the same link still gets the ordinary 404', async ({ browser }) => {
    const context = await browser.newContext();
    const page = await context.newPage();
    try {
      await followLinkFromWebmail(page, '/tasks');
      await expect(page).toHaveURL(/localhost:9120\/tasks$/);
      await expect(page.locator('h1')).toHaveText('Page not found');
    } finally {
      await context.close();
    }
  });
});

test.describe('a student', () => {
  test.use({ storageState: studentStateFile });

  test('reaches the board but not the settings screen', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await expect(page.locator('h1')).toHaveText('Task board');

    // Not merely hidden from the nav — the route itself must refuse, the
    // same distinction admin.spec.ts's signed-in-mentor-vs-/admin assertion
    // makes.
    await gotoSettled(page, '/tasks/settings');
    await expect(page.locator('h1')).toHaveText('Page not found');
    for (const path of ['/tasks/settings/types/new', '/tasks/settings/types/1', '/tasks/settings/types/1/delete']) {
      await gotoSettled(page, path);
      await expect(page.locator('h1')).toHaveText('Page not found');
    }
  });

  test('sees no create controls, and /tasks/new is the ordinary 404', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await expect(page.locator('#board-new-task')).toHaveCount(0);
    await expect(page.locator('[id^="board-add-"]')).toHaveCount(0);
    await gotoSettled(page, '/tasks/new');
    await expect(page.locator('h1')).toHaveText('Page not found');
  });

  test('sees no Settings link in the sub-nav', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await expect(page.locator('.tasks-nav')).not.toContainText('Settings');
  });

  test('the board is accessible on a phone-sized viewport', async ({ page }) => {
    await page.setViewportSize({ width: 390, height: 844 });
    await gotoSettled(page, '/tasks');

    // The move control must still be present on a phone-sized viewport:
    // altinf gates its equivalent on isMobile() in the opposite direction,
    // leaving desktop with no keyboard path at all. This is the same
    // control the coach's keyboard tests above exercise — this assertion is
    // only that it EXISTS here too, not a repeat of the interaction.
    await expect(page.locator('.card-move-slot > button').first()).toBeVisible();

    await scanBothSchemes(page, 'the board is accessible on a phone-sized viewport');
  });

  // The student is who group 3's own fixture actually targets: assigned to
  // "Comment and notification fixture", then edited, moved, commented on,
  // mentioned in, and (via the throwaway account's removal) the subject of
  // an assignee_purged notification too — six of notifications_view's
  // `kind` values, the assignment among them, all reached through real
  // screens.
  //
  // "archived" and "unarchived" join them now that the Archive button
  // exists: group 3's beforeAll has the COACH archive and restore this same
  // task, which is what makes both reach the student's screen at all —
  // unread_for excludes a viewer's own actions, so a restore the student
  // performed would produce nothing for them to read.
  //
  // "created" is not among them, and it is not an omission: a task event
  // notifies the watchers inside its own transaction, and inside
  // create_task's nobody watches the task yet. See group 3's beforeAll.
  test('the notifications screen has no accessibility violations, populated with several notification kinds', async ({
    page,
  }) => {
    await gotoSettled(page, '/notifications');
    await expect(page.locator('.notifications-view li')).not.toHaveCount(0);

    // verb_phrase's rendered SENTENCES, not the raw `kind` token — this is
    // what actually proves each kind reached the screen, not merely that
    // some row exists.
    const text = (await page.locator('.notifications-view').innerText()) ?? '';
    for (const phrase of [
      'assigned you to this task',
      'edited this task',
      'moved this task',
      'commented on this task',
      'mentioned you on this task',
      "removed a departed member from this task's assignees",
      'archived this task',
      'restored this task from the archive',
    ]) {
      expect(text, `notifications screen is missing the "${phrase}" sentence`).toContain(phrase);
    }

    await scanBothSchemes(page, 'the notifications screen has no accessibility violations, populated with several notification kinds');
  });

  // The other two of the three things axe cannot see (this task's own
  // brief) — both against the student's genuinely populated badge, so
  // "opens" and "announces a real count" are exercised against a badge that
  // actually has something to show.
  test('the notification badge opens, closes on Escape, and returns focus', async ({ page }) => {
    await gotoSettled(page, '/tasks');

    const toggle = page.locator('#notification-toggle');
    const panel = page.locator('#notification-panel');

    await toggle.focus();
    await expect(toggle).toBeFocused();
    await expect(toggle).toHaveAttribute('aria-expanded', 'false');
    await expect(panel).toBeHidden();

    await page.keyboard.press('Enter');
    await expect(toggle).toHaveAttribute('aria-expanded', 'true');
    await expect(panel).toBeVisible();

    await page.keyboard.press('Escape');
    await expect(toggle).toHaveAttribute('aria-expanded', 'false');
    await expect(panel).toBeHidden();
    // Focus returns to the button that opened it — not left on the panel
    // that just disappeared, and not thrown to the top of the document.
    await expect(toggle).toBeFocused();
  });

  // The member area is its own band inside the purple header, and its ring
  // (role focus) is paired against that band only ($pair-dark-focus-member):
  // on the purple itself the dark ring is 1.99:1. So no control's ring may
  // reach past the band. The bell is the band's full height less its padding,
  // and with the global 2px offset its 3px ring overhung the band by a pixel
  // top and bottom. Axe does not judge outlines; this measures them.
  test("every member-area control's focus ring stays inside the member band", async ({ page }) => {
    await gotoSettled(page, '/tasks');
    const controls = page.locator('.member-area a, .member-area button');
    const count = await controls.count();
    expect(count).toBeGreaterThan(1);
    for (let i = 0; i < count; i++) {
      const control = controls.nth(i);
      if (!(await control.isVisible())) continue;
      await control.focus();
      await page.keyboard.press('Shift');
      const geometry = await control.evaluate((node) => {
        const cs = getComputedStyle(node);
        const reach = parseFloat(cs.outlineOffset) + parseFloat(cs.outlineWidth);
        const r = node.getBoundingClientRect();
        const band = node.closest('.member-area')!.getBoundingClientRect();
        return {
          name: node.textContent?.trim(),
          focusVisible: node.matches(':focus-visible'),
          style: cs.outlineStyle,
          ring: { top: r.top - reach, bottom: r.bottom + reach },
          band: { top: band.top, bottom: band.bottom },
        };
      });
      expect(geometry.focusVisible, JSON.stringify(geometry)).toBe(true);
      expect(geometry.style, JSON.stringify(geometry)).toBe('solid');
      expect(geometry.ring.top, JSON.stringify(geometry)).toBeGreaterThanOrEqual(geometry.band.top - 0.01);
      expect(geometry.ring.bottom, JSON.stringify(geometry)).toBeLessThanOrEqual(geometry.band.bottom + 0.01);
    }
  });

  test('the notification panel closes when you click elsewhere, and focus stays where you clicked', async ({
    page,
  }) => {
    await gotoSettled(page, '/tasks');

    const toggle = page.locator('#notification-toggle');
    const panel = page.locator('#notification-panel');

    await toggle.click();
    await expect(toggle).toHaveAttribute('aria-expanded', 'true');
    await expect(panel).toBeVisible();

    // A click inside the panel's own badge does not count as outside.
    await panel.click({ position: { x: 2, y: 2 } });
    await expect(panel).toBeVisible();

    await page.getByRole('main').getByRole('heading').first().click();
    await expect(panel).toBeHidden();
    await expect(toggle).toHaveAttribute('aria-expanded', 'false');
    await expect(toggle).not.toBeFocused();

    // Close by the bell, then click elsewhere: nothing reopens or breaks,
    // and the listener has been removed.
    await toggle.click();
    await expect(panel).toBeVisible();
    await toggle.click();
    await expect(panel).toBeHidden();
    await page.getByRole('main').getByRole('heading').first().click();
    await expect(panel).toBeHidden();
    await expect(toggle).toHaveAttribute('aria-expanded', 'false');
  });

  test('the badge announces its count as text, not a bare numeral', async ({ page }) => {
    await gotoSettled(page, '/tasks');

    // The toggle is a bell icon: the visible numeral beside it is
    // aria-hidden, and its accessible name is accessible_name()'s sentence,
    // carried by a visually-hidden span (no aria-label override). So the
    // NAME is what is asserted — a sentence, never a bare numeral.
    const toggle = page.locator('#notification-toggle');
    await expect(toggle).toHaveAccessibleName(/^Notifications: \d+ unread$/);
    await expect(toggle).not.toHaveAccessibleName(/^\d+$/);
  });

  // Last in this describe, deliberately: it clears the student's unread
  // items, which every test above this one depends on still being there.
  // Each notification is read on its own (notifications one at a time), so
  // every row has its own Mark read: marking one task's row must leave
  // another task's alone, and the bell must follow without a reload.
  test("a row's Mark read clears that row only, and the bell follows at once", async ({ page, browser }) => {
    const stamp = Date.now();
    const first = `Notification group one ${stamp}`;
    const second = `Notification group two ${stamp}`;

    // The coach creates two tasks; the student watches both; the coach then
    // comments on each, so the student has one unread row per task.
    const coach = await browser.newContext({ storageState: taskCoachStateFile });
    try {
      const coachPage = await coach.newPage();
      const paths: string[] = [];
      for (const title of [first, second]) {
        await gotoSettled(coachPage, '/tasks');
        await openNewTaskPopup(coachPage);
        await submitForm(coachPage, [['#task-title', title]], '#task-create-open');
        await waitForDomQuiet(coachPage);
        await expect(coachPage.locator('.task-editor')).toBeVisible();
        paths.push(new URL(coachPage.url()).pathname);
      }
      for (const path of paths) {
        await gotoSettled(page, path);
        const watch = page.locator('#watch-toggle');
        await expect(watch).toHaveText('Watch');
        await clickSettled(page, watch);
        await expect(watch).toHaveText('Watching ✓');
      }
      for (const path of paths) {
        await gotoSettled(coachPage, path);
        await submitForm(coachPage, [['#comment-body', `A comment for the notification groups ${stamp}.`]], '#comment-post');
        await expect(coachPage.locator('.comment-body', { hasText: `${stamp}.` })).toBeVisible();
      }
    } finally {
      await coach.close();
    }

    await gotoSettled(page, '/notifications');
    const group = (title: string) => page.locator('.notification-group', { has: page.getByRole('heading', { name: title }) });
    await expect(group(first)).toHaveCount(1);
    await expect(group(second)).toHaveCount(1);

    const toggle = page.locator('#notification-toggle');
    const countOf = async () => {
      const name = (await toggle.evaluate((el) => (el.textContent ?? '').trim())) ?? '';
      const match = /Notifications: (\d+) unread/.exec(name);
      return match ? Number(match[1]) : 0;
    };
    await expect(toggle).toHaveAccessibleName(/^Notifications: \d+ unread$/);
    const before = await countOf();

    // The visible words are short; the name says which row — who did what
    // to which task, and when — and starts with them.
    const markFirst = group(first).getByRole('button', {
      name: new RegExp(`^Mark read: ${taskCoachCredentials.username} commented on ${first}, .+`),
    });
    await expect(markFirst).toHaveCount(1);
    await expect(markFirst).toHaveText('Mark read');
    // Beside its row's sentence on a wide screen, not under it.
    const buttonBox = await markFirst.boundingBox();
    const sentenceBox = await group(first).locator('.notification-detail').boundingBox();
    expect(buttonBox!.x).toBeGreaterThanOrEqual(sentenceBox!.x + sentenceBox!.width - 1);
    await clickSettled(page, markFirst);

    // Its task's only row went, and the group with it; the other task's stayed.
    await expect(group(first)).toHaveCount(0);
    await expect(group(second)).toHaveCount(1);
    // Focus did not fall to <body> with the pressed button: it is on a
    // neighboring row's Mark read, and the page says what happened.
    await expect(page.locator('.notification-mark:focus')).toHaveCount(1);
    await expectToast(page, 'Marked read.');
    // The bell, without a navigation: one fewer.
    await expect(toggle).toHaveAccessibleName(`Notifications: ${before - 1} unread`);

    await scanBothSchemes(page, "a row's Mark read clears that row only, and the bell follows at once");

    await clickSettled(page, page.locator('#notifications-mark-all'));
    await expect(page.locator('.notification-group')).toHaveCount(0);
    await expect(page.locator('#notifications-empty')).toHaveText('You have no unread notifications.');
    await expect(page.locator('#notifications-heading')).toBeFocused();
    await expectToast(page, 'All marked read.');
    await expect(toggle).toHaveAccessibleName('No unread notifications');
  });
});

// ── 5. An account with no unread notifications ─────────────────────────────
//
// tasksAdminCredentials, saved by group 2 the moment it signed in. role
// admin holds use_task_board, same as coach, so the badge appears for it —
// and this account never creates, edits, moves, comments on, or is assigned
// to a task anywhere in this suite. It does watch every review task, as
// every coach and admin does (a drafter's Submit for review makes one), and
// another spec may submit at any moment; so its review notifications are
// marked read first (expectNoUnreadButReviews), and anything unread on any
// other task fails the test. That makes it the "one with none" half of this
// task's own fixture requirement, without depending on running before group
// 3's fixture work — unlike the coach, who ends up with an assignee_purged
// notification of their own by the end of that beforeAll (see its comment
// on why).
test.describe('an account with no unread notifications', () => {
  test.use({ storageState: tasksAdminStateFile });

  test('the badge reports zero as text, and the empty notifications screen is accessible', async ({ page }) => {
    // No task half: the exact zero-count sentence notification_badge.cpp's
    // notification_badge_name() produces — a real phrase, not "0" and not an
    // absent badge. This account is an admin, so it reads the inbox, but
    // contact messages are the mail icon's and never the bell's.
    await expectNoUnreadButReviews(page, async () => {
      await expect(page.locator('#notification-toggle')).toHaveAccessibleName('No unread notifications', {
        timeout: 2_000,
      });
      await expect(page.locator('#notifications-empty')).toHaveText('You have no unread notifications.', {
        timeout: 2_000,
      });
      await expect(page.locator('.notifications-view li')).toHaveCount(0, { timeout: 2_000 });
    });

    await scanBothSchemes(page, 'the badge reports zero as text, and the empty notifications screen is accessible');
  });
});

// ── 6. Blocking a task, as a coach ──────────────────────────────────────
//
// Two fresh tasks per test, never the shared fixtures group 3's beforeAll
// builds — those are read by axe scans and other assertions throughout this
// file, and a blocker link on one of them would change what every one of
// those sees. Titles distinctive enough that no other spec file's own
// locators (hasText, getByText) could ever match them.
//
// retries: 0, matching every other describe in this file that creates its
// own titled fixtures: a retry re-runs the WHOLE test in a fresh worker
// against the SAME already-seeded server, so a retried "a blocker marks the
// card" would leave a second "E2E blocked task" card for the first attempt's
// own locators to match twice.
test.describe('blocking a task, as a coach', () => {
  test.describe.configure({ retries: 0 });
  test.use({ storageState: taskCoachStateFile });

  // Creates a task through the board's own New task popup, the same path
  // group 3's beforeAll fixture uses, and returns its editor's own path —
  // not its id, since every caller below only ever needs to navigate back to
  // it.
  async function createTask(page: Page, title: string): Promise<string> {
    await gotoSettled(page, '/tasks');
    await openNewTaskPopup(page);
    await submitForm(page, [['#task-title', title]], '#task-create-open');
    // "Create and open" sets the internal path straight to the new task's own
    // editor — a client-side path change Wt applies over the existing
    // session, not a full navigation — so this waits for THAT to land rather
    // than trusting the click alone. Identical reasoning to group 3's own
    // createTask, which this cannot reuse: that one closes over the
    // beforeAll's own `page`.
    await waitForDomQuiet(page);
    await expect(page.locator('.task-editor')).toBeVisible();
    return new URL(page.url()).pathname;
  }

  // Drives the card's Move menu directly, the way "a card can be moved by
  // keyboard alone" and group 3's own moveTo() do — there is no
  // moveTaskToDone helper in this file to reuse. Waits for the live region's
  // own confirmation before returning, for the identical reason every
  // blocker-add call below now waits for a genuine row rather than a bare
  // click: Wt serializes one request per session, and the fresh
  // gotoSettled('/tasks') just above can still have a passive "load" ack in
  // flight when the move click fires, queuing the move's own request behind
  // it — a plain click-then-return risks the CALLER's next navigation
  // cancelling that still-queued request before it is ever sent. Polling for
  // the confirmation (as "a card can be moved by keyboard alone" already
  // does) absorbs that delay instead of racing past it.
  async function moveToDone(page: Page, title: string) {
    await gotoSettled(page, '/tasks');
    const card = page.locator('.board-card', { hasText: title });
    await clickSettled(page, card.locator('.card-move-slot > button'));
    await clickSettled(page, card.locator('.card-move-menu button', { hasText: 'Done' }));
    await expectToastContaining(page, 'moved to Done');
  }

  test('a blocker marks the card, and finishing it unmarks it', async ({ page }) => {
    const blockedPath = await createTask(page, 'E2E blocked task');
    await createTask(page, 'E2E blocking task');

    await gotoSettled(page, blockedPath);
    await submitForm(page, [['#blocker-add', { option: 'E2E blocking task' }]], '#blocker-add-submit');
    // A genuine ROW, not the fieldset's own text: the "Add a blocker" <select>
    // still lists every unlinked candidate by name, so a toContainText check
    // against the whole fieldset would pass whether or not the link was
    // really added — and it very nearly shipped that way. Confirmed the hard
    // way: with that weaker assertion this test passed the "toContainText"
    // line while task_db::add_blocker's own request was still queued
    // client-side behind an in-flight "load" ack for this fresh navigation
    // (Wt serializes one request per session), and the test's own next
    // navigation then cancelled that queued request before it was ever
    // sent — leaving the board never actually marked, caught only by the
    // NEXT assertion. Polling for the real row (which only exists once the
    // link is genuinely committed) both proves the link exists and gives the
    // queued request time to flush, instead of racing past it.
    await expect(
      page.locator('.task-editor-blocker', { hasText: 'E2E blocking task' }),
    ).toBeVisible();

    // The board now marks it.
    await gotoSettled(page, '/tasks');
    const card = page.locator('.board-card', { hasText: 'E2E blocked task' });
    await expect(card).toHaveClass(/is-blocked/);
    await expect(card.locator('.card-blocked')).toContainText('1 blocker');
    await expect(card.locator('.card-blocked')).not.toContainText('Blocked by');
    await expect(
      page.locator('.board-card', { hasText: 'E2E blocking task' }).locator('.card-holding-up'),
    ).toContainText('Holding up 1 task');

    // Finishing the blocker clears the mark: task_db::live_blockers()
    // (task_db.cpp) excludes a blocker the moment it is Done or archived, not
    // merely once its link is removed.
    await moveToDone(page, 'E2E blocking task');

    await gotoSettled(page, '/tasks');
    await expect(page.locator('.board-card', { hasText: 'E2E blocked task' })).not.toHaveClass(/is-blocked/);
  });

  // The plan behind this task originally reached for "link A to B, then open
  // B and try to add A" to demonstrate a cycle refusal — but that is the
  // IDENTICAL edge just created, not its reverse, so task_db::add_blocker
  // (task_db.cpp) refuses it as blocker_exists (checked before
  // blocker_cycle in its own refusal order) rather than the cycle this test
  // is actually about. A genuine cycle needs the REVERSE edge: "first" is
  // blocked by "second", and *then* an attempt to make "second" blocked by
  // "first" too — a different (blocked, blocker) pair, refused only because
  // "first" already transitively blocks "second".
  test('a cycle is refused with an explanation, and the fieldset is unchanged', async ({ page }) => {
    const firstPath = await createTask(page, 'E2E cycle first');
    const secondPath = await createTask(page, 'E2E cycle second');

    // "first" is blocked by "second". The row, not the fieldset's own text —
    // see the previous test's comment on why toContainText against
    // .task-editor-blockers is a vacuous match (the picker's own <select>
    // lists every unlinked candidate by name) that both proves nothing and
    // races ahead of the request it is meant to confirm.
    await gotoSettled(page, firstPath);
    await submitForm(page, [['#blocker-add', { option: 'E2E cycle second' }]], '#blocker-add-submit');
    await expect(
      page.locator('.task-editor-blocker', { hasText: 'E2E cycle second' }),
    ).toBeVisible();

    // The other way round: making "second" blocked by "first" too would let
    // them block each other, since "first" already depends on "second".
    await gotoSettled(page, secondPath);
    await submitForm(page, [['#blocker-add', { option: 'E2E cycle first' }]], '#blocker-add-submit');

    // Both halves: the alert summary (every other refusal in this widget's
    // own channel, not the polite live region a cycle refusal used to be
    // announced through) and the field error naming the actual mistake.
    // Scoped to the editor's OWN summary by id: the same page also carries
    // the comment thread's attachment-upload error summary, another
    // role="alert" div, so a bare role selector is ambiguous here.
    await expect(page.locator('#task-editor-summary')).toContainText('could not be added');
    await expect(page.locator('#blocker-add-error')).toContainText('block each other');
    // No row for "first" — the refusal must not have linked it. Scoped to
    // the ROW class rather than the fieldset's own text for the identical
    // reason: "E2E cycle first" is still sitting right there in the
    // "Add a blocker" <select>'s own option list (a refused link stays a
    // valid, unlinked candidate), so a bare toContainText check against the
    // whole fieldset would report "not present" as a false failure on
    // perfectly correct behaviour.
    await expect(
      page.locator('.task-editor-blocker', { hasText: 'E2E cycle first' }),
    ).toHaveCount(0);
  });
});

// ── 7. Contact messages: the mail icon beside the bell ───────────────────
//
// Two inbox readers: the task coach (A) and the tasks admin (B). Both hold
// administer_site, so both have the mail icon (the suite publishes /contact,
// so contact is in use). Every message is filed through submitContactMessage
// (an @example.invalid sender) and deleted in a finally. Other workers file
// messages too, so nothing here asserts a total: each check looks for THIS
// message's own row.
async function openMail(page: Page) {
  const toggle = page.locator('#mail-toggle');
  if ((await toggle.getAttribute('aria-expanded')) !== 'true') {
    await clickSettled(page, toggle);
  }
  await expect(page.locator('#mail-panel')).toBeVisible();
}

function mailRow(page: Page, subject: string) {
  return page
    .locator('#mail-panel .mail-row')
    .filter({ has: page.getByRole('link', { name: subject, exact: true }) });
}

async function readerPage(browser: Browser, storageState: string) {
  const context = await browser.newContext({ storageState });
  return { context, page: await context.newPage() };
}

test.describe('the mail icon beside the bell', () => {
  test.describe.configure({ retries: 0 });

  test('a coach has the mail icon; its panel lists the message, closes on Escape, and View inbox reaches the inbox', async ({
    browser,
  }) => {
    const a = await readerPage(browser, taskCoachStateFile);
    const stamp = Date.now();
    const name = `E2E Mail Panel ${stamp}`;
    const subject = `Mail check ${stamp}`;
    try {
      await submitContactMessage(a.page, {
        name,
        email: 'mail-panel@example.invalid',
        subject,
        body: 'Listed in the mail panel.',
      });
      await gotoSettled(a.page, '/');
      const toggle = a.page.locator('#mail-toggle');
      await expect(toggle).toBeVisible();
      await expect(toggle).toHaveAccessibleName(/^Contact messages: \d+ new$/);
      // Immediately beside the bell, in the member area.
      await expect(a.page.locator('.member-area .mail-badge + .notification-badge')).toHaveCount(1);

      await openMail(a.page);
      await expect(toggle).toHaveAttribute('aria-expanded', 'true');
      const row = mailRow(a.page, subject);
      await expect(row).toHaveCount(1);
      await expect(row.locator('.mail-sender')).toHaveText(name);
      await expect(row.locator('time.mail-time')).toBeVisible();
      expect(await row.getByRole('link').getAttribute('href')).toMatch(/\/admin\/inbox\/\d+$/);
      // "View inbox" is last.
      await expect(a.page.locator('#mail-panel > :last-child')).toHaveId('mail-view-inbox');

      // Escape closes it and puts focus back on the icon.
      await a.page.keyboard.press('Escape');
      await expect(a.page.locator('#mail-panel')).toBeHidden();
      await expect(toggle).toHaveAttribute('aria-expanded', 'false');
      await expect(toggle).toBeFocused();

      // View inbox reaches /admin/inbox.
      await openMail(a.page);
      await clickSettled(a.page, '#mail-view-inbox');
      await expect(a.page).toHaveURL(/\/admin\/inbox$/);
      await expect(a.page.getByRole('link', { name: messageLinkName(name) }).first()).toBeVisible();

      // A row opens its own message, which then is no longer new to A.
      await openMail(a.page);
      await clickSettled(a.page, mailRow(a.page, subject).getByRole('link'));
      await expect(a.page.locator('#inbox-name')).toHaveText(name);
      await openMail(a.page);
      await expect(mailRow(a.page, subject)).toHaveCount(0);
    } finally {
      await deleteContactMessages(a.page, name);
      await a.context.close();
    }
  });

  test("a new message is in every reader's mail panel until each reads it, and handling it drops it for all", async ({
    browser,
  }) => {
    const a = await readerPage(browser, taskCoachStateFile);
    const b = await readerPage(browser, tasksAdminStateFile);
    const stamp = Date.now();
    const name = `E2E Mail Reader ${stamp}`;
    const subject = `Mail reader check ${stamp}`;
    try {
      await submitContactMessage(a.page, {
        name,
        email: 'mail-reader@example.invalid',
        subject,
        body: "Counted in every inbox reader's mail icon.",
      });

      for (const reader of [a.page, b.page]) {
        await gotoSettled(reader, '/');
        await expect(reader.locator('#mail-toggle')).toHaveAccessibleName(/^Contact messages: \d+ new$/);
        await openMail(reader);
        await expect(mailRow(reader, subject)).toHaveCount(1);
      }

      // A opens it, by an in-app link and not a reload: the detail screen's
      // own refresh, after mark_read, is what drops it from A's panel on that
      // same page.
      await gotoSettled(a.page, '/admin/inbox');
      await clickSettled(a.page, a.page.getByRole('link', { name: messageLinkName(name) }).first());
      await expect(a.page.locator('#inbox-name')).toHaveText(name);
      await openMail(a.page);
      await expect(mailRow(a.page, subject)).toHaveCount(0);

      // B never opened it: still there.
      await gotoSettled(b.page, '/');
      await openMail(b.page);
      await expect(mailRow(b.page, subject)).toHaveCount(1);

      // A marks it handled. Neither panel lists it: A's on that same page,
      // B's at B's next page.
      await clickSettled(a.page, '#inbox-mark-handled');
      await expect(a.page.locator('#inbox-status')).toHaveText('Handled');
      await openMail(a.page);
      await expect(mailRow(a.page, subject)).toHaveCount(0);

      await gotoSettled(b.page, '/');
      await openMail(b.page);
      await expect(mailRow(b.page, subject)).toHaveCount(0);
    } finally {
      await deleteContactMessages(a.page, name);
      await a.context.close();
      await b.context.close();
    }
  });

  // Counted once, by the mail icon: the tasks admin carries no task
  // notifications for the whole run but review tasks' (which another spec's
  // Submit for review may add at any moment, and which are marked read
  // before each count: marking them read reads no contact message), so with
  // those read its bell's name is fixed.
  test("a new message leaves the bell's count and panel alone", async ({ browser }) => {
    const b = await readerPage(browser, tasksAdminStateFile);
    const stamp = Date.now();
    const name = `E2E Mail Not Bell ${stamp}`;
    const subject = `Not in the bell ${stamp}`;
    try {
      const bell = b.page.locator('#notification-toggle');
      const bellIsEmpty = async () => {
        await expect(bell).toHaveAccessibleName('No unread notifications', { timeout: 2_000 });
        await expect(bell.locator('.notification-count')).toHaveCount(0, { timeout: 2_000 });
      };
      await expectNoUnreadButReviews(b.page, bellIsEmpty);

      await submitContactMessage(b.page, {
        name,
        email: 'mail-not-bell@example.invalid',
        subject,
        body: 'Never in the bell.',
      });
      await gotoSettled(b.page, '/');
      await openMail(b.page);
      await expect(mailRow(b.page, subject)).toHaveCount(1);
      await b.page.keyboard.press('Escape');

      await expectNoUnreadButReviews(b.page, bellIsEmpty);
      await clickSettled(b.page, bell);
      await expect(b.page.locator('#notification-panel')).toBeVisible();
      await expect(b.page.locator('#notification-panel')).not.toContainText(subject);
      await expect(b.page.locator('#notification-panel')).not.toContainText('Contact messages');
      await expect(b.page.locator('#notification-panel a[href*="/admin/inbox"]')).toHaveCount(0);
    } finally {
      await deleteContactMessages(b.page, name);
      await b.context.close();
    }
  });

  test('a student never has the mail icon', async ({ browser }) => {
    const a = await readerPage(browser, taskCoachStateFile);
    const s = await readerPage(browser, studentStateFile);
    const name = `E2E Mail Student ${Date.now()}`;
    try {
      await submitContactMessage(a.page, {
        name,
        email: 'mail-student@example.invalid',
        body: 'A student cannot open the inbox.',
      });
      for (const path of ['/', '/tasks', '/members']) {
        await gotoSettled(s.page, path);
        await expect(s.page.locator('#notification-toggle')).toBeVisible();
        await expect(s.page.locator('#mail-toggle')).toHaveCount(0);
        await expect(s.page.locator('#mail-panel')).toHaveCount(0);
      }
    } finally {
      await deleteContactMessages(a.page, name);
      await a.context.close();
      await s.context.close();
    }
  });

  // The partner's request. The contact form caps a subject at 200
  // characters (contact_guard's max_subject), so 200 is the longest a real
  // message can carry; it is still many times the panel's width.
  test('a long subject stays on one line, ends in an ellipsis, keeps the sender and time visible and does not widen the panel', async ({
    browser,
  }) => {
    const a = await readerPage(browser, taskCoachStateFile);
    const stamp = Date.now();
    const shortName = `E2E Mail Short ${stamp}`;
    const longName = `E2E Mail Long ${stamp}`;
    const shortSubject = `Short ${stamp}`;
    const longSubject = `Long ${stamp} ` + 'about the robot and the sponsorship and the schedule '.repeat(4);
    const longSubjectTrimmed = longSubject.slice(0, 200).trimEnd();
    try {
      await submitContactMessage(a.page, {
        name: shortName,
        email: 'mail-short@example.invalid',
        subject: shortSubject,
        body: 'A one-line subject.',
      });
      await gotoSettled(a.page, '/');
      await openMail(a.page);
      const panel = a.page.locator('#mail-panel');
      await expect(mailRow(a.page, shortSubject)).toHaveCount(1);
      const shortWidth = (await panel.boundingBox())!.width;

      await submitContactMessage(a.page, {
        name: longName,
        email: 'mail-long@example.invalid',
        subject: longSubjectTrimmed,
        body: 'A subject far wider than the panel.',
      });
      await gotoSettled(a.page, '/');
      await openMail(a.page);

      const shortRow = mailRow(a.page, shortSubject);
      const longRow = mailRow(a.page, longSubjectTrimmed);
      await expect(longRow).toHaveCount(1);

      // The same height as a short row: the subject is one line.
      const shortHeight = await shortRow.locator('.mail-subject').evaluate((el) => el.clientHeight);
      const longHeight = await longRow.locator('.mail-subject').evaluate((el) => el.clientHeight);
      expect(longHeight).toBe(shortHeight);

      // Clipped, with the ellipsis, and the whole subject still in the DOM.
      const subject = longRow.locator('.mail-subject');
      const overflow = await subject.evaluate((el) => ({
        scroll: el.scrollWidth,
        client: el.clientWidth,
        ellipsis: getComputedStyle(el).textOverflow,
        text: el.textContent,
        title: el.getAttribute('title'),
      }));
      expect(overflow.scroll).toBeGreaterThan(overflow.client);
      expect(overflow.ellipsis).toBe('ellipsis');
      expect(overflow.text).toBe(longSubjectTrimmed);
      expect(overflow.title).toBeNull();

      // The time under it is on screen, inside the row.
      const time = longRow.locator('.mail-time');
      await expect(time).toBeVisible();
      const timeBox = (await time.boundingBox())!;
      const rowBox = (await longRow.boundingBox())!;
      expect(timeBox.width).toBeGreaterThan(0);
      expect(timeBox.x + timeBox.width).toBeLessThanOrEqual(rowBox.x + rowBox.width + 0.5);

      // And the panel is exactly as wide as it was with only the short one.
      expect((await panel.boundingBox())!.width).toBe(shortWidth);
    } finally {
      await deleteContactMessages(a.page, shortName);
      await deleteContactMessages(a.page, longName);
      await a.context.close();
    }
  });
});

// ── The task grant ───────────────────────────────────────────────────────
//
// "Allow creating, assigning and archiving tasks", given in Manage to a
// student: "+ New task", anyone in Assignees, and Archive this task…, which a
// student without it never has. Each test makes its own accounts (the tasks
// admin's fresh members), so the shared student fixture keeps no grant.
// It takes the file's retries: each test makes its own accounts (stamped
// names) and its own task (a random title), so a retry finds nothing of the
// first attempt's to match twice.
test.describe('a student holding the task grant', () => {
  const grantMembers = freshMembers({
    prefix: 'e2e-task-grant-',
    adminStateFile: tasksAdminStateFile,
    password: 'northtown-task-grant',
  });

  test.afterAll(async ({ browser }) => {
    await grantMembers.deleteAll(browser);
  });

  // freshMembers names an account "Member <name> <stamp>", the stamp being
  // its username's last segment.
  function displayNameOf(name: string, username: string) {
    return `Member ${name} ${username.slice(username.lastIndexOf('-') + 1)}`;
  }

  async function giveTaskGrant(browser: Browser, username: string) {
    const admin = await grantMembers.adminPage(browser);
    try {
      const id = await openManagePage(admin.page, username);
      const grant = admin.page.locator(`#task-creator-switch-${id}`);
      await expect(grant).not.toBeChecked();
      await expect(grant).toHaveAccessibleName('Creating, assigning and archiving tasks');
      await clickSettled(admin.page, grant);
      await expect(manageStatus(admin.page)).toContainText('can now create, assign and archive tasks.');
      await expect(admin.page.locator(`#task-creator-switch-${id}`)).toBeChecked();
    } finally {
      await admin.context.close();
    }
  }

  test('sees "+ New task", creates a task assigned to another member, and archives it', async ({ browser }) => {
    test.setTimeout(120_000);
    const captain = await grantMembers.create(browser, 'cap');
    const mate = await grantMembers.create(browser, 'mate');
    await giveTaskGrant(browser, captain.username);

    const context = await newContext(browser);
    try {
      const page = await context.newPage();
      await signIn(page, captain);
      await gotoSettled(page, '/tasks');
      await expect(page.locator('#board-new-task')).toBeVisible();
      await expect(page.locator('#board-add-review')).toBeVisible();

      const title = `Handed out ${randomUUID().slice(0, 8)}`;
      await openNewTaskPopup(page);
      await setForm(page, [['#task-title', title]]);
      const mateName = displayNameOf('mate', mate.username);
      await addAssignee(page, mateName, '#task-assignees');
      await clickSettled(page, '#task-create-open');
      await waitForDomQuiet(page);
      await expect(page.locator('.task-editor')).toBeVisible();
      await expect(page.locator('#task-editor-assignees-chips')).toContainText(mateName);

      await archiveTask(page, 'Done with it');
      await gotoSettled(page, '/tasks');
      await expect(page.locator('.board-card', { hasText: title })).toHaveCount(0);
    } finally {
      await context.close();
    }
  });

  // Review Focus 4: the press re-derives what the account may do.
  test('made a parent in another tab, "+ New task" is refused and the board loses the button', async ({
    browser,
  }) => {
    test.setTimeout(120_000);
    const captain = await grantMembers.create(browser, 'lost');
    await giveTaskGrant(browser, captain.username);

    const context = await newContext(browser);
    try {
      const page = await context.newPage();
      await signIn(page, captain);
      await gotoSettled(page, '/tasks');
      await expect(page.locator('#board-new-task')).toBeVisible();
      // The press is what finds the change here, so no tick may draw it first.
      await holdLiveTicks(page);

      const admin = await grantMembers.adminPage(browser);
      try {
        const id = await openManagePage(admin.page, captain.username);
        await setForm(admin.page, [[`#role-select-${id}`, { option: 'Parent' }]]);
        await clickSettled(admin.page, `#apply-role-${id}`);
        await expect(manageStatus(admin.page)).toContainText('to Parent.');
      } finally {
        await admin.context.close();
      }

      await clickSettled(page, '#board-new-task');
      await expect(page.locator('#board-summary')).toHaveText('You are no longer permitted to create tasks.');
      await expect(page.locator('#board-dialog')).toBeHidden();
      await expect(page.locator('#board-new-task')).toHaveCount(0);
      await expect(page.locator('[id^="board-add-"]')).toHaveCount(0);
    } finally {
      await context.close();
    }
  });
});

// ── @mention suggestions (resources/js/mention_suggest.js) ─────────────────
//
// Two board members whose names overlap, one a prefix of the other, as the
// parser's rule 1 fears: "Alex <tag> Smith" and "Alex <tag> Smithers". The tag
// keeps them unique on the shared server and is what the tests type after the
// @ (a query matches the start of any word of a name), so only these two are
// listed, the shorter first.
test.describe('@mention suggestions', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });
  test.use({ storageState: taskCoachStateFile });

  const tag = `q${randomUUID().replace(/-/g, '').slice(0, 6)}`;
  const smith = { username: `e2e-mention-smith-${tag}`, password: 'northtown-mention-smith', name: `Alex ${tag} Smith` };
  const smithers = {
    username: `e2e-mention-smithers-${tag}`,
    password: 'northtown-mention-smithers',
    name: `Alex ${tag} Smithers`,
  };
  let taskPath = '';

  // A browser of its own with nobody signed in. browser.newContext() here
  // would take this block's storageState (the coach's), and a claim in a tab
  // signed in as someone signs that browser out: the coach, for every test.
  const signedOutContext = (browser: Browser) => browser.newContext({ storageState: { cookies: [], origins: [] } });
  const taskTitle = `Mention fixture ${tag}`;

  test.beforeAll(async ({ browser }) => {
    test.setTimeout(120_000);
    const coach = await browser.newPage({ storageState: taskCoachStateFile });
    try {
      await gotoSettled(coach, '/tasks');
      await openNewTaskPopup(coach);
      await submitForm(coach, [['#task-title', taskTitle]], '#task-create-open');
      await waitForDomQuiet(coach);
      await expect(coach.locator('.task-editor')).toBeVisible();
      taskPath = new URL(coach.url()).pathname;
    } finally {
      await coach.close();
    }

    const admin = await browser.newContext({ storageState: tasksAdminStateFile });
    try {
      const page = await admin.newPage();
      for (const who of [smith, smithers]) {
        const claim = await createAccount(page, who.username, who.name, 'Student');
        const claimer = await signedOutContext(browser);
        try {
          await claimAccount(await claimer.newPage(), claim, who.password);
        } finally {
          await claimer.close();
        }
      }
    } finally {
      await admin.close();
    }
  });

  test.afterAll(async ({ browser }) => {
    const admin = await browser.newContext({ storageState: tasksAdminStateFile });
    try {
      const page = await admin.newPage();
      for (const who of [smith, smithers]) await deleteAccountIfPresent(page, who.username);
    } finally {
      await admin.close();
    }
  });

  async function typeInto(page: Page, selector: string, text: string) {
    await waitForDomQuiet(page);
    const field = page.locator(selector);
    await field.click();
    await field.pressSequentially(text);
  }

  const list = (page: Page) => page.locator('#mention-list');

  test('typing @ and the start of a name lists it; Escape closes the list until the cursor leaves the word; Enter inserts', async ({
    page,
  }) => {
    await gotoSettled(page, taskPath);
    const box = page.locator('#comment-body');
    // Said from the start, before any list has opened.
    await expect(box).toHaveAttribute('aria-autocomplete', 'list');
    // The first part of the tag (which only these two names hold a word
    // starting with), so more of the same word can be typed after Escape.
    await typeInto(page, '#comment-body', `Hi @${tag.slice(0, 4)}`);

    await expect(list(page)).toBeVisible();
    await expect(list(page)).toHaveAttribute('role', 'listbox');
    const options = list(page).getByRole('option');
    await expect(options).toHaveText([smith.name, smithers.name]);
    await expect(options.first()).toHaveAttribute('aria-selected', 'true');
    await expect(box).toHaveAttribute('aria-controls', 'mention-list');
    await expect(box).toHaveAttribute('aria-activedescendant', 'mention-option-0');
    await expect(box).toHaveAttribute('aria-autocomplete', 'list');

    // Escape closes it, and typing more of the same word does not reopen it.
    await page.keyboard.press('Escape');
    await expect(list(page)).toBeHidden();
    await expect(box).not.toHaveAttribute('aria-activedescendant', /.*/);
    await page.keyboard.type(tag.slice(4));
    await expect(box).toHaveValue(`Hi @${tag}`);
    await expect(list(page)).toBeHidden();
    // The cursor leaves the word (Home, before the @), then comes back (End).
    await page.keyboard.press('Home');
    await expect(list(page)).toBeHidden();
    await page.keyboard.press('End');
    await expect(list(page)).toBeVisible();
    await expect(options).toHaveText([smith.name, smithers.name]);

    // The arrows move the active name; Enter inserts it, with a space after.
    await page.keyboard.press('ArrowDown');
    await expect(options.nth(1)).toHaveAttribute('aria-selected', 'true');
    await expect(box).toHaveAttribute('aria-activedescendant', 'mention-option-1');
    await page.keyboard.press('ArrowUp');
    await expect(options.first()).toHaveAttribute('aria-selected', 'true');
    await page.keyboard.press('Enter');
    await expect(box).toHaveValue(`Hi @${smith.name} `);
    await expect(list(page)).toBeHidden();
    await expect(box).toBeFocused();

    // Inserted as typing: Ctrl+Z takes it back to what was typed.
    await page.keyboard.press('ControlOrMeta+z');
    await expect(box).toHaveValue(`Hi @${tag}`);
  });

  // An @ typed before a name already in the text: the list filters by that
  // name, and choosing it puts the @ on it with nothing doubled or lost.
  test('an @ typed before an existing name lists it, and a press on it leaves the text whole', async ({ page }) => {
    await gotoSettled(page, taskPath);
    const box = page.locator('#comment-body');
    await typeInto(page, '#comment-body', `Hi ${smith.name}, see`);
    await expect(list(page)).toBeHidden();
    await page.keyboard.press('Home');
    for (let i = 0; i < 3; i++) await page.keyboard.press('ArrowRight');
    await page.keyboard.type('@');
    await expect(box).toHaveValue(`Hi @${smith.name}, see`);
    await expect(list(page)).toBeVisible();
    // Filtered by "Alex", the word after the @.
    await expect(list(page).getByRole('option', { name: smith.name, exact: true })).toBeVisible();
    await list(page).getByRole('option', { name: smith.name, exact: true }).click();
    await expect(box).toHaveValue(`Hi @${smith.name}, see`);
    await expect(box).toBeFocused();
    await expect(list(page)).toBeHidden();
  });

  test('with nothing typed after the @, Tab closes the list and moves on', async ({ page }) => {
    await gotoSettled(page, taskPath);
    const box = page.locator('#comment-body');
    await typeInto(page, '#comment-body', 'cc @');
    await expect(list(page)).toBeVisible();
    await page.keyboard.press('Tab');
    await expect(list(page)).toBeHidden();
    await expect(box).toHaveValue('cc @');
    await expect(box).not.toBeFocused();
  });

  // Review Focus 5: the chosen name, with a longer one that starts with it
  // also listed, reaches that person alone.
  test('choosing the shorter of two overlapping names and posting notifies only that person', async ({
    page,
    browser,
  }) => {
    test.setTimeout(90_000);
    await gotoSettled(page, taskPath);
    const box = page.locator('#comment-body');
    await typeInto(page, '#comment-body', `@${tag}`);
    await expect(list(page).getByRole('option')).toHaveText([smith.name, smithers.name]);
    await page.keyboard.press('Enter');
    await page.keyboard.type('please check the bracket.');
    await expect(box).toHaveValue(`@${smith.name} please check the bracket.`);
    await clickSettled(page, '#comment-post');

    const comment = page.locator('.comment-thread li', { hasText: 'please check the bracket.' });
    await expect(comment).toBeVisible();
    await expect(comment.getByText(/^Mentioned:/)).toHaveText(`Mentioned: ${smith.name}`);

    for (const [who, reached] of [
      [smith, true],
      [smithers, false],
    ] as const) {
      const context = await signedOutContext(browser);
      try {
        const member = await context.newPage();
        await signIn(member, who);
        await gotoSettled(member, '/notifications');
        const view = member.locator('.notifications-view');
        await expect(view).toBeVisible();
        if (reached) {
          await expect(view.locator('.notification-group', { hasText: taskTitle })).toContainText(
            'mentioned you on this task',
          );
        } else {
          await expect(view).not.toContainText(taskTitle);
        }
      } finally {
        await context.close();
      }
    }
  });

  test('with the list closed, Enter in the toolbar field is a newline', async ({ page }) => {
    await gotoSettled(page, taskPath);
    const box = page.locator('#comment-body');
    await typeInto(page, '#comment-body', 'line one');
    await page.keyboard.press('Enter');
    await page.keyboard.type('@zzzznobody');
    await expect(list(page)).toBeHidden();
    await page.keyboard.press('Enter');
    await page.keyboard.type('line three');
    await expect(box).toHaveValue('line one\n@zzzznobody\nline three');
    // The toolbar's own shortcut still works in the same box.
    await page.keyboard.press('ControlOrMeta+a');
    await page.keyboard.press('ControlOrMeta+b');
    await expect(box).toHaveValue('**line one\n@zzzznobody\nline three**');
  });

  test('in the archive popup, Escape closes the list and the popup stays open', async ({ page }) => {
    await gotoSettled(page, taskPath);
    await openTaskMenu(page);
    await clickSettled(page, '#archive-toggle');
    await expect(page.locator('#archive-dialog')).toBeVisible();
    await typeInto(page, '#archive-reason', `Duplicate, ask @${tag}`);
    await expect(list(page)).toBeVisible();
    // Built inside the popup, so it is above it and can be pressed.
    await expect(page.locator('#archive-dialog #mention-list')).toHaveCount(1);
    await page.keyboard.press('Escape');
    await expect(list(page)).toBeHidden();
    await expect(page.locator('#archive-dialog')).toBeVisible();
    await expect(page.locator('#archive-dialog-confirm')).toBeHidden();
    await expect(page.locator('#archive-reason')).toBeFocused();
  });

  test("in the task quick look, Escape closes only the list, never the popup or its question", async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await clickSettled(page, page.locator('.board-card', { hasText: taskTitle }).locator('a.card-title'));
    const dialog = page.locator('#board-dialog');
    await expect(dialog).toBeVisible();
    await expect(dialog.locator('.task-editor')).toBeVisible();
    await typeInto(page, '#board-dialog #comment-body', `Ask @${tag}`);
    // Built inside the popup, so it is above it and can be pressed.
    await expect(dialog.locator('#mention-list')).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(list(page)).toBeHidden();
    await expect(dialog).toBeVisible();
    // The typing is work, but the Escape was the list's: no discard question.
    await expect(page.locator('#board-dialog-confirm')).toBeHidden();
    await expect(dialog.locator('#comment-body')).toBeFocused();
    await expect(dialog.locator('#comment-body')).toHaveValue(`Ask @${tag}`);
  });

  test('choosing a name marks the form unsaved', async ({ page }) => {
    await gotoSettled(page, taskPath);
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    // A comment whose @ word names nobody yet: no name starts with the tag.
    const body = `Choose cc @${tag}`;
    await submitForm(page, [['#comment-body', body]], '#comment-post');
    const item = page.locator('.comment-thread li', { hasText: body });
    await expect(item).toBeVisible();
    const id = (await item.getAttribute('id'))!.replace('comment-', '');

    await clickSettled(page, `#comment-edit-${id}`);
    const input = page.locator(`#comment-edit-input-${id}`);
    const saveEdit = page.locator(`#comment-save-${id}`);
    await expect(input).toBeFocused();
    // The cursor into the @ word, typing nothing: the list opens, the form
    // still clean.
    await page.keyboard.press('ControlOrMeta+End');
    await expect(list(page)).toBeVisible();
    await expect(saveEdit).toBeDisabled();

    // The choice alone is the change.
    await page.keyboard.press('Enter');
    await expect(input).toHaveValue(`Choose cc @${smith.name} `);
    await expect(saveEdit).toBeEnabled();
    await expect(saveEdit).toHaveText('Save edit');
  });
});

// ── A coach editing a member's comment tells the member ────────────────────
test.describe('an edited comment tells its author', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });
  test.use({ storageState: taskCoachStateFile });

  const tag = `q${randomUUID().replace(/-/g, '').slice(0, 6)}`;
  const author = { username: `e2e-edit-author-${tag}`, password: 'northtown-edit-author', name: `Edit Author ${tag}` };
  const taskTitle = `Edit notice fixture ${tag}`;
  let taskPath = '';

  const signedOutContext = (browser: Browser) => browser.newContext({ storageState: { cookies: [], origins: [] } });

  test.beforeAll(async ({ browser }) => {
    test.setTimeout(120_000);
    const coach = await browser.newPage({ storageState: taskCoachStateFile });
    try {
      await gotoSettled(coach, '/tasks');
      await openNewTaskPopup(coach);
      await submitForm(coach, [['#task-title', taskTitle]], '#task-create-open');
      await waitForDomQuiet(coach);
      await expect(coach.locator('.task-editor')).toBeVisible();
      taskPath = new URL(coach.url()).pathname;
    } finally {
      await coach.close();
    }
    const admin = await browser.newContext({ storageState: tasksAdminStateFile });
    try {
      const page = await admin.newPage();
      const claim = await createAccount(page, author.username, author.name, 'Student');
      const claimer = await signedOutContext(browser);
      try {
        await claimAccount(await claimer.newPage(), claim, author.password);
      } finally {
        await claimer.close();
      }
    } finally {
      await admin.close();
    }
  });

  test.afterAll(async ({ browser }) => {
    const admin = await browser.newContext({ storageState: tasksAdminStateFile });
    try {
      await deleteAccountIfPresent(await admin.newPage(), author.username);
    } finally {
      await admin.close();
    }
  });

  test("the author's bell says 'edited your comment' and opening the task reads it", async ({ browser }) => {
    const context = await signedOutContext(browser);
    const member = await context.newPage();
    try {
      await signIn(member, author);
      await gotoSettled(member, taskPath);
      await submitForm(member, [['#comment-body', 'Gear ratio is 4:1.']], '#comment-post');
      const own = member.locator('.comment-thread li', { hasText: 'Gear ratio is 4:1.' });
      await expect(own).toBeVisible();
      const ownId = (await own.getAttribute('id'))!.replace('comment-', '');
      const before = await bellCount(member);

      // The coach edits it.
      const coach = await browser.newPage({ storageState: taskCoachStateFile });
      try {
        await gotoSettled(coach, taskPath);
        await clickSettled(coach, coach.locator(`#comment-edit-${ownId}`));
        await coach.locator(`#comment-edit-input-${ownId}`).fill('Gear ratio is 5:1.');
        await clickSettled(coach, coach.locator(`#comment-save-${ownId}`));
        // The saved body itself, and the form gone: the item as a whole is
        // no proof, because its byline's time ("5:18 pm") contains "5:1",
        // which passed before the save was sent and closed the page on it.
        await expect(coach.locator(`#comment-edit-input-${ownId}`)).toHaveCount(0);
        await expect(coach.locator(`#comment-${ownId} .comment-body`)).toHaveText('Gear ratio is 5:1.');
      } finally {
        await coach.close();
      }

      await gotoSettled(member, '/notifications');
      const group = member.locator('.notification-group', { hasText: taskTitle });
      await expect(group).toContainText('edited your comment');
      await expect(member.locator('#notification-toggle')).toHaveAccessibleName(`Notifications: ${before + 1} unread`);

      await gotoSettled(member, taskPath);
      await expect(member.locator('#notification-toggle')).toHaveAccessibleName(
        before === 0 ? 'No unread notifications' : `Notifications: ${before} unread`,
      );
    } finally {
      await context.close();
    }
  });

  test("a coach's deletion tells the author, in words that carry none of the comment", async ({ browser }) => {
    const context = await signedOutContext(browser);
    const member = await context.newPage();
    try {
      await signIn(member, author);
      await gotoSettled(member, taskPath);
      const text = `Torque limit ${tag} is 40 Nm.`;
      await submitForm(member, [['#comment-body', text]], '#comment-post');
      const own = member.locator('.comment-thread li', { hasText: text });
      await expect(own).toBeVisible();
      const ownId = (await own.getAttribute('id'))!.replace('comment-', '');
      const before = await bellCount(member);

      const coach = await browser.newPage({ storageState: taskCoachStateFile });
      try {
        await gotoSettled(coach, taskPath);
        await clickSettled(coach, coach.locator(`#comment-delete-${ownId}`));
        await clickSettled(coach, coach.locator(`#comment-delete-confirm-${ownId}-action`));
        await expect(coach.locator(`#comment-${ownId} .comment-deleted`)).toBeVisible();
      } finally {
        await coach.close();
      }

      // The bell counts it before the task is opened.
      await gotoSettled(member, '/notifications');
      await expect(member.locator('#notification-toggle')).toHaveAccessibleName(`Notifications: ${before + 1} unread`);
      const group = member.locator('.notification-group', { hasText: taskTitle });
      await expect(group).toContainText('deleted your comment');
      await expect(group).not.toContainText(text);

      // Opening the task reads it: the bell drops back, and the row, shown
      // with read notifications on, reads as read.
      await gotoSettled(member, taskPath);
      await expect(member.locator('#notification-toggle')).toHaveAccessibleName(
        before === 0 ? 'No unread notifications' : `Notifications: ${before} unread`,
      );
      await gotoSettled(member, '/notifications');
      await member.locator('#notifications-show-read').check();
      const readRow = member.locator('.notification-group li.notification-read', { hasText: 'deleted your comment' });
      await expect(readRow).toBeVisible();
      await expect(readRow.locator('[id^="notification-mark-"]')).toHaveText('Mark unread');
      await expect(readRow).not.toContainText(text);
    } finally {
      await context.close();
    }
  });
});
