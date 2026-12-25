import { test, expect, type Page } from '@playwright/test';
import { gotoApp, waitForBespokeReady, chooseFileMenuItem } from './helpers';

/**
 * Phase B of the instrument platform: Rec records what the engine renders into a take in the
 * Origin Private File System (master + armed stems as 32-bit float WAVs, notes as a MIDI file),
 * and a take loads into a Sampler. Runs on the AudioWorklet engine (frames go worklet → SAB ring
 * → writer worker) and on both main-thread players, SAB ring and message port (each rendered block
 * is posted to the worker). SDL2 cannot record.
 */

interface WavSummary {
  format: number;
  channels: number;
  sampleRate: number;
  bits: number;
  frames: number;
  factFrames: number;
  rms: number;
  peak: number;
}

/** Parses a take WAV in the page (the bytes stay there) and measures it. */
async function readTakeWav(page: Page, takeId: string, file: string): Promise<WavSummary | null> {
  return page.evaluate(
    async ({ takeId, file }) => {
      const buffer = await window.__bespoke?.readTakeFile(takeId, file);
      if (!buffer) return null;
      const view = new DataView(buffer);
      const tag = (at: number) =>
        String.fromCharCode(view.getUint8(at), view.getUint8(at + 1), view.getUint8(at + 2), view.getUint8(at + 3));
      if (tag(0) !== 'RIFF' || tag(8) !== 'WAVE') return null;
      let offset = 12;
      let format = 0;
      let channels = 0;
      let sampleRate = 0;
      let bits = 0;
      let factFrames = -1;
      while (offset + 8 <= view.byteLength) {
        const id = tag(offset);
        const size = view.getUint32(offset + 4, true);
        if (id === 'fmt ') {
          format = view.getUint16(offset + 8, true);
          channels = view.getUint16(offset + 10, true);
          sampleRate = view.getUint32(offset + 12, true);
          bits = view.getUint16(offset + 22, true);
        } else if (id === 'fact') {
          factFrames = view.getUint32(offset + 8, true);
        } else if (id === 'data') {
          // The float WAV header is 58 bytes, so the data is not 4-byte aligned: copy it out.
          const floats = new Float32Array(buffer.slice(offset + 8, offset + 8 + Math.floor(size / 4) * 4));
          let sum = 0;
          let peak = 0;
          for (const v of floats) {
            sum += v * v;
            peak = Math.max(peak, Math.abs(v));
          }
          return {
            format,
            channels,
            sampleRate,
            bits,
            frames: floats.length / Math.max(1, channels),
            factFrames,
            rms: Math.sqrt(sum / Math.max(1, floats.length)),
            peak,
          };
        }
        offset += 8 + size + (size % 2);
      }
      return null;
    },
    { takeId, file },
  );
}

/** Our own SMF (no running status): track name -> channel messages, in order. */
function parseMidiTracks(bytes: number[]): Map<string, number[][]> {
  const tracks = new Map<string, number[][]>();
  let at = 14;
  const varLen = () => {
    let value = 0;
    for (;;) {
      const byte = bytes[at++];
      value = (value << 7) | (byte & 0x7f);
      if ((byte & 0x80) === 0) return value;
    }
  };
  while (at + 8 <= bytes.length) {
    const end = at + 8 + ((bytes[at + 4] << 24) | (bytes[at + 5] << 16) | (bytes[at + 6] << 8) | bytes[at + 7]);
    at += 8;
    let name = '';
    const events: number[][] = [];
    while (at < end) {
      varLen();
      if (bytes[at] === 0xff) {
        const type = bytes[at + 1];
        at += 2;
        const length = varLen();
        if (type === 0x03) name = String.fromCharCode(...bytes.slice(at, at + length));
        at += length;
      } else {
        events.push(bytes.slice(at, at + 3));
        at += 3;
      }
    }
    tracks.set(name, events);
    at = end;
  }
  return tracks;
}

/** Records about `ms` of the drum bus scene (it plays by itself) and returns the saved take.json. */
async function recordTake(page: Page, ms: number, during?: () => Promise<void>) {
  const started = await page.evaluate(() => window.__bespoke?.startRecording());
  expect(started).toBe(true);
  await expect.poll(() => page.evaluate(() => window.__bespoke?.getRecordingState().state)).toBe('recording');
  if (during) await during();
  await page.waitForTimeout(ms);
  const take = await page.evaluate(() => window.__bespoke?.stopRecording());
  expect(take).toBeTruthy();
  return take!;
}

