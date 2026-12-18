import { defineConfig } from '@playwright/test';
import * as path from 'path';
import globalSetup, { e2eGoogleRedirectEndpoint, e2eWtConfigFile } from './global-setup';
import { FAKE_GOOGLE_PORT, fakeGoogleBase } from './fake-google';

// This Playwright version starts the webServer plugin's "setup" phase (which
// launches the process and waits for it to answer) BEFORE it runs the
// user-supplied `globalSetup` hook below — the opposite of what the
// `globalSetup` config field name suggests, and the opposite of older
// Playwright releases. webServer.command below copies e2e/.content/ into the
// server's approot, so if global-setup.ts only ran through the `globalSetup:`
// hook, the copy would race a directory that does not exist yet. Calling it
// here, synchronously, while this config module is still being evaluated,
// guarantees the fixtures exist before the webServer plugin starts. The
// `globalSetup:` entry further down (global-setup-hook.ts, which also checks
// the fixture image list's place ids against the seeded database) is kept too,
// to preserve the usual Playwright lifecycle; the function runs only once per run whichever calls
// it first, and never in a worker process, which loads this module again
// (global-setup.ts says why that matters: a replacement worker used to
// re-publish e2e/.media under the tests still running).
globalSetup();

const PROJECT_ROOT = path.resolve(__dirname, '..');
const TEST_DIR = '/tmp/northtown-e2e';
const PORT = 9120;
const BINARY = path.join(PROJECT_ROOT, 'build', 'northtown');
const DOCROOT = path.join(PROJECT_ROOT, 'build', 'resources');
// Tests use the committed template, not a local wt_config.xml, so config edits
// never change test behavior and a fresh clone always works: a copy of it,
// written by global-setup with Google's three google-oauth2 settings added, so
// Google is on for the suite (its endpoints are the fake's, below).
const WT_CONFIG = e2eWtConfigFile;
if (!e2eGoogleRedirectEndpoint.startsWith(`http://localhost:${PORT}/`)) {
  throw new Error('global-setup.ts e2eGoogleRedirectEndpoint must name this server (http://localhost:PORT/)');
}
// The real media store is gitignored and may be absent on CI, so the suite
// provisions its own fixture media directory in global-setup.
const MEDIA_DIR = path.join(__dirname, '.media');
// Exported for a11y-states.spec.ts, which puts a stray file into
// <MEDIA_DIR>/tasks/ to reach /admin/media/tasks's orphan report in its noisy
// state. Nothing else writes into this tree from a spec: the fixture media is
// built by global-setup and served read-only as far as every other file is
// concerned.
export const mediaDir = MEDIA_DIR;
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
// The server's stderr, written here rather than to the console (see the
// webServer command): serial-after-all/unresolved-assets.spec.ts fails the run
// on any "media: unresolved asset key" line in it, because a missing image now
// renders nothing at all on a public page and would otherwise be invisible.
// The same lines still reach the terminal (the command tees them).
export const serverStderrLog = path.join(TEST_DIR, 'server-stderr.log');
// The team's zone, the server's NORTHTOWN_TIMEZONE (the webServer env
// below): a spec working out the team's "today" or "this year" asks this
// zone, as the server does, never the browser's UTC.
export const TEAM_TIME_ZONE = 'America/Chicago';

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

// Role `coach`, provisioned and then DEMOTED mid-session by admin.spec.ts's
// revocation test. It is a fixture of its own rather than a reuse of
// e2e-coach for a reason that is not tidiness: the demotion is a permanent
// write to the shared database, and every other coach fixture in this file is
// depended on by later tests in its own file and by other spec files running
// in parallel workers. An account nothing else ever signs in as is the only
// one that can safely lose its authority.
//
// It costs no --create-admin: the accounts panel mints it, from the session
// admin.spec.ts's fixture group has already saved to coachStateFile.
export const revokedCoachCredentials = {
  username: 'e2e-revoked-coach',
  password: 'northtown-fixture-six',
};

// Role `coach`, demoted once (to Mentor) by admin.spec.ts's "On the site refused"
// test, with a person's popup open. Its own account, for the same reason.
export const switchRefusedCoachCredentials = {
  username: 'e2e-switch-refused-coach',
  password: 'northtown-fixture-switch',
};

// Role `coach`, demoted twice by admin.spec.ts's header-focus test (to
// Mentor, then to Parent) while the focus is in the member area. Its own
// account for revokedCoachCredentials' reason: the demotions are permanent.
export const focusDemotedCoachCredentials = {
  username: 'e2e-focus-demoted-coach',
  password: 'northtown-fixture-focus',
};

// Role `coach`, demoted twice by admin.spec.ts's Documents focus test (to
// Mentor, then to Parent) while the focus is on the member area's Documents
// link. Its own account for the same reason: the demotions are permanent.
export const documentsFocusCoachCredentials = {
  username: 'e2e-documents-focus-coach',
  password: 'northtown-fixture-docfocus',
};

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

// A FOURTH bootstrap administrator, used by a11y-states.spec.ts alone.
//
// Same reason as the two above, and it is not negotiable: a claim link works
// exactly once, spec files run in separate worker processes against ONE shared
// server, and there is no ordering guarantee between files. The state sweep
// needs a signed-in session of its own — three of its five states are signed
// in — so it bootstraps its own account rather than reaching for another
// file's fixture or its saved storage state.
const A11Y_ADMIN_USERNAME = 'e2e-a11y-admin';
export const a11yAdminCredentials = { username: A11Y_ADMIN_USERNAME, password: 'e2e-a11y-passphrase' };
export const a11yAdminClaimLinkFile = path.join(TEST_DIR, 'a11y-admin-claim.txt');
// Written at the end of the state sweep's fixture test, so the admin-only
// states (the attendance-editor control on /members) open a signed-in admin
// without spending another sign-in against the per-username limiter.
export const a11yAdminStateFile = path.join(TEST_DIR, 'a11y-admin-storage-state.json');

// A FIFTH bootstrap administrator, used by attendance-terminal.spec.ts alone,
// for the reason the four above exist: a claim link works exactly once, and
// the door terminals screen is an admin's alone by role, so no coach fixture
// can stand in.
const ATTENDANCE_ADMIN_USERNAME = 'e2e-attendance-admin';
export const attendanceAdminCredentials = {
  username: ATTENDANCE_ADMIN_USERNAME,
  password: 'e2e-attendance-passphrase',
};
export const attendanceAdminClaimLinkFile = path.join(TEST_DIR, 'attendance-admin-claim.txt');

