import { test, expect, type Page } from '@playwright/test';
import { spawn, execFileSync, type ChildProcess } from 'node:child_process';
import { mkdirSync, rmSync, writeFileSync } from 'node:fs';
import { join as joinPath, resolve as resolvePath } from 'node:path';

import { scanBothSchemes } from '../axe-scan';
import { createAccount } from '../accounts';
import { claimAccount } from '../claim-flow';
import { deleteContactMessages } from '../contact-fixtures';
import { clickSettled, gotoSettled, hurryLiveTicks, submitForm } from '../wt-helpers';

// The overview's tiles with nothing to show: "Nothing needs attention right
// now." (layout overhaul spec §7 keeps today's sentence).
//
// Its OWN server, because the shared one can never reach this state. The
// seeded content carries thirty-odd NEEDS-INPUT markers, and global-setup's
// media fixtures are a missing alumni photo, an unused image and unlisted
// files on purpose — every other dashboard test depends on them. So this
// spec starts a second server on a port of its own, with one page that
// carries no marker and refers to no image, and an empty image list, and
// scans the empty glance there. It is the a11y-states registry's "At a
// glance empty" entry, kept here for the reason the empty Inbox is kept in
// serial-after-all: the registry's states all run against the shared server.
// The inbox with contact not set up is scanned here for the same reason: this
// server has no contact form and no messages.

const PROJECT_ROOT = resolvePath(__dirname, '..', '..');
const BINARY = joinPath(PROJECT_ROOT, 'build', 'northtown');
const DOCROOT = joinPath(PROJECT_ROOT, 'build', 'resources');
const WT_CONFIG = joinPath(PROJECT_ROOT, 'wt_config.template.xml');
const ROOT = '/tmp/northtown-e2e-glance';
const PORT = 9121;
const BASE = `http://localhost:${PORT}`;
const ADMIN = { username: 'e2e-glance-admin', password: 'e2e-glance-passphrase' };

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;

let server: ChildProcess | undefined;
let claimPath = '';

function provision() {
  rmSync(ROOT, { recursive: true, force: true });
  mkdirSync(joinPath(ROOT, 'app', 'content'), { recursive: true });
  mkdirSync(joinPath(ROOT, 'media', 'img'), { recursive: true });
  const content = joinPath(ROOT, 'app', 'content');
  writeFileSync(
    joinPath(content, 'pages.json'),
    JSON.stringify({
      pages: [
        {
          slug: 'members',
          title: 'Members',
          nav_label: 'Members',
          nav_order: 1,
          published: true,
          meta_description: 'Sign in.',
          sections: [{ type: 'members_gate', heading: '' }],
        },
      ],
    }),
  );
  writeFileSync(joinPath(content, 'robots.json'), JSON.stringify({ robots: [] }));
  writeFileSync(joinPath(content, 'sponsors.json'), JSON.stringify({ sponsors: [] }));
  writeFileSync(joinPath(content, 'events.json'), JSON.stringify({ events: [] }));
  writeFileSync(joinPath(ROOT, 'media', 'manifest.json'), JSON.stringify({ assets: [] }));

  const output = execFileSync(BINARY, ['--approot', joinPath(ROOT, 'app'), '--create-admin', ADMIN.username], {
    encoding: 'utf8',
  });
  const match = output.match(CLAIM_LINK);
  if (!match) {
    throw new Error(`e2e: no claim link in --create-admin output:\n${output}`);
  }
  claimPath = match[0];

  // The admin, not yet claimed, given a Google link straight in the
  // database: an account whose only way in is Google, on a server with
  // Google off, so the startup warns with the count (the claim below sets a
  // password and removes the link, as a claim does).
  const db = new (loadSqlite().DatabaseSync)(joinPath(ROOT, 'app', 'northtown.db'));
  try {
    db.prepare("update auth_user set google_sub = 'sub-glance-only', google_email = ? where username = ?").run(
      'glance-only@school.example',
      ADMIN.username,
    );
  } finally {
    db.close();
  }
}

async function answering(): Promise<boolean> {
  try {
    return (await fetch(`${BASE}/members`)).ok;
  } catch {
    return false;
  }
}

