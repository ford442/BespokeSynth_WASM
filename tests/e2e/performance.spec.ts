import AxeBuilder from '@axe-core/playwright';
import { expect, test, type Page } from '@playwright/test';
import { chooseFileMenuItem, gotoApp, waitForBespokeReady } from './helpers';

/** Snapshots, macros and the performance view (docs/wasm/live-instrument.md#snapshots). */

const view = '#performanceView';

async function addPatch(page: Page): Promise<{ gain: number; filter: number; snapshots: number; macro: number }> {
  return page.evaluate(() => {
    const api = window.__bespoke!;
    return {
      gain: api.createModule('gain', 700, 300),
      filter: api.createModule('filter', 700, 500),
      snapshots: api.createModule('snapshots', 100, 300),
      macro: api.createModule('macro', 400, 300),
    };
  });
}

const control = (page: Page, id: number, name: string) =>
  page.evaluate(([module, param]) => window.__bespoke!.getControlValue(module, param), [id, name] as const);
const setControl = (page: Page, id: number, name: string, value: number) =>
  page.evaluate(([module, param, v]) => window.__bespoke!.setControlValue(module, param, v), [id, name, value] as const);

/** Middle of a snapshots module's slot on the page: four columns of 22 px rows under the inputs. */
async function slotCenter(page: Page, id: number, slot: number): Promise<{ x: number; y: number }> {
  const box = (await page.locator('#canvas').boundingBox())!;
  const info = (await page.evaluate((module) => window.__bespoke!.getModuleInfo(module), id)) as Record<string, number>;
  const width = info.width - 20;
  const x = info.screenX + (10 + (width * ((slot % 4) + 0.5)) / 4) * info.scale;
  return { x: box.x + x, y: box.y + info.screenY + (63 + 22 * Math.floor(slot / 4)) * info.scale };
}

test.beforeEach(async ({ page }) => {
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
});

test('a slot brings the controls back, also after a reload', async ({ page }) => {
  const { gain, filter, snapshots } = await addPatch(page);
  await setControl(page, gain, 'gain', 0.25);
  await setControl(page, filter, 'cutoff', 500);
  const slot = await slotCenter(page, snapshots, 1);
  await page.mouse.click(slot.x, slot.y);
  const filled = () => page.evaluate(() => window.__bespoke!.getPerformance().scenes[0].slots.map((s) => s.filled));
  expect((await filled()).indexOf(true)).toBe(1);

  await setControl(page, gain, 'gain', 0.9);
  await setControl(page, filter, 'cutoff', 5000);
  await page.mouse.click(slot.x, slot.y);
  expect(await control(page, gain, 'gain')).toBeCloseTo(0.25, 5);
  expect(await control(page, filter, 'cutoff')).toBeCloseTo(500, 2);

  // One undo step for the whole recall.
  expect(await page.evaluate(() => window.__bespoke!.undo())).toBe(true);
  expect(await control(page, gain, 'gain')).toBeCloseTo(0.9, 5);
  expect(await control(page, filter, 'cutoff')).toBeCloseTo(5000, 1);

  const saved = await page.evaluate(() => window.__bespoke!.getStateJson());
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  const recalled = await page.evaluate((json) => {
    const api = window.__bespoke!;
    api.loadStateJson(json);
    const scenes = api.getPerformance().scenes[0];
    const ok = api.recallScene(scenes.id, 1);
    const idOf = (type: string) => api.getModules().filter((m) => m.type === type).at(-1)!.id;
    return { ok, gain: api.getControlValue(idOf('gain'), 'gain'), cutoff: api.getControlValue(idOf('filter'), 'cutoff') };
  }, saved);
  expect(recalled.ok).toBe(true);
  expect(recalled.gain).toBeCloseTo(0.25, 5);
  expect(recalled.cutoff).toBeCloseTo(500, 2);
});

