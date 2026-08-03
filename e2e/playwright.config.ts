import { defineConfig } from '@playwright/test';
import * as path from 'path';
import globalSetup from './global-setup';

// This Playwright version starts the webServer plugin's "setup" phase (which
// launches the process and waits for it to answer) BEFORE it runs the
// user-supplied `globalSetup` hook below — the opposite of what the
// `globalSetup` config field name suggests, and the opposite of older
// Playwright releases. webServer.command below copies e2e/.content/ into the
// server's approot, so if global-setup.ts only ran through the `globalSetup:`
// hook, the copy would race a directory that does not exist yet. Calling it
// here, synchronously, while this config module is still being evaluated,
// guarantees the fixtures exist before the webServer plugin starts. The
// `globalSetup:` entry further down is kept too — the function is idempotent
// (it rm -rf's and rebuilds its own output), so running it twice is harmless,
// and keeping the entry preserves the usual Playwright teardown lifecycle.
globalSetup();

const PROJECT_ROOT = path.resolve(__dirname, '..');
const TEST_DIR = '/tmp/northtown-e2e';
const PORT = 9120;
const BINARY = path.join(PROJECT_ROOT, 'build', 'northtown');
const DOCROOT = path.join(PROJECT_ROOT, 'build', 'resources');
// Tests use the committed template, not a local wt_config.xml, so config edits
// never change test behavior and a fresh clone always works.
const WT_CONFIG = path.join(PROJECT_ROOT, 'wt_config.template.xml');
// The real media store is gitignored and may be absent on CI, so the suite
// provisions its own fixture media directory in global-setup.
const MEDIA_DIR = path.join(__dirname, '.media');
// global-setup writes a copy of content/ with /contact published, so the
// contact specs actually run. What ships is unchanged: /contact stays
// published:false in the committed fixtures.
const CONTENT_DIR = path.join(__dirname, '.content');

// The account members.spec.ts signs in as. Created by --create-admin in the
// webServer command below, before the server starts.
const ADMIN_USERNAME = 'e2e-admin';
const ADMIN_PASSWORD = 'e2e-test-passphrase';
export const adminCredentials = { username: ADMIN_USERNAME, password: ADMIN_PASSWORD };
export const claimLinkFile = path.join(TEST_DIR, 'admin-claim.txt');

export default defineConfig({
  testDir: './specs',
  timeout: 30_000,
  retries: 1,
  workers: 3,
  expect: { timeout: 10_000 },
  use: {
    baseURL: `http://localhost:${PORT}`,
    actionTimeout: 10_000,
  },
  globalSetup: './global-setup.ts',
  reporter: [['list'], ['html', { open: 'never' }]],
  webServer: {
    command: [
      `rm -rf ${TEST_DIR} &&`,
      `mkdir -p ${TEST_DIR} &&`,
      `cp -r ${CONTENT_DIR} ${TEST_DIR}/content &&`,
      // One-shot: create the admin the members specs sign in as, and keep its
      // claim link where the spec can read it. The raw token exists only in
      // this output — the database holds its hash — so capturing it here is
      // the only way a test can ever follow the link.
      `${BINARY} --approot ${TEST_DIR} --create-admin ${ADMIN_USERNAME} > ${TEST_DIR}/admin-claim.txt &&`,
      BINARY,
      `--approot ${TEST_DIR}`,
      // "/wt-resources" has to be in this allow-list: it's where CMake now
      // copies Wt's own bundled resources (themes, transition CSS —
      // WApplication requests these on every page load) into the docroot.
      // wt_config.template.xml renames Wt's default "resources/" URL to
      // "wt-resources/" because the default collides with this site's own
      // published /resources page (see the XML comment there); CMakeLists.txt
      // has the matching comment on why --resources-dir can't be used instead.
      `--docroot "${DOCROOT};/css,/js,/fonts,/wt-resources"`,
      `--media-dir ${MEDIA_DIR}`,
      // Loopback, not 0.0.0.0. This server is seeded with a repo-committed
      // admin username and password and writes a live claim link to
      // ${TEST_DIR}/admin-claim.txt; binding it to every interface put a
      // fully-provisioned admin account on whatever network the developer or
      // CI runner happened to be on, for the duration of the run. Nothing
      // needs it: Playwright drives it from localhost.
      `--http-address 127.0.0.1`,
      `--http-port ${PORT}`,
      `--config ${WT_CONFIG}`,
    ].join(' '),
    url: `http://localhost:${PORT}`,
    reuseExistingServer: false,
    timeout: 15_000,
  },
});