// attendance.spec.ts's own admin: attendance-terminal.spec.ts claims the one
// above, and two workers claiming one single-use link race each other.
const ATTENDANCE_VIEWS_ADMIN_USERNAME = 'e2e-attendance-views-admin';
export const attendanceViewsAdminCredentials = {
  username: ATTENDANCE_VIEWS_ADMIN_USERNAME,
  password: 'e2e-attendance-views-passphrase',
};
export const attendanceViewsAdminClaimLinkFile = path.join(TEST_DIR, 'attendance-views-admin-claim.txt');

// attendance-lettering.spec.ts's own: the schedules screens are a coach's or an
// admin's, and every other bootstrap admin's single-use link is claimed by
// another file, in another worker.
const LETTERING_ADMIN_USERNAME = 'e2e-lettering-admin';
export const letteringAdminCredentials = {
  username: LETTERING_ADMIN_USERNAME,
  password: 'e2e-lettering-passphrase',
};
export const letteringAdminClaimLinkFile = path.join(TEST_DIR, 'lettering-admin-claim.txt');

// accounts.spec.ts's own: /admin/accounts' grant control is an admin's alone
// by role, and every other bootstrap admin's single-use link is claimed by
// another file, in another worker.
const ACCOUNTS_ADMIN_USERNAME = 'e2e-accounts-admin';
export const accountsAdminCredentials = {
  username: ACCOUNTS_ADMIN_USERNAME,
  password: 'e2e-accounts-passphrase',
};
export const accountsAdminClaimLinkFile = path.join(TEST_DIR, 'accounts-admin-claim.txt');
// Saved once it has signed in, so the tests after it spend no more sign-ins.
export const accountsAdminStateFile = path.join(TEST_DIR, 'accounts-admin-storage-state.json');

// no-sideways-scroll.spec.ts's own: it visits every signed-in screen, the
// admin-only terminals screen among them, and every other bootstrap admin's
// single-use link is claimed by another file, in another worker.
const OVERFLOW_ADMIN_USERNAME = 'e2e-overflow-admin';
export const overflowAdminCredentials = {
  username: OVERFLOW_ADMIN_USERNAME,
  password: 'e2e-overflow-passphrase',
};
export const overflowAdminClaimLinkFile = path.join(TEST_DIR, 'overflow-admin-claim.txt');

