import { test, expect, type APIRequestContext, type Page } from '@playwright/test';
import { randomUUID } from 'node:crypto';
import { readFileSync } from 'node:fs';

import { attendanceAdminClaimLinkFile, attendanceAdminCredentials } from '../playwright.config';
import { claimAccount } from '../claim-flow';
import { clickSettled, gotoSettled, setForm, submitForm } from '../wt-helpers';

// The door terminal's endpoint, driven EXACTLY as docs/attendance-terminal-
// protocol.md tells the terminal's builders to drive it: register through the
// terminals screen, keep the key, POST JSON with a Bearer key, send entries
// with a UUID and a UTC time, read `results` in request order, apply the
// roster, send `through` back as `roster_after`, and resend a batch whose reply
// was "lost" with the same ids. If this spec needs something the document does
// not say, the document is missing it.
//
// Everything it creates — the student, their number, the terminal, the
// admin's own attendance-editor grant — is undone in `finally`.

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;
const STUDENT = 'e2e-terminal-student';
const STUDENT_NAME = 'E2E Terminal Student';
const NUMBER = '73019';
const TERMINAL = 'E2E front door';

// The protocol document's time format: UTC, to the second, with a Z.
function utc(at: Date): string {
  return at.toISOString().replace(/\.\d{3}Z$/, 'Z');
}

// The calendar date in the team's zone, the one the site counts days in.
function chicagoDay(at: Date): string {
  return new Intl.DateTimeFormat('en-CA', { timeZone: 'America/Chicago' }).format(at);
}

interface Result {
  id: string;
  status: 'arrived' | 'left' | 'duplicate' | 'refused';
  name?: string;
  reason?: string;
}
interface RosterChange {
  seq: number;
  kind: 'upsert' | 'remove';
  number: string;
  name?: string;
}
interface Reply {
  results: Result[];
  roster: { full: boolean; through: number; changes: RosterChange[] };
}

async function post(request: APIRequestContext, key: string, body: unknown) {
  return request.post('/attendance/terminal', {
    headers: { Authorization: `Bearer ${key}`, 'Content-Type': 'application/json' },
    data: JSON.stringify(body),
  });
}

async function signIn(page: Page) {
  await gotoSettled(page, '/members');
  await submitForm(
    page,
    [
      ['#signin-username', attendanceAdminCredentials.username],
      ['#signin-password', attendanceAdminCredentials.password],
    ],
    '.button-primary',
  );
  await expect(page.locator('.account-panel')).toBeVisible();
}

const row = (page: Page, who: string) => page.locator('.user-row', { hasText: who });
const terminalRow = (page: Page) => page.locator('#terminals-table .terminal-row', { hasText: TERMINAL });

