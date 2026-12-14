import { test, expect } from '@playwright/test';
import { routes, publishedRoutes, legacyRedirects } from '../routes';

for (const route of publishedRoutes) {
  test(`${route.path} renders its heading`, async ({ page }) => {
    const response = await page.goto(route.path);
    expect(response?.status(), `${route.path} should answer 200`).toBe(200);
    const h1 = page.locator('main h1');
    await expect(h1).toHaveCount(1);
    await expect(h1).toContainText(route.heading!);
  });
}

for (const route of routes.filter((r) => !r.published)) {
  test(`${route.path} is not reachable while unpublished`, async ({ page }) => {
    const response = await page.goto(route.path);
    // published:false gates routing at the HTTP layer, not just the nav or the
    // body text. A soft 404 (200 with a "Page not found" body) is invisible to
    // this assertion unless we check the real status code.
    expect(response?.status(), `${route.path} should answer 404, not a soft 404`).toBe(404);
    await expect(page.locator('main h1')).toContainText('Page not found');
    await expect(page.locator('nav a[href$="' + route.path + '"]')).toHaveCount(0);
  });
}

test('the landmark structure is present on every published page', async ({ page }) => {
  for (const route of publishedRoutes) {
    await page.goto(route.path);
    await expect(page.locator('header')).toHaveCount(1);
    await expect(page.locator('nav[aria-label="Main"]')).toHaveCount(1);
    await expect(page.locator('main#main-content')).toHaveCount(1);
    await expect(page.locator('footer')).toHaveCount(1);
  }
});

test('heading levels never skip', async ({ page }) => {
  for (const route of publishedRoutes) {
    await page.goto(route.path);
    const levels = await page
      .locator('main h1, main h2, main h3, main h4, main h5, main h6')
      .evaluateAll((nodes) => nodes.map((n) => Number(n.tagName.slice(1))));

    let previous = 0;
    for (const level of levels) {
      if (previous !== 0) {
        expect(level, `${route.path}: jumped from h${previous} to h${level}`).toBeLessThanOrEqual(previous + 1);
      }
      previous = level;
    }
  }
});

test('the nav contains exactly the pages marked inNav', async ({ page }) => {
  await page.goto('/');
  const hrefs = await page.locator('nav[aria-label="Main"] a').evaluateAll((links) =>
    links.map((a) => new URL((a as HTMLAnchorElement).href).pathname),
  );

  for (const route of routes.filter((r) => r.inNav)) {
    expect(hrefs, `${route.path} should be in the nav`).toContain(route.path);
  }
  for (const route of routes.filter((r) => !r.inNav)) {
    expect(hrefs, `${route.path} should not be in the nav`).not.toContain(route.path);
  }
});

for (const redirect of legacyRedirects) {
  test(`${redirect.from} answers a real 301 to ${redirect.to}`, async ({ request, baseURL }) => {
    // A previous round shipped an in-session setInternalPath() rewrite that
    // answered 200 at the old URL — duplicate content, not a redirect. Only a
    // response.status() + Location header check catches that; following the
    // redirect through a browser and landing on the right page passes for
    // both behaviours, so it proves nothing on its own.
    const response = await request.get(`${baseURL}${redirect.from}`, { maxRedirects: 0 });
    expect(response.status(), `${redirect.from} should answer 301`).toBe(301);
    const location = response.headers()['location'];
    expect(location, `${redirect.from} Location header`).toBe(redirect.to);
  });

  test(`${redirect.from} lands on ${redirect.to} in a browser`, async ({ page }) => {
    await page.goto(redirect.from);
    await expect(page).toHaveURL(new RegExp(`${redirect.to}$`));
  });
}

test('an unknown path renders the 404 inside the shell', async ({ page }) => {
  const response = await page.goto('/no-such-page');
  expect(response?.status(), 'an unknown path should answer 404').toBe(404);
  await expect(page.locator('main h1')).toContainText('Page not found');
  // The 404 is a real page, not a bare error: chrome is still present.
  await expect(page.locator('nav[aria-label="Main"]')).toHaveCount(1);
  await expect(page.locator('footer')).toHaveCount(1);
});

test('pages render without JavaScript', async ({ browser }) => {
  // Progressive bootstrap is the reason this site is crawlable. If this test
  // fails, the config regressed and search engines see an empty page.
  const context = await browser.newContext({ javaScriptEnabled: false });
  const page = await context.newPage();

  await page.goto('/');
  await expect(page.locator('main h1')).toContainText('Northtown Robotics');
  await expect(page.locator('nav[aria-label="Main"] a')).not.toHaveCount(0);

  await context.close();
});

