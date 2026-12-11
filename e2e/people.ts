import { expect, type Page } from '@playwright/test';
import { gotoSettled } from './wt-helpers';

// /admin/media/people, by the person's name rather than an index: the shared
// server's lists move as other workers add and remove people.

export type PersonKind = 'staff' | 'alumni';

// The index the list gives the person named `name`, read off the screen now
// loaded.
export async function personIndex(page: Page, kind: PersonKind, name: string): Promise<number> {
  const input = page.locator(`input[id^="${kind}-name-"][value="${name}"]`);
  await expect(input).toHaveCount(1);
  const id = await input.getAttribute('id');
  return Number(id!.slice(`${kind}-name-`.length));
}

// The person's own page (/admin/media/people/<kind>/<n>), found from the
// list; answers n.
export async function gotoPersonPage(page: Page, kind: PersonKind, name: string): Promise<number> {
  await gotoSettled(page, '/admin/media/people');
  const i = await personIndex(page, kind, name);
  await gotoSettled(page, `/admin/media/people/${kind}/${i}`);
  await expect(page.locator('#person-heading')).toHaveText(name);
  return i;
}
