import {
  test,
  expect,
  type APIRequestContext,
  type Browser,
  type BrowserContextOptions,
  type Page,
} from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import { attendanceViewsAdminClaimLinkFile, attendanceViewsAdminCredentials } from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { clickSettled, gotoSettled, markUnscripted, setForm, submitForm, waitForDomQuiet } from '../wt-helpers';
import { furthestScroll, letScrollSettle, watchScroll } from '../scroll-watch';
import {
  accountId,
  accountRow,
  allowAttendanceEditing,
  createAccount,
  deleteAccountIfPresent,
  setAttendanceNumber,
} from '../accounts';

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

// "Thursday, November 19, 2026" (month first) or "Thursday 19 November 2026"
// (day first), as a record's day heading reads. Built from the English names
// rather than an en-GB Intl format, whose punctuation varies by ICU version.
function longDate(day: string, order: 'month' | 'day'): string {
  const [y, m, d] = day.split('-').map(Number);
  const at = Date.UTC(y, m - 1, d);
  const name = (part: 'weekday' | 'month') =>
    new Intl.DateTimeFormat('en-US', { [part]: 'long', timeZone: 'UTC' }).format(at);
  return order === 'month'
    ? `${name('weekday')}, ${name('month')} ${d}, ${y}`
    : `${name('weekday')} ${d} ${name('month')} ${y}`;
}

function notice(day: string, order: 'month' | 'day' = 'month'): string {
  return `You didn't sign out on ${weekdayDayMonth(day, order)}. Ask a coach to add your departure time.`;
}

