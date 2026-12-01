import { test, expect } from '@playwright/test';
import { publishedRoutes } from '../routes';

// An unresolved key renders nothing at all on a public page, so it cannot be
// counted here; serial-after-all/unresolved-assets.spec.ts finds it in the
// server's log instead.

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

test('media responses carry the CSP and nosniff headers, on a 200 and on a 404', async ({ request }) => {
  // Asserted on an SVG specifically: it is the type that becomes script when a
  // browser is allowed to treat it as a document. The app-side half is what
  // this can reach; the Caddy half is a cutover blocker recorded in
  // docs/known-issues.md and cannot be tested from here.
  const found = await request.get('/asset/img/fixture.svg');
  expect(found.status()).toBe(200);
  expect(found.headers()['content-security-policy']).toBe(
    "default-src 'none'; style-src 'unsafe-inline'; sandbox",
  );
  expect(found.headers()['x-content-type-options']).toBe('nosniff');
  // Checked again on every use: a photo replaced under its key keeps its
  // URL, and a takedown's file must stop showing at once, not an hour later
  // from a cache (review #39).
  expect(found.headers()['cache-control']).toBe('public, no-cache');

  // media_resource.cpp sets both headers as the first two statements in
  // handleRequest, before either of its two 404 early returns, specifically
  // so "every response" includes the not-found path too. This is the half of
  // that claim an e2e test can reach — no C++ test can construct a
  // Wt::Http::Response to inspect at all; see docs/known-issues.md.
  const missing = await request.get('/asset/img/e2e-does-not-exist.png');
  expect(missing.status()).toBe(404);
  expect(missing.headers()['content-security-policy']).toBe(
    "default-src 'none'; style-src 'unsafe-inline'; sandbox",
  );
  expect(missing.headers()['x-content-type-options']).toBe('nosniff');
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
