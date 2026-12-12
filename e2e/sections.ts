import { expect, type Locator, type Page } from '@playwright/test';

import { waitForDomQuiet } from './wt-helpers';

// A page editor's section is a closed <details> (accordion spec §3): its
// fields are on the page but not shown until it is opened. Opens section
// `id` (its wrapper's id, "section-12" or "section-new-1") by pressing its
// summary, the way a person would, unless it is open already. Works without
// JavaScript too: a <details> opens in the browser alone.
export async function openSection(page: Page, id: string) {
  // After a redraw has landed, not on the form it replaces.
  await waitForDomQuiet(page);
  const details = page.locator(`#${id} > details`);
  await expect(details).toHaveCount(1);
  if (!(await details.evaluate((d) => (d as HTMLDetailsElement).open))) {
    await details.locator(':scope > summary').click();
  }
  await expect(details).toHaveJSProperty('open', true);
}

// The id prefix of each section in the editor, in the list's order: what
// openSection takes and every field id starts with.
export async function sectionIds(page: Page): Promise<string[]> {
  return page
    .locator('[data-section-list] > [data-section-index]')
    .evaluateAll((nodes) => nodes.map((n) => n.id));
}

// A control inside a closed section is on the page but cannot be pressed or
// typed into: its section is opened first. Nothing for a control outside the
// sections, or one not on the page within a moment (the caller's own wait
// then says so). For a test's first look at a section, on a fresh load.
export async function revealSection(page: Page, target: string | Locator) {
  const section = await (typeof target === 'string' ? page.locator(target) : target)
    .first()
    .evaluate((el) => el.closest('[data-section-index]')?.id ?? '', undefined, { timeout: 5_000 })
    .catch(() => '');
  if (section) await openSection(page, section);
}
