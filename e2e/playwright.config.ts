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
      `--http-address 0.0.0.0`,
      `--http-port ${PORT}`,
      `--config ${WT_CONFIG}`,
    ].join(' '),
    url: `http://localhost:${PORT}`,
    reuseExistingServer: false,
    timeout: 15_000,
  },
});
