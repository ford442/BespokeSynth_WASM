/**
 * Dedicated Worker: streams a take to the Origin Private File System (docs/wasm/samples.md#recording).
 *
 * The audio arrives as interleaved float frames `width` floats wide: the master (L, R) first, then
 * two floats per stem. Each stereo pair goes to its own 32-bit float WAV in the take's directory
 * (bespokesynth-takes/<takeId>/). Nothing here is limited by the WASM heap or a fixed length; a
 * WAV's own 4 GiB size field is the only cap (about 3 hours of stereo at 48 kHz), reported as
 * { type: 'limit' } so the host can end the take.
 *
 * Sources:
 *   ring  the AudioWorklet engine processor writes frames into a SharedArrayBuffer ring
 *         (src/audio/engineShared.ts layout: Int32 [write, read, capacity, dropped], then floats)
 *         and this worker drains it on a timer, so recording never touches the main thread.
 *   port  without the worklet engine the graph renders on the main thread, which posts
 *         { type: 'chunk', samples } (transferred Float32Array, whole frames).
 *
 * Messages in:
 *   { type: 'open', takeId, sampleRate, width, files: [{ name }], meta, ring? }
 *   { type: 'chunk', samples }                       port source only
 *   { type: 'file', name, bytes }                    an extra file (the take's .mid)
 *   { type: 'finish', frames?, meta? }               frames: what the source wrote (ring)
 *   { type: 'abort' }                                stop and delete the take
 * Messages out: { type: 'opened' }, { type: 'progress', frames }, { type: 'limit' },
 *   { type: 'done', take } (take = the written take.json), { type: 'aborted' }, { type: 'error', message }.
 *
 * Every second the WAV headers are rewritten with the sizes so far and flushed, so a tab that
 * dies mid-take leaves files that open, minus at most the last second.
 */
/* global navigator */
const TAKES_DIR = 'bespokesynth-takes';
const RING_WRITE = 0;
const RING_READ = 1;
const RING_CAPACITY = 2;
const RING_DROPPED = 3;
const RING_HEADER_BYTES = 16;
/** RIFF + fmt (18 bytes, IEEE float) + fact + data headers. */
const WAV_HEADER_BYTES = 58;
const WAV_MAX_DATA_BYTES = 0xffffffff - (WAV_HEADER_BYTES - 8);
const POLL_MS = 20;
const PROGRESS_MS = 500;
const HEADER_PATCH_MS = 1000;
const NAME_PATTERN = /^[A-Za-z0-9][A-Za-z0-9._-]{0,95}$/;

const scope = globalThis;

/** The 58-byte header of a `channels`-channel 32-bit float WAV holding `frames` frames. */
function wavHeader(channels, sampleRate, frames) {
  const dataBytes = Math.min(WAV_MAX_DATA_BYTES, frames * channels * 4);
  const header = new ArrayBuffer(WAV_HEADER_BYTES);
  const view = new DataView(header);
  const text = (offset, value) => {
    for (let i = 0; i < value.length; i += 1) view.setUint8(offset + i, value.charCodeAt(i));
  };
  text(0, 'RIFF');
  view.setUint32(4, WAV_HEADER_BYTES - 8 + dataBytes, true);
  text(8, 'WAVE');
  text(12, 'fmt ');
  view.setUint32(16, 18, true);
  view.setUint16(20, 3, true); // WAVE_FORMAT_IEEE_FLOAT
  view.setUint16(22, channels, true);
  view.setUint32(24, sampleRate, true);
  view.setUint32(28, sampleRate * channels * 4, true);
  view.setUint16(32, channels * 4, true);
  view.setUint16(34, 32, true);
  view.setUint16(36, 0, true); // cbSize
  text(38, 'fact');
  view.setUint32(42, 4, true);
  view.setUint32(46, frames >>> 0, true);
  text(50, 'data');
  view.setUint32(54, dataBytes, true);
  return new Uint8Array(header);
}

/**
 * A file opened for writing at explicit offsets: an OPFS sync access handle where the browser has
 * one (dedicated workers), else a writable stream. Methods return promises either way.
 */
async function openWriter(dir, name) {
  const fileHandle = await dir.getFileHandle(name, { create: true });
  if (typeof fileHandle.createSyncAccessHandle === 'function') {
    const handle = await fileHandle.createSyncAccessHandle();
    handle.truncate(0);
    return {
      write: async (bytes, at) => {
        let written = 0;
        while (written < bytes.byteLength) {
          const n = handle.write(bytes.subarray(written), { at: at + written });
          if (!(n > 0)) throw new Error(`short write to ${name}`);
          written += n;
        }
      },
      flush: async () => handle.flush(),
      close: async () => handle.close(),
    };
  }
  const stream = await fileHandle.createWritable({ keepExistingData: false });
  return {
    write: (bytes, at) => stream.write({ type: 'write', position: at, data: bytes }),
    flush: async () => undefined,
    close: () => stream.close(),
  };
}

class WavWriter {
  constructor(writer, channels, sampleRate) {
    this.writer = writer;
    this.channels = channels;
    this.sampleRate = sampleRate;
    this.frames = 0;
    this.full = false;
  }

