import { test, expect } from '@playwright/test';
import { publishedRoutes } from '../routes';

// A NEEDS-INPUT marker is the site's bookkeeping: something the live site does
// not publish. The admin "Needs input" worklist is where the team finds them;
// a public page never shows one (content::is_shown_text). The seeded content
// still holds dozens — every robot page's Specifications and Awards among
// them — so this sweep is what notices a renderer that prints one, anywhere
// in the page: main, the nav, the footer or the <title>.
test('no public page shows a NEEDS-INPUT marker', async ({ page }) => {
  const offenders: string[] = [];

  for (const route of publishedRoutes) {
    await page.goto(route.path);
    // The whole document's text, rendered or not (textContent, not
    // innerText: a closed <details> or a display:none element still ships
    // its words), and the tab title, which the nav and h1 come from too.
    const text = await page.evaluate(() => `${document.title}\n${document.body.textContent ?? ''}`);
    if (text.includes('NEEDS-INPUT')) offenders.push(route.path);
  }

  expect(offenders, `pages showing a NEEDS-INPUT marker: ${offenders.join(', ')}`).toEqual([]);
});
