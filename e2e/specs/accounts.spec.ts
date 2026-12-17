import { test, expect, type Browser, type Locator, type Page } from '@playwright/test';
import { readFileSync } from 'node:fs';

import jsQR from 'jsqr';
import { PNG } from 'pngjs';

import { scanBothSchemes } from '../axe-scan';
import {
  accountsAdminClaimLinkFile,
  accountsAdminCredentials,
  accountsAdminStateFile,
} from '../playwright.config';
import {
  ACCOUNT_CONFIRM,
  ACCOUNT_DIALOG,
  CLAIM_LINK,
  accountId,
  accountRow,
  createAccount,
  deleteAccountIfPresent,
  manageStatus,
  openManagePage,
  openManagePopup,
} from '../accounts';
import { claimAccount } from '../claim-flow';
import { clickSettled, gotoSettled, holdLiveTicks, markUnscripted, setForm, submitForm, waitForDomQuiet, expectTabAt } from '../wt-helpers';
import { expectToast, expectToastContaining, toastContaining } from '../toasts';

// /admin/accounts: the table, its search and role chips, the Manage and
// Create popups, and the pages that stand in for them without JavaScript.
// The account-list cases members.spec.ts used to hold (the attendance grant,
// numbers, a button without JavaScript, the QR and its decoder round-trip)
// live here now, with the screen they belong to.
//
// Serial, retries 0: the first test spends this file's own single-use claim
// link, and a retry of the group would find it spent.
test.describe.configure({ mode: 'serial', retries: 0 });

// Every account this file makes starts with this, under no other spec's
// usernames: specs run in parallel workers against one server.
const PREFIX = 'e2e-acct-';

function decodeQrPng(png: Buffer): string | null {
  const image = PNG.sync.read(png);
  const found = jsQR(new Uint8ClampedArray(image.data), image.width, image.height);
  return found === null ? null : found.data;
}

// A link's address as the browser resolves it: bookmarkUrl writes a
// relative one.
async function hrefOf(link: Locator) {
  return link.evaluate((a) => (a as HTMLAnchorElement).href);
}

async function signIn(page: Page, who: { username: string; password: string }) {
  await gotoSettled(page, '/members');
  await submitForm(
    page,
    [
      ['#signin-username', who.username],
      ['#signin-password', who.password],
    ],
    'main .button-primary',
  );
  await expect(page.locator('.account-panel')).toBeVisible();
}

async function adminContext(browser: Browser, javaScriptEnabled = true) {
  const context = await browser.newContext({ storageState: accountsAdminStateFile, javaScriptEnabled });
  if (!javaScriptEnabled) markUnscripted(context);
  return { context, page: await context.newPage() };
}

