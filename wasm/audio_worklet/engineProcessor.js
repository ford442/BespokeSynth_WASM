/**
 * AudioWorkletProcessor for the DSP-only engine module (Option A, docs/wasm-audio.md).
 *
 * CMake appends this file to BespokeSynthWASM_audio.js (--extern-post-js), so one
 * audioWorklet.addModule() defines both createBespokeAudioEngine and the processor.
 * The worklet has no fetch: the host compiles the .wasm on the main thread and
 * passes the WebAssembly.Module in processorOptions.
 *
 * Shared memory (layouts mirror src/audio/engineShared.ts):
 *   events   main -> worklet   SPSC ring of 4-word note / script / control-change records
 *   input    mic  -> worklet   SPSC ring of mono float samples
 *   midiOut  worklet -> main   SPSC ring of 4-word graph notes for the MIDI output
 *   clips    worklet -> main   SPSC ring of 12-word records: what recording note clips captured
 *   analysis worklet -> main   overwrite ring of mono (mid) output samples (scope/FFT)
 *   status   both              int32 flags/peaks + float64 telemetry
 *   script   worker -> worklet  per running Script module: a ring of note records its
 *                               worker writes directly, and a clock this processor
 *                               publishes after every quantum (beat, tempo, frame)
 *   record   worklet -> take writer worker  while a take records: interleaved frames of the
 *                               master (L, R) and each armed stem (L, R), for
 *                               src/audio/processors/takeWriter.worker.js
 * Messages in: { type: 'snapshot', bytes, reset }, { type: 'noteClip', bytes } (one module's new
 * notes, for the graph that plays already), { type: 'sampleChunk', id, generation,
 * channels, frames, rate, offset, pcm }, { type: 'evictSample', id }, { type: 'scriptChannel',
 * moduleId, ring, clock }, { type: 'recordStart', ring, stems } and { type: 'recordStop' }.
 * Messages out: { type: 'ready', abi }, { type: 'error', message }, { type: 'recordStarted',
 * stems }, { type: 'recordError', message }, { type: 'recordStopped', frames, dropped } and { type: 'sampleAck', id, generation, remaining } after every chunk: the
 * host sends a sample's next chunk only then, so a long sample never holds the audio thread for
 * more than one chunk.
 * process() never allocates: every view over the WASM heap is cached and only rebuilt
 * after the heap grows (which only happens while applying a message).
 *
 * Blocks are rendered on the AudioContext frame clock (currentFrame), which is what timed
 * note records carry, so a note starts on its own frame inside the quantum.
 */

// AudioWorkletGlobalScope has no performance.now() in Chrome (WebAudio #2413); the
// engine's steady_clock reads it. Date.now() is coarse but unbiased on average, so the engine
// reports cpuLoad over a window of blocks (AudioHealth.cpp).
if (typeof globalThis.performance === 'undefined') {
  const origin = Date.now();
  globalThis.performance = { now: () => Date.now() - origin };
}

const RING_WRITE = 0;
const RING_READ = 1;
const RING_CAPACITY = 2;
const RING_DROPPED = 3;
const RING_HEADER_BYTES = 16;

const STATUS_INTS = 16;
const STATUS_DOUBLES_OFFSET = STATUS_INTS * 4;
const STATUS_DOUBLES = 40;
const ST_READY = 0;
const ST_PEAK_L = 1;
const ST_PEAK_R = 2;
const ST_PEAK_INPUT = 3;
const ST_MIDI_CAPTURE = 4;
const ST_INPUT_ACTIVE = 5;
const ST_SEQ = 6;

// AudioEngineStatusSlot (wasm/include/BespokeWasm/AudioWorkletEngine.h).
const STATUS_SLOT_COUNT = 33;
const SLOT_BEAT = 0;
const SLOT_PEAK_L = 10;
const SLOT_PEAK_R = 11;
const SLOT_PEAK_INPUT = 12;
const SLOT_BPM = 14;
const SLOT_PLAYING = 15;

