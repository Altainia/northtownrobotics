import { test, expect, type APIResponse } from '@playwright/test';

import { gotoSettled, markUnscripted } from '../wt-helpers';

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

  test('the query string of return survives', async ({ request }) => {
    const res = await request.get(
      `/theme/light?return=${encodeURIComponent('/tasks?filter=mine&x=1')}`,
      noFollow,
    );
    expect(res.status()).toBe(303);
    expect(res.headers()['location']).toBe('/tasks?filter=mine&x=1');
  });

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
