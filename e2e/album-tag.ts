import { expect, type Locator, type Page } from '@playwright/test';

// The album editor's pending-change tag ("Added, not on the site yet" /
// "Removed, still on the site"): a tag after the photo's key that never wraps,
// with Remove at the row's end (on a line of its own below 48rem), and, at a
// phone's width, dropping whole under a key too long to share its line.
// Checked at a phone's width and a laptop's; the viewport is put back
// afterwards.
export async function expectAlbumTagLayout(page: Page, photos: Locator, text: string, removable: boolean) {
  const before = page.viewportSize() ?? { width: 1280, height: 800 };
  try {
    for (const size of [
      { width: 390, height: 844 },
      { width: 1280, height: 800 },
    ]) {
      await page.setViewportSize(size);
      const row = photos.locator('li.worklist-row', { has: page.locator('.album-change-tag', { hasText: text }) }).first();
      await expect(row).toBeVisible();
      const tag = row.locator('.album-change-tag');
      await expect(tag).toHaveText(text);
      const m = await row.evaluate((li) => {
        const box = (e: Element) => e.getBoundingClientRect();
        const tagEl = li.querySelector('.album-change-tag')!;
        const keyEl = li.querySelector('.worklist-key')!;
        const rem = li.querySelector('button[id*="-album-remove-"]');
        const lh = parseFloat(getComputedStyle(tagEl).lineHeight);
        return {
          tag: box(tagEl).toJSON(),
          key: box(keyEl).toJSON(),
          row: box(li).toJSON(),
          lineHeight: lh,
          lines: tagEl.getClientRects().length,
          wrap: getComputedStyle(tagEl).whiteSpace,
          remove: rem ? box(rem).toJSON() : null,
          removeText: rem ? Array.from(rem.childNodes).filter((n) => !(n instanceof Element && n.classList.contains('visually-hidden'))).map((n) => n.textContent).join('').trim() : null,
          removeName: rem ? rem.getAttribute('aria-label') : null,
        };
      });
      const where = `${size.width}px`;
      expect(m.wrap, where).toBe('nowrap');
      expect(m.lines, where).toBe(1);
      expect(m.tag.height, where).toBeLessThan(m.lineHeight * 1.6);
      // After the key: beside it on its line, or under it, never above it.
      expect(m.tag.top >= m.key.top - 1, where).toBe(true);
      if (m.tag.top < m.key.bottom - 1) expect(m.tag.left, where).toBeGreaterThanOrEqual(m.key.right - 1);
      expect(m.tag.right, where).toBeLessThanOrEqual(m.row.right + 1);
      if (size.width < 768) {
        // Under a key long enough to fill the line beside it, the tag drops
        // under the key whole: one line, starting the next line, inside the
        // row. The key's text is lengthened in place, measured and put back.
        const long = await row.evaluate((li) => {
          const box = (e: Element) => e.getBoundingClientRect();
          const keyEl = li.querySelector('.worklist-key')!;
          const tagEl = li.querySelector('.album-change-tag')!;
          const was = keyEl.textContent;
          keyEl.textContent = 'e2e-long-key.2026-12-09-12';
          try {
            return {
              tag: box(tagEl).toJSON(),
              key: box(keyEl).toJSON(),
              row: box(li).toJSON(),
              lines: tagEl.getClientRects().length,
            };
          } finally {
            keyEl.textContent = was;
          }
        });
        expect(long.lines, `${where}, a long key`).toBe(1);
        expect(long.tag.top, `${where}, a long key`).toBeGreaterThanOrEqual(long.key.bottom - 1);
        expect(Math.abs(long.tag.left - long.key.left), `${where}, a long key`).toBeLessThan(2);
        expect(long.tag.right, `${where}, a long key`).toBeLessThanOrEqual(long.row.right + 1);
        expect(long.key.right, `${where}, a long key`).toBeLessThanOrEqual(long.row.right + 1);
      }
      if (removable) {
        expect(m.remove, where).not.toBeNull();
        expect(m.removeText, where).toBe('Remove');
        expect(m.removeName, where).toMatch(/^Remove .+ from this album$/);
        if (size.width < 768) {
          expect(m.remove!.top, where).toBeGreaterThanOrEqual(m.tag.bottom - 1);
        } else {
          expect(m.remove!.right, where).toBeGreaterThan(m.row.right - 4);
          expect(m.remove!.top, where).toBeLessThan(m.tag.bottom);
        }
      }
    }
  } finally {
    await page.setViewportSize(before);
  }
}
