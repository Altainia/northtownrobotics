import { test, expect, type APIResponse, type BrowserContext, type Page, type Request } from '@playwright/test';

import { clickSettled, gotoSettled, markUnscripted, reloadSettled, waitForDomQuiet } from '../wt-helpers';

// The server half of the theme switch, with no JavaScript anywhere: the
// /theme/<choice> resource, the cookie it sets, and <html data-theme> in the
// server's own HTML. Every HTML assertion reads the RAW response body, never
// the DOM -- a DOM read would pass even if the attribute were written by a
// script after paint, which is exactly the flash this guards against.

const htmlTag = (body: string) => /<html\b[^>]*>/i.exec(body)?.[0] ?? '';

// Not following redirects: the 303 and its headers are the thing under test.
const noFollow = { maxRedirects: 0 };

function setCookie(res: APIResponse) {
  return res
    .headersArray()
    .filter((h) => h.name.toLowerCase() === 'set-cookie')
    .map((h) => h.value);
}

test.describe('/theme/<choice>', () => {
  test('dark sets the cookie and redirects back with 303', async ({ request }) => {
    const res = await request.get('/theme/dark?return=/sponsors', noFollow);
    expect(res.status()).toBe(303);
    expect(res.headers()['location']).toBe('/sponsors');
    const cookie = setCookie(res).find((c) => c.startsWith('northtown_theme='));
    expect(cookie, JSON.stringify(setCookie(res))).toBeTruthy();
    expect(cookie).toContain('northtown_theme=dark');
    expect(cookie).toContain('Path=/');
    expect(cookie).toContain('SameSite=Lax');
    expect(cookie).toContain('Max-Age=31536000');
    expect(cookie).not.toMatch(/HttpOnly/i);
    // The suite runs over plain http.
    expect(cookie).not.toMatch(/Secure/i);
  });

  // return is the internal path the switch was pressed on, and this site
  // keeps no state in a query string: a '?' in it is part of the path, and
  // goes back encoded (raw, /admin/accounts/find/O?Brien came back as a
  // search for "O"), as does a space, a '\\' or a '%'.
  for (const [path, location] of [
    ['/admin/accounts/find/O?Brien', '/admin/accounts/find/O%3FBrien'],
    ['/admin/accounts/find/a\\b', '/admin/accounts/find/a%5Cb'],
    ['/admin/accounts/find/Ann Lee', '/admin/accounts/find/Ann%20Lee'],
    ['/admin/accounts/find/100%', '/admin/accounts/find/100%25'],
  ]) {
    test(`return=${path} comes back as that path`, async ({ request }) => {
      const res = await request.get(`/theme/light?return=${encodeURIComponent(path)}`, noFollow);
      expect(res.status()).toBe(303);
      expect(res.headers()['location']).toBe(location);
    });
  }

  test('auto expires the cookie', async ({ request }) => {
    const res = await request.get('/theme/auto?return=/sponsors', noFollow);
    expect(res.status()).toBe(303);
    const cookie = setCookie(res).find((c) => c.startsWith('northtown_theme='));
    expect(cookie).toContain('Max-Age=0');
    expect(cookie).toMatch(/^northtown_theme=;/);
  });

  for (const bad of ['//evil.org', 'https://evil.org', '/\\evil.org', '/%5Cevil.org', '/%2F%2Fevil.org']) {
    test(`return=${bad} goes to /`, async ({ request }) => {
      const res = await request.get(`/theme/dark?return=${encodeURIComponent(bad)}`, noFollow);
      expect(res.status()).toBe(303);
      expect(res.headers()['location']).toBe('/');
    });
  }

  test('a missing return goes to /', async ({ request }) => {
    const res = await request.get('/theme/dark', noFollow);
    expect(res.status()).toBe(303);
    expect(res.headers()['location']).toBe('/');
  });

  test('an unknown choice is a 404 and sets nothing', async ({ request }) => {
    const res = await request.get('/theme/purple?return=/sponsors', noFollow);
    expect(res.status()).toBe(404);
    expect(setCookie(res)).toEqual([]);
  });
});