// The last of the server's output, kept so a server that dies says why.
let serverOutput = '';
// The startup's own lines, kept whole: serverOutput keeps only the last.
let startupOutput = '';
let started = false;
function keepOutput(chunk: Buffer) {
  serverOutput = (serverOutput + chunk.toString('utf8')).slice(-8_000);
  if (!started) startupOutput += chunk.toString('utf8');
}

// Signs in the bootstrap admin, claiming its link the first time only: the
// link works once, and both tests below share the one server.
let claimed = false;
async function signInAdmin(page: Page) {
  if (!claimed) {
    await claimAccount(page, claimPath, ADMIN.password, { spentAfterPendingIsClaimed: true });
    claimed = true;
  }
  await gotoSettled(page, '/members');
  await submitForm(
    page,
    [
      ['#signin-username', ADMIN.username],
      ['#signin-password', ADMIN.password],
    ],
    'main .button-primary',
  );
  await expect(page.locator('.account-panel')).toBeVisible();
}

// Whether anything at all answers on the port, whatever it says: a stale
// server, or something else entirely, is just as wrong as a 200.
async function portTaken(): Promise<boolean> {
  try {
    await fetch(`${BASE}/`);
    return true;
  } catch {
    return false;
  }
}

test.describe.configure({ mode: 'serial' });
test.use({ baseURL: BASE });

test.beforeAll(async () => {
  test.setTimeout(60_000);
  // A server left on this port by an earlier run would answer every request
  // below with ITS content, and the failures would point anywhere but here.
  expect(await portTaken(), `something is already answering on ${BASE}; stop it first`).toBe(false);
  provision();
  claimed = false;
  serverOutput = '';
  startupOutput = '';
  started = false;
  const child = spawn(
    BINARY,
    [
      '--approot',
      joinPath(ROOT, 'app'),
      '--docroot',
      `${DOCROOT};/css,/js,/fonts,/wt-resources`,
      '--media-dir',
      joinPath(ROOT, 'media'),
      '--http-address',
      '127.0.0.1',
      '--http-port',
      String(PORT),
      '--config',
      WT_CONFIG,
    ],
    { stdio: ['ignore', 'pipe', 'pipe'] },
  );
  server = child;
  // Read both pipes for the whole run: a full pipe would stall the server.
  child.stdout?.on('data', keepOutput);
  child.stderr?.on('data', keepOutput);

  // Ready, or dead: whichever comes first, and a death says why.
  let died: string | undefined;
  child.once('exit', (code, signal) => {
    died = `exited (code ${code}, signal ${signal})`;
  });
  child.once('error', (error) => {
    died = `failed to start: ${error.message}`;
  });
  await expect
    .poll(
      async () => {
        if (died !== undefined) {
          throw new Error(`e2e: the glance server ${died}. Its last output:\n${serverOutput}`);
        }
        return answering();
      },
      { timeout: 15_000 },
    )
    .toBe(true);
  started = true;
});

test.afterAll(async () => {
  const child = server;
  server = undefined;
  // A spawn that failed has no pid and will never emit 'exit', so waiting
  // for one would hang the teardown until its timeout.
  if (child !== undefined && child.pid !== undefined && child.exitCode === null && child.signalCode === null) {
    // Gone before its directory is: removing the tree under a live server
    // can leave it writing a database into a directory that no longer exists.
    const exited = new Promise<void>((resolve) => child.once('exit', () => resolve()));
    child.kill('SIGTERM');
    await exited;
  }
  rmSync(ROOT, { recursive: true, force: true });
});

