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
// Only two states are TERMINAL, and only they are polled for.
//
// An earlier version polled for the rejection too and used it to drive the
// retry. That is wrong as soon as the retry stops reloading (see below): the
// refusal text from the previous attempt is still on screen, so the poll reads
// it instantly and reports a refusal that has not happened yet. Success and
// "no longer valid" cannot be stale in that way — neither can be on screen
// before the submission that produces it.
//
// Anything else means "not claimed, and the link is not consumed", which is
// the only distinction the retry actually needs.
export async function claimOutcome(page: Page, timeout = 12_000): Promise<ClaimOutcome> {
  const main = page.locator('main');
  let outcome: ClaimOutcome = 'pending';
  try {
    await expect
      .poll(
        async () => {
          const text = (await main.textContent()) ?? '';
          if (text.includes('password is set')) outcome = 'claimed';
          else if (text.includes('no longer valid')) outcome = 'spent';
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

// Was the last thing this page said a refusal? Used only to word the final
// error, never to decide whether to retry.
async function looksRejected(page: Page): Promise<boolean> {
  const text = (await page.locator('main').textContent()) ?? '';
  return text.includes('Please choose a password');
}

// Open the link and set the password, insisting until one of the terminal
// states is reached. Leaves the page on the claimed screen.
export async function claimAccount(page: Page, claimPath: string, password: string) {
  // Loaded ONCE, and that is the correction that made the retry work.
  //
  // The first version reloaded before every attempt, on the reasoning that a
  // fresh page is a clean starting point. It is the opposite: a fresh load is
  // the single most dangerous moment on this screen, because it re-enters the
  // progressive-bootstrap upgrade — the very race being retried. Reloading per
  // attempt therefore did not give three independent chances, it gave three
  // draws from the same unfavourable distribution, and it was measured burning
  // all three in 5.9 seconds under load.
  //
  // A retry into the form already on screen is strictly safer: after a refusal
  // Wt has rebuilt that form and the rebuild has demonstrably landed, because
  // observing the refusal is what ended the previous wait. So the page is
  // reloaded only if the form is genuinely gone.
  await gotoSettled(page, claimPath);

  for (let attempt = 1; attempt <= 3; attempt++) {
    if ((await page.locator('#claim-password').count()) === 0) {
      await gotoSettled(page, claimPath);
    }
    await expect(page.locator('#claim-password')).toBeVisible();
    await submitForm(page, [['#claim-password', password]], '.claim-submit');

    const outcome = await claimOutcome(page);
    if (outcome === 'claimed') {
      return;
    }
    if (outcome === 'spent') {
      // On the FIRST attempt this is a real error: the link was gone before
      // this helper ever posted anything to it.
      //
      // On any later attempt it means our own earlier submission succeeded and
      // simply took longer to say so than the poll waited. That is not a
      // failure and must not be reported as one: the only submissions this link
      // ever receives are these, a refusal provably does not consume it
      // (claim_page validates before redeeming), so a consumed link can only
      // have been consumed by an earlier post OF THIS PASSWORD. The account is
      // in exactly the state the caller asked for.
      if (attempt === 1) {
        throw new Error(
          `e2e: the claim link was already spent before this attempt — it cannot be claimed`,
        );
      }
      return;
    }
  }

  const rejected = await looksRejected(page);
  throw new Error(
    rejected
      ? `e2e: the claim form refused a valid password 3 times — the posted value is being ` +
        `lost between the verified fill and the click`
      : `e2e: the claim form neither accepted nor refused a valid password in 3 attempts`,
  );
}
