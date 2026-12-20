import assert from 'node:assert/strict';
import { RING_DROPPED, RING_READ, RING_WRITE, createSabRing } from '../../src/audio/engineShared.ts';
import { deleteTake, listTakes, parseTakeJson, readTakeFile, TAKES_DIR } from '../../src/recording/takeStore.ts';
import { installFakeOpfs } from './support/fakeOpfs.ts';

// src/audio/processors/takeWriter.worker.js is a plain dedicated-worker script: here it runs in
// Node's global scope against a fake OPFS, with postMessage captured.

interface Reply {
  type: string;
  message?: string;
  frames?: number;
  take?: Record<string, unknown>;
}

const g = globalThis as Record<string, unknown>;
const posted: Reply[] = [];
g.postMessage = (message: Reply) => posted.push(message);
const opfs = installFakeOpfs();

await import('../../src/audio/processors/takeWriter.worker.js');
const send = (data: unknown) => (g.onmessage as (event: { data: unknown }) => void)({ data });
const writer = g.__takeWriter as { wavHeader(channels: number, rate: number, frames: number): Uint8Array; WAV_HEADER_BYTES: number };

async function waitFor(type: string, timeoutMs = 3000): Promise<Reply> {
  const start = Date.now();
  for (;;) {
    const index = posted.findIndex((reply) => reply.type === type || reply.type === 'error');
    if (index >= 0) {
      const [reply] = posted.splice(index, 1);
      if (reply.type === 'error' && type !== 'error') throw new Error(`writer error: ${reply.message}`);
      return reply;
    }
    if (Date.now() - start > timeoutMs) throw new Error(`no ${type} from the writer`);
    await new Promise((resolve) => setTimeout(resolve, 5));
  }
}

function readWav(bytes: Uint8Array) {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const tag = (at: number) => String.fromCharCode(...bytes.subarray(at, at + 4));
  const dataBytes = view.getUint32(54, true);
  const samples = new Float32Array(bytes.slice(58, 58 + dataBytes).buffer);
  return {
    riff: tag(0),
    riffSize: view.getUint32(4, true),
    wave: tag(8),
    fmt: tag(12),
    fmtSize: view.getUint32(16, true),
    format: view.getUint16(20, true),
    channels: view.getUint16(22, true),
    rate: view.getUint32(24, true),
    byteRate: view.getUint32(28, true),
    align: view.getUint16(32, true),
    bits: view.getUint16(34, true),
    fact: tag(38),
    factFrames: view.getUint32(46, true),
    data: tag(50),
    dataBytes,
    samples: Array.from(samples),
    length: bytes.length,
  };
}

// The header: RIFF / fmt (IEEE float, 18 bytes) / fact / data, sizes for the frames given.
{
  assert.equal(writer.WAV_HEADER_BYTES, 58);
  const header = readWav(new Uint8Array([...writer.wavHeader(2, 48000, 10), ...new Uint8Array(80)]));
  assert.deepEqual(
    { ...header, samples: undefined, length: undefined },
    {
      riff: 'RIFF',
      riffSize: 50 + 80,
      wave: 'WAVE',
      fmt: 'fmt ',
      fmtSize: 18,
      format: 3,
      channels: 2,
      rate: 48000,
      byteRate: 48000 * 8,
      align: 8,
      bits: 32,
      fact: 'fact',
      factFrames: 10,
      data: 'data',
      dataBytes: 80,
      samples: undefined,
      length: undefined,
    },
  );
}

const files = [{ name: 'master.wav' }, { name: 'stem-3-osc.wav' }];
const meta = {
  name: 'Take one',
  createdAt: 1000,
  backend: 'main-thread',
  bpm: 120,
  files: [
    { file: 'master.wav', kind: 'master', label: 'Master' },
    { file: 'stem-3-osc.wav', kind: 'stem', label: 'osc', moduleId: 3 },
  ],
};

