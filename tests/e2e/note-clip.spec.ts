import { expect, test, type Page } from '@playwright/test';
import { AUDIO_BACKENDS, gotoApp, waitForBespokeReady } from './helpers';

/** The note clip module (docs/wasm/live-instrument.md#note-clips) in the running app. */

const DEMO = '/resource/demos/note-clips.json';

const stats = (page: Page) => page.evaluate(() => window.__bespoke!.getEngineStats()!);
const level = (page: Page) =>
  page.evaluate(() => {
    const samples = window.__bespoke!.getOutputWaveform(2048);
    return Math.sqrt(samples.reduce((sum, s) => sum + s * s, 0) / samples.length);
  });

/** Loads the demo and leaves only its melody clip audible, so what is heard is that clip. */
async function loadMelody(page: Page): Promise<number> {
  await page.evaluate((path) => window.__bespoke!.loadBundledLayout(path), DEMO);
  return page.evaluate(() => {
    const api = window.__bespoke!;
    const clips = api.getModules().filter((m) => m.type === 'noteclip');
    const melody = clips.at(-1)!.id;
    for (const clip of clips) if (clip.id !== melody) api.setNoteClip(clip.id, '{"length":4,"notes":[]}');
    const drums = api.getModules().find((m) => m.type === 'drumseq')!.id;
    for (const lane of ['kick', 'snare', 'hat', 'tom']) api.setControlValue(drums, lane, 0);
    return melody;
  });
}

for (const backend of AUDIO_BACKENDS) {
  test(`a clip is edited while it plays, without rebuilding the graph (${backend})`, async ({ page }) => {
    await gotoApp(page, `recover=0&audio=${backend}`);
    await waitForBespokeReady(page);
    const melody = await loadMelody(page);
    // Silence first: the new clip has to reach the engine that plays.
    expect(await page.evaluate((id) => window.__bespoke!.setNoteClip(id, '{"length":4,"notes":[]}'), melody)).toBe(true);
    await page.locator('#playBtn').click();
    await expect.poll(() => page.evaluate(() => window.__bespoke!.getAudioStatus().state)).toBe('running');
    await page.waitForTimeout(500);
    expect(await level(page)).toBeLessThan(1e-4);

    const before = await stats(page);
    const clip = '{"length":1,"notes":[[0,0.5,60,0.9],[0.5,0.3333333333333333,67,0.8]]}';
    expect(await page.evaluate(([id, text]) => window.__bespoke!.setNoteClip(id, text), [melody, clip] as const)).toBe(true);
    await expect.poll(() => level(page), { timeout: 10_000 }).toBeGreaterThan(0.005);
    const after = await stats(page);
    expect(after.planCompiles).toBe(before.planCompiles);
    expect(after.publishCount).toBe(before.publishCount);
    expect(after.clipPublishCount).toBe(before.clipPublishCount + 1);
    expect(await page.evaluate((id) => window.__bespoke!.getNoteClip(id), melody)).toBe(clip);

    // Undo takes the notes away again, and what is no clip changes nothing.
    expect(await page.evaluate(() => window.__bespoke!.undo())).toBe(true);
    await expect.poll(() => level(page), { timeout: 15_000 }).toBeLessThan(1e-4);
    expect(await page.evaluate((id) => window.__bespoke!.setNoteClip(id, 'not a clip'), melody)).toBe(false);
  });
}

test('dragging across the notes chooses the part that plays, and a reload keeps it', async ({ page }) => {
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  await page.evaluate((path) => window.__bespoke!.loadBundledLayout(path), DEMO);
  const clip = await page.evaluate(() => window.__bespoke!.getModules().find((m) => m.type === 'noteclip')!.id);
  const region = () =>
    page.evaluate((id) => ['start', 'length'].map((name) => window.__bespoke!.getControlValue(id, name)), clip);
  expect(await region()).toEqual([0, 0]);

  // The notes are drawn right above the Play switch, across the panel: 16 beats.
  const canvas = (await page.locator('#canvas').boundingBox())!;
  const play = (await page.evaluate((id) => window.__bespoke!.getControlRect(id, 'play'), clip))!;
  const info = (await page.evaluate((id) => window.__bespoke!.getModuleInfo(id), clip)) as Record<string, number>;
  const y = canvas.y + play.y - 50 * info.scale;
  const beat = (at: number) => canvas.x + info.screenX + (10 + ((info.width - 20) * at) / 16) * info.scale;
  const depth = await page.evaluate(() => window.__bespoke!.getUndoDepth());
  await page.mouse.move(beat(4), y);
  await page.mouse.down();
  await page.mouse.move(beat(8), y, { steps: 4 });
  await page.mouse.move(beat(12), y, { steps: 4 });
  await page.mouse.up();
  expect(await region()).toEqual([4, 8]);
  expect(await page.evaluate(() => window.__bespoke!.getUndoDepth())).toBe(depth + 1);

  const saved = await page.evaluate(() => window.__bespoke!.getStateJson());
  const notes = await page.evaluate((id) => window.__bespoke!.getNoteClip(id), clip);
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  const reloaded = await page.evaluate((json) => {
    const api = window.__bespoke!;
    api.loadStateJson(json);
    const clips = api.getModules().filter((m) => m.type === 'noteclip');
    return clips.map(({ id }) => ({
      clip: api.getNoteClip(id),
      region: ['start', 'length'].map((name) => api.getControlValue(id, name)),
    }));
  }, saved);
  expect(reloaded).toContainEqual({ clip: notes, region: [4, 8] });
});
