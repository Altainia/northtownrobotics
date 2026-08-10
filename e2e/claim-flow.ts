import { expect, type Page } from '@playwright/test';

import { gotoSettled, submitForm } from './wt-helpers';

// Claiming an account, with the one retry the suite allows itself.
//
// Shared because both spec files walk this form and both were measured losing
// runs on it under CPU load — admin.spec.ts to provision its fixtures,
// members.spec.ts to assert the claim flow itself.
//
// The claim page is the worst case for the races described in wt-helpers.ts,
// and not by accident. It is the only screen in the suite that is reached cold
// (a fresh session, a fresh bootstrap upgrade), typed into immediately, and
// submitted immediately — so the bootstrap tree swap has the smallest possible
// window in which to have finished, and the value being typed is the one thing
// on the page. Every settle in wt-helpers.ts applies here and still leaves a
// residual window, measured at roughly 1 loaded run in 5 across two forms.
//
// So this retries, and it is safe to retry for a reason specific to this form
// rather than a general hope: **a submission that does not succeed does not
// consume the link.** claim_page validates the password before redeeming the
// token, which is a property members.spec.ts asserts directly ("A rejected
// password must not consume the link"). The three failure states are therefore
// all recoverable, and they are told apart explicitly rather than by a timeout:
//
//   - claimed  → done.
//   - rejected → the posted password was empty or short, i.e. the value was
//                lost to a tree swap. The link is untouched. Reload, retype.
//   - pending  → the submission reached no handler at all, so nothing was
//                announced. The link is untouched. Reload, retype.
//   - spent    → raised immediately, never retried. If the link is gone then a
//                previous attempt DID succeed server-side and simply failed to
//                say so, and retrying can only produce a confusing timeout.
//                The error says that, so the next reader is not left guessing.
export type ClaimOutcome = 'claimed' | 'rejected' | 'spent' | 'pending';

// Read the page and say which of the four states it is in.
//
// "At least 8 characters..." is the field's permanent HELP text, so it cannot
// be the rejection signal; "Please choose a password..." is the error
// claim_page renders and only appears on a refusal.
export async function claimOutcome(page: Page, timeout = 8_000): Promise<ClaimOutcome> {
  const main = page.locator('main');
  let outcome: ClaimOutcome = 'pending';
  try {
    await expect
      .poll(
        async () => {
          const text = (await main.textContent()) ?? '';
          if (text.includes('password is set')) outcome = 'claimed';
          else if (text.includes('no longer valid')) outcome = 'spent';
          else if (text.includes('Please choose a password')) outcome = 'rejected';
          else outcome = 'pending';
          return outcome;
        },
        { timeout },
      )
      .not.toBe('pending');
  } catch {
    // Deliberately not fatal: 'pending' is a real answer here, and the caller
    // recovers from it. Throwing would turn a recoverable lost click into the
    // confusing timeout this whole helper exists to stop producing.
  }
  return outcome;
}

// Open the link and set the password, insisting until one of the terminal
// states is reached. Leaves the page on the claimed screen.
//
// A NEGATIVE RESULT worth recording, because it looks like an obvious
// improvement and is not. The reload at the top of each attempt was removed
// once, on the reasoning that a fresh load re-enters the progressive-bootstrap
// race and that retrying into the already-rebuilt form on screen must be safer.
// It is not: measured over five loaded runs it took this from 4 clean / 1 to
// 2 clean / 3, with every attempt refused and the whole budget spent. Whatever
// state the claim widget is in after a refusal, re-submitting into it does not
// deliver the value — only a fresh page does. The reload stays.
//
// Five attempts rather than three. A refusal is detected in about a second, so
// the extra attempts are nearly free on the failure that actually occurs, and
// the poll below is capped at 8s so even an all-pending run stays inside the
// callers' timeouts.
export async function claimAccount(page: Page, claimPath: string, password: string) {
  for (let attempt = 1; attempt <= 5; attempt++) {
    await gotoSettled(page, claimPath);
    await expect(page.locator('#claim-password')).toBeVisible();
    await submitForm(page, [['#claim-password', password]], '.claim-submit');

    const outcome = await claimOutcome(page);
    if (outcome === 'claimed') {
      return;
    }
    if (outcome === 'spent') {
      throw new Error(
        `e2e: the claim link is already spent — an earlier attempt succeeded ` +
          `server-side without announcing it, so this account cannot be claimed again`,
      );
    }
    // 'rejected' or 'pending': the link is still good. Reload and retype.
  }

  throw new Error(
    `e2e: the claim form neither accepted nor refused a valid password in 5 attempts`,
  );
}
