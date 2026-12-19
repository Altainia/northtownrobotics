import { test, expect, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import { overflowAdminClaimLinkFile, overflowAdminCredentials } from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { accountId, allowAttendanceEditing, createAccount, deleteAccountIfPresent, setAttendanceNumber } from '../accounts';
import { addAssignee, openNewTaskPopup } from '../task-board';
import { E2E_SENDER_DOMAIN, deleteContactMessages, messageLinkName, submitContactMessage } from '../contact-fixtures';
import { GALLERY_PAGE, ROBOT_GALLERY } from '../global-setup';
import { mailedLink } from '../mail-outbox';
import { clickSettled, gotoSettled, setForm, submitForm, waitForDomQuiet } from '../wt-helpers';
import { openSection, sectionIds } from '../sections';
import { expectToastContaining, holdToasts, raiseToast } from '../toasts';
import { pdfBytes, removeSeededDocument, seedDocument, type SeededDocument } from '../document-fixtures';
import { registerTerminalInPopup } from '../terminals';
import { addExtraCredit, addMeeting, assignStudent, deleteScheduleIfPresent, newSchedule } from '../schedules';

// No signed-in screen scrolls the page sideways, on a phone or a laptop.
//
// Wide content (the timeline, Team by day's chart, a wide table) scrolls
// inside a region of its own, never the document. One sweep over every
// signed-in route the suite knows, at 390 x 844 and 1280 x 800, as an admin
// (the one role that reaches every one of them), with enough data in place
// that the wide things are actually wide: a student with a number and two
// door entries, a terminal, and a task with dates on the timeline.
//
// What fails is reported with the elements that reach past the viewport and
// are not inside a box that clips or scrolls them — the thing to fix, rather
// than just "this page is 431px wide".

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;
const STUDENT = 'e2e-overflow-student';
const STUDENT_NAME = 'E2E Overflow Student';
const NUMBER = '730910';
const TERMINAL = 'E2E overflow door';
// A lettering schedule the student is assigned to, its name long and one word
// of it unbroken, so the schedule's page, its forms and the record's card each
// have a long title to wrap at 390 px.
const SCHEDULE = 'E2E overflow schedule Unbrokenschedulenamethatrunsonwithoutanyspaceatall';
const TASK = 'E2E overflow timeline task';
// A coach who assigns the admin a task with a long title, so the admin's
// notification list has a row (and a group heading) to wrap at 390 px.
const NOTIFIER = 'e2e-overflow-notifier';
const NOTIFIER_PASSWORD = 'northtown-overflow-notifier';
// Their display name, long: the timeline's person select is as wide as its
// longest name unless the controls around it let it shrink. Forty
// characters, the longest a name may be (auth/display_name_rules.hpp).
const NOTIFIER_NAME = 'Maximiliana Wolfeschlegelsteinhausenberg';
const LONG_TITLE =
  'Reassemble the intake roller assembly after the bearings arrive ' +
  'Supercalifragilisticexpialidocious-intake-roller-bearing-replacement-checklist';

const VIEWPORTS = [
  { width: 390, height: 844 },
  { width: 1280, height: 800 },
];

async function signIn(page: Page) {
  await gotoSettled(page, '/members');
  await submitForm(
    page,
    [
      ['#signin-username', overflowAdminCredentials.username],
      ['#signin-password', overflowAdminCredentials.password],
    ],
    'main .button-primary',
  );
  await expect(page.locator('.account-panel')).toBeVisible();
}

function utc(at: Date): string {
  return at.toISOString().replace(/\.\d{3}Z$/, 'Z');
}

function isoDay(at: Date): string {
  return at.toISOString().slice(0, 10);
}

// The calendar date in the team's zone, YYYY-MM-DD: what an attendance
// day's address names.
function chicagoDay(at: Date): string {
  return new Intl.DateTimeFormat('en-CA', { timeZone: 'America/Chicago' }).format(at);
}

// The number at the end of the first link on this page whose path starts
// with `prefix` and continues with digits: an entity's id, read off its list.
// `named`: only a link with that text, for a list where other specs add and
// delete rows meanwhile (event-drafts.spec.ts's events sort first and are
// gone by the time this visits them).
async function firstIdUnder(page: Page, prefix: string, named?: string): Promise<string> {
  const id = await page.evaluate(
    ([p, n]) => {
      for (const a of Array.from(document.querySelectorAll('a[href]'))) {
        if (n !== undefined && a.textContent?.trim() !== n) continue;
        const m = new URL((a as HTMLAnchorElement).href).pathname.match(new RegExp(`^${p}(\\d+)$`));
        if (m) return m[1];
      }
      return '';
    },
    [prefix, named] as const,
  );
  expect(id, `no link to ${prefix}<id>`).not.toBe('');
  return id;
}

// How far the timeline's scrolling region overflows its own box sideways.
async function timelineRegionOverflow(page: Page): Promise<number> {
  const region = page.locator('.scroll-region:has(> .timeline-table)');
  await expect(region).toHaveCount(1);
  return region.evaluate((el) => el.scrollWidth - el.clientWidth);
}

// The day `days` days before `day`, both YYYY-MM-DD.
function daysBefore(day: string, days: number): string {
  const at = new Date(`${day}T12:00:00Z`);
  at.setUTCDate(at.getUTCDate() - days);
  return isoDay(at);
}

// What sticks out: every element whose box reaches past the viewport's right
// edge and has no ancestor that clips or scrolls it, deepest first.
async function overflow(page: Page) {
  return page.evaluate(() => {
    const doc = document.documentElement;
    const width = doc.clientWidth;
    const culprits: string[] = [];
    if (doc.scrollWidth > width) {
      // A box that clips or scrolls contains what is laid out inside it —
      // except an absolutely positioned element, whose box belongs to its
      // nearest positioned ancestor: an overflow box below that ancestor
      // does not hold it, which is the trap a .visually-hidden span inside
      // a scrolling row with no positioned ancestor falls into.
      const contained = (el: Element): boolean => {
        let from: Element | null = el.parentElement;
        const position = getComputedStyle(el).position;
        if (position === 'fixed') return true;
        if (position === 'absolute') {
          while (from && from !== document.body && getComputedStyle(from).position === 'static') {
            from = from.parentElement;
          }
          if (!from || from === document.body) return false;
          if (getComputedStyle(from).overflowX !== 'visible') return true;
          return contained(from);
        }
        for (let p = from; p && p !== document.body; p = p.parentElement) {
          if (getComputedStyle(p).overflowX !== 'visible') return true;
          if (getComputedStyle(p).position === 'absolute') return contained(p);
        }
        return false;
      };
      const describe = (el: Element) => {
        const id = el.id ? `#${el.id}` : '';
        const cls = el.getAttribute('class') ? `.${el.getAttribute('class')!.trim().split(/\s+/).join('.')}` : '';
        return `${el.tagName.toLowerCase()}${id}${cls}`;
      };
      for (const el of Array.from(document.body.querySelectorAll('*'))) {
        const r = el.getBoundingClientRect();
        if (r.right > width + 1 && !contained(el)) {
          culprits.push(`${describe(el)} right=${Math.round(r.right)}`);
        }
      }
      // Text runs past its own box too (a long URL in a paragraph, a label
      // wider than its button), and a text node is no element.
      const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
      for (let node = walker.nextNode(); node; node = walker.nextNode()) {
        const range = document.createRange();
        range.selectNodeContents(node);
        const r = range.getBoundingClientRect();
        if (r.width > 0 && r.right > width + 1 && node.parentElement && !contained(node.parentElement)) {
          const parent = node.parentElement;
          if (getComputedStyle(parent).overflowX === 'visible') {
            culprits.push(`text "${(node.textContent ?? '').trim().slice(0, 40)}" in ${describe(parent)} right=${Math.round(r.right)}`);
          }
        }
      }
    }
    return { scrollWidth: doc.scrollWidth, width, culprits: culprits.slice(-8) };
  });
}

// Ends this person's working copy of /admin/pages/frc, whatever state the
// page was left in: lets a store still in flight land (so leaving raises no
// question), then opens the editor afresh and presses Discard my changes when
// a copy is stored.
async function discardMyCopy(page: Page) {
  if (new URL(page.url()).pathname === '/admin/pages/frc') {
    await page
      .waitForFunction(
        () => {
          const wc = (window as unknown as { ntrWorkingCopy?: { pending(id: string): boolean } }).ntrWorkingCopy;
          if (!wc) return true;
          return Array.from(document.querySelectorAll('[data-working-copy]')).every((f) => !wc.pending(f.id));
        },
        undefined,
        { timeout: 15_000 },
      )
      .catch(() => {});
  }
  await gotoSettled(page, '/admin/pages/frc');
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  if (await page.locator('#discard-mine').isVisible()) {
    await clickSettled(page, '#discard-mine');
    await clickSettled(page, '#discard-mine-confirm');
  }
  await expect(page.locator('#unsaved-note')).toHaveCount(0);
}

// Every box that does scroll sideways on this page — the wide thing the page
// itself must not scroll for — is a region a keyboard can reach and a screen
// reader can name: role="region", tabindex="0" (axe's
// scrollable-region-focusable), and aria-labelledby naming an element with
// text. A row of navigation links (the admin tabs) is reached through its
// links and is not one; nor is a form field holding a long value.
async function unlabelledScrollers(page: Page) {
  return page.evaluate(() => {
    const out: string[] = [];
    for (const el of Array.from(document.body.querySelectorAll('*'))) {
      const ox = getComputedStyle(el).overflowX;
      if ((ox !== 'auto' && ox !== 'scroll') || el.scrollWidth <= el.clientWidth + 1) continue;
      if (el.closest('nav') || el.matches('input, textarea, select') || el.closest('dialog:not([open])')) continue;
      const label = (el.getAttribute('aria-labelledby') ?? '')
        .split(/\s+/)
        .map((id) => document.getElementById(id)?.textContent?.trim() ?? '')
        .join(' ')
        .trim();
      if (el.getAttribute('role') !== 'region' || el.getAttribute('tabindex') !== '0' || label === '') {
        out.push(`${el.tagName.toLowerCase()}.${(el.getAttribute('class') ?? '').trim().replace(/\s+/g, '.')} ` +
          `role=${el.getAttribute('role')} tabindex=${el.getAttribute('tabindex')} label="${label}"`);
      }
    }
    return out;
  });
}

test.describe.serial('no page scrolls sideways', () => {
  let studentId = '';
  // The long-titled documents headings the fixture seeds, removed by cleanup.
  let longHeadings: SeededDocument[] = [];
  let taskId = '';
  let key = '';
  let robotId = '';
  let sponsorId = '';
  let eventId = '';
  let typeId = '';
  let entryDay = '';
  let rangeFrom = '';
  let notificationId = '';
  let scheduleId = '';
  let meetingId = '';
  let extraId = '';
  // The gallery fixture page's eight-photo section, and the robot showing a
  // gallery: each album photo's own page is swept.
  let gallerySection = '';
  let galleryRobotId = '';

  test('fixture: an admin, a student with door entries, a terminal and a dated task', async ({ page }) => {
    test.setTimeout(150_000);
    // A documents heading with a long title, one word of it unbroken, beside
    // its grip, Rename…, Delete… and the moves on /admin/documents (a second
    // heading, so the grip is drawn).
    longHeadings = [
      seedDocument({
        heading: `E2E overflow heading with a long title ${'Unbrokenwordthatrunsonandonwithoutanyspace'.repeat(2)} ${randomUUID().slice(0, 8)}`,
        title: 'E2E overflow document',
        roles: ['coach'],
        bytes: pdfBytes('overflow heading'),
      }),
      seedDocument({
        heading: `E2E overflow second heading ${randomUUID().slice(0, 8)}`,
        title: 'E2E overflow second document',
        roles: ['coach'],
        bytes: pdfBytes('overflow second'),
      }),
    ];
    const claim = readFileSync(overflowAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0];
    expect(claim).toBeTruthy();
    await claimAccount(page, claim!, overflowAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page);

    await deleteAccountIfPresent(page, STUDENT);
    await createAccount(page, STUDENT, STUDENT_NAME, 'Student');
    // Setting a number is edit_attendance's, a grant even an admin holds only
    // when given; this admin is this file's alone, so it grants itself.
    await allowAttendanceEditing(page, overflowAdminCredentials.username);
    await setAttendanceNumber(page, STUDENT, NUMBER);
    studentId = (await accountId(page, STUDENT))!;

    // A schedule with two meetings that have ended and one to come, the
    // student assigned from the first: the schedule's page has a row in every
    // table, and the student's record a lettering card with its chart.
    await deleteScheduleIfPresent(page, SCHEDULE);
    scheduleId = await newSchedule(page, SCHEDULE);
    const today = chicagoDay(new Date());
    for (const day of [daysBefore(today, 3), daysBefore(today, 1), daysBefore(today, -5)]) {
      await addMeeting(page, day, '15:00', '18:00');
    }
    meetingId =
      ((await page.locator('#attendance-meetings table tbody tr').first().getAttribute('id')) ?? '').match(
        /^attendance-meeting-(\d+)$/,
      )?.[1] ?? '';
    expect(meetingId).toMatch(/^\d+$/);
    // An extra-credit window yesterday, for its row and its edit page.
    extraId = await addExtraCredit(page, daysBefore(today, 1), '10:00', '11:00');
    await assignStudent(page, studentId, daysBefore(today, 3));

    await gotoSettled(page, '/attendance/terminals');
    key = await registerTerminalInPopup(page, TERMINAL);
    expect(key).not.toBe('');

    const left = new Date(Date.now() - 60 * 60 * 1000);
    const arrived = new Date(left.getTime() - 3 * 60 * 60 * 1000);
    const reply = await page.request.post('/attendance/terminal', {
      headers: { Authorization: `Bearer ${key}`, 'Content-Type': 'application/json' },
      data: JSON.stringify({
        roster_after: 0,
        entries: [
          { id: randomUUID(), number: NUMBER, at: utc(arrived) },
          { id: randomUUID(), number: NUMBER, at: utc(left) },
        ],
      }),
    });
    expect(reply.status()).toBe(200);
    entryDay = chicagoDay(arrived);
    rangeFrom = chicagoDay(new Date(arrived.getTime() - 400 * 86_400_000));

    // A task type, for the board's type filter and the type's own pages.
    await gotoSettled(page, '/tasks/settings');
    await clickSettled(page, page.getByRole('button', { name: '+ Add a type' }));
    await submitForm(page, [['#type-form-name', 'E2E overflow type']], '#type-form-save');
    const typeRow = page.locator('tr[id^="tasks-settings-type-"]', { hasText: 'E2E overflow type' });
    await expect(typeRow).toHaveCount(1);
    typeId = ((await typeRow.getAttribute('id')) ?? '').replace('tasks-settings-type-', '');

    // An existing robot, sponsor and event, read off their lists.
    for (const [list, set, named] of [
      // A seeded robot by name: other workers create robots (this year's,
      // so listed first) and delete them again while this runs.
      ['/admin/robots', (id: string) => (robotId = id), 'Robbie'],
      ['/admin/sponsors', (id: string) => (sponsorId = id), undefined],
      // global-setup's seeded event, which no spec deletes.
      ['/admin/events', (id: string) => (eventId = id), 'Fixture Regional'],
    ] as const) {
      await gotoSettled(page, list);
      set(await firstIdUnder(page, `${list}/`, named));
    }

    await gotoSettled(page, '/admin/robots');
    galleryRobotId = await firstIdUnder(page, '/admin/robots/', 'Guido');
    await gotoSettled(page, `/admin/pages${GALLERY_PAGE}`);
    gallerySection = await page.evaluate(() => {
      const field = Array.from(document.querySelectorAll<HTMLInputElement>('input[id$="-asset-key"]')).find(
        (input) => input.value === 'e2e-eight',
      );
      return field ? field.id.replace(/^section-/, '').replace(/-asset-key$/, '') : '';
    });
    expect(gallerySection, 'no gallery section naming e2e-eight').toMatch(/^\d+$/);

    const now = new Date();
    await gotoSettled(page, '/tasks/new');
    await setForm(page, [
      ['#task-title', TASK],
      ['#task-start', isoDay(new Date(now.getTime() - 3 * 86_400_000))],
      ['#task-end', isoDay(new Date(now.getTime() + 20 * 86_400_000))],
    ]);
    await clickSettled(page, '#task-create-open');
    await expect(page).toHaveURL(/\/tasks\/\d+$/);
    taskId = page.url().match(/\/tasks\/(\d+)$/)![1];

    // A notification for the admin: a coach assigns them a long-titled task.
    await deleteAccountIfPresent(page, NOTIFIER);
    const notifierClaim = await createAccount(page, NOTIFIER, NOTIFIER_NAME, 'Coach');
    const notifier = await page.context().browser()!.newContext();
    try {
      const coach = await notifier.newPage();
      await claimAccount(coach, notifierClaim, NOTIFIER_PASSWORD, { spentAfterPendingIsClaimed: true });
      await gotoSettled(coach, '/members');
      await submitForm(
        coach,
        [
          ['#signin-username', NOTIFIER],
          ['#signin-password', NOTIFIER_PASSWORD],
        ],
        'main .button-primary',
      );
      await expect(coach.locator('.account-panel')).toBeVisible();
      await gotoSettled(coach, '/tasks');
      await openNewTaskPopup(coach);
      await submitForm(coach, [['#task-title', LONG_TITLE]], '#task-create-open');
      await waitForDomQuiet(coach);
      await expect(coach.locator('.task-editor')).toBeVisible();
      await gotoSettled(coach, new URL(coach.url()).pathname);
      await expect(coach.locator('#task-revert')).toBeAttached();
      await waitForDomQuiet(coach);
      await addAssignee(coach, overflowAdminCredentials.username);
      await clickSettled(coach, '#save-task');
      await expectToastContaining(coach, 'Saved.');
    } finally {
      await notifier.close();
    }
    await gotoSettled(page, '/notifications');
    const assigned = page.locator('li.notification-row', { hasText: 'assigned you to this task' });
    await expect(assigned).toHaveCount(1);
    notificationId = ((await assigned.getAttribute('id')) ?? '').replace(/^notification-/, '');
    expect(notificationId).toMatch(/^\d+$/);
  });

  const routes = (): string[] => [
    '/members',
    '/account/password',
    '/account/name',
    '/tasks',
    '/tasks/mine',
    '/tasks/unassigned',
    '/tasks/new',
    `/tasks/${taskId}`,
    `/tasks/${taskId}/archive`,
    `/tasks/${taskId}/copy`,
    '/tasks/timeline',
    '/tasks/timeline/mine',
    '/tasks/timeline/days/7',
    // Seven days with today in the last column: the "Today" label sits at
    // the row's right edge, where on a phone it may spill only inward.
    `/tasks/timeline/from/${daysBefore(chicagoDay(new Date()), 6)}/days/7`,
    '/notifications',
    // The page below a row: the same row again (before/<its id + 1>).
    `/notifications/before/${Number(notificationId) + 1}`,
    '/documents',
    '/tasks/archive',
    '/tasks/find/wheels',
    '/tasks/mine/find/wheels',
    '/tasks/archive/find/wheels',
    '/tasks/settings',
    '/tasks/settings/types/new',
    `/tasks/settings/types/${typeId}`,
    `/tasks/settings/types/${typeId}/delete`,
    `/tasks/type/${typeId}`,
    `/tasks/mine/type/${typeId}`,
    '/admin',
    '/admin/pages',
    '/admin/pages/frc',
    '/admin/pages/frc/preview',
    // The changes view: the viewer's copy, else the draft, else "no draft".
    '/admin/pages/frc/changes',
    // Galleries in every display (global-setup.ts's GALLERY_PAGE): a strip
    // scrolls inside its own named region, never the page.
    '/e2e-galleries',
    '/admin/pages/e2e-galleries',
    // A robot's gallery of five (global-setup.ts's ROBOT_GALLERY): a grid
    // wide, a strip on a phone.
    ROBOT_GALLERY,
    '/admin/robots',
    `/admin/robots/${robotId}`,
    `/admin/robots/${robotId}/preview`,
    `/admin/robots/${robotId}/changes`,
    '/admin/sponsors',
    `/admin/sponsors/${sponsorId}`,
    `/admin/sponsors/${sponsorId}/preview`,
    `/admin/sponsors/${sponsorId}/changes`,
    '/admin/events',
    `/admin/events/${eventId}`,
    `/admin/events/${eventId}/preview`,
    `/admin/events/${eventId}/changes`,
    '/admin/media',
    // The library's other addresses: a chip with a search, a sort, the
    // upload page and an image's own page (the no-JavaScript popup).
    '/admin/media/in/albums/find/e2e-gallery',
    '/admin/media/sort/key',
    '/admin/media/new',
    '/admin/media/image/e2e-gallery.panorama',
    // An album photo's own page, a page's and a robot's.
    `/admin/pages${GALLERY_PAGE}/album/${gallerySection}/2`,
    `/admin/robots/${galleryRobotId}`,
    `/admin/robots/${galleryRobotId}/album/1`,
    '/admin/media/people',
    '/admin/media/people/staff/new',
    '/admin/media/people/alumni/new',
    '/admin/media/people/staff/0',
    '/admin/media/people/alumni/0',
    '/admin/documents',
    '/admin/documents/headings/new',
    '/admin/documents/new',
    // A document's highlight form as a page (the popup without JavaScript),
    // on the long-titled heading's document.
    `/admin/documents/${longHeadings[0]?.id}/highlight`,
    '/admin/media/tasks',
    '/admin/photos',
    '/admin/accounts',
    '/admin/accounts/new',
    `/admin/accounts/${studentId}`,
    `/admin/accounts/${studentId}/delete`,
    `/admin/accounts/${studentId}/name`,
    '/admin/history',
    '/admin/inbox',
    '/admin/inbox/all',
    '/admin/worklists/missing',
    '/admin/worklists/unlisted',
    '/admin/worklists/unused',
    '/admin/worklists/needs-input',
    '/admin/worklists/problems',
    '/admin/worklists/drafts',
    '/admin/worklists/descriptions',
    '/attendance/',
    '/attendance/by-day',
    '/attendance/by-day/days',
    '/attendance/terminals',
    `/attendance/student/${studentId}`,
    `/attendance/student/${studentId}/days`,
    `/attendance/student/${studentId}/day`,
    `/attendance/student/${studentId}/day/${entryDay}`,
    `/attendance/range/${rangeFrom}/${entryDay}`,
    `/attendance/by-day/range/${rangeFrom}/${entryDay}`,
    `/attendance/by-day/range/${rangeFrom}/${entryDay}/days`,
    `/attendance/student/${studentId}/range/${rangeFrom}/${entryDay}`,
    `/attendance/student/${studentId}/range/${rangeFrom}/${entryDay}/days`,
    '/attendance/schedules',
    '/attendance/schedules/new',
    `/attendance/schedules/${scheduleId}`,
    `/attendance/schedules/${scheduleId}/dates`,
    `/attendance/schedules/${scheduleId}/edit`,
    `/attendance/schedules/${scheduleId}/meetings/pattern`,
    `/attendance/schedules/${scheduleId}/meetings/new`,
    `/attendance/schedules/${scheduleId}/meetings/${meetingId}`,
    `/attendance/schedules/${scheduleId}/extra/new`,
    `/attendance/schedules/${scheduleId}/extra/${extraId}`,
    `/attendance/schedules/${scheduleId}/students/assign`,
    `/attendance/schedules/${scheduleId}/students/${studentId}`,
  ];

  for (const viewport of VIEWPORTS) {
    test(`every signed-in screen fits ${viewport.width} px across`, async ({ page }) => {
      test.setTimeout(180_000);
      expect(studentId, 'the fixture test did not run').not.toBe('');
      await page.setViewportSize(viewport);
      await signIn(page);
      const failures: string[] = [];
      const check = async (what: string) => {
        const o = await overflow(page);
        if (o.scrollWidth > o.width) {
          failures.push(`${what}: ${o.scrollWidth} > ${o.width}\n    ${o.culprits.join('\n    ')}`);
        }
        const unlabelled = await unlabelledScrollers(page);
        if (unlabelled.length > 0) {
          failures.push(`${what}: scrolls sideways outside a labelled region\n    ${unlabelled.join('\n    ')}`);
        }
      };
      for (const route of routes()) {
        await gotoSettled(page, route);
        await expect(page.locator('h1').first(), `${route} is not a page`).not.toHaveText('Page not found');
        await check(route);
        if (route === '/tasks') {
          // The quick look: a card's whole task page in the board's popup.
          await clickSettled(page, page.locator('.board-card', { hasText: TASK }).locator('.card-title').first());
          await expect(page.locator('#board-dialog .task-editor')).toBeVisible();
          await check('/tasks, the quick look open');
          await page.keyboard.press('Escape');
          await expect(page.locator('#board-dialog')).toBeHidden();
        }
        if (route === '/admin/media') {
          // An image's popup: its picture beside its facts, or under them. A
          // seeded logo no spec deletes, never the newest tile: that is
          // another worker's upload, which its own test may delete before
          // the press ("That image is no longer in the image list").
          await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
          await clickSettled(page, page.locator('#media-grid > li').getByRole('button', { name: 'sponsor.nasa', exact: true }));
          await expect(page.locator('dialog#media-image-dialog[open]')).toBeVisible();
          await check('/admin/media, an image popup open');
          await page.keyboard.press('Escape');
          await expect(page.locator('dialog#media-image-dialog[open]')).toHaveCount(0);
        }
        if (route === `/admin/pages${GALLERY_PAGE}`) {
          // An album photo's popup, its strip of the whole album inside it.
          await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
          const grid = page.locator(`#section-${gallerySection}-album-photos`);
          await openSection(page, `section-${gallerySection}`);
          await clickSettled(page, grid.locator('ul.album-grid > li > button[data-album-key]').nth(1));
          await expect(page.locator('dialog#album-photo-dialog[open]')).toBeVisible();
          await check(`/admin/pages${GALLERY_PAGE}, an album photo's popup open`);
          await page.keyboard.press('Escape');
          await expect(page.locator('dialog#album-photo-dialog[open]')).toHaveCount(0);
        }
        if (route === '/admin/pages/frc') {
          // A section whose heading is sixty unbroken characters: its bar
          // wraps or clips inside itself, never widening the page.
          await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
          const [firstSection] = await sectionIds(page);
          try {
            await openSection(page, firstSection);
            await setForm(page, [[`#${firstSection}-heading`, 'W'.repeat(60)]]);
            await expect(page.locator(`#${firstSection} > details > summary`)).toContainText('W'.repeat(60));
            await check(`${route}, a section with a 60-character heading`);
          } finally {
            // The heading typed is stored as this person's working copy of
            // /admin/pages/frc: discarded here, whatever happened above.
            await discardMyCopy(page);
          }
          // The preview of this person's working copy: its note over the
          // page. The route list's own visit has no copy, so this makes one
          // and discards it again.
          try {
            await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
            await setForm(page, [['#page-meta-description', `Overflow preview ${viewport.width}`]]);
            await clickSettled(page, '#preview-draft');
            await page.waitForURL(/\/admin\/pages\/frc\/preview$/);
            await gotoSettled(page, '/admin/pages/frc/preview');
            await expect(page.locator('#preview-note h2')).toHaveText('Preview of your changes — not on the site');
            await check('/admin/pages/frc/preview, with a copy');
          } finally {
            await discardMyCopy(page);
          }
        }
        if (viewport.width === 390 && route.startsWith('/tasks/timeline')) {
          // Seven and fourteen days fit a phone: their region does not scroll.
          expect(await timelineRegionOverflow(page), `${route}'s timeline scrolls at 390 px`).toBeLessThanOrEqual(1);
        }
        if (route === '/tasks/timeline') {
          // The widest window there is: thirty day columns.
          await gotoSettled(page, '/tasks/timeline/days/30');
          await expect(page.locator('.timeline-table thead th')).toHaveCount(31);
          await check('/tasks/timeline/days/30');
          // Thirty days is wider than a phone: it scrolls, inside its region.
          if (viewport.width === 390) {
            expect(await timelineRegionOverflow(page), '/tasks/timeline/days/30 does not scroll in its region').toBeGreaterThan(0);
          }
        }
      }
      expect(failures, failures.join('\n')).toEqual([]);
    });
  }

  // The signed-out form pages a new member reaches by link: the claim page
  // for a fresh account, and the verify page for a fresh address, its
  // confirmed state (a verify link is spent on its first visit, so both
  // widths are measured on that one load) and an invalid link's.
  test('the claim and verify pages fit both widths', async ({ page, browser }) => {
    test.setTimeout(150_000);
    const username = 'e2e-overflow-claimer';
    const password = 'northtown-overflow-claimer';
    await signIn(page);
    await deleteAccountIfPresent(page, username);
    // A mentor: a Student holds no address to confirm (students-no-email spec).
    const claim = await createAccount(page, username, 'E2E Overflow Claimer', 'Mentor');
    const visitor = await browser.newContext();
    try {
      const v = await visitor.newPage();
      const fits = async (what: string) => {
        for (const viewport of VIEWPORTS) {
          await v.setViewportSize(viewport);
          const o = await overflow(v);
          expect(o.scrollWidth, `${what} at ${viewport.width}: ${o.culprits.join(', ')}`).toBeLessThanOrEqual(o.width);
        }
      };
      await gotoSettled(v, claim);
      await expect(v.locator('#claim-password')).toBeVisible();
      await fits('the claim page');
      await gotoSettled(v, `/claim/${'0'.repeat(64)}`);
      await fits('an invalid claim link');

      await claimAccount(v, claim, password, { spentAfterPendingIsClaimed: true });
      await gotoSettled(v, '/members');
      await submitForm(v, [['#signin-username', username], ['#signin-password', password]], 'main .button-primary');
      await expect(v.locator('.account-panel')).toBeVisible();
      const address = `${username}@example.invalid`;
      await v.locator('#email-address').fill(address);
      await clickSettled(v, '#email-save');
      await expect(v.locator('#email-status')).toBeVisible();
      const verify = await mailedLink(address, /\/verify\/[0-9a-f]{64}/);
      await v.setViewportSize(VIEWPORTS[0]);
      await gotoSettled(v, verify);
      await expect(v.locator('.verify-page h1')).not.toHaveText('That link is no longer valid');
      await fits('the verify page, confirmed');
      await gotoSettled(v, `/verify/${'0'.repeat(64)}`);
      await expect(v.locator('.verify-page h1')).toHaveText('That link is no longer valid');
      await fits('an invalid verify link');
    } finally {
      await visitor.close();
      await deleteAccountIfPresent(page, username);
    }
  });

  // Its own test, filing and deleting its own message, so no other test sees
  // the inbox's counts move. A visitor types the name, address and subject,
  // none of which needs a space (review #34).
  test('a message page with a long name, address and subject fits both widths', async ({ page }) => {
    test.setTimeout(150_000);
    const sender = `Overflow ${randomUUID().slice(0, 8)} ${'n'.repeat(80)}`;
    await signIn(page);
    try {
      await submitContactMessage(page, {
        name: sender,
        email: `${'x'.repeat(200)}${E2E_SENDER_DOMAIN}`,
        subject: 's'.repeat(200),
        body: 'A long sender.',
      });
      await gotoSettled(page, '/admin/inbox/all');
      const link = page.getByRole('link', { name: messageLinkName(sender) }).first();
      const path = new URL((await link.getAttribute('href'))!, page.url()).pathname;
      expect(path).toMatch(/^\/admin\/inbox\/\d+$/);
      for (const viewport of VIEWPORTS) {
        await page.setViewportSize(viewport);
        await gotoSettled(page, path);
        await expect(page.locator('#inbox-email')).toBeVisible();
        const o = await overflow(page);
        expect(o.scrollWidth, `${path} at ${viewport.width}: ${o.culprits.join(', ')}`).toBeLessThanOrEqual(o.width);
      }
    } finally {
      await deleteContactMessages(page, sender);
    }
  });

  // The list's only way into a message is its subject link, so on a phone it
  // must be on screen as the list opens, never reached by scrolling the region.
  test('the inbox subject link is inside the phone viewport without scrolling', async ({ page }) => {
    test.setTimeout(150_000);
    const sender = `Reach ${randomUUID().slice(0, 8)}`;
    await signIn(page);
    try {
      await submitContactMessage(page, {
        name: sender,
        email: `reach${E2E_SENDER_DOMAIN}`,
        subject: 'A subject that is fairly long for a narrow phone screen',
        body: 'Reachable.',
      });
      await page.setViewportSize({ width: 390, height: 844 });
      await gotoSettled(page, '/admin/inbox');
      const link = page.getByRole('link', { name: messageLinkName(sender) }).first();
      await expect(link).toBeVisible();
      const box = (await link.boundingBox())!;
      expect(box.x).toBeGreaterThanOrEqual(0);
      const scrolled = await link.evaluate((el) => {
        const region = el.closest('.scroll-region');
        return region ? region.scrollLeft : 0;
      });
      expect(scrolled).toBe(0);
      // Horizontally on screen, and wide enough to read, with the region unscrolled.
      expect(box.x + box.width).toBeLessThanOrEqual(390);
      expect(box.width).toBeGreaterThan(120);
    } finally {
      await deleteContactMessages(page, sender);
    }
  });

  // Three toasts at the foot of a phone's page, each with long words, stay
  // inside it (src/widgets/toast.hpp).
  test('three toasts at 390 cause no sideways scroll', async ({ page }) => {
    await page.setViewportSize(VIEWPORTS[0]);
    await gotoSettled(page, '/');
    for (const words of ['Saved.', `Added ${'w'.repeat(120)}.`, 'Published the page Our robots and its menu label.']) {
      await raiseToast(page, words);
    }
    await holdToasts(page);
    await expect(page.locator('#toast-list .toast:not([hidden])')).toHaveCount(3);
    const o = await overflow(page);
    expect(o.scrollWidth, `three toasts at 390: ${o.culprits.join(', ')}`).toBeLessThanOrEqual(o.width);
    const box = await page.locator('#toast-list').boundingBox();
    expect(box!.x).toBeGreaterThanOrEqual(0);
    expect(box!.x + box!.width).toBeLessThanOrEqual(390);
  });

  test('cleanup: the student, the type and the terminal go', async ({ page }) => {
    for (const seeded of longHeadings) removeSeededDocument(seeded);
    longHeadings = [];
    await signIn(page);
    await deleteScheduleIfPresent(page, SCHEDULE);
    await deleteAccountIfPresent(page, STUDENT);
    await deleteAccountIfPresent(page, NOTIFIER);
    if (typeId !== '') {
      await gotoSettled(page, `/tasks/settings/types/${typeId}/delete`);
      if ((await page.locator('#type-delete-action').count()) > 0) {
        await clickSettled(page, '#type-delete-action');
      }
    }
    // A terminal still live is revoked: there is no deleting one.
    if (key !== '') {
      await gotoSettled(page, '/attendance/terminals');
      const revoke = page.getByRole('button', { name: `Revoke ${TERMINAL}`, exact: true });
      if ((await revoke.count()) > 0) {
        await clickSettled(page, revoke);
        await clickSettled(page, page.getByRole('button', { name: `Revoke ${TERMINAL} now`, exact: true }));
        await expectToastContaining(page, `Revoked ${TERMINAL}.`);
      }
    }
  });
});
