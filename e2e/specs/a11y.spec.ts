import { test, expect } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';
import { publishedRoutes } from '../routes';

for (const route of publishedRoutes) {
  test(`${route.path} has no accessibility violations`, async ({ page }) => {
    await page.goto(route.path);

    const results = await new AxeBuilder({ page })
      .withTags(['wcag2a', 'wcag2aa'])
      .analyze();

    // Print the detail rather than only a count, so a failure is actionable.
    if (results.violations.length > 0) {
      console.error(
        `${route.path}:\n` +
          results.violations
            .map((v) => `  [${v.impact}] ${v.id}: ${v.help}\n    ${v.nodes.map((n) => n.target.join(' ')).join('\n    ')}`)
            .join('\n'),
      );
    }

    expect(results.violations).toEqual([]);
  });
}

test('the 404 page is accessible too', async ({ page }) => {
  await page.goto('/no-such-page');
  const results = await new AxeBuilder({ page }).withTags(['wcag2a', 'wcag2aa']).analyze();
  expect(results.violations).toEqual([]);
});

test('the mobile layout is accessible', async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await page.goto('/');
  const results = await new AxeBuilder({ page }).withTags(['wcag2a', 'wcag2aa']).analyze();
  expect(results.violations).toEqual([]);
});
