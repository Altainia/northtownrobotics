import { test, expect, type Page } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';
import { readFileSync } from 'node:fs';

import {
  studentCredentials,
  studentStateFile,
  taskCoachCredentials,
  taskCoachStateFile,
  tasksAdminClaimLinkFile,
  tasksAdminCredentials,
} from '../playwright.config';
import { clickSettled, gotoSettled, setForm, submitForm, waitForDomQuiet, type FormEntry } from '../wt-helpers';
import { claimAccount } from '../claim-flow';

// NOTE ON STRUCTURE, following admin.spec.ts's own header comment: this file
// is four independent groups, and only the second is serial. A single serial
// chain over the whole file would mean one flake anywhere reports every axe
// scan below as "did not run" — a run that silently skipped the entire
// accessibility gate looks almost exactly like a green one, which is the
// specific failure admin.spec.ts records discovering the hard way.
//
//   1. the signed-out /tasks 404        — needs nothing at all
//   2. fixture accounts                 — SERIAL (single-use claim links)
//   3. the board, populated, as a coach — needs only group 2; populates its
//                                          own screens in beforeAll, exactly
//                                          as admin.spec.ts's accessibility
//                                          group does
//   4. a student                        — needs only group 2
//
// **The fixtures are the deliverable, not the scans.** An empty board passes
// axe trivially — docs/known-issues.md records that exact hole for the
// tier-2 renderers, closed only once the fixtures were populated. Every axe
// test below asserts real content is on screen before scanning it.

const CLAIM_LINK = /\/claim\/[0-9a-f]{64}/;

type Credentials = { username: string; password: string };

function readTasksBootstrapClaimPath(): string {
  const output = readFileSync(tasksAdminClaimLinkFile, 'utf8');
  const match = output.match(CLAIM_LINK);
  if (!match) {
    throw new Error(`e2e: no claim link in --create-admin output:\n${output}`);
  }
  return match[0];
}

async function signIn(page: Page, who: Credentials) {
  await gotoSettled(page, '/members');
  await submitForm(
    page,
    [
      ['#signin-username', who.username],
      ['#signin-password', who.password],
    ],
    '.button-primary',
  );
  await expect(page.locator('.account-panel')).toBeVisible();
}

// ── 1. The signed-out 404 ────────────────────────────────────────────────

test.describe('the signed-out 404', () => {
  test('/tasks is not disclosed to a signed-out visitor', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    // A 404, not a 403 and not a sign-in prompt: both of those disclose that
    // the surface exists, the same rule /admin and /claim/<unknown> already
    // follow. This is the ONLY coverage try_tasks_path's capability refusal
    // gets — it needs a live application to route a request, so no unit
    // test can reach it (Task 6's own report says this outright rather than
    // claiming coverage it does not have).
    await expect(page.locator('h1')).toHaveText('Page not found');
  });
});

// ── 2. Fixture accounts ──────────────────────────────────────────────────

