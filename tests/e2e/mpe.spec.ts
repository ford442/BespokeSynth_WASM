import { test, expect, type Page } from '@playwright/test';
import { AUDIO_BACKENDS, gotoApp, waitForBespokeReady } from './helpers';

// #159: per-note expression from an MPE controller and from the on-screen keyboard, and MPE output.

const hz = (pitch: number) => 440 * 2 ** ((pitch - 69) / 12);

type MidiWindow = typeof window & {
  __midiIn: (...bytes: number[]) => void;
  __midiSent: number[][];
};

/** One MIDI input the test plays and one output that records what it is sent. */
async function stubMidiPorts(page: Page): Promise<void> {
  await page.addInitScript(() => {
    const input = {
      id: 'mpe-controller',
      name: 'MPE Controller',
      type: 'input',
      state: 'connected',
      onmidimessage: null as ((event: { data: Uint8Array; timeStamp: number }) => void) | null,
    };
    const sent: number[][] = [];
    const output = {
      id: 'loopback-1',
      name: 'Virtual Loopback',
      send: (data: number[]) => sent.push([...data]),
    };
    const midi = window as unknown as MidiWindow;
    midi.__midiIn = (...bytes) =>
      input.onmidimessage?.({ data: Uint8Array.from(bytes), timeStamp: performance.now() });
    midi.__midiSent = sent;
    const access = Object.assign(new EventTarget(), {
      inputs: new Map([[input.id, input]]),
      outputs: new Map([[output.id, output]]),
    });
    Object.defineProperty(navigator, 'requestMIDIAccess', {
      configurable: true,
      value: () => Promise.resolve(access),
    });
  });
}

/** Messages as the controller would send them, in one go. */
async function midiIn(page: Page, messages: number[][]): Promise<void> {
  await page.evaluate((list) => {
    for (const bytes of list) (window as unknown as MidiWindow).__midiIn(...bytes);
  }, messages);
}

const midiSent = (page: Page) => page.evaluate(() => (window as unknown as MidiWindow).__midiSent.map((m) => [...m]));

/** MPE Configuration Message: a lower zone of fifteen member channels. */
const MCM = [
  [0xb0, 101, 0],
  [0xb0, 100, 6],
  [0xb0, 6, 15],
];

/** Pitch bend on `channel` for the MPE default range of 48 semitones. */
function bend(channel: number, semitones: number): number[] {
  const value = Math.round(8192 + (semitones / 48) * 8192);
  return [0xe0 | channel, value & 0x7f, value >> 7];
}

interface PatchModule {
  id: number;
  type: string;
  controls?: Record<string, number>;
}

async function loadPatch(
  page: Page,
  modules: PatchModule[],
  cables: Array<[number, number, number, number]>,
): Promise<void> {
  const json = JSON.stringify({
    filetype: 'bespokesynth',
    format: 'bespokesynth-wasm-state',
    version: 4,
    transport: { bpm: 120, playing: false },
    modules: modules.map(({ id, type, controls }, i) => ({
      id,
      type,
      position: { x: 40 + i * 190, y: 60 },
      controls: controls ?? {},
    })),
    connections: cables.map(([src, srcPort, dst, dstPort]) => ({
      source: { module: src, port: srcPort },
      destination: { module: dst, port: dstPort },
    })),
  });
  expect(await page.evaluate((text) => window.__bespoke!.loadStateJson(text), json)).toBe(true);
}

/** Amplitude of each frequency in the latest output (Hann-windowed DFT). */
async function toneLevels(page: Page, freqs: number[]): Promise<number[]> {
  return page.evaluate((targets) => {
    const api = window.__bespoke!;
    const samples = api.getOutputWaveform(2048);
    const rate = api.getSampleRate();
    const n = samples.length;
    return targets.map((freq) => {
      const w = (2 * Math.PI * freq) / rate;
      let re = 0;
      let im = 0;
      for (let i = 0; i < n; i++) {
        const hann = 0.5 - 0.5 * Math.cos((2 * Math.PI * i) / (n - 1));
        re += samples[i] * hann * Math.cos(w * i);
        im -= samples[i] * hann * Math.sin(w * i);
      }
      return (4 * Math.hypot(re, im)) / n;
    });
  }, freqs);
}

