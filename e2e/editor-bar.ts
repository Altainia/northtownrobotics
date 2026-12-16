import { expect, type Page } from '@playwright/test';

// The drafted editors' sticky bar (#editor-bar, _editor_bar.scss) sits over
// the bottom of the viewport. Each element named here is on screen as the
// page stands (no scrolling by the test), and wholly above the bar's top.
export async function expectClearOfEditorBar(page: Page, selectors: string[]) {
  for (const selector of selectors) {
    const box = await page.locator(selector).evaluate((el) => {
      const r = el.getBoundingClientRect();
      const bar = document.getElementById('editor-bar');
      return {
        top: r.top,
        bottom: r.bottom,
        barTop: bar ? bar.getBoundingClientRect().top : window.innerHeight,
        height: window.innerHeight,
      };
    });
    expect(box.top, `${selector} starts above the viewport`).toBeGreaterThanOrEqual(0);
    expect(box.bottom, `${selector} is hidden by the editor bar`).toBeLessThanOrEqual(Math.min(box.barTop, box.height));
  }
}
