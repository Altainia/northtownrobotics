import { test, expect } from '@playwright/test';
import { existsSync } from 'node:fs';

import { a11yParentStateFile } from '../playwright.config';
import { scanBothSchemes } from '../axe-scan';
import { removeSuiteDocuments } from '../document-fixtures';
import { gotoSettled } from '../wt-helpers';

// THE SERIAL-AFTER-ALL PROJECT (see empty-inbox.spec.ts): /documents for a
// parent with nothing to open, "There are no documents for you yet." It is
// global state: documents.spec.ts and a11y-states.spec.ts seed parents'
// documents from other workers while `main` runs, so it is reached only here,
// alone, after every main test has finished.
//
// Its setup removes whatever the suite seeded and left behind (headings named
// "E2E …", ../document-fixtures.ts) and refuses to touch anything else: any
// other document a parent could open fails this test by name.

test.describe.configure({ retries: 0 });
test.use({ storageState: a11yParentStateFile });

test('documents page, empty, has no accessibility violations', async ({ page }) => {
  expect(
    existsSync(a11yParentStateFile),
    `no parent storage state at ${a11yParentStateFile}: a11y-states.spec.ts's fixture did not run`,
  ).toBe(true);

  const notOurs = removeSuiteDocuments();
  expect(notOurs, 'documents a parent can open that the suite did not seed; refusing to delete them').toEqual([]);

  await gotoSettled(page, '/documents');
  await expect(page.locator('main h1')).toHaveText('Documents');
  await expect(page.locator('#documents-empty')).toHaveText('There are no documents for you yet.');
  await expect(page.locator('.documents-group')).toHaveCount(0);
  // A parent with nothing to see is still offered Documents.
  await expect(page.locator('#member-documents')).toHaveText('Documents');

  await scanBothSchemes(page, 'documents page, empty, has no accessibility violations');
});