test.describe('the door terminal endpoint', () => {
  test('register through the screen, check in, check out, and resend, as the protocol document describes', async ({
    page,
    request,
  }) => {
    test.setTimeout(240_000);

    const claim = readFileSync(attendanceAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    // A retry finds the link already spent by the first attempt, and then
    // only needs to sign in.
    try {
      await claimAccount(page, claim, attendanceAdminCredentials.password);
    } catch (error) {
      if (!String(error).includes('no longer valid') && !String(error).includes('spent')) throw error;
    }
    await signIn(page);

    let granted = false;
    let studentCreated = false;
    let key = '';
    try {
      // A student with a number: the admin grants themselves attendance
      // editing (the number field is drawn only for a holder), creates the
      // student, and gives them a number.
      await gotoSettled(page, '/admin/accounts');
      await clickSettled(
        page,
        page.getByRole('button', {
          name: `Allow attendance editing for ${attendanceAdminCredentials.username}`,
          exact: true,
        }),
      );
      await expect(page.locator('#user-admin-summary')).toContainText(
        `'${attendanceAdminCredentials.username}' can now edit attendance.`,
      );
      granted = true;

      await submitForm(
        page,
        [
          ['#new-user-username', STUDENT],
          ['#new-user-display-name', STUDENT_NAME],
          ['#new-user-role', { option: 'Student' }],
        ],
        '.create-user-submit',
      );
      await expect(page.locator('#user-admin-summary')).toContainText(`Account created for '${STUDENT}'`);
      studentCreated = true;
      const fieldId = await row(page, STUDENT).locator('input.attendance-number').getAttribute('id');
      await setForm(page, [[`#${fieldId}`, NUMBER]]);
      await clickSettled(page, row(page, STUDENT).getByRole('button', { name: `Save attendance number for ${STUDENT}` }));
      await expect(page.locator('#user-admin-summary')).toContainText(`now has attendance number ${NUMBER}.`);

      // §2: registration, from the admin area.
      await gotoSettled(page, '/admin');
      await clickSettled(page, page.getByRole('link', { name: 'Manage attendance terminals' }));
      await expect(page.getByRole('heading', { level: 1, name: 'Attendance terminals' })).toBeVisible();
      await submitForm(page, [['#terminal-name', TERMINAL]], '#terminal-register');
      await expect(page.locator('#terminals-live')).toContainText(`Registered ${TERMINAL}.`);
      key = ((await page.locator('#terminal-key').textContent()) ?? '').trim();
      // §2: 43 characters of letters, digits, - and _.
      expect(key).toMatch(/^[A-Za-z0-9_-]{43}$/);
      await expect(terminalRow(page).locator('.terminal-last-seen')).toHaveText('Never');

      // §6: a wrong key is a 401 with no detail.
      const wrong = await post(request, `${key}x`, { roster_after: 0, entries: [] });
      expect(wrong.status()).toBe(401);
      expect(await wrong.text()).toBe('');

      // §7: the first contact sends roster_after 0 and gets the whole list.
      const first = await post(request, key, { roster_after: 0, entries: [] });
      expect(first.status()).toBe(200);
      const firstReply = (await first.json()) as Reply;
      expect(firstReply.results).toEqual([]);
      expect(firstReply.roster.full).toBe(true);
      expect(firstReply.roster.changes).toContainEqual(
        expect.objectContaining({ kind: 'upsert', number: NUMBER, name: STUDENT_NAME }),
      );
      const through = firstReply.roster.through;
      expect(through).toBeGreaterThan(0);

      // §9: each entry gets a UUID and its UTC time when it is typed. An
      // arrival now and a departure 90 seconds later (past the 60-second
      // double-press window, inside the 5 minutes ahead the site allows),
      // on one day in the team's zone. Not earlier: §2, the site refuses
      // anything typed before the terminal was registered, a moment ago.
      let arrivedAt = new Date(Date.now() + 1_000);
      if (chicagoDay(arrivedAt) !== chicagoDay(new Date(arrivedAt.getTime() + 90_000))) {
        // A minute before the team's midnight: wait for the new day.
        await page.waitForTimeout(120_000);
        arrivedAt = new Date(Date.now() + 1_000);
      }
      const leftAt = new Date(arrivedAt.getTime() + 90_000);
      const checkIn = { id: randomUUID(), number: NUMBER, at: utc(arrivedAt) };
      const checkOut = { id: randomUUID(), number: NUMBER, at: utc(leftAt) };

      // A check-in, then a check-out, each sending what it has since `through`.
      const inReply = (await (await post(request, key, { roster_after: through, entries: [checkIn] })).json()) as Reply;
      expect(inReply.results).toEqual([{ id: checkIn.id, status: 'arrived', name: STUDENT_NAME }]);
      expect(inReply.roster).toEqual({ full: false, through, changes: [] });

      const outResponse = await post(request, key, { roster_after: inReply.roster.through, entries: [checkOut] });
      expect(outResponse.status()).toBe(200);
      const outReply = (await outResponse.json()) as Reply;
      expect(outReply.results).toEqual([{ id: checkOut.id, status: 'left', name: STUDENT_NAME }]);

      // §9: the reply to both was "lost", so the terminal sends the same
      // entries, with the same ids, again. Every one is duplicate: nothing is
      // counted twice.
      const resend = (await (
        await post(request, key, { roster_after: outReply.roster.through, entries: [checkIn, checkOut] })
      ).json()) as Reply;
      expect(resend.results).toEqual([
        { id: checkIn.id, status: 'duplicate', name: STUDENT_NAME },
        { id: checkOut.id, status: 'duplicate', name: STUDENT_NAME },
      ]);

      // §5: an entry whose number nobody holds is refused, per entry, and the
      // terminals screen lists it.
      const typo = { id: randomUUID(), number: '9999999', at: utc(leftAt) };
      const refused = (await (await post(request, key, { roster_after: through, entries: [typo] })).json()) as Reply;
      expect(refused.results).toEqual([{ id: typo.id, status: 'refused', reason: 'unknown_number' }]);

      // §14: the terminals page shows when the terminal was last heard from.
      await gotoSettled(page, '/attendance/terminals');
      await expect(terminalRow(page).locator('.terminal-last-seen')).not.toHaveText('Never');
      await expect(page.locator('#refusals-table .refusal-row', { hasText: '9999999' })).toContainText(
        'Nobody held this number at that time.',
      );
      // The key is shown once and only once.
      await expect(page.locator('#terminal-key')).toHaveCount(0);

      // §14: revoking stops the key at once.
      await clickSettled(page, page.getByRole('button', { name: `Revoke ${TERMINAL}`, exact: true }));
      await clickSettled(page, page.getByRole('button', { name: `Revoke ${TERMINAL} now`, exact: true }));
      await expect(page.locator('#terminals-live')).toContainText(`Revoked ${TERMINAL}.`);
      const afterRevoke = await post(request, key, { roster_after: through, entries: [] });
      expect(afterRevoke.status()).toBe(401);
    } finally {
      // A terminal still live is revoked: there is no deleting one.
      if (key !== '') {
        await gotoSettled(page, '/attendance/terminals');
        const revoke = page.getByRole('button', { name: `Revoke ${TERMINAL}`, exact: true });
        if ((await revoke.count()) > 0) {
          await clickSettled(page, revoke);
          await clickSettled(page, page.getByRole('button', { name: `Revoke ${TERMINAL} now`, exact: true }));
          await expect(page.locator('#terminals-live')).toContainText(`Revoked ${TERMINAL}.`);
        }
      }
      await gotoSettled(page, '/admin/accounts');
      // The student's number, entries and roster rows go with the account.
      if (studentCreated && (await row(page, STUDENT).count()) > 0) {
        await clickSettled(page, row(page, STUDENT).getByRole('button', { name: `Delete ${STUDENT}` }));
        await expect(page.locator('#user-admin-summary')).toContainText(`Deleted the account '${STUDENT}'`);
      }
      if (granted) {
        await clickSettled(
          page,
          page.getByRole('button', {
            name: `Remove attendance editing for ${attendanceAdminCredentials.username}`,
            exact: true,
          }),
        );
        await expect(page.locator('#user-admin-summary')).toContainText(
          `'${attendanceAdminCredentials.username}' can no longer edit attendance.`,
        );
      }
    }
  });

  test('a signed-out visitor and a GET both get nothing from the terminal paths', async ({ page, request }) => {
    // The screen is a 404 for anyone but an admin, exactly like /admin.
    await gotoSettled(page, '/attendance/terminals');
    await expect(page.locator('h1')).toHaveText('Page not found');
    // The endpoint answers POST only, and a POST without a key is a 401.
    expect((await request.get('/attendance/terminal')).status()).toBe(405);
    expect((await request.post('/attendance/terminal', { data: '{}' })).status()).toBe(401);
  });
});
