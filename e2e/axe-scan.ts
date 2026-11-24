import { expect, type Page } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';

// One axe scan, reported so that a failure is actionable.
//
// Lives here rather than in either spec file because BOTH accessibility sweeps
// use it — specs/a11y.spec.ts sweeps routes, specs/a11y-states.spec.ts sweeps
// named page states — and a helper exported from a spec file would be worse
// than duplication: Playwright registers tests at module evaluation, so one
// spec importing another re-registers every test in it under the importing
// file's name.
//
// `what` is in the console line because a failure has to say WHICH page, or
// which state of which page, produced it. The state sweep scans one path in
// several states, and "/members had a violation" would not narrow it down.
//
// No rule-tag filter and no exclusions, deliberately, matching what this suite
// has always run: a screen that only passes a narrowed scan has not passed.
export async function scanPage(page: Page, what: string) {
  const results = await new AxeBuilder({ page }).analyze();

  if (results.violations.length > 0) {
    console.error(
      `${what}:\n` +
        results.violations
          .map(
            (v) =>
              `  [${v.impact}] ${v.id}: ${v.help}\n    ${v.nodes
                .map((n) => n.target.join(' '))
                .join('\n    ')}`,
          )
          .join('\n'),
    );
  }

  expect(results.violations).toEqual([]);
}

// The page under scan is really in `scheme`. Both sweeps run every scan twice,
// once per colour scheme, and a dark run over a page that never left the light
// palette — a missing dark block, a context that dropped the emulation — would
// otherwise report exactly the same green as a dark page that passed.
export async function expectScheme(page: Page, scheme: 'light' | 'dark') {
  const actual = await page.evaluate(() => getComputedStyle(document.documentElement).colorScheme);
  expect(actual, `this scan is meant to be of the ${scheme} palette`).toBe(scheme);
}
