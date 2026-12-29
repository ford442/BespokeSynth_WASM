import { expect, test, type Page } from '@playwright/test';
import type { NoteEditorState } from '../../src/app/noteEditor';
import { gotoApp, waitForBespokeReady } from './helpers';

/** The piano roll (docs/wasm/live-instrument.md#piano-roll) in the running app. */

type Note = [start: number, length: number, pitch: number, velocity: number];

const notes = (page: Page, id: number): Promise<Note[]> =>
  page.evaluate((clip) => (JSON.parse(window.__bespoke!.getNoteClip(clip)) as { notes: Note[] }).notes, id);
const places = async (page: Page, id: number) => (await notes(page, id)).map((note) => note.slice(0, 3));
const undoDepth = (page: Page) => page.evaluate(() => window.__bespoke!.getUndoDepth());

async function editor(page: Page): Promise<NoteEditorState> {
  const state = await page.evaluate(() => window.__bespoke!.getNoteEditor());
  if (!state.open) throw new Error('the piano roll is not open');
  return state;
}

/** Page coordinates of a beat and pitch in the open roll. */
async function pointAt(page: Page, beat: number, pitch: number): Promise<{ x: number; y: number }> {
  const box = (await page.locator('#canvas').boundingBox())!;
  const { grid, firstBeat, pxPerBeat, topPitch, rowHeight } = await editor(page);
  return {
    x: box.x + grid[0] + (beat - firstBeat) * pxPerBeat,
    y: box.y + grid[1] + (topPitch - pitch - 0.5) * rowHeight,
  };
}

async function drag(page: Page, from: { x: number; y: number }, to: { x: number; y: number }): Promise<void> {
  await page.mouse.move(from.x, from.y);
  await page.mouse.down();
  await page.mouse.move((from.x + to.x) / 2, (from.y + to.y) / 2);
  await page.mouse.move(to.x, to.y);
  await page.mouse.up();
}

async function press(page: Page, button: keyof NoteEditorState['buttons']): Promise<void> {
  const box = (await page.locator('#canvas').boundingBox())!;
  const [x, y, w, h] = (await editor(page)).buttons[button];
  await page.mouse.click(box.x + x + w / 2, box.y + y + h / 2);
}

/** A clip patched to a synth, and nothing else that sounds. */
async function clipWithSynth(page: Page, clip: string): Promise<number> {
  return page.evaluate((text) => {
    const api = window.__bespoke!;
    for (const module of api.getModules()) if (!['transport', 'scale'].includes(module.type)) api.deleteModule(module.id);
    const [id, synth, output] = [
      api.createModule('noteclip', 60, 60), api.createModule('oscillator', 420, 60), api.createModule('output', 760, 60),
    ];
    api.connectModules(id, synth);
    api.connectModules(synth, output);
    api.setNoteClip(id, text);
    return id;
  }, clip);
}

const level = (page: Page) =>
  page.evaluate(() => {
    const samples = window.__bespoke!.getOutputWaveform(2048);
    return Math.sqrt(samples.reduce((sum, s) => sum + s * s, 0) / samples.length);
  });

/** One track, "Lead": C4 for a beat, then E4 for half a one, at the patch's 120 BPM. */
const SONG = [
  0x4d, 0x54, 0x68, 0x64, 0, 0, 0, 6, 0, 0, 0, 1, 0, 96, //
  0x4d, 0x54, 0x72, 0x6b, 0, 0, 0, 27, 0, 0xff, 3, 4, 0x4c, 0x65, 0x61, 0x64, //
  0, 0x90, 60, 127, 0x60, 60, 0, 0, 64, 127, 0x30, 64, 0, 0, 0xff, 0x2f, 0,
];

