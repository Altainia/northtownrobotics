import { test, expect, type Page } from '@playwright/test';

import { gotoSettled } from '../wt-helpers';

// AUTO: no data-theme on <html>, so the page follows the device's colour
// scheme — resources/scss/northtown.scss emits the dark roles under
// `@media (prefers-color-scheme: dark)` for `:root:not([data-theme='light'])`.
//
// The expected colours are read from the contrast-pair records
// (--pair-body-bg / --pair-dark-body-bg), which are emitted on :root in BOTH
// schemes and never swap. Comparing the body against --color-page-bg instead
// would prove nothing: that property is whatever the active palette says, so
// "the body is painted with the active page background" holds in light,
// in dark, and with the dark block missing altogether.

interface Paint {
  body: string;
  scheme: string;
  light: string;
  dark: string;
}

async function paint(page: Page): Promise<Paint> {
  return page.evaluate(() => {
    const resolve = (value: string) => {
      const probe = document.createElement('div');
      probe.style.backgroundColor = value;
      document.body.appendChild(probe);
      const resolved = getComputedStyle(probe).backgroundColor;
      probe.remove();
      return resolved;
    };
    return {
      body: getComputedStyle(document.body).backgroundColor,
      scheme: getComputedStyle(document.documentElement).colorScheme,
      light: resolve('var(--pair-body-bg)'),
      dark: resolve('var(--pair-dark-body-bg)'),
    };
  });
}

// The two records must name two different, real colours, or every comparison
// below could pass against an unset property (which resolves to transparent).
function expectDistinctPalettes(p: Paint) {
  expect(p.light, JSON.stringify(p)).toMatch(/^rgb\(/);
  expect(p.dark, JSON.stringify(p)).toMatch(/^rgb\(/);
  expect(p.dark, JSON.stringify(p)).not.toBe(p.light);
}

test.describe('Auto under a dark device', () => {
  test.use({ colorScheme: 'dark' });

  test('/ is painted with the dark page background and a dark color-scheme', async ({ page }) => {
    await gotoSettled(page, '/');
    const p = await paint(page);
    expectDistinctPalettes(p);
    expect(p.body, JSON.stringify(p)).toBe(p.dark);
    expect(p.scheme, JSON.stringify(p)).toBe('dark');
  });

  // The override the footer switch (a later task) will set: an explicit
  // Light wins over a dark device.
  test("data-theme='light' wins over a dark device", async ({ page }) => {
    await gotoSettled(page, '/');
    await page.evaluate(() => document.documentElement.setAttribute('data-theme', 'light'));
    const p = await paint(page);
    expectDistinctPalettes(p);
    expect(p.body, JSON.stringify(p)).toBe(p.light);
    expect(p.scheme, JSON.stringify(p)).toBe('light');
  });
});

test.describe('Auto under a light device', () => {
  test.use({ colorScheme: 'light' });

  test('/ is painted with the light page background and a light color-scheme', async ({ page }) => {
    await gotoSettled(page, '/');
    const p = await paint(page);
    expectDistinctPalettes(p);
    expect(p.body, JSON.stringify(p)).toBe(p.light);
    expect(p.scheme, JSON.stringify(p)).toBe('light');
  });

  test("data-theme='dark' wins over a light device", async ({ page }) => {
    await gotoSettled(page, '/');
    await page.evaluate(() => document.documentElement.setAttribute('data-theme', 'dark'));
    const p = await paint(page);
    expectDistinctPalettes(p);
    expect(p.body, JSON.stringify(p)).toBe(p.dark);
    expect(p.scheme, JSON.stringify(p)).toBe('dark');
  });

  // Review Focus 5: the device changes scheme with the page open, and Auto
  // follows without a reload. The marker is a property on window: a reload or
  // a navigation would discard it, so its survival is what "without a reload"
  // means here, rather than an assumption.
  test('follows a scheme change with the page open, without a reload', async ({ page }) => {
    await gotoSettled(page, '/');
    const before = await paint(page);
    expectDistinctPalettes(before);
    expect(before.body, JSON.stringify(before)).toBe(before.light);

    await page.evaluate(() => {
      (window as unknown as { __themeMarker: string }).__themeMarker = 'still here';
    });
    await page.emulateMedia({ colorScheme: 'dark' });

    await expect.poll(async () => (await paint(page)).body).toBe(before.dark);
    expect((await paint(page)).scheme).toBe('dark');
    expect(
      await page.evaluate(() => (window as unknown as { __themeMarker?: string }).__themeMarker),
      'the page reloaded, so this did not test following without one',
    ).toBe('still here');

    // ...and back again.
    await page.emulateMedia({ colorScheme: 'light' });
    await expect.poll(async () => (await paint(page)).body).toBe(before.light);
  });
});
