import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import {
  eventDraftsAdminClaimLinkFile,
  eventDraftsAdminCredentials,
  eventDraftsAdminStateFile,
  eventDraftsStateFile,
  TEAM_TIME_ZONE,
} from '../playwright.config';
import { CLAIM_LINK, manageStatus, openManagePage } from '../accounts';
import { claimAccount } from '../claim-flow';
import { freshMembers, newContext } from '../fresh-member';
import { clickSettled, gotoSettled, markUnscripted, setForm, submitForm, waitForDomQuiet } from '../wt-helpers';
import { scanBothSchemes } from '../axe-scan';

// The event editor on drafts (drafts Part B): Submit for review writes the event's
// draft and never the live event; a new event is Not on site (in neither
// Upcoming Events nor the schedule) until a coach publishes it; and a stale
// second Save draft is refused with the typing kept. An event has no image,
// so its editor has no picker.
//
// Every event here is one the test makes and deletes. Every account signs in
// once and each test opens a browser from that saved sign-in. Serial, retries
// 0: the first test spends this file's own single-use claim link.
test.describe.configure({ mode: 'serial', retries: 0 });

const PASSWORD = 'northtown-event-drafts-secret';
const members = freshMembers({ prefix: 'e2e-edraft-', adminStateFile: eventDraftsAdminStateFile, password: PASSWORD });

// Upcoming, whatever day the suite runs on.
const UPCOMING_DATE = '2099-04-18';
const UPCOMING_TIME = '09:00';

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

// A browser signed in as `who`, from the sign-in the setup test saved.
async function as(
  browser: Browser,
  who: 'coach' | 'drafter',
  javaScriptEnabled = true,
): Promise<{ context: BrowserContext; page: Page }> {
  const context = await browser.newContext({ storageState: eventDraftsStateFile(who), javaScriptEnabled });
  if (!javaScriptEnabled) markUnscripted(context);
  return { context, page: await context.newPage() };
}

async function scripted(page: Page) {
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
}

// As the account `page` is signed in as: a new event (Not on site), its
// editor open on a page load, nothing saved. Returns the editor's path.
async function newEvent(page: Page) {
  await gotoSettled(page, '/admin/events');
  await clickSettled(page, '#new-event');
  await page.waitForURL(/\/admin\/events\/\d+$/);
  const path = new URL(page.url()).pathname;
  await gotoSettled(page, path);
  await scripted(page);
  return path;
}

// The event editor's Publish… and its confirmation's Publish (scripted).
async function publish(page: Page) {
  await clickSettled(page, '#publish-event');
  await expect(page.locator('dialog#editor-dialog[open] #publish-confirm')).toBeVisible();
  await clickSettled(page, '#publish-confirm');
  await expect(page.locator('#event-editor-live')).toContainText('Published.');
}

// Deletes the event whose editor is at `path`, through Delete event… and its
// confirmation, when it is there.
async function deleteEventAt(page: Page, path: string) {
  await gotoSettled(page, path);
  if ((await page.locator('#delete-event').count()) === 0) return;
  await scripted(page);
  await clickSettled(page, '#delete-event');
  await clickSettled(page, '#delete-event-confirm');
  await page.waitForURL(/\/admin\/events(\?|$)/);
  await waitForDomQuiet(page);
}

// Whether a visitor (no session) finds `title` on Upcoming Events and on the
// schedule.
async function visitorSees(browser: Browser, title: string, shown: boolean) {
  const context = await browser.newContext();
  try {
    const page = await context.newPage();
    for (const path of ['/upcoming-events', '/schedule']) {
      await gotoSettled(page, path);
      await expect(page.locator('main').getByText(title, { exact: true }), `${title} on ${path}`).toHaveCount(
        shown ? 1 : 0,
      );
    }
  } finally {
    await context.close();
  }
}