for (const audio of ['worklet', 'ring', 'port'] as const) {
  test.describe(`Recording (${audio})`, () => {
    test('Rec writes a master WAV and an armed stem to OPFS', async ({ page }) => {
      await gotoApp(page, `renderTest=2&recover=0&audio=${audio}`);
      await waitForBespokeReady(page);

      // Arm the compressor (the drum bus) as a stem; the transport and a stepsequencer-like
      // note module cannot be armed (no audio output).
      const armed = await page.evaluate(() => {
        const api = window.__bespoke!;
        const modules = api.getModules();
        const compressor = modules.find((m) => m.type === 'compressor');
        const transport = modules.find((m) => m.type === 'transport');
        return {
          compressor: compressor ? api.setStemArmed(compressor.id, true) : false,
          transport: transport ? api.setStemArmed(transport.id, true) : null,
          list: api.getStemArmed(),
        };
      });
      expect(armed.compressor).toBe(true);
      if (armed.transport !== null) expect(armed.transport).toBe(false);
      expect(armed.list.map((stem) => stem.type)).toEqual(['compressor']);

      await expect(page.locator('#recordBtn')).toHaveText(/Rec/);
      const take = await recordTake(page, 1500);
      expect(take.complete).toBe(true);
      expect(take.backend).toBe(audio === 'worklet' ? 'worklet' : 'main-thread');
      expect(take.seconds).toBeGreaterThan(1);
      expect(take.files.map((file) => file.kind)).toEqual(['master', 'stem']);
      await expect(page.locator('#recordBtn')).toHaveText(/Rec/);

      const master = await readTakeWav(page, take.id, 'master.wav');
      expect(master).toBeTruthy();
      expect(master!.format).toBe(3);
      expect(master!.channels).toBe(2);
      expect(master!.bits).toBe(32);
      expect(master!.sampleRate).toBe(take.sampleRate);
      expect(master!.frames).toBe(take.frames);
      expect(master!.factFrames).toBe(take.frames);
      expect(master!.rms).toBeGreaterThan(0.005);
      expect(master!.peak).toBeLessThanOrEqual(1.5);

      const stem = await readTakeWav(page, take.id, take.files[1].file);
      expect(stem).toBeTruthy();
      expect(stem!.frames).toBe(take.frames);
      // The compressor feeds the output, so its stem carries the drums too.
      expect(stem!.rms).toBeGreaterThan(0.005);

      const listed = await page.evaluate(() => window.__bespoke!.listTakes());
      expect(listed.map((entry) => entry.id)).toContain(take.id);

      // The takes popover lists it, with the master, the stem and download buttons.
      await chooseFileMenuItem(page, 'takesBtn');
      const item = page.locator(`#takesPanel [data-take="${take.id}"]`);
      await expect(item).toBeVisible();
      await expect(item.locator('.takes-file:not(.takes-file--midi)')).toHaveCount(2);
      // The drum sequencer's notes were captured too: the take has a MIDI file.
      expect(take.extraFiles).toContain('take.mid');
      await expect(item.locator('.takes-file--midi')).toHaveCount(1);

      expect(await page.evaluate((id) => window.__bespoke!.deleteTake(id), take.id)).toBe(true);
      expect(await page.evaluate(() => window.__bespoke!.listTakes())).toHaveLength(0);
    });
  });
}

test('a stem is armed and disarmed from the canvas context menu', async ({ page }) => {
  await gotoApp(page, 'renderTest=2&recover=0');
  await waitForBespokeReady(page);
  const compressor = await page.evaluate(() => window.__bespoke!.getModules().find((m) => m.type === 'compressor')!.id);
  const info = await page.evaluate((id) => window.__bespoke!.getModuleInfo(id), compressor);
  const box = (await page.locator('#canvas').boundingBox())!;
  const scale = Number(info.scale);
  const titleX = box.x + Number(info.screenX) + 24 * scale;
  const titleY = box.y + Number(info.screenY) + 8 * scale;
  // Rename, Duplicate, Bypass, Minimize, then Arm stem.
  const pick = async () => {
    await page.mouse.click(titleX, titleY, { button: 'right' });
    for (let i = 0; i < 4; i += 1) await page.keyboard.press('ArrowDown');
    await page.keyboard.press('Enter');
  };
  await pick();
  await expect.poll(() => page.evaluate(() => window.__bespoke!.getStemArmed().map((stem) => stem.id))).toEqual([compressor]);
  await pick();
  await expect.poll(() => page.evaluate(() => window.__bespoke!.getStemArmed().length)).toBe(0);
});