test('P opens the performance view with pins, macros and slots, and the canvas stays locked', async ({ page }) => {
  const { gain, filter, snapshots, macro } = await addPatch(page);
  await page.evaluate(
    ([g, f, s]) => {
      const api = window.__bespoke!;
      api.setPinned(g, 'gain', true);
      api.setPinned(f, 'type', true);
      api.setControlValue(g, 'gain', 0.2);
      api.captureScene(s, 0);
      api.setControlValue(g, 'gain', 0.6);
      api.captureScene(s, 1);
    },
    [gain, filter, snapshots] as const,
  );
  await page.locator('#canvas').focus();
  await page.keyboard.press('p');
  await expect(page.locator(view)).toBeVisible();

  // Dragging a control moves it; the slot buttons recall.
  const knob = page.getByRole('slider', { name: 'Gain gain' });
  const box = (await knob.boundingBox())!;
  expect(box.height).toBeGreaterThanOrEqual(120);
  await page.mouse.move(box.x + 40, box.y + 110);
  await page.mouse.down();
  await page.mouse.move(box.x + 40, box.y + 60, { steps: 4 });
  await page.mouse.up();
  expect(await control(page, gain, 'gain')).toBeGreaterThan(0.7);
  await page.getByRole('button', { name: 'Slot 1', exact: true }).click();
  expect(await control(page, gain, 'gain')).toBeCloseTo(0.2, 5);
  await expect(knob).toHaveAttribute('aria-valuetext', '0.20');
  await expect(page.getByRole('button', { name: 'Slot 1', exact: true })).toHaveAttribute('aria-pressed', 'true');

  // A tap steps a choice; the keyboard works a macro knob.
  const type = page.getByRole('slider', { name: 'Filter type' });
  const before = await control(page, filter, 'type');
  await type.click();
  expect(await control(page, filter, 'type')).not.toBe(before);
  const knobs = page.locator('.perf-grid--macros [role="slider"]');
  await expect(knobs).toHaveCount(8);
  await setControl(page, macro, 'macro3', 0);
  await expect(knobs.nth(2)).toHaveAttribute('aria-valuenow', '0');
  await knobs.nth(2).focus();
  await page.keyboard.press('End');
  expect(await control(page, macro, 'macro3')).toBe(1);

  // Nothing underneath can be rewired.
  const count = () => page.evaluate(() => window.__bespoke!.getModuleCount());
  const modules = await count();
  await page.keyboard.press('Control+a');
  await page.keyboard.press('Delete');
  await page.keyboard.press('/');
  expect(await count()).toBe(modules);
  expect(await page.evaluate(() => window.__bespoke!.isSpawnMenuOpen())).toBe(false);
  expect(await page.locator('#container').evaluate((e) => (e as HTMLElement).inert)).toBe(true);

  await page.keyboard.press('p');
  await expect(page.locator(view)).toBeHidden();
  await page.keyboard.press('/');
  expect(await page.evaluate(() => window.__bespoke!.isSpawnMenuOpen())).toBe(true);
  // While the canvas takes text, P is a letter.
  await page.keyboard.press('p');
  await expect(page.locator(view)).toBeHidden();
});

test('controls can be pinned, moved and named with the keyboard, and are saved with the patch', async ({ page }) => {
  const { gain, filter, snapshots } = await addPatch(page);
  await page.evaluate((s) => window.__bespoke!.captureScene(s, 0), snapshots);
  await chooseFileMenuItem(page, 'performanceViewBtn');
  await page.locator('#perfArrangeBtn').focus();
  await page.keyboard.press('Enter');
  for (const key of [`${gain}:gain`, `${filter}:cutoff`]) {
    await page.locator('#perfPinPicker').selectOption(key);
    await page.getByRole('button', { name: 'Pin', exact: true }).focus();
    await page.keyboard.press('Enter');
  }
  const pins = () => page.evaluate(() => window.__bespoke!.getPerformance().pins);
  expect((await pins()).map((pin) => pin.control)).toEqual(['gain', 'cutoff']);
  await page.getByRole('button', { name: /Move earlier: Filter/ }).focus();
  await page.keyboard.press('Enter');
  expect((await pins()).map((pin) => pin.control)).toEqual(['cutoff', 'gain']);

  // By dragging, too.
  const grips = page.locator('.perf-tile__grip');
  await grips.nth(0).scrollIntoViewIfNeeded();
  const from = (await grips.nth(0).boundingBox())!;
  const to = (await grips.nth(1).boundingBox())!;
  await page.mouse.move(from.x + 20, from.y + 20);
  await page.mouse.down();
  await page.mouse.move(to.x + 20, to.y + 20, { steps: 4 });
  await page.mouse.up();
  expect((await pins()).map((pin) => pin.control)).toEqual(['gain', 'cutoff']);

  const name = page.getByLabel('Name of slot 1', { exact: true });
  await name.fill('Drop');
  await name.press('Enter');
  await expect.poll(() => page.evaluate(() => window.__bespoke!.getPerformance().scenes[0].slots[0].name)).toBe('Drop');

  const saved = await page.evaluate(() => window.__bespoke!.getStateJson());
  await page.keyboard.press('Escape');
  await expect(page.locator(view)).toBeHidden();
  await expect(page.locator('#fileMenuBtn')).toBeFocused();
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  await page.evaluate((json) => window.__bespoke!.loadStateJson(json), saved);
  expect((await pins()).map((pin) => pin.control)).toEqual(['gain', 'cutoff']);
  await page.keyboard.press('p');
  await expect(page.getByRole('button', { name: 'Drop', exact: true })).toBeVisible();
});