  writeHeader() {
    return this.writer.write(wavHeader(this.channels, this.sampleRate, this.frames), 0);
  }

  /** Appends `frames` frames of `interleaved`; false once the WAV size field is full. */
  async append(interleaved, frames) {
    const bytesPerFrame = this.channels * 4;
    const room = Math.floor((WAV_MAX_DATA_BYTES - this.frames * bytesPerFrame) / bytesPerFrame);
    const take = Math.min(frames, room);
    if (take > 0) {
      const bytes = new Uint8Array(interleaved.buffer, interleaved.byteOffset, take * bytesPerFrame);
      await this.writer.write(bytes, WAV_HEADER_BYTES + this.frames * bytesPerFrame);
      this.frames += take;
    }
    if (take < frames) this.full = true;
    return !this.full;
  }
}

/** One take being written. */
class Take {
  constructor(message, dir) {
    this.id = message.takeId;
    this.dir = dir;
    this.sampleRate = message.sampleRate;
    this.width = message.width;
    this.fileNames = message.files.map((file) => file.name);
    this.meta = message.meta || {};
    this.files = [];
    this.extraFiles = [];
    this.ring = message.ring ? viewRing(message.ring) : null;
    this.chunks = [];
    this.finish = null;
    this.frames = 0;
    this.limit = false;
    this.lastProgress = 0;
    this.lastHeaderPatch = 0;
    this.scratch = new Float32Array(0);
    this.planar = [];
  }

  async open() {
    for (const name of this.fileNames) {
      const writer = new WavWriter(await openWriter(this.dir, name), 2, this.sampleRate);
      await writer.writeHeader();
      this.files.push(writer);
    }
    await this.writeJson(false);
  }

  /** Splits `count` interleaved frames starting at `start` of `source` into the per-file WAVs. */
  async writeFrames(source, start, count) {
    if (count <= 0 || this.limit) return;
    if (this.planar.length !== this.files.length || this.planar[0].length < count * 2) {
      this.planar = this.files.map(() => new Float32Array(Math.max(count * 2, 4096)));
    }
    const width = this.width;
    for (let f = 0; f < this.files.length; f += 1) {
      const out = this.planar[f];
      let src = start + f * 2;
      for (let i = 0; i < count; i += 1) {
        out[i * 2] = source[src];
        out[i * 2 + 1] = source[src + 1];
        src += width;
      }
      if (!(await this.files[f].append(out, count))) this.limit = true;
    }
    this.frames += count;
  }

  /** Writes everything the source has made available; returns the frames written. */
  async drain() {
    let written = 0;
    if (this.ring) {
      const { header, floats } = this.ring;
      const capacity = Atomics.load(header, RING_CAPACITY);
      const read = Atomics.load(header, RING_READ);
      const write = Atomics.load(header, RING_WRITE);
      let available = write - read;
      if (available < 0) available += capacity;
      const frames = Math.floor(available / this.width);
      if (frames > 0) {
        // Up to the end of the buffer, then from its start: the ring never splits a frame.
        const firstFloats = Math.min(frames * this.width, capacity - read);
        const firstFrames = Math.floor(firstFloats / this.width);
        await this.writeFrames(floats, read, firstFrames);
        if (frames > firstFrames) await this.writeFrames(floats, 0, frames - firstFrames);
        Atomics.store(header, RING_READ, (read + frames * this.width) % capacity);
        written += frames;
      }
    }
    while (this.chunks.length > 0) {
      const chunk = this.chunks.shift();
      const frames = Math.floor(chunk.length / this.width);
      await this.writeFrames(chunk, 0, frames);
      written += frames;
    }
    return written;
  }

  droppedFrames() {
    return this.ring ? Atomics.load(this.ring.header, RING_DROPPED) : 0;
  }

  async patchHeaders() {
    for (const file of this.files) {
      await file.writeHeader();
      await file.writer.flush();
    }
  }

  takeJson(complete) {
    return {
      ...this.meta,
      id: this.id,
      sampleRate: this.sampleRate,
      frames: this.frames,
      seconds: this.sampleRate > 0 ? this.frames / this.sampleRate : 0,
      droppedFrames: this.droppedFrames(),
      complete,
      files: (this.meta.files || this.fileNames.map((name) => ({ file: name }))).map((entry, index) => ({
        ...entry,
        bytes: WAV_HEADER_BYTES + (this.files[index] ? this.files[index].frames * 8 : 0),
      })),
      extraFiles: this.extraFiles.slice(),
    };
  }

  async writeJson(complete) {
    const writer = await openWriter(this.dir, 'take.json');
    const bytes = new TextEncoder().encode(JSON.stringify(this.takeJson(complete)));
    await writer.write(bytes, 0);
    await writer.flush();
    await writer.close();
  }

  async writeExtra(name, bytes) {
    const writer = await openWriter(this.dir, name);
    await writer.write(bytes, 0);
    await writer.flush();
    await writer.close();
    if (!this.extraFiles.includes(name)) this.extraFiles.push(name);
  }

