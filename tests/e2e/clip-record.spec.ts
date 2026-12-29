import { expect, test, type Page } from '@playwright/test';
import { AUDIO_BACKENDS, gotoApp, waitForBespokeReady } from './helpers';

/** Recording into a note clip (docs/wasm/live-instrument.md#recording-into-a-clip) in the running app. */

/** A clip into an oscillator into the output, and nothing else. */
const setup = (page: Page) =>
  page.evaluate(() => {
    const api = window.__bespoke!;
    for (const m of api.getModules()) if (m.type !== 'transport' && m.type !== 'scale') api.deleteModule(m.id);
    const clip = api.createModule('noteclip', 60, 120);
    const osc = api.createModule('oscillator', 360, 120);
    const out = api.createModule('output', 660, 120);
    api.connectModules(clip, osc);
    api.connectModules(osc, out);
    return clip;
  });

/** [start, length, pitch, velocity] of each note. */
const notesOf = (page: Page, clip: number) =>
  page.evaluate((id) => (JSON.parse(window.__bespoke!.getNoteClip(id)!) as { notes: number[][] }).notes, clip);
const beat = (page: Page) => page.evaluate(() => window.__bespoke!.getTransportBeat());

for (const backend of [...AUDIO_BACKENDS, 'ring']) {
  test(`keys are recorded into a clip that plays them back (${backend})`, async ({ page }) => {
    await gotoApp(page, `recover=0&audio=${backend}`);
    await waitForBespokeReady(page);
    const clip = await setup(page);
    // Armed on the panel, as a user does.
    const record = (await page.evaluate((id) => window.__bespoke!.getControlRect(id, 'record'), clip))!;
    const box = (await page.locator('#canvas').boundingBox())!;
    const depth = await page.evaluate(() => window.__bespoke!.getUndoDepth());
    await page.mouse.click(box.x + record.x + record.width / 2, box.y + record.y + record.height / 2);
    expect(await page.evaluate((id) => window.__bespoke!.getControlValue(id, 'record'), clip)).toBe(1);
    expect(await page.evaluate(() => window.__bespoke!.getUndoDepth()), 'arming is no edit').toBe(depth);

    await page.locator('#playBtn').click();
    await expect.poll(() => page.evaluate(() => window.__bespoke!.getAudioStatus().state)).toBe('running');
    await page.locator('#canvas').focus();
    for (const key of ['z', 'c']) {
      await page.keyboard.down(key);
      await page.waitForTimeout(200);
      await page.keyboard.up(key);
      await page.waitForTimeout(100);
    }
    await expect.poll(async () => (await notesOf(page, clip)).length, { timeout: 15_000 }).toBe(2);
    // A key held at Stop gets its end there.
    await page.keyboard.down('b');
    await page.waitForTimeout(200);
    await page.locator('#stopBtn').click();
    await expect.poll(async () => (await notesOf(page, clip)).length).toBe(3);
    await page.keyboard.up('b');
    expect(await page.evaluate((id) => window.__bespoke!.getControlValue(id, 'record'), clip), 'Stop disarms').toBe(0);

    const notes = await notesOf(page, clip);
    expect(notes.map((note) => note[2])).toEqual([60, 64, 67]);
    for (const [start, length] of notes) {
      expect(start).toBeGreaterThanOrEqual(0);
      expect(length).toBeGreaterThan(0.1);
      expect(length).toBeLessThan(4);
    }
    expect(notes[1][0]).toBeGreaterThan(notes[0][0] + notes[0][1]);

    // One step takes the whole take back, and one brings it again.
    await page.evaluate(() => window.__bespoke!.undo());
    expect(await notesOf(page, clip)).toEqual([]);
    await page.evaluate(() => window.__bespoke!.redo());
    expect(await notesOf(page, clip)).toEqual(notes);

    // The clip plays what was recorded.
    await page.locator('#playBtn').click();
    await expect
      .poll(
        () =>
          page.evaluate(() => {
            const samples = window.__bespoke!.getOutputWaveform(2048);
            return Math.sqrt(samples.reduce((sum, s) => sum + s * s, 0) / samples.length);
          }),
        { timeout: 15_000 },
      )
      .toBeGreaterThan(0.005);
    expect(await notesOf(page, clip), 'playing it records nothing').toEqual(notes);
  });
}

test('a recorded clip is there after a reload, not armed', async ({ page }) => {
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  const clip = await setup(page);
  await page.evaluate((id) => window.__bespoke!.setControlValue(id, 'record', 1), clip);
  await page.locator('#playBtn').click();
  await expect.poll(() => beat(page)).toBeGreaterThan(0);
  await page.locator('#canvas').focus();
  await page.keyboard.press('z', { delay: 150 });
  await expect.poll(async () => (await notesOf(page, clip)).length, { timeout: 15_000 }).toBe(1);
  const notes = await notesOf(page, clip);
  // Saved while Record is on.
  const saved = await page.evaluate(() => window.__bespoke!.getStateJson());
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  const after = await page.evaluate((json) => {
    const api = window.__bespoke!;
    api.loadStateJson(json);
    const id = api.getModules().find((m) => m.type === 'noteclip')!.id;
    return { notes: JSON.parse(api.getNoteClip(id)!).notes as number[][], record: api.getControlValue(id, 'record') };
  }, saved);
  expect(after).toEqual({ notes, record: 0 });
});
