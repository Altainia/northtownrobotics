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

// A SECOND bootstrap administrator, used by admin.spec.ts alone.
//
// Not a convenience: a claim link works exactly once, and members.spec.ts
// spends e2e-admin's. Two spec files racing for one single-use link fails
// whichever way the race falls, and specs run in parallel workers against one
// shared server. So the admin surface gets its own account to bootstrap from.
//
// It exists only to CREATE the two fixtures below through the accounts panel.
// --create-admin can only ever mint role `admin`, and the assertion this task
// exists for needs a real `mentor` — an account that is genuinely signed in
// and genuinely lacks administer_site. The accounts panel is the only thing in
// this system that assigns any other role, so provisioning goes through it.
const CMS_ADMIN_USERNAME = 'e2e-cms-admin';
export const cmsAdminCredentials = { username: CMS_ADMIN_USERNAME, password: 'e2e-cms-passphrase' };
export const cmsClaimLinkFile = path.join(TEST_DIR, 'cms-admin-claim.txt');

// Role `coach`, which holds administer_site — the account the CMS is driven
// as, rather than reusing an `admin`, so the suite pins that a coach really
// can administer the site.
// The passwords deliberately share no substring with the usernames: the claim
// form refuses a password that contains the account's own username, and a
// fixture named after itself trips that check.
export const coachCredentials = { username: 'e2e-coach', password: 'northtown-fixture-one' };
// Role `mentor`, which holds nothing. The whole point of this fixture is that
// it is signed in and still gets a 404 from /admin.
export const mentorCredentials = { username: 'e2e-mentor', password: 'northtown-fixture-two' };

// Where admin.spec.ts parks the coach's signed-in cookie jar, written once and
// reused by every test that drives the CMS.
//
// Not a speed optimisation. The per-username sign-in limiter caps attempts at
// ten (northtown_app.cpp), and it is process-wide and outlives a session — so
// a spec that signed in afresh for each of its dozen-odd coach tests would
// sail past the cap partway through and start failing on "we could not sign
// you in", which reads as a broken sign-in rather than as a spec spending a
// budget it was never meant to touch. One sign-in, one saved state.
export const coachStateFile = path.join(TEST_DIR, 'coach-storage-state.json');

// A THIRD bootstrap administrator, used by tasks.spec.ts alone.
//
// Not a convenience, for the same reason cmsAdminCredentials above is not one:
// a claim link works exactly once, admin.spec.ts's own serial "fixture
// accounts" test spends cmsAdminCredentials's, and different spec files run
// in different worker processes against ONE shared server — there is no
// ordering guarantee that would let tasks.spec.ts safely wait for, or reuse,
// admin.spec.ts's e2e-coach fixture or its coachStateFile. Racing two spec
// files for one single-use link fails whichever way the race falls; a
// dedicated bootstrap with its own claim link removes the race entirely.
const TASKS_ADMIN_USERNAME = 'e2e-tasks-admin';
export const tasksAdminCredentials = { username: TASKS_ADMIN_USERNAME, password: 'e2e-tasks-passphrase' };
export const tasksAdminClaimLinkFile = path.join(TEST_DIR, 'tasks-admin-claim.txt');
// tasksAdminCredentials's own signed-in state, saved once group 2 signs it in.
// role admin holds use_task_board (capabilities_for), same as coach — so the
// notification badge appears for it too — but it never creates, edits, moves,
// comments on, or is assigned to any task, so it never becomes a watcher of
// one. That makes it the one account in this suite guaranteed to carry ZERO
// unread notifications for the whole run, without depending on test order —
// the "a member with... one with none" half of this task's fixture
// requirement.
export const tasksAdminStateFile = path.join(TEST_DIR, 'tasks-admin-storage-state.json');

// Role `coach` (manage_tasks + use_task_board), the task board's own fixture
// — distinct from admin.spec.ts's `e2e-coach` for the identical reason
// tasksAdminCredentials is distinct from cmsAdminCredentials above.
export const taskCoachCredentials = { username: 'e2e-task-coach', password: 'northtown-fixture-three' };
// Role `student`, which holds use_task_board and nothing else: reaches the
// board, not the settings screen a coach alone may reach.
export const studentCredentials = { username: 'e2e-task-student', password: 'northtown-fixture-four' };

export const taskCoachStateFile = path.join(TEST_DIR, 'task-coach-storage-state.json');
export const studentStateFile = path.join(TEST_DIR, 'task-student-storage-state.json');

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
      // The admin-CMS specs' own bootstrap account and its own claim link
      // file. See cmsAdminCredentials above for why it is not e2e-admin.
      `${BINARY} --approot ${TEST_DIR} --create-admin ${CMS_ADMIN_USERNAME} > ${TEST_DIR}/cms-admin-claim.txt &&`,
      // tasks.spec.ts's own bootstrap account and claim link file — see
      // tasksAdminCredentials above for why it is not cmsAdminCredentials.
      `${BINARY} --approot ${TEST_DIR} --create-admin ${TASKS_ADMIN_USERNAME} > ${TEST_DIR}/tasks-admin-claim.txt &&`,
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