test.describe('the server writes the saved theme onto <html>', () => {
  test('no JavaScript: following the link lands on the page in that theme, in the raw HTML', async ({
    browser,
  }) => {
    const context = await browser.newContext({ javaScriptEnabled: false });
    markUnscripted(context);
    const page = await context.newPage();

    // A real navigation, redirect followed by the browser.
    await gotoSettled(page, '/theme/dark?return=/sponsors');
    expect(new URL(page.url()).pathname).toBe('/sponsors');

    // The raw first response, with the cookie jar the visit just filled.
    const raw = await (await page.request.get('/sponsors')).text();
    expect(htmlTag(raw)).toContain('data-theme="dark"');

    await gotoSettled(page, '/theme/light?return=/sponsors');
    expect(htmlTag(await (await page.request.get('/sponsors')).text())).toContain('data-theme="light"');

    // Auto clears it, and the next page has no attribute at all.
    await gotoSettled(page, '/theme/auto?return=/sponsors');
    const auto = await (await page.request.get('/sponsors')).text();
    expect(htmlTag(auto)).toContain('<html');
    expect(htmlTag(auto)).not.toContain('data-theme');
    await context.close();
  });

  test('an unrecognised or oversized cookie is Auto, not an error', async ({ request }) => {
    for (const value of ['x'.repeat(4096), 'DARK', 'purple']) {
      const res = await request.get('/sponsors', { headers: { Cookie: `northtown_theme=${value}` } });
      expect(res.status()).toBe(200);
      expect(htmlTag(await res.text())).not.toContain('data-theme');
    }
  });

  test('a valid cookie sent by hand is honoured in the first response', async ({ request }) => {
    const res = await request.get('/', { headers: { Cookie: 'northtown_theme=dark' } });
    expect(res.status()).toBe(200);
    expect(htmlTag(await res.text())).toContain('data-theme="dark"');
  });
});

// The footer switch. Three plain links, Dark · Auto · Light, labelled Theme.
const themeNav = (page: Page) => page.getByRole('navigation', { name: 'Theme' });
const choiceLink = (page: Page, choice: 'dark' | 'auto' | 'light') =>
  page.locator(`.site-footer [data-theme-choice="${choice}"]`);

async function themeCookie(context: BrowserContext) {
  return (await context.cookies()).find((c) => c.name === 'northtown_theme');
}

// A scripted switch, proved scripted: without theme.js the same click is the
// no-JavaScript round trip, which reaches the same theme by a reload -- and
// would let every test below pass against a missing script.
//
// "No navigation" is checked as: no main-frame navigation REQUEST (the round
// trip must request /theme/<choice>), and the same document before and after
// (a marker set on window survives). Not as "no framenavigated event": Wt.js
// records the scroll offset with history.replaceState on every scroll event
// (updateScrollHistory), one fires around the click, and Playwright reports
// that same-document state write as a framenavigated of the unchanged URL --
// indistinguishable by URL from the real round trip, which also ends on it.
async function switchInPlace(page: Page, choice: 'dark' | 'auto' | 'light') {
  const navigations: string[] = [];
  const onRequest = (request: Request) => {
    if (request.isNavigationRequest() && request.frame() === page.mainFrame()) navigations.push(request.url());
  };
  await page.evaluate(() => {
    (window as unknown as { __themeSameDocument?: boolean }).__themeSameDocument = true;
  });
  page.on('request', onRequest);
  await choiceLink(page, choice).click();
  if (choice === 'auto') {
    await expect(page.locator('html')).not.toHaveAttribute('data-theme', /.*/);
  } else {
    await expect(page.locator('html')).toHaveAttribute('data-theme', choice);
  }
  await waitForDomQuiet(page);
  page.off('request', onRequest);
  expect(navigations, `switching to ${choice} navigated`).toEqual([]);
  expect(
    await page.evaluate(() => (window as unknown as { __themeSameDocument?: boolean }).__themeSameDocument),
    `switching to ${choice} replaced the document`,
  ).toBe(true);
}

async function expectCurrent(page: Page, choice: 'dark' | 'auto' | 'light') {
  for (const c of ['dark', 'auto', 'light'] as const) {
    await expect(choiceLink(page, c)).toHaveAttribute('aria-current', c === choice ? 'true' : 'false');
  }
}