// A dedicated bootstrap administrator and its own single-use claim link —
// see tasksAdminCredentials in playwright.config.ts for why this is not
// admin.spec.ts's cmsAdminCredentials. Two spec files racing for one claim
// link fails whichever way the race falls, and different spec files run in
// different worker processes against the one shared server, with no
// ordering guarantee between them.
test.describe('fixture accounts', () => {
  test.describe.configure({ mode: 'serial', retries: 0 });

  test('provisions a task-board coach and a student through the accounts panel', async ({
    page,
    context,
  }) => {
    await claimAccount(page, readTasksBootstrapClaimPath(), tasksAdminCredentials.password);
    await signIn(page, tasksAdminCredentials);
    await expect(page.locator('.user-admin')).toBeVisible();

    const claims: Record<string, string> = {};
    let previous = '';

    for (const [who, roleLabel] of [
      [taskCoachCredentials, 'Coach'],
      [studentCredentials, 'Student'],
    ] as Array<[Credentials, string]>) {
      // A fresh load per account, deliberately — admin.spec.ts's identical
      // step records why: a create-then-rebuild response lands in pieces,
      // and typing the second username straight after the first account's
      // summary appears races that half-applied update.
      await gotoSettled(page, '/members');
      await expect(page.locator('.claim-link')).toHaveCount(0);

      await submitForm(
        page,
        [
          ['#new-user-username', who.username],
          ['#new-user-display-name', who.username],
          ['#new-user-role', { option: roleLabel }],
        ],
        '.create-user-submit',
      );

      await expect(page.locator('#user-admin-summary')).toContainText(
        `Account created for '${who.username}'`,
      );

      // The raw token is shown once and only here — the database holds its
      // hash.
      const link = page.locator('.claim-link');
      await expect(link).toBeVisible();
      const path = ((await link.textContent()) ?? '').match(CLAIM_LINK)?.[0] ?? '';
      expect(path, `no claim link shown for ${who.username}`).toMatch(CLAIM_LINK);
      expect(path, 'each account must get its own claim link').not.toBe(previous);
      claims[who.username] = path;
      previous = path;
    }

    // Claimed in their own contexts, signed out, exactly as a real member
    // would.
    for (const who of [taskCoachCredentials, studentCredentials]) {
      const fresh = await context.browser()!.newContext();
      const freshPage = await fresh.newPage();
      await claimAccount(freshPage, claims[who.username], who.password);
      await fresh.close();
    }

    // The student's session, saved once for group 4 to reuse.
    const studentContext = await context.browser()!.newContext();
    const studentPage = await studentContext.newPage();
    await signIn(studentPage, studentCredentials);
    // A student is not a coach: no accounts panel, the same capability
    // boundary admin.spec.ts's mentor fixture pins for /admin.
    await expect(studentPage.locator('.user-admin')).toHaveCount(0);
    await studentContext.storageState({ path: studentStateFile });
    await studentContext.close();

    // The coach's session, saved once for group 3 to reuse. The per-username
    // sign-in limiter caps attempts at ten and is process-wide, so signing
    // in fresh for every test in that group would spend a budget this
    // fixture was never meant to touch.
    const coachContext = await context.browser()!.newContext();
    const coachPage = await coachContext.newPage();
    await signIn(coachPage, taskCoachCredentials);
    await expect(coachPage.locator('.user-admin')).toBeVisible();
    await coachContext.storageState({ path: taskCoachStateFile });
    await coachContext.close();
  });
});

// ── 3. The board, populated, as a coach ──────────────────────────────────