// Saves the Dates and times setting on /members: with JavaScript each select
// saves as it changes, and there is no Save to press.
async function saveDisplayPrefs(page: Page, clock: string, order: string) {
  await gotoSettled(page, '/members');
  await setForm(page, [
    ['#prefs-clock', { option: clock }],
    ['#prefs-date-order', { option: order }],
  ]);
  await expect(page.locator('.display-preferences [role="status"]')).toHaveText('Saved.');
  await waitForDomQuiet(page);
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


const DIALOG = 'dialog#correct-dialog';

// "Add a missing day" on a record, with JavaScript: the popup opens with its
// date field, the date loads that day below it, and Add saves `time` there.
// Waits for the popup to close, which a save does and a refusal does not.
async function addMissingDay(page: Page, day: string, time: string, reason?: string) {
  await clickSettled(page, '#add-missing-day');
  await expect(page.locator(`${DIALOG}[open]`)).toBeVisible();
  await setForm(page, [['#correct-date', day]]);
  await expect(page.locator('#correct-add-time')).toBeVisible();
  await submitForm(
    page,
    [['#correct-add-time', time], ...(reason ? ([['#correct-add-reason', reason]] as [string, string][]) : [])],
    '#correct-add',
  );
  await expect(page.locator(DIALOG)).not.toHaveAttribute('open', /.*/);
}

// The day page (/attendance/student/<id>/day/<date>), as a browser without
// JavaScript corrects on. Add is two steps there: Add shows what the day
// becomes (`after`, when given, is checked), and Confirm saves.
async function addOnDayPage(page: Page, time: string, reason?: string, after?: string) {
  await page.locator('#correct-add-time').fill(time);
  if (reason) await page.locator('#correct-add-reason').fill(reason);
  await page.locator('#correct-add').click();
  await expect(page.locator('#correct-add-confirm')).toBeVisible();
  if (after) await expect(page.locator('#correct-add-after')).toHaveText(after);
  await page.locator('#correct-add-confirm').click();
  await expect(page.locator('#correct-live')).toHaveText('Added.');
}

// Creates an account from the admin's /members and claims it in a context of
// its own, signed in afterwards. Returns that context's page.
async function createAndClaim(
  browser: Browser,
  admin: Page,
  username: string,
  displayName: string,
  role: 'Coach' | 'Student',
  password: string,
  contextOptions: BrowserContextOptions = {},
) {
  const claim = await createAccount(admin, username, displayName, role);

  const context = await browser.newContext(contextOptions);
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
      await allowAttendanceEditing(page, COACH);

      // A student, claimed and signed in, with a number the coach assigns.
      const student = await createAndClaim(browser, page, STUDENT, STUDENT_NAME, 'Student', STUDENT_PASSWORD);
      contexts.push(student.context);
      const studentId = (await accountId(page, STUDENT)) ?? '';
      expect(studentId).toMatch(/^\d+$/);

      await setAttendanceNumber(coach.page, STUDENT, NUMBER);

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

      // No controls for the student, and another record is the ordinary 404,
      // as is the day page for their own.
      await expect(student.page.locator('.record-correct')).toHaveCount(0);
      await expect(student.page.locator('#add-missing-day')).toHaveCount(0);
      await gotoSettled(student.page, `/attendance/student/${studentId}/day/${today}`);
      await expect(student.page.locator('h1')).toHaveText('Page not found');
      await gotoSettled(student.page, '/attendance/');
      await expect(student.page.locator('h1')).toHaveText('Page not found');

      // A forgotten sign-out: an arrival yesterday the coach adds (the
      // terminal refuses entries from before it was registered), with no
      // departure.
      await gotoSettled(coach.page, `/attendance/student/${studentId}${range}`);
      await addMissingDay(coach.page, yesterday, '15:00', 'Came in through the side door');
      await expect(coach.page.locator('#record-live')).toHaveText('Added.');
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

      // The record itself, not only the bell: with Day first and the 24-hour
      // clock saved, a day heading is "Thursday 19 November 2026" and every
      // time is "17:57", with no am or pm anywhere in the day list. Put back
      // to month first after, as above.
      await saveDisplayPrefs(student.page, '24-hour (17:57)', 'Day first (19 November 2026)');
      await gotoSettled(student.page, `/attendance/student/${studentId}${range}/days`);
      await expect(student.page.locator(`#day-${yesterday}-heading`)).toHaveText(longDate(yesterday, 'day'));
      await expect(student.page.locator(`#day-${today}-heading`)).toHaveText(longDate(today, 'day'));
      await expect(student.page.locator(`#day-${yesterday} .record-entries`)).toContainText(
        `Signed in 15:00, added by ${COACH_NAME}`,
      );
      await expect(student.page.locator(`#day-${today} .record-visit`)).toHaveText(/^\d{2}:\d{2} to \d{2}:\d{2}$/);
      await expect(student.page.locator('#record-day-list')).not.toContainText(/\b[ap]m\b/);
      await saveDisplayPrefs(student.page, '12-hour (5:57 pm)', 'Month first (November 19, 2026)');
      await gotoSettled(student.page, `/attendance/student/${studentId}${range}/days`);
      await expect(student.page.locator(`#day-${yesterday}-heading`)).toHaveText(longDate(yesterday, 'month'));
      await expect(student.page.locator(`#day-${yesterday} .record-entries`)).toContainText('Signed in 3:00 pm');

      // The departure, filled in with JavaScript OFF: the same session,
      // carried by its cookie into an unscripted context.
      const plain = await browser.newContext({
        javaScriptEnabled: false,
        storageState: await coach.context.storageState(),
      });
      markUnscripted(plain);
      contexts.push(plain);
      const plainPage = await plain.newPage();
      // Without JavaScript, "Correct this day" is a link to the day's own
      // page, which has the same sections as plain forms.
      await gotoSettled(plainPage, `/attendance/student/${studentId}${range}/days`);
      await plainPage.locator(`#correct-${yesterday}`).click();
      await expect(plainPage).toHaveURL(new RegExp(`/attendance/student/${studentId}/day/${yesterday}(\\?[^#]*)?$`));
      await expect(plainPage.locator('.correct-page h2')).toHaveText(/^Correct /);
      // What the day becomes is shown before anything is saved.
      await addOnDayPage(plainPage, '18:30', 'Left with a parent', 'After saving: 3:00 pm to 6:30 pm, 3 h 30 min.');
      // The page shows the day as it now is, and links back to it.
      await expect(plainPage.locator('#correct-now')).toHaveText(`${STUDENT_NAME} · now 3:00 pm to 6:30 pm, 3 h 30 min`);
      await expect(plainPage.locator('#correct-back')).toHaveAttribute(
        'href',
        new RegExp(`/attendance/student/${studentId}/days(\\?[^#]*)?#day-${yesterday}$`),
      );
      await gotoSettled(plainPage, `/attendance/student/${studentId}${range}/days`);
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
        await addMissingDay(coach.page, earlier, '16:00');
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
      // "Add a missing day", without JavaScript: a link to the day page with
      // no day, whose Continue loads the chosen one; a day that has entries
      // already is that day's page.
      await gotoSettled(plainPage, `/attendance/student/${studentId}${range}`);
      await plainPage.locator('#add-missing-day').click();
      await expect(plainPage).toHaveURL(new RegExp(`/attendance/student/${studentId}/day(\\?[^#]*)?$`));
      await plainPage.locator('#correct-date').fill(yesterday);
      await plainPage.locator('#correct-continue').click();
      await expect(plainPage).toHaveURL(new RegExp(`/attendance/student/${studentId}/day/${yesterday}(\\?[^#]*)?$`));
      await expect(plainPage.locator('li.correct-entry')).toHaveCount(2);
      // Set aside, on the day page: every row's form is open, with what the
      // day becomes.
      const departure = plainPage
        .locator('li.correct-entry')
        .filter({ has: plainPage.locator('.correct-entry-time', { hasText: '6:30 pm' }) });
      await expect(departure.locator('[id^="correct-void-after-"]')).toHaveText(
        'After this: signed in 3:00 pm, never signed out: unknown hours.',
      );
      await departure.locator('.correct-void input').fill('Typed on the wrong day');
      await departure.locator('.correct-void button').click();
      await expect(plainPage.locator('#correct-live')).toHaveText('Set aside.');
      await expect(plainPage.locator('#correct-now')).toContainText('never signed out');
      await gotoSettled(plainPage, `/attendance/student/${studentId}${range}/days`);
      await expect(plainPage.locator(`#day-${yesterday}`)).toContainText('never signed out');
      await expect(plainPage.locator('#correction-log')).toContainText('Typed on the wrong day');

      await setAttendanceNumber(plainPage, STUDENT, PLAIN_NUMBER);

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
        await deleteAccountIfPresent(page, who);
      }
    }
  });

  test('a day is corrected in one popup, three times in a row with no reload, and focus comes back to the day', async ({
    browser,
    page: admin,
  }) => {
    test.setTimeout(180_000);
    const claim = readFileSync(attendanceViewsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    try {
      await claimAccount(admin, claim, attendanceViewsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    } catch (error) {
      console.log(`e2e: attendance views admin not claimed here (${String(error).split('\n')[0]}); signing in`);
    }
    await signIn(admin, attendanceViewsAdminCredentials);

    // Yesterday, on the record's own school year (which a 1 August would
    // leave out).
    const today = chicagoDay(new Date());
    const day = daysBefore(today, 1);
    test.skip(seasonOf(day) !== seasonOf(today), 'yesterday was last school year');
    const popupCoach = 'e2e-att-popup-coach';
    const popupStudent = 'e2e-att-popup-student';
    const contexts: { close: () => Promise<void> }[] = [];
    try {
      const coach = await createAndClaim(browser, admin, popupCoach, 'E2E Popup Coach', 'Coach', 'northtown-fixture-ten');
      contexts.push(coach.context);
      await allowAttendanceEditing(admin, popupCoach);
      await createAccount(admin, popupStudent, 'E2E Popup Student', 'Student');

      // Any script error (a tag Wt cannot create in an update throws, and
      // the rest of that update is silently lost) fails the test.
      const page = coach.page;
      const errors: string[] = [];
      page.on('pageerror', (error) => errors.push(String(error)));

      // To the record from /members with JavaScript: an update, not a page
      // load, so the popup is built inside one.
      await gotoSettled(page, `/admin/accounts/find/${popupStudent}`);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, accountRow(page, popupStudent).locator('.account-manage-button'));
      await expect(page.locator('dialog#account-dialog[open]')).toBeVisible();
      await clickSettled(page, page.locator('dialog#account-dialog a.attendance-record-link'));
      await expect(page.getByRole('heading', { level: 2, name: 'E2E Popup Student' })).toBeVisible();
      const dialog = page.locator(DIALOG);
      const correct = page.locator(`#correct-${day}`);

      // 1. Add a missing day: the date first, then the day; the preview
      // warns that a lone sign-in never signs out, and Add saves it anyway.
      await clickSettled(page, '#add-missing-day');
      await expect(dialog).toHaveAttribute('open', /.*/);
      await expect(page.locator('#correct-dialog-title')).toHaveText('Add a missing day');
      await setForm(page, [['#correct-date', day]]);
      await expect(page.locator('#correct-dialog-title')).toHaveText(/^Correct \w+day, /);
      await expect(page.locator('#correct-now')).toHaveText('E2E Popup Student · nothing recorded on this day');
      await setForm(page, [['#correct-add-time', '15:00']]);
      await expect(page.locator('#correct-add-after')).toHaveText(
        'After saving: signed in 3:00 pm, never signed out: unknown hours.',
      );
      await expect(page.locator('#correct-add-warning')).toHaveText(
        'This leaves the day with a sign-in that never signs out.',
      );
      await clickSettled(page, '#correct-add');
      await expect(dialog).not.toHaveAttribute('open', /.*/);
      await expect(page.locator('#record-live')).toHaveText('Added.');
      await expect(page.locator(`#day-hours-${day}`)).toHaveText('Unknown');
      await expect(page.locator('#record-unknown')).toHaveText('1');
      await expect(page.locator(`#record-calendar a.cal-square.cal-forgot[href$="#day-${day}"]`)).toBeVisible();
      await expect(correct).toBeFocused();

      // 2. Again, with no reload: the missing sign-out, previewed before
      // it is saved.
      await clickSettled(page, correct);
      await expect(dialog).toHaveAttribute('open', /.*/);
      await expect(page.locator('#correct-now')).toHaveText(
        'E2E Popup Student · now signed in 3:00 pm, never signed out: unknown hours',
      );
      await setForm(page, [['#correct-add-time', '18:00']]);
      await expect(page.locator('#correct-add-after')).toHaveText('After saving: 3:00 pm to 6:00 pm, 3 h.');
      await expect(page.locator('#correct-add-warning')).toBeHidden();
      await clickSettled(page, '#correct-add');
      await expect(dialog).not.toHaveAttribute('open', /.*/);
      await expect(page.locator(`#day-hours-${day}`)).toHaveText('3 h');
      await expect(page.locator('#record-hours')).toHaveText('3 h');
      await expect(page.locator('#record-unknown')).toHaveText('0');
      await expect(page.locator(`#record-calendar a.cal-square.cal-forgot[href$="#day-${day}"]`)).toHaveCount(0);
      await expect(correct).toBeFocused();

      // 3. And again: set the sign-out aside. One row open at a time, a
      // reason required (refused inside the popup, which stays open), and
      // what the day becomes said first.
      await clickSettled(page, correct);
      await expect(dialog).toHaveAttribute('open', /.*/);
      // By each row's own time: a row's preview names the other's.
      const rowAt = (time: string) =>
        dialog.locator('li.correct-entry').filter({ has: page.locator('.correct-entry-time', { hasText: time }) });
      const arrival = rowAt('3:00 pm');
      const departure = rowAt('6:00 pm');
      await clickSettled(page, arrival.getByRole('button', { name: 'Set aside…' }));
      await expect(arrival.locator('.correct-void')).toBeVisible();
      await clickSettled(page, departure.getByRole('button', { name: 'Set aside…' }));
      await expect(arrival.locator('.correct-void')).toBeHidden();
      await expect(departure.locator('.correct-void')).toBeVisible();
      await expect(departure.locator('[id^="correct-void-after-"]')).toHaveText(
        'After this: signed in 3:00 pm, never signed out: unknown hours.',
      );
      await clickSettled(page, departure.getByRole('button', { name: 'Set aside', exact: true }));
      await expect(page.locator('#correct-dialog-summary')).toHaveText('Give a reason for setting this aside.');
      await expect(dialog).toHaveAttribute('open', /.*/);
      await submitForm(
        page,
        [[`#${await departure.locator('.correct-void input').getAttribute('id')}`, 'Typed on the wrong day']],
        `#${await departure.getByRole('button', { name: 'Set aside', exact: true }).getAttribute('id')}`,
      );
      await expect(dialog).not.toHaveAttribute('open', /.*/);
      await expect(page.locator('#record-live')).toHaveText('Set aside.');
      await expect(page.locator(`#day-hours-${day}`)).toHaveText('Unknown');
      await expect(page.locator('#record-unknown')).toHaveText('1');
      await expect(page.locator(`#record-calendar a.cal-square.cal-forgot[href$="#day-${day}"]`)).toBeVisible();
      await expect(page.locator('#correction-log')).toContainText('Typed on the wrong day');
      await expect(correct).toBeFocused();

      // Typed work is not thrown away by Escape without asking.
      await clickSettled(page, correct);
      await setForm(page, [['#correct-add-time', '19:00']]);
      await page.keyboard.press('Escape');
      await expect(page.locator('#correct-dialog-confirm')).toBeVisible();
      await clickSettled(page, '#correct-dialog-discard');
      await expect(dialog).not.toHaveAttribute('open', /.*/);
      await expect(correct).toBeFocused();

      // The same record loaded as a page, not reached by an update: the
      // first response is plain HTML and the script arrives with the
      // upgrade, which is when a client function defined at construction
      // was lost and Close, Keep editing and Discard did nothing.
      await gotoSettled(page, `${new URL(page.url()).pathname.replace(/\/days$/, '')}/days`);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, correct);
      await expect(dialog).toHaveAttribute('open', /.*/);
      await clickSettled(page, '#correct-dialog-close');
      await expect(dialog).not.toHaveAttribute('open', /.*/);
      await clickSettled(page, correct);
      await setForm(page, [['#correct-add-time', '19:00']]);
      await clickSettled(page, '#correct-dialog-close');
      await expect(page.locator('#correct-dialog-confirm')).toBeVisible();
      await clickSettled(page, '#correct-dialog-keep');
      await expect(page.locator('#correct-dialog-confirm')).toBeHidden();
      await expect(dialog).toHaveAttribute('open', /.*/);
      await clickSettled(page, '#correct-dialog-close');
      await clickSettled(page, '#correct-dialog-discard');
      await expect(dialog).not.toHaveAttribute('open', /.*/);

      // A square opened in a new tab (a middle click) is an ordinary page
      // load of the record: no session id from this tab in its address,
      // which another tab is refused (403).
      const squares = page.locator('#record-calendar a.cal-square');
      const hrefs = await squares.evaluateAll((links) => links.map((a) => a.getAttribute('href') ?? ''));
      expect(hrefs.length).toBeGreaterThan(0);
      expect(hrefs.filter((href) => href.includes('wtd='))).toEqual([]);
      const tab = await page.context().newPage();
      const opened = await tab.goto(new URL(hrefs[0], page.url()).href);
      expect(opened?.status()).toBe(200);
      await expect(tab.getByRole('heading', { level: 2, name: 'E2E Popup Student' })).toBeVisible();
      await tab.close();

      // A day not in the list names its date to a pointer too.
      const blank = page.locator('#record-calendar span.hover-tooltip.cal-none').first();
      await blank.hover();
      await expect(blank.locator('.icon-tooltip')).toBeVisible();
      await expect(blank.locator('.icon-tooltip')).toHaveText(/: no visit$/);

      expect(errors).toEqual([]);
    } finally {
      for (const context of contexts) await context.close();
      for (const who of [popupStudent, popupCoach]) {
        await deleteAccountIfPresent(admin, who);
      }
    }
  });

  test('a student who never chose sees their browser\'s date order, and a long non-ASCII name fits 390 px for the corrector', async ({
    browser,
    page: admin,
  }) => {
    test.setTimeout(180_000);
    const claim = readFileSync(attendanceViewsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    try {
      await claimAccount(admin, claim, attendanceViewsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    } catch (error) {
      console.log(`e2e: attendance views admin not claimed here (${String(error).split('\n')[0]}); signing in`);
    }
    await signIn(admin, attendanceViewsAdminCredentials);

    const today = chicagoDay(new Date());
    const day = daysBefore(today, 1);
    test.skip(seasonOf(day) !== seasonOf(today), 'yesterday was last school year');
    // A retry creates fresh accounts: the first attempt's are already taken.
    const retry = test.info().retry;
    const wideCoach = `e2e-att-wide-coach-${retry}`;
    const wideStudent = `e2e-att-wide-student-${retry}`;
    const widePassword = 'northtown-fixture-twelve';
    const longName = 'Zoë Ñúñez-Østergaard Abernathy-Wolfeschlegelsteinhausen';
    const contexts: { close: () => Promise<void> }[] = [];
    try {
      const coach = await createAndClaim(browser, admin, wideCoach, 'E2E Wide Coach', 'Coach', 'northtown-fixture-eleven');
      contexts.push(coach.context);
      await allowAttendanceEditing(admin, wideCoach);
      // The student's own browser sends Accept-Language: en-GB, and they never
      // touch Dates and times: "Match my browser" is day first for them.
      const student = await createAndClaim(browser, admin, wideStudent, longName, 'Student', widePassword, {
        locale: 'en-GB',
      });
      contexts.push(student.context);
      const studentId = (await accountId(admin, wideStudent)) ?? '';
      expect(studentId).toMatch(/^\d+$/);

      // The corrector, at 390 px: a forgotten sign-out added yesterday, then
      // its departure, so the record has a day, two corrections and a log.
      const page = coach.page;
      await page.setViewportSize({ width: 390, height: 844 });
      const noSideScroll = async (what: string) =>
        expect(
          await page.evaluate(() => document.documentElement.scrollWidth),
          `${what} scrolls sideways at 390 px`,
        ).toBeLessThanOrEqual(390);
      await gotoSettled(page, `/attendance/student/${studentId}`);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await expect(page.getByRole('heading', { level: 2, name: longName })).toBeVisible();
      await addMissingDay(page, day, '15:00', 'Came in through the side door');
      await gotoSettled(page, `/attendance/student/${studentId}/days`);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, `#correct-${day}`);
      const dialog = page.locator(DIALOG);
      await expect(dialog).toHaveAttribute('open', /.*/);
      await expect(page.locator('#correct-now')).toContainText(longName);
      await setForm(page, [['#correct-add-time', '17:57']]);
      await expect(page.locator('#correct-add-after')).toHaveText('After saving: 3:00 pm to 5:57 pm, 2 h 57 min.');
      await noSideScroll('the correction popup');
      expect(
        await dialog.evaluate((el) => el.scrollWidth <= el.clientWidth),
        'the correction popup scrolls sideways inside itself at 390 px',
      ).toBe(true);
      await clickSettled(page, '#correct-add');
      await expect(dialog).not.toHaveAttribute('open', /.*/);
      await expect(page.locator(`#day-hours-${day}`)).toHaveText('2 h 57 min');

      // The record with its day list and its corrections log both open.
      await clickSettled(page, '#correction-log summary');
      await expect(page.locator('#correction-log table')).toBeVisible();
      await expect(page.locator('#correction-log table')).toContainText(longName);
      await expect(page.locator(`#day-${day}`)).toBeVisible();
      await noSideScroll('the record, day list and corrections log open,');

      // Team by day, its table open, and the coach table the name is in.
      await gotoSettled(page, `/attendance/by-day/range/${day}/${today}/days`);
      await expect(page.locator(`#by-day-count-${day}`)).toBeVisible();
      await noSideScroll('Team by day');
      await gotoSettled(page, `/attendance/range/${day}/${today}`);
      await expect(page.locator(`#attendance-row-${studentId}`)).toContainText(longName);
      await noSideScroll('the coach table');

      // The student, en-GB and never having saved a setting: day first, and
      // the 12-hour clock.
      await gotoSettled(student.page, `/attendance/student/${studentId}/days`);
      await expect(student.page.locator(`#day-${day}-heading`)).toHaveText(longDate(day, 'day'));
      await expect(student.page.locator(`#day-${day} .record-visit`)).toHaveText('3:00 pm to 5:57 pm');

      // The same student signed in from a browser sending en-US: month first.
      const us = await browser.newContext({ locale: 'en-US' });
      contexts.push(us);
      const usPage = await us.newPage();
      await signIn(usPage, { username: wideStudent, password: widePassword });
      await gotoSettled(usPage, `/attendance/student/${studentId}/days`);
      await expect(usPage.locator(`#day-${day}-heading`)).toHaveText(longDate(day, 'month'));
    } finally {
      for (const context of contexts) await context.close();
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
    //
    // In this school year when it can be, so the table the member area's
    // link opens (this school year's) has them in it: early in August, the
    // latest day from ten days ago to four (no other test plants on those)
    // that is still in it. On 1 to 4 August there is none, and the
    // member-area arrival below is left out.
    const today = chicagoDay(new Date());
    const day =
      [10, 9, 8, 7, 6, 5, 4].map((n) => daysBefore(today, n)).find((d) => seasonOf(d) === seasonOf(today)) ??
      daysBefore(today, 10);
    const inThisSchoolYear = seasonOf(day) === seasonOf(today);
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
      await allowAttendanceEditing(page, sortCoach);
      for (const student of students) {
        await createAccount(page, student.username, student.name, 'Student');
        ids[student.username] = (await accountId(page, student.username)) ?? '';
        expect(ids[student.username]).toMatch(/^\d+$/);
        await gotoSettled(coach.page, `/attendance/student/${ids[student.username]}/day/${day}`);
        for (const time of ['15:00', student.until]) {
          await submitForm(coach.page, [['#correct-add-time', time]], '#correct-add');
          await clickSettled(coach.page, '#correct-add-confirm');
          // The day as it now is names each press's time, so the second is
          // not read off the first.
          const [h, m] = time.split(':').map(Number);
          await expect(coach.page.locator('#correct-now')).toContainText(
            `${h > 12 ? h - 12 : h}:${String(m).padStart(2, '0')} ${h >= 12 ? 'pm' : 'am'}`,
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
      // The furthest the page moved from where it was at any moment since: a
      // jump to the top put back afterwards still loses the reader's place.
      const furthest = furthestScroll;

      await page.setViewportSize({ width: 1024, height: 360 });

      // As the partner reached it: by the member area's Attendance link, so
      // a link at the top of the page is in Wt's focus history, and a sort
      // that removed the focused header let Wt focus that link (scrolling to
      // the top) before the header was focused again. Scrolled, settled,
      // then sorted, by mouse and from the keyboard.
      if (inThisSchoolYear) {
        await gotoSettled(page, '/');
        await clickSettled(page, 'nav.member-area a[href="/attendance/"]');
        await expect(page.locator('#students-table')).toBeVisible();
        await expect(page).toHaveURL(/\/attendance\/$/);
        for (const press of ['click', 'Enter'] as const) {
          await waitForDomQuiet(page);
          const y = await placeHeaderMidScreen(page);
          await letScrollSettle(page);
          await watchScroll(page);
          const sorted = page.locator('#students-table th[aria-sort] #sort-days');
          if (press === 'click') {
            await clickSettled(page, '#sort-days');
          } else {
            await page.locator('#sort-days').focus();
            await page.keyboard.press('Enter');
          }
          await expect(page).toHaveURL(/\/attendance\/sort\/days(-desc)?$/);
          await expect(sorted).toBeVisible();
          await waitForDomQuiet(page);
          expect(Math.abs((await scrollY(page)) - y), `scroll after a sort by ${press}`).toBeLessThanOrEqual(2);
          expect(await furthest(page), `furthest scroll during a sort by ${press}`).toBeLessThanOrEqual(2);
          await expect(page.locator('#sort-days')).toBeFocused();
        }
      }

      await gotoSettled(page, table);
      for (const student of students) {
        await expect(page.locator(`#attendance-hours-${ids[student.username]}`)).toHaveText(student.hours);
      }
      await expect(firstRow(page)).toHaveId(`attendance-row-${a}`);
      const before = await placeHeaderMidScreen(page);
      await letScrollSettle(page);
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
      await letScrollSettle(page);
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

      // A Ctrl-click on a header opens the sorted table in a new tab and
      // leaves this one as it was (the plain click's default is the only one
      // in_session.js stops).
      const here = page.url();
      const [opened] = await Promise.all([
        page.context().waitForEvent('page'),
        page.locator('#sort-days').click({ modifiers: ['Control'] }),
      ]);
      // The new tab's address, waited for: its 'page' event can arrive while
      // its first document is still the empty one, whose load waitForLoadState
      // accepts and whose url() is '' (a full run once failed on new URL('')).
      await expect.poll(() => opened.url()).toMatch(/^http/);
      await opened.waitForLoadState();
      expect(new URL(opened.url()).pathname).toBe(`${table}/sort/days-desc`);
      await opened.close();
      // Long enough for a server answer to have come back, had this tab
      // sorted too.
      await page.waitForTimeout(1000);
      await waitForDomQuiet(page);
      expect(page.url()).toBe(here);
      await expect(firstRow(page)).toHaveId(`attendance-row-${a}`);
      await expect(page.locator('#students-table th[aria-sort="ascending"] #sort-hours')).toBeVisible();

      // The tabs and "Show this school year" change only what is below them:
      // in this session, in place, keeping the scroll — after a page load,
      // not only after an Ajax link. Each from a scrolled page.
      const placeNearTop = async (p: Page, selector: string) => {
        const y = await p.evaluate((sel) => {
          const el = document.querySelector(sel)!;
          window.scrollTo(0, window.scrollY + el.getBoundingClientRect().top - 24);
          return window.scrollY;
        }, selector);
        expect(y, `the page does not scroll far enough to test keeping its place at ${selector}`).toBeGreaterThan(20);
        await letScrollSettle(p);
        return y;
      };
      // `done` waits for the screen the press asked for: the URL alone can
      // change before the server has answered (an internal-path link pushes
      // it at once), and a jump arrives with that answer.
      const keepsPlace = async (p: Page, selector: string, path: RegExp, focused: string, done: () => Promise<void>) => {
        const y = await placeNearTop(p, selector);
        await watchScroll(p);
        await clickSettled(p, selector);
        await expect(p).toHaveURL(path);
        await done();
        await waitForDomQuiet(p);
        expect(Math.abs((await scrollY(p)) - y), `scroll after ${selector}`).toBeLessThanOrEqual(4);
        expect(await furthest(p), `furthest scroll after ${selector}`).toBeLessThanOrEqual(4);
        await expect(p.locator(focused)).toBeFocused();
      };
      // As the admin (view_attendance, no editing grant), on a range nobody
      // attended in and on the one above.
      const viewer = admin;
      await viewer.setViewportSize({ width: 1024, height: 360 });
      const byDayCurrent = async () =>
        expect(viewer.locator('#attendance-tab-by-day')).toHaveAttribute('aria-current', 'page');
      const studentsCurrent = async () =>
        expect(viewer.locator('#attendance-tab-students')).toHaveAttribute('aria-current', 'page');
      const seasonShown = async () => {
        await expect(viewer.locator('#range-season')).toHaveCount(0);
        await expect(viewer.locator('#attendance-range-label')).toContainText('school year');
      };
      for (const start of ['/attendance/range/2025-08-01/2025-08-02', table]) {
        await gotoSettled(viewer, start);
        await viewer.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await keepsPlace(viewer, '#attendance-tab-by-day', new RegExp(`/attendance/by-day${start.slice('/attendance'.length)}$`),
          '#attendance-tab-by-day', byDayCurrent);
      }
      await keepsPlace(viewer, '#range-season', /\/attendance\/by-day$/, '#attendance-range-label', seasonShown);
      await keepsPlace(viewer, '#attendance-tab-students', /\/attendance\/$/, '#attendance-tab-students', studentsCurrent);
      await expect(viewer.locator('#students-table')).toBeVisible();
      await gotoSettled(viewer, table);
      await viewer.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await keepsPlace(viewer, '#range-season', /\/attendance\/$/, '#attendance-range-label', seasonShown);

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
        await deleteAccountIfPresent(page, student.username);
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
