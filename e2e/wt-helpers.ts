import { expect, type BrowserContext, type Locator, type Page } from '@playwright/test';

// Waiting for Wt to hold still, in one place.
//
// This module exists because two spec files need the identical discipline and
// one of them (members.spec.ts) predates the discovery of why. Everything here
// is about a single property of this application: **Wt rebuilds the DOM
// underneath you, in pieces, at moments you do not control**, and every
// interaction issued into a half-applied rebuild is silently lost. Not
// rejected — lost. The test then fails much later, somewhere else, with a
// message about something entirely different.
//
// Three separate races live under that one sentence:
//
//   1. The bootstrap upgrade. wt_config.template.xml sets progressive-bootstrap,
//      so the first response is plain server-rendered HTML and the browser then
//      fetches "?wtd=…&request=script", after which Wt upgrades — or outright
//      replaces — the DOM it just rendered. page.goto() resolves on `load`,
//      which is BEFORE that upgrade lands. "A full page load is one completion
//      point" is FALSE here.
//   2. The report-then-rebuild response. A Wt handler that reports a result and
//      then rebuilds its widget sends both in ONE response, which the browser
//      applies in pieces. The intermediate states are observable and
//      interactable.
//   3. Anything that follows either of the above. A value typed into a control
//      that is about to be replaced vanishes; a click on a button that is about
//      to be replaced reaches a handler that is no longer bound.
//
// The answer is not a Wt-specific marker — see waitForDomQuiet for the four
// markers that were tried and why the last one is not a marker at all.

const unscripted = new WeakSet<BrowserContext>();

// Playwright exposes no getter for javaScriptEnabled, so a context created with
// scripting off records itself here and the waits below consult it. Without
// this they would wait forever for an upgrade that is never going to happen.
export function markUnscripted(context: BrowserContext) {
  unscripted.add(context);
}

function isUnscripted(page: Page) {
  return unscripted.has(page.context());
}

// Wait until the DOM has stopped changing.
//
// This is the general answer, and it is what closed races the marker hunt could
// not. Choosing a Wt-visible marker took four attempts, three of them wrong,
// each verified by fetching the raw first response and diffing it against the
// upgraded DOM:
//
//   - networkidle: NOT enough. It resolves after 500ms of quiet network, and on
//     a CPU-starved box the browser can still be too busy to have ISSUED the
//     upgrade request inside that window — the quiet is the quiet BEFORE the
//     upgrade, not after it.
//   - body.class="Wt-ltr": useless. Already present in the plain HTML.
//   - a Wt global (WtLoadWidgetTree, Wt<version>): closer — neither appears in
//     the plain HTML — but still wrong, and it still failed 1 run in 8 under
//     load. Those names exist as soon as the upgrade SCRIPT has loaded, which
//     is before WtLoadWidgetTree has been CALLED to swap the tree in.
//   - form#Wt-form disappearing: a real signal, but only the START of the tree
//     swap, not the end. Progressive bootstrap wraps the body in that fallback
//     <form> and the upgraded DOM has no <form> at all. Kept as a cheap first
//     gate in gotoSettled.
//
// There is no Wt-visible marker for the END of the swap, and there does not
// need to be one: "the document stopped mutating" is observable without knowing
// anything about Wt, and it is strictly what every one of these failures was
// waiting for.
//
// Best-effort on purpose. If some future animation or poll kept the document
// permanently busy this degrades to the previous behaviour rather than hanging
// the suite, because a spec that cannot fail for a real reason is worse than
// one that is occasionally slow.
//
// The quiet window is 500ms rather than something tighter for a measured
// reason: it is an inactivity timer, so a CPU-starved browser that stalls
// mid-rebuild for longer than the window looks finished when it is not. 500ms
// is longer than any stall observed under 2x-oversubscribed load; it is not a
// proof, which is why setForm re-verifies rather than trusting this alone.
export async function waitForDomQuiet(page: Page, quietMs = 500) {
  if (isUnscripted(page)) {
    return; // No scripting, no upgrade, nothing to observe.
  }
  try {
    await page.waitForFunction(
      (ms) => {
        const w = window as unknown as { __lastMutation?: number; __obs?: MutationObserver };
        if (!w.__obs) {
          w.__lastMutation = performance.now();
          w.__obs = new MutationObserver(() => {
            w.__lastMutation = performance.now();
          });
          w.__obs.observe(document.documentElement, {
            childList: true,
            subtree: true,
            attributes: true,
            characterData: true,
          });
          return false;
        }
        return performance.now() - (w.__lastMutation ?? 0) > ms;
      },
      quietMs,
      { timeout: 15_000 },
    );
  } catch {
    // Never fatal — see above.
  }
}

