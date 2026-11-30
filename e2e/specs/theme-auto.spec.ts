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

// The focus ring of the two controls drawn straight onto the header (the home
// link and the Menu button). The global ring is the dark focus colour, which
// is not measured against the header's fill, so these take header-text
// instead — the colour $pair-dark-focus-header holds at 3:1. Axe does not
// judge outlines, so this reads what the browser actually paints. The member
// area, also in the header, keeps the global ring on its own band and is not
// checked here (its pair is focus-member).
test.describe('the header ring on a dark device', () => {
  test.use({ colorScheme: 'dark', viewport: { width: 390, height: 844 } });

  for (const control of ['.site-brand', '#nav-toggle']) {
    test(`${control} rings in the header pair's colour, not the page's`, async ({ page }) => {
      await gotoSettled(page, '/');
      const el = page.locator(control);
      await expect(el).toBeVisible();
      await el.focus();
      await page.keyboard.press('Shift');
      const ring = await el.evaluate((node) => {
        const resolve = (value: string) => {
          const probe = document.createElement('div');
          probe.style.color = value;
          document.body.appendChild(probe);
          const resolved = getComputedStyle(probe).color;
          probe.remove();
          return resolved;
        };
        const cs = getComputedStyle(node);
        return {
          focusVisible: node.matches(':focus-visible'),
          style: cs.outlineStyle,
          color: cs.outlineColor,
          paired: resolve('var(--pair-dark-focus-header-fg)'),
          pageRing: resolve('var(--pair-dark-focus-fg)'),
          header: getComputedStyle(node.closest('.site-header')!).backgroundColor,
          headerPair: resolve('var(--pair-dark-focus-header-bg)'),
        };
      });
      expect(ring.focusVisible, JSON.stringify(ring)).toBe(true);
      expect(ring.style, JSON.stringify(ring)).toBe('solid');
      // The two candidate colours differ, or this could not tell them apart.
      expect(ring.paired, JSON.stringify(ring)).not.toBe(ring.pageRing);
      expect(ring.header, JSON.stringify(ring)).toBe(ring.headerPair);
      expect(ring.color, JSON.stringify(ring)).toBe(ring.paired);
    });
  }
});

// The header and footer are where a page begins and ends. In dark the header
// used to stay the bright brand purple over a near-black page, and the footer
// was 1.1:1 from the page, so the page had no visible end. Each is now a fill
// a visible step from the page (1.3:1 by luminance or more), the header keeps
// a brand-purple accent along its bottom, and the footer a rule along its top
// that is 3:1 against the footer's own fill. Read from what the browser
// paints, at both widths, against the light palette, which must not change.
function luminanceOf(rgb: string): number {
  const m = /rgba?\(\s*([\d.]+)[,\s]+([\d.]+)[,\s]+([\d.]+)/.exec(rgb);
  if (!m) throw new Error(`cannot read colour ${rgb}`);
  const lin = (c: number) => {
    const s = c / 255;
    return s <= 0.04045 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * lin(Number(m[1])) + 0.7152 * lin(Number(m[2])) + 0.0722 * lin(Number(m[3]));
}
function ratioOf(a: string, b: string): number {
  const [hi, lo] = [luminanceOf(a), luminanceOf(b)].sort((x, y) => y - x);
  return (hi + 0.05) / (lo + 0.05);
}

async function chrome(page: Page) {
  return page.evaluate(() => {
    const header = getComputedStyle(document.querySelector('.site-header')!);
    const footer = getComputedStyle(document.querySelector('.site-footer')!);
    // "inset 0 -4px 0 rgb(...)" or "rgb(...) 0px -4px 0px 0px inset"
    const shadowColour = (shadow: string) => /rgba?\([^)]*\)/.exec(shadow)?.[0] ?? shadow;
    return {
      body: getComputedStyle(document.body).backgroundColor,
      header: header.backgroundColor,
      headerText: getComputedStyle(document.querySelector('.site-nav a')!).color,
      headerEdge: shadowColour(header.boxShadow),
      headerShadow: header.boxShadow,
      footer: footer.backgroundColor,
      footerEdge: shadowColour(footer.boxShadow),
      footerShadow: footer.boxShadow,
      brand: (() => {
        const probe = document.createElement('div');
        probe.style.color = 'var(--pair-dark-large-purple-fg)';
        document.body.appendChild(probe);
        const c = getComputedStyle(probe).color;
        probe.remove();
        return c;
      })(),
    };
  });
}

for (const width of [1280, 390]) {
  test.describe(`the header and footer at ${width}px`, () => {
    test.use({ viewport: { width, height: 800 } });

    test('on a dark device, both stand a visible step apart from the page, with edges', async ({ page }) => {
      await page.emulateMedia({ colorScheme: 'dark' });
      await gotoSettled(page, '/members');
      const c = await chrome(page);
      const why = JSON.stringify(c);
      expect(ratioOf(c.header, c.body), why).toBeGreaterThanOrEqual(1.3);
      expect(ratioOf(c.footer, c.body), why).toBeGreaterThanOrEqual(1.3);
      // Clearly darker than the brand purple, not the brand purple itself.
      expect(luminanceOf(c.header), why).toBeLessThan(luminanceOf(c.brand) / 2);
      // The header still reads as the team's: a brand-purple accent along its bottom.
      expect(c.headerEdge, why).toBe(c.brand);
      expect(ratioOf(c.headerText, c.header), why).toBeGreaterThanOrEqual(4.5);
      // The footer's top rule is 3:1 against the footer's own fill.
      expect(ratioOf(c.footerEdge, c.footer), why).toBeGreaterThanOrEqual(3);
    });

    test('on a light device, the header is the brand purple and the footer ink, as before', async ({ page }) => {
      await page.emulateMedia({ colorScheme: 'light' });
      await gotoSettled(page, '/members');
      const c = await chrome(page);
      expect(c.header, JSON.stringify(c)).toBe('rgb(149, 122, 204)');
      expect(c.footer, JSON.stringify(c)).toBe('rgb(22, 22, 22)');
      expect(c.headerText, JSON.stringify(c)).toBe('rgb(22, 22, 22)');
    });
  });
}
