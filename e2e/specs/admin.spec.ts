import { test, expect, type Browser, type BrowserContext, type Page } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';
import { readFileSync } from 'node:fs';

import {
  cmsAdminCredentials,
  cmsClaimLinkFile,
  coachCredentials,
  coachStateFile,
  mentorCredentials,
} from '../playwright.config';

// Serial, retries 0, for exactly the reasons members.spec.ts records: the
// fixture accounts below are provisioned once, through single-use claim links,
// and a group retry would re-run the provisioning test against links that have
// already been spent — failing it on a cause unrelated to whatever actually
// broke, and masking the real failure behind it.
//
// Serial also gives the later tests the state the earlier ones create: the
// axe sweep at the bottom scans /admin/history and /admin/events POPULATED,
// which they only are because the tests above wrote to them.
test.describe.configure({ mode: 'serial', retries: 0 });

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;

type Credentials = { username: string; password: string };

function readBootstrapClaimPath(): string {
  const output = readFileSync(cmsClaimLinkFile, 'utf8');
  const match = output.match(CLAIM_LINK);
  if (!match) {
    throw new Error(`e2e: no claim link in --create-admin output:\n${output}`);
  }
  return match[0];
}

async function claimAccount(page: Page, claimPath: string, password: string) {
  await page.goto(claimPath);
  await expect(page.locator('#claim-password')).toBeVisible();
  await page.locator('#claim-password').fill(password);
  await page.locator('.claim-submit').click();
  await expect(page.locator('main')).toContainText('password is set');
}

// Every link on the page that points INTO the admin surface.
//
// Same-page fragment links are excluded, and that is not a loophole: the skip
// link renders as "<current URL>#main-content", so on /admin itself its
// pathname is /admin. It discloses nothing — it is the address the visitor
// typed, echoed back — and counting it would make this assertion impossible to
// satisfy without weakening it to something that checks nothing.
async function adminLinkTargets(page: Page): Promise<string[]> {
  return page.locator('a[href]').evaluateAll((nodes) =>
    nodes
      .map((n) => n as HTMLAnchorElement)
      .filter((a) => !(a.hash !== '' && a.pathname === window.location.pathname))
      .map((a) => a.pathname)
      .filter((pathname) => pathname === '/admin' || pathname.startsWith('/admin/')),
  );
}

async function signIn(page: Page, who: Credentials) {
  await page.goto('/members');
  await page.locator('#signin-username').fill(who.username);
  await page.locator('#signin-password').fill(who.password);
  await page.locator('.button-primary').click();
  await expect(page.locator('.account-panel')).toBeVisible();
}

// A browser already carrying the coach's session cookie, from the state the
// provisioning test saved. See coachStateFile in playwright.config.ts for why
// this is not simply a signIn() call per test: the per-username sign-in
// limiter caps attempts at ten, and this file has more coach tests than that.
async function coachBrowser(
  browser: Browser,
  options: { javaScriptEnabled?: boolean } = {},
): Promise<{ context: BrowserContext; page: Page }> {
  const context = await browser.newContext({ storageState: coachStateFile, ...options });
  const page = await context.newPage();
  return { context, page };
}

// Creates a page through the CMS and returns once it is saved.
//
// Every test here works on a page it made itself rather than on one of the
// seeded fixtures. The suite runs three workers against ONE server and ONE
// database, so a spec that published /schedule would break routes.spec.ts's
// published:false gate in another worker, intermittently and confusingly.
async function createPage(
  page: Page,
  fields: { slug: string; title: string; published: boolean },
  options: { scripted?: boolean } = {},
) {
  const scripted = options.scripted ?? true;

  await page.goto('/admin/pages');
  await page.locator('#new-page').click();

  // "New page" routes straight into the editor for the draft it just made —
  // and on the scripted path this then reloads that editor before touching it.
  //
  // Not belt and braces: a Wt handler that reports and then rebuilds sends
  // both in one response, and the browser applies that response in pieces, so
  // a field filled while the rebuild is still landing is silently cleared, and
  // a button clicked in the same window is a button about to be replaced. Both
  // cost this spec a flake before the reloads went in — an empty username
  // posted as a new account, and a save that never happened. A full load has
  // one completion point, and Playwright knows when it is.
  //
  // The no-JS path needs none of it, and must not do it: there every click is
  // already a full navigation, so nothing is ever half-applied — and the
  // internal-path change that the scripted path shows in the address bar is
  // not reflected there until the save, so waiting for that URL would simply
  // hang.
  if (scripted) {
    await page.waitForURL(/\/admin\/pages\/[^/?]+/);
    await page.goto(new URL(page.url()).pathname);
  }
  await expect(page.locator('#page-title')).toHaveValue('Untitled page');

  await page.locator('#page-slug').fill(fields.slug);
  await page.locator('#page-title').fill(fields.title);
  await page.locator('#page-nav-label').fill(fields.title);
  if (fields.published) {
    await page.locator('#page-published').check();
  }
  await page.locator('#save-page').click();

  await expect(page.locator('.form-success')).toContainText('Saved');
  // The renamed slug, in the address bar. Anchored loosely on purpose: with
  // JavaScript off there is no history API, so Wt carries the session in a
  // ?wtd= query string that the scripted path never shows.
  await expect(page).toHaveURL(new RegExp(`/admin/pages/${fields.slug}(\\?|$)`));
}