// sign-out-elsewhere.spec.ts's own: it creates a fresh member per test and
// mints them new claim links, which needs manage_users, and every other
// bootstrap admin's single-use link is claimed by another file, in another
// worker.
const SIGN_OUT_ADMIN_USERNAME = 'e2e-sign-out-admin';
export const signOutAdminCredentials = {
  username: SIGN_OUT_ADMIN_USERNAME,
  password: 'e2e-sign-out-passphrase',
};
export const signOutAdminClaimLinkFile = path.join(TEST_DIR, 'sign-out-admin-claim.txt');
export const signOutAdminStateFile = path.join(TEST_DIR, 'sign-out-admin-storage-state.json');
// task-quick-look.spec.ts's own: it creates the coach it drives the board as,
// and every other bootstrap admin's single-use link is claimed by another
// file, in another worker.
const QUICK_LOOK_ADMIN_USERNAME = 'e2e-quick-look-admin';
export const quickLookAdminCredentials = {
  username: QUICK_LOOK_ADMIN_USERNAME,
  password: 'e2e-quick-look-passphrase',
};
export const quickLookAdminClaimLinkFile = path.join(TEST_DIR, 'quick-look-admin-claim.txt');
// The coach it creates, and that coach's saved session, so the tests after
// the fixture spend no more sign-ins.
export const quickLookCoachCredentials = { username: 'e2e-quick-look-coach', password: 'northtown-fixture-seven' };
export const quickLookCoachStateFile = path.join(TEST_DIR, 'quick-look-coach-storage-state.json');
// task-checklists.spec.ts's own: it creates the coach it packs checklists as,
// and every other bootstrap admin's single-use link is claimed by another
// file, in another worker.
const CHECKLISTS_ADMIN_USERNAME = 'e2e-checklists-admin';
export const checklistsAdminCredentials = {
  username: CHECKLISTS_ADMIN_USERNAME,
  password: 'e2e-checklists-passphrase',
};
export const checklistsAdminClaimLinkFile = path.join(TEST_DIR, 'checklists-admin-claim.txt');
export const checklistsCoachCredentials = { username: 'e2e-checklists-coach', password: 'northtown-fixture-checklists' };
export const checklistsCoachStateFile = path.join(TEST_DIR, 'checklists-coach-storage-state.json');
// task-copy.spec.ts's own: it creates the coach it copies tasks as, and a
// student without the task grant, and every other bootstrap admin's
// single-use link is claimed by another file, in another worker.
const COPY_ADMIN_USERNAME = 'e2e-copy-admin';
export const copyAdminCredentials = {
  username: COPY_ADMIN_USERNAME,
  password: 'e2e-copy-passphrase',
};
export const copyAdminClaimLinkFile = path.join(TEST_DIR, 'copy-admin-claim.txt');
export const copyCoachCredentials = { username: 'e2e-copy-coach', password: 'northtown-fixture-copy' };
export const copyCoachStateFile = path.join(TEST_DIR, 'copy-coach-storage-state.json');
export const copyStudentCredentials = { username: 'e2e-copy-student', password: 'northtown-fixture-copy-student' };
export const copyStudentStateFile = path.join(TEST_DIR, 'copy-student-storage-state.json');
// task-search.spec.ts's own: it creates the coach it searches the board as, and
// every other bootstrap admin's single-use link is claimed by another file, in
// another worker.
const SEARCH_ADMIN_USERNAME = 'e2e-search-admin';
export const searchAdminCredentials = {
  username: SEARCH_ADMIN_USERNAME,
  password: 'e2e-search-passphrase',
};
export const searchAdminClaimLinkFile = path.join(TEST_DIR, 'search-admin-claim.txt');
export const searchCoachCredentials = { username: 'e2e-search-coach', password: 'northtown-fixture-search' };
export const searchCoachStateFile = path.join(TEST_DIR, 'search-coach-storage-state.json');
// board-drag.spec.ts's own: it creates the coach it drags cards as, and every
// other bootstrap admin's single-use link is claimed by another file, in
// another worker.
const DRAG_ADMIN_USERNAME = 'e2e-board-drag-admin';
export const dragAdminCredentials = {
  username: DRAG_ADMIN_USERNAME,
  password: 'e2e-board-drag-passphrase',
};
export const dragAdminClaimLinkFile = path.join(TEST_DIR, 'board-drag-admin-claim.txt');
// The coach it creates, and that coach's saved session.
export const dragCoachCredentials = { username: 'e2e-board-drag-coach', password: 'northtown-fixture-eight' };
export const dragCoachStateFile = path.join(TEST_DIR, 'board-drag-coach-storage-state.json');
// The environment WebKit is launched with: this one, less the GTK/GIO module
// paths a snap-packaged VS Code puts into its terminals. With
// GIO_MODULE_DIR pointing into the snap, WebKit's network process loads the
// snap's own libpthread and dies on a glibc symbol, and every page load then
// fails with "WebKit encountered an internal error". Chromium is unaffected.
function webkitEnv(): { [key: string]: string } {
  const env: { [key: string]: string } = {};
  const snapOnly = new Set([
    'GIO_MODULE_DIR',
    'GTK_PATH',
    'GTK_EXE_PREFIX',
    'GTK_IM_MODULE_FILE',
    'GDK_PIXBUF_MODULE_FILE',
    'GDK_PIXBUF_MODULEDIR',
    'LOCPATH',
  ]);
  for (const [key, value] of Object.entries(process.env)) {
    if (value !== undefined && !snapOnly.has(key)) env[key] = value;
  }
  return env;
}
// The popup Escape and Revert-focus tests again, in WebKit and Firefox: by hand
// before a release, never in the default run (docs/known-issues.md, "Popups in
// WebKit and Firefox"). They reuse their specs' own bootstrap admins, whose
// claim links are single-use, so a run holds one engine and nothing else:
// NORTHTOWN_E2E_ENGINES=webkit or =firefox defines only that engine's project,
// never `main`, `serial-after-all` or `webkit-iphone` (any other value is an
// error), each invocation starting a fresh server:
//   for e in webkit firefox; do NORTHTOWN_E2E_ENGINES=$e npx playwright test || break; done
// This grep must select exactly 7 tests per engine (2 fixtures, 3 body-Escape,
// 2 Revert-then-type); check with `NORTHTOWN_E2E_ENGINES=webkit npx playwright test --list`.
const DIALOG_ENGINE_TESTS = new RegExp(
  [
    // The specs' own fixtures, which the tests below need.
    'a coach to drive the board as',
    'provisions a task-board coach and a student',
    // task-quick-look.spec.ts
    'with focus on the page, Escape',
    'a keystroke at once after Revert changes',
  ].join('|'),
);
// The engine named by NORTHTOWN_E2E_ENGINES, or undefined when it is unset.
function dialogEngine(): 'webkit' | 'firefox' | undefined {
  const engine = process.env.NORTHTOWN_E2E_ENGINES;
  if (engine === undefined || engine === '') return undefined;
  if (engine === 'webkit' || engine === 'firefox') return engine;
  throw new Error(
    `NORTHTOWN_E2E_ENGINES must be "webkit" or "firefox" (or unset), not "${engine}"`,
  );
}
function dialogEngineProjects() {
  const engine = dialogEngine();
  if (!engine) return [];
  const shared = {
    testDir: './specs',
    testMatch: /(task-quick-look|tasks)\.spec\.ts$/,
    grep: DIALOG_ENGINE_TESTS,
  };
  return engine === 'webkit'
    ? [{ ...shared, name: 'webkit-dialogs', use: { browserName: 'webkit' as const, launchOptions: { env: webkitEnv() } } }]
    : [{ ...shared, name: 'firefox-dialogs', use: { browserName: 'firefox' as const } }];
}
// The same file run again in WebKit (the `webkit-iphone` project) needs its own
// bootstrap admin and coach: the Chromium run claims the ones above, and the
// two projects run at the same time against the one server.
const DRAG_WEBKIT_ADMIN_USERNAME = 'e2e-board-drag-webkit-admin';
export const dragWebkitAdminCredentials = {
  username: DRAG_WEBKIT_ADMIN_USERNAME,
  password: 'e2e-board-drag-webkit-passphrase',
};
export const dragWebkitAdminClaimLinkFile = path.join(TEST_DIR, 'board-drag-webkit-admin-claim.txt');
export const dragWebkitCoachCredentials = {
  username: 'e2e-board-drag-webkit-coach',
  password: 'northtown-fixture-nine',
};
export const dragWebkitCoachStateFile = path.join(TEST_DIR, 'board-drag-webkit-coach-storage-state.json');
// album-drag.spec.ts's own, one per project (it runs in Chromium and in
// WebKit at the same time, as board-drag.spec.ts does): each drags photos in
// its own working copy of the gallery fixture page, which nobody else sees.
const ALBUM_DRAG_ADMIN_USERNAME = 'e2e-album-drag-admin';
export const albumDragAdminCredentials = {
  username: ALBUM_DRAG_ADMIN_USERNAME,
  password: 'e2e-album-drag-passphrase',
};
export const albumDragAdminClaimLinkFile = path.join(TEST_DIR, 'album-drag-admin-claim.txt');
export const albumDragAdminStateFile = path.join(TEST_DIR, 'album-drag-admin-storage-state.json');
const ALBUM_DRAG_WEBKIT_ADMIN_USERNAME = 'e2e-album-drag-webkit-admin';
export const albumDragWebkitAdminCredentials = {
  username: ALBUM_DRAG_WEBKIT_ADMIN_USERNAME,
  password: 'e2e-album-drag-webkit-passphrase',
};
export const albumDragWebkitAdminClaimLinkFile = path.join(TEST_DIR, 'album-drag-webkit-admin-claim.txt');
export const albumDragWebkitAdminStateFile = path.join(TEST_DIR, 'album-drag-webkit-admin-storage-state.json');
// people-drag.spec.ts's own, one per project (it runs in Chromium and in
// WebKit at the same time): each drags its own three coaches and three
// alumni (global-setup.ts's E2E Drag and E2E WebKit Drag people), which the
// other project never touches.
const PEOPLE_DRAG_ADMIN_USERNAME = 'e2e-people-drag-admin';
export const peopleDragAdminCredentials = {
  username: PEOPLE_DRAG_ADMIN_USERNAME,
  password: 'e2e-people-drag-passphrase',
};
export const peopleDragAdminClaimLinkFile = path.join(TEST_DIR, 'people-drag-admin-claim.txt');
export const peopleDragAdminStateFile = path.join(TEST_DIR, 'people-drag-admin-storage-state.json');
const PEOPLE_DRAG_WEBKIT_ADMIN_USERNAME = 'e2e-people-drag-webkit-admin';
export const peopleDragWebkitAdminCredentials = {
  username: PEOPLE_DRAG_WEBKIT_ADMIN_USERNAME,
  password: 'e2e-people-drag-webkit-passphrase',
};
export const peopleDragWebkitAdminClaimLinkFile = path.join(TEST_DIR, 'people-drag-webkit-admin-claim.txt');
export const peopleDragWebkitAdminStateFile = path.join(TEST_DIR, 'people-drag-webkit-admin-storage-state.json');
// section-drag.spec.ts's own, one per project (it runs in Chromium and in
// WebKit at the same time): each drags sections in its own working copy of
// the gallery fixture page, which nobody else sees.
const SECTION_DRAG_ADMIN_USERNAME = 'e2e-section-drag-admin';
export const sectionDragAdminCredentials = {
  username: SECTION_DRAG_ADMIN_USERNAME,
  password: 'e2e-section-drag-passphrase',
};
export const sectionDragAdminClaimLinkFile = path.join(TEST_DIR, 'section-drag-admin-claim.txt');
export const sectionDragAdminStateFile = path.join(TEST_DIR, 'section-drag-admin-storage-state.json');
const SECTION_DRAG_WEBKIT_ADMIN_USERNAME = 'e2e-section-drag-webkit-admin';
export const sectionDragWebkitAdminCredentials = {
  username: SECTION_DRAG_WEBKIT_ADMIN_USERNAME,
  password: 'e2e-section-drag-webkit-passphrase',
};
export const sectionDragWebkitAdminClaimLinkFile = path.join(TEST_DIR, 'section-drag-webkit-admin-claim.txt');
export const sectionDragWebkitAdminStateFile = path.join(TEST_DIR, 'section-drag-webkit-admin-storage-state.json');
// help-button.spec.ts's own: it reads /admin/accounts' Set up help, which
// needs manage_users, and every other bootstrap admin's single-use link is
// claimed by another file, in another worker.
const HELP_BUTTON_ADMIN_USERNAME = 'e2e-help-button-admin';
export const helpButtonAdminCredentials = {
  username: HELP_BUTTON_ADMIN_USERNAME,
  password: 'e2e-help-button-passphrase',
};
export const helpButtonAdminClaimLinkFile = path.join(TEST_DIR, 'help-button-admin-claim.txt');
export const helpButtonAdminStateFile = path.join(TEST_DIR, 'help-button-admin-storage-state.json');
// live-updates.spec.ts's own: it is the other browser that changes the
// board and the accounts a second coach is watching (it creates that coach
// and the accounts it changes), which needs manage_users, and every other
// bootstrap admin's single-use link is claimed by another file, in another
// worker.
const LIVE_ADMIN_USERNAME = 'e2e-live-admin';
export const liveAdminCredentials = {
  username: LIVE_ADMIN_USERNAME,
  password: 'e2e-live-updates-passphrase',
};
export const liveAdminClaimLinkFile = path.join(TEST_DIR, 'live-admin-claim.txt');
export const liveAdminStateFile = path.join(TEST_DIR, 'live-admin-storage-state.json');
// The coach whose open board and Accounts it watches, and that coach's saved
// session.
export const liveCoachCredentials = { username: 'e2e-live-coach', password: 'northtown-live-coach-secret' };
export const liveCoachStateFile = path.join(TEST_DIR, 'live-coach-storage-state.json');
// notifications.spec.ts's own: it creates a fresh student per test, which
// needs manage_users, and every other bootstrap admin's single-use link is
// claimed by another file, in another worker. Its saved session, so each test
// acts on the board without spending another sign-in.
const NOTIFICATIONS_ADMIN_USERNAME = 'e2e-notifications-admin';
export const notificationsAdminCredentials = {
  username: NOTIFICATIONS_ADMIN_USERNAME,
  password: 'e2e-notifications-passphrase',
};
export const notificationsAdminClaimLinkFile = path.join(TEST_DIR, 'notifications-admin-claim.txt');
export const notificationsAdminStateFile = path.join(TEST_DIR, 'notifications-admin-storage-state.json');
// remove-email.spec.ts's own: it creates a fresh member per test, which needs
// manage_users, and every other bootstrap admin's single-use link is claimed by
// another file, in another worker.
const REMOVE_EMAIL_ADMIN_USERNAME = 'e2e-remove-email-admin';
export const removeEmailAdminCredentials = {
  username: REMOVE_EMAIL_ADMIN_USERNAME,
  password: 'e2e-remove-email-passphrase',
};
export const removeEmailAdminClaimLinkFile = path.join(TEST_DIR, 'remove-email-admin-claim.txt');
export const removeEmailAdminStateFile = path.join(TEST_DIR, 'remove-email-admin-storage-state.json');
// form-pages.spec.ts's own: it makes an account for its claim link, which needs
// manage_users, and every other bootstrap admin's single-use link is claimed by
// another file, in another worker.
const FORM_PAGES_ADMIN_USERNAME = 'e2e-form-pages-admin';
export const formPagesAdminCredentials = {
  username: FORM_PAGES_ADMIN_USERNAME,
  password: 'e2e-form-pages-passphrase',
};
export const formPagesAdminClaimLinkFile = path.join(TEST_DIR, 'form-pages-admin-claim.txt');
export const formPagesAdminStateFile = path.join(TEST_DIR, 'form-pages-admin-storage-state.json');
// documents.spec.ts's own: it creates a parent, a student and a coach, which
// needs manage_users, and every other bootstrap admin's single-use link is
// claimed by another file, in another worker.
const DOCUMENTS_ADMIN_USERNAME = 'e2e-documents-admin';
export const documentsAdminCredentials = {
  username: DOCUMENTS_ADMIN_USERNAME,
  password: 'e2e-documents-passphrase',
};
export const documentsAdminClaimLinkFile = path.join(TEST_DIR, 'documents-admin-claim.txt');
export const documentsAdminStateFile = path.join(TEST_DIR, 'documents-admin-storage-state.json');
// documents-admin.spec.ts's own: it makes a coach and a drafter, which needs
// manage_users, for the reason documentsAdminCredentials gives.
const DOCUMENTS_TAB_ADMIN_USERNAME = 'e2e-documents-tab-admin';
export const documentsTabAdminCredentials = {
  username: DOCUMENTS_TAB_ADMIN_USERNAME,
  password: 'e2e-documents-tab-passphrase',
};
export const documentsTabAdminClaimLinkFile = path.join(TEST_DIR, 'documents-tab-admin-claim.txt');
export const documentsTabAdminStateFile = path.join(TEST_DIR, 'documents-tab-admin-storage-state.json');
// document-highlights.spec.ts's own: it makes a coach, two parents and a
// mentor, which needs manage_users, for the reason documentsAdminCredentials
// gives.
const DOCUMENT_HIGHLIGHTS_ADMIN_USERNAME = 'e2e-document-highlights-admin';
export const documentHighlightsAdminCredentials = {
  username: DOCUMENT_HIGHLIGHTS_ADMIN_USERNAME,
  password: 'e2e-document-highlights-passphrase',
};
export const documentHighlightsAdminClaimLinkFile = path.join(TEST_DIR, 'document-highlights-admin-claim.txt');
export const documentHighlightsAdminStateFile = path.join(TEST_DIR, 'document-highlights-admin-storage-state.json');
// photo-tray.spec.ts's own: it makes uploaders and grants them the photo grant,
// which needs manage_users, and every other bootstrap admin's single-use link
// is claimed by another file, in another worker.
const PHOTO_TRAY_ADMIN_USERNAME = 'e2e-photo-tray-admin';
export const photoTrayAdminCredentials = {
  username: PHOTO_TRAY_ADMIN_USERNAME,
  password: 'e2e-photo-tray-passphrase',
};
export const photoTrayAdminClaimLinkFile = path.join(TEST_DIR, 'photo-tray-admin-claim.txt');
export const photoTrayAdminStateFile = path.join(TEST_DIR, 'photo-tray-admin-storage-state.json');
// page-drafts.spec.ts's own: it makes a coach and a drafter and grants the
// drafting grant, which needs manage_users, and every other bootstrap admin's
// single-use link is claimed by another file, in another worker.
const PAGE_DRAFTS_ADMIN_USERNAME = 'e2e-page-drafts-admin';
export const pageDraftsAdminCredentials = {
  username: PAGE_DRAFTS_ADMIN_USERNAME,
  password: 'e2e-page-drafts-passphrase',
};
export const pageDraftsAdminClaimLinkFile = path.join(TEST_DIR, 'page-drafts-admin-claim.txt');
export const pageDraftsAdminStateFile = path.join(TEST_DIR, 'page-drafts-admin-storage-state.json');
// drafts-visitor.spec.ts's own: it makes a coach, a drafter and an uploader
// and grants the two grants, which needs manage_users, and every other
// bootstrap admin's single-use link is claimed by another file, in another
// worker.
const DRAFTS_VISITOR_ADMIN_USERNAME = 'e2e-drafts-visitor-admin';
export const draftsVisitorAdminCredentials = {
  username: DRAFTS_VISITOR_ADMIN_USERNAME,
  password: 'e2e-drafts-visitor-passphrase',
};
export const draftsVisitorAdminClaimLinkFile = path.join(TEST_DIR, 'drafts-visitor-admin-claim.txt');
export const draftsVisitorAdminStateFile = path.join(TEST_DIR, 'drafts-visitor-admin-storage-state.json');
// robot-drafts.spec.ts's own: it makes a coach and a drafter and grants the
// drafting grant, which needs manage_users, and every other bootstrap admin's
// single-use link is claimed by another file, in another worker.
const ROBOT_DRAFTS_ADMIN_USERNAME = 'e2e-robot-drafts-admin';
export const robotDraftsAdminCredentials = {
  username: ROBOT_DRAFTS_ADMIN_USERNAME,
  password: 'e2e-robot-drafts-passphrase',
};
export const robotDraftsAdminClaimLinkFile = path.join(TEST_DIR, 'robot-drafts-admin-claim.txt');
export const robotDraftsAdminStateFile = path.join(TEST_DIR, 'robot-drafts-admin-storage-state.json');
// The saved sign-ins of the accounts robot-drafts.spec.ts makes (see
// draftsVisitorStateFile).
export const robotDraftsStateFile = (who: string) => path.join(TEST_DIR, `robot-drafts-${who}-storage-state.json`);
// sponsor-drafts.spec.ts's own, for robot-drafts.spec.ts's reason.
const SPONSOR_DRAFTS_ADMIN_USERNAME = 'e2e-sponsor-drafts-admin';
export const sponsorDraftsAdminCredentials = {
  username: SPONSOR_DRAFTS_ADMIN_USERNAME,
  password: 'e2e-sponsor-drafts-passphrase',
};
export const sponsorDraftsAdminClaimLinkFile = path.join(TEST_DIR, 'sponsor-drafts-admin-claim.txt');
export const sponsorDraftsAdminStateFile = path.join(TEST_DIR, 'sponsor-drafts-admin-storage-state.json');
export const sponsorDraftsStateFile = (who: string) =>
  path.join(TEST_DIR, `sponsor-drafts-${who}-storage-state.json`);