// Chunk source (main-thread players): frames are split into one stereo WAV per pair, the MIDI file
// lands next to them, take.json says complete.
{
  send({ type: 'open', takeId: 'take-a', sampleRate: 48000, width: 4, files, meta });
  await waitFor('opened');
  const firstJson = parseTakeJson(new TextDecoder().decode(opfs.root.bytesAt(`${TAKES_DIR}/take-a/take.json`)!), 'take-a');
  assert.equal(firstJson?.complete, false, 'take.json marks a take in progress');
  send({ type: 'chunk', samples: new Float32Array([1, 2, 10, 20, 3, 4, 30, 40]) });
  send({ type: 'chunk', samples: new Float32Array([5, 6, 50, 60]) });
  send({ type: 'file', name: 'take.mid', bytes: new Uint8Array([0x4d, 0x54, 0x68, 0x64]).buffer });
  send({ type: 'file', name: '../escape.mid', bytes: new Uint8Array([1]).buffer });
  send({ type: 'finish', meta: { midiNotes: 4 } });
  const done = await waitFor('done');
  assert.equal(done.take?.complete, true);
  assert.equal(done.take.frames, 3);
  assert.equal(done.take.midiNotes, 4, 'finish meta is merged');
  assert.deepEqual(done.take.extraFiles, ['take.mid'], 'a name with a path in it is refused');

  const master = readWav(opfs.root.bytesAt(`${TAKES_DIR}/take-a/master.wav`)!);
  assert.deepEqual(master.samples, [1, 2, 3, 4, 5, 6]);
  assert.equal(master.factFrames, 3);
  assert.equal(master.dataBytes, 24);
  assert.equal(master.riffSize, master.length - 8, 'RIFF size covers the file');
  const stem = readWav(opfs.root.bytesAt(`${TAKES_DIR}/take-a/stem-3-osc.wav`)!);
  assert.deepEqual(stem.samples, [10, 20, 30, 40, 50, 60]);

  // The take store reads what the writer wrote.
  const takes = await listTakes();
  assert.equal(takes.length, 1);
  assert.equal(takes[0].name, 'Take one');
  assert.equal(takes[0].seconds, 3 / 48000);
  assert.deepEqual(
    takes[0].files.map((file) => [file.kind, file.file, file.bytes]),
    [
      ['master', 'master.wav', 58 + 24],
      ['stem', 'stem-3-osc.wav', 58 + 24],
    ],
  );
  const mid = await readTakeFile('take-a', 'take.mid');
  assert.deepEqual(Array.from(new Uint8Array(await mid!.arrayBuffer())), [0x4d, 0x54, 0x68, 0x64]);
  assert.equal(await readTakeFile('take-a', '../take-a/master.wav'), null, 'no paths');
  assert.equal(await readTakeFile('take-a', 'missing.wav'), null);
}

// Ring source (the AudioWorklet engine): the worker drains the SAB ring, across its wrap, and
// finishes once every frame the processor reported has arrived (dropped frames counted).
{
  const width = 2;
  const ring = createSabRing(8 * width);
  // Start near the end so the data wraps.
  Atomics.store(ring.header, RING_READ, 6 * width);
  Atomics.store(ring.header, RING_WRITE, 6 * width);
  send({
    type: 'open',
    takeId: 'take-b',
    sampleRate: 44100,
    width,
    files: [{ name: 'master.wav' }],
    meta: { name: 'Ringed', createdAt: 2000, files: [{ file: 'master.wav', kind: 'master', label: 'Master' }] },
    ring: ring.sab,
  });
  await waitFor('opened');
  const frames = [
    [0.1, -0.1],
    [0.2, -0.2],
    [0.3, -0.3],
    [0.4, -0.4],
    [0.5, -0.5],
  ];
  let write = 6 * width;
  for (const [l, r] of frames) {
    ring.floats[write] = l;
    ring.floats[write + 1] = r;
    write = (write + width) % (8 * width);
  }
  Atomics.store(ring.header, RING_WRITE, write);
  Atomics.store(ring.header, RING_DROPPED, 128);
  send({ type: 'finish', frames: 5 + 128 });
  const done = await waitFor('done');
  assert.equal(done.take?.frames, 5);
  assert.equal(done.take.droppedFrames, 128, 'dropped quanta are reported');
  const master = readWav(opfs.root.bytesAt(`${TAKES_DIR}/take-b/master.wav`)!);
  assert.deepEqual(
    master.samples.map((v) => Math.round(v * 10) / 10),
    [0.1, -0.1, 0.2, -0.2, 0.3, -0.3, 0.4, -0.4, 0.5, -0.5],
  );
  assert.equal(Atomics.load(ring.header, RING_READ), write, 'the ring is drained');
  assert.deepEqual(
    (await listTakes()).map((take) => take.id),
    ['take-b', 'take-a'],
    'newest first',
  );
  assert.deepEqual((await listTakes('take-b')).map((take) => take.id), ['take-a'], 'the active take is skipped');
}

