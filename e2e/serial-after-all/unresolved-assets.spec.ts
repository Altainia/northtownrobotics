import { test, expect } from '@playwright/test';
import { existsSync, readFileSync } from 'node:fs';

import { serverStderrLog } from '../playwright.config';
import { publishedRoutes } from '../routes';

// THE GATE FOR A MISSING IMAGE. A key that names nothing renders nothing on a
// public page (make_asset_image returns null), so no DOM check can see one: a
// renderer asking for the wrong key, or fixture media drifting from the
// content, looks exactly like a page that is correctly without a picture.
// What it does leave is a line on the server's stderr — "media: unresolved
// asset key '<key>'" from the renderers, and "media: unresolved asset key
// referenced by content: <key>" at startup — and playwright.config.ts sends
// that stderr to serverStderrLog. global-setup.ts provisions every key the
// seeded content uses, so a clean run has none.
//
// In serial-after-all so it reads the log once every main spec has rendered
// what it renders. Keys starting "e2e-" are skipped: admin.spec.ts creates
// missing keys on purpose (the picker, the review and the repoint tests), and
// a spec that makes one must name it that way.
test('the server logged no unresolved asset key the content uses', async ({ page }) => {
  for (const route of publishedRoutes) {
    await page.goto(route.path);
  }

  expect(existsSync(serverStderrLog), `no server log at ${serverStderrLog}`).toBe(true);
  const keys = new Set<string>();
  for (const line of readFileSync(serverStderrLog, 'utf8').split('\n')) {
    if (!line.includes('media: unresolved asset key')) continue;
    const quoted = /'([^']*)'/.exec(line);
    const key = quoted ? quoted[1] : line.split('content: ')[1]?.trim() ?? line;
    if (!key.startsWith('e2e-')) keys.add(key);
  }

  expect([...keys], `unresolved asset keys in the server log: ${[...keys].join(', ')}`).toEqual([]);
});
