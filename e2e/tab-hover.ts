import { expect, type Page } from '@playwright/test';

// The sub-nav tabs bold on :hover (and on .is-active), and bold text is wider.
// Without the reserved width (_admin.scss / _tasks.scss's hidden ::after
// copying data-label), hovering one tab pushed every tab after it along the
// bar — and, at a wrap point, could push a tab onto the next row under the
// pointer.
//
// So: every tab's box, measured at rest, must be exactly the same while each
// tab in turn is hovered. Every tab, not only the neighbours — a tab that
// grows moves everything after it, and the active tab (already bold) is
// checked to be unaffected too.
export async function expectTabsKeepTheirBoxesOnHover(page: Page, navSelector: string) {
  const links = page.locator(`${navSelector} a`);
  const count = await links.count();
  // A nav with one link would pass trivially.
  expect(count).toBeGreaterThan(1);

  // Park the pointer away from the bar, so the "at rest" boxes are at rest.
  await page.mouse.move(0, 0);
  const boxes = async () => {
    const out = [];
    for (let i = 0; i < count; i += 1) {
      const box = await links.nth(i).boundingBox();
      expect(box, `tab ${i} has a box`).not.toBeNull();
      out.push(box!);
    }
    return out;
  };
  const atRest = await boxes();

  for (let hovered = 0; hovered < count; hovered += 1) {
    await links.nth(hovered).hover();
    // Hover really applied: the hovered tab is bold. Otherwise a hover that
    // never landed would pass as "nothing moved".
    await expect(links.nth(hovered)).toHaveCSS('font-weight', '700');
    const now = await boxes();
    for (let i = 0; i < count; i += 1) {
      const label = `tab ${i} while hovering tab ${hovered}`;
      expect(now[i].x, label).toBeCloseTo(atRest[i].x, 1);
      expect(now[i].y, label).toBeCloseTo(atRest[i].y, 1);
      expect(now[i].width, label).toBeCloseTo(atRest[i].width, 1);
      expect(now[i].height, label).toBeCloseTo(atRest[i].height, 1);
    }
  }
  await page.mouse.move(0, 0);
}