// Navigate, and wait for Wt to have finished arriving. EVERY navigation in the
// admin spec goes through here; see the module header for why a bare goto is
// not a completion point.
export async function gotoSettled(page: Page, url: string) {
  const response = await page.goto(url);
  await settle(page);
  return response;
}

// Stop this page's live tick (resources/js/live_updates.js), as a tab whose
// next tick has not come yet: for a test of what a press finds when another
// browser changed something since the page was drawn, which a tick would
// otherwise draw first. live_updates.js watches the attribute; the next
// navigation's response sets it again.
//
// It waits for the page's own period first: the Ajax upgrade's response sets
// it, and a hold written before that response would be overwritten by it.
export async function holdLiveTicks(page: Page) {
  await page.waitForFunction(() => /^[1-9][0-9]*$/.test(document.documentElement.getAttribute('data-live-period') ?? ''));
  await page.evaluate(() => document.documentElement.setAttribute('data-live-period', '0'));
}

// Make this page's live tick come every `ms` milliseconds, for a test of what a
// tick draws on a page whose own period is a minute (the bell, the mail icon,
// the Documents link): the page-local stand-in for the server's test-only
// NORTHTOWN_E2E_LIVE_PERIOD_MS, which would shorten every page's period for
// every spec on the shared server. The server answers a tick the same way
// whatever its period; the period itself is live_updates.js's unit test's and
// ui::live_period_ms's. The next navigation's response may set it again.
export async function hurryLiveTicks(page: Page, ms: number) {
  await page.evaluate((period) => document.documentElement.setAttribute('data-live-period', String(period)), ms);
}

export async function reloadSettled(page: Page) {
  const response = await page.reload();
  await settle(page);
  return response;
}

async function settle(page: Page) {
  if (!isUnscripted(page)) {
    // Cheap first gate: the fallback form vanishing is the start of the swap.
    await page.waitForFunction(() => document.querySelector('form#Wt-form') === null);
  }
  await page.waitForLoadState('networkidle');
  await waitForDomQuiet(page);
}

// Click a control that is NOT preceded by a form set, once the tree has stopped
// moving under it.
//
// Used where nothing was just typed — "New page", "Add section", "New event",
// "Revert". A submit that FOLLOWS a form set must go through submitForm
// instead: setForm has already settled the tree and verified every value, and
// inserting another wait between the verification and the click would re-open
// the exact window it just closed.
export async function clickSettled(page: Page, target: string | Locator) {
  await waitForDomQuiet(page);
  await (typeof target === 'string' ? page.locator(target) : target).click();
}

// The value a control should be carrying: text, checked state, or the label of
// the selected option.
export type FieldValue = string | { checked: boolean } | { option: string };
export type FormEntry = [string, FieldValue];

async function applyValue(page: Page, selector: string, value: FieldValue) {
  const control = page.locator(selector);
  if (typeof value === 'string') {
    await control.fill(value);
  } else if ('checked' in value) {
    await control.setChecked(value.checked);
  } else {
    await control.selectOption({ label: value.option });
  }
}

// Re-query the document and confirm the value is really there.
//
// The re-query is the whole point, and it is what Playwright's own check() and
// selectOption() do NOT give: those verify the element they acted on, and an
// element detached by a tree swap a millisecond later still reports
// checked === true. Asking the document again is a different question, and it
// is the one that matters.
async function verifyValue(page: Page, selector: string, value: FieldValue) {
  const control = page.locator(selector);
  if (typeof value === 'string') {
    await expect(control).toHaveValue(value, { timeout: 2_000 });
  } else if ('checked' in value) {
    await expect(control).toBeChecked({ checked: value.checked, timeout: 2_000 });
  } else {
    await expect
      .poll(
        () =>
          control.evaluate((el) => (el as HTMLSelectElement).selectedOptions[0]?.text ?? ''),
        { timeout: 2_000 },
      )
      .toBe(value.option);
  }
}

// Set every control on a form, then confirm every one of them survived.
//
// Grouped rather than per-field, and that is a correctness decision before it
// is a cost one. The settle belongs BEFORE the writes and the submit belongs
// IMMEDIATELY after the verification: a wait placed between them is not
// protection, it is another window for the tree to be replaced under what was
// just typed. Paying the settle once per FIELD also made the admin spec 55%
// slower and pushed two tests past the per-test timeout under load, which
// traded a rare wrong answer for a common one.
//
// Checkboxes and selects belong in here with the text fields, and leaving them
// out is what cost the run this helper was rewritten for. The publish flow read
// "fill the titles, verify them, THEN tick Published, then save": the tick was
// outside the verified group, so a tree swap between the verification and the
// tick reset the checkbox without resetting the text. The save then genuinely
// changed something (so it reported "Saved", not "Saved with no changes", and
// every guard passed) and the page stayed a Draft. The failure surfaced two
// assertions later as a stable, non-timing-out "Expected Published, Received
// Draft" — 24 polls over 10 seconds, all agreeing, because nothing was still
// in flight by then. Anything a form carries is now set and verified together.
export async function setForm(page: Page, entries: FormEntry[]) {
  for (const [selector] of entries) {
    await expect(page.locator(selector)).toBeVisible();
  }
  await expect(async () => {
    await waitForDomQuiet(page);
    for (const [selector, value] of entries) {
      await applyValue(page, selector, value);
    }
    // Verified after ALL of them are written: a tree swap part-way through the
    // group would otherwise be missed for the fields already checked.
    for (const [selector, value] of entries) {
      await verifyValue(page, selector, value);
    }
  }).toPass({ timeout: 20_000 });
}