test('a MIDI file is edited by mouse and by keyboard, undone, and kept over a reload', async ({ page }) => {
  await gotoApp(page);
  await waitForBespokeReady(page);
  expect(await page.evaluate((bytes) => window.__bespoke!.importMidi(bytes, 'lead.mid'), SONG)).toBe(1);
  const id = await page.evaluate(() => window.__bespoke!.getModules().filter((m) => m.type === 'noteclip').at(-1)!.id);
  expect(await places(page, id)).toEqual([[0, 1, 60], [1, 0.5, 64]]);

  // What was imported is selected: Enter opens it.
  await page.locator('#canvas').focus();
  await page.keyboard.press('Enter');
  expect((await editor(page)).moduleId).toBe(id);
  const depth = await undoDepth(page);

  // By mouse: a new note as long as the drag, and the first one a beat later and two notes up.
  await drag(page, await pointAt(page, 2.05, 67), await pointAt(page, 2.9, 67));
  expect(await places(page, id)).toEqual([[0, 1, 60], [1, 0.5, 64], [2, 1, 67]]);
  await drag(page, await pointAt(page, 0.3, 60), await pointAt(page, 3.3, 62));
  expect(await places(page, id)).toEqual([[1, 0.5, 64], [2, 1, 67], [3, 1, 62]]);
  expect(await undoDepth(page)).toBe(depth + 2);

  // By keyboard: to the first note, select it, an octave down and longer.
  await page.keyboard.press('Escape');
  await page.keyboard.press('Home');
  await page.keyboard.press('Control+ArrowRight');
  await expect(page.locator('#noteEditorStatus')).toHaveText('E4, bar 1 beat 2, 0.5 beats, velocity 127');
  await page.keyboard.press('Enter');
  await page.keyboard.press('Shift+ArrowDown');
  await page.keyboard.press('Shift+ArrowRight');
  expect(await places(page, id)).toEqual([[1, 0.75, 52], [2, 1, 67], [3, 1, 62]]);

  await page.keyboard.press('Control+z');
  expect(await places(page, id)).toEqual([[1, 0.5, 52], [2, 1, 67], [3, 1, 62]]);
  await page.keyboard.press('Control+Shift+z');
  const edited = await notes(page, id);
  expect(edited[0].slice(0, 3)).toEqual([1, 0.75, 52]);

  // The page as it is left comes back with the next visit.
  page.on('dialog', (dialog) => void dialog.accept()); // "leave page?", with unsaved work
  await page.evaluate(() => window.__bespoke!.flushRecovery());
  await page.reload();
  await waitForBespokeReady(page);
  await expect.poll(() => page.evaluate(() => window.__bespoke!.getPatchSession().origin)).toBe('recovery');
  const again = await page.evaluate(() => window.__bespoke!.getModules().filter((m) => m.type === 'noteclip').at(-1)!.id);
  expect(await notes(page, again)).toEqual(edited);

  await page.evaluate((clip) => {
    const api = window.__bespoke!;
    for (const module of api.getModules()) {
      if (!['transport', 'scale', 'noteclip'].includes(module.type)) api.deleteModule(module.id);
    }
    const synth = api.createModule('oscillator', 700, 60);
    api.connectModules(clip, synth);
    api.connectModules(synth, api.createModule('output', 900, 60));
  }, again);
  await page.locator('#playBtn').click();
  await expect.poll(() => level(page), { timeout: 15_000 }).toBeGreaterThan(0.005);
});

test('selecting, the clipboard, the wheel and the menus', async ({ page, browserName }) => {
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  const id = await clipWithSynth(page, '{"length":8,"notes":[[0,1,60,0.5],[1,1,64,0.5],[2,1,67,0.5]]}');
  await page.evaluate((clip) => window.__bespoke!.openNoteEditor(clip), id);

  await press(page, 'select');
  expect((await editor(page)).tool).toBe('select');
  await drag(page, await pointAt(page, 0.2, 66), await pointAt(page, 1.5, 59));
  expect((await editor(page)).selected).toBe(2);

  // The system clipboard carries the notes; a paste goes behind what was copied.
  if (browserName === 'chromium') {
    await page.context().grantPermissions(['clipboard-read', 'clipboard-write']);
    await page.keyboard.press('Control+c');
    await page.keyboard.press('Control+v');
    expect(await places(page, id)).toEqual([[0, 1, 60], [1, 1, 64], [2, 1, 60], [2, 1, 67], [3, 1, 64]]);
    await page.keyboard.press('Control+x');
    expect(await places(page, id)).toEqual([[0, 1, 60], [1, 1, 64], [2, 1, 67]]);
  }

  const scale = () => page.evaluate((clip) => Number(window.__bespoke!.getModuleInfo(clip).scale), id);
  const canvasScale = await scale();
  const over = await pointAt(page, 3, 60);
  await page.mouse.move(over.x, over.y);
  const before = await editor(page);
  await page.mouse.wheel(0, 100);
  await expect.poll(async () => (await editor(page)).topPitch).toBeLessThan(before.topPitch);
  await page.keyboard.down('Control');
  await page.mouse.wheel(0, -100);
  await page.keyboard.up('Control');
  await expect.poll(async () => (await editor(page)).pxPerBeat).toBeGreaterThan(before.pxPerBeat);
  expect(await scale(), 'the canvas behind it does not zoom').toBe(canvasScale);

  await press(page, 'snap');
  expect((await editor(page)).menu).toContain('* 1/16');
  await page.keyboard.press('ArrowDown');
  await page.keyboard.press('Enter');
  expect((await editor(page)).snap).toBe('1/16T');

  await press(page, 'close');
  expect(await page.evaluate(() => window.__bespoke!.getNoteEditor().open)).toBe(false);
  await page.mouse.move(over.x, over.y);
  await page.mouse.wheel(0, -100);
  await expect.poll(scale).toBeGreaterThan(canvasScale);
});