test.describe('the board, signed in as a coach', () => {
  test.use({ storageState: taskCoachStateFile });

  // Set by beforeAll, read by the dedicated task-editor axe scan below.
  let linkedTaskPath = '';

  test.beforeAll(async ({ browser }) => {
    const page = await browser.newPage({ storageState: taskCoachStateFile });

    // A task type, so the border-only colour treatment is on screen for
    // every scan below, and the settings screen's own type list is
    // non-empty when it gets scanned.
    await gotoSettled(page, '/tasks/settings');
    await submitForm(
      page,
      [
        ['#tasks-settings-type-name', 'Mechanical'],
        ['#tasks-settings-type-color', '#8b0000'],
      ],
      '#tasks-settings-add-type',
    );

    async function createTask(title: string): Promise<string> {
      await gotoSettled(page, '/tasks');
      await submitForm(page, [['#task-title', title]], '.board-new-task .button-primary');
      // perform_create() sets the internal path straight to the new task's
      // own editor — a client-side path change Wt applies over the existing
      // session, not a full navigation, so this waits for THAT to land
      // rather than trusting the click alone.
      await waitForDomQuiet(page);
      await expect(page.locator('.task-editor')).toBeVisible();
      return page.url();
    }

    // Fills the editor's fields and saves — and, unlike a plain submitForm
    // call, waits for the save's own round trip to land before returning.
    // submitForm's click resolves as soon as the click event is dispatched,
    // not once the server has answered it, and every caller here follows a
    // save with a hard navigation (moveTo's gotoSettled) that would cancel
    // an in-flight request outright. Caught directly: the very first run of
    // this fixture never recorded an "edited" history event at all, because
    // the save that would have produced one had been cancelled by the move
    // that immediately followed it.
    async function saveTaskEditor(entries: FormEntry[]) {
      await submitForm(page, entries, '#save-task');
      await expect(page.locator('[role="status"]')).toContainText('Saved.');
    }

    // The description field is not like this editor's other fields:
    // task_editor.cpp wires its OWN changed() signal to update_preview(), an
    // extra server round trip none of the other fields trigger. fill() only
    // dispatches 'input', never 'change', so the FIRST real blur that field
    // ever gets is the one clicking Save causes — landing in the same
    // browser tick as the click itself, which Wt's client then batches into
    // ONE request. Reproduced directly: a raw capture of the POST body
    // during that click showed `task-editor-description=` empty at the top
    // level, with the real text present only inside the batched change
    // event's own parameters — never applied to the widget state save()
    // goes on to read, so the description was silently lost even though the
    // live region still reported "Saved." Neither a MutationObserver-based
    // settle nor a networkidle wait catches this: nothing mutates the DOM
    // and no request is in flight while Wt's client is still deciding
    // whether to batch, so both resolve as "quiet" long before it flushes.
    // The one signal that genuinely proves the change round trip has landed
    // is the rendered PREVIEW updating — update_preview() is what the
    // changed() signal invokes — so this waits for that, explicitly, rather
    // than guessing at a delay.
    async function saveTaskDescription(description: string) {
      await setForm(page, [['#task-editor-description', description]]);
      await page.keyboard.press('Tab');
      await expect(page.locator('.task-description-preview')).not.toHaveText('');
      await clickSettled(page, '#save-task');
      await expect(page.locator('[role="status"]')).toContainText('Saved.');
    }

    async function moveTo(title: string, destinationLabel: string) {
      await gotoSettled(page, '/tasks');
      const card = page.locator('.board-card', { hasText: title });
      await clickSettled(page, card.locator('.card-move'));
      await clickSettled(page, card.locator('.card-move-choice', { hasText: destinationLabel }));
    }

    // A card the keyboard tests further down are free to move without ever
    // emptying the "To do" column the axe scans below need populated.
    // Created FIRST, deliberately: every task lands in "To do" on creation
    // (board_view.cpp's perform_create hard-codes status::todo), ties within
    // a column sort by id ascending, and this is the lowest id on the board
    // — so it is `.board-card` first() on the page until a keyboard test
    // moves it elsewhere.
    await createTask('Keyboard move fixture');

    // Column 1, To do — stays exactly as created: no dates, no assignee.
    await createTask('Undated, unassigned');

    // Column 2, In progress — dated, typed, and assigned to the coach.
    // "With and without dates" and "with and without assignees" both need a
    // positive example, not only the negative one above.
    await createTask('Dated and assigned');
    await saveTaskEditor([
      ['#task-editor-start-date', '2026-03-01'],
      ['#task-editor-end-date', '2026-03-10'],
      ['#task-editor-type', { option: 'Mechanical' }],
      [
        `.task-editor-assignee:has-text("${taskCoachCredentials.username}") input[type="checkbox"]`,
        { checked: true },
      ],
    ]);
    await moveTo('Dated and assigned', 'In progress');

    // Column 3, Review — a markdown link in the DESCRIPTION, not the title:
    // titles render TextFormat::Plain (board_view.cpp's build_card, and the
    // comment on why), so a link typed into one would show as literal
    // brackets, never an anchor. The description goes through
    // content::markdown_to_html, and is what both axe and the dedicated
    // editor scan below actually need populated.
    const linkedTaskUrl = await createTask('Has a linked description');
    await saveTaskDescription('See the drawing: [reference](https://grabcad.com/model).');
    linkedTaskPath = new URL(linkedTaskUrl).pathname;
    await moveTo('Has a linked description', 'Review');

    // Column 4, Done.
    await createTask('Finished last week');
    await moveTo('Finished last week', 'Done');

    await page.close();
  });

  test('the populated board has no accessibility violations', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    // Asserted before scanning, not after: a scan of an empty board passes
    // axe trivially and proves nothing, which is the exact hole
    // docs/known-issues.md records for the tier-2 renderers before it was
    // closed.
    await expect(page.locator('.board-card')).not.toHaveCount(0);

    const results = await new AxeBuilder({ page }).analyze();
    if (results.violations.length > 0) {
      console.error(
        results.violations
          .map(
            (v) =>
              `  [${v.impact}] ${v.id}: ${v.help}\n    ${v.nodes.map((n) => n.target.join(' ')).join('\n    ')}`,
          )
          .join('\n'),
      );
    }
    expect(results.violations).toEqual([]);
  });

  test('the populated timeline has no accessibility violations', async ({ page }) => {
    await gotoSettled(page, '/tasks/timeline');
    await expect(page.locator('table caption')).toBeVisible();

    const results = await new AxeBuilder({ page }).analyze();
    expect(results.violations).toEqual([]);
  });

  test('the settings screen has no accessibility violations', async ({ page }) => {
    await gotoSettled(page, '/tasks/settings');
    await expect(page.locator('.tasks-settings-type-list li')).not.toHaveCount(0);

    const results = await new AxeBuilder({ page }).analyze();
    expect(results.violations).toEqual([]);
  });

  test('a task editor has no accessibility violations, and its markdown link renders as a real anchor', async ({
    page,
  }) => {
    await gotoSettled(page, linkedTaskPath);
    // Not just "axe is silent" — the actual behaviour the description field
    // exists for: CommonMark in, a real <a href> out.
    await expect(page.locator('.task-description-preview a')).toHaveAttribute(
      'href',
      'https://grabcad.com/model',
    );

    const results = await new AxeBuilder({ page }).analyze();
    expect(results.violations).toEqual([]);
  });

  test('settings can be saved twice across request boundaries, and the audit log stays correct', async ({
    page,
  }) => {
    // The regression this test exists to catch: settings_view's actor-lookup
    // wiring once captured render_context by reference, so the FIRST save
    // worked and a later one — in a genuinely separate request — dereferenced
    // an already-destroyed object (fixed in 526bb9b). Only a real second
    // save across request boundaries reliably reaches that class of bug; a
    // unit fixture cannot, because stack reuse after the first call is
    // nondeterministic. Two real submitForm round trips, not one call twice.
    await gotoSettled(page, '/tasks/settings');

    const toggleId = '#tasks-settings-allow_abandon';
    const before = await page.locator(toggleId).isChecked();

    // toHaveCount is a polling assertion; a one-shot .count() read here would
    // be a race of its own, since the live region can still be showing
    // "Settings saved." from the FIRST save at the exact moment the SECOND
    // save's own response is still in flight — the text alone does not
    // prove which save produced it.
    await submitForm(page, [[toggleId, { checked: !before }]], '#tasks-settings-save');
    await expect(page.locator('[role="status"]')).toContainText('Settings saved.');
    await expect(page.locator('table tbody tr')).toHaveCount(1);

    await submitForm(page, [[toggleId, { checked: before }]], '#tasks-settings-save');
    await expect(page.locator('[role="status"]')).toContainText('Settings saved.');
    await expect(page.locator('table tbody tr')).toHaveCount(2);

    // The log itself stays legible after the second save, not just present:
    // newest first, naming the field that actually changed.
    await expect(page.locator('table tbody tr').first()).toContainText('allow_abandon');
  });

  test('a card can be moved by keyboard alone, and focus follows it', async ({ page }) => {
    await gotoSettled(page, '/tasks');

    const card = page.locator('.board-card').first();
    const title = await card.locator('.card-title').innerText();
    const move = card.locator('.card-move');

    // Reached by keyboard, not by click. axe cannot see any of this.
    await move.focus();
    await expect(move).toBeFocused();
    await expect(move).toHaveAttribute('aria-expanded', 'false');

    await page.keyboard.press('Enter');
    await expect(move).toHaveAttribute('aria-expanded', 'true');

    const choice = page.locator('.card-move-choice').first();
    const destination = await choice.innerText();
    await choice.focus();
    await page.keyboard.press('Enter');

    // The live region announced the move...
    await expect(page.locator('[role="status"]')).toContainText(`moved to ${destination}`);

    // ...and focus is on the SAME card's move button, in its new column —
    // not at the top of the document, which is where an unrestored focus
    // lands after Wt rebuilds the board.
    const moved = page.locator('.board-card', { hasText: title }).locator('.card-move');
    await expect(moved).toBeFocused();
  });

  test('the move menu closes on Escape and returns focus', async ({ page }) => {
    await gotoSettled(page, '/tasks');

    const move = page.locator('.board-card').first().locator('.card-move');
    await move.focus();
    await page.keyboard.press('Enter');
    await expect(move).toHaveAttribute('aria-expanded', 'true');

    await page.keyboard.press('Escape');
    await expect(move).toHaveAttribute('aria-expanded', 'false');
    await expect(move).toBeFocused();
  });
});

