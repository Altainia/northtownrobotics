import { expect, type Page } from '@playwright/test';

import { clickSettled, gotoSettled } from './wt-helpers';
import { expectToastContaining } from './toasts';

// EVERY contact message the suite files is sent from an address at this
// domain, and that is how one is recognised as the suite's own. `.invalid` is
// RFC 6761's reserved TLD, so no real sender can ever have one. The
// serial-after-all project's cleanup deletes only messages carrying it, and
// refuses (fails loudly) rather than touch anything else.
export const E2E_SENDER_DOMAIN = '@example.invalid';

// The inbox's link to a message is its subject, then ", from <sender>" as
// hidden text, so the sender is how a spec finds its own message. Anchored at
// the end, so "Ann" does not find "Anna".
export function messageLinkName(sender: string): RegExp {
  return new RegExp(`, from ${sender.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}$`);
}

// Submits the public contact form and waits for the confirmation, so a test
// that needs a submission in the inbox does not repeat contact.spec.ts's own
// six-line round trip at every call site. Waits past the honeypot timer
// itself — contact::validate's too_fast check fires on ANY submission this
// close to load, coach or stranger, scripted or not.
//
// Deliberately a plain page.goto(), NOT gotoSettled — measured, not guessed.
// gotoSettled's networkidle wait left the email field specifically empty at
// submit time (contact::validate's missing_required flagging JUST
// contact-email, every time, reproduced in total isolation with no other
// test running and no CPU contention). Plain page.goto is exactly
// contact.spec.ts's own already-reliable pattern for this page.
//
// Still wrapped in a retry — for the genuinely-documented hazard at
// contact.spec.ts:67, where a valid submission can fail to confirm under CPU
// load. Each attempt reloads /contact from scratch rather than retyping into
// whatever the previous attempt left on screen.
//
// THIS CAN DOUBLE-FILE, and that is tolerated rather than prevented:
// store.record() runs in the server-side click handler BEFORE the
// confirmation text is set, so when that flake fires the submission has
// already been filed and the retry files a second row. Every caller looks rows
// up with .first(), and deleteContactMessages removes every row of a name.
//
// The rate limit: contact::rate_limiter allows 5 valid submissions per IP per
// hour in production, and every request here comes from 127.0.0.1 — so
// playwright.config.ts lifts it for the suite's server
// (NORTHTOWN_CONTACT_MAX_PER_HOUR). Each test now files its own message and
// deletes it in a finally, instead of reusing whatever another test left.
export async function submitContactMessage(
  page: Page,
  fields: { name: string; email: string; body: string; subject?: string },
) {
  expect(fields.email.endsWith(E2E_SENDER_DOMAIN), `an e2e sender must be at ${E2E_SENDER_DOMAIN}`).toBe(true);
  await expect(async () => {
    await page.goto('/contact');
    await page.fill('#contact-name', fields.name);
    await page.fill('#contact-email', fields.email);
    if (fields.subject !== undefined) {
      await page.fill('#contact-subject', fields.subject);
    }
    await page.fill('#contact-body', fields.body);
    await page.waitForTimeout(3500);
    await page.locator('main .button-primary').click();
    await expectToastContaining(page, 'received', { timeout: 8_000 });
  }).toPass({ timeout: 75_000, intervals: [1_000, 2_000, 4_000, 8_000] });
}

// Deletes every message from `name`, handled or not, through the inbox's own
// Delete. For a finally: a test's message must not outlive it, or another
// worker's counts (the Inbox tab's label, the bell) shift under it. `page`
// must be a scripted session that may edit content (a coach or an admin).
export async function deleteContactMessages(page: Page, name: string) {
  // A bound, not a wish: a double-file makes two rows, never more than a few.
  for (let attempt = 0; attempt < 6; attempt += 1) {
    await gotoSettled(page, '/admin/inbox/all');
    const link = page.getByRole('link', { name: messageLinkName(name) }).first();
    if ((await link.count()) === 0) {
      return;
    }
    await clickSettled(page, link);
    await clickSettled(page, '#inbox-delete');
    // Delete… asks first: the popup, or in place without scripts.
    await clickSettled(page, page.locator('#inbox-delete-confirm-action:visible'));
    await expect(page.locator('#inbox-deleted')).toBeVisible();
  }
  throw new Error(`e2e: could not delete every contact message from '${name}'`);
}
