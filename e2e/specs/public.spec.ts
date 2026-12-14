import { test, expect, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';
import { publishedRoutes } from '../routes';
import { GALLERY_PAGE, GALLERY_PAGE_TITLE, GALLERY_SECTIONS, GALLERY_UNNAMED, STAFF_WITH_PHOTO, STAFF_WITH_PORTRAIT } from '../global-setup';
import { publicAdminClaimLinkFile, publicAdminCredentials } from '../playwright.config';
import { CLAIM_LINK } from '../accounts';
import { claimAccount } from '../claim-flow';
import { clickSettled, gotoSettled, submitForm } from '../wt-helpers';
import { deleteRobotAt } from '../robot-editor';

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
      'main .button-primary',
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
        await deleteRobotAt(page, robotPath);
      }
    }
  });
});

// Galleries (widgets/gallery.hpp), on global-setup.ts's page of every display:
// Grid frames every photo alike and shows a far-off shape whole; Strip is a
// named region of photos at one height; Automatic is a strip above 6 photos
// on a wide screen and above 3 below 48rem; Previous and Next only with
// scripts; every photo offered at its 800 px copy too.
function gallery(page: Page, heading: string) {
  return page.locator('section.section-gallery').filter({ has: page.getByRole('heading', { name: heading }) });
}

async function layoutOf(page: Page, heading: string) {
  return gallery(page, heading)
    .locator('.gallery-items')
    .evaluate((list) => getComputedStyle(list).display);
}