test('At a glance empty has no accessibility violations', async ({ page }) => {
  test.setTimeout(120_000);
  await signInAdmin(page);

  await gotoSettled(page, '/admin');
  const glance = page.locator('#dashboard-glance');
  await expect(glance.getByRole('heading', { name: 'Needs attention' })).toBeVisible();
  await expect(page.locator('#dashboard-glance-empty')).toHaveText('Nothing needs attention right now.');
  await expect(page.locator('#dashboard-glance-empty')).toBeVisible();
  await expect(glance.locator('.admin-tiles')).toHaveCount(0);

  await scanBothSchemes(page, 'At a glance empty');

  // Each worklist page still renders, the same sentence above its own list,
  // which says it is empty.
  for (const [path, empty] of [
    ['/admin/worklists/missing', '#dashboard-missing-empty'],
    ['/admin/worklists/unlisted', '#dashboard-unlisted-empty'],
    ['/admin/worklists/unused', '#dashboard-unused-empty'],
    ['/admin/worklists/needs-input', '#dashboard-needs-input-empty'],
    ['/admin/worklists/problems', '#dashboard-problems-empty'],
    ['/admin/worklists/descriptions', '#dashboard-descriptions-empty'],
  ] as const) {
    await gotoSettled(page, path);
    await expect(page.locator('#dashboard-glance-empty'), path).toHaveText('Nothing needs attention right now.');
    await expect(page.locator(empty), path).toBeVisible();
  }
  await scanBothSchemes(page, 'Image list problems, with none');
});

// The inbox with contact not set up: no page has a contact form and nobody has
// written, which the shared server never is (the suite publishes /contact and
// files messages). This server's one page is the members gate, so it is here,
// before the tests below break the image list, which the inbox never reads.
test('the inbox with contact not set up explains itself, with no accessibility violations', async ({ page }) => {
  test.setTimeout(120_000);
  await signInAdmin(page);

  await gotoSettled(page, '/admin/inbox');
  const explanation = page.locator('#inbox-not-set-up');
  await expect(explanation).toBeVisible();
  await expect(explanation).toHaveText(
    "Contact isn't set up yet. Visitors can't send messages because no page on the site has a contact form. " +
      'Add a contact form section to a page and publish it, and messages will appear here.',
  );
  const link = explanation.getByRole('link', { name: 'Add a contact form section to a page' });
  await expect(link).toHaveAttribute('href', /admin\/pages$/);
  // Nothing to toggle, and no empty list beside the explanation.
  await expect(page.locator('#inbox-view-toggle')).toHaveCount(0);
  await expect(page.locator('#inbox-empty')).toHaveCount(0);
  await expect(page.locator('table.admin-table')).toHaveCount(0);
  // The Inbox tab stays; the mail icon does not appear.
  await expect(page.locator('.admin-nav-inbox a')).toHaveText('Inbox');
  // (The mail icon is built for an administrator and kept hidden.)
  await expect(page.locator('#mail-toggle')).toBeHidden();

  await scanBothSchemes(page, 'the inbox with contact not set up');

  await clickSettled(page, link);
  await expect(page).toHaveURL(/\/admin\/pages$/);
});

// The mail icon going away at a tick, with its panel open and the focus in it
// (spec 2026-12-15-dynamic-updates-design.md): contact stops being in use when
// the last message is deleted on a server with no contact form, which only this
// server is. A second coach watches with the panel open on View inbox; the
// admin deletes the message through the inbox; at the coach's next tick the
// icon hides and the focus goes to the bell's toggle
// (ui::focus_after_mail_hides). The message is the setup, written into this
// server's database before the coach's page is drawn; the change watched is the
// admin's delete, through the app. After the inbox test above, which needs no
// message, and before the image list is broken below.
test('the mail icon hides at a tick with its panel focused, and the focus goes to the bell', async ({
  page,
  browser,
}) => {
  test.setTimeout(120_000);
  await signInAdmin(page);
  const coach = { username: 'e2e-glance-coach', password: 'northtown-mail-watcher-secret' };
  const coachClaim = await createAccount(page, coach.username, coach.username, 'Coach');
  const context = await browser.newContext({ baseURL: BASE });
  try {
    const watcher = await context.newPage();
    await claimAccount(watcher, coachClaim, coach.password, { spentAfterPendingIsClaimed: true });

    const sender = 'Glance live sender';
    const db = new (loadSqlite().DatabaseSync)(joinPath(ROOT, 'app', 'northtown.db'));
    try {
      db.exec('PRAGMA busy_timeout = 10000');
      db.prepare(
        'insert into contact_submission (version, name, email, subject, body, received_at, source_ip, handled) ' +
          "values (0, ?, 'glance-live@example.invalid', 'Hello', 'A message.', ?, '127.0.0.1', 0)",
      ).run(sender, new Date().toISOString().replace('Z', ''));
    } finally {
      db.close();
    }

    await gotoSettled(watcher, '/members');
    await submitForm(
      watcher,
      [
        ['#signin-username', coach.username],
        ['#signin-password', coach.password],
      ],
      'main .button-primary',
    );
    await expect(watcher.locator('.account-panel')).toBeVisible();
    await expect(watcher.locator('#mail-toggle')).toBeVisible();
    await watcher.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    await hurryLiveTicks(watcher, 2_000);
    await clickSettled(watcher, '#mail-toggle');
    await expect(watcher.locator('#mail-panel')).toBeVisible();
    await watcher.locator('#mail-view-inbox').focus();
    await expect(watcher.locator('#mail-view-inbox')).toBeFocused();

    await deleteContactMessages(page, sender);

    await expect(watcher.locator('#mail-toggle')).toBeHidden({ timeout: 15_000 });
    await expect(watcher.locator('#mail-panel')).toBeHidden();
    await expect(watcher.locator('#notification-toggle')).toBeFocused();
  } finally {
    await context.close();
  }
});

