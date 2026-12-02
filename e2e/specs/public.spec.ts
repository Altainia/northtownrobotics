import { test, expect, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';
import { publishedRoutes } from '../routes';
import { STAFF_WITH_PHOTO, STAFF_WITH_PORTRAIT } from '../global-setup';
import { publicAdminClaimLinkFile, publicAdminCredentials } from '../playwright.config';
import { CLAIM_LINK } from '../accounts';
import { claimAccount } from '../claim-flow';
import { clickSettled, gotoSettled, submitForm } from '../wt-helpers';

// The public pages' layout (spec 2026-11-27-layout-overhaul, section 8): one
// centered column, a section with body text and one image side by side on a
// wide screen, even coach cards, and "Our robots" as a compact list of links.

async function box(page: Page, selector: string) {
  const b = await page.locator(selector).first().boundingBox();
  expect(b, `${selector} has a box`).not.toBeNull();
  return b!;
}

test.describe('at 1280px', () => {
  test.use({ viewport: { width: 1280, height: 900 } });

  test("the page title's left edge is the first section's", async ({ page }) => {
    await page.goto('/frc');
    const title = await box(page, 'main h1.page-title');
    const section = await box(page, 'main .content-page > section');
    expect(Math.abs(title.x - section.x)).toBeLessThanOrEqual(1);
    expect(Math.abs(title.width - section.width)).toBeLessThanOrEqual(1);
    // Centered, not at the screen's edge.
    expect(title.x).toBeGreaterThan(16);
    expect(Math.abs(title.x - (1280 - (title.x + title.width)))).toBeLessThanOrEqual(1);
  });

  test('a text section is centered at the reading width', async ({ page }) => {
    await gotoSettled(page, '/');
    const section = page.locator('section.section-text').filter({ has: page.getByRole('heading', { name: 'Welcome' }) });
    await expect(section).not.toHaveClass(/section-split/);
    const outer = (await section.boundingBox())!;
    const prose = (await section.locator('.prose').boundingBox())!;
    const heading = (await section.locator('h2').boundingBox())!;
    // About 62 characters: well under the 1120px container.
    expect(prose.width).toBeLessThan(700);
    expect(prose.width).toBeGreaterThan(400);
    const leftGap = prose.x - outer.x;
    const rightGap = outer.x + outer.width - (prose.x + prose.width);
    expect(Math.abs(leftGap - rightGap)).toBeLessThanOrEqual(1);
    // The heading is in the same column.
    expect(Math.abs(heading.x - prose.x)).toBeLessThanOrEqual(1);
  });

  test('a section with body text and one image is side by side', async ({ page }) => {
    await page.goto('/frc');
    const section = page.locator('section.section-split').first();
    await expect(section.getByRole('heading', { level: 2 })).toHaveText('Sting-R Team 5098');
    const words = (await section.locator('.section-split-text').boundingBox())!;
    const picture = (await section.locator('.section-split-media').boundingBox())!;
    // The image to the right of the text, sharing its rows; text about 7/12.
    expect(picture.x).toBeGreaterThanOrEqual(words.x + words.width);
    expect(picture.y).toBeLessThan(words.y + words.height);
    expect(words.width / (words.width + picture.width)).toBeCloseTo(7 / 12, 1);
  });

  test('every coach photo fills the same 4:5 frame, cropped from the top', async ({ page }) => {
    await page.goto('/frc');
    const square = page.locator('.staff-card').filter({ has: page.getByRole('heading', { name: STAFF_WITH_PHOTO }) });
    const portrait = page.locator('.staff-card').filter({ has: page.getByRole('heading', { name: STAFF_WITH_PORTRAIT }) });
    const a = await square.locator('img').evaluate((el) => el.getBoundingClientRect().toJSON());
    const b = await portrait.locator('img').evaluate((el) => el.getBoundingClientRect().toJSON());
    expect(a.height).toBeGreaterThan(100);
    expect(Math.abs(a.height - b.height)).toBeLessThanOrEqual(0.5);
    expect(Math.abs(a.width - b.width)).toBeLessThanOrEqual(0.5);
    expect(a.height / a.width).toBeCloseTo(5 / 4, 2);
    for (const card of [square, portrait]) {
      const style = await card.locator('img').evaluate((el) => {
        const cs = getComputedStyle(el);
        return { fit: cs.objectFit, position: cs.objectPosition };
      });
      expect(style.fit).toBe('cover');
      expect(style.position).toMatch(/^50% 0(%|px)$/);
    }

    // Every card's frame, a photo or not, is the same height, so the names
    // of a row line up.
    const heights = await page
      .locator('.staff-card .staff-photo')
      .evaluateAll((els) => els.map((el) => el.getBoundingClientRect().height));
    expect(heights.length).toBeGreaterThan(2);
    for (const h of heights) expect(Math.abs(h - a.height)).toBeLessThanOrEqual(0.5);
  });

  test('coach cards are centered, with the name and role centered and a visible Email link', async ({ page }) => {
    await page.goto('/frc');
    const grid = (await page.locator('.staff-grid').boundingBox())!;
    const cards = await page.locator('.staff-card').evaluateAll((els) => els.map((el) => el.getBoundingClientRect().toJSON()));
    const left = Math.min(...cards.map((c) => c.x));
    const right = Math.max(...cards.map((c) => c.x + c.width));
    expect(Math.abs(left - grid.x - (grid.x + grid.width - right))).toBeLessThanOrEqual(1);
    for (const c of cards) {
      expect(c.width).toBeGreaterThanOrEqual(199);
      expect(c.width).toBeLessThanOrEqual(241);
    }

    const card = page.locator('.staff-card').filter({ has: page.getByRole('heading', { name: STAFF_WITH_PHOTO }) });
    for (const part of [card.locator('h3'), card.locator('.staff-role')]) {
      expect(await part.evaluate((el) => getComputedStyle(el).textAlign)).toBe('center');
      const p = (await part.boundingBox())!;
      const c = (await card.boundingBox())!;
      // The text itself is centered, not only its box.
      const text = await part.evaluate((el) => {
        const range = document.createRange();
        range.selectNodeContents(el);
        return range.getBoundingClientRect().toJSON();
      });
      expect(Math.abs(text.x - c.x - (c.x + c.width - (text.x + text.width)))).toBeLessThanOrEqual(1.5);
      expect(p.width).toBeLessThanOrEqual(c.width);
    }

    const email = card.getByRole('link', { name: `Email ${STAFF_WITH_PHOTO}`, exact: true });
    await expect(email).toBeVisible();
    await expect(email).toHaveAttribute('href', 'mailto:assistant@example.invalid');
    // The words are seen, not only announced.
    await expect(email).toHaveText(`Email ${STAFF_WITH_PHOTO}`);
    await expect(email.locator('svg')).toBeVisible();
  });

  test('"Our robots" is a compact list of links, each a name and a year', async ({ page }) => {
    await page.goto('/frc');
    const section = page.locator('section.section-links').filter({ has: page.getByRole('heading', { name: 'Our Robots' }) });
    await expect(section).toHaveCount(1);
    const links = section.getByRole('listitem').getByRole('link');
    expect(await links.count()).toBeGreaterThan(3);
    for (const link of await links.all()) {
      await expect(link).toHaveText(/^.+ \(\d{4}\)$/);
      await expect(link).toHaveAttribute('href', /^\/robots\//);
      const b = (await link.boundingBox())!;
      // A row, not a tall card.
      expect(b.height).toBeLessThan(64);
    }
    // Still one robot's own page per link.
    const first = links.first();
    const href = await first.getAttribute('href');
    await first.click();
    await expect(page).toHaveURL(new RegExp(`${href}$`));
  });
});

test.describe('at 390px', () => {
  test.use({ viewport: { width: 390, height: 844 } });

  test('a section with body text and one image stacks, text first', async ({ page }) => {
    await page.goto('/frc');
    const section = page.locator('section.section-split').first();
    const words = (await section.locator('.section-split-text').boundingBox())!;
    const picture = (await section.locator('.section-split-media').boundingBox())!;
    expect(picture.y).toBeGreaterThanOrEqual(words.y + words.height);
  });

  for (const route of publishedRoutes) {
    test(`${route.path}: the title is off the screen's edge and nothing scrolls sideways`, async ({ page }) => {
      await page.goto(route.path);
      const text = await page.locator('main h1').evaluate((el) => {
        const range = document.createRange();
        range.selectNodeContents(el);
        return range.getBoundingClientRect().toJSON();
      });
      expect(text.x).toBeGreaterThanOrEqual(16);
      expect(text.x + text.width).toBeLessThanOrEqual(390 - 16);
      const width = await page.evaluate(() => document.documentElement.scrollWidth);
      expect(width).toBeLessThanOrEqual(390);
    });
  }
});

test.describe('at 1000px', () => {
  // Below 64rem (1024px): stacked.
  test.use({ viewport: { width: 1000, height: 900 } });

  test('a section with body text and one image is stacked below 64rem', async ({ page }) => {
    await page.goto('/frc');
    const section = page.locator('section.section-split').first();
    const words = (await section.locator('.section-split-text').boundingBox())!;
    const picture = (await section.locator('.section-split-media').boundingBox())!;
    expect(picture.y).toBeGreaterThanOrEqual(words.y + words.height);
  });
});

// Live or Not on site (drafts Part B): a robot created in the admin starts Not
// on site, so its public page is the ordinary 404 until it is published.
//
// Serial, retries 0: the first test spends this file's own single-use claim
// link, and a retry of the group would find it spent.
test.describe('a new robot', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('the public admin claims the account', async ({ page }) => {
    const claim = readFileSync(publicAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, publicAdminCredentials.password, { spentAfterPendingIsClaimed: true });
  });

  test("a newly created robot's page is the ordinary 404", async ({ page, browser }) => {
    await gotoSettled(page, '/members');
    await submitForm(
      page,
      [
        ['#signin-username', publicAdminCredentials.username],
        ['#signin-password', publicAdminCredentials.password],
      ],
      '.button-primary',
    );
    await expect(page.locator('.account-panel')).toBeVisible();

    let robotPath = '';
    try {
      await gotoSettled(page, '/admin/robots');
      await clickSettled(page, '#new-robot');
      await page.waitForURL(/\/admin\/robots\/\d+/);
      robotPath = new URL(page.url()).pathname;
      await gotoSettled(page, robotPath);
      const slug = await page.locator('#robot-slug').inputValue();
      expect(slug).toMatch(/^new-robot(-\d+)?$/);

      // A visitor: no session, so nothing an administrator may preview.
      const visitor = await browser.newContext();
      try {
        const visit = await visitor.newPage();
        const response = await gotoSettled(visit, `/robots/${slug}`);
        expect(response?.status()).toBe(404);
        await expect(visit.locator('main h1')).toContainText('Page not found');
        await expect(visit.locator('main')).not.toContainText('Untitled robot');
      } finally {
        await visitor.close();
      }
    } finally {
      if (robotPath) {
        await gotoSettled(page, robotPath);
        await clickSettled(page, '#delete-robot');
        await page.waitForURL(/\/admin\/robots(\?|$)/);
      }
    }
  });
});
