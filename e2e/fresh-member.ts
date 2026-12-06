import type { Browser, BrowserContext } from '@playwright/test';

import { createAccount, deleteAccountIfPresent } from './accounts';
import { claimAccount } from './claim-flow';
import { markUnscripted } from './wt-helpers';

// A context of the spec's own, with scripts on or off. One with scripts off is
// marked, so the wt-helpers waits do not wait for an upgrade that never comes.
export async function newContext(browser: Browser, javaScriptEnabled = true): Promise<BrowserContext> {
  const context = await browser.newContext({ javaScriptEnabled });
  if (!javaScriptEnabled) markUnscripted(context);
  return context;
}

// Fresh accounts for a spec that needs a member of its own per test, made and
// later deleted by that spec's own bootstrap admin (its saved session in
// `adminStateFile`), each claimed in a browser of its own with `password`.
export function freshMembers(opts: { prefix: string; adminStateFile: string; password: string }) {
  const created: string[] = [];

  async function adminPage(browser: Browser) {
    const context = await browser.newContext({ storageState: opts.adminStateFile });
    return { context, page: await context.newPage() };
  }

  async function create(browser: Browser, name: string, role = 'Student') {
    const stamp = `${Date.now().toString(36)}${Math.random().toString(36).slice(2, 5)}`;
    const username = `${opts.prefix}${name}-${stamp}`;
    // Display names are unique (one key per name), and several specs make a
    // "coach" or an "ava" at once on the shared server, so the name carries
    // the username's unique tail, short enough for the 40-character limit.
    // "Member ava" still finds it as a substring.
    const displayName = `Member ${name} ${stamp}`;
    created.push(username);
    const admin = await adminPage(browser);
    try {
      const claim = await createAccount(admin.page, username, displayName, role);
      const claimer = await newContext(browser);
      try {
        await claimAccount(await claimer.newPage(), claim, opts.password);
      } finally {
        await claimer.close();
      }
    } finally {
      await admin.context.close();
    }
    return { username, password: opts.password };
  }

  // Deletes every account create() made, through Manage. A few seconds each.
  async function deleteAll(browser: Browser) {
    if (created.length === 0) return;
    const admin = await adminPage(browser);
    try {
      for (const username of created) {
        await deleteAccountIfPresent(admin.page, username);
      }
    } finally {
      await admin.context.close();
    }
  }

  // An account the spec made some other way, deleted with the rest.
  function track(username: string) {
    created.push(username);
  }

  return { adminPage, create, track, deleteAll, count: () => created.length };
}
