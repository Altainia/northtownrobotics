import { test, expect } from '@playwright/test';

import { gotoSettled } from '../wt-helpers';

// The site's phone menu (resources/js/nav.js): its open state lives only in the
// browser, so its close on a press outside is the script's too.
test.describe('phone menu', () => {
  test.use({ viewport: { width: 390, height: 844 } });

  test('closes on a press outside it, and a link inside still navigates', async ({ page }) => {
    await gotoSettled(page, '/');
    const toggle = page.locator('#nav-toggle');
    const nav = page.locator('#site-nav');
    await toggle.click();
    await expect(nav).toHaveAttribute('data-open', 'true');
    await expect(toggle).toHaveAttribute('aria-expanded', 'true');

    // A press on the page's content, outside both the toggle and the menu.
    await page.locator('main').click({ position: { x: 10, y: 10 } });
    await expect(nav).toHaveAttribute('data-open', 'false');
    await expect(toggle).toHaveAttribute('aria-expanded', 'false');

    // A press on a link in the page while the menu is open is not lost: it
    // reaches the link before the menu folds away under it.
    await gotoSettled(page, '/robots');
    await toggle.click();
    await expect(nav).toHaveAttribute('data-open', 'true');
    const inMain = page.locator('main a[href]').last();
    await inMain.scrollIntoViewIfNeeded();
    const target = await inMain.getAttribute('href');
    await inMain.click();
    await expect(page).toHaveURL(new RegExp(`${target!.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}$`));
    await gotoSettled(page, '/');

    // The toggle itself still toggles: open, then closed by its own press.
    await toggle.click();
    await expect(nav).toHaveAttribute('data-open', 'true');
    await toggle.click();
    await expect(nav).toHaveAttribute('data-open', 'false');

    // A link inside the open menu is not "outside": it navigates.
    await toggle.click();
    const link = nav.getByRole('link').nth(1);
    const href = await link.getAttribute('href');
    await link.click();
    await expect(page).toHaveURL(new RegExp(`${href!.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}$`));
  });
});