// The tile an unreadable image list gets in place of its three counts: a link
// to the Image list problems page. Broken AFTER the server started, because
// the overview reads the manifest afresh on every render — and runs after the
// empty test (serial), which needs it readable.
test('At a glance with the image list unreadable has no accessibility violations', async ({ page }) => {
  test.setTimeout(120_000);
  writeFileSync(joinPath(ROOT, 'media', 'manifest.json'), '{ this is not json');
  await signInAdmin(page);

  await gotoSettled(page, '/admin');
  const link = page.locator('#glance-images-unreadable');
  await expect(link).toBeVisible();
  await expect(link).toContainText('Image list has problems');
  await expect(link).toContainText("The image list can't be read");
  await expect(link).toHaveAttribute('href', /admin\/worklists\/problems$/);
  await expect(page.locator('#dashboard-glance-empty')).toHaveCount(0);
  // Its three counts cannot be worked out, so they have no tiles.
  for (const gone of ['#tile-missing', '#tile-unlisted', '#tile-unused']) {
    await expect(page.locator(gone)).toHaveCount(0);
  }

  await scanBothSchemes(page, 'At a glance, image list unreadable');

  await gotoSettled(page, '/admin/worklists/problems');
  await expect(page.locator('#dashboard-images-unreadable')).toBeVisible();
  await expect(page.locator('#dashboard-problems-media')).toHaveAttribute('href', /admin\/media$/);
  await expect(page.locator('#glance-images-unreadable')).toHaveAttribute('aria-current', 'page');
  await scanBothSchemes(page, 'Image list problems, unreadable');
});

// The tile an image list that PARSES but fails validation gets, under its own
// name. Here the one entry names a file that is not there. Last, after the
// unreadable test, since it rewrites the manifest again.
test('At a glance with the image list failing validation has no accessibility violations', async ({ page }) => {
  test.setTimeout(120_000);
  writeFileSync(
    joinPath(ROOT, 'media', 'manifest.json'),
    JSON.stringify({ assets: [{ key: 'glance.no-file', file: 'img/glance-no-file.png' }] }),
  );
  await signInAdmin(page);

  await gotoSettled(page, '/admin');
  const link = page.locator('#glance-images-invalid');
  await expect(link).toBeVisible();
  await expect(link).toContainText('The image list has errors');
  await expect(link).toHaveAttribute('href', /admin\/worklists\/problems$/);
  await expect(page.locator('#glance-images-unreadable')).toHaveCount(0);
  await expect(page.locator('#dashboard-glance-empty')).toHaveCount(0);

  await scanBothSchemes(page, 'At a glance, image list failing validation');

  await gotoSettled(page, '/admin/worklists/problems');
  await expect(page.locator('#dashboard-images-invalid')).toBeVisible();
  await expect(page.locator('#dashboard-problems-list li')).not.toHaveCount(0);
  await scanBothSchemes(page, 'Image list problems, failing validation');
});