// ── 4. A student ──────────────────────────────────────────────────────────

test.describe('a student', () => {
  test.use({ storageState: studentStateFile });

  test('reaches the board but not the settings screen', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await expect(page.locator('h1')).toHaveText('Task board');

    // Not merely hidden from the nav — the route itself must refuse, the
    // same distinction admin.spec.ts's signed-in-mentor-vs-/admin assertion
    // makes.
    await gotoSettled(page, '/tasks/settings');
    await expect(page.locator('h1')).toHaveText('Page not found');
  });

  test('sees no Settings link in the sub-nav', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await expect(page.locator('.tasks-nav')).not.toContainText('Settings');
  });

  test('the board is accessible on a phone-sized viewport', async ({ page }) => {
    await page.setViewportSize({ width: 390, height: 844 });
    await gotoSettled(page, '/tasks');

    // The move control must still be present on a phone-sized viewport:
    // altinf gates its equivalent on isMobile() in the opposite direction,
    // leaving desktop with no keyboard path at all. This is the same
    // control the coach's keyboard tests above exercise — this assertion is
    // only that it EXISTS here too, not a repeat of the interaction.
    await expect(page.locator('.card-move').first()).toBeVisible();

    const results = await new AxeBuilder({ page }).analyze();
    expect(results.violations).toEqual([]);
  });
});