  async close(complete) {
    await this.patchHeaders();
    for (const file of this.files) await file.writer.close();
    await this.writeJson(complete);
  }
}

function viewRing(sab) {
  return { header: new Int32Array(sab, 0, 4), floats: new Float32Array(sab, RING_HEADER_BYTES) };
}

let take = null;
let opening = null;
let pumping = false;
let timer = null;
const now = () => (typeof performance !== 'undefined' ? performance.now() : Date.now());

function post(message) {
  scope.postMessage(message);
}

function fail(error) {
  post({ type: 'error', message: String((error && error.message) || error) });
  if (timer !== null) clearTimeout(timer);
  timer = null;
  const failed = take;
  take = null;
  if (failed) failed.close(false).catch(() => undefined);
}

function schedule(delay = POLL_MS) {
  if (timer !== null || !take) return;
  timer = setTimeout(() => {
    timer = null;
    void pump();
  }, delay);
}

/** The only place that touches the files: drains, keeps headers current, finishes. */
async function pump() {
  if (pumping || !take) return;
  pumping = true;
  const current = take;
  try {
    await current.drain();
    const t = now();
    if (current.limit && !current.limitPosted) {
      current.limitPosted = true;
      post({ type: 'limit' });
    }
    if (t - current.lastProgress >= PROGRESS_MS) {
      current.lastProgress = t;
      post({ type: 'progress', frames: current.frames });
    }
    if (t - current.lastHeaderPatch >= HEADER_PATCH_MS) {
      current.lastHeaderPatch = t;
      await current.patchHeaders();
    }
    if (current.pendingExtra) {
      const extras = current.pendingExtra;
      current.pendingExtra = null;
      for (const extra of extras) await current.writeExtra(extra.name, extra.bytes);
    }
    const finish = current.finish;
    // A ring source is done once it has delivered every frame it reported writing.
    const delivered = !current.ring || finish === null || typeof finish.frames !== 'number' ||
      current.frames + current.droppedFrames() >= finish.frames || current.limit;
    if (finish && delivered && current.chunks.length === 0 && !current.pendingExtra) {
      if (finish.meta) current.meta = { ...current.meta, ...finish.meta };
      await current.close(true);
      take = null;
      post({ type: 'done', take: current.takeJson(true) });
      pumping = false;
      return;
    }
  } catch (error) {
    pumping = false;
    fail(error);
    return;
  }
  pumping = false;
  schedule();
}

async function takesDirectory() {
  if (!navigator.storage || typeof navigator.storage.getDirectory !== 'function') {
    throw new Error('this browser has no Origin Private File System');
  }
  const root = await navigator.storage.getDirectory();
  return root.getDirectoryHandle(TAKES_DIR, { create: true });
}

async function open(message) {
  if (take) throw new Error('a take is already open');
  if (!NAME_PATTERN.test(String(message.takeId))) throw new Error('bad take id');
  const files = Array.isArray(message.files) ? message.files : [];
  if (files.length === 0 || !files.every((file) => NAME_PATTERN.test(String(file.name)))) {
    throw new Error('bad take files');
  }
  if (!(message.width === files.length * 2)) throw new Error('frame width does not match the files');
  if (!(message.sampleRate > 0)) throw new Error('bad sample rate');
  const root = await takesDirectory();
  const dir = await root.getDirectoryHandle(message.takeId, { create: true });
  const opened = new Take(message, dir);
  try {
    await opened.open();
  } catch (error) {
    for (const file of opened.files) await file.writer.close().catch(() => undefined);
    await root.removeEntry(message.takeId, { recursive: true }).catch(() => undefined);
    throw error;
  }
  take = opened;
  post({ type: 'opened' });
  schedule();
}

async function abort() {
  // An abort right after open waits for the directory to exist, so it can delete it.
  if (opening) await opening;
  if (timer !== null) clearTimeout(timer);
  timer = null;
  const current = take;
  take = null;
  if (current) {
    for (const file of current.files) await file.writer.close().catch(() => undefined);
    const root = await takesDirectory();
    await root.removeEntry(current.id, { recursive: true }).catch(() => undefined);
  }
  post({ type: 'aborted' });
}

scope.onmessage = (event) => {
  const data = event.data || {};
  if (data.type === 'open') {
    opening = open(data)
      .catch(fail)
      .finally(() => {
        opening = null;
      });
  } else if (data.type === 'chunk' && take && data.samples instanceof Float32Array) {
    take.chunks.push(data.samples);
    schedule();
  } else if (data.type === 'file' && take && NAME_PATTERN.test(String(data.name)) && data.bytes) {
    (take.pendingExtra || (take.pendingExtra = [])).push({ name: data.name, bytes: new Uint8Array(data.bytes) });
    schedule(0);
  } else if (data.type === 'finish' && take) {
    take.finish = { frames: data.frames, meta: data.meta };
    schedule(0);
  } else if (data.type === 'abort') {
    abort().catch(fail);
  }
};

// Exposed for unit tests (tests/unit/takeWriter.test.ts); harmless in a worker.
scope.__takeWriter = { wavHeader, WAV_HEADER_BYTES };
