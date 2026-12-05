import { test, expect, type Page } from '@playwright/test';
import { existsSync } from 'node:fs';

import { a11yCoachStateFile } from '../playwright.config';
import { scanBothSchemes } from '../axe-scan';
import { E2E_SENDER_DOMAIN } from '../contact-fixtures';
import { clickSettled, gotoSettled } from '../wt-helpers';

// THE SERIAL-AFTER-ALL PROJECT: states that are GLOBAL, so no spec can reach
// them while other workers share the server. playwright.config.ts runs this
// project after every test in `main` has finished (dependencies: ['main']),
// so nothing else is filing, opening or handling anything while it runs.
//
// The empty Inbox ("There are no unhandled messages.") is one, and the mail
// panel with none new is another: each is the absence of an unhandled
// message anywhere, which contact.spec.ts,
// routes.spec.ts, admin.spec.ts and a11y-states.spec.ts all change.
//
// Its setup deletes every remaining unhandled message the suite filed —
// recognised by the e2e sender domain (contact-fixtures.ts), never by
// guesswork — and REFUSES to touch anything else: an unhandled message from
// any other sender fails this test by name rather than being deleted.

test.describe.configure({ retries: 0 });
test.use({ storageState: a11yCoachStateFile });

// Deletes the unhandled e2e messages one at a time, re-reading the list after
// each, and returns the names of any it would not touch.
async function deleteRemainingE2eMessages(page: Page): Promise<string[]> {
  const notOurs: string[] = [];
  for (let guard = 0; guard < 200; guard += 1) {
    await gotoSettled(page, '/admin/inbox');
    const links = page.getByRole('link', { name: /^Read the message from / });
    if ((await links.count()) <= notOurs.length) {
      return notOurs;
    }
    // Skip the ones already found not to be ours; the list is newest first and
    // stable while nothing else runs.
    await clickSettled(page, links.nth(notOurs.length));
    const email = ((await page.locator('#inbox-email').textContent()) ?? '').trim();
    if (!email.endsWith(E2E_SENDER_DOMAIN)) {
      notOurs.push(`${((await page.locator('#inbox-name').textContent()) ?? '').trim()} <${email}>`);
      continue;
    }
    await clickSettled(page, '#inbox-delete');
    await clickSettled(page, page.locator('#inbox-delete-confirm-action:visible'));
    await expect(page.locator('#inbox-deleted')).toBeVisible();
  }
  throw new Error('e2e: the inbox cleanup did not converge');
}

test('the empty inbox has no accessibility violations', async ({ page }) => {
  test.setTimeout(180_000);
  expect(
    existsSync(a11yCoachStateFile),
    `no coach storage state at ${a11yCoachStateFile}: a11y-states.spec.ts's fixture did not run`,
  ).toBe(true);

  const notOurs = await deleteRemainingE2eMessages(page);
  expect(notOurs, 'unhandled messages not filed by the suite; refusing to delete them').toEqual([]);

  await gotoSettled(page, '/admin/inbox');
  // The suite publishes /contact, a page with a contact form, so contact is
  // in use with no messages left: the ordinary empty list, never the "Contact
  // isn't set up yet." explanation (glance-empty.spec.ts's own server scans
  // that one).
  await expect(page.locator('#inbox-not-set-up')).toHaveCount(0);
  await expect(page.locator('#inbox-empty')).toHaveText('There are no unhandled messages.');
  await expect(page.locator('#inbox-view-toggle')).toHaveText('Show handled messages too');
  await expect(page.locator('table.admin-table')).toHaveCount(0);
  // No count when there is nothing unhandled: plain "Inbox", no badge, and
  // no "unhandled" for a screen reader either.
  await expect(page.locator('.admin-nav-inbox a')).toHaveText('Inbox');
  await expect(page.locator('.admin-nav-inbox .admin-nav-count')).toHaveCount(0);
  // And the overview has no Unhandled messages tile.
  await gotoSettled(page, '/admin');
  await expect(page.locator('#tile-unhandled')).toHaveCount(0);
  await gotoSettled(page, '/admin/inbox');

  await scanBothSchemes(page, 'the empty inbox has no accessibility violations');
});

// The mail icon's panel with none new: "No new messages." then "View inbox".
// Global for the same reason the empty inbox is: any unhandled message is new
// to this coach until they open it. The suite publishes /contact, so contact
// is in use and the icon is there even with nothing new.
test('the mail panel, open, with none new, has no accessibility violations', async ({ page }) => {
  test.setTimeout(180_000);
  const notOurs = await deleteRemainingE2eMessages(page);
  expect(notOurs, 'unhandled messages not filed by the suite; refusing to delete them').toEqual([]);

  await gotoSettled(page, '/');
  const toggle = page.locator('#mail-toggle');
  await expect(toggle).toHaveAccessibleName('Contact messages');
  await expect(toggle.locator('.notification-count')).toHaveCount(0);
  await clickSettled(page, toggle);
  await expect(page.locator('#mail-panel')).toBeVisible();
  await expect(toggle).toHaveAttribute('aria-expanded', 'true');
  await expect(page.locator('#mail-panel .mail-empty')).toHaveText('No new messages.');
  await expect(page.locator('#mail-panel .mail-row')).toHaveCount(0);
  await expect(page.locator('#mail-view-inbox')).toBeVisible();

  await scanBothSchemes(page, 'the mail panel, open, with none new');
});