// event-drafts.spec.ts's own, for robot-drafts.spec.ts's reason.
const EVENT_DRAFTS_ADMIN_USERNAME = 'e2e-event-drafts-admin';
export const eventDraftsAdminCredentials = {
  username: EVENT_DRAFTS_ADMIN_USERNAME,
  password: 'e2e-event-drafts-passphrase',
};
export const eventDraftsAdminClaimLinkFile = path.join(TEST_DIR, 'event-drafts-admin-claim.txt');
export const eventDraftsAdminStateFile = path.join(TEST_DIR, 'event-drafts-admin-storage-state.json');
export const eventDraftsStateFile = (who: string) => path.join(TEST_DIR, `event-drafts-${who}-storage-state.json`);
// preview-copy.spec.ts's own, for robot-drafts.spec.ts's reason.
const PREVIEW_COPY_ADMIN_USERNAME = 'e2e-preview-copy-admin';
export const previewCopyAdminCredentials = {
  username: PREVIEW_COPY_ADMIN_USERNAME,
  password: 'e2e-preview-copy-passphrase',
};
export const previewCopyAdminClaimLinkFile = path.join(TEST_DIR, 'preview-copy-admin-claim.txt');
export const previewCopyAdminStateFile = path.join(TEST_DIR, 'preview-copy-admin-storage-state.json');
export const previewCopyStateFile = (who: string) =>
  path.join(TEST_DIR, `preview-copy-${who}-storage-state.json`);
