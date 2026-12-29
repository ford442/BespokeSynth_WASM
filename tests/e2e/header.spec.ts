import { expect, test, type Page } from '@playwright/test';
import { chooseFileMenuItem, gotoApp, openSettings, waitForBespokeReady } from './helpers';

const ALWAYS_VISIBLE = [
  '#playBtn',
  '#stopBtn',
  '#recordBtn',
  '#patchSessionLabel',
  '#audioStatus',
  '#undoBtn',
  '#redoBtn',
  '#fileMenuBtn',
  '#settingsBtn',
];
const TOUCH_TARGETS = ['#playBtn', '#stopBtn', '#recordBtn', '#undoBtn', '#redoBtn', '#fileMenuBtn', '#settingsBtn'];

async function openApp(page: Page): Promise<void> {
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
}

for (const [width, height] of [
  [390, 844],
  [768, 1024],
  [1366, 768],
] as const) {
  test(`the header is one row of 44 px targets at ${width} px`, async ({ page }) => {
    await page.setViewportSize({ width, height });
    await openApp(page);

    const header = (await page.locator('#header').boundingBox())!;
    expect(header.height).toBeLessThan(60);
    for (const selector of ALWAYS_VISIBLE) {
      const control = page.locator(selector);
      await expect(control, selector).toBeInViewport({ ratio: 1 });
      const box = (await control.boundingBox())!;
      expect(box.y + box.height, `${selector} is inside the header`).toBeLessThanOrEqual(header.y + header.height);
    }
    for (const selector of TOUCH_TARGETS) {
      const box = (await page.locator(selector).boundingBox())!;
      expect(box.width, `${selector} width`).toBeGreaterThanOrEqual(44);
      expect(box.height, `${selector} height`).toBeGreaterThanOrEqual(44);
    }
    // Trial clicks fail when another element would take the press.
    for (const selector of ['#playBtn', '#stopBtn', '#recordBtn']) {
      await page.locator(selector).click({ trial: true });
    }
    await page.locator('#playBtn').click();
    await page.locator('#stopBtn').click();
  });
}

test('Settings names the commit and the build date', async ({ page }) => {
  await openApp(page);
  await openSettings(page);
  await expect(page.locator('#buildInfo')).toHaveText(/^build ([0-9a-f]{12}|unknown), built \d{4}-\d{2}-\d{2}$/);
});

test('the File menu works from the keyboard and returns focus', async ({ page }) => {
  await openApp(page);
  const button = page.locator('#fileMenuBtn');
  const menu = page.locator('#fileMenu');

  await button.focus();
  await page.keyboard.press('Enter');
  await expect(menu).toBeVisible();
  await expect(page.locator('#newPatchBtn')).toBeFocused();
  await page.keyboard.press('ArrowDown');
  await expect(page.locator('#loadBrowserBtn')).toBeFocused();
  await page.keyboard.press('End');
  await expect(page.locator('#exportWavBtn')).toBeFocused();
  await page.keyboard.press('ArrowDown');
  await expect(page.locator('#newPatchBtn')).toBeFocused();
  await page.keyboard.press('Escape');
  await expect(menu).toBeHidden();
  await expect(button).toBeFocused();

  // A dialog opened from the menu gives focus back to the File button.
  await page.keyboard.press('ArrowDown');
  await page.keyboard.press('ArrowDown');
  await page.keyboard.press('Enter');
  const dialog = page.locator('#openPatchDialog');
  await expect(dialog).toBeVisible();
  await expect(page.locator('#patchSelect')).toBeFocused();
  await page.keyboard.press('Escape');
  await expect(dialog).toBeHidden();
  await expect(button).toBeFocused();
});

test('Settings closes on Escape and on a press elsewhere', async ({ page }) => {
  await openApp(page);
  const panel = page.locator('#settingsPanel');
  await openSettings(page);
  await page.keyboard.press('Escape');
  await expect(panel).toBeHidden();
  await expect(page.locator('#settingsBtn')).toBeFocused();

  await openSettings(page);
  await page.locator('#canvas').click({ position: { x: 20, y: 200 } });
  await expect(panel).toBeHidden();
});

test('a patch saved in this browser is listed in File, Open', async ({ page }) => {
  await openApp(page);
  page.on('dialog', (dialog) => void dialog.accept(dialog.type() === 'prompt' ? 'Header test' : undefined));
  await chooseFileMenuItem(page, 'saveBrowserBtn');
  await expect(page.locator('#patchSessionLabel')).toHaveText('Header test');

  await chooseFileMenuItem(page, 'loadBrowserBtn');
  await expect(page.locator('#patchSelect option')).toHaveText(['Header test']);
  await page.locator('#openPatchBtn').click();
  await expect(page.locator('#openPatchDialog')).toBeHidden();
});
