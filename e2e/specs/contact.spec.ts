import { test, expect } from '@playwright/test';
import { expectToastContaining } from '../toasts';

// The contact page ships with published:false. global-setup publishes it in
// e2e/.content/, which is what the test server reads — so these tests always
// run, without changing what the site ships.
//
// There is deliberately no test.skip here. A spec that can skip itself is a
// spec that stops running the day someone changes a fixture, and nobody
// notices.
test.describe('contact form', () => {
  test.beforeEach(async ({ page }) => {
    const response = await page.goto('/contact');
    expect(response?.status()).toBeLessThan(400);
    // Fail loudly if global-setup did not publish it, rather than skipping.
    await expect(page.locator('main h1')).not.toContainText('Page not found');
  });

  test('every control has a real label', async ({ page }) => {
    for (const id of ['contact-name', 'contact-email', 'contact-body']) {
      const label = page.locator(`label[for="${id}"]`);
      await expect(label).toHaveCount(1);
      await expect(label).not.toBeEmpty();
    }
  });

  test('submitting empty flags the required fields and focuses the summary', async ({ page }) => {
    // Submitting immediately after page load is itself caught by the
    // honeypot timer (contact::validate checks too_fast before
    // missing_required), which would give the generic abuse message rather
    // than the per-field errors this test is actually about. Wait past the
    // minimum submit time first, same as the other validation-focused tests.
    await page.waitForTimeout(3500);
    await page.locator('main .button-primary').click();

    await expect(page.locator('#form-summary')).toBeVisible();
    await expect(page.locator(':focus')).toHaveAttribute('id', 'form-summary');

    await expect(page.locator('#contact-name-error')).not.toBeEmpty();
    await expect(page.locator('#contact-name')).toHaveAttribute('aria-invalid', 'true');
  });

  test('an implausible email is reported on the email field', async ({ page }) => {
    await page.fill('#contact-name', 'A. Parent');
    await page.fill('#contact-email', 'nope');
    await page.fill('#contact-body', 'Hello there');

    // Wait past the minimum submit time so the honeypot timer is not what fires.
    await page.waitForTimeout(3500);
    await page.locator('main .button-primary').click();

    await expect(page.locator('#contact-email-error')).not.toBeEmpty();
    await expect(page.locator('#contact-email')).toHaveAttribute('aria-invalid', 'true');
  });

  test('a submission faster than the minimum is refused without naming the control', async ({ page }) => {
    await page.fill('#contact-name', 'A. Parent');
    await page.fill('#contact-email', 'parent@example.com');
    await page.fill('#contact-body', 'Hello there');
    await page.locator('main .button-primary').click();

    const summary = page.locator('#form-summary');
    await expect(summary).toBeVisible();
    // The message must not reveal which control fired.
    await expect(summary).not.toContainText(/honeypot|too fast|rate/i);
  });

  test('a valid submission is confirmed through a live region', async ({ page }) => {
    await page.fill('#contact-name', 'A. Parent');
    // At the e2e sender domain (contact-fixtures.ts), which is how the
    // serial-after-all project's cleanup recognises this message as the suite's.
    await page.fill('#contact-email', 'parent@example.invalid');
    await page.fill('#contact-body', 'How does my student join?');

    await page.waitForTimeout(3500);
    await page.locator('main .button-primary').click();

    // A toast, said in the page's one polite live region.
    await expect(page.locator('#toasts-live')).toHaveAttribute('aria-live', 'polite');
    await expectToastContaining(page, 'received');
    await expect(page.locator('#contact-name')).toHaveValue('');
  });

  test('the honeypot is hidden from assistive technology', async ({ page }) => {
    const honeypot = page.locator('.honeypot');
    await expect(honeypot).toHaveAttribute('aria-hidden', 'true');
    await expect(honeypot.locator('input')).toHaveAttribute('tabindex', '-1');
  });
});