test('Rec on SDL2 audio says why it cannot record', async ({ page }) => {
  await gotoApp(page, 'renderTest=2&recover=0&audio=sdl');
  await waitForBespokeReady(page);
  expect(await page.evaluate(() => window.__bespoke!.startRecording())).toBe(false);
  const state = await page.evaluate(() => window.__bespoke!.getRecordingState());
  expect(state.state).toBe('idle');
  expect(state.error).toMatch(/AudioWorklet/);
  expect(await page.evaluate(() => window.__bespoke!.listTakes())).toHaveLength(0);
});

test.describe('Recording: MIDI and samplers', () => {
  test('notes played during a take are saved as a .mid', async ({ page }) => {
    await gotoApp(page, 'renderTest=2&recover=0');
    await waitForBespokeReady(page);

    const take = await recordTake(page, 600, async () => {
      // QWERTY piano, bottom row: Z and X are C4 and D4 at the default octave.
      await page.evaluate(() => window.__bespoke!.setQwertyPiano(true));
      for (const key of ['z', 'x']) {
        await page.keyboard.down(key);
        await page.waitForTimeout(120);
        await page.keyboard.up(key);
      }
    });
    expect(take.extraFiles).toContain('take.mid');

    const midi = await page.evaluate(async (id) => {
      const buffer = await window.__bespoke!.readTakeFile(id, 'take.mid');
      return buffer ? Array.from(new Uint8Array(buffer)) : null;
    }, take.id);
    expect(midi).toBeTruthy();
    const bytes = midi!;
    expect(String.fromCharCode(...bytes.slice(0, 4))).toBe('MThd');
    expect(bytes[9]).toBe(1); // format 1
    const tracks = parseMidiTracks(bytes);
    // What was played: C4 and D4 from the keyboard, each with its note-off.
    const performance = tracks.get('Performance') ?? [];
    const ons = performance.filter((event) => (event[0] & 0xf0) === 0x90 && event[2] > 0).map((event) => event[1]);
    const offs = performance.filter((event) => (event[0] & 0xf0) === 0x80).map((event) => event[1]);
    expect(ons).toEqual([60, 62]);
    expect(offs.sort()).toEqual([60, 62]);
    // What the patch played: the drum sequencer's notes.
    const graph = tracks.get('Graph') ?? [];
    expect(graph.some((event) => (event[0] & 0xf0) === 0x90 && event[2] > 0)).toBe(true);
    expect(take.midiNotes).toBeGreaterThanOrEqual(3);
  });

  test('a take loads into a Sampler, and a drop on empty canvas makes one', async ({ page }) => {
    await gotoApp(page, 'renderTest=2&recover=0');
    await waitForBespokeReady(page);
    const take = await recordTake(page, 700);

    const before = await page.evaluate(() => window.__bespoke!.getModules().filter((m) => m.type === 'sampler').length);
    const result = await page.evaluate((id) => window.__bespoke!.loadTakeIntoSampler(id, 'master.wav'), take.id);
    expect(result?.ok).toBe(true);
    const samplers = await page.evaluate(() => window.__bespoke!.getModules().filter((m) => m.type === 'sampler'));
    expect(samplers.length).toBe(Math.max(1, before));
    // The sampler holds the take: the patch names it by content hash, like any imported sample.
    expect(result!.hash).toMatch(/^[0-9a-f]{16,}$/);
    expect(await page.evaluate(() => window.__bespoke!.getStateJson())).toContain(result!.hash);

    // A drag from the takes panel onto empty canvas places a new Sampler holding the take.
    await chooseFileMenuItem(page, 'takesBtn');
    const row = page.locator(`#takesPanel [data-take="${take.id}"] .takes-file`).first();
    await expect(row).toBeVisible();
    const canvasBox = (await page.locator('#canvas').boundingBox())!;
    const dropX = canvasBox.width - 60;
    const dropY = canvasBox.height - 60;
    const dataTransfer = await page.evaluateHandle(() => new DataTransfer());
    await row.dispatchEvent('dragstart', { dataTransfer });
    await page.locator('#canvas').dispatchEvent('dragover', { dataTransfer, clientX: canvasBox.x + dropX, clientY: canvasBox.y + dropY });
    await page.locator('#canvas').dispatchEvent('drop', { dataTransfer, clientX: canvasBox.x + dropX, clientY: canvasBox.y + dropY });
    await expect
      .poll(() => page.evaluate(() => window.__bespoke!.getModules().filter((m) => m.type === 'sampler').length))
      .toBe(samplers.length + 1);
  });
});