// draft-changes.spec.ts's own, for robot-drafts.spec.ts's reason.
const DRAFT_CHANGES_ADMIN_USERNAME = 'e2e-draft-changes-admin';
export const draftChangesAdminCredentials = {
  username: DRAFT_CHANGES_ADMIN_USERNAME,
  password: 'e2e-draft-changes-passphrase',
};
export const draftChangesAdminClaimLinkFile = path.join(TEST_DIR, 'draft-changes-admin-claim.txt');
export const draftChangesAdminStateFile = path.join(TEST_DIR, 'draft-changes-admin-storage-state.json');
export const draftChangesStateFile = (who: string) =>
  path.join(TEST_DIR, `draft-changes-${who}-storage-state.json`);
// draft-review.spec.ts's own, for robot-drafts.spec.ts's reason.
const DRAFT_REVIEW_ADMIN_USERNAME = 'e2e-draft-review-admin';
export const draftReviewAdminCredentials = {
  username: DRAFT_REVIEW_ADMIN_USERNAME,
  password: 'e2e-draft-review-passphrase',
};
export const draftReviewAdminClaimLinkFile = path.join(TEST_DIR, 'draft-review-admin-claim.txt');
export const draftReviewAdminStateFile = path.join(TEST_DIR, 'draft-review-admin-storage-state.json');
export const draftReviewStateFile = (who: string) =>
  path.join(TEST_DIR, `draft-review-${who}-storage-state.json`);
