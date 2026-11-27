import type { Page } from '@playwright/test';

// How far a press moved the page, for the tests that check a control keeps
// the reader's place.
//
// A jump the browser puts back before the next frame still fires no second
// scroll event, so `scroll` alone misses it: Wt's focus fallback (Wt.js
// focusFallbackElement) focuses an element at the top of the page when the
// focused one is removed, and our own refocus then scrolls back within a
// frame or two. So the position is also read straight after every focus()
// call and on every animation frame.
//
// A document load replaces the window, and with it this record: furthest()
// is then Infinity, never a reassuring 0.

type Watch = { furthest: number; from: number; watching: boolean };

export async function watchScroll(page: Page) {
  await page.evaluate(() => {
    const w = window as unknown as { __scrollWatch?: Watch };
    const fresh = !w.__scrollWatch;
    const watch: Watch = (w.__scrollWatch ??= { furthest: 0, from: 0, watching: true });
    watch.from = window.scrollY;
    watch.furthest = 0;
    if (!fresh) return;
    const sample = () => {
      watch.furthest = Math.max(watch.furthest, Math.abs(window.scrollY - watch.from));
    };
    window.addEventListener('scroll', sample);
    const focus = HTMLElement.prototype.focus;
    HTMLElement.prototype.focus = function (this: HTMLElement, ...args: [FocusOptions?]) {
      const result = focus.apply(this, args);
      sample();
      return result;
    };
    const frame = () => {
      sample();
      requestAnimationFrame(frame);
    };
    requestAnimationFrame(frame);
  });
}

export async function furthestScroll(page: Page): Promise<number> {
  return page.evaluate(
    () => (window as unknown as { __scrollWatch?: Watch }).__scrollWatch?.furthest ?? Number.POSITIVE_INFINITY,
  );
}

// As a reader would: Wt writes the scroll position into the history entry
// 100 ms after scrolling stops, and a press inside that window hides an
// internal-path link's jump to the top (Wt.scrollHistory).
export async function letScrollSettle(page: Page) {
  await page.waitForTimeout(400);
}