test.describe('galleries at 1280px', () => {
  test.use({ viewport: { width: 1280, height: 900 } });

  // The partner's report of 2026-12-10: two photos sat at the left of an
  // empty row. A grid of few photos is centered in its section.
  test('a grid of few photos is centered', async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    const list = gallery(page, GALLERY_SECTIONS.three).locator('.gallery-items');
    expect(await layoutOf(page, GALLERY_SECTIONS.three)).toBe('grid');
    const { left, right } = await list.evaluate((ul) => {
      const box = ul.getBoundingClientRect();
      const items = [...ul.children].map((li) => li.getBoundingClientRect());
      return {
        left: Math.min(...items.map((r) => r.left)) - box.left,
        right: box.right - Math.max(...items.map((r) => r.right)),
      };
    });
    expect(left).toBeGreaterThan(16);
    expect(Math.abs(left - right)).toBeLessThanOrEqual(2);
  });

  test('a grid frames every photo alike, and shows a panorama and a tall screenshot whole', async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    const grid = gallery(page, GALLERY_SECTIONS.grid);
    expect(await layoutOf(page, GALLERY_SECTIONS.grid)).toBe('grid');
    const images = grid.locator('.gallery-photo img');
    await expect(images).toHaveCount(5);
    const boxes = await images.evaluateAll((all) =>
      all.map((img) => {
        const r = img.getBoundingClientRect();
        return { width: r.width, height: r.height, fit: getComputedStyle(img).objectFit, alt: img.getAttribute('alt') };
      }),
    );
    for (const b of boxes) {
      // One 4:3 frame for every shape.
      expect(Math.abs(b.width / b.height - 4 / 3)).toBeLessThan(0.02);
      expect(Math.abs(b.height - boxes[0].height)).toBeLessThanOrEqual(1);
    }
    const fit = Object.fromEntries(boxes.map((b) => [b.alt, b.fit]));
    expect(fit['A panorama of the arena from the stands']).toBe('contain');
    expect(fit['A tall phone screenshot of the pit schedule']).toBe('contain');
    expect(fit['The robot on the practice field']).toBe('cover');
    expect(fit['A driver at the controls']).toBe('cover');
    // A grid has no Previous or Next and no scrolling region.
    await expect(grid.getByRole('region')).toHaveCount(0);
    await expect(grid.locator('[data-gallery-step]')).toHaveCount(0);
  });

  test('a strip is a region named by its heading, every photo whole at one height', async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    const region = page.getByRole('region', { name: GALLERY_SECTIONS.strip });
    await expect(region).toBeVisible();
    await expect(region).toHaveAttribute('tabindex', '0');
    expect(await layoutOf(page, GALLERY_SECTIONS.strip)).toBe('flex');
    const shapes = await region.locator('.gallery-photo img').evaluateAll((all) =>
      all.map((img) => {
        const i = img as HTMLImageElement;
        // Layout size: a neighbour of the current photo is drawn at 90%.
        return { width: i.offsetWidth, height: i.offsetHeight, fit: getComputedStyle(i).objectFit };
      }),
    );
    expect(shapes).toHaveLength(5);
    for (const s of shapes) {
      // 20rem tall, shown whole.
      expect(Math.round(s.height)).toBe(320);
      expect(s.fit).toBe('contain');
    }
    // The tall screenshot's item is its own narrow shape, not a 4:3 box.
    expect(Math.round(shapes[0].width)).toBe(144);
    // It scrolls inside itself, never the page.
    expect(await region.evaluate((r) => r.scrollWidth > r.clientWidth)).toBe(true);
    expect(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth)).toBe(true);
  });

  test('Automatic is a grid up to 6 photos and a strip above', async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    expect(await layoutOf(page, GALLERY_SECTIONS.three)).toBe('grid');
    expect(await layoutOf(page, GALLERY_SECTIONS.five)).toBe('grid');
    expect(await layoutOf(page, GALLERY_SECTIONS.eight)).toBe('flex');
    await expect(gallery(page, GALLERY_SECTIONS.five).locator('.gallery-controls')).toBeHidden();
    await expect(gallery(page, GALLERY_SECTIONS.eight).getByRole('button', { name: /^Next photo in/ })).toBeVisible();
  });

  test('Automatic with 4 to 6 photos is no tab stop while its grid has nothing to scroll', async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
    const five = gallery(page, GALLERY_SECTIONS.five).locator('.gallery-track');
    await expect(five).not.toHaveAttribute('tabindex', /.*/);
    await expect(five).not.toHaveAttribute('role', /.*/);
    await expect(page.getByRole('region', { name: GALLERY_SECTIONS.five })).toHaveCount(0);
    // A strip that does scroll keeps its stop and its name.
    const eight = page.getByRole('region', { name: GALLERY_SECTIONS.eight });
    await expect(eight).toHaveAttribute('tabindex', '0');
    // Narrowed to a phone, the five become a strip that scrolls: a region
    // and a tab stop again, named as before.
    await page.setViewportSize({ width: 390, height: 844 });
    await expect(page.getByRole('region', { name: GALLERY_SECTIONS.five })).toHaveAttribute('tabindex', '0');
  });

  test('a focused strip scrolls with the arrow keys', async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    const region = page.getByRole('region', { name: GALLERY_SECTIONS.strip });
    await region.focus();
    await expect(region).toBeFocused();
    expect(await region.evaluate((r) => r.scrollLeft)).toBe(0);
    await page.keyboard.press('ArrowRight');
    await expect.poll(() => region.evaluate((r) => r.scrollLeft)).toBeGreaterThan(0);
  });

  test('two strips with their headings cleared are named apart', async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    for (const name of GALLERY_UNNAMED) {
      const region = page.getByRole('region', { name, exact: true });
      await expect(region).toHaveCount(1);
      await expect(region).toHaveAttribute('tabindex', '0');
    }
    // Previous and Next say the same words the region is named by.
    await expect(page.getByRole('button', { name: 'Next photo in Photos 2', exact: true })).toHaveCount(1);
    // The hidden words are only the regions' names, never read on their own.
    await expect(page.locator('main span.visually-hidden[aria-hidden="true"]', { hasText: /^Photos( 2)?$/ })).toHaveCount(2);
  });

  test("a panorama in a strip is held to two and a half times the strip's height", async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    const region = page.getByRole('region', { name: GALLERY_SECTIONS.strip });
    const panorama = region.locator('li', { has: page.locator('img[alt="A panorama of the arena from the stands"]') });
    // 20rem tall, so at most 50rem (800 px) wide: not the strip's whole width.
    expect(await panorama.evaluate((li) => (li as HTMLElement).offsetWidth)).toBe(800);
  });

  test('Next and Previous move a strip by one photo, and nothing moves by itself', async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    const strip = gallery(page, GALLERY_SECTIONS.strip);
    const region = page.getByRole('region', { name: GALLERY_SECTIONS.strip });
    const previous = strip.getByRole('button', { name: `Previous photo in ${GALLERY_SECTIONS.strip}` });
    const next = strip.getByRole('button', { name: `Next photo in ${GALLERY_SECTIONS.strip}` });
    await expect(previous).toHaveAttribute('aria-disabled', 'true');

    // Never on its own.
    const before = await region.evaluate((r) => r.scrollLeft);
    await page.waitForTimeout(1500);
    expect(await region.evaluate((r) => r.scrollLeft)).toBe(before);

    // The first photo is the current one and sits in the middle of the track.
    const current = region.locator('li.is-current');
    await expect(current).toHaveCount(1);
    const centred = (index: number) =>
      region.evaluate((r, i) => {
        const li = r.querySelectorAll('.gallery-items > li')[i];
        const a = li.getBoundingClientRect();
        const b = r.getBoundingClientRect();
        return { off: Math.abs(a.left + a.width / 2 - (b.left + b.width / 2)), current: li.classList.contains('is-current') };
      }, index);
    await expect.poll(async () => (await centred(0)).off).toBeLessThan(2);
    expect((await centred(0)).current).toBe(true);

    await next.click();
    await expect.poll(async () => (await centred(1)).off).toBeLessThan(2);
    await expect.poll(async () => (await centred(1)).current).toBe(true);
    expect((await centred(0)).current).toBe(false);
    await expect(previous).not.toHaveAttribute('aria-disabled', 'true');
    await previous.click();
    await expect.poll(async () => (await centred(0)).off).toBeLessThan(2);
    await expect(previous).toHaveAttribute('aria-disabled', 'true');
  });

  // The partner's report of 2026-12-13: the strip's last photo never reached
  // the middle, so it was never current and stayed dimmed.
  test("a strip's last photo reaches the middle and is the current one", async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    const strip = gallery(page, GALLERY_SECTIONS.strip);
    const region = page.getByRole('region', { name: GALLERY_SECTIONS.strip });
    const next = strip.getByRole('button', { name: `Next photo in ${GALLERY_SECTIONS.strip}` });
    const count = await region.locator('.gallery-items > li').count();
    const last = () =>
      region.evaluate((r) => {
        const items = r.querySelectorAll('.gallery-items > li');
        const li = items[items.length - 1] as HTMLElement;
        const a = li.getBoundingClientRect();
        const b = r.getBoundingClientRect();
        return { off: Math.abs(a.left + a.width / 2 - (b.left + b.width / 2)), current: li.classList.contains('is-current') };
      });
    // Each press waits for its photo to settle in the middle: a press while
    // the strip is still scrolling would aim at the photo it is moving to.
    const offOf = (index: number) =>
      region.evaluate((r, i) => {
        const a = r.querySelectorAll('.gallery-items > li')[i].getBoundingClientRect();
        const b = r.getBoundingClientRect();
        return Math.abs(a.left + a.width / 2 - (b.left + b.width / 2));
      }, index);
    for (let i = 1; i < count && (await next.getAttribute('aria-disabled')) !== 'true'; i++) {
      await next.click();
      await expect.poll(() => offOf(i)).toBeLessThan(2);
    }
    await expect.poll(async () => (await last()).off).toBeLessThan(2);
    await expect.poll(async () => (await last()).current).toBe(true);
    await expect(region.locator('li.is-current')).toHaveCount(1);
    await expect(next).toHaveAttribute('aria-disabled', 'true');
  });

  // The first photo used to start at the left and jump to the middle once the
  // script measured the strip: a Strip is centred from its first frame.
  test("a strip's first photo does not move after the page loads", async ({ page }) => {
    await page.addInitScript(() => {
      const w = window as unknown as { ntrFirstBoxes?: number[] };
      document.addEventListener('DOMContentLoaded', () => {
        w.ntrFirstBoxes = [...document.querySelectorAll('.gallery[data-display="strip"] .gallery-track')].map((t) => {
          const li = t.querySelector('.gallery-items > li')!;
          return li.getBoundingClientRect().left - t.getBoundingClientRect().left;
        });
      });
    });
    await page.goto(GALLERY_PAGE);
    const first = await page.evaluate(() => (window as unknown as { ntrFirstBoxes?: number[] }).ntrFirstBoxes);
    expect(first && first.length).toBeGreaterThan(0);
    await page.waitForTimeout(500);
    const later = await page.evaluate(() =>
      [...document.querySelectorAll('.gallery[data-display="strip"] .gallery-track')].map((t) => {
        const li = t.querySelector('.gallery-items > li')!;
        return li.getBoundingClientRect().left - t.getBoundingClientRect().left;
      }),
    );
    expect(later).toHaveLength(first!.length);
    for (let i = 0; i < later.length; i++) {
      expect(Math.abs(later[i] - first![i])).toBeLessThanOrEqual(1);
    }
  });

  test('every photo offers its 800 px copy and the original, and the copy is served', async ({ page, request }) => {
    await gotoSettled(page, GALLERY_PAGE);
    const sets = await page.locator('.gallery-photo img').evaluateAll((all) =>
      all.map((img) => ({ srcset: img.getAttribute('srcset'), sizes: img.getAttribute('sizes'), src: img.getAttribute('src') })),
    );
    expect(sets.length).toBeGreaterThan(0);
    for (const { srcset, sizes, src } of sets) {
      expect(srcset).toMatch(/\.800\.png 800w|\.800\.png \d+w/);
      expect(srcset).toContain(`${src} `);
      expect(sizes).toContain('(min-width: 48rem)');
    }
    const copy = sets[0].srcset!.split(' ')[0];
    const response = await request.get(copy);
    expect(response.status()).toBe(200);
    expect(response.headers()['content-type']).toContain('image/png');
  });
});