// Abort deletes the take; bad opens are refused before anything is written.
{
  send({ type: 'open', takeId: 'take-c', sampleRate: 48000, width: 2, files: [{ name: 'master.wav' }], meta: {} });
  await waitFor('opened');
  send({ type: 'abort' });
  await waitFor('aborted');
  assert.ok(!(await listTakes()).some((take) => take.id === 'take-c'));
  assert.equal(opfs.root.bytesAt(`${TAKES_DIR}/take-c/master.wav`), null);

  for (const bad of [
    { takeId: '../up', width: 2, files: [{ name: 'master.wav' }], sampleRate: 48000 },
    { takeId: 'take-d', width: 4, files: [{ name: 'master.wav' }], sampleRate: 48000 },
    { takeId: 'take-d', width: 2, files: [{ name: 'a/b.wav' }], sampleRate: 48000 },
    { takeId: 'take-d', width: 2, files: [{ name: 'master.wav' }], sampleRate: 0 },
  ]) {
    send({ type: 'open', meta: {}, ...bad });
    const reply = await waitFor('error');
    assert.equal(reply.type, 'error');
  }
  assert.equal(opfs.root.bytesAt(`${TAKES_DIR}/take-d/master.wav`), null);
}

// A tab that closed mid-take leaves take.json incomplete; the master's size gives its length.
{
  send({ type: 'open', takeId: 'take-e', sampleRate: 48000, width: 2, files: [{ name: 'master.wav' }], meta: { name: 'Crashed', createdAt: 3000 } });
  await waitFor('opened');
  send({ type: 'chunk', samples: new Float32Array(2 * 100) });
  await new Promise((resolve) => setTimeout(resolve, 60));
  // Simulate the tab dying: the writer stops (aborting would delete it), its handles go away.
  const dir = opfs.root.children.get(TAKES_DIR) as unknown as { children: Map<string, { children: Map<string, { data: { locked: boolean } }> }> };
  for (const file of dir.children.get('take-e')!.children.values()) file.data.locked = false;
  const listed = (await listTakes()).find((take) => take.id === 'take-e');
  assert.ok(listed, 'listed');
  assert.equal(listed.complete, false);
  assert.equal(listed.frames, 100, 'frames from the WAV size');

  // (The test lets the writer finish it, so no timer is left running.)
  send({ type: 'finish' });
  await waitFor('done');

  assert.equal(await deleteTake('take-a'), true);
  assert.equal(await deleteTake('../x'), false);
  assert.ok(!(await listTakes()).some((take) => take.id === 'take-a'));
}

// take.json is data: anything that does not match its directory or names other paths is dropped.
{
  assert.equal(parseTakeJson('{', 'take-x'), null);
  assert.equal(parseTakeJson(JSON.stringify({ id: 'other', files: [{ file: 'master.wav' }] }), 'take-x'), null);
  assert.equal(parseTakeJson(JSON.stringify({ id: 'take-x', files: [{ file: '../../etc.wav' }] }), 'take-x'), null);
  const take = parseTakeJson(
    JSON.stringify({
      id: 'take-x',
      sampleRate: 48000,
      frames: 48000,
      files: [{ file: 'master.wav', kind: 'master' }, { file: 'x/y.wav' }],
      extraFiles: ['take.mid', '../evil'],
      complete: true,
    }),
    'take-x',
  );
  assert.deepEqual(take?.files.map((file) => file.file), ['master.wav']);
  assert.deepEqual(take.extraFiles, ['take.mid']);
  assert.equal(take.seconds, 1);
}

opfs.restore();
console.log('takeWriter.test.ts passed');