test('a clicked note is heard on the clip’s synth while the transport plays', async ({ page }) => {
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  const id = await clipWithSynth(page, '{"length":8,"notes":[]}');
  await page.evaluate((clip) => window.__bespoke!.openNoteEditor(clip), id);
  await page.locator('#playBtn').click();
  await expect.poll(() => page.evaluate(() => window.__bespoke!.getAudioStatus().state)).toBe('running');
  await expect.poll(async () => (await editor(page)).playhead).toBeGreaterThan(0);
  expect(await level(page)).toBeLessThan(1e-4);

  const box = (await page.locator('#canvas').boundingBox())!;
  const { keys } = await editor(page);
  await page.mouse.move(box.x + keys[0] + 10, box.y + keys[1] + keys[3] / 2);
  await page.mouse.down();
  await expect.poll(() => level(page), { timeout: 10_000 }).toBeGreaterThan(0.005);
  await page.mouse.up();
  await expect.poll(() => level(page), { timeout: 10_000 }).toBeLessThan(1e-4);
  expect(await notes(page, id), 'playing the keys writes nothing').toEqual([]);
});

test.describe('on a phone in landscape', () => {
  test.use({ viewport: { width: 740, height: 360 }, hasTouch: true });

  test('the roll has the whole canvas, and fingers draw, scroll and zoom', async ({ page, browserName }) => {
    test.skip(browserName !== 'chromium', 'CDP touch injection is Chromium-only');
    await gotoApp(page, 'recover=0');
    await waitForBespokeReady(page);
    const id = await clipWithSynth(page, '{"length":8,"notes":[[0,1,60,0.5]]}');
    await page.evaluate((clip) => window.__bespoke!.openNoteEditor(clip), id);
    const state = await editor(page);
    const canvas = (await page.locator('#canvas').boundingBox())!;
    expect(state.full).toBe(true);
    expect(state.panel).toEqual([0, 0, canvas.width, canvas.height]);
    expect(state.grid[3], 'room for an octave').toBeGreaterThan(12 * 10);
    for (const [name, rect] of Object.entries(state.buttons)) {
      if (rect[2] > 0) expect(Math.min(rect[2], rect[3]), name).toBeGreaterThanOrEqual(44);
    }

    const at = await pointAt(page, 4.1, 62);
    await page.touchscreen.tap(at.x, at.y);
    expect(await places(page, id)).toEqual([[0, 1, 60], [4, 0.25, 62]]);

    // Two fingers side by side: they zoom time and scroll, and draw nothing.
    const client = await page.context().newCDPSession(page);
    const fingers = (type: 'touchStart' | 'touchMove' | 'touchEnd', xs: number[]) =>
      client.send('Input.dispatchTouchEvent', {
        type, touchPoints: xs.map((x, i) => ({ x, y: at.y, id: i + 1, radiusX: 2, radiusY: 2, force: 1 })),
      });
    await fingers('touchStart', [300]);
    await fingers('touchStart', [300, 400]);
    for (const spread of [20, 40, 60]) await fingers('touchMove', [300 - spread, 400 + spread]);
    await fingers('touchEnd', []);
    const zoomed = await editor(page);
    expect(zoomed.pxPerBeat).toBeGreaterThan(state.pxPerBeat * 1.8);
    expect(zoomed.rowHeight).toBe(state.rowHeight);
    expect((await notes(page, id)).length).toBe(2);
  });
});