// google-sign-in.spec.ts's own, for robot-drafts.spec.ts's reason: it makes
// the accounts that set up and sign in with the fake Google.
const GOOGLE_ADMIN_USERNAME = 'e2e-google-admin';
export const googleAdminCredentials = { username: GOOGLE_ADMIN_USERNAME, password: 'e2e-google-passphrase' };
export const googleAdminClaimLinkFile = path.join(TEST_DIR, 'google-admin-claim.txt');
export const googleAdminStateFile = path.join(TEST_DIR, 'google-admin-storage-state.json');
// public.spec.ts's own: it creates a robot, which needs administer_site, and
// every other bootstrap admin's single-use link is claimed by another file, in
// another worker.
const PUBLIC_ADMIN_USERNAME = 'e2e-public-admin';
export const publicAdminCredentials = { username: PUBLIC_ADMIN_USERNAME, password: 'e2e-public-passphrase' };
export const publicAdminClaimLinkFile = path.join(TEST_DIR, 'public-admin-claim.txt');
// The saved sign-ins of the accounts that spec makes, one file each: each
// account signs in once, because a username may sign in only ten times an
// hour and the spec's tests each open a fresh browser.
export const draftsVisitorStateFile = (who: string) => path.join(TEST_DIR, `drafts-visitor-${who}-storage-state.json`);
// The server's database, which that spec reads the mail outbox from: the
// links a confirmation and a reset send exist nowhere else.
export const serverDatabaseFile = path.join(TEST_DIR, 'northtown.db');

// Role `coach`, provisioned through the accounts panel by that bootstrap
// admin. The state sweep signs in as this account for every signed-in state,
// so the claim-link/QR state is genuinely "a coach mints a link" rather than
// an admin standing in for one.
export const a11yCoachCredentials = { username: 'e2e-a11y-coach', password: 'northtown-fixture-five' };
export const a11yCoachStateFile = path.join(TEST_DIR, 'a11y-coach-storage-state.json');
// Role `parent`, provisioned by the same fixture: /documents as a parent sees
// it (serial-after-all's empty-documents scan signs in as this account too).
export const a11yParentCredentials = { username: 'e2e-a11y-parent', password: 'northtown-fixture-parent' };
export const a11yParentStateFile = path.join(TEST_DIR, 'a11y-parent-storage-state.json');

// Role `coach` (manage_tasks + use_task_board), the task board's own fixture
// — distinct from admin.spec.ts's `e2e-coach` for the identical reason
// tasksAdminCredentials is distinct from cmsAdminCredentials above.
export const taskCoachCredentials = { username: 'e2e-task-coach', password: 'northtown-fixture-three' };
// Role `student`, which holds use_task_board and nothing else: reaches the
// board, not the settings screen a coach alone may reach.
export const studentCredentials = { username: 'e2e-task-student', password: 'northtown-fixture-four' };

export const taskCoachStateFile = path.join(TEST_DIR, 'task-coach-storage-state.json');
export const studentStateFile = path.join(TEST_DIR, 'task-student-storage-state.json');

// The tag on the fixture groups the `setup` project runs (see `projects`).
const SETUP_TAG = /@setup\b/;
// The spec files whose queues are longest (a spec file's tests run in one
// worker unless it says otherwise; the state sweep's lanes and the editing
// cycle's parts are queues of their own). They are the `long` project, which
// comes before `main` in `projects`, so Playwright hands their queues out
// first: started last, tasks.spec.ts alone held a run up by seven minutes.
// One expression for both projects, so a spec is in exactly one of them; a
// file not named here is in `main`, which is always correct, only perhaps
// slower. By measured time, a file over about three minutes belongs here.
const LONG_SPECS = /\/(a11y-states|admin|tasks|google-sign-in|no-sideways-scroll|page-drafts|sign-out-elsewhere|accounts|live-updates)\.spec\.ts$/;

