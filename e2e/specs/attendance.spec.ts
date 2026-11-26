import { test, expect, type APIRequestContext, type Browser, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import { attendanceViewsAdminClaimLinkFile, attendanceViewsAdminCredentials } from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { clickSettled, gotoSettled, markUnscripted, setForm, submitForm, waitForDomQuiet } from '../wt-helpers';

// The attendance screens (attendance spec §5), end to end: entries posted
// through the terminal endpoint show in the coach table and on the student's
// own page, and a holder of edit_attendance fills in a forgotten sign-out —
// without JavaScript, because the correction forms must work with it off —
// after which the hours appear.
//
// Everything it creates — a coach (granted edit_attendance), a student and
// their number and entries, a terminal — is undone in `finally`: the accounts
// are deleted (their attendance rows go with them) and the terminal revoked.
// It has an admin of its own (attendanceViewsAdminCredentials), whose own
// grant it never changes.

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;
const COACH = 'e2e-attendance-view-coach';
const COACH_NAME = 'E2E Attendance Coach';
const COACH_PASSWORD = 'northtown-fixture-seven';
const STUDENT = 'e2e-attendance-view-student';
const STUDENT_NAME = 'E2E Attendance Student';
const STUDENT_PASSWORD = 'northtown-fixture-eight';
const NUMBER = '73021';
const TERMINAL = 'E2E attendance views door';
const PLAIN_TERMINAL = 'E2E attendance views side door';
// The number the coach changes the student's to with JavaScript off.
const PLAIN_NUMBER = '73022';

function utc(at: Date): string {
  return at.toISOString().replace(/\.\d{3}Z$/, 'Z');
}

// The calendar date in the team's zone, YYYY-MM-DD.
function chicagoDay(at: Date): string {
  return new Intl.DateTimeFormat('en-CA', { timeZone: 'America/Chicago' }).format(at);
}

// The school year a YYYY-MM-DD falls in, by its first year (1 August to
// 31 July). The bell's notices are this school year's only.
function seasonOf(day: string): number {
  const [y, m] = day.split('-').map(Number);
  return m >= 8 ? y : y - 1;
}

// "Wednesday, November 25" (month first, what a browser sending en-US gets)
// or "Wednesday 25 November" (day first), as the bell's sentence names a day.
function weekdayDayMonth(day: string, order: 'month' | 'day' = 'month'): string {
  const [y, m, d] = day.split('-').map(Number);
  return new Intl.DateTimeFormat(order === 'month' ? 'en-US' : 'en-GB', {
    weekday: 'long',
    day: 'numeric',
    month: 'long',
    timeZone: 'UTC',
  }).format(Date.UTC(y, m - 1, d));
}

function notice(day: string, order: 'month' | 'day' = 'month'): string {
  return `You didn't sign out on ${weekdayDayMonth(day, order)}. Ask a coach to add your departure time.`;
}

// Saves the Dates and times setting on /members.
async function saveDisplayPrefs(page: Page, clock: string, order: string) {
  await gotoSettled(page, '/members');
  await setForm(page, [
    ['#prefs-clock', { option: clock }],
    ['#prefs-date-order', { option: order }],
  ]);
  await clickSettled(page, '#prefs-save');
  await expect(page.locator('.display-preferences [role="status"]')).toHaveText('Saved.');
}

// Opens the bell on `page` (from the home page) and returns its panel.
async function openBell(page: Page) {
  await gotoSettled(page, '/');
  await clickSettled(page, '#notification-toggle');
  await expect(page.locator('#notification-panel')).toBeVisible();
  return page.locator('#notification-panel');
}

// A YYYY-MM-DD `days` before another.
function daysBefore(day: string, days: number): string {
  const [y, m, d] = day.split('-').map(Number);
  return new Date(Date.UTC(y, m - 1, d - days)).toISOString().slice(0, 10);
}

async function post(request: APIRequestContext, key: string, body: unknown) {
  return request.post('/attendance/terminal', {
    headers: { Authorization: `Bearer ${key}`, 'Content-Type': 'application/json' },
    data: JSON.stringify(body),
  });
}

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

const row = (page: Page, who: string) => page.locator('.user-row', { hasText: who });

// Creates an account from the admin's /members and claims it in a context of
// its own, signed in afterwards. Returns that context's page.
async function createAndClaim(
  browser: Browser,
  admin: Page,
  username: string,
  displayName: string,
  role: 'Coach' | 'Student',
  password: string,
) {
  await gotoSettled(admin, '/members');
  await submitForm(
    admin,
    [
      ['#new-user-username', username],
      ['#new-user-display-name', displayName],
      ['#new-user-role', { option: role }],
    ],
    '.create-user-submit',
  );
  await expect(admin.locator('#user-admin-summary')).toContainText(`Account created for '${username}'`);
  const claim = ((await admin.locator('.claim-link').textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
  expect(claim, `no claim link shown for ${username}`).toMatch(CLAIM_LINK);

  const context = await browser.newContext();
  const page = await context.newPage();
  await claimAccount(page, claim, password, { spentAfterPendingIsClaimed: true });
  await signIn(page, { username, password });
  return { context, page };
}

test.describe('the attendance screens', () => {
  test('entries posted by the terminal show in the coach table and on the student\'s own page, and a correction fills a forgotten sign-out', async ({
    browser,
    page,
    request,
  }) => {
    test.setTimeout(300_000);

    const claim = readFileSync(attendanceViewsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    // A retry finds the link already spent by the first attempt (the claim
    // page then has no password field at all), and only needs to sign in:
    // which fails, and says so, if no attempt ever set the password.
    try {
      await claimAccount(page, claim, attendanceViewsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    } catch (error) {
      console.log(`e2e: attendance views admin not claimed here (${String(error).split('\n')[0]}); signing in`);
    }
    await signIn(page, attendanceViewsAdminCredentials);

    const contexts: { close: () => Promise<void> }[] = [];
    let key = '';
    try {
      // A coach who may correct attendance, granted by the admin.
      const coach = await createAndClaim(browser, page, COACH, COACH_NAME, 'Coach', COACH_PASSWORD);
      contexts.push(coach.context);
      await gotoSettled(page, '/members');
      await clickSettled(
        page,
        page.getByRole('button', { name: `Allow attendance editing for ${COACH}`, exact: true }),
      );
      await expect(page.locator('#user-admin-summary')).toContainText(`'${COACH}' can now edit attendance.`);

      // A student, claimed and signed in, with a number the coach assigns.
      const student = await createAndClaim(browser, page, STUDENT, STUDENT_NAME, 'Student', STUDENT_PASSWORD);
      contexts.push(student.context);
      await gotoSettled(page, '/members');
      const recordLinkId = await row(page, STUDENT).locator('a.attendance-record-link').getAttribute('id');
      const studentId = (recordLinkId ?? '').replace('attendance-record-', '');
      expect(studentId).toMatch(/^\d+$/);

      await gotoSettled(coach.page, '/members');
      const fieldId = await row(coach.page, STUDENT).locator('input.attendance-number').getAttribute('id');
      await setForm(coach.page, [[`#${fieldId}`, NUMBER]]);
      await clickSettled(
        coach.page,
        row(coach.page, STUDENT).getByRole('button', { name: `Save attendance number for ${STUDENT}` }),
      );
      await expect(coach.page.locator('#user-admin-summary')).toContainText(`now has attendance number ${NUMBER}.`);

      // A terminal, and a visit through it: in now, out 90 seconds later.
      await gotoSettled(page, '/attendance/terminals');
      await submitForm(page, [['#terminal-name', TERMINAL]], '#terminal-register');
      await expect(page.locator('#terminals-live')).toContainText(`Registered ${TERMINAL}.`);
      key = ((await page.locator('#terminal-key').textContent()) ?? '').trim();

      let arrivedAt = new Date(Date.now() + 1_000);
      if (chicagoDay(arrivedAt) !== chicagoDay(new Date(arrivedAt.getTime() + 90_000))) {
        await page.waitForTimeout(120_000);
        arrivedAt = new Date(Date.now() + 1_000);
      }
      const leftAt = new Date(arrivedAt.getTime() + 90_000);
      const reply = await post(request, key, {
        roster_after: 0,
        entries: [
          { id: randomUUID(), number: NUMBER, at: utc(arrivedAt) },
          { id: randomUUID(), number: NUMBER, at: utc(leftAt) },
        ],
      });
      expect(reply.status()).toBe(200);
      const statuses = ((await reply.json()) as { results: { status: string }[] }).results.map((r) => r.status);
      expect(statuses).toEqual(['arrived', 'left']);

      const today = chicagoDay(arrivedAt);
      const yesterday = daysBefore(today, 1);
      // Yesterday through today, whatever school year today falls in.
      const range = `/range/${yesterday}/${today}`;

      // The coach table shows the hours, from the member links' Attendance.
      await gotoSettled(coach.page, '/');
      await clickSettled(coach.page, coach.page.getByRole('navigation', { name: 'Member' }).getByRole('link', { name: 'Attendance' }));
      await expect(coach.page.getByRole('heading', { level: 1, name: 'Attendance' })).toBeVisible();
      await gotoSettled(coach.page, `/attendance${range}`);
      const tableRow = coach.page.locator(`#attendance-row-${studentId}`);
      await expect(tableRow.locator(`#attendance-hours-${studentId}`)).toHaveText('1 min');
      await expect(tableRow.locator(`#attendance-days-${studentId}`)).toHaveText('1');

      // The student's own page, from their member link: /attendance/me
      // takes them to their record, which shows the visit.
      await gotoSettled(student.page, '/');
      await clickSettled(
        student.page,
        student.page.getByRole('navigation', { name: 'Member' }).getByRole('link', { name: 'Attendance' }),
      );
      await expect(student.page).toHaveURL(new RegExp(`/attendance/student/${studentId}$`));
      await expect(student.page.getByRole('heading', { level: 2, name: 'Your attendance' })).toBeVisible();
      // Their Attendance link says it is the page they are on, though it
      // names /attendance/me and the page is their record's own path.
      await expect(
        student.page.getByRole('navigation', { name: 'Member' }).getByRole('link', { name: 'Attendance' }),
      ).toHaveAttribute('aria-current', 'page');
      await expect(student.page.locator(`#day-${today} .record-visit`)).toContainText(' to ');
      await expect(student.page.locator(`#day-hours-${today}`)).toHaveText('1 min');

      // The record leads with the three totals as figures and the calendar;
      // the day list is collapsed under "Show each day (1)".
      for (const label of ['Total hours', 'Days attended', 'Days with unknown hours']) {
        await expect(student.page.locator('#record-totals .record-figure-label', { hasText: label })).toBeVisible();
      }
      await expect(student.page.locator('#record-days')).toHaveText('1');
      await expect(student.page.locator('#record-calendar .cal[role="group"]')).toBeVisible();
      const list = student.page.locator('#record-day-list > details');
      await expect(list.locator('summary')).toHaveText('Show each day (1)');
      await expect(list).not.toHaveAttribute('open', /.*/);
      await expect(student.page.locator(`#day-${today}`)).toBeHidden();
      // Following today's square opens the list at that day, with no page load.
      await student.page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const square = student.page.locator(`#record-calendar a.cal-square[href$="#day-${today}"]`);
      await square.click();
      await expect(list).toHaveAttribute('open', /.*/);
      await expect(student.page.locator(`#day-${today}`)).toBeInViewport();
      await expect(student.page.locator(`#day-${today}`)).toBeFocused();
      // At 390 px wide, across two school years: one calendar for each, and
      // they scroll sideways inside their own box, never the page.
      const viewport = student.page.viewportSize();
      await student.page.setViewportSize({ width: 390, height: 844 });
      await gotoSettled(student.page, `/attendance/student/${studentId}/range/${daysBefore(today, 400)}/${today}`);
      await expect(student.page.locator('#record-calendar .cal-year')).toHaveCount(2);
      expect(await student.page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(390);
      if (viewport) await student.page.setViewportSize(viewport);

      // No controls for the student, and another record is the ordinary 404.
      await expect(student.page.locator('.record-add')).toHaveCount(0);
      await gotoSettled(student.page, '/attendance/');
      await expect(student.page.locator('h1')).toHaveText('Page not found');

      // A forgotten sign-out: an arrival yesterday the coach adds (the
      // terminal refuses entries from before it was registered), with no
      // departure.
      await gotoSettled(coach.page, `/attendance/student/${studentId}${range}`);
      await submitForm(
        coach.page,
        [
          ['#add-other-date', yesterday],
          ['#add-other-time', '15:00'],
          ['#add-other-reason', 'Came in through the side door'],
        ],
        '#add-other',
      );
      await expect(coach.page.locator('#record-live')).toContainText('Added an entry at 3:00 pm');
      await expect(coach.page.locator(`#day-${yesterday} .record-entries`)).toContainText(
        `Signed in 3:00 pm, added by ${COACH_NAME}`,
      );
      await expect(coach.page.locator(`#day-${yesterday}`)).toContainText('Signed in 3:00 pm, never signed out');
      await expect(coach.page.locator(`#day-hours-${yesterday}`)).toHaveText('Unknown');
      await expect(coach.page.locator('#record-unknown')).toHaveText('1');

      // The student's bell says so (attendance spec §6), with a link to the
      // day on their own record. Not on 1 August, when yesterday is last
      // school year's and no notice is shown for it.
      const bellChecks = seasonOf(yesterday) === seasonOf(today);
      if (bellChecks) {
        const panel = await openBell(student.page);
        await expect(student.page.locator('#notification-toggle')).toContainText('1 attendance notice');
        const link = panel.locator(`#notification-attendance-${yesterday}`);
        await expect(link).toHaveText(notice(yesterday));
        await expect(link).toHaveAttribute('href', `/attendance/student/${studentId}/days#day-${yesterday}`);
        await expect(panel.locator('#notification-attendance-heading')).toHaveText('Attendance');

        // Day first and the 24-hour clock, saved on /members: the same notice,
        // still unopened, names the day the other way round. Set explicitly
        // (not left on Match my browser), and put back to month first after,
        // so the rest of this test reads month first.
        await saveDisplayPrefs(student.page, '24-hour (17:57)', 'Day first (19 November 2026)');
        const dayFirst = await openBell(student.page);
        await expect(dayFirst.locator(`#notification-attendance-${yesterday}`)).toHaveText(notice(yesterday, 'day'));
        await saveDisplayPrefs(student.page, '12-hour (5:57 pm)', 'Month first (November 19, 2026)');
        const monthFirst = await openBell(student.page);
        await expect(monthFirst.locator(`#notification-attendance-${yesterday}`)).toHaveText(notice(yesterday));

        // A coach's bell has no Attendance group.
        await openBell(coach.page);
        await expect(coach.page.locator('.notification-attendance-group')).toHaveCount(0);
      }

      // The departure, filled in with JavaScript OFF: the same session,
      // carried by its cookie into an unscripted context.
      const plain = await browser.newContext({
        javaScriptEnabled: false,
        storageState: await coach.context.storageState(),
      });
      markUnscripted(plain);
      contexts.push(plain);
      const plainPage = await plain.newPage();
      await gotoSettled(plainPage, `/attendance/student/${studentId}${range}/days`);
      await plainPage.locator(`#add-${yesterday}-time`).fill('18:30');
      await plainPage.locator(`#add-${yesterday}-reason`).fill('Left with a parent');
      await plainPage.locator(`#add-${yesterday}`).click();
      await expect(plainPage.locator('#record-live')).toContainText('Added an entry at 6:30 pm');
      await expect(plainPage.locator(`#day-${yesterday} .record-visit`)).toHaveText('3:00 pm to 6:30 pm');
      await expect(plainPage.locator(`#day-hours-${yesterday}`)).toHaveText('3 h 30 min');
      await expect(plainPage.locator(`#day-${yesterday} h4`)).toHaveText('Sign-ins and sign-outs');
      await expect(plainPage.locator(`#day-${yesterday} .record-entries`)).toContainText(
        `Signed out 6:30 pm, added by ${COACH_NAME}`,
      );
      await expect(plainPage.locator('#record-unknown')).toHaveText('0');
      await expect(plainPage.locator('#correction-log')).toContainText('Left with a parent');

      // The correction resolved the day, so its notice is gone, unopened.
      if (bellChecks) {
        await openBell(student.page);
        await expect(student.page.locator(`#notification-attendance-${yesterday}`)).toHaveCount(0);
        await expect(student.page.locator('.notification-attendance-group')).toHaveCount(0);
      }

      // And the hours appear in the coach table.
      await gotoSettled(coach.page, `/attendance${range}`);
      await expect(coach.page.locator(`#attendance-hours-${studentId}`)).toHaveText('3 h 31 min');
      await expect(coach.page.locator(`#attendance-days-${studentId}`)).toHaveText('2');
      await expect(coach.page.locator(`#attendance-unknown-${studentId}`)).toHaveText('0');

      // Team by day leads with its chart: a bar for yesterday and today, each
      // a link to its row, and the table collapsed below it. Following a bar
      // with JavaScript opens the table at that row, with no page load.
      await gotoSettled(coach.page, `/attendance/by-day${range}`);
      const chart = coach.page.locator('#by-day-chart .chart[role="group"]');
      await expect(chart).toBeVisible();
      await expect(chart).toHaveAttribute('aria-label', /^Students at each of 2 days, .*\. Fewest \d+, most \d+\.$/);
      const byDayTable = coach.page.locator('#by-day-days-holder > details');
      await expect(byDayTable.locator('summary')).toHaveText('Show the table (2 days)');
      await expect(byDayTable).not.toHaveAttribute('open', /.*/);
      await expect(coach.page.locator(`#day-${today}`)).toBeHidden();
      await coach.page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const bar = coach.page.locator(`#by-day-chart a.chart-bar[href$="#day-${today}"]`);
      await expect(bar).toHaveAttribute('href', new RegExp(`/attendance/by-day${range}/days(\\?[^#]*)?#day-${today}$`));
      await bar.click();
      await expect(byDayTable).toHaveAttribute('open', /.*/);
      await expect(coach.page.locator(`#day-${today}`)).toBeInViewport();
      await expect(coach.page.locator(`#day-${today}`)).toBeFocused();
      // At 390 px wide over a long range the chart scrolls inside its own
      // box; the page never scrolls sideways.
      const coachViewport = coach.page.viewportSize();
      await coach.page.setViewportSize({ width: 390, height: 844 });
      await gotoSettled(coach.page, `/attendance/by-day/range/${daysBefore(today, 400)}/${today}`);
      await expect(coach.page.locator('#by-day-chart .chart-scroll')).toBeVisible();
      expect(await coach.page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(390);
      if (coachViewport) await coach.page.setViewportSize(coachViewport);

      // Another forgotten sign-out, two days ago, and this time the student
      // opens the notice: it takes them to that day on their record, and the
      // bell no longer shows it.
      const earlier = daysBefore(today, 2);
      if (seasonOf(earlier) === seasonOf(today)) {
        await gotoSettled(coach.page, `/attendance/student/${studentId}/range/${earlier}/${today}`);
        await submitForm(
          coach.page,
          [
            ['#add-other-date', earlier],
            ['#add-other-time', '16:00'],
          ],
          '#add-other',
        );
        await expect(coach.page.locator(`#day-${earlier}`)).toContainText('never signed out');

        const panel = await openBell(student.page);
        const link = panel.locator(`#notification-attendance-${earlier}`);
        await expect(link).toHaveText(notice(earlier));
        await link.click();
        // To the record with its day list open, at that day.
        await expect(student.page).toHaveURL(new RegExp(`/attendance/student/${studentId}/days#day-${earlier}$`));
        await expect(student.page.locator('#record-day-list > details')).toHaveAttribute('open', /.*/);
        await expect(student.page.locator(`#day-${earlier}`)).toBeVisible();
        await expect(student.page.locator(`#day-${earlier}`)).toContainText('never signed out');
        await expect(student.page.locator('#notification-toggle')).not.toContainText('attendance notice');

        await openBell(student.page);
        await expect(student.page.locator(`#notification-attendance-${earlier}`)).toHaveCount(0);
        await expect(student.page.locator('#notification-toggle')).toContainText('No unread notifications');
      }

      // The rest of the screens' forms, with JavaScript OFF too: the range
      // form's Show, Set aside, and a number's Save on /members (the coach's
      // unscripted context), and Register and Revoke on the terminals screen
      // (the admin's).
      await gotoSettled(plainPage, '/attendance/');
      await plainPage.locator('#range-from').fill(yesterday);
      await plainPage.locator('#range-to').fill(today);
      await plainPage.locator('#range-show').click();
      // A range, not the school year: the "Show this school year" link, and yesterday
      // and today's hours, none of them unknown.
      await expect(plainPage.locator('#range-season')).toHaveText('Show this school year');
      await expect(plainPage.locator('#range-from')).toHaveValue(yesterday);
      await expect(plainPage.locator(`#attendance-hours-${studentId}`)).toHaveText('3 h 31 min');
      await expect(plainPage.locator(`#attendance-unknown-${studentId}`)).toHaveText('0');

      // Without JavaScript a bar of Team by day's chart is a page load of its
      // /days form, which lands on the row with the table open.
      await gotoSettled(plainPage, `/attendance/by-day${range}`);
      await expect(plainPage.locator('#by-day-days-holder > details')).not.toHaveAttribute('open', /.*/);
      await plainPage.locator(`#by-day-chart a.chart-bar[href*="#day-${yesterday}"]`).click();
      await expect(plainPage).toHaveURL(new RegExp(`/attendance/by-day${range}/days(\\?[^#]*)?#day-${yesterday}$`));
      await expect(plainPage.locator('#by-day-days-holder > details')).toHaveAttribute('open', /.*/);
      await expect(plainPage.locator(`#day-${yesterday}`)).toBeInViewport();

      // Without JavaScript a calendar square is a page load of the record's
      // /days form, which lands on the day with the list open.
      await gotoSettled(plainPage, `/attendance/student/${studentId}${range}`);
      await expect(plainPage.locator('#record-day-list > details')).not.toHaveAttribute('open', /.*/);
      await plainPage.locator(`#record-calendar a.cal-square[href*="#day-${yesterday}"]`).click();
      await expect(plainPage).toHaveURL(new RegExp(`/attendance/student/${studentId}${range}/days(\\?[^#]*)?#day-${yesterday}$`));
      await expect(plainPage.locator('#record-day-list > details')).toHaveAttribute('open', /.*/);
      await expect(plainPage.locator(`#day-${yesterday}`)).toBeInViewport();
      const departure = plainPage.locator(`#day-${yesterday} li[id^="entry-"]`, { hasText: '6:30 pm' });
      await departure.locator('.record-set-aside-form input').fill('Typed on the wrong day');
      await departure.locator('.record-set-aside-form button').click();
      await expect(plainPage.locator('#record-live')).toContainText('Set aside the 6:30 pm entry');
      await expect(plainPage.locator(`#day-${yesterday}`)).toContainText('never signed out');
      await expect(plainPage.locator('#correction-log')).toContainText('Typed on the wrong day');

      await gotoSettled(plainPage, '/members');
      await plainPage.locator(`input.attendance-number[aria-label="Attendance number for ${STUDENT}"]`).fill(PLAIN_NUMBER);
      await plainPage.getByRole('button', { name: `Save attendance number for ${STUDENT}`, exact: true }).click();
      await expect(plainPage.locator('#user-admin-summary')).toContainText(
        `'${STUDENT}' now has attendance number ${PLAIN_NUMBER}.`,
      );

      const plainAdmin = await browser.newContext({
        javaScriptEnabled: false,
        storageState: await page.context().storageState(),
      });
      markUnscripted(plainAdmin);
      contexts.push(plainAdmin);
      const adminPage = await plainAdmin.newPage();
      await gotoSettled(adminPage, '/attendance/terminals');
      await adminPage.locator('#terminal-name').fill(PLAIN_TERMINAL);
      await adminPage.locator('#terminal-register').click();
      await expect(adminPage.locator('#terminals-live')).toContainText(`Registered ${PLAIN_TERMINAL}.`);
      await expect(adminPage.locator('#terminal-key')).not.toBeEmpty();
      await adminPage.getByRole('button', { name: `Revoke ${PLAIN_TERMINAL}`, exact: true }).click();
      await adminPage.getByRole('button', { name: `Revoke ${PLAIN_TERMINAL} now`, exact: true }).click();
      await expect(adminPage.locator('#terminals-live')).toContainText(`Revoked ${PLAIN_TERMINAL}.`);
    } finally {
      for (const context of contexts) await context.close();
      // Revoked above unless the test failed between its Register and its
      // Revoke; key is set only for the first terminal.
      await gotoSettled(page, '/attendance/terminals');
      const plainRevoke = page.getByRole('button', { name: `Revoke ${PLAIN_TERMINAL}`, exact: true });
      if ((await plainRevoke.count()) > 0) {
        await clickSettled(page, plainRevoke);
        await clickSettled(page, page.getByRole('button', { name: `Revoke ${PLAIN_TERMINAL} now`, exact: true }));
        await expect(page.locator('#terminals-live')).toContainText(`Revoked ${PLAIN_TERMINAL}.`);
      }
      if (key !== '') {
        await gotoSettled(page, '/attendance/terminals');
        const revoke = page.getByRole('button', { name: `Revoke ${TERMINAL}`, exact: true });
        if ((await revoke.count()) > 0) {
          await clickSettled(page, revoke);
          await clickSettled(page, page.getByRole('button', { name: `Revoke ${TERMINAL} now`, exact: true }));
          await expect(page.locator('#terminals-live')).toContainText(`Revoked ${TERMINAL}.`);
        }
      }
      // The student's number, entries, corrections and roster rows go with
      // the account.
      for (const who of [STUDENT, COACH]) {
        await gotoSettled(page, '/members');
        if ((await row(page, who).count()) > 0) {
          await clickSettled(page, row(page, who).getByRole('button', { name: `Delete ${who}` }));
          await expect(page.locator('#user-admin-summary')).toContainText(`Deleted the account '${who}'`);
        }
      }
    }
  });

  test('sorting the coach table keeps the reader\'s place, and the URL says which order it is in', async ({
    browser,
    page: admin,
  }) => {
    test.setTimeout(180_000);
    let page = admin;
    const claim = readFileSync(attendanceViewsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    try {
      await claimAccount(page, claim, attendanceViewsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    } catch (error) {
      console.log(`e2e: attendance views admin not claimed here (${String(error).split('\n')[0]}); signing in`);
    }
    await signIn(page, attendanceViewsAdminCredentials);

    // Three students with one visit each, ten days ago (a day no other test
    // plants on), of 1, 3 and 2 hours: by name A, B, C; most hours first
    // B, C, A. Made as corrections, which take any past date, by a coach
    // the admin grants edit_attendance (never the admin's own grant).
    const day = daysBefore(chicagoDay(new Date()), 10);
    const sortCoach = 'e2e-att-sorting-coach';
    const students = [
      { username: 'e2e-att-sort-a', name: 'E2E Sort A', until: '16:00', hours: '1 h' },
      { username: 'e2e-att-sort-b', name: 'E2E Sort B', until: '18:00', hours: '3 h' },
      { username: 'e2e-att-sort-c', name: 'E2E Sort C', until: '17:00', hours: '2 h' },
    ];
    const ids: Record<string, string> = {};
    const contexts: { close: () => Promise<void> }[] = [];
    try {
      const coach = await createAndClaim(browser, page, sortCoach, 'E2E Sort Coach', 'Coach', 'northtown-fixture-nine');
      contexts.push(coach.context);
      await gotoSettled(page, '/members');
      await clickSettled(
        page,
        page.getByRole('button', { name: `Allow attendance editing for ${sortCoach}`, exact: true }),
      );
      await expect(page.locator('#user-admin-summary')).toContainText(`'${sortCoach}' can now edit attendance.`);
      for (const student of students) {
        await gotoSettled(page, '/members');
        await submitForm(
          page,
          [
            ['#new-user-username', student.username],
            ['#new-user-display-name', student.name],
            ['#new-user-role', { option: 'Student' }],
          ],
          '.create-user-submit',
        );
        await expect(page.locator('#user-admin-summary')).toContainText(`Account created for '${student.username}'`);
        const linkId = (await row(page, student.username).locator('a.attendance-record-link').getAttribute('id')) ?? '';
        ids[student.username] = linkId.replace('attendance-record-', '');
        expect(ids[student.username]).toMatch(/^\d+$/);
        await gotoSettled(coach.page, `/attendance/student/${ids[student.username]}/range/${day}/${day}`);
        for (const time of ['15:00', student.until]) {
          await submitForm(
            coach.page,
            [
              ['#add-other-date', day],
              ['#add-other-time', time],
            ],
            '#add-other',
          );
          // Each press's own message, so the second is not read off the first.
          const [h, m] = time.split(':').map(Number);
          await expect(coach.page.locator('#record-live')).toContainText(
            `Added an entry at ${h > 12 ? h - 12 : h}:${String(m).padStart(2, '0')} ${h >= 12 ? 'pm' : 'am'}`,
          );
        }
      }
      // From here on, the coach's view of the table.
      page = coach.page;
      const [a, b] = [ids['e2e-att-sort-a'], ids['e2e-att-sort-b']];
      const table = `/attendance/range/${day}/${day}`;
      const firstRow = (p: Page) => p.locator('#students-table tbody tr').first();

      // A short window, so the page scrolls and the table's header can sit
      // in the middle of it.
      const placeHeaderMidScreen = async (p: Page) => {
        const y = await p.evaluate(() => {
          const header = document.querySelector('#students-table thead')!;
          window.scrollTo(0, window.scrollY + header.getBoundingClientRect().top - window.innerHeight / 2);
          return window.scrollY;
        });
        expect(y, 'the page does not scroll far enough to test keeping its place').toBeGreaterThan(50);
        return y;
      };
      const scrollY = (p: Page) => p.evaluate(() => window.scrollY);
      // The furthest the page moved from `y` at any moment since: a jump to
      // the top put back afterwards still loses the reader's place.
      const watchScroll = (p: Page) =>
        p.evaluate(() => {
          const w = window as unknown as { furthest: number; from: number };
          w.from = window.scrollY;
          w.furthest = 0;
          window.addEventListener('scroll', () => {
            w.furthest = Math.max(w.furthest, Math.abs(window.scrollY - w.from));
          });
        });
      const furthest = (p: Page) => p.evaluate(() => (window as unknown as { furthest: number }).furthest);

      await page.setViewportSize({ width: 1024, height: 360 });
      await gotoSettled(page, table);
      for (const student of students) {
        await expect(page.locator(`#attendance-hours-${ids[student.username]}`)).toHaveText(student.hours);
      }
      await expect(firstRow(page)).toHaveId(`attendance-row-${a}`);
      const before = await placeHeaderMidScreen(page);
      await watchScroll(page);

      // With JavaScript: the rows reorder where they are, the URL follows,
      // and the page does not move.
      await clickSettled(page, '#sort-hours');
      await expect(firstRow(page)).toHaveId(`attendance-row-${b}`);
      await expect(page).toHaveURL(new RegExp(`${table}/sort/hours-desc$`));
      await expect(page.locator('#students-table th[aria-sort="descending"] #sort-hours')).toBeVisible();
      await waitForDomQuiet(page);
      expect(Math.abs((await scrollY(page)) - before)).toBeLessThanOrEqual(2);
      expect(await furthest(page)).toBeLessThanOrEqual(2);
      await expect(page.locator('#sort-hours')).toBeFocused();

      // A reload of that URL is the same order.
      await page.reload();
      await expect(firstRow(page)).toHaveId(`attendance-row-${b}`);
      await expect(page.locator('#students-table th[aria-sort="descending"] #sort-hours')).toBeVisible();

      // From the keyboard, the same: Enter on the header turns it round.
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      const again = await placeHeaderMidScreen(page);
      await watchScroll(page);
      await page.locator('#sort-hours').focus();
      await page.keyboard.press('Enter');
      await expect(firstRow(page)).toHaveId(`attendance-row-${a}`);
      await expect(page).toHaveURL(new RegExp(`${table}/sort/hours$`));
      await expect(page.locator('#students-table th[aria-sort="ascending"] #sort-hours')).toBeVisible();
      await waitForDomQuiet(page);
      expect(Math.abs((await scrollY(page)) - again)).toBeLessThanOrEqual(2);
      expect(await furthest(page)).toBeLessThanOrEqual(2);
      await expect(page.locator('#sort-hours')).toBeFocused();

      // Without JavaScript a sort is a page load, which lands on the table.
      const plain = await browser.newContext({
        javaScriptEnabled: false,
        storageState: await page.context().storageState(),
        viewport: { width: 1024, height: 360 },
      });
      markUnscripted(plain);
      contexts.push(plain);
      const plainPage = await plain.newPage();
      await gotoSettled(plainPage, table);
      await expect(firstRow(plainPage)).toHaveId(`attendance-row-${a}`);
      await plainPage.locator('#sort-hours').click();
      await expect(firstRow(plainPage)).toHaveId(`attendance-row-${b}`);
      await expect(plainPage).toHaveURL(/\/sort\/hours-desc(\?[^#]*)?#students-table$/);
      const top = await plainPage.evaluate(() => document.querySelector('#students-table')!.getBoundingClientRect().top);
      expect(Math.abs(top)).toBeLessThanOrEqual(2);
    } finally {
      for (const context of contexts) await context.close();
      page = admin;
      for (const student of [...students, { username: sortCoach }]) {
        await gotoSettled(page, '/members');
        if ((await row(page, student.username).count()) > 0) {
          await clickSettled(page, row(page, student.username).getByRole('button', { name: `Delete ${student.username}`, exact: true }));
          await expect(page.locator('#user-admin-summary')).toContainText(`Deleted the account '${student.username}'`);
        }
      }
    }
  });

  test('a signed-out visitor gets the ordinary 404 for every attendance screen', async ({ page, request }) => {
    for (const path of ['/attendance/', '/attendance/by-day', '/attendance/me', '/attendance/student/1']) {
      await gotoSettled(page, path);
      await expect(page.locator('h1')).toHaveText('Page not found');
    }
    // The bare form never reaches the application (Wt's routing; see
    // attendance_routes.hpp's table_root, and the Caddyfile's redirect).
    expect((await request.get('/attendance')).status()).toBe(404);
  });
});
