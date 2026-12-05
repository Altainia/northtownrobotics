import type { Page } from '@playwright/test';

// A placed image's hidden alt text and credit hold what the pick wrote, which
// alone keeps the form different from what it loaded with. Putting them back,
// without a change event, leaves the server's mark as the only thing that says
// "changed", which is what a pick-then-type-back test is about.
export async function placementWords(page: Page, box: string): Promise<string[]> {
  return page.evaluate((sel) => [...document.querySelectorAll<HTMLInputElement>(`${sel} input`)].map((e) => e.value), box);
}
export async function restorePlacementWords(page: Page, box: string, words: string[]) {
  await page.evaluate(
    ([sel, saved]) => {
      [...document.querySelectorAll<HTMLInputElement>(`${sel} input`)].forEach((e, i) => (e.value = saved[i] ?? ''));
    },
    [box, words] as [string, string[]],
  );
}