// Opens a saved page's editor from scratch. Every caller that edits a page it
// has already saved goes through this rather than carrying on with the form in
// front of it — see createPage for why a rebuilt form is not a settled one.
async function openPageEditor(page: Page, slug: string, expectedTitle: string) {
  await page.goto(`/admin/pages/${slug}`);
  await expect(page.locator('#page-title')).toHaveValue(expectedTitle);
}

// ── Fixtures ────────────────────────────────────────────────────────────────

test('provisions a coach and a mentor through the accounts panel', async ({ page, context }) => {
  await claimAccount(page, readBootstrapClaimPath(), cmsAdminCredentials.password);
  await signIn(page, cmsAdminCredentials);
  await expect(page.locator('.user-admin')).toBeVisible();

  const claims: Record<string, string> = {};
  let previous = '';

  for (const [who, roleLabel] of [
    [coachCredentials, 'Coach'],
    [mentorCredentials, 'Mentor'],
  ] as Array<[Credentials, string]>) {
    // A fresh load per account, deliberately.
    //
    // Creating one account reports and then rebuilds the whole panel, and Wt
    // sends both in a single response that the browser applies in pieces. The
    // second account's username, typed straight after the first one's summary
    // appeared, therefore lands in a field the rest of that same response is
    // still about to replace — the submit then posts an EMPTY username, the
    // panel answers "a username may contain lowercase letters...", and the
    // claim link on screen is still the first account's. Reloading first means
    // there is no half-applied update to race, and it is also why the
    // claim-link element below is absent until this creation puts it there.
    await page.goto('/members');
    await expect(page.locator('.claim-link')).toHaveCount(0);

    await page.locator('#new-user-username').fill(who.username);
    await page.locator('#new-user-display-name').fill(who.username);
    await page.locator('#new-user-role').selectOption({ label: roleLabel });
    // The value really is in the field at the moment of submission. Without
    // this the failure above is a confusing message about username characters
    // rather than "the form was not ready".
    await expect(page.locator('#new-user-username')).toHaveValue(who.username);
    await page.locator('.create-user-submit').click();

    await expect(page.locator('#user-admin-summary')).toContainText(
      `Account created for '${who.username}'`,
    );

    // The raw token is shown once and only here — the database holds its hash.
    const link = page.locator('.claim-link');
    await expect(link).toBeVisible();
    const path = ((await link.textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
    expect(path, `no claim link shown for ${who.username}`).toMatch(CLAIM_LINK);
    expect(path, 'each account must get its own claim link').not.toBe(previous);
    claims[who.username] = path;
    previous = path;
  }

  // Claimed in their own contexts, signed out, exactly as a real member would.
  for (const who of [coachCredentials, mentorCredentials]) {
    const fresh = await context.browser()!.newContext();
    const freshPage = await fresh.newPage();
    await claimAccount(freshPage, claims[who.username], who.password);
    await fresh.close();
  }

  // The mentor is a mentor: signed in, with no accounts panel, because
  // manage_users and administer_site travel together in capabilities_for().
  // If this ever shows the panel, the role assignment above silently failed
  // and the 404 assertion below would be passing for the wrong reason.
  const mentorContext = await context.browser()!.newContext();
  const mentorPage = await mentorContext.newPage();
  await signIn(mentorPage, mentorCredentials);
  await expect(mentorPage.locator('.user-admin')).toHaveCount(0);
  await mentorContext.close();

  // The coach's session, saved once for every test below to reuse. The coach
  // DOES get the accounts panel, which is the other half of the same
  // capability mapping: this is the account the CMS is driven as, so a coach
  // silently created with the wrong role has to fail here rather than turn
  // into a confusing 404 twelve tests later.
  const coachContext = await context.browser()!.newContext();
  const coachPage = await coachContext.newPage();
  await signIn(coachPage, coachCredentials);
  await expect(coachPage.locator('.user-admin')).toBeVisible();
  await coachContext.storageState({ path: coachStateFile });
  await coachContext.close();
});

// ── The authorization boundary ──────────────────────────────────────────────

test('/admin is a 404 for a signed-out visitor, disclosing nothing', async ({ page }) => {
  const response = await page.goto('/admin');

  // A real 404 status, not a soft one, and specifically not 401 or 403:
  // either of those confirms the surface exists to anyone who asks.
  expect(response?.status(), '/admin should answer 404 to a stranger').toBe(404);

  await expect(page.locator('main h1')).toContainText('Page not found');
  await expect(page).toHaveTitle('Page not found | Northtown Robotics');

  // Nothing about the response may hint that there is something here. Not the
  // admin sub-nav, not a sign-in prompt (which would say "there is something
  // worth signing in for"), not a link into the surface.
  await expect(page.locator('nav[aria-label="Admin sections"]')).toHaveCount(0);
  await expect(page.locator('#signin-username')).toHaveCount(0);
  expect(await adminLinkTargets(page)).toEqual([]);

  const body = (await page.locator('body').textContent()) ?? '';
  expect(body).not.toMatch(/Site administration|administer|permission|not authorised|not authorized|forbidden/i);

  // The sub-paths too: a 404 on /admin alone would be worth very little if
  // /admin/pages answered anything else.
  for (const path of ['/admin/pages', '/admin/robots', '/admin/history']) {
    const sub = await page.goto(path);
    expect(sub?.status(), `${path} should answer 404 to a stranger`).toBe(404);
    await expect(page.locator('main h1')).toContainText('Page not found');
  }
});

test('/admin is a 404 for a signed-in mentor', async ({ page }) => {
  // The assertion this whole spec exists for. try_admin_path checks a
  // CAPABILITY, not a session — so a member who is genuinely signed in, with a
  // genuine session cookie, must still get the same indistinguishable 404 as a
  // stranger. This is what fails if administer_site is ever granted to the
  // wrong role in capabilities_for().
  await signIn(page, mentorCredentials);

  const response = await page.goto('/admin');
  expect(response?.status(), '/admin should answer 404 to a signed-in mentor').toBe(404);
  await expect(page.locator('main h1')).toContainText('Page not found');
  await expect(page.locator('nav[aria-label="Admin sections"]')).toHaveCount(0);
  expect(await adminLinkTargets(page)).toEqual([]);

  // Still signed in — the 404 is about capability, not about the session
  // having quietly ended, which would make this pass for the wrong reason.
  await page.goto('/members');
  await expect(page.locator('.account-panel')).toBeVisible();

  for (const path of ['/admin/pages', '/admin/pages/frc', '/admin/events', '/admin/history']) {
    const sub = await page.goto(path);
    expect(sub?.status(), `${path} should answer 404 to a signed-in mentor`).toBe(404);
    await expect(page.locator('main h1')).toContainText('Page not found');
  }
});

// ── The editing cycle ───────────────────────────────────────────────────────

test('a coach can draft a page, publish it, and see it on the public site', async ({ browser }) => {
  const { context: coach, page } = await coachBrowser(browser);

  await createPage(page, { slug: 'e2e-cms-cycle', title: 'E2E Draft Title', published: false });

  // Still a draft: the list says so in a word, never a colour.
  await page.goto('/admin/pages');
  const row = page.locator('tr', { has: page.locator('a[aria-label="Edit e2e-cms-cycle"]') });
  await expect(row.locator('.state')).toHaveText('Draft');

  // Retitle and publish in one save, which is the ordinary way this happens.
  await openPageEditor(page, 'e2e-cms-cycle', 'E2E Draft Title');
  await page.locator('#page-title').fill('E2E Published Title');
  await page.locator('#page-nav-label').fill('E2E Published');
  await page.locator('#page-published').check();
  await page.locator('#save-page').click();
  await expect(page.locator('.form-success')).toContainText('Saved');

  await page.goto('/admin/pages');
  await expect(row.locator('.state')).toHaveText('Published');

  // The public route, anonymously: a real 200 with the NEW title as its h1.
  const anonymous = await browser.newContext();
  const visitor = await anonymous.newPage();
  const response = await visitor.goto('/e2e-cms-cycle');
  expect(response?.status()).toBe(200);
  await expect(visitor.locator('main h1')).toHaveText('E2E Published Title');

  // And in the navigation, which is built from the published pages — the half
  // of "published" that a status code alone does not cover.
  await expect(
    visitor.locator('nav[aria-label="Main"] a[href$="/e2e-cms-cycle"]'),
  ).toHaveCount(1);
  await anonymous.close();
  await coach.close();
});

test('an unpublished page 404s anonymously and previews with its banner for a coach', async ({
  browser,
}) => {
  const { context: coach, page } = await coachBrowser(browser);
  await createPage(page, { slug: 'e2e-cms-draft', title: 'E2E Draft Preview', published: false });

  // Both halves in one test on purpose. Asserted apart, either half can regress
  // into the other — a preview that leaks to everyone, or a gate that also
  // locks out the person who has to look before publishing — and the surviving
  // test keeps passing.
  const anonymous = await browser.newContext();
  const visitor = await anonymous.newPage();
  const refused = await visitor.goto('/e2e-cms-draft');
  expect(refused?.status(), 'an unpublished page must 404 for a stranger').toBe(404);
  await expect(visitor.locator('main h1')).toContainText('Page not found');
  await expect(visitor.locator('main')).not.toContainText('E2E Draft Preview');
  await expect(
    visitor.locator('nav[aria-label="Main"] a[href$="/e2e-cms-draft"]'),
  ).toHaveCount(0);
  await anonymous.close();

  const preview = await page.goto('/e2e-cms-draft');
  expect(preview?.status(), 'a coach previewing a draft must get a real page').toBe(200);
  await expect(page.locator('main h1')).toHaveText('E2E Draft Preview');
  const banner = page.locator('p.draft-banner');
  await expect(banner).toBeVisible();
  await expect(banner).toContainText('Not published');
  await coach.close();
});

test('reverting restores the earlier text and makes the history longer, not shorter', async ({
  browser,
}) => {
  const { context: coach, page } = await coachBrowser(browser);

  await createPage(page, { slug: 'e2e-cms-revert', title: 'E2E Revert One', published: true });

  await openPageEditor(page, 'e2e-cms-revert', 'E2E Revert One');
  await page.locator('#page-title').fill('E2E Revert Two');
  await page.locator('#save-page').click();
  await expect(page.locator('.form-success')).toContainText('Saved');

  const anonymous = await browser.newContext();
  const visitor = await anonymous.newPage();
  await visitor.goto('/e2e-cms-revert');
  await expect(visitor.locator('main h1')).toHaveText('E2E Revert Two');

  await page.goto('/admin/history');
  const rows = page.locator('table.admin-table tbody tr');
  const before = await rows.count();

  // The newest revision for this page holds the state BEFORE the second save,
  // i.e. the title "E2E Revert One" — a revision records what a page used to
  // be, which is what makes reverting to it a restore.
  const mine = rows.filter({ has: page.locator('.revision-entity', { hasText: 'e2e-cms-revert' }) });
  await expect(mine.first()).toBeVisible();
  await mine.first().locator('button').click();

  await expect(page.locator('.form-success')).toContainText('restored to revision');

  // The public page really moved back.
  await visitor.goto('/e2e-cms-revert');
  await expect(visitor.locator('main h1')).toHaveText('E2E Revert One');
  await anonymous.close();

  // And the history got LONGER. A revert that deleted the revision it restored
  // would leave the site with no record that the revert happened and no way to
  // put the change back — and it would still pass every assertion above.
  await page.goto('/admin/history');
  await expect(page.locator('table.admin-table tbody tr')).toHaveCount(before + 1);
  await coach.close();
});

test('sections reorder through the ordinal field with JavaScript disabled', async ({ browser }) => {
  // The ordinal field IS the reorder mechanism; drag-to-reorder is an
  // enhancement layered on top. So the plain form post is the path that has to
  // keep working, and the only way to prove it is to take the script away —
  // the same argument routes.spec.ts makes about the contact form.
  const { context, page } = await coachBrowser(browser, { javaScriptEnabled: false });

  await createPage(page, { slug: 'e2e-cms-order', title: 'E2E Order', published: true }, { scripted: false });

  const ordinals = page.locator('input[id^="section-"][id$="-ordinal"]');
  await page.locator('#add-section').click();
  await expect(ordinals).toHaveCount(1);
  await page.locator('#add-section').click();
  await expect(ordinals).toHaveCount(2);
  await openPageEditor(page, 'e2e-cms-order', 'E2E Order');

  // Ids are keyed on the stable row id, never the ordinal, so they have to be
  // read off the DOM rather than guessed — which is exactly the property that
  // keeps them pointing at the same section after a reorder.
  const ordinalIds = await ordinals.evaluateAll((nodes) => nodes.map((n) => n.id));
  expect(ordinalIds).toHaveLength(2);
  const [first, second] = ordinalIds.map((id) => id.replace(/-ordinal$/, ''));

  await page.locator(`#${first}-heading`).fill('Alpha Section');
  await page.locator(`#${second}-heading`).fill('Beta Section');
  await page.locator('#save-page').click();
  await expect(page.locator('.form-success')).toContainText('Saved');

  const anonymous = await browser.newContext();
  const visitor = await anonymous.newPage();
  await visitor.goto('/e2e-cms-order');
  await expect(visitor.locator('main h2')).toHaveText(['Alpha Section', 'Beta Section']);

  // Swap the two ordinals and save. Nothing is dragged, nothing is scripted.
  await openPageEditor(page, 'e2e-cms-order', 'E2E Order');
  await expect(page.locator(`#${first}-heading`)).toHaveValue('Alpha Section');
  await page.locator(`#${first}-ordinal`).fill('2');
  await page.locator(`#${second}-ordinal`).fill('1');
  await page.locator('#save-page').click();
  await expect(page.locator('.form-success')).toContainText('Saved');

  await visitor.goto('/e2e-cms-order');
  await expect(visitor.locator('main h2')).toHaveText(['Beta Section', 'Alpha Section']);

  await anonymous.close();
  await context.close();
});

test('an event can be created, so the events screen has rows to scan', async ({ browser }) => {
  const { context: coach, page } = await coachBrowser(browser);

  await page.goto('/admin/events');
  await page.locator('#new-event').click();
  // Reloaded before it is touched, for the reason createPage records.
  await page.waitForURL(/\/admin\/events\/[^/?]+/);
  await page.goto(new URL(page.url()).pathname);
  await expect(page.locator('#event-title')).toHaveValue('Untitled event');

  await page.locator('#event-title').fill('E2E Past Build Session');
  // Deliberately in the past. /admin/events lists everything, which is what
  // this populates; /upcoming-events filters to the future, so this event does
  // NOT change a public page that a11y.spec.ts scans in another worker at the
  // same moment. A shared server makes that difference matter.
  await page.locator('#event-starts-at').fill('2020-03-12T08:30');
  await page.locator('#event-location').fill('Northtown build space');
  await page.locator('#save-event').click();
  await expect(page.locator('.form-success')).toContainText('Saved');

  await page.goto('/admin/events');
  await expect(page.locator('table.admin-table tbody tr')).not.toHaveCount(0);
  await coach.close();
});

// ── Accessibility ───────────────────────────────────────────────────────────

// Every implemented admin route. /admin/media and /admin/inbox are declared in
// admin_routes.hpp with implemented:false and are deliberately absent from the
// sub-nav, so they are not here either.
const adminRoutes = [
  '/admin',
  '/admin/pages',
  // A seeded page with real sections of several types, not one this spec made:
  // an editor rendering two empty hero blocks exercises almost none of the
  // markup a coach actually meets.
  '/admin/pages/frc',
  '/admin/robots',
  '/admin/sponsors',
  '/admin/events',
  '/admin/history',
];

for (const route of adminRoutes) {
  test(`${route} has no accessibility violations for a coach`, async ({ browser }) => {
    const { context: coach, page } = await coachBrowser(browser);
    await page.goto(route);

    // Populated, every one of them: the pages, robots and sponsors lists come
    // from the seeded fixtures, and the history and events screens are filled
    // by the tests above — which serial mode is what guarantees have run. A
    // scan of an empty table proves close to nothing, the same lesson
    // docs/known-issues.md records about the tier-2 renderers.
    await expect(page.locator('main h1')).toHaveCount(1);
    if (route !== '/admin' && !route.startsWith('/admin/pages/')) {
      await expect(page.locator('table.admin-table tbody tr')).not.toHaveCount(0);
    }

    // No rule-tag filter and no exclusions, matching a11y.spec.ts. A screen
    // that only passes a narrowed scan has not passed.
    const results = await new AxeBuilder({ page }).analyze();

    if (results.violations.length > 0) {
      console.error(
        `${route}:\n` +
          results.violations
            .map(
              (v) =>
                `  [${v.impact}] ${v.id}: ${v.help}\n    ${v.nodes
                  .map((n) => n.target.join(' '))
                  .join('\n    ')}`,
            )
            .join('\n'),
      );
    }

    expect(results.violations).toEqual([]);
    await coach.close();
  });
}