test.describe('accounts', () => {
  test('the accounts admin claims the account and signs in', async ({ page }) => {
    const claim = readFileSync(accountsAdminClaimLinkFile, 'utf8').match(CLAIM_LINK)?.[0] ?? '';
    expect(claim, 'no claim link in the --create-admin output').toMatch(CLAIM_LINK);
    await claimAccount(page, claim, accountsAdminCredentials.password, { spentAfterPendingIsClaimed: true });
    await signIn(page, accountsAdminCredentials);
    await page.context().storageState({ path: accountsAdminStateFile });
  });

  test('a page load of /admin/accounts: one heading, the columns, the Accounts tab, and no sideways scroll', async ({
    browser,
  }) => {
    const { context, page } = await adminContext(browser);
    try {
      await createAccount(page, `${PREFIX}cara`, 'Cara Moss', 'Student');
      await gotoSettled(page, '/admin/accounts');

      await expect(page.locator('h1')).toHaveCount(1);
      await expect(page.locator('h1')).toHaveText('Accounts');
      await expect(page.getByRole('heading', { level: 2, name: 'Accounts' })).toHaveCount(0);
      const tab = page.locator('nav[aria-label="Admin sections"] a[aria-current="page"]');
      await expect(tab).toHaveCount(1);
      await expect(tab).toHaveText('Accounts');

      // Each header's words, less the Set up help button's own.
      const headers = await page
        .locator('table.accounts-table thead th')
        .evaluateAll((cells) =>
          cells.map((cell) => {
            const copy = cell.cloneNode(true) as HTMLElement;
            copy.querySelectorAll('[data-help-button], [id$="-help-text"]').forEach((e) => e.remove());
            return (copy.textContent ?? '').trim();
          }),
        );
      expect(headers).toEqual(['Name', 'Role', 'Attendance no.', 'Attendance', 'Set up', 'Actions']);
      // Its accessible name is its words alone, never "Set up About Set up".
      await expect(page.getByRole('columnheader', { name: 'Set up', exact: true })).toHaveCount(1);

      // The header explains itself through its help button, on keyboard focus
      // as on hover and a press (help-button.spec.ts has the rest).
      const setUp = page.locator('#accounts-set-up-help-button');
      await expect(setUp.locator('.icon-tooltip')).toBeHidden();
      await setUp.focus();
      await expect(setUp.locator('.icon-tooltip')).toBeVisible();
      await expect(setUp.locator('.icon-tooltip')).toHaveText(
        'Whether this person has used their claim link to choose a password.',
      );
      await expect(setUp).toHaveAccessibleDescription(
        'Whether this person has used their claim link to choose a password.',
      );
      await expect(page.locator('table.accounts-table thead [title]')).toHaveCount(0);

      const cara = accountRow(page, `${PREFIX}cara`);
      // A row header sits at the top of its row like the cells beside it
      // (Wt's stylesheet tops a td and leaves a th in the middle).
      for (const cell of [cara.locator('th').first(), cara.locator('td').first()]) {
        await expect(cell).toHaveCSS('vertical-align', 'top');
      }
      await expect(page.locator('table.accounts-table thead th').first()).toHaveCSS('vertical-align', 'top');
      await expect(cara.locator('.account-name')).toHaveText('Cara Moss');
      await expect(cara.locator('.role-badge')).toHaveText('Student');
      await expect(cara.locator('.account-set-up')).toHaveText(/^Not yet: link created \S+ \d+$/);
      const me = accountRow(page, accountsAdminCredentials.username);
      await expect(me.locator('.account-set-up')).toHaveText('Yes');
      await expect(me.locator('.account-attendance')).toHaveText('View only');
      await expect(page.locator('#accounts-chip-all')).toHaveAttribute('aria-current', 'page');

      for (const width of [390, 1280]) {
        await page.setViewportSize({ width, height: 900 });
        // Measured once the new width has laid out; what sticks out is named
        // by its classes, so a failure says what caused it.
        await page.waitForFunction((w) => window.innerWidth === w, width);
        const layout = await page.evaluate(() => ({
          scroll: document.documentElement.scrollWidth,
          inner: window.innerWidth,
          wide: Array.from(document.querySelectorAll('body *'))
            .filter((e) => e.getBoundingClientRect().right > window.innerWidth + 0.5)
            // The first to stick out: its parent does not.
            .filter((e) => !e.parentElement || e.parentElement.getBoundingClientRect().right <= window.innerWidth + 0.5)
            .slice(0, 8)
            .map(
              (e) =>
                `${e.tagName.toLowerCase()}.${e.className} ${Math.round(e.getBoundingClientRect().right)} in ` +
                `${e.parentElement?.className} (${e.parentElement ? getComputedStyle(e.parentElement).overflowX : ''})`,
            ),
        }));
        expect(layout.scroll, `the page scrolls sideways at ${width}px: ${layout.wide.join(', ')}`).toBeLessThanOrEqual(
          layout.inner,
        );

        // Every cell of a row ends where the row does, so the rule under it
        // is one line: the Manage cell's sat a few px above the rest.
        for (const row of [cara, me]) {
          const cells = await row.evaluate((tr) =>
            Array.from(tr.children).map((cell) => ({
              what: `${cell.tagName.toLowerCase()}.${cell.className}`,
              bottom: cell.getBoundingClientRect().bottom,
              display: getComputedStyle(cell).display,
            })),
          );
          const rowBottom = Math.max(...cells.map((c) => c.bottom));
          for (const cell of cells) {
            expect(Math.abs(cell.bottom - rowBottom), `${cell.what} at ${width}px: ${JSON.stringify(cells)}`)
              .toBeLessThanOrEqual(1);
          }
        }
      }
    } finally {
      await deleteAccountIfPresent(page, `${PREFIX}cara`);
      await context.close();
    }
  });

  test('a role chip narrows the table in place, keeping the scroll, and a Ctrl-click opens a tab', async ({
    browser,
  }) => {
    const { context, page } = await adminContext(browser);
    try {
      // Enough rows that the page scrolls in a short window.
      for (const who of ['chipa', 'chipb', 'chipc']) {
        await createAccount(page, `${PREFIX}${who}`, `Chip ${who}`, 'Student');
      }
      await page.setViewportSize({ width: 1280, height: 400 });
      // After a page load, not only after an Ajax link.
      await gotoSettled(page, '/admin/accounts');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));

      const scrollY = () => page.evaluate(() => window.scrollY);
      // The chips (and, for the search, the search field) 24px below the top
      // of the window. Both, because whether the field sits beside the chips
      // or on a row above them depends on how many role chips there are, that
      // is on which roles other specs have made accounts in: a field above the
      // window is scrolled into view when it takes the focus, which is the
      // browser keeping the focus visible, not the page losing its place.
      const placeChipsNearTop = async (alsoSearch = false) => {
        const y = await page.evaluate((withSearch) => {
          const tops = [document.querySelector('.accounts-chips')!.getBoundingClientRect().top];
          if (withSearch) tops.push(document.querySelector('#accounts-search')!.getBoundingClientRect().top);
          window.scrollTo(0, window.scrollY + Math.min(...tops) - 24);
          return window.scrollY;
        }, alsoSearch);
        expect(y, 'the page does not scroll far enough to test keeping its place').toBeGreaterThan(20);
        // As a reader would: Wt writes the scroll position into the history
        // entry 100 ms after scrolling stops, and a press inside that window
        // can hide a jump to the top.
        await page.waitForTimeout(300);
        return y;
      };
      // The furthest the page moved at any moment: a jump to the top put
      // back afterwards still loses the reader's place.
      const watchScroll = () =>
        page.evaluate(() => {
          const w = window as unknown as { furthest: number; from: number };
          w.from = window.scrollY;
          w.furthest = 0;
          window.addEventListener('scroll', () => {
            w.furthest = Math.max(w.furthest, Math.abs(window.scrollY - w.from));
          });
        });
      const furthest = () => page.evaluate(() => (window as unknown as { furthest: number }).furthest);

      for (const [chip, path] of [
        ['#accounts-chip-student', /\/admin\/accounts\/role\/student$/],
        ['#accounts-chip-all', /\/admin\/accounts$/],
      ] as const) {
        const y = await placeChipsNearTop();
        await watchScroll();
        await clickSettled(page, chip);
        await expect(page).toHaveURL(path);
        await expect(page.locator(chip)).toHaveAttribute('aria-current', 'page');
        await waitForDomQuiet(page);
        expect(Math.abs((await scrollY()) - y), `scroll after ${chip}`).toBeLessThanOrEqual(4);
        expect(await furthest(), `furthest scroll after ${chip}`).toBeLessThanOrEqual(4);
        // The chips were rebuilt; focus is on the pressed one's successor.
        await expect(page.locator(chip)).toBeFocused();
      }
      await expect(accountRow(page, `${PREFIX}chipa`)).toBeVisible();

      // Typing in the search filters in place, and Enter writes the address,
      // without moving the page.
      const y = await placeChipsNearTop(true);
      await watchScroll();
      await page.locator('#accounts-search').pressSequentially(`${PREFIX}chip`);
      await expect(accountRow(page, `${PREFIX}chipb`)).toBeVisible();
      await page.keyboard.press('Enter');
      await expect(page).toHaveURL(/\/admin\/accounts\/find\//);
      await waitForDomQuiet(page);
      expect(Math.abs((await scrollY()) - y)).toBeLessThanOrEqual(4);
      expect(await furthest()).toBeLessThanOrEqual(4);

      // A Ctrl-click is the browser's: a new tab at the chip's address, and
      // this tab as it was.
      const here = page.url();
      const [opened] = await Promise.all([
        context.waitForEvent('page'),
        page.locator('#accounts-chip-coach').click({ modifiers: ['Control'] }),
      ]);
      await expectTabAt(opened, /^https?:\/\/[^/]+\/admin\/accounts\/role\/coach/);
      await opened.close();
      // Long enough for a server answer to have come back, had this tab
      // followed the chip too.
      await page.waitForTimeout(1000);
      await waitForDomQuiet(page);
      expect(page.url()).toBe(here);
      await expect(page.locator('#accounts-chip-coach')).not.toHaveAttribute('aria-current', 'page');

      // A search with '?' in it reaches the chips' paths. The server will not
      // take such a path in session, so the chip is a plain page link then,
      // and the filter still applies (a page load, at the chip's address).
      await gotoSettled(page, '/admin/accounts');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#accounts-search').pressSequentially('O?Brien');
      await expect(page.locator('#accounts-matches')).toHaveText('No accounts match.');
      await clickSettled(page, '#accounts-chip-student');
      await expect(page.locator('#accounts-chip-student')).toHaveAttribute('aria-current', 'page');
      await expect(page.locator('#accounts-search')).toHaveValue('O?Brien');
      await expect(page.locator('#accounts-matches')).toHaveText('No accounts match.');
      await expect(page.locator('#accounts-chip-student')).not.toHaveAttribute('data-in-session');
    } finally {
      for (const who of ['chipa', 'chipb', 'chipc']) {
        await deleteAccountIfPresent(page, `${PREFIX}${who}`);
      }
      await context.close();
    }
  });

  test('+ Create account opens a popup that shows the claim link and its QR, and the row appears behind it', async ({
    browser,
  }) => {
    const { context, page } = await adminContext(browser);
    const username = `${PREFIX}popup-made`;
    try {
      await gotoSettled(page, '/admin/accounts');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, '#accounts-create');
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await expect(page.locator('#account-dialog-title')).toHaveText('Create account');
      await expect(page.locator('#new-user-username')).toBeFocused();

      await submitForm(
        page,
        [
          ['#new-user-username', username],
          ['#new-user-display-name', 'Popup Made'],
          ['#new-user-role', { option: 'Mentor' }],
        ],
        '#new-user-submit',
      );
      await expectToastContaining(page, `Account created for '${username}'`);
      await expect(page.locator(`${ACCOUNT_DIALOG} .claim-link`)).toContainText(CLAIM_LINK);
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-qr svg[role="img"]`)).toBeVisible();
      await expect(accountRow(page, username)).toHaveCount(1);
      await expect(accountRow(page, username).locator('.role-badge')).toHaveText('Mentor');
    } finally {
      await deleteAccountIfPresent(page, username);
      await context.close();
    }
  });

  test('after Create account the form gives way to what was created; Create another and Manage this account follow', async ({
    browser,
  }) => {
    const { context, page } = await adminContext(browser);
    const username = `${PREFIX}made-view`;
    try {
      await gotoSettled(page, '/admin/accounts');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, '#accounts-create');
      await submitForm(
        page,
        [
          ['#new-user-username', username],
          ['#new-user-display-name', 'Sam Rivera'],
          ['#new-user-role', { option: 'Student' }],
        ],
        '#new-user-submit',
      );
      await expect(page.locator('#account-created')).toHaveText(`Created ${username} (Sam Rivera), Student.`);
      for (const gone of ['#new-user-username', '#new-user-display-name', '#new-user-role']) {
        await expect(page.locator(gone)).toHaveCount(0);
      }
      await expect(page.locator(`${ACCOUNT_DIALOG} .claim-link`)).toContainText(CLAIM_LINK);
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-qr svg[role="img"]`)).toBeVisible();

      await clickSettled(page, '#account-create-another');
      await expect(page.locator('#new-user-username')).toHaveValue('');
      await expect(page.locator('#new-user-username')).toBeFocused();
      await expect(page.locator('#claim-link')).toHaveCount(0);
      await expect(page.locator('#account-created')).toHaveCount(0);

      await submitForm(page, [['#new-user-username', username + '-b']], '#new-user-submit');
      await expect(page.locator('#account-created')).toBeVisible();
      await clickSettled(page, '#account-created-manage');
      await expect(page.locator('#account-dialog-title')).toHaveText(username + '-b');
      await expect(page.locator('[id^="role-select-"]')).toBeVisible();
      // The pressed button went with the result view: focus is inside Manage,
      // never left on the body behind the modal.
      await expect
        .poll(() => page.evaluate(() => !!document.activeElement?.closest('#account-dialog')))
        .toBe(true);
    } finally {
      await deleteAccountIfPresent(page, username);
      await deleteAccountIfPresent(page, username + '-b');
      await context.close();
    }
  });

  test('Manage: Change role is for a change, and the value column holds still across roles', async ({
    browser,
  }) => {
    const { context, page } = await adminContext(browser);
    const username = `${PREFIX}still`;
    try {
      await createAccount(page, username, 'Still Life', 'Student');
      await openManagePopup(page, username);
      const id = (await accountRow(page, username).getAttribute('id'))!.slice('account-row-'.length);
      const select = page.locator(`#role-select-${id}`);
      const apply = page.locator(`#apply-role-${id}`);
      await expect(apply).toBeDisabled();
      // A person touches the field before changing it (the baseline is taken then).
      await select.focus();
      await setForm(page, [[`#role-select-${id}`, { option: 'Mentor' }]]);
      await expect(apply).toBeEnabled();
      await setForm(page, [[`#role-select-${id}`, { option: 'Student' }]]);
      await expect(apply).toBeDisabled();

      const before = (await select.boundingBox())!.x;
      await setForm(page, [[`#role-select-${id}`, { option: 'Coach' }]]);
      await clickSettled(page, `#apply-role-${id}`);
      await expect(manageStatus(page)).toContainText('to Coach.');
      await expect(page.locator(`#role-select-${id}`)).toBeVisible();
      const after = (await page.locator(`#role-select-${id}`).boundingBox())!.x;
      expect(after).toBeCloseTo(before, 0);
    } finally {
      await deleteAccountIfPresent(page, username);
      await context.close();
    }
  });

  test('a claim link has a Copy button that copies it, says so, and fails kindly', async ({ browser }) => {
    const context = await browser.newContext({
      storageState: accountsAdminStateFile,
      permissions: ['clipboard-read', 'clipboard-write'],
      viewport: { width: 390, height: 800 },
    });
    const page = await context.newPage();
    const minted = `${PREFIX}copy-mint`;
    try {
      await createAccount(page, minted, minted, 'Student');
      await openManagePopup(page, minted);
      await clickSettled(page, `${ACCOUNT_DIALOG} .new-claim-link`);
      const link = ((await page.locator(`${ACCOUNT_DIALOG} #claim-link`).innerText()).match(CLAIM_LINK) ?? [''])[0];
      expect(link).toMatch(CLAIM_LINK);
      const full = (await page.locator(`${ACCOUNT_DIALOG} #claim-link`).innerText()).trim();

      // The mint's focus is on the link, and the link is in view (focus
      // given in place does not scroll by itself).
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link`)).toBeFocused();
      await expect
        .poll(() =>
          page.evaluate(() => {
            const r = document.querySelector('#account-dialog #claim-link')!.getBoundingClientRect();
            return r.top >= -1 && r.bottom <= window.innerHeight + 1;
          }),
        )
        .toBe(true);

      // The text sits in a named scroll region and the page does not scroll sideways.
      const region = page.locator(`${ACCOUNT_DIALOG} [role="region"]:has(#claim-link)`);
      await expect(region).toHaveAttribute('tabindex', '0');
      await expect(region).toHaveAccessibleName(/claim link|Give this link/i);
      expect(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth)).toBe(true);

      const copy = page.locator(`${ACCOUNT_DIALOG} #claim-link-copy`);
      await expect(copy).toHaveAccessibleName('Copy link');
      await copy.click();
      // "Copied." is a toast, raised in the browser above the popup; the
      // status beside the button is only for a copy that failed.
      await expectToast(page, 'Copied.');
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link-copy-status`)).toHaveText('');
      expect(await page.evaluate(() => navigator.clipboard.readText())).toBe(full);
      const checked = copy.locator('svg path[d="m9 14 2 2 4-4"]');
      await expect(checked).toHaveCount(1);
      await expect(checked).toHaveCount(0, { timeout: 5000 });

      // Two presses inside two seconds still end on the clipboard icon.
      await copy.click();
      await copy.click();
      await expect(checked).toHaveCount(1);
      await expect(checked).toHaveCount(0, { timeout: 6000 });
      await expect(copy.locator('svg rect')).toHaveCount(1);

      await page.evaluate(() => {
        navigator.clipboard.writeText = () => Promise.reject(new Error('refused'));
      });
      await copy.click();
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link-copy-status`)).toHaveText(
        "Couldn't copy. Select the link and copy it.",
      );
      // The long sentence neither widens the popup nor the page at 390 px.
      expect(
        await page.evaluate(() => {
          const d = document.querySelector('#account-dialog') as HTMLElement;
          return (
            d.scrollWidth <= d.clientWidth && document.documentElement.scrollWidth <= window.innerWidth
          );
        }),
      ).toBe(true);
      const box = await page.locator(`${ACCOUNT_DIALOG} .claim-link-region`).boundingBox();
      expect(box!.width).toBeGreaterThan(150);
    } finally {
      await deleteAccountIfPresent(page, minted);
      await context.close();
    }
  });

  // Forms polish (spec 2026-12-17-forms-polish, Accounts): Enter in Username
  // or Display name is the same press as Create account.
  test('Enter in Create account\'s Username or Display name creates the account', async ({ browser }) => {
    const { context, page } = await adminContext(browser);
    const first = `${PREFIX}enter-name`;
    const second = `${PREFIX}enter-display`;
    try {
      await gotoSettled(page, '/admin/accounts');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, '#accounts-create');
      await expect(page.locator('#new-user-username')).toBeFocused();
      await page.locator('#new-user-role').selectOption({ label: 'Mentor' });
      await page.locator('#new-user-username').fill(first);
      await page.locator('#new-user-username').press('Enter');
      await expect(page.locator('#account-created')).toContainText(`Created ${first}`);
      await expect(accountRow(page, first)).toHaveCount(1);

      await clickSettled(page, '#account-create-another');
      await expect(page.locator('#new-user-username')).toBeFocused();
      await page.locator('#new-user-role').selectOption({ label: 'Mentor' });
      await page.locator('#new-user-username').fill(second);
      await page.locator('#new-user-display-name').fill('Enter Display');
      await page.locator('#new-user-display-name').press('Enter');
      await expect(page.locator('#account-created')).toHaveText(`Created ${second} (Enter Display), Mentor.`);
    } finally {
      await deleteAccountIfPresent(page, first);
      await deleteAccountIfPresent(page, second);
      await context.close();
    }
  });

  // The claim link's box (forms polish, Accounts): the border and fill are the
  // scrolling region's, the region fits the popup, the link scrolls inside it,
  // Copy sits on the same line to its right, and the QR is centered.
  async function expectClaimLinkFits(page: Page, what: string) {
    const region = page.locator(`${ACCOUNT_DIALOG} .claim-link-region`);
    const copy = page.locator(`${ACCOUNT_DIALOG} #claim-link-copy`);
    await expect(copy).toBeVisible();
    const facts = await page.evaluate(() => {
      const dialog = document.querySelector('#account-dialog') as HTMLElement;
      const region = dialog.querySelector('.claim-link-region') as HTMLElement;
      const copy = dialog.querySelector('#claim-link-copy') as HTMLElement;
      const qr = dialog.querySelector('#claim-qr svg') as SVGElement | null;
      const body = (region.parentElement as HTMLElement).getBoundingClientRect();
      const r = region.getBoundingClientRect();
      const c = copy.getBoundingClientRect();
      const style = getComputedStyle(region);
      const q = qr?.getBoundingClientRect();
      const qrParent = qr ? (qr.parentElement as HTMLElement).getBoundingClientRect() : null;
      return {
        regionLeft: r.left,
        regionRight: r.right,
        rowLeft: body.left,
        rowRight: body.right,
        borderWidth: parseFloat(style.borderTopWidth),
        scrolls: region.scrollWidth > region.clientWidth,
        copyLeft: c.left,
        copyRight: c.right,
        copyMiddle: c.top + c.height / 2,
        regionTop: r.top,
        regionBottom: r.bottom,
        dialogFits: dialog.scrollWidth <= dialog.clientWidth,
        pageFits: document.documentElement.scrollWidth <= window.innerWidth,
        qrOffset: q && qrParent ? Math.abs(q.left - qrParent.left - (qrParent.right - q.right)) : 0,
      };
    });
    expect(facts.borderWidth, `${what}: the box's border`).toBeGreaterThan(0);
    expect(facts.regionLeft, `${what}: the box starts in the row`).toBeGreaterThanOrEqual(facts.rowLeft - 1);
    expect(facts.copyRight, `${what}: Copy inside the row`).toBeLessThanOrEqual(facts.rowRight + 1);
    expect(facts.copyLeft, `${what}: Copy to the right of the box`).toBeGreaterThanOrEqual(facts.regionRight);
    expect(facts.copyMiddle, `${what}: Copy on the box's line`).toBeGreaterThan(facts.regionTop);
    expect(facts.copyMiddle, `${what}: Copy on the box's line`).toBeLessThan(facts.regionBottom);
    expect(facts.dialogFits && facts.pageFits, `${what}: nothing scrolls sideways but the box`).toBe(true);
    expect(facts.qrOffset, `${what}: the QR centered`).toBeLessThanOrEqual(2);
    return facts.scrolls;
  }

  test('the claim link sits in its box with Copy on the same line, after Create and in Manage, at 1280 and 390', async ({
    browser,
  }) => {
    const { context, page } = await adminContext(browser);
    const made = `${PREFIX}link-box`;
    try {
      for (const width of [1280, 390]) {
        await page.setViewportSize({ width, height: 900 });
        await gotoSettled(page, '/admin/accounts');
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await clickSettled(page, '#accounts-create');
        const username = `${made}-${width}`;
        await submitForm(
          page,
          [
            ['#new-user-username', username],
            ['#new-user-role', { option: 'Student' }],
          ],
          '#new-user-submit',
        );
        await expect(page.locator('#account-created')).toBeVisible();
        const scrolls = await expectClaimLinkFits(page, `after Create at ${width}`);
        // At 390 the 100-character link cannot fit: it scrolls inside its box.
        if (width === 390) expect(scrolls).toBe(true);
        // Create another and Manage this account are apart.
        const another = (await page.locator('#account-create-another').boundingBox())!;
        const manage = (await page.locator('#account-created-manage').boundingBox())!;
        if (Math.abs(another.y - manage.y) <= 1) {
          expect(manage.x - (another.x + another.width)).toBeGreaterThanOrEqual(16);
        }

        await page.keyboard.press('Escape');
        await expect(page.locator(`${ACCOUNT_DIALOG}`)).toHaveCount(0);
        await openManagePopup(page, username);
        await clickSettled(page, `${ACCOUNT_DIALOG} .new-claim-link`);
        await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link`)).toBeVisible();
        await expectClaimLinkFits(page, `in Manage at ${width}`);
        await page.keyboard.press('Escape');
      }
    } finally {
      await deleteAccountIfPresent(page, `${made}-1280`);
      await deleteAccountIfPresent(page, `${made}-390`);
      await context.close();
    }
  });

  // A claim link is a full account-takeover secret, and this screen is used
  // on a shared shop laptop: once its popup is closed, by any route, the
  // token is in neither the closed <dialog> nor anywhere else in the page.
  test('a closed popup keeps no claim token in the page, after Close, Escape, or a create', async ({ browser }) => {
    const { context, page } = await adminContext(browser);
    const username = `${PREFIX}closed-popup`;
    const minted = `${PREFIX}closed-mint`;
    const tokenGone = async (path: string) => {
      await expect(page.locator('dialog#account-dialog')).not.toHaveAttribute('open', /.*/);
      await expect(page.locator('#account-dialog #claim-link')).toHaveCount(0);
      await expect(page.locator('#account-dialog #claim-qr')).toHaveCount(0);
      await expect.poll(async () => (await page.content()).includes(path)).toBe(false);
    };
    const mint = async () => {
      // On an account of this test's own, not yet set up, so it mints at
      // once: nobody mints a claim link for their own account.
      await openManagePopup(page, minted);
      await clickSettled(page, `${ACCOUNT_DIALOG} .new-claim-link`);
      const text = await page.locator(`${ACCOUNT_DIALOG} #claim-link`).innerText();
      const found = text.match(CLAIM_LINK);
      expect(found).not.toBeNull();
      return found![0];
    };
    try {
      await createAccount(page, minted, minted, 'Student');
      const closedByButton = await mint();
      await page.locator('#account-dialog-close').click();
      await tokenGone(closedByButton);

      const closedByEscape = await mint();
      await page.keyboard.press('Escape');
      await tokenGone(closedByEscape);

      await clickSettled(page, '#accounts-create');
      await expect(page.locator('#account-dialog-title')).toHaveText('Create account');
      await submitForm(page, [['#new-user-username', username]], '#new-user-submit');
      await expectToastContaining(page, `Account created for '${username}'`);
      const created = (await page.locator(`${ACCOUNT_DIALOG} #claim-link`).innerText()).match(CLAIM_LINK);
      expect(created).not.toBeNull();
      await page.locator('#account-dialog-close').click();
      await tokenGone(created![0]);
    } finally {
      await deleteAccountIfPresent(page, username);
      await deleteAccountIfPresent(page, minted);
      await context.close();
    }
  });

  // Manage's own close, made by the browser (Escape), reports which opening
  // it ended. A report that arrives after Manage has been refilled for
  // another account is for the earlier opening and is ignored: the popup
  // stays open on the other account, with its content. The late report is
  // replayed from the browser's own report call for the first opening.
  test('a late close report for one account leaves Manage open on the next', async ({ browser }) => {
    const { context, page } = await adminContext(browser);
    const first = `${PREFIX}stale-one`;
    const second = `${PREFIX}stale-two`;
    try {
      await createAccount(page, first, 'Stale One', 'Student');
      await createAccount(page, second, 'Stale Two', 'Student');
      const secondId = await accountId(page, second);
      expect(secondId).not.toBeNull();

      await gotoSettled(page, `/admin/accounts/find/${encodeURIComponent(`${PREFIX}stale-`)}`);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await clickSettled(page, accountRow(page, first).locator('.account-manage-button'));
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await expect(page.locator('#account-dialog-title')).toHaveText('Stale One');
      // The first opening's report call, kept to send again late.
      await page.evaluate(() => {
        const dialog = document.getElementById('account-dialog') as HTMLDialogElement & { ntrReport?: () => void };
        (window as unknown as { ntrStaleReport?: () => void }).ntrStaleReport = dialog.ntrReport;
      });
      expect(await page.evaluate(() => typeof (window as unknown as { ntrStaleReport?: unknown }).ntrStaleReport)).toBe(
        'function',
      );
      await page.keyboard.press('Escape');
      await expect(page.locator('dialog#account-dialog')).not.toHaveAttribute('open', /.*/);
      await waitForDomQuiet(page);

      await clickSettled(page, accountRow(page, second).locator('.account-manage-button'));
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await expect(page.locator('#account-dialog-title')).toHaveText('Stale Two');

      await page.evaluate(() => (window as unknown as { ntrStaleReport: () => void }).ntrStaleReport());
      await waitForDomQuiet(page);

      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await expect(page.locator('#account-dialog-title')).toHaveText('Stale Two');
      await expect(page.locator(`${ACCOUNT_DIALOG} #new-claim-link-${secondId}`)).toBeVisible();
      // A press in it still works: the server agrees the popup is open.
      await clickSettled(page, `${ACCOUNT_DIALOG} #new-claim-link-${secondId}`);
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link`)).toContainText(CLAIM_LINK);
      await page.keyboard.press('Escape');
      await expect(page.locator('dialog#account-dialog')).not.toHaveAttribute('open', /.*/);
    } finally {
      await deleteAccountIfPresent(page, first);
      await deleteAccountIfPresent(page, second);
      await context.close();
    }
  });

  test('search filters as you type, the chips carry it, and a search nobody matches says so', async ({ browser }) => {
    const { context, page } = await adminContext(browser);
    try {
      await createAccount(page, `${PREFIX}dev`, 'Dev Pell', 'Student');
      await createAccount(page, `${PREFIX}lena`, 'Lena Vale', 'Coach');

      await gotoSettled(page, '/admin/accounts');
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      // No button with JavaScript: typing filters, which changes no context.
      await expect(page.locator('#accounts-search-submit')).toHaveCount(0);
      await page.locator('#accounts-search').pressSequentially('PELL');
      await expect(accountRow(page, `${PREFIX}dev`)).toBeVisible();
      await expect(accountRow(page, `${PREFIX}lena`)).toHaveCount(0);
      expect(await hrefOf(page.locator('#accounts-chip-coach'))).toMatch(/\/admin\/accounts\/role\/coach\/find\/PELL$/);

      // The address follows on Enter (not per keystroke), so a reload keeps
      // the search; a chip then carries it too.
      expect(page.url()).toMatch(/\/admin\/accounts$/);
      await page.locator('#accounts-search').press('Enter');
      await expect(page).toHaveURL(/\/admin\/accounts\/find\/PELL$/);
      expect(page.url()).not.toContain('wtd=');
      await page.reload();
      await expect(page.locator('#accounts-search')).toHaveValue('PELL');
      await expect(accountRow(page, `${PREFIX}lena`)).toHaveCount(0);
      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#accounts-search').fill('');
      await page.locator('#accounts-search').pressSequentially('Vale');
      await page.locator('#accounts-search').blur();
      await expect(page).toHaveURL(/\/admin\/accounts\/find\/Vale$/);
      await clickSettled(page, '#accounts-chip-coach');
      await expect(page).toHaveURL(/\/admin\/accounts\/role\/coach\/find\/Vale$/);
      await expect(accountRow(page, `${PREFIX}lena`)).toBeVisible();

      await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
      await page.locator('#accounts-search').fill('');
      await page.locator('#accounts-search').pressSequentially('nobody-by-this-name');
      await expect(page.locator('#accounts-matches')).toHaveText('No accounts match.');
      await expect(page.locator('table.accounts-table')).toHaveCount(0);

      // A chip is a bookmarkable address, and the search goes with it.
      await gotoSettled(page, '/admin/accounts/role/coach/find/e2e-acct-');
      await expect(page.locator('#accounts-search')).toHaveValue('e2e-acct-');
      await expect(page.locator('#accounts-chip-coach')).toHaveAttribute('aria-current', 'page');
      await expect(accountRow(page, `${PREFIX}lena`)).toBeVisible();
      await expect(accountRow(page, `${PREFIX}dev`)).toHaveCount(0);
      expect(await hrefOf(page.locator('#accounts-chip-coach'))).not.toContain('wtd=');
    } finally {
      await deleteAccountIfPresent(page, `${PREFIX}dev`);
      await deleteAccountIfPresent(page, `${PREFIX}lena`);
      await context.close();
    }
  });

  // A search is part of the address, so a character a URL gives a meaning
  // to must survive it: '?' starts a query string, '#' a fragment, '%' an
  // escape, '/' a segment, and a browser turns '\\' into '/'. Wt's own
  // history push encodes only '%', '+', ' ' and '&' (Wt.js gentleURIEncode),
  // so '?' or '#' in the internal path cut the address short: a reload or a
  // copied link filtered on "O" for "O?Brien". Each is applied both ways the
  // table offers (a role chip, and Enter in the search), then reloaded and
  // opened from a copied address in a new tab.
  test('a search with ? # % / \\, spaces or non-ASCII survives a chip, Enter, a reload and a copied link', async ({
    browser,
  }) => {
    test.setTimeout(120_000);
    const { context, page } = await adminContext(browser);
    const queries = ['O?Brien', 'a#b', '100%', '50%25', 'a/b', 'a\\b', 'Ann Lee', 'Zoë Ñúñez'];
    const decodedPath = (url: string) => decodeURIComponent(new URL(url).pathname);
    const expectFilter = async (on: Page, query: string, role: string | null, how: string) => {
      const why = `${how}: ${query}`;
      await expect(on.locator('#accounts-search'), why).toHaveValue(query);
      const chip = role === null ? '#accounts-chip-all' : `#accounts-chip-${role}`;
      await expect(on.locator(chip), why).toHaveAttribute('aria-current', 'page');
      // The address names the whole query, in the path: nothing of it has
      // become a query string or a fragment.
      await expect
        .poll(() => decodedPath(on.url()), { message: why })
        .toBe(`/admin/accounts${role === null ? '' : `/role/${role}`}/find/${query}`);
      const url = new URL(on.url());
      expect(url.search, why).toBe('');
      expect(url.hash, why).toBe('');
    };
    try {
      for (const query of queries) {
        // Applied by a chip.
        await gotoSettled(page, '/admin/accounts');
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await page.locator('#accounts-search').pressSequentially(query);
        // The chips carry the search once the server has the keystrokes.
        await expect
          .poll(async () => decodedPath(await hrefOf(page.locator('#accounts-chip-student'))))
          .toBe(`/admin/accounts/role/student/find/${query}`);
        await clickSettled(page, '#accounts-chip-student');
        await waitForDomQuiet(page);
        await expectFilter(page, query, 'student', 'after the chip');
        await page.reload();
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await waitForDomQuiet(page);
        await expectFilter(page, query, 'student', 'after a reload');

        // A copied link, in a tab of its own.
        const copied = await context.newPage();
        await gotoSettled(copied, page.url());
        await waitForDomQuiet(copied);
        await expectFilter(copied, query, 'student', 'from a copied link');
        await copied.close();

        // Applied by Enter in the search.
        await gotoSettled(page, '/admin/accounts');
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await page.locator('#accounts-search').pressSequentially(query);
        await page.locator('#accounts-search').press('Enter');
        await waitForDomQuiet(page);
        await expectFilter(page, query, null, 'after Enter');
        await page.reload();
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        await waitForDomQuiet(page);
        await expectFilter(page, query, null, 'after Enter and a reload');
      }
    } finally {
      await context.close();
    }
  });

  // Without JavaScript the footer's theme switch is a link through
  // /theme/<choice>?return=<this page>; its redirect used to write the path
  // back raw, so on a search for "O?Brien" it landed on a search for "O",
  // and a '\\' or a space sent the visitor home.
  test('without JavaScript, the theme switch comes back to the same search', async ({ browser }) => {
    const { context, page } = await adminContext(browser, false);
    try {
      for (const query of ['O?Brien', 'a\\b', 'Ann Lee']) {
        await gotoSettled(page, `/admin/accounts/find/${encodeURIComponent(query)}`);
        await expect(page.locator('#accounts-search')).toHaveValue(query);
        await page.locator('.theme-switch [data-theme-choice="dark"]').click();
        await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark');
        expect(decodeURIComponent(new URL(page.url()).pathname), query).toBe(`/admin/accounts/find/${query}`);
        expect(new URL(page.url()).search, query).toBe('');
        await expect(page.locator('#accounts-search')).toHaveValue(query);
        await page.locator('.theme-switch [data-theme-choice="auto"]').click();
      }
    } finally {
      await context.close();
    }
  });

  test('the delete page with scripts waits for the username, and the server refuses a forged press', async ({
    browser,
  }) => {
    const { context, page } = await adminContext(browser);
    const username = `${PREFIX}forged`;
    try {
      await createAccount(page, username, 'Forged Press', 'Student');
      const id = await accountId(page, username);
      await gotoSettled(page, `/admin/accounts/${id}/delete`);
      const action = page.locator('#delete-account-action');
      const typed = page.locator('#delete-account-typed');
      // In place, drawn enabled for a browser without scripts: confirm.js
      // disables it as soon as it runs, before anything is typed.
      await expect(page.locator('#delete-account-question')).toHaveText('Delete this account?');
      await expect(action).toBeDisabled();
      await typed.fill(username.toUpperCase());
      await expect(action).toBeDisabled();
      await typed.fill(username);
      await expect(action).toBeEnabled();

      // A forged press: the wrong text sent past the disabled button. The
      // server's own check refuses it and keeps the account.
      await typed.fill(username.toUpperCase());
      await expect(action).toBeDisabled();
      await action.evaluate((button) => button.removeAttribute('disabled'));
      await clickSettled(page, action);
      await expect(page.locator('#delete-account-typed-error')).toHaveText('What you typed does not match.');
      await expect(page.locator('#delete-account-typed')).toHaveAttribute('aria-invalid', 'true');
      // What to type is said once, by the field's label, not by its error too.
      await expect(page.getByText(`Type ${username} to confirm.`, { exact: true })).toHaveCount(1);
      expect(await accountId(page, username)).not.toBeNull();

      await gotoSettled(page, `/admin/accounts/${id}/delete`);
      await page.locator('#delete-account-typed').fill(username);
      await clickSettled(page, '#delete-account-action');
      await expect(manageStatus(page)).toContainText(`Deleted the account '${username}'.`);
      expect(await accountId(page, username)).toBeNull();
    } finally {
      await deleteAccountIfPresent(page, username);
      await context.close();
    }
  });

  test('Manage changes a role in the popup, and Delete account… confirms, removes the row and returns focus', async ({
    browser,
  }) => {
    const { context, page } = await adminContext(browser);
    const username = `${PREFIX}ben`;
    try {
      await createAccount(page, username, 'Ben Tarrow', 'Student');
      await openManagePopup(page, username);
      await expect(page.locator('#account-dialog-title')).toHaveText('Ben Tarrow');
      await expect(page.locator('#account-delete-sentence')).toHaveText(
        'Removes the account, its sign-in, its task assignments and its attendance record.',
      );

      const id = (await accountRow(page, username).getAttribute('id'))!.slice('account-row-'.length);
      await setForm(page, [[`#role-select-${id}`, { option: 'Mentor' }]]);
      await clickSettled(page, `#apply-role-${id}`);
      await expect(manageStatus(page)).toContainText(`Changed the role for '${username}' to Mentor.`);
      await expect(accountRow(page, username).locator('.role-badge')).toHaveText('Mentor');
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();

      // The question opens over Manage: two open popups, Manage unchanged
      // beneath, the safe button focused, and the action waiting for the
      // username (confirm.js).
      const confirm = page.locator(ACCOUNT_CONFIRM);
      const action = page.locator('#delete-account-action');
      const typed = page.locator('#delete-account-typed');
      await clickSettled(page, `#delete-user-${id}`);
      await expect(confirm).toBeVisible();
      await expect(page.locator('dialog[open]')).toHaveCount(2);
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await expect(page.locator('#account-dialog-title')).toHaveText('Ben Tarrow');
      await expect(page.locator('#account-confirm-title')).toHaveText('Delete this account?');
      await expect(confirm.locator('.confirm-explanation')).toContainText(`Delete Ben Tarrow (${username})?`);
      await expect(confirm.locator('label[for="delete-account-typed"]')).toHaveText(`Type ${username} to confirm.`);
      await expect(page.locator('#delete-account-safe')).toBeFocused();
      await expect(action).toBeDisabled();

      // Cancel closes only the question, and focus returns to its opener.
      await clickSettled(page, '#delete-account-safe');
      await expect(confirm).toHaveCount(0);
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await expect(page.locator(`#delete-user-${id}`)).toBeFocused();
      await expect(accountRow(page, username)).toHaveCount(1);

      // Escape too, and only the question.
      await clickSettled(page, `#delete-user-${id}`);
      await expect(confirm).toBeVisible();
      await page.keyboard.press('Escape');
      await expect(confirm).toHaveCount(0);
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await expect(page.locator(`#delete-user-${id}`)).toBeFocused();

      await clickSettled(page, `#delete-user-${id}`);
      await expect(page.locator('#delete-account-safe')).toBeFocused();
      await expect(action).toBeDisabled();
      // Case matters, and so does every inner character.
      await typed.fill(username.toUpperCase());
      await expect(action).toBeDisabled();
      await typed.fill(`${username}x`);
      await expect(action).toBeDisabled();
      // Surrounding spaces do not.
      await typed.fill(` ${username} `);
      await expect(action).toBeEnabled();
      await typed.fill('');
      await expect(action).toBeDisabled();
      await typed.fill(username);
      await expect(action).toBeEnabled();
      await clickSettled(page, action);

      await expect(confirm).toHaveCount(0);
      await expect(page.locator(ACCOUNT_DIALOG)).toHaveCount(0);
      await expectToast(page, `Deleted the account '${username}'.`);
      await expect(accountRow(page, username)).toHaveCount(0);
      await expect(page.locator('#accounts-search')).toBeFocused();
    } finally {
      await deleteAccountIfPresent(page, username);
      await context.close();
    }
  });

  test('acting on an account someone else deleted says so, refreshes the table and focuses the status', async ({
    browser,
  }) => {
    const { context, page } = await adminContext(browser);
    const other = await adminContext(browser);
    const username = `${PREFIX}gone`;
    try {
      await createAccount(page, username, 'Gone Soon', 'Student');
      await openManagePopup(page, username);
      // Manage stays as it was drawn, as before its next tick: the press
      // below is what finds the account gone.
      await holdLiveTicks(page);
      const id = (await accountRow(page, username).getAttribute('id'))!.slice('account-row-'.length);

      await deleteAccountIfPresent(other.page, username);

      await clickSettled(page, `#new-claim-link-${id}`);
      await expect(page.locator('#accounts-summary')).toHaveText('That account no longer exists.');
      await expect(page.locator(ACCOUNT_DIALOG)).toHaveCount(0);
      await expect(accountRow(page, username)).toHaveCount(0);
      await expect(page.locator('#accounts-summary')).toBeFocused();
    } finally {
      await deleteAccountIfPresent(page, username);
      await other.context.close();
      await context.close();
    }
  });

  // The edit_attendance grant (attendance spec §1): admin-only, for coaches
  // and admins only, and pressed here with JavaScript OFF too, because a
  // coach's school laptop may have it off and the control must still work.
  test('an admin grants a coach attendance editing, with and without JavaScript, and a coach sees no grant control', async ({
    browser,
  }) => {
    test.setTimeout(90_000);
    const coach = { username: `${PREFIX}coach`, password: 'northtown-accounts-coach' };
    const { context, page: admin } = await adminContext(browser);
    try {
      const claim = await createAccount(admin, coach.username, coach.username, 'Coach');

      // In the popup: not yet granted, and the control is there.
      await openManagePopup(admin, coach.username);
      const attendanceSwitch = admin.locator(`${ACCOUNT_DIALOG} [id^="attendance-editor-switch-"]`);
      await expect(attendanceSwitch).not.toBeChecked();
      await expect(attendanceSwitch).toHaveAccessibleName('Attendance editing');
      await expect(accountRow(admin, coach.username).locator('.account-attendance')).toHaveText('View only');

      // Granted from a browser with scripting off: the Manage page.
      const plain = await adminContext(browser, false);
      try {
        const id = await openManagePage(plain.page, coach.username);
        await clickSettled(plain.page, `#attendance-editor-${id}`);
        await expect(manageStatus(plain.page)).toContainText(`'${coach.username}' can now edit attendance.`);
        await expect(plain.page.locator(`#attendance-editor-state-${id}`)).toHaveText('Yes');
      } finally {
        await plain.context.close();
      }

      // It stuck: the table says so, and the popup offers removal.
      await gotoSettled(admin, `/admin/accounts/find/${coach.username}`);
      await expect(accountRow(admin, coach.username).locator('.account-attendance')).toHaveText('Can correct');
      await openManagePopup(admin, coach.username);
      await expect(admin.locator(`${ACCOUNT_DIALOG} [id^="attendance-editor-switch-"]`)).toBeChecked();

      // The coach holds manage_users and sees the table, but no grant control
      // in any Manage — not even their own, granted, one.
      const coachContext = await browser.newContext();
      try {
        const coachPage = await coachContext.newPage();
        await claimAccount(coachPage, claim, coach.password);
        await signIn(coachPage, coach);
        await expect(coachPage.getByRole('link', { name: 'Site admin' })).toBeVisible();
        await openManagePopup(coachPage, coach.username);
        await expect(coachPage.locator('.attendance-editor')).toHaveCount(0);
        await expect(coachPage.locator('.account-manage-grant-state')).toHaveCount(0);
      } finally {
        await coachContext.close();
      }
    } finally {
      await deleteAccountIfPresent(admin, coach.username);
      await context.close();
    }
  });

  // The attendance number (attendance spec §1-2): a coach holding
  // edit_attendance sets one in a student's Manage — with JavaScript off, as
  // a school laptop may have it — and the admin, who has not granted it to
  // themselves, sees no number field at all.
  test('an attendance editor assigns a number to a student, and someone without the grant sees no number field', async ({
    browser,
  }) => {
    test.setTimeout(120_000);
    const coach = { username: `${PREFIX}number-coach`, password: 'northtown-accounts-number' };
    const student = `${PREFIX}numbered`;
    const number = '404180';
    const { context, page: admin } = await adminContext(browser);
    try {
      const coachClaim = await createAccount(admin, coach.username, coach.username, 'Coach');
      await createAccount(admin, student, student, 'Student');
      const coachId = await openManagePage(admin, coach.username);
      await clickSettled(admin, `#attendance-editor-switch-${coachId}`);
      await expect(manageStatus(admin)).toContainText(`'${coach.username}' can now edit attendance.`);

      // The admin holds no grant of their own: no number field.
      await openManagePopup(admin, student);
      await expect(admin.locator('.attendance-number')).toHaveCount(0);

      const coachContext = await browser.newContext();
      try {
        const coachPage = await coachContext.newPage();
        await claimAccount(coachPage, coachClaim, coach.password);
        await signIn(coachPage, coach);
        // For the student, and for no other kind of account.
        await openManagePopup(coachPage, student);
        await expect(coachPage.locator(`${ACCOUNT_DIALOG} input.attendance-number`)).toHaveValue('');
        await openManagePopup(coachPage, coach.username);
        await expect(coachPage.locator('.attendance-number')).toHaveCount(0);

        const unscripted = await browser.newContext({
          javaScriptEnabled: false,
          storageState: await coachContext.storageState(),
        });
        markUnscripted(unscripted);
        try {
          const page = await unscripted.newPage();
          const id = await openManagePage(page, student);
          await page.locator(`#attendance-number-${id}`).fill(number);
          await clickSettled(page, `#attendance-number-save-${id}`);
          await expect(manageStatus(page)).toContainText(`'${student}' now has attendance number ${number}.`);
          await expect(page.locator(`#attendance-number-${id}`)).toHaveValue(number);
        } finally {
          await unscripted.close();
        }

        // It stuck, in the popup and in the table.
        await openManagePopup(coachPage, student);
        await expect(coachPage.locator(`${ACCOUNT_DIALOG} input.attendance-number`)).toHaveValue(number);
        await expect(accountRow(coachPage, student).locator('.account-number')).toHaveText(number);
      } finally {
        await coachContext.close();
      }
    } finally {
      // The student's number and roster rows go with the student
      // (attendance_db::purge_user).
      await deleteAccountIfPresent(admin, student);
      await deleteAccountIfPresent(admin, coach.username);
      await context.close();
    }
  });

  // The Manage popup's controls sit on one grid (admin polish spec §2): every
  // button in one column, and the permission rows read Yes / No.
  test('Manage buttons share one column, and permission rows say Yes or No', async ({ browser }) => {
    test.setTimeout(120_000);
    const coach = { username: `${PREFIX}grid-coach`, password: 'northtown-accounts-grid' };
    const student = `${PREFIX}grid-student`;
    const { context, page: admin } = await adminContext(browser);
    const column = async (page: Page) => {
      const xs = await page.locator(`${ACCOUNT_DIALOG} .account-manage-controls button:not([data-help-button])`).evaluateAll((els) =>
        els.map((el) => el.getBoundingClientRect().x),
      );
      expect(xs.length).toBeGreaterThanOrEqual(2);
      return xs;
    };
    try {
      await admin.setViewportSize({ width: 1280, height: 900 });
      const coachClaim = await createAccount(admin, coach.username, coach.username, 'Coach');
      await createAccount(admin, student, student, 'Student');
      const coachId = await openManagePage(admin, coach.username);
      await clickSettled(admin, `#attendance-editor-switch-${coachId}`);
      // Wait for the grant to be saved: moving on at once can leave the press
      // unanswered, and the coach then signs in without the number row.
      await expect(manageStatus(admin)).toContainText(`'${coach.username}' can now edit attendance.`);

      // A coach target seen by the admin: role and attendance editing.
      await openManagePopup(admin, coach.username);
      const coachXs = await column(admin);
      for (const x of coachXs) expect(Math.abs(x - coachXs[0])).toBeLessThanOrEqual(1);

      // A student seen by an attendance-editing coach: the display name, role,
      // number, drafting, photos, their own name and the task grant.
      const coachContext = await browser.newContext();
      try {
        const coachPage = await coachContext.newPage();
        await coachPage.setViewportSize({ width: 1280, height: 900 });
        await claimAccount(coachPage, coachClaim, coach.password);
        await signIn(coachPage, coach);
        await openManagePopup(coachPage, student);
        await expect(coachPage.locator(`${ACCOUNT_DIALOG} .account-manage-controls button:not([data-help-button])`)).toHaveCount(3);
        const xs = await column(coachPage);
        expect(xs.length).toBe(3);
        for (const x of xs) expect(Math.abs(x - xs[0])).toBeLessThanOrEqual(1);
        await expect(coachPage.locator(`${ACCOUNT_DIALOG} h3`, { hasText: 'Permissions' })).toBeVisible();

        const studentId = await coachPage
          .locator(`${ACCOUNT_DIALOG} [id^="content-drafter-switch-"]`)
          .getAttribute('id')
          .then((id) => id!.replace('content-drafter-switch-', ''));
        const drafting = coachPage.locator(`#content-drafter-switch-${studentId}`);
        const photos = coachPage.locator(`#photo-uploader-switch-${studentId}`);
        await expect(drafting).not.toBeChecked();
        await expect(photos).not.toBeChecked();
        await expect(photos).toBeEnabled();
        await clickSettled(coachPage, drafting);
        // Drafting is on, and uploading follows: on, disabled, with its reason.
        await expect(coachPage.locator(`#content-drafter-switch-${studentId}`)).toBeChecked();
        await expect(coachPage.locator(`#content-drafter-switch-${studentId}`)).toBeFocused();
        await expect(photos).toBeChecked();
        await expect(photos).toBeDisabled();
        await expect(photos).toHaveAccessibleName('Uploading photos');
        await expect(photos).toHaveAccessibleDescription('Included with drafting');
        await expect(coachPage.locator(`${ACCOUNT_DIALOG} .account-manage-controls button:not([data-help-button])`)).toHaveCount(3);
        // And off again: uploading is its own switch once more.
        await clickSettled(coachPage, drafting);
        await expect(coachPage.locator(`#content-drafter-switch-${studentId}`)).not.toBeChecked();
        await expect(photos).toBeEnabled();
        await expect(photos).not.toBeChecked();
      } finally {
        await coachContext.close();
      }
    } finally {
      await deleteAccountIfPresent(admin, student);
      await deleteAccountIfPresent(admin, coach.username);
      await context.close();
    }
  });

  // The two permissions of display names and the task grant: "Allow changing
  // their own name" (Yes for a new account, never on one's own) and "Allow
  // creating, assigning and archiving tasks" (No, a student or mentor only),
  // each given and removed with JavaScript and without.
  test('Manage shows the name and task permissions, and Allow and Remove work with and without JavaScript', async ({
    browser,
  }) => {
    test.setTimeout(120_000);
    const student = `${PREFIX}perm-student`;
    const parent = `${PREFIX}perm-parent`;
    const { context, page: admin } = await adminContext(browser);
    try {
      await createAccount(admin, student, student, 'Student');
      await createAccount(admin, parent, parent, 'Parent');

      await openManagePopup(admin, student);
      const id = (await accountRow(admin, student).getAttribute('id'))!.slice('account-row-'.length);
      await expect(admin.locator(`#name-self-service-switch-${id}`)).toBeChecked();
      await expect(admin.locator(`#name-self-service-switch-${id}`)).toHaveAccessibleName('Changing their own name');
      await expect(admin.locator(`#task-creator-switch-${id}`)).not.toBeChecked();
      await expect(admin.locator(`#task-creator-switch-${id}`)).toHaveAccessibleName(
        'Creating, assigning and archiving tasks',
      );
      await clickSettled(admin, `#task-creator-switch-${id}`);
      await expect(manageStatus(admin)).toContainText(`'${student}' can now create, assign and archive tasks.`);
      await expect(admin.locator(`#task-creator-switch-${id}`)).toBeChecked();
      await expect(admin.locator(`#task-creator-switch-${id}`)).toBeFocused();

      // A parent has the name row and no task row.
      await openManagePopup(admin, parent);
      await expect(admin.locator(`${ACCOUNT_DIALOG} [id^="name-self-service-switch-"]`)).toBeChecked();
      await expect(admin.locator(`${ACCOUNT_DIALOG} [id^="task-creator-"]`)).toHaveCount(0);

      // Without JavaScript: the Manage page's own buttons.
      const plain = await adminContext(browser, false);
      try {
        await openManagePage(plain.page, student);
        await clickSettled(plain.page, `#task-creator-${id}`);
        await expect(manageStatus(plain.page)).toContainText(`'${student}' can no longer create, assign and archive tasks.`);
        await expect(plain.page.locator(`#task-creator-state-${id}`)).toHaveText('No');
        await clickSettled(plain.page, `#name-self-service-${id}`);
        await expect(manageStatus(plain.page)).toContainText(`'${student}' can no longer change their own name.`);
        await expect(plain.page.locator(`#name-self-service-state-${id}`)).toHaveText('No');
      } finally {
        await plain.context.close();
      }

      // Never on one's own account.
      await openManagePopup(admin, accountsAdminCredentials.username);
      await expect(admin.locator(`${ACCOUNT_DIALOG} [id^="name-self-service-"]`)).toHaveCount(0);
    } finally {
      await deleteAccountIfPresent(admin, student);
      await deleteAccountIfPresent(admin, parent);
      await context.close();
    }
  });

  // A confirmation the server says while Manage is open is heard: the live
  // region's words are written only while it sits inside the open popup (never
  // in the page the modal popup makes inert), and the region is never put in
  // place already holding words (a region that arrives with its text is often
  // not read). Recorded by an observer made before any of the page's scripts,
  // so it sees each change before toast.js moves anything.
  test('a server toast raised in Manage is said inside the popup, and its X leaves Manage open', async ({ browser }) => {
    test.setTimeout(90_000);
    const student = `${PREFIX}toast-student`;
    const { context, page: admin } = await adminContext(browser);
    await admin.addInitScript(() => {
      type entry = { what: string; text: string; inert: boolean; inDialog: boolean };
      const w = window as unknown as { __liveLog: entry[]; __liveLogOn: boolean };
      w.__liveLog = [];
      w.__liveLogOn = false;
      const record = (what: string) => {
        const live = document.getElementById('toasts-live');
        if (!live) return;
        const modals = Array.from(document.querySelectorAll('dialog[open]')).filter((d) => d.matches(':modal'));
        const tops = modals.filter((d) => !modals.some((o) => o !== d && d.contains(o)));
        w.__liveLog.push({
          what,
          text: live.textContent ?? '',
          inert: modals.length > 0 && !tops.some((d) => d.contains(live)),
          inDialog: live.closest('dialog[open]') !== null,
        });
      };
      new MutationObserver((records) => {
        if (!w.__liveLogOn) return;
        const live = document.getElementById('toasts-live');
        if (!live) return;
        for (const r of records) {
          if (r.target === live || live.contains(r.target)) record('text');
          else if (Array.from(r.addedNodes).some((n) => n === live || (n instanceof Element && n.contains(live))))
            record('placed');
        }
      }).observe(document, { subtree: true, childList: true, characterData: true });
    });
    try {
      await createAccount(admin, student, student, 'Student');
      await openManagePopup(admin, student);
      const id = (await accountRow(admin, student).getAttribute('id'))!.slice('account-row-'.length);
      const sw = admin.locator(`${ACCOUNT_DIALOG} #task-creator-switch-${id}`);
      await expect(sw).not.toBeChecked();
      await admin.evaluate(() => {
        (window as unknown as { __liveLogOn: boolean }).__liveLogOn = true;
      });
      await clickSettled(admin, sw);
      const words = `'${student}' can now create, assign and archive tasks.`;
      await expectToast(admin, words);
      const log = await admin.evaluate(
        () =>
          (window as unknown as { __liveLog: { what: string; text: string; inert: boolean; inDialog: boolean }[] })
            .__liveLog,
      );
      // The words were written, inside the popup and not inert.
      const said = log.filter((e) => e.what === 'text' && e.text.trim() !== '');
      expect(said.map((e) => e.text.trim())).toContain(words);
      for (const e of said) expect(e, JSON.stringify(log)).toMatchObject({ inert: false, inDialog: true });
      // Every placement found the region empty.
      for (const e of log.filter((x) => x.what === 'placed')) expect(e.text, JSON.stringify(log)).toBe('');

      // The toast's X (review I4): the toast goes, Manage stays open, and the
      // focus stays in Manage rather than falling to <body>.
      await sw.focus();
      const x = toastContaining(admin, words).getByRole('button', { name: 'Dismiss notification' });
      await x.click();
      await expect(toastContaining(admin, words)).toHaveCount(0);
      await waitForDomQuiet(admin);
      await expect(admin.locator(ACCOUNT_DIALOG)).toBeVisible();
      expect(
        await admin.evaluate(() => {
          const active = document.activeElement;
          return active !== null && active !== document.body && active.closest('#account-dialog') !== null;
        }),
      ).toBe(true);
      await expect(sw).toBeFocused();
    } finally {
      await deleteAccountIfPresent(admin, student);
      await context.close();
    }
  });

  // The coach's override (accounts-names spec): Manage's "Change…" renames
  // anyone but oneself, whether or not they may rename themselves, over Manage
  // with JavaScript and in place without; Name history says who did it.
  test('a coach renames a student whose own permission is off, and the history shows it', async ({ browser }) => {
    test.setTimeout(150_000);
    const coach = { username: `${PREFIX}rename-coach`, password: 'northtown-accounts-rename' };
    const coachName = `Coach ${PREFIX}rename`;
    const student = `${PREFIX}rename-student`;
    const renamed = `Samwise ${PREFIX}rename`;
    const plainName = `Sam ${PREFIX}plain`;
    const { context, page: admin } = await adminContext(browser);
    const coachContext = await browser.newContext();
    try {
      const coachClaim = await createAccount(admin, coach.username, coachName, 'Coach');
      await createAccount(admin, student, student, 'Student');
      const id = await openManagePage(admin, student);
      await clickSettled(admin, `#name-self-service-switch-${id}`);
      await expect(admin.locator(`#name-self-service-switch-${id}`)).not.toBeChecked();
      await expect(admin.locator('#manage-name-history-empty')).toHaveText('No changes.');

      const page = await coachContext.newPage();
      await claimAccount(page, coachClaim, coach.password);
      await signIn(page, coach);
      await openManagePopup(page, student);
      await expect(page.locator(`#manage-name-value-${id}`)).toHaveText(student);
      const change = page.locator(`${ACCOUNT_DIALOG} #manage-name-open-${id}`);
      await expect(change).toHaveAccessibleName('Change… display name');
      await clickSettled(page, change);
      const names = page.locator('dialog#account-name-dialog[open]');
      await expect(names).toBeVisible();
      await expect(page.locator('dialog[open]')).toHaveCount(2);
      await expect(page.locator('#manage-name-field')).toHaveValue(student);
      await expect(page.locator('#manage-name-field')).toBeFocused();
      await page.locator('#manage-name-field').fill(renamed);
      await clickSettled(page, '#manage-name-save');

      await expect(names).toHaveCount(0);
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await expect(manageStatus(page)).toContainText(`Changed the display name for '${student}' to ${renamed}.`);
      await expect(page.locator(`#manage-name-value-${id}`)).toHaveText(renamed);
      await expect(page.locator(`${ACCOUNT_DIALOG} #manage-name-open-${id}`)).toBeFocused();
      await expect(page.locator('#account-dialog-title')).toHaveText(renamed);
      const rows = page.locator('#manage-name-history-list li');
      await expect(rows).toHaveCount(1);
      await expect(rows.first()).toHaveText(new RegExp(`^“${student}” → “${renamed}”, by ${coachName}, .+`));

      // Without JavaScript: the page's Change… is a page of its own.
      const plain = await adminContext(browser, false);
      try {
        await openManagePage(plain.page, student);
        await plain.page.locator(`#manage-name-open-${id}`).click();
        await expect(plain.page).toHaveURL(new RegExp(`/admin/accounts/${id}/name$`));
        await setForm(plain.page, [['#manage-name-field', plainName]]);
        await clickSettled(plain.page, '#manage-name-save');
        await expect(manageStatus(plain.page)).toContainText(`Changed the display name for '${student}' to ${plainName}.`);
        await expect(plain.page.locator('#account-manage-heading')).toHaveText(plainName);
        await expect(plain.page.locator('#manage-name-history-list li')).toHaveCount(2);
        await expect(plain.page.locator('#manage-name-history-list li').first()).toHaveText(
          new RegExp(`^“${renamed}” → “${plainName}”, by ${accountsAdminCredentials.username}, .+`),
        );
      } finally {
        await plain.context.close();
      }

      // Never on one's own account.
      await openManagePopup(page, coach.username);
      await expect(page.locator(`${ACCOUNT_DIALOG} [id^="manage-name-value-"]`)).toHaveText(coachName);
      await expect(page.locator(`${ACCOUNT_DIALOG} [id^="manage-name-open-"]`)).toHaveCount(0);
    } finally {
      await coachContext.close();
      await deleteAccountIfPresent(admin, student);
      await deleteAccountIfPresent(admin, coach.username);
      await context.close();
    }
  });

  // A Manage name form opened before the member was renamed: sending back the
  // name it was drawn with is refused once, showing the new name, and Save
  // is clean (it holds what is stored) until the same name is typed again,
  // which is a choice and saves.
  test('putting back a name changed since the form opened is told once, then saved', async ({ browser }) => {
    test.setTimeout(120_000);
    const student = `${PREFIX}putback`;
    const alice = `Alice ${PREFIX}putback`;
    const bob = `Bob ${PREFIX}putback`;
    const { context, page } = await adminContext(browser);
    const plain = await adminContext(browser, false);
    try {
      await createAccount(page, student, alice, 'Student');
      await openManagePopup(page, student);
      await clickSettled(page, `${ACCOUNT_DIALOG} [id^="manage-name-open-"]`);
      const field = page.locator('#manage-name-field');
      const save = page.locator('#manage-name-save');
      await expect(field).toHaveValue(alice);

      // Renamed meanwhile, elsewhere.
      const id = await openManagePage(plain.page, student);
      await gotoSettled(plain.page, `/admin/accounts/${id}/name`);
      await setForm(plain.page, [['#manage-name-field', bob]]);
      await clickSettled(plain.page, '#manage-name-save');
      await expect(manageStatus(plain.page)).toContainText(`to ${bob}.`);

      // The field still says Alice: Enter sends it.
      await field.press('Enter');
      await expect(page.locator('#manage-name-summary')).toHaveText(
        `This name was changed to ${bob} since you opened the form.`,
      );
      await expect(field).toHaveValue(bob);
      // The field holds what is stored: nothing to save until a name is typed.
      await expect(save).toBeDisabled();
      await field.fill(alice);
      await expect(save).toBeEnabled();
      await clickSettled(page, save);

      await expect(page.locator('dialog#account-name-dialog[open]')).toHaveCount(0);
      await expect(page.locator(`#manage-name-value-${id}`)).toHaveText(alice);
      await expect(page.locator('#manage-name-history-list li').first()).toHaveText(
        new RegExp(`^“${bob}” → “${alice}”, by ${accountsAdminCredentials.username}, .+`),
      );
    } finally {
      await plain.context.close();
      await deleteAccountIfPresent(page, student);
      await context.close();
    }
  });

  // A name form's Save finding the account deleted meanwhile closes the name
  // popup, has Manage say the account is gone, and puts focus on the status.
  test('saving a name for an account deleted meanwhile closes the popups and focuses the summary', async ({
    browser,
  }) => {
    test.setTimeout(90_000);
    const username = `${PREFIX}name-gone`;
    const { context, page } = await adminContext(browser);
    const other = await adminContext(browser);
    try {
      await createAccount(page, username, 'Name Gone', 'Student');
      await openManagePopup(page, username);
      await clickSettled(page, `${ACCOUNT_DIALOG} [id^="manage-name-open-"]`);
      await expect(page.locator('dialog#account-name-dialog[open]')).toBeVisible();
      await page.locator('#manage-name-field').fill('Name Went');

      await deleteAccountIfPresent(other.page, username);

      await clickSettled(page, '#manage-name-save');
      await expect(page.locator('dialog#account-name-dialog[open]')).toHaveCount(0);
      await expect(page.locator(ACCOUNT_DIALOG)).toHaveCount(0);
      await expect(page.locator('#accounts-summary')).toHaveText('That account no longer exists.');
      await expect(accountRow(page, username)).toHaveCount(0);
      await expect(page.locator('#accounts-summary')).toBeFocused();
    } finally {
      await deleteAccountIfPresent(page, username);
      await other.context.close();
      await context.close();
    }
  });

  // Review Focus 1: two coaches' tabs save the same new name for two accounts
  // at once. The unique index answers inside the write, so exactly one wins
  // and the other is told, in its own popup, with its typing kept.
  test('two tabs racing the same new name for two accounts: the second is told it is in use', async ({ browser }) => {
    test.setTimeout(120_000);
    const first = `${PREFIX}race-a`;
    const second = `${PREFIX}race-b`;
    const contested = `Racer ${PREFIX}name`;
    const { context, page: one } = await adminContext(browser);
    try {
      await createAccount(one, first, first, 'Student');
      await createAccount(one, second, second, 'Student');
      const two = await context.newPage();
      const open = async (page: Page, username: string) => {
        await openManagePopup(page, username);
        await clickSettled(page, `${ACCOUNT_DIALOG} [id^="manage-name-open-"]`);
        await expect(page.locator('dialog#account-name-dialog[open]')).toBeVisible();
        await page.locator('#manage-name-field').fill(contested);
      };
      await open(one, first);
      await open(two, second);

      await Promise.all([one.locator('#manage-name-save').click(), two.locator('#manage-name-save').click()]);

      const outcome = async (page: Page) => {
        const refused = page.locator('#manage-name-summary', {
          hasText: 'That name is already in use. Choose another.',
        });
        const saved = toastContaining(page, `to ${contested}.`);
        await expect(refused.or(saved)).toBeVisible();
        return (await refused.isVisible()) ? 'refused' : 'saved';
      };
      const results = [await outcome(one), await outcome(two)].sort();
      expect(results).toEqual(['refused', 'saved']);
      for (const page of [one, two]) {
        if ((await page.locator('dialog#account-name-dialog[open]').count()) > 0) {
          await expect(page.locator('#manage-name-field')).toHaveValue(contested);
        }
      }
    } finally {
      await deleteAccountIfPresent(one, first);
      await deleteAccountIfPresent(one, second);
      await context.close();
    }
  });

  // Save number follows the number row (admin polish spec §3): disabled on a
  // clean row, enabled once the number is typed, "Saved ✓" after a save.
  test('Save number is disabled until the number changes', async ({ browser }) => {
    test.setTimeout(120_000);
    const coach = { username: `${PREFIX}save-number-coach`, password: 'northtown-accounts-save-number' };
    const student = `${PREFIX}save-number-student`;
    const { context, page: admin } = await adminContext(browser);
    try {
      const coachClaim = await createAccount(admin, coach.username, coach.username, 'Coach');
      await createAccount(admin, student, student, 'Student');
      const coachId = await openManagePage(admin, coach.username);
      await clickSettled(admin, `#attendance-editor-switch-${coachId}`);
      await expect(manageStatus(admin)).toContainText(`'${coach.username}' can now edit attendance.`);

      const coachContext = await browser.newContext();
      try {
        const page = await coachContext.newPage();
        await claimAccount(page, coachClaim, coach.password);
        await signIn(page, coach);
        await openManagePopup(page, student);
        await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
        const input = page.locator(`${ACCOUNT_DIALOG} input.attendance-number`);
        const id = (await input.getAttribute('id'))!.replace('attendance-number-', '');
        const save = page.locator(`#attendance-number-save-${id}`);
        await expect(page.locator(`${ACCOUNT_DIALOG} #attendance-number-form-${id}`)).toHaveCount(1);
        await expect(save).toBeDisabled();
        await expect(save).toHaveText('Save number');

        // On a wide screen the label (with its circled "?"), the field and Save
        // number are one row, centered on one line (forms polish, Accounts).
        await page.setViewportSize({ width: 1280, height: 900 });
        const label = page.locator(`${ACCOUNT_DIALOG} label[for="attendance-number-${id}"]`);
        const help = page.locator(`#attendance-number-${id}-help-button`);
        await expect(help).toBeVisible();
        await expect(input).toHaveAttribute('aria-describedby', `attendance-number-${id}-help-text`);
        const middle = async (l: Locator) => {
          const b = (await l.boundingBox())!;
          return b.y + b.height / 2;
        };
        const line = await middle(input);
        for (const [what, l] of [
          ['label', label],
          ['help', help],
          ['Save number', save],
        ] as const) {
          expect(Math.abs((await middle(l)) - line), `${what} centered on the field's line`).toBeLessThanOrEqual(2);
        }
        const labelBox = (await label.boundingBox())!;
        const inputBox = (await input.boundingBox())!;
        const saveBox = (await save.boundingBox())!;
        expect(labelBox.x + labelBox.width).toBeLessThanOrEqual(inputBox.x);
        expect(inputBox.x + inputBox.width).toBeLessThanOrEqual(saveBox.x);

        await input.pressSequentially('404190');
        await expect(save).toBeEnabled();
        await expect(save).toHaveText('Save number');
        await clickSettled(page, save);
        await expect(manageStatus(page)).toContainText(`'${student}' now has attendance number 404190.`);
        await expect(save).toHaveText('Saved ✓');
        await expect(save).toBeDisabled();
        // Focus left the disabled button for the number, never <body>.
        await expect(page.locator(`#attendance-number-${id}`)).toBeFocused();

        await input.pressSequentially('0');
        await expect(save).toBeEnabled();
        await expect(save).toHaveText('Save number');
      } finally {
        await coachContext.close();
      }
    } finally {
      await deleteAccountIfPresent(admin, student);
      await deleteAccountIfPresent(admin, coach.username);
      await context.close();
    }
  });

  // How an account signs in (spec 2026-12-08-google-sign-in, "Manage"): read
  // from the account as stored, in the popup and on the page. The Google
  // values are google-sign-in.spec.ts's and, with Google off,
  // glance-empty.spec.ts's.
  // Students have no email address (spec 2026-12-09-students-no-email): a
  // Student's line in Manage says nothing about one, while a mentor without
  // one still reads "No email address", and a role change moves between them.
  test('Manage names no email state for a Student, and "No email address" for a mentor without one', async ({
    browser,
  }) => {
    const { context, page } = await adminContext(browser);
    const username = `${PREFIX}nell`;
    try {
      await deleteAccountIfPresent(page, username);
      await createAccount(page, username, 'Nell Ward', 'Student');
      const id = await openManagePage(page, username);
      const meta = page.locator('#account-manage-meta');
      await expect(meta).toHaveText(new RegExp(`^${username} · Student · Set up: Not yet`));
      await expect(meta).not.toContainText('email address');
      await expect(meta).not.toContainText('onfirmed');

      await setForm(page, [[`#role-select-${id}`, { option: 'Mentor' }]]);
      await clickSettled(page, `#apply-role-${id}`);
      await expect(manageStatus(page)).toContainText(`Changed the role for '${username}' to Mentor.`);
      await gotoSettled(page, `/admin/accounts/${id}`);
      await expect(meta).toHaveText(new RegExp(`^${username} · Mentor · Set up: Not yet.* · No email address$`));
    } finally {
      await deleteAccountIfPresent(page, username);
      await context.close();
    }
  });

  test('Manage says how an account signs in: Not set up, then Password', async ({ browser }) => {
    const { context, page } = await adminContext(browser);
    const member = `${PREFIX}signs-in`;
    try {
      const claim = await createAccount(page, member, 'Signs In Member', 'Student');
      await openManagePopup(page, member);
      await expect(page.locator(`${ACCOUNT_DIALOG} [id^="manage-signs-in-value-"]`)).toHaveText('Not set up');
      await expect(page.locator(`${ACCOUNT_DIALOG} .account-manage-label`, { hasText: 'Signs in with' })).toBeVisible();
      const holder = await browser.newContext();
      try {
        await claimAccount(await holder.newPage(), claim, 'northtown-signs-in-one');
      } finally {
        await holder.close();
      }
      const id = await openManagePage(page, member);
      await expect(page.locator(`#manage-signs-in-value-${id}`)).toHaveText('Password');
    } finally {
      await deleteAccountIfPresent(page, member);
      await context.close();
    }
  });

  test('a claimed account asks before a new claim link, and nobody mints one for themselves', async ({ browser }) => {
    const { context, page } = await adminContext(browser);
    const member = `${PREFIX}claimed`;
    try {
      const first = await createAccount(page, member, 'Claimed Member', 'Student');
      const holder = await browser.newContext();
      try {
        await claimAccount(await holder.newPage(), first, 'northtown-claimed-one');
      } finally {
        await holder.close();
      }

      const ask = async () => {
        await clickSettled(page, `${ACCOUNT_DIALOG} .new-claim-link`);
        // Over Manage, which keeps its heading and sections beneath.
        await expect(page.locator(ACCOUNT_CONFIRM)).toBeVisible();
        await expect(page.locator('dialog[open]')).toHaveCount(2);
        await expect(page.locator('#account-dialog-title')).toHaveText('Claimed Member');
        await expect(page.locator('#account-confirm-title')).toHaveText('Make a new claim link?');
        await expect(page.locator(`${ACCOUNT_CONFIRM} .confirm-explanation`)).toHaveText(
          `Anyone with this link can set a new password for Claimed Member (${member}) and sign them out ` +
            'everywhere. Their current password keeps working until then.',
        );
        await expect(page.locator('#account-claim-safe')).toBeFocused();
        await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link`)).toHaveCount(0);
      };

      // After a page load, not only after an Ajax link: the popup's
      // controls are the kind that break only then.
      await openManagePopup(page, member);
      await expect(page.locator(`${ACCOUNT_DIALOG} .new-claim-link`)).toHaveText('New claim link…');
      await ask();
      await clickSettled(page, '#account-claim-safe');
      await expect(page.locator(ACCOUNT_CONFIRM)).toHaveCount(0);
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await expect(page.locator(`${ACCOUNT_DIALOG} .new-claim-link`)).toBeFocused();
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link`)).toHaveCount(0);

      // Only the confirmation mints; focus lands on the new link.
      await ask();
      await clickSettled(page, '#account-claim-action');
      await expect(page.locator(ACCOUNT_CONFIRM)).toHaveCount(0);
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link`)).toContainText(CLAIM_LINK);
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link`)).toBeFocused();
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-qr svg[role="img"]`)).toBeVisible();

      // Confirmed in a toast raised as the stacked question closed: it is in
      // Manage's top layer (toast.js moves the area into the innermost open
      // popup), so it is drawn above Manage and its X is what a press there
      // reaches, without closing Manage or taking the focus.
      const said = toastContaining(page, `New claim link for '${member}'`);
      await expectToastContaining(page, `New claim link for '${member}'`);
      await expect(page.locator(`${ACCOUNT_DIALOG} #toasts`)).toHaveCount(1);
      const x = said.getByRole('button', { name: 'Dismiss notification' });
      const box = (await x.boundingBox())!;
      const hit = await page.evaluate(
        ({ x: px, y: py }) => document.elementFromPoint(px, py)?.closest('button')?.getAttribute('data-toast-action'),
        { x: box.x + box.width / 2, y: box.y + box.height / 2 },
      );
      expect(hit, 'the X is what a press there reaches').toBe('dismiss');
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link`)).toBeFocused();
      await x.click();
      await expect(said).toHaveCount(0);
      await expect(page.locator(ACCOUNT_DIALOG)).toBeVisible();
      await expect(page.locator(`${ACCOUNT_DIALOG} #claim-link`)).toBeFocused();

      // One's own row offers no link at all, and says where to go instead.
      await openManagePopup(page, accountsAdminCredentials.username);
      await expect(page.locator(`${ACCOUNT_DIALOG} .new-claim-link`)).toHaveCount(0);
      await expect(page.locator('#account-claim-own-note')).toHaveText('To change your own password, use My account.');
      expect(await hrefOf(page.locator('#account-claim-own-link'))).toMatch(/\/members$/);
    } finally {
      await deleteAccountIfPresent(page, member);
      await context.close();
    }
  });

  test('without JavaScript: search, chips, Manage, a new claim link, create and delete are pages', async ({
    browser,
  }) => {
    test.setTimeout(90_000);
    const member = `${PREFIX}nojs-member`;
    const made = `${PREFIX}nojs-made`;
    const { context, page } = await adminContext(browser, false);
    try {
      // Create, as a page.
      await gotoSettled(page, '/admin/accounts');
      expect(await hrefOf(page.locator('#accounts-create'))).toMatch(/\/admin\/accounts\/new$/);
      await clickSettled(page, '#accounts-create');
      await expect(page).toHaveURL(/\/admin\/accounts\/new$/);
      await createAccount(page, member, 'No Script', 'Mentor');

      // Search with its button: the address names the search.
      await gotoSettled(page, '/admin/accounts');
      await page.locator('#accounts-search').fill('nojs-member');
      await clickSettled(page, '#accounts-search-submit');
      await expect(page).toHaveURL(/\/admin\/accounts\/find\/nojs-member$/);
      expect(page.url()).not.toContain('wtd=');
      await expect(accountRow(page, member)).toBeVisible();
      await expect(page.locator('#accounts-search')).toHaveValue('nojs-member');

      // A chip carries it.
      await clickSettled(page, '#accounts-chip-mentor');
      await expect(page).toHaveURL(/\/admin\/accounts\/role\/mentor\/find\/nojs-member$/);
      await expect(accountRow(page, member)).toBeVisible();

      // Manage is a link to the account's page, with the same sections.
      const manage = accountRow(page, member).locator('a.account-manage-button');
      expect(await hrefOf(manage)).toMatch(/\/admin\/accounts\/\d+$/);
      await clickSettled(page, manage);
      await expect(page.locator('#account-manage-heading')).toHaveText('No Script');
      const id = (page.url().match(/\/admin\/accounts\/(\d+)$/) ?? [])[1];
      expect(id).toMatch(/^\d+$/);
      await expect(page.locator('.claim-link')).toHaveCount(0);
      await clickSettled(page, `#new-claim-link-${id}`);
      await expect(manageStatus(page)).toContainText(`New claim link for '${member}'`);
      await expect(page.locator('.claim-link')).toContainText(CLAIM_LINK);
      await expect(page.locator('#claim-qr svg')).toBeVisible();
      await expect(page.locator('#claim-link-copy')).toHaveCount(0);

      // Once the account is set up, a new link is a page that asks first.
      const firstLink = ((await page.locator('.claim-link').textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
      const holder = await browser.newContext();
      try {
        await claimAccount(await holder.newPage(), firstLink, 'northtown-nojs-holder');
      } finally {
        await holder.close();
      }
      await gotoSettled(page, `/admin/accounts/${id}`);
      expect(await hrefOf(page.locator(`#new-claim-link-${id}`))).toMatch(
        new RegExp(`/admin/accounts/${id}/claim-link$`),
      );
      await clickSettled(page, `#new-claim-link-${id}`);
      await expect(page).toHaveURL(new RegExp(`/admin/accounts/${id}/claim-link$`));
      await expect(page.locator('#account-manage-heading')).toHaveText('No Script');
      await expect(page.locator('#account-claim-question')).toHaveText('Make a new claim link?');
      await expect(page.locator('.inline-confirmation .confirm-explanation')).toContainText(
        `(${member}) and sign them out everywhere`,
      );
      // Cancel goes back to the account's page.
      await clickSettled(page, '#account-claim-safe');
      await expect(page).toHaveURL(new RegExp(`/admin/accounts/${id}$`));
      await expect(page.locator('#account-claim-question')).toHaveCount(0);
      await clickSettled(page, `#new-claim-link-${id}`);
      await clickSettled(page, '#account-claim-action');
      await expect(manageStatus(page)).toContainText(`New claim link for '${member}'`);
      await expect(page.locator('.claim-link')).toContainText(CLAIM_LINK);

      // Delete account… is a page that asks first.
      // It asks for the username, and the server checks it: nothing runs in
      // the browser to hold the button back.
      await clickSettled(page, `#delete-user-${id}`);
      await expect(page).toHaveURL(new RegExp(`/admin/accounts/${id}/delete$`));
      await expect(page.locator('#delete-account-question')).toHaveText('Delete this account?');
      await expect(page.locator('label[for="delete-account-typed"]')).toHaveText(`Type ${member} to confirm.`);
      await expect(page.locator('#delete-account-action')).toBeEnabled();
      await page.locator('#delete-account-typed').fill(member.toUpperCase());
      await clickSettled(page, '#delete-account-action');
      await expect(page.locator('#delete-account-typed-error')).toHaveText('What you typed does not match.');
      expect(await accountId(page, member)).not.toBeNull();
      await gotoSettled(page, `/admin/accounts/${id}/delete`);
      await clickSettled(page, '#delete-account-safe');
      await expect(page).toHaveURL(new RegExp(`/admin/accounts/${id}$`));
      await gotoSettled(page, `/admin/accounts/${id}/delete`);
      await page.locator('#delete-account-typed').fill(member);
      await clickSettled(page, '#delete-account-action');
      await expect(manageStatus(page)).toContainText(`Deleted the account '${member}'.`);
      expect(await accountId(page, member)).toBeNull();

      // Create page, then the created account's page reached afterwards.
      await createAccount(page, made, made, 'Student');
      await expect(page.locator('#account-create-back')).toBeVisible();
    } finally {
      await deleteAccountIfPresent(page, member);
      await deleteAccountIfPresent(page, made);
      await context.close();
    }
  });

  test('the table, a Manage popup with a claim link and its QR, and a Manage page pass axe', async ({ browser }) => {
    const { context, page } = await adminContext(browser);
    const axeMint = `${PREFIX}axe-mint`;
    try {
      await gotoSettled(page, '/admin/accounts');
      await expect(page.locator('table.accounts-table')).toBeVisible();
      await scanBothSchemes(page, '/admin/accounts');

      // Minted on an account of this test's own, not yet set up.
      await createAccount(page, axeMint, axeMint, 'Student');
      await openManagePopup(page, axeMint);
      await clickSettled(page, `${ACCOUNT_DIALOG} .new-claim-link`);
      await expect(page.locator('.claim-link')).toBeVisible();
      const qr = page.locator('#claim-qr svg');
      await expect(qr).toHaveAttribute('role', 'img');
      await expect(qr).toHaveAttribute('aria-label', 'QR code for this claim link');
      await scanBothSchemes(page, '/admin/accounts, Manage with a claim link and its QR');

      await openManagePage(page, accountsAdminCredentials.username);
      await scanBothSchemes(page, '/admin/accounts/<id>');
    } finally {
      await deleteAccountIfPresent(page, axeMint);
      await context.close();
    }
  });

  // The gate that matters, and the only one that is not our own reading of
  // ISO 18004 checking itself: the pixels a real browser painted, handed to a
  // decoder that never saw src/qr/. jsQR and pngjs are e2e devDependencies
  // only; nothing decodes in the page, so the site's CSP is untouched.
  test('the rendered QR decodes, through a decoder that never read our encoder, in both palettes', async ({
    browser,
  }) => {
    const { context, page } = await adminContext(browser);
    const qrMint = `${PREFIX}qr-mint`;
    try {
      await createAccount(page, qrMint, qrMint, 'Student');
      await openManagePopup(page, qrMint);
      await clickSettled(page, `${ACCOUNT_DIALOG} .new-claim-link`);
      await expect(page.locator('.claim-link')).toBeVisible();

      // Lifted out of the visible sentence, not rebuilt from the token: an
      // assertion about the two things that must agree.
      const linkText = (await page.locator('.claim-link').innerText()).trim();
      const shown = linkText.match(/https?:\/\/\S+\/claim\/[0-9a-f]{64}/);
      expect(shown, `no claim URL in the link text: ${JSON.stringify(linkText)}`).not.toBeNull();
      const claimUrl = shown![0];

      const qr = page.locator('#claim-qr svg');
      await expect(qr).toBeVisible();
      const decoded = decodeQrPng(await qr.screenshot());
      expect(
        decoded,
        `QR round-trip failed. Expected ${JSON.stringify(claimUrl)}; jsQR returned ` +
          (decoded === null ? 'no code found' : JSON.stringify(decoded)),
      ).toBe(claimUrl);

      // Literal black on white under a dark scheme too: a dark palette
      // inherited onto it would invert the code, and many scanners reject
      // an inverted code. Checked by what the browser computes for every
      // rect, then by decoding what is painted.
      await page.emulateMedia({ colorScheme: 'dark' });
      await expect
        .poll(() => page.evaluate(() => getComputedStyle(document.documentElement).colorScheme))
        .toBe('dark');
      const fills = await qr.evaluate((svg) => {
        const rects = Array.from(svg.querySelectorAll('rect'));
        return {
          ground: getComputedStyle(rects[0]).fill,
          modules: [...new Set(rects.slice(1).map((r) => getComputedStyle(r).fill))],
          count: rects.length,
        };
      });
      expect(fills.count, JSON.stringify(fills)).toBeGreaterThan(1);
      expect(fills.ground, JSON.stringify(fills)).toBe('rgb(255, 255, 255)');
      expect(fills.modules, JSON.stringify(fills)).toEqual(['rgb(0, 0, 0)']);
      expect(decodeQrPng(await qr.screenshot()), 'the QR does not decode under dark').toBe(claimUrl);
    } finally {
      await deleteAccountIfPresent(page, qrMint);
      await context.close();
    }
  });
});