test.describe('the footer theme switch, without JavaScript', () => {
  test('each choice round-trips to the same page with the right theme and marker', async ({ browser }) => {
    const context = await browser.newContext({ javaScriptEnabled: false });
    markUnscripted(context);
    const page = await context.newPage();

    await gotoSettled(page, '/sponsors');
    await expect(themeNav(page).getByRole('link')).toHaveText(['Dark', 'Auto', 'Light']);
    await expectCurrent(page, 'auto');

    for (const choice of ['dark', 'light', 'auto'] as const) {
      await expect(choiceLink(page, choice)).toHaveAttribute(
        'href',
        `/theme/${choice}?return=${encodeURIComponent('/sponsors')}`,
      );
      await choiceLink(page, choice).click();
      await page.waitForLoadState('load');
      expect(new URL(page.url()).pathname).toBe('/sponsors');
      // No script ran, so the DOM IS the server's HTML.
      const expected = choice === 'auto' ? null : choice;
      expect(await page.evaluate(() => document.documentElement.getAttribute('data-theme'))).toBe(expected);
      await expectCurrent(page, choice);
    }
    await context.close();
  });
});

test.describe('the footer theme switch, with JavaScript', () => {
  test('Dark, Auto and Light switch in place, with no navigation, and persist', async ({ page, context }) => {
    await gotoSettled(page, '/sponsors');
    await expect(themeNav(page).getByRole('link')).toHaveText(['Dark', 'Auto', 'Light']);
    await expectCurrent(page, 'auto');

    await switchInPlace(page, 'dark');
    await expectCurrent(page, 'dark');
    expect((await themeCookie(context))?.value).toBe('dark');
    expect(new URL(page.url()).pathname).toBe('/sponsors');

    // Reload: a new session, which reads the cookie.
    await reloadSettled(page);
    await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark');
    await expectCurrent(page, 'dark');

    await switchInPlace(page, 'auto');
    await expectCurrent(page, 'auto');
    expect(await themeCookie(context)).toBeUndefined();

    await switchInPlace(page, 'light');
    await expectCurrent(page, 'light');
    expect((await themeCookie(context))?.value).toBe('light');
  });

  test('the cookie is written with the server\'s attributes', async ({ page }) => {
    await gotoSettled(page, '/sponsors');
    // document.cookie hides attributes, so capture what the script writes.
    await page.evaluate(() => {
      const w = window as unknown as { __written: string[] };
      w.__written = [];
      const desc = Object.getOwnPropertyDescriptor(Document.prototype, 'cookie')!;
      Object.defineProperty(document, 'cookie', {
        configurable: true,
        get: () => desc.get!.call(document),
        set: (v: string) => {
          w.__written.push(v);
          desc.set!.call(document, v);
        },
      });
    });
    await choiceLink(page, 'dark').click();
    await choiceLink(page, 'auto').click();
    const written = await page.evaluate(() => (window as unknown as { __written: string[] }).__written);
    expect(written).toHaveLength(2);
    expect(written[0]).toMatch(/^northtown_theme=dark;/);
    expect(written[0]).toContain('Path=/');
    expect(written[0]).toContain('SameSite=Lax');
    expect(written[0]).toContain('Max-Age=31536000');
    expect(written[0]).not.toMatch(/HttpOnly|Secure/i);
    expect(written[1]).toMatch(/^northtown_theme=;/);
    expect(written[1]).toContain('Max-Age=0');
  });

  // Review Focus 4, and controller ruling R1: an in-session path change
  // re-points the links' hrefs and must leave both the theme and the marker
  // the script set. The server still believes the session-start choice (Auto).
  test('a site nav link after a scripted switch keeps the theme and the marker', async ({ page }) => {
    await gotoSettled(page, '/sponsors');
    await switchInPlace(page, 'dark');
    await expectCurrent(page, 'dark');

    await clickSettled(page, page.locator('#site-nav').getByRole('link', { name: 'FRC' }).first());
    await expect(page).toHaveURL(/\/frc$/);
    // The hrefs now return here, so a no-script fallback stays true. Waited
    // for FIRST, and not merely checked: the URL changes the instant Wt
    // pushes history, a round trip before the server's update arrives, and
    // waitForDomQuiet returns at once when the page was already quiet. The
    // new href is the proof that the path-change update has landed, so the
    // marker below is read after it rather than before it.
    await expect(choiceLink(page, 'light')).toHaveAttribute(
      'href',
      `/theme/light?return=${encodeURIComponent('/frc')}`,
    );
    await expect(page.locator('h1').first()).toHaveText('FRC');
    await waitForDomQuiet(page);

    await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark');
    await expectCurrent(page, 'dark');
  });

  // Review Focus 5: an explicit Light beats a dark device.
  test('with Light chosen, a dark device scheme leaves the page light', async ({ page }) => {
    await gotoSettled(page, '/sponsors');
    await switchInPlace(page, 'light');
    await page.emulateMedia({ colorScheme: 'dark' });
    const bg = await page.evaluate(() => getComputedStyle(document.body).backgroundColor);
    expect(bg).toBe('rgb(255, 255, 255)');
    expect(await page.evaluate(() => getComputedStyle(document.documentElement).colorScheme)).toBe('light');
  });

  // Review Focus 1: the current marker is not colour alone.
  test('under forced colours the current choice is still marked', async ({ page }) => {
    await gotoSettled(page, '/sponsors');
    await switchInPlace(page, 'dark');
    await page.emulateMedia({ forcedColors: 'active' });
    const style = (c: string) =>
      page.locator(`.site-footer [data-theme-choice="${c}"]`).evaluate((el) => {
        const s = getComputedStyle(el);
        return `${s.fontWeight}|${s.textDecorationLine}`;
      });
    const current = await style('dark');
    expect(current).not.toBe(await style('auto'));
    expect(current).not.toBe(await style('light'));
  });

  // The mirror of the test above: an explicit Dark beats a light device.
  test('with Dark chosen, a light device scheme leaves the page dark', async ({ page }) => {
    await gotoSettled(page, '/sponsors');
    await switchInPlace(page, 'dark');
    await page.emulateMedia({ colorScheme: 'light' });
    const bg = await page.evaluate(() => getComputedStyle(document.body).backgroundColor);
    expect(bg).toBe('rgb(23, 22, 28)');
    expect(await page.evaluate(() => getComputedStyle(document.documentElement).colorScheme)).toBe('dark');
  });

  // Wt's progressive-bootstrap upgrade re-renders the footer from the server's
  // session-start marker, which a scripted switch has made stale. Simulated
  // here by swapping the switch's nodes for a copy carrying the wrong marker,
  // which is exactly what that re-render leaves behind.
  test('a re-rendered switch is re-marked from <html data-theme>', async ({ page }) => {
    await gotoSettled(page, '/sponsors');
    await switchInPlace(page, 'dark');
    await expectCurrent(page, 'dark');
    await page.evaluate(() => {
      const nav = document.querySelector('.theme-switch')!;
      nav.querySelectorAll('[data-theme-choice]').forEach((a) => {
        a.setAttribute('aria-current', a.getAttribute('data-theme-choice') === 'auto' ? 'true' : 'false');
      });
      // Replace the children wholesale, as a re-render does.
      const fresh = nav.cloneNode(true) as HTMLElement;
      nav.replaceWith(fresh);
    });
    await expectCurrent(page, 'dark');
  });

  test('the footer links ring in footer-text, not the ink of the light footer', async ({ page }) => {
    await gotoSettled(page, '/sponsors');
    const link = choiceLink(page, 'dark');
    await link.focus();
    await page.keyboard.press('Shift');
    const ring = await link.evaluate((node) => {
      const resolve = (value: string) => {
        const probe = document.createElement('div');
        probe.style.color = value;
        document.body.appendChild(probe);
        const resolved = getComputedStyle(probe).color;
        probe.remove();
        return resolved;
      };
      const cs = getComputedStyle(node);
      return {
        focusVisible: node.matches(':focus-visible'),
        style: cs.outlineStyle,
        color: cs.outlineColor,
        footerText: resolve('var(--color-footer-text)'),
        footerBg: getComputedStyle(node.closest('.site-footer')!).backgroundColor,
      };
    });
    expect(ring.focusVisible, JSON.stringify(ring)).toBe(true);
    expect(ring.style, JSON.stringify(ring)).toBe('solid');
    expect(ring.color, JSON.stringify(ring)).toBe(ring.footerText);
    expect(ring.color, JSON.stringify(ring)).not.toBe(ring.footerBg);
  });
});