// My account's Signing in card on a server with Google off (this one: its
// wt_config has no google-oauth2 settings) for an account whose Google link
// is still stored: "Google (off)" and the address, for information, and no
// Google control at all (spec 2026-12-08-google-sign-in, "Google turned off
// later"). The link is written straight into this server's own database.
test('My account with Google off and a stored link has no accessibility violations', async ({ page }) => {
  test.setTimeout(120_000);
  const db = new (loadSqlite().DatabaseSync)(joinPath(ROOT, 'app', 'northtown.db'));
  try {
    db.exec('PRAGMA busy_timeout = 10000');
    db.prepare("update auth_user set google_sub = 'sub-glance-admin', google_email = ? where username = ?").run(
      'glance-admin@school.example',
      ADMIN.username,
    );
  } finally {
    db.close();
  }
  await signInAdmin(page);
  await gotoSettled(page, '/members');
  await expect(page.locator('.signin-google-row')).toContainText('Google (off)');
  await expect(page.locator('#signin-google-status')).toHaveText('Linked to glance-admin@school.example');
  await expect(page.locator('#google-link-open, #google-unlink-open, #password-remove-open')).toHaveCount(0);
  await expect(page.locator('#signin-google')).toHaveCount(0);
  await scanBothSchemes(page, 'My account, Google off with a stored link');
});

test('with Google off, startup counts the Google-only accounts and nothing Google answers', async ({ page }) => {
  // Said once, at startup, before the admin's claim below took the link away.
  expect(startupOutput).toContain('Google sign-in is off, and 1 account signs in only with Google');
  expect(startupOutput).not.toContain('glance-only@school.example');
  expect(startupOutput).not.toContain('sub-glance-only');

  for (const path of ['/oauth2callback', '/oauth2callback/finish?press=0123456789abcdef', '/oauth2callback/wt']) {
    const answer = await page.request.get(path, { maxRedirects: 0 });
    expect(answer.status(), path).toBe(404);
  }
  await gotoSettled(page, '/members');
  await expect(page.locator('#signin-username')).toBeVisible();
  await expect(page.locator('#signin-google')).toHaveCount(0);
  await expect(page.locator('main')).not.toContainText('Google');
});

test('Manage says Google (off) for a stored link while Google is off', async ({ page }) => {
  test.setTimeout(120_000);
  await signInAdmin(page);
  const db = new (loadSqlite().DatabaseSync)(joinPath(ROOT, 'app', 'northtown.db'));
  let id = 0;
  try {
    db.exec('PRAGMA busy_timeout = 10000');
    db.prepare("update auth_user set google_sub = 'sub-glance-admin', google_email = ? where username = ?").run(
      'glance-admin@school.example',
      ADMIN.username,
    );
    id = Number((db.prepare('select id from auth_user where username = ?').get(ADMIN.username) as { id: number }).id);
  } finally {
    db.close();
  }
  await gotoSettled(page, `/admin/accounts/${id}`);
  await expect(page.locator(`#manage-signs-in-value-${id}`)).toHaveText('Password, Google (off)');
  await scanBothSchemes(page, 'Manage, Google off with a stored link');
});

// node:sqlite, loaded without its "SQLite is an experimental feature" warning
// (document-fixtures.ts does the same).
type Sqlite = typeof import('node:sqlite');
let sqlite: Sqlite | undefined;
function loadSqlite(): Sqlite {
  if (sqlite === undefined) {
    const emitWarning = process.emitWarning;
    process.emitWarning = ((warning: string | Error, ...rest: unknown[]) => {
      const text = typeof warning === 'string' ? warning : warning.message;
      if (text.includes('SQLite is an experimental feature')) {
        return;
      }
      (emitWarning as (...args: unknown[]) => void).call(process, warning, ...rest);
    }) as typeof process.emitWarning;
    try {
      // eslint-disable-next-line @typescript-eslint/no-require-imports
      sqlite = require('node:sqlite') as Sqlite;
    } finally {
      process.emitWarning = emitWarning;
    }
  }
  return sqlite;
}