export default defineConfig({
  testDir: './specs',
  timeout: 30_000,
  retries: 1,
  // Eight: the server is not the limit (README, "How a run is ordered"), the
  // longest worker queue is. Six on the old layout (one queue per file) ran
  // barely faster than three, because one file was most of the run.
  workers: 8,
  expect: { timeout: 10_000 },
  use: {
    baseURL: `http://localhost:${PORT}`,
    actionTimeout: 10_000,
  },
  globalSetup: './global-setup-hook.ts',
  // Five projects in the default `npm test` run, in three phases (Playwright
  // runs a project only once every project it depends on has finished):
  // `setup`; then `long`, `main` and `webkit-iphone`; then `serial-after-all`.
  //
  // `setup` is the fixture groups tagged @setup (a11y-states.spec.ts's and
  // admin.spec.ts's): each provisions accounts that tests of its own file then
  // need while running in OTHER workers at the same time (the state sweep's
  // lanes, the editing cycle's first half), so it has to have finished before
  // they start, and a test cannot wait for a test in another worker. If a
  // setup test fails, everything after it is reported as not run: the run
  // fails within its first minute rather than after every dependent test has
  // failed on a missing account.
  //
  // `long` and `main` are every spec in ./specs but those tagged groups, in
  // parallel; `long` is only the files named in LONG_SPECS, queued first,
  // then `webkit-iphone`, then `main`.
  // `serial-after-all` holds states that are global to the shared server (the
  // empty Inbox), which no spec can reach while other workers are filing
  // messages; it depends on `long` and `main` (not `webkit-iphone`, which may
  // still be running beside it), so it runs only after every test of those two
  // has finished. Playwright skips it if one of them failed — a dependency
  // failing is what that skip means.
  //
  // One file: name it with no --project (`npx playwright test
  // specs/members.spec.ts`); `--project=main` does not find a LONG_SPECS file.
  // A dependency project runs in full whatever was named, so a targeted run
  // runs all of `setup` first; add --no-deps for any file but
  // a11y-states.spec.ts and admin.spec.ts, the two that need it. A
  // serial-after-all file cannot be run alone (README, "Running one file").
  // With NORTHTOWN_E2E_ENGINES set, only that engine's project (see above).
  projects: dialogEngine() ? dialogEngineProjects() : [
    { name: 'setup', testDir: './specs', grep: SETUP_TAG },
    { name: 'long', testDir: './specs', testMatch: LONG_SPECS, grepInvert: SETUP_TAG, dependencies: ['setup'] },
    // board-drag.spec.ts (and the album, people and section drags) again in
    // WebKit, Safari's engine, as the nearest automatic stand-in for an iPhone
    // (no Safari or iOS runs here). Its touch is synthesised in the page (see that spec's `finger`), so it checks the
    // script's touch logic and WebKit's CSS and pointer events, not iOS's own
    // gesture handling: the real-iPhone hand check in docs/known-issues.md
    // stays. Needs `npx playwright install webkit` and its system libraries.
    // launchOptions.env: see webkitEnv above.
    {
      name: 'webkit-iphone',
      testDir: './specs',
      testMatch: /(board|album|people|section)-drag\.spec\.ts$/,
      grepInvert: SETUP_TAG,
      use: { browserName: 'webkit', launchOptions: { env: webkitEnv() } },
      // Not for any account `setup` makes: only so that it runs beside `main`
      // rather than in `setup`'s phase, which would hold `main` back until
      // this project's three minutes had finished. Listed before `main` so its
      // files are handed out early: queued last, board-drag's three minutes
      // were the run's tail.
      dependencies: ['setup'],
    },
    { name: 'main', testDir: './specs', testIgnore: LONG_SPECS, grepInvert: SETUP_TAG, dependencies: ['setup'] },
    { name: 'serial-after-all', testDir: './serial-after-all', dependencies: ['long', 'main'] },
  ],
  reporter: [['list'], ['html', { open: 'never' }]],
  webServer: [
  // The fake Google (e2e/fake-google.ts), which the e2e server's Google
  // endpoints point at (NORTHTOWN_E2E_GOOGLE_BASE in the server's env below).
  // Compiled to plain JavaScript first, outside the test directory the
  // server's command empties: this machine's Node has no TypeScript support,
  // and the runner's own TypeScript loader does not reach a webServer command.
  {
    command: [
      `npx tsc fake-google.ts --ignoreConfig --module nodenext --moduleResolution nodenext`,
      `--target es2022 --types node --skipLibCheck --strict --outDir /tmp/northtown-e2e-fake-google &&`,
      `node /tmp/northtown-e2e-fake-google/fake-google.js --serve ${FAKE_GOOGLE_PORT}`,
    ].join(' '),
    url: `${fakeGoogleBase}/__health`,
    reuseExistingServer: false,
    timeout: 30_000,
  },
  {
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
      // a11y-states.spec.ts's own bootstrap account and claim link file — see
      // a11yAdminCredentials above for why it is not one of the three above.
      `${BINARY} --approot ${TEST_DIR} --create-admin ${A11Y_ADMIN_USERNAME} > ${TEST_DIR}/a11y-admin-claim.txt &&`,
      // attendance-terminal.spec.ts's own — see attendanceAdminCredentials.
      `${BINARY} --approot ${TEST_DIR} --create-admin ${ATTENDANCE_ADMIN_USERNAME} > ${TEST_DIR}/attendance-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${ATTENDANCE_VIEWS_ADMIN_USERNAME} > ${TEST_DIR}/attendance-views-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${LETTERING_ADMIN_USERNAME} > ${TEST_DIR}/lettering-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${ACCOUNTS_ADMIN_USERNAME} > ${TEST_DIR}/accounts-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${OVERFLOW_ADMIN_USERNAME} > ${TEST_DIR}/overflow-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${SIGN_OUT_ADMIN_USERNAME} > ${TEST_DIR}/sign-out-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${QUICK_LOOK_ADMIN_USERNAME} > ${TEST_DIR}/quick-look-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${CHECKLISTS_ADMIN_USERNAME} > ${TEST_DIR}/checklists-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${COPY_ADMIN_USERNAME} > ${TEST_DIR}/copy-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${SEARCH_ADMIN_USERNAME} > ${TEST_DIR}/search-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${DRAG_ADMIN_USERNAME} > ${TEST_DIR}/board-drag-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${DRAG_WEBKIT_ADMIN_USERNAME} > ${TEST_DIR}/board-drag-webkit-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${ALBUM_DRAG_ADMIN_USERNAME} > ${TEST_DIR}/album-drag-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${ALBUM_DRAG_WEBKIT_ADMIN_USERNAME} > ${TEST_DIR}/album-drag-webkit-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${PEOPLE_DRAG_ADMIN_USERNAME} > ${TEST_DIR}/people-drag-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${PEOPLE_DRAG_WEBKIT_ADMIN_USERNAME} > ${TEST_DIR}/people-drag-webkit-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${SECTION_DRAG_ADMIN_USERNAME} > ${TEST_DIR}/section-drag-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${SECTION_DRAG_WEBKIT_ADMIN_USERNAME} > ${TEST_DIR}/section-drag-webkit-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${NOTIFICATIONS_ADMIN_USERNAME} > ${TEST_DIR}/notifications-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${REMOVE_EMAIL_ADMIN_USERNAME} > ${TEST_DIR}/remove-email-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${PHOTO_TRAY_ADMIN_USERNAME} > ${TEST_DIR}/photo-tray-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${DOCUMENTS_ADMIN_USERNAME} > ${TEST_DIR}/documents-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${DOCUMENTS_TAB_ADMIN_USERNAME} > ${TEST_DIR}/documents-tab-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${DOCUMENT_HIGHLIGHTS_ADMIN_USERNAME} > ${TEST_DIR}/document-highlights-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${PAGE_DRAFTS_ADMIN_USERNAME} > ${TEST_DIR}/page-drafts-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${DRAFTS_VISITOR_ADMIN_USERNAME} > ${TEST_DIR}/drafts-visitor-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${PUBLIC_ADMIN_USERNAME} > ${TEST_DIR}/public-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${ROBOT_DRAFTS_ADMIN_USERNAME} > ${TEST_DIR}/robot-drafts-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${SPONSOR_DRAFTS_ADMIN_USERNAME} > ${TEST_DIR}/sponsor-drafts-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${EVENT_DRAFTS_ADMIN_USERNAME} > ${TEST_DIR}/event-drafts-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${PREVIEW_COPY_ADMIN_USERNAME} > ${TEST_DIR}/preview-copy-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${DRAFT_CHANGES_ADMIN_USERNAME} > ${TEST_DIR}/draft-changes-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${DRAFT_REVIEW_ADMIN_USERNAME} > ${TEST_DIR}/draft-review-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${GOOGLE_ADMIN_USERNAME} > ${TEST_DIR}/google-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${FORM_PAGES_ADMIN_USERNAME} > ${TEST_DIR}/form-pages-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${HELP_BUTTON_ADMIN_USERNAME} > ${TEST_DIR}/help-button-admin-claim.txt &&`,
      `${BINARY} --approot ${TEST_DIR} --create-admin ${LIVE_ADMIN_USERNAME} > ${TEST_DIR}/live-admin-claim.txt &&`,
      // In braces so the redirections below apply to the server alone.
      `{ ${BINARY}`,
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
      // stderr to a file (serverStderrLog above) AND to the terminal, as it
      // was before: the server's stderr goes down the pipe to tee, which
      // appends it to the file and writes it back to stderr; its stdout
      // keeps the shell's (fd 3). POSIX sh, no bash process substitution.
      // Playwright kills the whole process group, tee with it.
      `2>&1 1>&3 | tee -a ${TEST_DIR}/server-stderr.log 1>&2; } 3>&1`,
    ].join(' '),
    // MAIL IS CONFIGURED FOR THE WHOLE SUITE, and that is a coverage decision
    // rather than a convenience.
    //
    // Three controls render only when `mail::config::configured()` is true —
    // the password-reset form on the signed-out /members, and the task
    // digest's time select and the email panel on the signed-in one. Without
    // this key the server ran with no NORTHTOWN_SMTP_HOST, so none of them
    // existed for any spec, and `a11y.spec.ts`'s scan of /members reported no
    // violations about markup that was simply not on the page. Two of the five
    // blind spots docs/known-issues.md records are exactly that, and no
    // environment variable set by hand at the shell is a gate.
    //
    // `configured()` tests only that `smtp_host` is non-empty (mail/config.hpp).
    // sign-out-elsewhere.spec.ts saves and confirms an address and requests a
    // reset, so the sending thread does get messages: it fails to connect and
    // leaves them in the outbox, which is where that spec reads their links. `.invalid` is the reserved
    // TLD from RFC 6761: it cannot resolve, by specification, so a host named
    // under it can never accidentally become a real connection attempt.
    //
    // NORTHTOWN_CONTACT_MAX_PER_HOUR lifts the contact form's per-IP cap
    // (5 in production). Every request here comes from 127.0.0.1, so without
    // it the WHOLE suite shared five valid submissions an hour, and each spec
    // that filed a message had to reuse someone else's instead. Tests that
    // file a message delete it in a finally; the cap is lifted so they can
    // each file their own. Test-only: see README.
    //
    // NORTHTOWN_SIGNIN_MAX_PER_HOUR lifts the sign-in per-address cap (100
    // in production), which the sign-in form, the forgot-password form and
    // Change password all spend. The suite signs in from 127.0.0.1 well over
    // a hundred times within the hour (one full run counted 94 sign-ins and
    // 2 reset requests before the cap refused a fresh account's first
    // sign-in), and whichever spec came last got "We could not sign you in".
    // The per-username cap (10) is the defense against guessing and is left
    // as it is. Test-only: see README.
    //
    // NORTHTOWN_TIMEZONE is attendance's zone (no UTC fallback): without it
    // the door terminal's endpoint answers 503 to everything, and the
    // terminal specs would test nothing but that refusal, which the unit
    // tests already pin. It also becomes the digests' zone, which is the
    // America/Chicago they had already.
    env: {
      NORTHTOWN_SMTP_HOST: 'smtp.example.invalid',
      NORTHTOWN_CONTACT_MAX_PER_HOUR: '1000',
      NORTHTOWN_SIGNIN_MAX_PER_HOUR: '2000',
      NORTHTOWN_TIMEZONE: TEAM_TIME_ZONE,
      // Google's auth, token and userinfo endpoints, pointed at the fake
      // Google above. Test-only: never set in production (README), and the
      // server says so on stderr.
      NORTHTOWN_E2E_GOOGLE_BASE: fakeGoogleBase,
    },
    url: `http://localhost:${PORT}`,
    reuseExistingServer: false,
    timeout: 15_000,
  },
  ],
});