const SINE_PATCH: PatchModule[] = [
  { id: 10, type: 'oscillator', controls: { volume: 0.25, waveform: 0 } },
  { id: 11, type: 'output', controls: { level: 0.8 } },
];

for (const audio of AUDIO_BACKENDS) {
  test(`an MPE controller bends one note of a held chord and leaves the others [${audio}]`, async ({ page }) => {
    await stubMidiPorts(page);
    await gotoApp(page, `audio=${audio}`);
    await waitForBespokeReady(page);
    await loadPatch(page, SINE_PATCH, [[10, 0, 11, 0]]);
    await page.locator('#midiBtn').click();
    await midiIn(page, MCM);
    expect(await page.evaluate(() => window.__bespoke!.getMpeInputZones())).toEqual([
      expect.objectContaining({ lower: 15, upper: 0 }),
    ]);
    await page.locator('#playBtn').click();

    // C5, G5 and C6, one finger each; the tone under test is far from both others.
    await midiIn(page, [
      [0x91, 72, 100],
      [0x92, 79, 100],
      [0x93, 84, 100],
    ]);
    const chord = [hz(72), hz(79), hz(84), hz(81)];
    await expect.poll(async () => Math.min(...(await toneLevels(page, chord)).slice(0, 3))).toBeGreaterThan(0.05);
    const [low, middle, high, target] = await toneLevels(page, chord);
    expect(target).toBeLessThan(0.1 * middle);

    await midiIn(page, [bend(2, 2)]);
    await expect.poll(async () => (await toneLevels(page, chord))[3]).toBeGreaterThan(0.8 * middle);
    const bent = await toneLevels(page, chord);
    expect(bent[1]).toBeLessThan(0.1 * middle);
    expect(bent[0]).toBeGreaterThan(0.9 * low);
    expect(bent[2]).toBeGreaterThan(0.9 * high);

    // Lifting the bent finger ends that note only, and expression is not part of the patch.
    await midiIn(page, [[0x82, 79, 0]]);
    await expect.poll(async () => (await toneLevels(page, chord))[3]).toBeLessThan(0.005);
    expect((await toneLevels(page, chord))[0]).toBeGreaterThan(0.9 * low);
    expect(await page.evaluate(() => window.__bespoke!.getUndoDepth())).toBe(0);
  });

  test(`pen pressure on the on-screen keyboard opens a filter [${audio}]`, async ({ page }) => {
    await gotoApp(page, `audio=${audio}`);
    await waitForBespokeReady(page);
    await loadPatch(
      page,
      [
        { id: 10, type: 'oscillator', controls: { volume: 0.4, waveform: 1 } },
        { id: 11, type: 'filter', controls: { cutoff: 250, resonance: 0.1 } },
        { id: 12, type: 'output', controls: { level: 0.8 } },
        { id: 13, type: 'pressuretocv', controls: { min: 0, max: 1 } },
      ],
      [
        [10, 0, 11, 0],
        [13, 0, 11, 1],
        [11, 0, 12, 0],
      ],
    );
    await page.locator('#midiBtn').click();
    await page.locator('#touchKeyboardToggle').check();
    await page.locator('#playBtn').click();
    const keyboard = page.locator('#touchKeyboard .touch-keyboard-keys');
    await expect(keyboard).toBeVisible();

    // A real pen's pressure can't be dialled in by the browser driver, so the events are made here.
    const pen = (type: string, pressure: number) =>
      keyboard.evaluate(
        (keys, event) => {
          const key = keys.querySelector('[data-offset="0"]')!.getBoundingClientRect();
          keys.dispatchEvent(
            new PointerEvent(event.type, {
              pointerId: 7,
              pointerType: 'pen',
              pressure: event.pressure,
              button: event.type === 'pointermove' ? -1 : 0,
              clientX: key.left + key.width / 2,
              clientY: key.top + key.height * 0.8,
              bubbles: true,
              cancelable: true,
            }),
          );
        },
        { type, pressure },
      );
    const base = await page.evaluate(() => window.__bespoke!.getQwertyPiano().octave);
    const fourthHarmonic = async () => (await toneLevels(page, [4 * hz((base + 1) * 12)]))[0];

    await pen('pointerdown', 0.02);
    await expect(keyboard.locator('[data-offset="0"]')).toHaveClass(/held/);
    await page.waitForTimeout(400);
    const light = await fourthHarmonic();
    await pen('pointermove', 1);
    await expect.poll(fourthHarmonic).toBeGreaterThan(Math.max(0.01, 4 * light));
    await pen('pointerup', 0);
    await expect(keyboard.locator('.held')).toHaveCount(0);
    await expect.poll(fourthHarmonic).toBeLessThan(0.001);
  });
}

