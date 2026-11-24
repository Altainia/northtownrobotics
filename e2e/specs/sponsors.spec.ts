import { test, expect, type Browser } from '@playwright/test';

import { gotoSettled } from '../wt-helpers';

// Sponsor logos sit on a fixed light plaque in BOTH themes, so a logo with a
// transparent background always looks the way its owner drew it — a dark
// wordmark on the dark page would otherwise all but vanish. The plaque's edge
// fades into the page rather than ending in a hard box, so it reads as part of
// the design and not as a pasted-on white rectangle.

interface Plaque {
  background: string;
  boxShadow: string;
  backgroundImage: string;
  mask: string;
  hasLogo: boolean;
}

type Theme = 'light' | 'dark' | 'auto-dark';

async function plaquesUnder(browser: Browser, theme: Theme): Promise<{ plaques: Plaque[]; logos: number; page: string }> {
  const context = await browser.newContext({ colorScheme: theme === 'light' ? 'light' : 'dark' });
  const page = await context.newPage();
  try {
    await gotoSettled(page, '/sponsors');
    if (theme === 'dark') {
      // The forced override, not only Auto following the device.
      await page.evaluate(() => document.documentElement.setAttribute('data-theme', 'dark'));
    }
    return await page.evaluate(() => ({
      page: getComputedStyle(document.body).backgroundColor,
      logos: document.querySelectorAll('.sponsor-card img').length,
      plaques: [...document.querySelectorAll('.sponsor-logo-plaque')].map((el) => {
        const s = getComputedStyle(el);
        return {
          background: s.backgroundColor,
          boxShadow: s.boxShadow,
          backgroundImage: s.backgroundImage,
          mask: s.maskImage || (s as unknown as Record<string, string>).webkitMaskImage || 'none',
          hasLogo: el.querySelector('img') !== null,
        };
      }),
    }));
  } finally {
    await context.close();
  }
}

// WCAG relative luminance of an rgb()/rgba() string.
function luminance(rgb: string): number {
  const [r, g, b] = (rgb.match(/[\d.]+/g) ?? []).slice(0, 3).map(Number).map((c) => {
    const s = c / 255;
    return s <= 0.03928 ? s / 12.92 : ((s + 0.055) / 1.055) ** 2.4;
  });
  return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

test.describe('sponsor logo plaques', () => {
  test('every logo has a plaque, and the plaque is the same light fill in light and dark', async ({ browser }) => {
    const light = await plaquesUnder(browser, 'light');
    expect(light.logos, 'the fixture must render sponsor logos at all').toBeGreaterThan(0);
    expect(light.plaques.length, JSON.stringify(light)).toBe(light.logos);
    expect(light.plaques.every((p) => p.hasLogo)).toBe(true);

    for (const theme of ['auto-dark', 'dark'] as const) {
      const dark = await plaquesUnder(browser, theme);
      // The page really did go dark, or "same as light" proves nothing.
      expect(luminance(dark.page), `${theme}: ${dark.page}`).toBeLessThan(0.05);
      expect(dark.plaques.length).toBe(light.plaques.length);
      dark.plaques.forEach((p, i) => {
        expect(p.background, `${theme} plaque ${i}`).toBe(light.plaques[i].background);
        // A light plaque: an opaque, near-white fill.
        expect(p.background, `${theme} plaque ${i}`).toMatch(/^rgb\(/);
        expect(luminance(p.background), `${theme} plaque ${i}: ${p.background}`).toBeGreaterThan(0.85);
      });
    }
  });

  test('the plaque edge is soft (a shadow, mask or gradient), not a hard border alone', async ({ browser }) => {
    for (const theme of ['light', 'dark'] as const) {
      const { plaques } = await plaquesUnder(browser, theme);
      expect(plaques.length).toBeGreaterThan(0);
      for (const p of plaques) {
        const soft =
          (p.boxShadow !== 'none' && p.boxShadow !== '') ||
          /gradient/.test(p.backgroundImage) ||
          (p.mask !== 'none' && p.mask !== '');
        expect(soft, `${theme}: ${JSON.stringify(p)}`).toBe(true);
      }
    }
  });
});
