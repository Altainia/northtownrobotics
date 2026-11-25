import { test, expect } from '@playwright/test';
import { spawn, execFileSync, type ChildProcess } from 'node:child_process';
import { mkdirSync, rmSync, writeFileSync } from 'node:fs';
import { join as joinPath, resolve as resolvePath } from 'node:path';

import { scanBothSchemes } from '../axe-scan';
import { claimAccount } from '../claim-flow';
import { gotoSettled, submitForm } from '../wt-helpers';

// "At a glance" with nothing to show: "Nothing needs attention right now."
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
}

async function answering(): Promise<boolean> {
  try {
    return (await fetch(`${BASE}/members`)).ok;
  } catch {
    return false;
  }
}

test.describe.configure({ mode: 'serial' });
test.use({ baseURL: BASE });

test.beforeAll(async () => {
  test.setTimeout(60_000);
  provision();
  server = spawn(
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
    { stdio: 'ignore' },
  );
  await expect.poll(answering, { timeout: 15_000 }).toBe(true);
});

test.afterAll(async () => {
  server?.kill('SIGTERM');
  server = undefined;
  rmSync(ROOT, { recursive: true, force: true });
});

test('At a glance empty has no accessibility violations', async ({ page }) => {
  test.setTimeout(90_000);
  await claimAccount(page, claimPath, ADMIN.password, { spentAfterPendingIsClaimed: true });
  await gotoSettled(page, '/members');
  await submitForm(
    page,
    [
      ['#signin-username', ADMIN.username],
      ['#signin-password', ADMIN.password],
    ],
    '.button-primary',
  );
  await expect(page.locator('.account-panel')).toBeVisible();

  await gotoSettled(page, '/admin');
  const glance = page.locator('#dashboard-glance');
  await expect(glance.getByRole('heading', { name: 'At a glance' })).toBeVisible();
  await expect(page.locator('#dashboard-glance-empty')).toHaveText('Nothing needs attention right now.');
  await expect(page.locator('#dashboard-glance-empty')).toBeVisible();
  await expect(glance.locator('table')).toHaveCount(0);
  // The worklists still render below, each already empty.
  await expect(page.locator('#dashboard-missing-empty')).toBeVisible();
  await expect(page.locator('#dashboard-unlisted-empty')).toBeVisible();
  await expect(page.locator('#dashboard-unused-empty')).toBeVisible();

  await scanBothSchemes(page, 'At a glance empty');
});
