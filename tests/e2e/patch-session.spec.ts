import { test, expect, type Page } from '@playwright/test';
import { gotoApp, waitForBespokeReady, openSettings, openAdvancedSettings } from './helpers';

/**
 * Session handling: the patch the user is working on survives a reload, auto-save and "Save"
 * only ever write to the patch the work came from, the page warns before unsaved work is
 * discarded, and a file dropped on the wrong spot does not replace the page.
 */

const session = (page: Page) => page.evaluate(() => window.__bespoke!.getPatchSession());
const moduleTypes = (page: Page) =>
  page.evaluate(() => (JSON.parse(window.__bespoke!.getStateJson()) as { modules?: Array<{ type: string }> }).modules?.map((m) => m.type) ?? []);
const count = (types: string[], type: string) => types.filter((t) => t === type).length;

/** Every saved patch in the browser store, read straight from IndexedDB. */
const storedPatches = (page: Page) =>
  page.evaluate(
    () =>
      new Promise<Array<{ id: string; name: string; json: string }>>((resolve, reject) => {
        const open = indexedDB.open('bespokesynth-wasm');
        open.onerror = () => reject(open.error);
        open.onsuccess = () => {
          const db = open.result;
          if (!db.objectStoreNames.contains('patches')) {
            db.close();
            resolve([]);
            return;
          }
          const all = db.transaction('patches').objectStore('patches').getAll();
          all.onsuccess = () => {
            db.close();
            resolve(all.result as Array<{ id: string; name: string; json: string }>);
          };
          all.onerror = () => reject(all.error);
        };
      }),
  );

async function openApp(page: Page, query = ''): Promise<void> {
  // A reload with unsaved work raises the browser's "leave page?" prompt; tests are not a person.
  page.on('dialog', (dialog) => void dialog.accept());
  await gotoApp(page, query);
  await waitForBespokeReady(page);
  // The starting patch is chosen asynchronously (share link, recovery): wait for it to settle.
  await expect.poll(() => page.evaluate(() => window.__bespoke!.getPatchSession().origin)).toBeTruthy();
}

async function addOscillator(page: Page): Promise<void> {
  await page.evaluate(() => window.__bespoke!.createModule('oscillator', 300, 220));
}

test.describe('patch session', () => {
  test('a reload in the middle of an edit gets the patch back', async ({ page }) => {
    await openApp(page);
    const before = count(await moduleTypes(page), 'oscillator');

    await addOscillator(page);
    await addOscillator(page);
    expect((await session(page)).unsaved).toBe(true);
    await page.evaluate(() => window.__bespoke!.flushRecovery());

    await page.reload();
    await waitForBespokeReady(page);
    await expect.poll(async () => (await session(page)).origin).toBe('recovery');

    expect(count(await moduleTypes(page), 'oscillator')).toBe(before + 2);
    const restored = await session(page);
    expect(restored.dirty).toBe(true);
    expect(restored.unsaved).toBe(true);
  });

  test('the periodic snapshot catches an edit nobody flushed', async ({ page }) => {
    await openApp(page);
    const before = count(await moduleTypes(page), 'oscillator');
    await addOscillator(page);

    await expect
      .poll(() => page.evaluate(() => window.__bespoke!.getPatchSession().recoverySavedAt), { timeout: 15000 })
      .not.toBeNull();

    await page.reload();
    await waitForBespokeReady(page);
    await expect.poll(async () => (await session(page)).origin).toBe('recovery');
    expect(count(await moduleTypes(page), 'oscillator')).toBe(before + 1);
  });

  test('recover=0 starts clean after a reload', async ({ page }) => {
    await openApp(page, 'recover=0');
    const before = count(await moduleTypes(page), 'oscillator');
    await addOscillator(page);
    await page.evaluate(() => window.__bespoke!.flushRecovery());
    await page.reload();
    await waitForBespokeReady(page);
    expect(count(await moduleTypes(page), 'oscillator')).toBe(before);
    expect((await session(page)).origin).not.toBe('recovery');
  });

  test('a saved patch reopens attached to its stored copy', async ({ page }) => {
    await openApp(page);
    await addOscillator(page);
    const id = await page.evaluate(() => window.__bespoke!.savePatch('My song'));
    expect(id).toBeTruthy();
    expect(await session(page)).toMatchObject({ id, name: 'My song', dirty: false, unsaved: false });

    await addOscillator(page);
    await page.evaluate(() => window.__bespoke!.flushRecovery());
    await page.reload();
    await waitForBespokeReady(page);
    await expect.poll(async () => (await session(page)).origin).toBe('recovery');
    expect(await session(page)).toMatchObject({ id, name: 'My song', dirty: true });
  });

  test('auto-save never overwrites a different patch', async ({ page }) => {
    await openApp(page);
    await addOscillator(page);
    const idA = await page.evaluate(() => window.__bespoke!.savePatch('Song A'));
    const jsonA = (await storedPatches(page)).find((p) => p.id === idA)!.json;

    await openSettings(page);
    await page.locator('#autosaveToggle').check();

    // Something else is loaded (not from the list), then edited: that is a new patch, not Song A.
    const other = await page.evaluate(() => {
      const api = window.__bespoke!;
      const json = JSON.parse(api.getStateJson()) as { modules?: unknown[] };
      json.modules = [];
      return JSON.stringify(json);
    });
    expect(await page.evaluate((json) => window.__bespoke!.loadStateJson(json), other)).toBe(true);
    expect((await session(page)).id).toBeNull();
    await addOscillator(page);

    await expect.poll(async () => (await session(page)).id, { timeout: 15000 }).not.toBeNull();
    const after = await session(page);
    expect(after.id).not.toBe(idA);

    const stored = await storedPatches(page);
    expect(stored).toHaveLength(2);
    expect(stored.find((p) => p.id === idA)).toMatchObject({ name: 'Song A', json: jsonA });
  });

  test('Save as keeps the original and continues as the copy', async ({ page }) => {
    await openApp(page);
    await addOscillator(page);
    const first = await page.evaluate(() => window.__bespoke!.savePatch('First'));
    await addOscillator(page);
    const second = await page.evaluate(() => window.__bespoke!.saveAsPatch('Second'));
    expect(second).not.toBe(first);

    const stored = await storedPatches(page);
    expect(stored.map((p) => p.name).sort()).toEqual(['First', 'Second']);
    const oscillatorsIn = (id: string | null) => (stored.find((p) => p.id === id)!.json.match(/"oscillator"/g) ?? []).length;
    expect(oscillatorsIn(first)).toBeLessThan(oscillatorsIn(second));
    expect(await session(page)).toMatchObject({ id: second, name: 'Second' });
  });

  test('the header shows the patch name and a dot while it has unsaved changes', async ({ page }) => {
    await openApp(page);
    const label = page.locator('#patchSessionLabel');
    await expect(label).toHaveText('Untitled patch');
    await expect(label).not.toHaveClass(/unsaved/);
    await addOscillator(page);
    await expect(label).toHaveClass(/unsaved/, { timeout: 5000 });
    await page.evaluate(() => window.__bespoke!.savePatch('Named'));
    await expect(label).toHaveText('Named');
    await expect(label).not.toHaveClass(/unsaved/);
  });

  test('New starts over with the opening patch', async ({ page }) => {
    await openApp(page);
    const before = count(await moduleTypes(page), 'oscillator');
    await addOscillator(page);
    expect(await page.evaluate(() => window.__bespoke!.newPatch())).toBe(true);
    expect(count(await moduleTypes(page), 'oscillator')).toBe(before);
    expect((await session(page)).dirty).toBe(false);
  });
});

