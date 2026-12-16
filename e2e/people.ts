import { expect, type Page } from '@playwright/test';
import { gotoSettled } from './wt-helpers';

// /admin/media/people, by the person's name rather than an index: the shared
// server's lists move as other workers add and remove people.

export type PersonKind = 'staff' | 'alumni';

// The person's card on the screen now loaded: named "<name>, position N of M"
// or "<name>, Class of Y" (or ", no year").
export function personCard(page: Page, kind: PersonKind, name: string) {
  return page.locator(`[id^="${kind}-card-"][aria-label^="${name}, "]`);
}

// The index the list gives the person named `name`, read off its card.
export async function personIndex(page: Page, kind: PersonKind, name: string): Promise<number> {
  const card = personCard(page, kind, name);
  await expect(card).toHaveCount(1);
  const id = await card.getAttribute('id');
  return Number(id!.slice(`${kind}-card-`.length));
}

// Opens the person's popup from their card on the people screen now loaded;
// answers their index. The popup's first field takes the focus.
export async function openPerson(page: Page, kind: PersonKind, name: string): Promise<number> {
  const i = await personIndex(page, kind, name);
  // A button only once Wt has upgraded the page: before that the card is a
  // link to the person's own page, and a click on it opens no popup.
  await expect(personCard(page, kind, name)).toHaveJSProperty('tagName', 'BUTTON');
  await personCard(page, kind, name).click();
  await expect(page.locator('dialog#person-dialog[open]')).toBeVisible();
  await expect(page.locator(`#${kind}-name-${i}`)).toBeFocused();
  return i;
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