test('without JavaScript a phone gets the menu open and no Menu button', async ({ browser }) => {
  // The Menu button is inert until nav.js runs, which is what removes its
  // hidden attribute; _layout.scss shows it on a phone only as
  // #nav-toggle:not([hidden]). Drop that guard and a dead, focusable button
  // appears on every no-JS phone page.
  const context = await browser.newContext({ javaScriptEnabled: false, viewport: { width: 390, height: 844 } });
  const page = await context.newPage();

  await page.goto('/');
  await expect(page.locator('#nav-toggle')).toBeAttached();
  await expect(page.locator('#nav-toggle')).toBeHidden();
  await expect(page.locator('nav[aria-label="Main"] a').first()).toBeVisible();

  await context.close();
});

test('the contact form submits without JavaScript', async ({ browser }) => {
  // The nested-<form> bug that broke submission with JS enabled was fixed by
  // removing a setHtmlTagName("form") call. That fix is architecturally sound,
  // but it touched the element the no-JS path posts through — so the no-JS path
  // needs its own check rather than an argument that it should still work.
  const context = await browser.newContext({ javaScriptEnabled: false });
  const page = await context.newPage();

  await page.goto('/contact');
  await expect(page.locator('main h1')).toContainText('Contact');

  // The controls must be real form fields the browser can post, not
  // JS-populated widgets.
  await page.fill('#contact-name', 'A. Parent');
  // At the e2e sender domain (contact-fixtures.ts), which is how the
  // serial-after-all project's cleanup recognises this message as the suite's.
  await page.fill('#contact-email', 'parent@example.invalid');
  await page.fill('#contact-body', 'Sent with JavaScript disabled.');

  // Past the minimum submit time, so the timing gate is not what answers.
  await page.waitForTimeout(3500);
  await page.locator('main .button-primary').click();

  // Either outcome proves the round trip reached the server and came back:
  // a confirmation, or a validation summary. What must NOT happen is nothing
  // at all, which is exactly how the JS-path bug presented.
  //
  // Both elements are always present in the DOM (one is populated, the other
  // stays empty), so a plain `.not.toHaveText('')` on the combined selector
  // hits Playwright's strict-mode requirement that a text assertion resolve
  // to exactly one element. Filtering to the one with real content first
  // keeps the same "at least one of the two got a real response" check
  // without that mechanical collision.
  await expect(
    page.locator('#toast-list .toast, #form-summary').filter({ hasText: /\S/ }),
  ).not.toHaveCount(0);

  await context.close();
});

test('the mobile nav opens and closes by keyboard', async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await page.goto('/');

  const toggle = page.locator('#nav-toggle');
  await expect(toggle).toBeVisible();
  await expect(toggle).toHaveAttribute('aria-expanded', 'false');

  await toggle.focus();
  await page.keyboard.press('Enter');
  await expect(toggle).toHaveAttribute('aria-expanded', 'true');
  await expect(page.locator('nav[aria-label="Main"]')).toBeVisible();

  await page.keyboard.press('Escape');
  await expect(toggle).toHaveAttribute('aria-expanded', 'false');
});

test('the tier-2 fixtures actually rendered, so the axe sweep saw something', async ({ page }) => {
  // Without this the suite provisions fixtures, the seed loader ignores them,
  // every renderer emits its empty state, and the axe sweep passes having
  // scanned nothing — which is the exact failure this fixture work exists to
  // end, wearing a green tick.
  await page.goto('/frc');
  await expect(page.getByRole('heading', { name: 'Fixture Coach' })).toBeVisible();

  await page.goto('/alumni');
  await expect(page.getByText('Fixture Graduate')).toBeVisible();

  await page.goto('/schedule');
  await expect(page.getByText('Fixture Regional')).toBeVisible();
  await expect(page.locator('time[datetime]').first()).toBeVisible();
});

test('the skip link is the first focusable element and moves focus to main', async ({ page }) => {
  await page.goto('/');
  await page.keyboard.press('Tab');

  const focused = page.locator(':focus');
  await expect(focused).toHaveClass(/skip-link/);

  await page.keyboard.press('Enter');
  await expect(page.locator(':focus')).toHaveAttribute('id', 'main-content');
});
