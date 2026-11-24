import { test, expect } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';
import { publishedRoutes } from '../routes';
import { expectScheme, scanPage } from '../axe-scan';

// THE ROUTE SWEEP: every published path, loaded and scanned.
//
// Its companion is a11y-states.spec.ts, which sweeps named page STATES rather
// than paths. Read that file's header for why one sweep was never enough and
// for which of the two a new control belongs in.

// Controls that render on a route this sweep DOES visit, but only under some
// configuration — and which the sweep therefore scanned for years without ever
// seeing.
//
// Axe reports nothing whatever about an element that is not on the page, so
// "no violations" over a page missing the control and "no violations" over the
// control itself are the same green. docs/known-issues.md records five
// controls that passed through this sweep unseen for exactly that reason.
// These assertions are what make a green scan of /members mean something: when
// the control is absent the test says so, instead of passing.
//
// The entries below exist only because playwright.config.ts's webServer sets
// NORTHTOWN_SMTP_HOST — build_reset_form() returns immediately when
// mail::config::configured() is false. Remove that env key and these fail
// loudly, which is the entire point: the arrangement they replace failed
// silently.
//
// SIGNED-IN controls do not belong here — this loop signs nobody in. The task
// digest's time select and the account email panel are in a11y-states.spec.ts.
const requiredControls: Record<string, string[]> = {
  '/members': [
    // build_reset_form(), src/widgets/members_section.cpp. The form, the
    // field, its <label for> (setBuddy's output — an unlabelled input is
    // precisely the violation this scan exists to be able to catch), and the
    // submit button.
    '.reset-form',
    '#reset-username',
    'label[for="reset-username"]',
    '#reset-request',
  ],
};

// Both colour schemes. Playwright's colorScheme emulation is the device
// preference, which is what Auto (no data-theme on <html>) follows — so the
// dark run scans the dark palette exactly as a visitor on a dark device gets
// it. Every route, every scheme, zero exclusions: a dark palette is not
// allowed a weaker gate than the light one.
for (const scheme of ['light', 'dark'] as const) {
  test.describe(`in the ${scheme} scheme`, () => {
    test.use({ colorScheme: scheme });

    for (const route of publishedRoutes) {
      test(`${route.path} has no accessibility violations (${scheme})`, async ({ page }) => {
        await page.goto(route.path);

        // The floor, for EVERY route: the page this scan is about actually
        // rendered. Without it a route whose fixtures silently failed to
        // provision — or which quietly started 404ing — scans a page that is not
        // the one under test and reports the same green, which is the failure
        // mode this whole file exists to warn about.
        //
        // Be precise about what this does and does not prove. It proves the route
        // resolved and rendered its own page. It does NOT prove the page has
        // CONTENT: /schedule and /alumni render their heading whether or not
        // global-setup provisioned a single event or alumnus, so an empty tier-2
        // renderer still passes here. Populated scans of those renderers are what
        // admin.spec.ts and tasks.spec.ts do for the admin and task surfaces;
        // the public tier-2 routes are still scanned as global-setup leaves them.
        if (route.heading !== null) {
          await expect(
            page.locator('main h1'),
            `${route.path}: this is not the page under test, so scanning it proves nothing`,
          ).toHaveText(route.heading);
        }

        for (const selector of requiredControls[route.path] ?? []) {
          await expect(
            page.locator(selector),
            `${route.path}: ${selector} is not on the page, so scanning it proves nothing`,
          ).toHaveCount(1);
        }

        await expectScheme(page, scheme);
        await scanPage(page, `${route.path} (${scheme})`);
      });
    }

    test(`the 404 page is accessible too (${scheme})`, async ({ page }) => {
      await page.goto('/no-such-page');
      await expectScheme(page, scheme);
      const results = await new AxeBuilder({ page }).analyze();
      expect(results.violations).toEqual([]);
    });

    test(`the mobile layout is accessible (${scheme})`, async ({ page }) => {
      await page.setViewportSize({ width: 390, height: 844 });
      await page.goto('/');
      await expectScheme(page, scheme);
      const results = await new AxeBuilder({ page }).analyze();
      expect(results.violations).toEqual([]);
    });
  });
}