export async function fillStable(page: Page, selector: string, value: string) {
  await setForm(page, [[selector, value]]);
}

// Confirm a form is CARRYING these values, without writing anything.
//
// Used after a save. Both editors call build() as the last statement of their
// save handler, which repopulates every control from the database — so the form
// on screen afterwards shows what was STORED, not what was typed, and checking
// it is a real read-back rather than an echo of the test's own input.
export async function expectFormValues(page: Page, entries: FormEntry[], timeout = 15_000) {
  await expect(async () => {
    await waitForDomQuiet(page);
    for (const [selector, value] of entries) {
      await verifyValue(page, selector, value);
    }
  }).toPass({ timeout });
}

// Set a form and submit it, with nothing in between.
//
// Every submit that follows a write goes through here rather than being spelled
// out at the call site, so no site can accidentally reintroduce the gap: the
// last thing before the click is a fresh re-query of every control, and the
// click is the next protocol message.
export async function submitForm(page: Page, entries: FormEntry[], submitSelector: string) {
  await setForm(page, entries);
  await page.locator(submitSelector).click();
}

// Where a tab opened by a Ctrl-click is, as its own document says. Not
// tab.url() or waitForURL: under a full run's load a background tab's
// navigation could go unrecorded for the whole timeout — url() stayed '' and
// waitForURL waited for a load it never reported — although the server had
// answered the tab's request at once (three specs, three full runs). The
// document's own location is what the browser actually opened.
export async function expectTabAt(tab: Page, url: RegExp, timeout = 30_000) {
  await expect
    .poll(() => tab.evaluate(() => location.href).catch(() => ''), { timeout, message: 'the new tab' })
    .toMatch(url);
}

// The site's own "Discard what you've entered?" for leaving a page with
// unsaved typing (resources/js/form_dirty.js, #leave-dialog built by
// site_shell.cpp): waits for it to be open, with Keep editing focused, and
// answers it. A native dialog is never this question any more; a spec that
// must see none records them with nativeDialogs().
export const LEAVE_QUESTION = "Discard what you've entered?";

export async function answerLeave(page: Page, answer: 'keep' | 'discard') {
  const dialog = page.locator('dialog#leave-dialog[open]');
  await expect(dialog).toBeVisible();
  await expect(dialog.locator('#leave-dialog-title')).toHaveText(LEAVE_QUESTION);
  await expect(page.locator('#leave-keep')).toBeFocused();
  await page.locator(answer === 'keep' ? '#leave-keep' : '#leave-discard').click();
  await expect(page.locator('dialog#leave-dialog[open]')).toHaveCount(0);
}

// A drafted editor's question when leaving after a failed store (working-copy
// spec): the same #leave-dialog, its question and its leaving answer reworded
// by form_dirty.js.
export const WORKING_LEAVE_QUESTION = "Your last changes aren't saved yet. Leave anyway?";

export async function answerWorkingLeave(page: Page, answer: 'keep' | 'leave') {
  const dialog = page.locator('dialog#leave-dialog[open]');
  await expect(dialog).toBeVisible();
  await expect(dialog.locator('#leave-dialog-title')).toHaveText(WORKING_LEAVE_QUESTION);
  await expect(page.locator('#leave-keep')).toBeFocused();
  if (answer === 'leave') await expect(page.locator('#leave-discard')).toHaveText('Leave');
  await page.locator(answer === 'keep' ? '#leave-keep' : '#leave-discard').click();
  await expect(page.locator('dialog#leave-dialog[open]')).toHaveCount(0);
}

// A drafted editor's save status once every store has landed.
export async function expectAllSaved(page: Page) {
  await expect(page.locator('#editor-bar-status')).toHaveText('All changes saved', { timeout: 15_000 });
}

// Every native dialog the page raises, as "type: message", each dismissed
// (beforeunload accepted, so a close is not held).
export function nativeDialogs(page: Page) {
  const asked: string[] = [];
  page.on('dialog', async (dialog) => {
    asked.push(`${dialog.type()}: ${dialog.message()}`);
    if (dialog.type() === 'beforeunload') await dialog.accept();
    else await dialog.dismiss();
  });
  return asked;
}