test.describe('Event drafts', () => {
  let coach: Account;
  let drafter: Account;

  test.afterAll(async ({ browser }) => {
    test.setTimeout(60_000 + members.count() * 8_000);
    await members.deleteAll(browser);
  });

  test('the event-drafts admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(eventDraftsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, eventDraftsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, eventDraftsAdminCredentials);
    await page.context().storageState({ path: eventDraftsAdminStateFile });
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
        await context.storageState({ path: eventDraftsStateFile(who) });
      } finally {
        await context.close();
      }
    }
  });

  test('a new upcoming event is in neither Upcoming Events nor the schedule until a coach publishes it', async ({
    browser,
  }) => {
    test.setTimeout(150_000);
    const title = `E2E New Event ${Date.now().toString(36)}`;
    const { context, page } = await as(browser, 'coach');
    let path = '';
    try {
      path = await newEvent(page);
      await expect(page.locator('.editor-title-pills')).toContainText('Not on site');
      await expect(page.locator('#event-state-text')).toHaveText('This event is not on the site.');
      // No image, so no picker.
      await expect(page.locator('#picker-dialog')).toHaveCount(0);
      await setForm(page, [
        ['#event-title', title],
        ['#event-date', UPCOMING_DATE], ['#event-start-time', UPCOMING_TIME],
        ['#event-location', 'Northtown build space'],
        // A later end day with no end time: timed, so never "all day".
        ['#event-ends-later-day', { checked: true }],
      ]);
      await setForm(page, [['#event-end-date', '2099-04-19']]);
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#event-editor-live')).toHaveText('Submitted for review.');
      await expect(page.locator('#draft-banner-text')).toContainText('This event is not on the site yet.');

      // The list says so in words (the row is the live event's).
      await gotoSettled(page, '/admin/events');
      const row = page.locator('main tr').filter({ has: page.locator(`a[href$="${path}"]`) });
      await expect(row).toContainText('Not on site, with a draft');
      // The list's Starts keeps the forms the editor takes (the live row's).
      await expect(row.locator('.event-row-starts')).toHaveText(/^\d{4}-\d{2}-\d{2} \d{2}:\d{2}$/);

      await visitorSees(browser, title, false);

      // The preview draws it on Upcoming Events and in its season.
      await gotoSettled(page, `${path}/preview`);
      await expect(page.locator('#preview-note h2')).toHaveText('Preview of a draft — not on the site');
      await expect(page.locator('main').getByText(title, { exact: true })).toHaveCount(2);
      await scanBothSchemes(page, "an event's draft preview");

      await gotoSettled(page, path);
      await scripted(page);
      await expect(page.locator('#publish-event')).toHaveText('Publish draft…');
      await publish(page);
      await expect(page.locator('.editor-title-pills')).toContainText('Live');
      await expect(page.locator('#draft-banner')).toHaveCount(0);
      await visitorSees(browser, title, true);

      // Live now, so the list's row is this event's: its Ends is the end
      // date alone, as the editor's date picker takes it, never "all day".
      await gotoSettled(page, '/admin/events');
      const live = page.locator('main tr').filter({ has: page.locator(`a[href$="${path}"]`) });
      await expect(live.locator('.event-row-starts')).toHaveText(`${UPCOMING_DATE} ${UPCOMING_TIME}`);
      await expect(live.locator('.event-row-ends')).toHaveText('2099-04-19');
      await gotoSettled(page, path);
      await scripted(page);

      // Unpublish takes it off both again.
      await clickSettled(page, '#unpublish-event');
      await clickSettled(page, '#unpublish-confirm');
      await expect(page.locator('#event-editor-live')).toContainText('Unpublished.');
      await visitorSees(browser, title, false);
    } finally {
      try {
        if (path) await deleteEventAt(page, path);
      } finally {
        await context.close();
      }
    }
  });

  test('the date and time pickers: a box hides and clears its part with scripts, and every field shows without', async ({
    browser,
  }) => {
    test.setTimeout(150_000);
    const title = `E2E Event Times ${Date.now().toString(36)}`;
    const { context, page } = await as(browser, 'coach');
    let path = '';
    try {
      path = await newEvent(page);
      await expect(page.locator('#event-date')).toHaveAttribute('type', 'date');
      await expect(page.locator('#event-start-time')).toHaveAttribute('type', 'time');
      // Starts at is required while All day is unticked (part_toggle.js).
      await expect(page.locator('#event-start-time')).toHaveAttribute('aria-required', 'true');
      // Nothing ends yet: Ends at and End date are hidden behind their boxes.
      await expect(page.locator('#event-end-time')).toBeHidden();
      await expect(page.locator('#event-end-date')).toBeHidden();

      await setForm(page, [
        ['#event-title', title],
        ['#event-date', UPCOMING_DATE],
        ['#event-start-time', UPCOMING_TIME],
        ['#event-has-end-time', { checked: true }],
      ]);
      await expect(page.locator('#event-end-time')).toBeVisible();
      await setForm(page, [
        ['#event-end-time', '17:00'],
        ['#event-ends-later-day', { checked: true }],
      ]);
      await expect(page.locator('#event-end-date')).toBeVisible();
      await setForm(page, [['#event-end-date', '2099-04-20']]);
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#event-editor-live')).toHaveText('Submitted for review.');

      // Unticking a box hides its field and clears it.
      await setForm(page, [['#event-has-end-time', { checked: false }]]);
      await expect(page.locator('#event-end-time')).toBeHidden();
      await expect(page.locator('#event-end-time')).toHaveValue('');

      // All day hides both times, and clears them.
      await setForm(page, [['#event-all-day', { checked: true }]]);
      await expect(page.locator('#event-start-time')).toBeHidden();
      await expect(page.locator('#event-has-end-time')).toBeHidden();
      await expect(page.locator('#event-start-time')).toHaveValue('');
      await expect(page.locator('#event-start-time')).not.toHaveAttribute('aria-required');
      // Each change is stored at once: this person's copy holds them.
      await expect(page.locator('#discard-mine')).toBeVisible();
      await clickSettled(page, '#save-draft');
      // Not 'Submitted for review.': the live region still holds the first
      // Submit's, so it passes before this one's reply arrives, and the next
      // navigation then cut it off. The copy ending comes only with this
      // Submit's reply.
      await expect(page.locator('#discard-mine')).toBeHidden();
      await expect(page.locator('#event-editor-summary')).toBeHidden();

      // The list shows the stored values as the editor takes them.
      await gotoSettled(page, '/admin/events');
      const row = page.locator('main tr').filter({ has: page.locator(`a[href$="${path}"]`) });
      await expect(row).toContainText('Not on site, with a draft');

      // Reopened, the draft's All day and end date are what the form holds.
      await gotoSettled(page, path);
      await scripted(page);
      await expect(page.locator('#event-all-day')).toBeChecked();
      await expect(page.locator('#event-ends-later-day')).toBeChecked();
      await expect(page.locator('#event-end-date')).toHaveValue('2099-04-20');
      await expect(page.locator('#event-start-time')).toBeHidden();
      // Drawn with All day ticked: not required. Unticked again: required.
      await expect(page.locator('#event-start-time')).not.toHaveAttribute('aria-required');
      await setForm(page, [['#event-all-day', { checked: false }]]);
      await expect(page.locator('#event-start-time')).toHaveAttribute('aria-required', 'true');
      // Ticked back, a change undone: the form is clean again for leaving.
      await setForm(page, [['#event-all-day', { checked: true }]]);

      // Without JavaScript every field shows, whatever its box says, and
      // none is marked required: the refusal names the field instead.
      const plain = await as(browser, 'coach', false);
      try {
        await gotoSettled(plain.page, path);
        for (const id of ['#event-date', '#event-start-time', '#event-end-time', '#event-end-date']) {
          await expect(plain.page.locator(id)).toBeVisible();
        }
        await expect(plain.page.locator('#event-start-time')).not.toHaveAttribute('aria-required');
      } finally {
        await plain.context.close();
      }
    } finally {
      try {
        if (path) await deleteEventAt(page, path);
      } finally {
        await context.close();
      }
    }
  });

  test('without JavaScript a box rendered ticked can be unticked, and stays unticked once saved', async ({ browser }) => {
    test.setTimeout(150_000);
    const title = `E2E Event Untick ${Date.now().toString(36)}`;
    const { context, page } = await as(browser, 'coach');
    let path = '';
    try {
      // Both end parts on, saved with scripts.
      path = await newEvent(page);
      await setForm(page, [
        ['#event-title', title],
        ['#event-date', UPCOMING_DATE],
        ['#event-start-time', UPCOMING_TIME],
        ['#event-has-end-time', { checked: true }],
        ['#event-ends-later-day', { checked: true }],
      ]);
      await setForm(page, [
        ['#event-end-time', '17:00'],
        ['#event-end-date', '2099-04-20'],
      ]);
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#event-editor-live')).toHaveText('Submitted for review.');

      // Without JavaScript a plain post omits an unticked box: the form
      // reads that as unticked (ui::form_checkbox), never as "unchanged".
      const plain = await as(browser, 'coach', false);
      try {
        await gotoSettled(plain.page, path);
        await expect(plain.page.locator('#event-has-end-time')).toBeChecked();
        await expect(plain.page.locator('#event-ends-later-day')).toBeChecked();
        await submitForm(
          plain.page,
          [
            ['#event-has-end-time', { checked: false }],
            ['#event-ends-later-day', { checked: false }],
          ],
          '#save-draft',
        );
        await expect(plain.page.locator('#event-editor-live')).toHaveText('Submitted for review.');

        // A fresh load draws the draft as stored.
        await gotoSettled(plain.page, path);
        await expect(plain.page.locator('#event-has-end-time')).not.toBeChecked();
        await expect(plain.page.locator('#event-ends-later-day')).not.toBeChecked();
        await expect(plain.page.locator('#event-end-time')).toHaveValue('');
        await expect(plain.page.locator('#event-end-date')).toHaveValue('');
      } finally {
        await plain.context.close();
      }
    } finally {
      try {
        if (path) await deleteEventAt(page, path);
      } finally {
        await context.close();
      }
    }
  });

  test('the public schedule shows times, and an event that has started is under Happening now', async ({ browser }) => {
    test.setTimeout(180_000);
    const stamp = Date.now().toString(36);
    const onNow = `E2E Event On Now ${stamp}`;
    const later = `E2E Event Later ${stamp}`;
    // All day from yesterday to tomorrow (UTC dates): on now in any team zone.
    const day = (offset: number) => new Date(Date.now() + offset * 86_400_000);
    const iso = (d: Date) => d.toISOString().slice(0, 10);
    // With its year when that is not this year, as the schedule prints it:
    // this year is the team's (the server's NORTHTOWN_TIMEZONE), never the
    // browser's UTC one, which differs for hours around New Year.
    const thisYear = Number(
      new Intl.DateTimeFormat('en-US', { year: 'numeric', timeZone: TEAM_TIME_ZONE }).format(new Date()),
    );
    const shown = (d: Date) =>
      d.toLocaleDateString('en-US', {
        weekday: 'short', month: 'short', day: 'numeric', timeZone: 'UTC',
        ...(d.getUTCFullYear() === thisYear ? {} : { year: 'numeric' }),
      });
    const { context, page } = await as(browser, 'coach');
    const paths: string[] = [];
    try {
      paths.push(await newEvent(page));
      await setForm(page, [
        ['#event-title', onNow],
        ['#event-all-day', { checked: true }],
        ['#event-date', iso(day(-1))],
        ['#event-ends-later-day', { checked: true }],
      ]);
      await setForm(page, [['#event-end-date', iso(day(1))]]);
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#event-editor-live')).toHaveText('Submitted for review.');
      await publish(page);

      paths.push(await newEvent(page));
      await setForm(page, [
        ['#event-title', later],
        ['#event-date', UPCOMING_DATE],
        ['#event-start-time', UPCOMING_TIME],
        ['#event-has-end-time', { checked: true }],
      ]);
      await setForm(page, [['#event-end-time', '17:00']]);
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#event-editor-live')).toHaveText('Submitted for review.');
      await publish(page);

      const visitor = await browser.newContext({ locale: 'en-US' });
      try {
        const v = await visitor.newPage();
        await gotoSettled(v, '/upcoming-events');
        const main = v.locator('main');
        // Happening now, then Coming up, each an h2 under the page's h1.
        await expect(main.locator('h2')).toContainText(['Happening now', 'Coming up']);
        const nowItem = main.locator('li.event').filter({ hasText: onNow });
        const laterItem = main.locator('li.event').filter({ hasText: later });
        // Each list follows its own heading.
        await expect(
          main.locator('h2:text-is("Happening now") + ul.event-list li.event').filter({ hasText: onNow }),
        ).toHaveCount(1);
        await expect(
          main.locator('h2:text-is("Coming up") ~ ul.event-list li.event').filter({ hasText: later }),
        ).toHaveCount(1);
        await expect(nowItem.locator('time')).toHaveText(`${shown(day(-1))} – ${shown(day(1))}`);
        await expect(nowItem.locator('time')).toHaveAttribute('datetime', iso(day(-1)));
        await expect(laterItem.locator('time')).toHaveText('Sat, Apr 18, 2099 · 9:00 am – 5:00 pm');
        await expect(laterItem.locator('time')).toHaveAttribute('datetime', `${UPCOMING_DATE}T${UPCOMING_TIME}`);

        // The season schedule lists both, with no Happening now.
        await gotoSettled(v, '/schedule');
        await expect(v.locator('main').getByText(onNow, { exact: true })).toHaveCount(1);
        await expect(v.locator('main').getByText('Happening now', { exact: true })).toHaveCount(0);
      } finally {
        await visitor.close();
      }
    } finally {
      try {
        for (const path of paths) await deleteEventAt(page, path);
      } finally {
        await context.close();
      }
    }
  });

  test('a drafter drafts an upcoming event; visitors see it only once a coach publishes', async ({ browser }) => {
    test.setTimeout(150_000);
    const title = `E2E Drafted Event ${Date.now().toString(36)}`;
    const coachSide = await as(browser, 'coach');
    const drafterSide = await as(browser, 'drafter');
    let path = '';
    try {
      const page = drafterSide.page;
      path = await newEvent(page);
      await expect(page.locator('#publish-event')).toHaveCount(0);
      await expect(page.locator('#delete-event')).toHaveCount(0);
      await setForm(page, [
        ['#event-title', title],
        ['#event-date', UPCOMING_DATE], ['#event-start-time', UPCOMING_TIME],
      ]);
      await clickSettled(page, '#save-draft');
      await expect(page.locator('#event-editor-live')).toHaveText('Submitted for review.');
      await visitorSees(browser, title, false);

      await gotoSettled(coachSide.page, path);
      await scripted(coachSide.page);
      await publish(coachSide.page);
      await visitorSees(browser, title, true);
    } finally {
      try {
        if (path) await deleteEventAt(coachSide.page, path);
      } finally {
        await coachSide.context.close();
        await drafterSide.context.close();
      }
    }
  });

  test('a second Submit over a newer one is refused and keeps the typing', async ({ browser }) => {
    test.setTimeout(90_000);
    const first = await as(browser, 'coach');
    const second = await as(browser, 'coach');
    let path = '';
    try {
      path = await newEvent(first.page);
      await setForm(first.page, [['#event-title', `E2E Stale Event ${Date.now().toString(36)}`]]);
      await clickSettled(first.page, '#save-draft');
      await expect(first.page.locator('#event-editor-live')).toHaveText('Submitted for review.');

      // Both open the draft; the first saves again, then the second saves.
      await gotoSettled(second.page, path);
      await scripted(second.page);
      await first.page.locator('#event-location').fill('Saved first');
      await clickSettled(first.page, '#save-draft');
      await expect(first.page.locator('#event-editor-live')).toHaveText('Submitted for review.');

      await second.page.locator('#event-location').fill('Typed second');
      await clickSettled(second.page, '#save-draft');
      await expect(second.page.locator('#event-editor-summary')).toContainText(
        'This event changed since you started editing. Discard your changes to start again from the current version.',
      );
      await expect(second.page.locator('#event-location')).toHaveValue('Typed second');

      // Both tabs are the one coach: Discard my changes in the second, as
      // the sentence says, starts again from the current version.
      await clickSettled(second.page, '#discard-mine');
      await clickSettled(second.page, '#discard-mine-confirm');
      await expect(second.page.locator('#discard-mine')).toBeHidden();

      // The draft is the first one's.
      await gotoSettled(first.page, path);
      await expect(first.page.locator('#event-location')).toHaveValue('Saved first');
    } finally {
      try {
        if (path) await deleteEventAt(first.page, path);
      } finally {
        await first.context.close();
        await second.context.close();
      }
    }
  });

  test("without JavaScript the drafter's Save draft works", async ({ browser }) => {
    test.setTimeout(120_000);
    const scriptedCoach = await as(browser, 'coach');
    const drafterSide = await as(browser, 'drafter', false);
    let path = '';
    try {
      path = await newEvent(scriptedCoach.page);
      await gotoSettled(drafterSide.page, path);
      await expect(drafterSide.page.locator('#save-draft')).toBeEnabled();
      await submitForm(drafterSide.page, [['#event-location', 'Drafted without scripts']], '#save-draft');
      await expect(drafterSide.page.locator('#event-editor-live')).toHaveText('Submitted for review.');
      await expect(drafterSide.page.locator('#draft-banner')).toBeVisible();
    } finally {
      try {
        if (path) await deleteEventAt(scriptedCoach.page, path);
      } finally {
        await scriptedCoach.context.close();
        await drafterSide.context.close();
      }
    }
  });

  test("without JavaScript a coach's Save draft, Publish and Delete work", async ({ browser }) => {
    test.setTimeout(150_000);
    const title = `E2E No-script Event ${Date.now().toString(36)}`;
    const scriptedSide = await as(browser, 'coach');
    const { context, page } = await as(browser, 'coach', false);
    let path = '';
    try {
      // Made with scripts (the list's New event moves the tab to the
      // editor); everything after it without.
      path = await newEvent(scriptedSide.page);

      await gotoSettled(page, path);
      await expect(page.locator('#save-draft')).toBeEnabled();
      await submitForm(
        page,
        [
          ['#event-title', title],
          ['#event-date', UPCOMING_DATE], ['#event-start-time', UPCOMING_TIME],
        ],
        '#save-draft',
      );
      await expect(page.locator('#event-editor-live')).toHaveText('Submitted for review.');
      await visitorSees(browser, title, false);

      await clickSettled(page, '#publish-event');
      await expect(page.locator('#editor-confirm #publish-confirm')).toBeVisible();
      await clickSettled(page, '#publish-confirm');
      await expect(page.locator('#event-editor-live')).toContainText('Published.');
      await visitorSees(browser, title, true);

      await clickSettled(page, '#delete-event');
      await expect(page.locator('#editor-confirm #delete-event-confirm')).toBeVisible();
      await clickSettled(page, '#delete-event-confirm');
      // The events list, drawn in the post's own answer (without scripts the
      // address stays the form's).
      await expect(page.locator('#new-event')).toBeVisible();
      await expect(page.locator(`main a[href$="${path}"]`)).toHaveCount(0);
      path = '';
      await visitorSees(browser, title, false);
    } finally {
      try {
        if (path) await deleteEventAt(scriptedSide.page, path);
      } finally {
        await scriptedSide.context.close();
        await context.close();
      }
    }
  });
});
