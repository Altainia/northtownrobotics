import { test, expect } from '@playwright/test';
import { publishedRoutes } from '../routes';

// A NEEDS-INPUT marker is the site's bookkeeping: something the live site does
// not publish. The admin "Needs input" worklist is where the team finds them;
// a public page never shows one (content::is_shown_text). The seeded content
// still holds dozens — every robot page's Specifications and Awards among
// them — so this sweep is what notices a renderer that prints one.
test('no public page shows a NEEDS-INPUT marker', async ({ page }) => {
  const offenders: string[] = [];

  for (const route of publishedRoutes) {
    await page.goto(route.path);
    const text = await page.locator('main').innerText();
    if (text.includes('NEEDS-INPUT')) offenders.push(route.path);
  }

  expect(offenders, `pages showing a NEEDS-INPUT marker: ${offenders.join(', ')}`).toEqual([]);
});