test('an MPE destination gets one channel per note, each with its own bend', async ({ page }) => {
  await stubMidiPorts(page);
  await gotoApp(page, 'audio=worklet');
  await waitForBespokeReady(page);
  // A filter that lets everything through: the graph owns the performance and sends it out.
  await loadPatch(
    page,
    [...SINE_PATCH, { id: 12, type: 'notefilter', controls: { low: 0, high: 127 } }],
    [
      [12, 0, 10, 0],
      [10, 0, 11, 0],
    ],
  );
  await page.locator('#midiBtn').click();
  await page.locator('#midiOutputSelect').selectOption('loopback-1');
  await page.locator('#mpeOutputToggle').check();
  await midiIn(page, MCM);
  await page.locator('#playBtn').click();
  await midiIn(page, [
    [0x91, 60, 100],
    [0x92, 67, 100],
  ]);
  const noteOns = async () => (await midiSent(page)).filter(([status]) => (status & 0xf0) === 0x90);
  await expect.poll(async () => (await noteOns()).length).toBe(2);
  const [first, second] = await noteOns();
  expect([first[1], second[1]].sort((a, b) => a - b)).toEqual([60, 67]);
  expect(first[0]).not.toBe(second[0]);
  const upper = (first[1] === 67 ? first : second)[0] & 0x0f;
  expect(upper, 'a member channel, not the master').toBeGreaterThan(0);

  const before = (await midiSent(page)).length;
  await midiIn(page, [bend(2, 12)]);
  const bends = async () => (await midiSent(page)).slice(before).filter(([status]) => (status & 0xf0) === 0xe0);
  await expect.poll(async () => (await bends()).length).toBeGreaterThan(0);
  const sent = await bends();
  expect(new Set(sent.map(([status]) => status & 0x0f))).toEqual(new Set([upper]));
  const [, lsb, msb] = sent.at(-1)!;
  expect(((((msb << 7) | lsb) - 8192) / 8192) * 48).toBeCloseTo(12, 1);

  await page.locator('#stopBtn').click();
  await expect
    .poll(async () => (await midiSent(page)).filter(([status]) => (status & 0xf0) === 0x80).length)
    .toBe(2);
});

test('the MIDI panel can override the MPE zone', async ({ page }) => {
  await stubMidiPorts(page);
  await gotoApp(page);
  await waitForBespokeReady(page);
  await page.locator('#midiBtn').click();
  await page.locator('#mpeInputSelect').selectOption('upper');
  await page.locator('#mpeBendSelect').selectOption('24');
  expect(await page.evaluate(() => window.__bespoke!.getMpeInputZones())).toEqual([
    expect.objectContaining({ lower: 0, upper: 15 }),
  ]);
  await page.reload();
  await waitForBespokeReady(page);
  expect(await page.evaluate(() => window.__bespoke!.getMpeSettings())).toMatchObject({ input: 'upper', bendRange: 24 });
});
