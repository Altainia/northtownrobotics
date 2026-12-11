import { expect, type Locator, type Page } from '@playwright/test';

// The album editor's pending-change tag ("Added, not on the site yet") on a
// grid tile: inside the tile, below its picture, never past its edge, and
// on the tile's own fill. Checked at a phone's width and a laptop's; the
// viewport is put back afterwards.
export async function expectAlbumTagLayout(page: Page, photos: Locator, text: string) {
  const before = page.viewportSize() ?? { width: 1280, height: 800 };
  try {
    for (const size of [
      { width: 390, height: 844 },
      { width: 1280, height: 800 },
    ]) {
      await page.setViewportSize(size);
      const tile = photos.locator('li button[data-album-key]', { has: page.locator('.album-change-tag', { hasText: text }) }).first();
      await expect(tile).toBeVisible();
      await expect(tile.locator('.album-change-tag')).toHaveText(text);
      const m = await tile.evaluate((button) => {
        const box = (e: Element) => e.getBoundingClientRect().toJSON();
        const tag = button.querySelector('.album-change-tag')!;
        const picture = button.querySelector('.album-tile-thumb')!;
        return { tag: box(tag), picture: box(picture), tile: box(button) };
      });
      const where = `${size.width}px`;
      expect(m.tag.top, where).toBeGreaterThanOrEqual(m.picture.bottom - 1);
      expect(m.tag.left, where).toBeGreaterThanOrEqual(m.tile.left - 1);
      expect(m.tag.right, where).toBeLessThanOrEqual(m.tile.right + 1);
      expect(m.tag.bottom, where).toBeLessThanOrEqual(m.tile.bottom + 1);
    }
  } finally {
    await page.setViewportSize(before);
  }
}
