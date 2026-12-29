import AxeBuilder from '@axe-core/playwright';
import { test, expect, type Page } from '@playwright/test';
import { chooseFileMenuItem, gotoApp, openAdvancedSettings, waitForBespokeReady } from './helpers';

async function seriousViolations(page: Page): Promise<string[]> {
  const { violations } = await new AxeBuilder({ page }).analyze();
  return violations
    .filter((violation) => violation.impact === 'serious' || violation.impact === 'critical')
    .map((violation) => `${violation.id}: ${violation.nodes.map((node) => node.target.join(' ')).join(', ')}`);
}

/** Tabs until the focused element matches, the way a keyboard user gets there. */
async function tabTo(page: Page, selector: string, limit = 80): Promise<void> {
  for (let i = 0; i < limit; i += 1) {
    if (await page.evaluate((s) => document.activeElement?.matches(s) ?? false, selector)) return;
    await page.keyboard.press('Tab');
  }
  throw new Error(`Tab never reached ${selector}`);
}

test.describe('Accessibility', () => {
  test.beforeEach(async ({ page }) => {
    await gotoApp(page, 'recover=0');
    await waitForBespokeReady(page);
  });

  test('axe finds nothing serious in the page, its menus or its dialogs', async ({ page }) => {
    expect(await seriousViolations(page)).toEqual([]);

    await page.locator('#fileMenuBtn').click();
    expect(await seriousViolations(page)).toEqual([]);
    await page.keyboard.press('Escape');

    await openAdvancedSettings(page);
    expect(await seriousViolations(page)).toEqual([]);
    await page.keyboard.press('Escape');

    await chooseFileMenuItem(page, 'exportWavBtn');
    expect(await seriousViolations(page)).toEqual([]);
    await page.keyboard.press('Escape');

    await page.locator('#canvas').focus();
    await tabTo(page, '#paramOutline summary');
    await page.keyboard.press('Enter');
    await expect(page.locator('#paramOutline')).toBeVisible();
    expect(await seriousViolations(page)).toEqual([]);
  });

  test("a filter's cutoff can be changed with the keyboard alone, and undone", async ({ page }) => {
    const filter = await page.evaluate(() => window.__bespoke!.createModule('filter', 400, 300));
    const cutoff = () => page.evaluate((id) => window.__bespoke!.getControlValue(id, 'cutoff'), filter);
    const before = await cutoff();

    await expect(page.locator('#canvas')).toHaveAttribute('aria-label', 'Patch canvas');
    await page.locator('#canvas').focus();
    await tabTo(page, `#paramOutline summary[data-key="module:${filter}"]`);
    await page.keyboard.press('Enter');
    await page.keyboard.press('Tab');
    const slider = page.locator(`#param-${filter}-cutoff`);
    await expect(slider).toBeFocused();
    await expect(slider).toHaveAttribute('aria-valuetext', String(Math.round(before)));

    for (let i = 0; i < 20; i += 1) await page.keyboard.press('ArrowRight');
    const after = await cutoff();
    expect(after).toBeGreaterThan(before * 1.1);
    await expect(slider).toHaveAttribute('aria-valuetext', String(Math.round(after)));
    // Our own edit must not take focus away when the outline catches up with it.
    await page.waitForTimeout(700);
    await expect(slider).toBeFocused();

    // One burst of arrows is one undo step, and the slider follows.
    await page.keyboard.press('Control+z');
    expect(await cutoff()).toBeCloseTo(before, 1);
    await expect(slider).toHaveAttribute('aria-valuetext', String(Math.round(before)));
  });

  test('the outline follows the patch and settles when nothing changes', async ({ page }) => {
    const summaries = page.locator('#paramOutline summary[data-key^="module:"]');
    const count = () => page.evaluate(() => window.__bespoke!.getModuleCount());
    await expect(summaries).toHaveCount(await count());
    await page.evaluate(() => window.__bespoke!.createModule('filter', 400, 300));
    await expect(summaries).toHaveCount(await count());

    // Reading the outline is not an edit: left alone, it stops touching the DOM.
    await page.waitForTimeout(700);
    const mutations = await page.evaluate(
      () =>
        new Promise<number>((resolve) => {
          let seen = 0;
          const observer = new MutationObserver((records) => (seen += records.length));
          observer.observe(document.querySelector('#paramOutline')!, { subtree: true, childList: true, attributes: true });
          window.setTimeout(() => {
            observer.disconnect();
            resolve(seen);
          }, 1000);
        }),
    );
    expect(mutations).toBe(0);
  });

  test('step patterns and notes can be read and edited as a grid', async ({ page }) => {
    const [drums, clip] = await page.evaluate(() => {
      const api = window.__bespoke!;
      const ids = [api.createModule('drumseq', 300, 300), api.createModule('noteclip', 600, 300)];
      api.setNoteClip(ids[1], '{"length":8,"notes":[[0,1,60,0.5],[5,0.5,64,0.5]]}');
      return ids;
    });
    const kick = () => page.evaluate((id) => window.__bespoke!.getControlValue(id, 'kick'), drums);
    const notes = () =>
      page.evaluate((id) => (JSON.parse(window.__bespoke!.getNoteClip(id)) as { notes: number[][] }).notes, clip);
    const openGrid = async (id: number) => {
      await page.locator('#canvas').focus();
      await tabTo(page, `#paramOutline summary[data-key="module:${id}"]`);
      await page.keyboard.press('Enter');
      await tabTo(page, `#paramOutline summary[data-key="pattern:${id}"]`);
      await page.keyboard.press('Enter');
      await tabTo(page, '#paramOutline [role="gridcell"] button');
    };
    const cell = page.locator('#paramOutline [role="gridcell"] button:focus');

    // Steps: one word of the module's own controls, one undo step each.
    await openGrid(drums);
    await expect(cell).toHaveAttribute('aria-label', 'Kick, step 1, on');
    expect(await kick()).toBe(0x1111);
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('Enter');
    expect(await kick()).toBe(0x1113);
    await expect(cell).toHaveAttribute('aria-pressed', 'true');
    await page.keyboard.press('n');
    await expect(cell).toHaveAttribute('aria-label', 'Hat, step 3, on');
    expect(await seriousViolations(page)).toEqual([]);
    await page.keyboard.press('Control+z');
    expect(await kick()).toBe(0x1111);

    // Notes: the same keys, and Shift and Control for what a note has besides.
    await openGrid(clip);
    await expect(cell).toHaveAttribute('aria-label', 'C4, bar 1 beat 1, note, 1 beat, velocity 64');
    await page.keyboard.press('Shift+ArrowRight');
    await expect(cell).toHaveAttribute('aria-label', 'C4, bar 1 beat 1, note, 1.25 beats, velocity 64');
    await page.keyboard.press('Control+ArrowUp');
    await expect(cell).toHaveAttribute('aria-label', 'C#4, bar 1 beat 1, note, 1.25 beats, velocity 64');
    await page.keyboard.press('ArrowDown');
    await page.keyboard.press('Space');
    expect((await notes()).map((note) => note.slice(0, 3))).toEqual([[0, 0.25, 60], [0, 1.25, 61], [5, 0.5, 64]]);
    await page.keyboard.press('n');
    await expect(cell).toHaveAttribute('aria-label', 'E4, bar 2 beat 2, note, 0.5 beats, velocity 64');
    expect(await seriousViolations(page)).toEqual([]);
    // The transport and the module are untouched by keys typed here.
    expect(await page.evaluate(() => window.__bespoke!.getModuleCount())).toBeGreaterThan(2);

    await page.locator('#paramOutline .param-outline__button').focus();
    await page.keyboard.press('Enter');
    await expect(page.locator('#canvas')).toBeFocused();
    expect(await page.evaluate(() => window.__bespoke!.getNoteEditor().open)).toBe(true);
    await page.keyboard.press('Control+ArrowRight');
    await expect(page.locator('#noteEditorStatus')).toHaveText('C#4, bar 1 beat 1, 1.25 beats, velocity 64');
  });

  test('reduced motion holds the cable animation still', async ({ page }) => {
    /** Whether two forced draws in a row differ (shader time advances between them). */
    const animates = () =>
      page.evaluate(() => {
        const draw = () => {
          window.__bespoke!.renderFrame();
          return document.querySelector<HTMLCanvasElement>('#canvas')!.toDataURL();
        };
        const first = draw();
        for (let i = 0; i < 20; i += 1) draw();
        return draw() !== first;
      });
    expect(await animates()).toBe(true);
    await page.emulateMedia({ reducedMotion: 'reduce' });
    await expect.poll(animates).toBe(false);
  });
});
