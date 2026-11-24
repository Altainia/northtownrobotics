import { test, expect } from '@playwright/test';

import { gotoSettled } from '../wt-helpers';

// Links that leave the site open in a new tab and say so (src/links.hpp decides,
// src/widgets/external_links.hpp marks). Task 2 of "quick fixes" switched every
// Markdown and sponsor link over to the helpers; these pin the three renderers
// that matter to a visitor, and the one link that must NOT be marked.

test.describe('links to other sites', () => {
  test('a Markdown link on /resources opens in a new tab and says so', async ({ page }) => {
    await gotoSettled(page, '/resources');
    const link = page.locator('a[href="https://www.firstinspires.org/"]').first();
    await expect(link).toHaveAttribute('target', '_blank');
    await expect(link).toHaveAttribute('rel', 'noopener noreferrer');
    await expect(link).toHaveAccessibleName(/opens in a new tab/);
  });

  test('every external sponsor link is marked the same way', async ({ page }) => {
    await gotoSettled(page, '/sponsors');
    const links = page.locator('a.sponsor-name[href^="http"]');
    expect(await links.count()).toBeGreaterThan(0);
    for (const link of await links.all()) {
      await expect(link).toHaveClass(/external-link/);
      await expect(link).toHaveAttribute('target', '_blank');
      await expect(link).toHaveAttribute('rel', 'noopener noreferrer');
      await expect(link).toHaveAccessibleName(/opens in a new tab/);
    }
  });

  test('the Wikipedia link on a robot page is marked', async ({ page }) => {
    await gotoSettled(page, '/robots/ritter-critter-2022');
    const link = page.locator('a[href="https://en.wikipedia.org/wiki/Rapid_React"]');
    await expect(link).toHaveAttribute('target', '_blank');
    await expect(link).toHaveAttribute('rel', 'noopener noreferrer');
    await expect(link).toHaveAccessibleName(/opens in a new tab/);
  });

  test('a link within the site is left alone', async ({ page }) => {
    await gotoSettled(page, '/');
    const link = page.getByRole('link', { name: 'Join the Team' }).first();
    await expect(link).toHaveAttribute('href', /\/frc$/);
    await expect(link).toBeVisible();
    await expect(link).not.toHaveAttribute('target', /.*/);
    await expect(link).not.toHaveAttribute('rel', /.*/);
    await expect(link).not.toHaveAccessibleName(/opens in a new tab/);
    await expect(link.locator('svg')).toHaveCount(0);
  });

  test('at 320px every focused external link\'s tooltip is visible and inside the viewport', async ({ page }) => {
    await page.setViewportSize({ width: 320, height: 640 });
    // /resources: three links alone in cards. The robot page: links inside running prose,
    // wherever the line happens to break.
    for (const route of ['/resources', '/sponsors', '/robots/ritter-critter-2022', '/robots/win-nguyen-2023']) {
      await gotoSettled(page, route);
      const links = page.locator('a.external-link');
      expect(await links.count(), route).toBeGreaterThan(0);
      for (const link of await links.all()) {
        await link.focus();
        await page.keyboard.press('Shift+Tab');
        await page.keyboard.press('Tab');
        await expect(link).toBeFocused();

        const tooltip = link.locator('.icon-tooltip');
        await expect(tooltip).toBeVisible();
        const tip = await tooltip.boundingBox();
        expect(tip, route).not.toBeNull();
        // Below the link's own last line, not over its words.
        const box = (await link.boundingBox())!;
        expect(tip!.y, `${route}: tooltip covers the link`).toBeGreaterThanOrEqual(box.y + 10);
        expect(tip!.x, `${route}: ${await link.getAttribute('href')} runs off the left`).toBeGreaterThanOrEqual(0);
        expect(tip!.x + tip!.width, `${route}: ${await link.getAttribute('href')} runs off the right`).toBeLessThanOrEqual(320);
      }
    }
  });

  // A sponsor name sits on a line of its own (display:block, from setInline(false)), and a
  // block fills its card: the clickable area ran on into the whitespace to the right of
  // the name, and the tooltip centred under that whole width, far from the words.
  test('a sponsor link is only as wide as its name, and its tooltip sits under the name', async ({ page }) => {
    await page.setViewportSize({ width: 1280, height: 900 });
    await gotoSettled(page, '/sponsors');
    const links = page.locator('a.sponsor-name.external-link');
    expect(await links.count()).toBeGreaterThan(0);
    for (const link of await links.all()) {
      const box = (await link.boundingBox())!;
      const icon = (await link.locator('svg').boundingBox())!;
      const href = await link.getAttribute('href');
      // The icon is the last thing drawn in the link; nothing clickable lies past it.
      expect(box.x + box.width, `${href}: link ${JSON.stringify(box)} runs past its icon ${JSON.stringify(icon)}`)
        .toBeLessThanOrEqual(icon.x + icon.width + 1);
      await link.scrollIntoViewIfNeeded();
      await link.hover();
      const tip = (await link.locator('.icon-tooltip').boundingBox())!;
      const centre = tip.x + tip.width / 2;
      expect(centre, `${href}: tooltip centre ${centre} is not under the name`).toBeGreaterThanOrEqual(box.x);
      expect(centre, `${href}: tooltip centre ${centre} is not under the name`).toBeLessThanOrEqual(box.x + box.width);
    }
  });

  // Above the 48rem breakpoint the tooltip anchors to the link, not its paragraph:
  // centred on a 672px paragraph, the "Learn More" tooltip on / landed 260px to the
  // right of the link it described. Swept at the breakpoint's edge and two desktops.
  for (const width of [769, 1024, 1280]) {
    test(`at ${width}px every hovered external link's tooltip sits just under that link`, async ({ page }) => {
      await page.setViewportSize({ width, height: 900 });
      for (const route of ['/', '/resources', '/sponsors', '/robots/ritter-critter-2022', '/robots/win-nguyen-2023']) {
        await gotoSettled(page, route);
        const links = page.locator('a.external-link');
        expect(await links.count(), route).toBeGreaterThan(0);
        for (const link of await links.all()) {
          await link.scrollIntoViewIfNeeded();
          await link.hover();
          const tooltip = link.locator('.icon-tooltip');
          await expect(tooltip).toBeVisible();
          const tip = (await tooltip.boundingBox())!;
          const box = (await link.boundingBox())!;
          const href = await link.getAttribute('href');
          const where = `${route} ${href}: link ${JSON.stringify(box)}, tooltip ${JSON.stringify(tip)}`;
          expect(tip.y, `${where} covers the link`).toBeGreaterThanOrEqual(box.y + box.height);
          expect(tip.y, `${where} is far below the link`).toBeLessThanOrEqual(box.y + box.height + 16);
          expect(tip.x, `${where} starts right of the link`).toBeLessThan(box.x + box.width);
          expect(tip.x + tip.width, `${where} ends left of the link`).toBeGreaterThan(box.x);
          expect(tip.x, `${where} runs off the left`).toBeGreaterThanOrEqual(0);
          expect(tip.x + tip.width, `${where} runs off the right`).toBeLessThanOrEqual(width);
        }
      }
    });
  }

  test('at 320px a bold external link\'s tooltip still anchors to the paragraph, not the <strong>', async ({ page }) => {
    // Markdown `**[x](https://x.org)**` renders <strong><a class="external-link">, so the
    // link's direct parent is inline. An unscoped `:has(> .external-link)` rule would make
    // that <strong> the containing block. The seeded copy has no bold link, so the page is
    // reshaped the same way the renderer would have shaped it.
    await page.setViewportSize({ width: 320, height: 640 });
    await gotoSettled(page, '/robots/win-nguyen-2023');
    const count = await page.locator('a.external-link').count();
    expect(count).toBeGreaterThan(0);
    await page.evaluate(() => {
      for (const a of Array.from(document.querySelectorAll('a.external-link'))) {
        const strong = document.createElement('strong');
        a.replaceWith(strong);
        strong.appendChild(a);
      }
    });
    for (let i = 0; i < count; i++) {
      const link = page.locator('strong > a.external-link').nth(i);
      await link.focus();
      await expect(link).toBeFocused();
      const tooltip = link.locator('.icon-tooltip');
      await expect(tooltip).toBeVisible();
      const tip = (await tooltip.boundingBox())!;
      const href = await link.getAttribute('href');
      expect(tip.x, `${href} runs off the left`).toBeGreaterThanOrEqual(0);
      expect(tip.x + tip.width, `${href} runs off the right`).toBeLessThanOrEqual(320);
    }
  });
});
