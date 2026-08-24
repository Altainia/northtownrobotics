// The half of scripts/verify-deployment.sh that needs a real browser.
//
// Exits 0 if a genuine Wt interaction round-trips, 1 if it does not. This is
// the check that caught the Caddyfile's CSP defect: with script-src missing
// 'unsafe-eval', the page still renders and the bootstrap still completes —
// the script is fetched and the session POST happens — so every header-level
// and status-code check passes while the site is, in fact, completely dead to
// the touch. Only pressing something and watching for a response finds it.
//
// Uses Playwright out of e2e/node_modules rather than a dependency of its own.
import { chromium } from '../e2e/node_modules/playwright/index.mjs';

const base = process.argv[2];
if (!base) {
  console.error('usage: verify-deployment-interaction.mjs <base-url>');
  process.exit(2);
}

const browser = await chromium.launch();
const page = await browser.newPage();
const pageErrors = [];
page.on('pageerror', (e) => pageErrors.push(String(e).split('\n')[0]));

let ok = false;
try {
  await page.goto(`${base}/members`, { waitUntil: 'networkidle' });
  await page.waitForTimeout(1500);

  // A deliberately wrong sign-in: the site must answer. What it answers is
  // not the point — that it answers AT ALL is.
  await page.locator('input[type="text"], input[type="password"]').first().fill('nobody');
  await page.locator('input[type="password"]').fill('definitely-wrong');
  const before = await page.locator('body').innerText();
  await page.getByRole('button', { name: /sign in/i }).click();
  await page.waitForTimeout(2500);
  const after = await page.locator('body').innerText();

  ok = after !== before;
  if (!ok) {
    console.error('    the sign-in form produced no response at all');
  }
  if (pageErrors.length > 0) {
    console.error(`    page errors: ${[...new Set(pageErrors)].join(' | ')}`);
    ok = false;
  }
} catch (e) {
  console.error(`    ${e}`);
  ok = false;
} finally {
  await browser.close();
}

process.exit(ok ? 0 : 1);