test('axe finds nothing serious in the performance view, playing or arranging', async ({ page }) => {
  const { gain, snapshots } = await addPatch(page);
  await page.evaluate(
    ([g, s]) => {
      window.__bespoke!.setPinned(g, 'gain', true);
      window.__bespoke!.captureScene(s, 0);
    },
    [gain, snapshots] as const,
  );
  await page.keyboard.press('p');
  const serious = async () => {
    const { violations } = await new AxeBuilder({ page }).include(view).analyze();
    return violations
      .filter(({ impact }) => impact === 'serious' || impact === 'critical')
      .map(({ id, nodes }) => `${id}: ${nodes.map((node) => node.target.join(' ')).join(', ')}`);
  };
  expect(await serious()).toEqual([]);
  await page.locator('#perfArrangeBtn').click();
  expect(await serious()).toEqual([]);
  const small = await page.locator(`${view} button:visible, ${view} select:visible`).evaluateAll((all) =>
    all
      .map((element) => [element.textContent, element.getBoundingClientRect().height, element.getBoundingClientRect().width] as const)
      .filter(([, height, width]) => height < 44 || width < 44),
  );
  expect(small).toEqual([]);
});

test('the live set demo steps through its slots on the bar lines, holding the screen awake', async ({ page }) => {
  await page.addInitScript(() => {
    const log: string[] = [];
    (window as unknown as { wakeLog: string[] }).wakeLog = log;
    Object.defineProperty(navigator, 'wakeLock', {
      configurable: true,
      value: {
        request: () => {
          log.push('request');
          return Promise.resolve({
            release: () => {
              log.push('release');
              return Promise.resolve();
            },
            addEventListener: () => undefined,
          });
        },
      },
    });
  });
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  await page.evaluate(() => window.__bespoke!.loadBundledLayout('/resource/demos/live-set.json'));
  // Four bars at the top tempo: a section every 2.4 s.
  const transport = await page.evaluate(() => window.__bespoke!.getModules().find((m) => m.type === 'transport')!.id);
  await setControl(page, transport, 'bpm', 400);
  await page.keyboard.press('p');
  await page.locator('#perfPlayBtn').click();
  const slot = (name: string) => page.getByRole('button', { name, exact: true });
  await expect(slot('Intro')).toHaveAttribute('aria-pressed', 'true');
  await expect(slot('Build')).toHaveAttribute('aria-pressed', 'true', { timeout: 10_000 });
  await expect(slot('Drop')).toHaveAttribute('aria-pressed', 'true', { timeout: 10_000 });
  await expect.poll(() => page.locator('.perf-meter').getAttribute('aria-valuenow').then(Number)).toBeGreaterThan(-60);
  const wake = () => page.evaluate(() => (window as unknown as { wakeLog: string[] }).wakeLog);
  expect(await wake()).toEqual(['request']);
  await page.locator('#perfPlayBtn').click();
  await expect.poll(wake).toEqual(['request', 'release']);
});