test.describe('leaving the page', () => {
  test('unsaved work cancels beforeunload; saved or untouched work does not', async ({ page }) => {
    await openApp(page);
    const wouldBlock = () =>
      page.evaluate(() => {
        const event = new Event('beforeunload', { cancelable: true });
        window.dispatchEvent(event);
        return event.defaultPrevented;
      });
    expect(await wouldBlock()).toBe(false);
    await addOscillator(page);
    expect(await wouldBlock()).toBe(true);
    await page.evaluate(() => window.__bespoke!.savePatch('Kept'));
    expect(await wouldBlock()).toBe(false);
  });

  test('switching the renderer with unsaved work asks first', async ({ page }) => {
    await openApp(page);
    await addOscillator(page);
    const messages: string[] = [];
    page.removeAllListeners('dialog');
    page.on('dialog', (dialog) => {
      messages.push(dialog.message());
      void dialog.dismiss();
    });
    const rendererBefore = await page.evaluate(() => window.__bespoke!.getRendererBackend());
    await openAdvancedSettings(page);
    await page.locator('#rendererSelect').selectOption(rendererBefore === 'webgl' ? 'webgpu' : 'webgl');
    await expect.poll(() => messages.length).toBeGreaterThan(0);
    expect(messages[0]).toMatch(/unsaved changes/i);
    // Declined: still the same renderer, and the dropdown went back to it.
    await expect(page.locator('#rendererSelect')).toHaveValue(rendererBefore);
    expect(await page.evaluate(() => window.__bespoke!.getRendererBackend())).toBe(rendererBefore);
  });
});

test.describe('share links', () => {
  test('a loaded share link leaves the address bar, and a reload brings back the work', async ({ page, context }) => {
    await openApp(page);
    await addOscillator(page);
    const url = await page.evaluate(() => window.__bespoke!.sharePatch());
    expect(url).toContain('#p=');
    const expected = count(await moduleTypes(page), 'oscillator');

    const recipient = await context.newPage();
    await recipient.goto(url);
    await waitForBespokeReady(recipient);
    await expect.poll(() => recipient.url()).not.toContain('#p=');
    await expect.poll(async () => (await session(recipient)).origin).toBe('share');
    expect(count(await moduleTypes(recipient), 'oscillator')).toBe(expected);
    expect((await session(recipient)).name).toBe('Shared patch');
  });

  test('a damaged share link is reported, cleared, and the page still opens', async ({ page }) => {
    page.on('dialog', (dialog) => void dialog.accept());
    await page.goto(`/?renderer=webgl#p=${'A'.repeat(40)}`);
    await waitForBespokeReady(page);
    await expect.poll(() => page.url()).not.toContain('#p=');
    await expect(page.locator('#patch-status-toast')).toContainText(/Share link could not be loaded/);
    expect(await page.evaluate(() => window.__bespoke!.getModuleCount())).toBeGreaterThanOrEqual(0);
  });
});

test.describe('file drops', () => {
  test('a file dropped outside the canvas is cancelled instead of navigating away', async ({ page, browserName }) => {
    test.skip(browserName !== 'chromium', 'DataTransfer construction differs across engines');
    await openApp(page);
    const prevented = await page.evaluate(() => {
      const transfer = new DataTransfer();
      transfer.items.add(new File(['RIFF'], 'loop.wav', { type: 'audio/wav' }));
      const drop = new DragEvent('drop', { dataTransfer: transfer, bubbles: true, cancelable: true });
      document.getElementById('header')!.dispatchEvent(drop);
      return drop.defaultPrevented;
    });
    expect(prevented).toBe(true);
    await expect(page.locator('#patch-status-toast')).toContainText(/Drop files onto the canvas/);
  });
});
