import { test, expect } from '@playwright/test';
import { publishedRoutes } from '../routes';

test('no page references an unresolved asset', async ({ page }) => {
  // Assets are absent at build time by design, so this is the hard gate that
  // replaces a build-time asset check.
  const unresolved: string[] = [];

  for (const route of publishedRoutes) {
    await page.goto(route.path);
    const count = await page.locator('.asset-placeholder').count();
    if (count > 0) unresolved.push(`${route.path} (${count})`);
  }

  expect(unresolved, `pages rendering placeholder images: ${unresolved.join(', ')}`).toEqual([]);
});

test('every image has non-empty alt text', async ({ page }) => {
  const offenders: string[] = [];

  for (const route of publishedRoutes) {
    await page.goto(route.path);
    const bad = await page.locator('main img').evaluateAll((images) =>
      images.filter((img) => !(img as HTMLImageElement).alt.trim()).length,
    );
    if (bad > 0) offenders.push(`${route.path} (${bad})`);
  }

  expect(offenders, `images missing alt text: ${offenders.join(', ')}`).toEqual([]);
});

test('no referenced asset 404s', async ({ page }) => {
  const failures: string[] = [];
  page.on('response', (response) => {
    if (response.status() >= 400) failures.push(`${response.status()} ${response.url()}`);
  });

  for (const route of publishedRoutes) {
    await page.goto(route.path);
  }

  expect(failures, `failed requests: ${failures.join(', ')}`).toEqual([]);
});
