import { expect, test, type Page } from '@playwright/test';
import { chooseFileMenuItem, gotoApp, waitForBespokeReady } from './helpers';

/** MIDI file import (docs/wasm/live-instrument.md#note-clips) in the running app. */

const ascii = (text: string): number[] => Array.from(text, (c) => c.charCodeAt(0));
const chunk = (type: string, body: number[]): number[] => [
  ...ascii(type), (body.length >> 24) & 0xff, (body.length >> 16) & 0xff, (body.length >> 8) & 0xff, body.length & 0xff, ...body,
];
const END = [0x00, 0xff, 0x2f, 0x00];

/** Two named tracks at 96 ticks a beat and, when given, a tempo. */
function song(microsPerQuarter?: number): number[] {
  const tempo = microsPerQuarter
    ? [0, 0xff, 0x51, 3, (microsPerQuarter >> 16) & 0xff, (microsPerQuarter >> 8) & 0xff, microsPerQuarter & 0xff]
    : [];
  return [
    ...chunk('MThd', [0, 1, 0, 3, 0, 96]),
    ...chunk('MTrk', [...tempo, ...END]),
    ...chunk('MTrk', [0, 0xff, 3, 4, ...ascii('Lead'), 0, 0x90, 60, 127, 0x60, 60, 0, 0, 64, 127, 0x30, 64, 0, ...END]),
    ...chunk('MTrk', [0, 0xff, 3, 4, ...ascii('Bass'), 0, 0x91, 36, 127, 0x83, 0x00, 36, 0, ...END]),
  ];
}

interface Clip {
  id: number;
  title: string;
  clip: string;
}

const clips = (page: Page): Promise<Clip[]> =>
  page.evaluate(() => {
    const api = window.__bespoke!;
    const state = JSON.parse(api.getStateJson()) as { modules: Array<{ id: number; type: string; title?: string }> };
    return state.modules
      .filter((m) => m.type === 'noteclip')
      .map((m) => ({ id: m.id, title: m.title ?? '', clip: api.getNoteClip(m.id) }));
  });
const tempo = (page: Page) =>
  page.evaluate(() => {
    const transport = window.__bespoke!.getModules().find((m) => m.type === 'transport')!;
    return window.__bespoke!.getControlValue(transport.id, 'bpm');
  });

async function dropFile(page: Page, name: string, bytes: number[], x: number, y: number): Promise<void> {
  const transfer = await page.evaluateHandle(
    ([fileName, data]) => {
      const dataTransfer = new DataTransfer();
      dataTransfer.items.add(new File([Uint8Array.from(data)], fileName));
      return dataTransfer;
    },
    [name, bytes] as const,
  );
  const box = (await page.locator('#canvas').boundingBox())!;
  await page.locator('#canvas').dispatchEvent('drop', { dataTransfer: transfer, clientX: box.x + x, clientY: box.y + y });
}

test('a dropped .mid becomes one clip per track, in one undo step', async ({ page, browserName }) => {
  test.skip(browserName !== 'chromium', 'DataTransfer construction differs across engines');
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  const depth = await page.evaluate(() => window.__bespoke!.getUndoDepth());
  const before = await clips(page);

  // 120 BPM is the patch's tempo: nothing to ask.
  await dropFile(page, 'song.mid', song(500_000), 500, 300);
  await expect.poll(async () => (await clips(page)).length).toBe(before.length + 2);
  const added = (await clips(page)).filter((clip) => !before.some((old) => old.id === clip.id));
  expect(added.map((clip) => clip.title).sort()).toEqual(['Bass', 'Lead']);
  expect(added.find((clip) => clip.title === 'Lead')!.clip).toBe('{"length":4,"notes":[[0,1,60,1],[1,0.5,64,1]]}');
  await expect(page.locator('#patch-status-toast')).toContainText('Imported 2 clips from song.mid');
  await expect(page.locator('#midiImportDialog')).toBeHidden();

  expect(await page.evaluate(() => window.__bespoke!.getUndoDepth())).toBe(depth + 1);
  await page.evaluate(() => window.__bespoke!.undo());
  expect((await clips(page)).length).toBe(before.length);

  await dropFile(page, 'broken.mid', [1, 2, 3, 4], 500, 300);
  await expect(page.locator('#patch-status-toast')).toContainText('Could not import broken.mid');
  expect((await clips(page)).length).toBe(before.length);
});

test('File > Import MIDI asks before it changes the tempo, and undo restores it', async ({ page }) => {
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  const before = (await clips(page)).length;
  expect(await tempo(page)).toBe(120);
  const file = { name: 'ballad.midi', mimeType: 'audio/midi', buffer: Buffer.from(song(1_000_000)) };
  const pick = async () => {
    const chooser = page.waitForEvent('filechooser');
    await chooseFileMenuItem(page, 'importMidiBtn');
    await (await chooser).setFiles(file);
    await expect(page.locator('#midiImportDialog')).toBeVisible();
  };

  await pick();
  await expect(page.locator('#midiImportSummary')).toContainText('written at 60 BPM');
  await page.keyboard.press('Escape');
  await expect(page.locator('#midiImportDialog')).toBeHidden();
  await expect(page.locator('#fileMenuBtn')).toBeFocused();
  expect((await clips(page)).length).toBe(before);

  await pick();
  await page.locator('#midiImportKeepTempo').click();
  await expect.poll(async () => (await clips(page)).length).toBe(before + 2);
  expect(await tempo(page)).toBe(120);

  await pick();
  await expect(page.locator('#midiImportFileTempo')).toHaveText('Set tempo to 60');
  await page.keyboard.press('Enter');
  await expect.poll(() => tempo(page)).toBe(60);
  expect((await clips(page)).length).toBe(before + 4);
  await page.evaluate(() => window.__bespoke!.undo());
  expect(await tempo(page)).toBe(120);
  expect((await clips(page)).length).toBe(before + 2);
});