const EVENT_WORDS = 4;
const EVENT_SCRIPT_DIRECT_NOTE = 5;
// Script channel (ScriptChannel in src/audio/engineShared.ts).
const SCRIPT_NOTE_ON = 1 << 7;
const SCRIPT_NOTE_TIMED = 1 << 8;
const SCRIPT_CLOCK_BYTES = 48;
const CLOCK_SEQ = 0;
const CLOCK_PLAYING = 1;
const CLOCK_CLOSED = 2;
const CLOCK_BEAT = 0;
const CLOCK_BPM = 1;
const CLOCK_FRAME_END = 2;
const CLOCK_SAMPLE_RATE = 3;
/** kMaxScriptQueues: the engine tracks at most this many scripts. */
const MAX_SCRIPT_CHANNELS = 16;
const MAX_SCRIPT_RING_WORDS = 4096;
const SCRIPT_RECORDS_PER_QUANTUM = 32;
const MAX_EVENTS_PER_QUANTUM = 256;
const MAX_INPUT_PER_QUANTUM = 4096;
const MIDI_BATCH = 64;
const MIDI_OUT_WORDS = 4;
/** kClipRecordWords (ClipCapture.h) */
const CLIP_RECORD_WORDS = 12;
const CLIP_BATCH = 32;
const MAX_BLOCK = 2048;
/** AudioGraphEngine::kMaxStemTaps */
const MAX_STEMS = 8;
/** Module taps are copied to the UI every this many quanta (about 16 ms at 48 kHz). */
const TAP_QUANTA = 6;
/** TAP_HEADER_BYTES in engineShared.ts: the sequence number before the bus bytes. */
const TAP_HEADER_BYTES = 16;

function ringViews(sab) {
  if (!sab) return null;
  return {
    header: new Int32Array(sab, 0, 4),
    words: new Int32Array(sab, RING_HEADER_BYTES),
    floats: new Float32Array(sab, RING_HEADER_BYTES),
  };
}

class BespokeAudioEngineProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    const o = (options && options.processorOptions) || {};
    this._m = null;
    this._failed = false;
    this._pending = [];
    this._events = ringViews(o.events);
    this._input = ringViews(o.input);
    this._midiOut = ringViews(o.midiOut);
    this._clips = ringViews(o.clips);
    this._scripts = [];
    this._statusI = new Int32Array(o.status, 0, STATUS_INTS);
    this._statusD = new Float64Array(o.status, STATUS_DOUBLES_OFFSET, STATUS_DOUBLES);
    this._analysisHeader = new Int32Array(o.analysis, 0, 4);
    this._analysis = new Float32Array(o.analysis, RING_HEADER_BYTES);
    this._tapSeq = o.taps ? new Int32Array(o.taps, 0, 1) : null;
    this._tapBytes = o.taps ? new Uint8Array(o.taps, TAP_HEADER_BYTES) : null;
    this._tapView = null;
    this._tapCountdown = 0;
    // Signal taps (SignalTaps.h): word 0 of the header is a sequence number, word 1 the bytes published.
    this._signalHeader = o.signals ? new Int32Array(o.signals, 0, 2) : null;
    this._signalBytes = o.signals ? new Uint8Array(o.signals, TAP_HEADER_BYTES) : null;
    this._signalView = null;
    this._signalCountdown = 0;
    this._signalsWatched = false;
    this._bitsF = new Float32Array(1);
    this._bitsI = new Int32Array(this._bitsF.buffer);
    this._midiCapture = 0;
    this._inputActive = 0;
    this._heap = null;
    /** The take being recorded: ring views, frame width, stem views, frames written and dropped. */
    this._rec = null;
    this.port.onmessage = (event) => this._onMessage(event.data || {});

    if (typeof createBespokeAudioEngine !== 'function' || !o.wasmModule) {
      this._fail('engine module missing from processorOptions');
      return;
    }
    createBespokeAudioEngine({
      instantiateWasm: (imports, receiveInstance) => {
        WebAssembly.instantiate(o.wasmModule, imports).then(
          (instance) => receiveInstance(instance, o.wasmModule),
          (error) => this._fail(error),
        );
        return {};
      },
      print: (text) => console.log(text),
      printErr: (text) => console.error(text),
    }).then(
      (m) => this._start(m, o),
      (error) => this._fail(error),
    );
  }

  _fail(error) {
    this._failed = true;
    Atomics.store(this._statusI, ST_READY, -1);
    this.port.postMessage({ type: 'error', message: String((error && error.message) || error) });
  }

  _start(m, o) {
    const abi = m._bespoke_audio_wire_abi();
    if (typeof o.wireAbi === 'number' && o.wireAbi !== abi) {
      this._fail(`snapshot ABI mismatch: UI module ${o.wireAbi}, audio module ${abi}`);
      return;
    }
    m._bespoke_audio_init(sampleRate, MAX_BLOCK);
    this._left = m._malloc(MAX_BLOCK * 4);
    this._right = m._malloc(MAX_BLOCK * 4);
    this._eventPtr = m._malloc(MAX_EVENTS_PER_QUANTUM * EVENT_WORDS * 4);
    this._inputPtr = m._malloc(MAX_INPUT_PER_QUANTUM * 4);
    this._midiPtr = m._malloc(MIDI_BATCH * MIDI_OUT_WORDS * 4);
    this._clipPtr = m._malloc(CLIP_BATCH * CLIP_RECORD_WORDS * 4);
    this._statusPtr = m._malloc(STATUS_SLOT_COUNT * 8);
    const buffers = [this._left, this._right, this._eventPtr, this._inputPtr, this._midiPtr, this._clipPtr, this._statusPtr];
    if (buffers.includes(0)) {
      this._fail('audio engine out of memory');
      return;
    }
    this._stagingPtr = 0;
    this._stagingBytes = 0;
    this._chunkPtr = 0;
    this._chunkFloats = 0;
    this._m = m;
    this._refreshViews(128);
    const pending = this._pending;
    this._pending = [];
    for (const data of pending) this._onMessage(data);
    Atomics.store(this._statusI, ST_READY, 1);
    this.port.postMessage({ type: 'ready', abi });
  }

  /** (Re)builds the cached heap views; the heap buffer only changes after growth. */
  _refreshViews(frames) {
    const m = this._m;
    const buffer = m.HEAPU8.buffer;
    this._heap = buffer;
    this._frames = frames;
    this._leftView = new Float32Array(buffer, this._left, frames);
    this._rightView = new Float32Array(buffer, this._right, frames);
    this._eventView = new Int32Array(buffer, this._eventPtr, MAX_EVENTS_PER_QUANTUM * EVENT_WORDS);
    this._inputView = new Float32Array(buffer, this._inputPtr, MAX_INPUT_PER_QUANTUM);
    this._midiView = new Int32Array(buffer, this._midiPtr, MIDI_BATCH * MIDI_OUT_WORDS);
    this._clipView = new Int32Array(buffer, this._clipPtr, CLIP_BATCH * CLIP_RECORD_WORDS);
    this._statusView = new Float64Array(buffer, this._statusPtr, STATUS_SLOT_COUNT);
    if (this._rec) this._refreshStemViews(m);
  }

  _refreshStemViews(m) {
    const rec = this._rec;
    rec.stemViews.length = 0;
    for (let s = 0; s < rec.stems; ++s) {
      for (let ch = 0; ch < 2; ++ch) {
        const ptr = m._bespoke_audio_stem_buffer(s, ch);
        rec.stemViews.push(ptr ? new Float32Array(m.HEAPU8.buffer, ptr, MAX_BLOCK) : null);
      }
    }
  }

  /**
   * A take starts: the armed modules become stem taps and every following quantum goes into the
   * take writer's ring. The ring's capacity is a multiple of the frame width, so a frame never
   * wraps; a quantum that does not fit is dropped whole and counted.
   */
  _recordStart(m, data) {
    this._recordStop(m, false);
    if (!(data.ring instanceof SharedArrayBuffer)) {
      this.port.postMessage({ type: 'recordError', message: 'no record ring' });
      return;
    }
    const ids = Array.isArray(data.stems) ? data.stems.filter((id) => Number.isInteger(id) && id >= 0).slice(0, MAX_STEMS) : [];
    let stems = 0;
    if (ids.length > 0) {
      const ptr = m._malloc(ids.length * 4);
      if (ptr) {
        new Int32Array(m.HEAPU8.buffer, ptr, ids.length).set(ids);
        stems = m._bespoke_audio_set_stem_taps(ptr, ids.length);
        m._free(ptr);
      }
    }
    const header = new Int32Array(data.ring, 0, 4);
    const width = 2 + stems * 2;
    const capacity = Atomics.load(header, RING_CAPACITY);
    let problem = null;
    // The host sized its frames for every stem it asked for: any id left out would shift them.
    const requested = Array.isArray(data.stems) ? data.stems.length : 0;
    if (stems !== ids.length || stems !== requested) problem = 'the engine could not tap every armed stem';
    else if (capacity <= 0 || capacity % width !== 0 || capacity > (data.ring.byteLength - RING_HEADER_BYTES) / 4) {
      problem = 'record ring does not fit its frame width';
    }
    if (problem) {
      if (stems > 0) m._bespoke_audio_set_stem_taps(0, 0);
      this.port.postMessage({ type: 'recordError', message: problem });
      return;
    }
    this._rec = {
      header,
      floats: new Float32Array(data.ring, RING_HEADER_BYTES, capacity),
      capacity,
      width,
      stems,
      stemViews: [],
      frames: 0,
      dropped: 0,
    };
    this._refreshStemViews(m);
    this.port.postMessage({ type: 'recordStarted', stems });
  }

  _recordStop(m, report) {
    const rec = this._rec;
    this._rec = null;
    if (rec && rec.stems > 0) m._bespoke_audio_set_stem_taps(0, 0);
    if (report) this.port.postMessage({ type: 'recordStopped', frames: rec ? rec.frames : 0, dropped: rec ? rec.dropped : 0 });
  }

  _writeRecording(left, right, frames) {
    const rec = this._rec;
    const { header, floats, capacity, width, stemViews } = rec;
    const read = Atomics.load(header, RING_READ);
    let write = Atomics.load(header, RING_WRITE);
    let used = write - read;
    if (used < 0) used += capacity;
    // One frame stays empty so a full ring is not mistaken for an empty one.
    if (capacity - width - used < frames * width) {
      rec.dropped += frames;
      Atomics.add(header, RING_DROPPED, frames);
      return;
    }
    const stemCount = stemViews.length;
    for (let i = 0; i < frames; ++i) {
      floats[write] = left[i];
      floats[write + 1] = right ? right[i] : left[i];
      for (let v = 0; v < stemCount; ++v) {
        const view = stemViews[v];
        floats[write + 2 + v] = view ? view[i] : 0;
      }
      write += width;
      if (write >= capacity) write = 0;
    }
    Atomics.store(header, RING_WRITE, write);
    rec.frames += frames;
  }

  _onMessage(data) {
    if (data.type === 'scriptChannel') {
      this._addScriptChannel(data);
      return;
    }
    if (!this._m) {
      if (!this._failed) this._pending.push(data);
      return;
    }
    const m = this._m;
    if (data.type === 'snapshot' && data.bytes) {
      this._applyBytes(m, data.bytes, 'snapshot', (ptr, length) =>
        m._bespoke_audio_apply_snapshot(ptr, length, data.reset ? 1 : 0),
      );
    } else if (data.type === 'noteClip' && data.bytes) {
      this._applyBytes(m, data.bytes, 'note clip', (ptr, length) => m._bespoke_audio_apply_note_clip(ptr, length));
    } else if (data.type === 'sampleChunk' && data.pcm) {
      this._sampleChunk(m, data);
    } else if (data.type === 'evictSample') {
      m._bespoke_audio_evict_sample(data.id);
    } else if (data.type === 'signalWatches') {
      this._setSignalWatches(m, data.watches);
    } else if (data.type === 'recordStart') {
      this._recordStart(m, data);
    } else if (data.type === 'recordStop') {
      this._recordStop(m, true);
    }
  }

  /** Copies a message's bytes into this heap and hands them to `apply`, which returns 0 on success. */
  _applyBytes(m, data, what, apply) {
    const bytes = new Uint8Array(data);
    if (bytes.length > this._stagingBytes) {
      if (this._stagingPtr) m._free(this._stagingPtr);
      this._stagingBytes = Math.max(bytes.length, this._stagingBytes * 2, 4096);
      this._stagingPtr = m._malloc(this._stagingBytes);
      if (!this._stagingPtr) {
        // A failed allocation returns 0; writing there would corrupt the heap.
        this._stagingBytes = 0;
        this.port.postMessage({ type: 'error', message: `out of memory staging a ${bytes.length}-byte ${what}` });
        return;
      }
    }
    m.HEAPU8.set(bytes, this._stagingPtr);
    if (apply(this._stagingPtr, bytes.length) !== 0) {
      this.port.postMessage({ type: 'error', message: m.UTF8ToString(m._bespoke_audio_last_error()) });
    }
  }

  /** One chunk of a sample (the first, at offset 0, starts the transfer); always acknowledged. */
  _sampleChunk(m, data) {
    const { id, pcm } = data;
    const generation = data.generation | 0;
    const ack = (remaining) => this.port.postMessage({ type: 'sampleAck', id, generation, remaining });
    if (data.offset === 0 && m._bespoke_audio_begin_sample(id, data.channels, data.frames, data.rate, generation) !== 0) {
      ack(-1);
      return;
    }
    if (pcm.length > this._chunkFloats) {
      if (this._chunkPtr) m._free(this._chunkPtr);
      this._chunkFloats = pcm.length;
      this._chunkPtr = m._malloc(pcm.length * 4);
      if (!this._chunkPtr) {
        this._chunkFloats = 0;
        this.port.postMessage({ type: 'error', message: `out of memory loading sample ${id}` });
        ack(-1);
        return;
      }
    }
    m.HEAPF32.set(pcm, this._chunkPtr >> 2);
    ack(m._bespoke_audio_append_sample(id, generation, this._chunkPtr, pcm.length));
  }

  /**
   * Registers a Script worker's channel. Everything in it is written by user code, so the
   * capacity comes from the buffer's size, never from the header, and records are re-stamped
   * with the module the host registered.
   */
  _addScriptChannel(data) {
    const { moduleId, ring, clock } = data;
    if (!Number.isInteger(moduleId) || moduleId < 0 || moduleId >= 0xfffff) return;
    if (!(ring instanceof SharedArrayBuffer) || !(clock instanceof SharedArrayBuffer)) return;
    if (clock.byteLength < SCRIPT_CLOCK_BYTES) return;
    const records = Math.floor((ring.byteLength - RING_HEADER_BYTES) / (EVENT_WORDS * 4));
    const capacity = Math.min(MAX_SCRIPT_RING_WORDS, records * EVENT_WORDS);
    if (capacity < EVENT_WORDS * 2) return;
    let kept = 0;
    for (const channel of this._scripts) if (channel.moduleId !== moduleId) this._scripts[kept++] = channel;
    this._scripts.length = kept;
    if (kept >= MAX_SCRIPT_CHANNELS) return;
    this._scripts.push({
      moduleId,
      capacity,
      header: new Int32Array(ring, 0, 4),
      words: new Int32Array(ring, RING_HEADER_BYTES, capacity),
      clockI: new Int32Array(clock, 0, 4),
      clockD: new Float64Array(clock, 16, 4),
    });
  }

  _atomicMaxFloat(index, value) {
    if (!(value > 0)) return;
    this._bitsF[0] = value;
    const bits = this._bitsI[0];
    let current = Atomics.load(this._statusI, index);
    while (bits > current) {
      const previous = Atomics.compareExchange(this._statusI, index, current, bits);
      if (previous === current) break;
      current = previous;
    }
  }

  _syncFlags(m) {
    const capture = Atomics.load(this._statusI, ST_MIDI_CAPTURE);
    if (capture !== this._midiCapture) {
      this._midiCapture = capture;
      m._bespoke_audio_set_midi_out_capture(capture);
    }
    const inputActive = Atomics.load(this._statusI, ST_INPUT_ACTIVE);
    if (inputActive !== this._inputActive) {
      this._inputActive = inputActive;
      m._bespoke_audio_set_input_active(inputActive);
    }
  }

  /** Script records go in before the main ring, so a ScriptClear sent after them comes last. */
  _drainScripts(m) {
    const scripts = this._scripts;
    const view = this._eventView;
    let count = 0;
    let kept = 0;
    for (let s = 0; s < scripts.length; ++s) {
      const channel = scripts[s];
      if (Atomics.load(channel.clockI, CLOCK_CLOSED) !== 0) continue; // the script stopped
      scripts[kept++] = channel;
      const { capacity, header, words } = channel;
      let read = Atomics.load(header, RING_READ);
      const write = Atomics.load(header, RING_WRITE);
      const writeOk = write >= 0 && write < capacity && write % EVENT_WORDS === 0;
      if (!writeOk || !(read >= 0 && read < capacity && read % EVENT_WORDS === 0)) {
        // A header no ring can have: drop what is there and start over.
        if (!writeOk) Atomics.store(header, RING_WRITE, 0);
        Atomics.store(header, RING_READ, writeOk ? write : 0);
        continue;
      }
      const target = (channel.moduleId + 1) & 0xfffff;
      let taken = 0;
      while (read !== write && taken < SCRIPT_RECORDS_PER_QUANTUM && count < MAX_EVENTS_PER_QUANTUM) {
        const flags = words[read];
        const dst = count * EVENT_WORDS;
        view[dst] = EVENT_SCRIPT_DIRECT_NOTE;
        view[dst + 1] =
          target |
          ((flags & 0x7f) << 20) |
          ((flags & SCRIPT_NOTE_ON) !== 0 ? 1 << 27 : 0) |
          ((flags & SCRIPT_NOTE_TIMED) !== 0 ? 1 << 28 : 0);
        view[dst + 2] = words[read + 1];
        view[dst + 3] = words[read + 2];
        read += EVENT_WORDS;
        if (read >= capacity) read = 0;
        taken += 1;
        count += 1;
      }
      if (taken > 0) Atomics.store(header, RING_READ, read);
    }
    scripts.length = kept;
    if (count > 0) m._bespoke_audio_apply_events(this._eventPtr, count);
  }

  /** Seqlock write of the transport each Script worker schedules against. */
  _publishScriptClocks(status, frameEnd) {
    const scripts = this._scripts;
    for (let s = 0; s < scripts.length; ++s) {
      const { clockI, clockD } = scripts[s];
      const seq = Atomics.load(clockI, CLOCK_SEQ) | 1;
      Atomics.store(clockI, CLOCK_SEQ, seq);
      clockD[CLOCK_BEAT] = status[SLOT_BEAT];
      clockD[CLOCK_BPM] = status[SLOT_BPM];
      clockD[CLOCK_FRAME_END] = frameEnd;
      clockD[CLOCK_SAMPLE_RATE] = sampleRate;
      Atomics.store(clockI, CLOCK_PLAYING, status[SLOT_PLAYING] > 0 ? 1 : 0);
      Atomics.store(clockI, CLOCK_SEQ, (seq + 1) | 0);
    }
  }

  _drainEvents(m) {
    const ring = this._events;
    if (!ring) return;
    const capacity = Atomics.load(ring.header, RING_CAPACITY);
    let read = Atomics.load(ring.header, RING_READ);
    const write = Atomics.load(ring.header, RING_WRITE);
    let count = 0;
    while (read !== write && count < MAX_EVENTS_PER_QUANTUM) {
      const dst = count * EVENT_WORDS;
      for (let i = 0; i < EVENT_WORDS; ++i) this._eventView[dst + i] = ring.words[read + i];
      read += EVENT_WORDS;
      if (read >= capacity) read = 0;
      count += 1;
    }
    if (count === 0) return;
    Atomics.store(ring.header, RING_READ, read);
    m._bespoke_audio_apply_events(this._eventPtr, count);
  }

  _drainInput(m) {
    const ring = this._input;
    if (!ring) return;
    const capacity = Atomics.load(ring.header, RING_CAPACITY);
    let read = Atomics.load(ring.header, RING_READ);
    const write = Atomics.load(ring.header, RING_WRITE);
    let count = 0;
    while (read !== write && count < MAX_INPUT_PER_QUANTUM) {
      this._inputView[count++] = ring.floats[read];
      read += 1;
      if (read >= capacity) read = 0;
    }
    if (count === 0) return;
    Atomics.store(ring.header, RING_READ, read);
    m._bespoke_audio_push_input(this._inputPtr, count);
  }

  _drainMidiOut(m) {
    const ring = this._midiOut;
    if (!ring || !this._midiCapture) return;
    const header = ring.header;
    const capacity = Atomics.load(header, RING_CAPACITY);
    for (let round = 0; round < 8; ++round) {
      const got = m._bespoke_audio_drain_midi_out(this._midiPtr, MIDI_BATCH);
      let write = Atomics.load(header, RING_WRITE);
      for (let i = 0; i < got; ++i) {
        const next = write + MIDI_OUT_WORDS >= capacity ? 0 : write + MIDI_OUT_WORDS;
        if (next === Atomics.load(header, RING_READ)) {
          Atomics.add(header, RING_DROPPED, got - i);
          break;
        }
        const src = i * MIDI_OUT_WORDS;
        for (let word = 0; word < MIDI_OUT_WORDS; ++word) ring.words[write + word] = this._midiView[src + word];
        write = next;
      }
      Atomics.store(header, RING_WRITE, write);
      if (got < MIDI_BATCH) break;
    }
  }

  /** Only as many as fit are taken: the rest wait in the engine, which counts what it has to drop. */
  _drainClips(m) {
    const ring = this._clips;
    if (!ring) return;
    const { header, words } = ring;
    const capacity = Atomics.load(header, RING_CAPACITY);
    let write = Atomics.load(header, RING_WRITE);
    let used = write - Atomics.load(header, RING_READ);
    if (used < 0) used += capacity;
    // One record stays empty so a full ring is not mistaken for an empty one.
    const room = Math.floor((capacity - used) / CLIP_RECORD_WORDS) - 1;
    if (room <= 0) return;
    const got = m._bespoke_audio_drain_clip_records(this._clipPtr, Math.min(room, CLIP_BATCH));
    if (got <= 0) return;
    for (let i = 0; i < got * CLIP_RECORD_WORDS; ++i) {
      words[write] = this._clipView[i];
      write += 1;
      if (write >= capacity) write = 0;
    }
    Atomics.store(header, RING_WRITE, write);
  }

  _publishAnalysis(left, right, frames) {
    const capacity = this._analysis.length;
    let total = Atomics.load(this._analysisHeader, 0);
    for (let i = 0; i < frames; ++i) {
      this._analysis[(total >>> 0) % capacity] = (left[i] + right[i]) * 0.5;
      total = (total + 1) | 0;
    }
    Atomics.store(this._analysisHeader, 0, total);
  }

  /** The outputs whose cables are on screen: (moduleId, port) pairs. Runs outside process(). */
  _setSignalWatches(m, watches) {
    const count = watches ? watches.length >> 1 : 0;
    let watched = 0;
    if (count > 0) {
      const ptr = m._malloc(count * 8);
      if (ptr) {
        new Int32Array(m.HEAPU8.buffer, ptr, count * 2).set(watches.subarray(0, count * 2));
        watched = m._bespoke_audio_set_signal_watches(ptr, count);
        m._free(ptr);
      }
    } else {
      m._bespoke_audio_set_signal_watches(0, 0);
    }
    const had = this._signalsWatched;
    this._signalsWatched = watched > 0;
    this._signalCountdown = 0;
    // One last publish of an empty bus, so the UI stops drawing what it last saw.
    if (had && !this._signalsWatched) this._publishSignals(m, true);
  }

  /** Copies the watched slots to the UI every TAP_QUANTA quanta; nothing at all with none watched. */
  _publishSignals(m, force) {
    if (!this._signalBytes) return;
    if (!force && (!this._signalsWatched || --this._signalCountdown > 0)) return;
    this._signalCountdown = TAP_QUANTA;
    const ptr = m._bespoke_audio_signal_bus();
    if (!ptr) return;
    const used = Math.min(m._bespoke_audio_signal_used_bytes(), this._signalBytes.length);
    const view = this._signalView;
    if (!view || view.buffer !== m.HEAPU8.buffer || view.byteOffset !== ptr) {
      this._signalView = new Uint8Array(m.HEAPU8.buffer, ptr, this._signalBytes.length);
    }
    this._signalBytes.set(this._signalView.subarray(0, used));
    Atomics.store(this._signalHeader, 1, used);
    Atomics.add(this._signalHeader, 0, 1);
  }

  _publishTaps(m) {
    if (!this._tapBytes || --this._tapCountdown > 0) return;
    this._tapCountdown = TAP_QUANTA;
    const ptr = m._bespoke_audio_tap_bus();
    if (!ptr) return;
    const view = this._tapView;
    if (!view || view.buffer !== m.HEAPU8.buffer || view.byteOffset !== ptr) {
      this._tapView = new Uint8Array(m.HEAPU8.buffer, ptr, this._tapBytes.length);
    }
    this._tapBytes.set(this._tapView);
    Atomics.add(this._tapSeq, 0, 1);
  }

  _publishStatus(m) {
    m._bespoke_audio_read_status(this._statusPtr, STATUS_SLOT_COUNT);
    const status = this._statusView;
    for (let i = 0; i < STATUS_SLOT_COUNT; ++i) this._statusD[i] = status[i];
    this._atomicMaxFloat(ST_PEAK_L, status[SLOT_PEAK_L]);
    this._atomicMaxFloat(ST_PEAK_R, status[SLOT_PEAK_R]);
    this._atomicMaxFloat(ST_PEAK_INPUT, status[SLOT_PEAK_INPUT]);
    Atomics.add(this._statusI, ST_SEQ, 1);
  }

  process(_inputs, outputs) {
    const output = outputs[0];
    if (!output || !output[0]) return true;
    const left = output[0];
    const right = output[1] || null;
    const frames = left.length;
    const m = this._m;
    if (!m || frames > MAX_BLOCK) {
      left.fill(0);
      if (right) right.fill(0);
      return true;
    }

    // A message handler may have grown the heap since the last quantum.
    if (m.HEAPU8.buffer !== this._heap || frames !== this._frames) this._refreshViews(frames);
    const blockFrame = typeof currentFrame === 'number' ? currentFrame : -1;
    this._syncFlags(m);
    this._drainScripts(m);
    this._drainEvents(m);
    this._drainInput(m);
    m._bespoke_audio_process(this._left, this._right, frames, blockFrame);
    if (m.HEAPU8.buffer !== this._heap) this._refreshViews(frames);
    left.set(this._leftView);
    if (right) right.set(this._rightView);
    if (this._rec) this._writeRecording(this._leftView, this._rightView, frames);
    this._publishAnalysis(this._leftView, this._rightView, frames);
    this._drainMidiOut(m);
    this._drainClips(m);
    this._publishTaps(m);
    this._publishSignals(m, false);
    this._publishStatus(m);
    if (blockFrame >= 0) this._publishScriptClocks(this._statusView, blockFrame + frames);
    return true;
  }
}

registerProcessor('bespoke-audio-engine', BespokeAudioEngineProcessor);