test.describe('galleries at 390px', () => {
  test.use({ viewport: { width: 390, height: 844 } });

  test('Automatic is a strip above 3 photos on a phone, and a grid at 3', async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    expect(await layoutOf(page, GALLERY_SECTIONS.three)).toBe('grid');
    expect(await layoutOf(page, GALLERY_SECTIONS.five)).toBe('flex');
    expect(await layoutOf(page, GALLERY_SECTIONS.eight)).toBe('flex');
    const region = page.getByRole('region', { name: GALLERY_SECTIONS.five });
    await expect(region).toBeVisible();
    await expect(region).toHaveAttribute('tabindex', '0');
    // 16rem tall on a phone.
    const height = await region.locator('.gallery-photo img').first().evaluate((i) => i.getBoundingClientRect().height);
    expect(Math.round(height)).toBe(256);
    expect(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth)).toBe(true);
  });

  test("a strip's Next arrow, focused, keeps its tooltip on screen and the page from scrolling sideways", async ({ page }) => {
    await gotoSettled(page, GALLERY_PAGE);
    const next = page.getByRole('button', { name: `Next photo in ${GALLERY_SECTIONS.five}` });
    await next.scrollIntoViewIfNeeded();
    await next.focus();
    await page.keyboard.press('Shift+Tab');
    await page.keyboard.press('Tab');
    await expect(next).toBeFocused();
    const tip = next.locator('.icon-tooltip');
    await expect(tip).toBeVisible();
    const box = (await tip.boundingBox())!;
    expect(box.x).toBeGreaterThanOrEqual(0);
    expect(box.x + box.width).toBeLessThanOrEqual(390);
    expect(await page.evaluate(() => document.scrollingElement!.scrollWidth <= document.scrollingElement!.clientWidth)).toBe(true);
  });
});

test.describe('galleries without JavaScript', () => {
  test.use({ javaScriptEnabled: false, viewport: { width: 1280, height: 900 } });

  test('a strip has no Previous or Next, and still scrolls', async ({ page }) => {
    await page.goto(GALLERY_PAGE);
    await expect(page.getByRole('heading', { level: 1, name: GALLERY_PAGE_TITLE })).toBeVisible();
    await expect(page.locator('[data-gallery-step]')).toHaveCount(0);
    await expect(page.locator('.gallery-items > li.is-current')).toHaveCount(0);
    await expect(page.getByRole('region', { name: GALLERY_SECTIONS.strip })).toBeVisible();
    // Without scripts nothing measures: Automatic's five keep their region
    // and tab stop on a wide screen too.
    await expect(page.getByRole('region', { name: GALLERY_SECTIONS.five })).toHaveAttribute('tabindex', '0');
  });
});
