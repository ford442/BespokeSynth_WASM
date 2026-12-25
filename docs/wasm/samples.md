# Samples, looper, recording, and export

The WASM host can import audio, play it from a Sampler, record a transport-quantized loop, record takes of what plays (master, stems and MIDI), and bounce the compiled graph faster than realtime.

## Import

- Drag a WAV/FLAC/MP3 onto the canvas, or use **Sample**.
- Decode happens in C++ (`dr_wav` / `dr_flac` / `dr_mp3`) on the UI thread, then each channel is Catmull-Rom resampled to the device rate.
- PCM lives in `SampleStore` as an immutable `SampleBuffer`: planar float, `channelCount()` 1 or 2 (`channelData(ch)`). Mono and stereo files keep their channels; wider files are downmixed to mono. Each content hash keeps one store id for the session. A sampler's params hold a `SampleHandle` (id + generation), and the engine resolves it to a `const SampleBuffer*` when it adopts a snapshot (`rebindParams`).
- Original file bytes are stored in OPFS keyed by SHA-256. The bundled drum kit (below) is the exception: its files ship in the resource pack and are found by the same hash. Patch JSON stores `extras.sampleHash`, not PCM. The hash covers the original file bytes, so the content-addressed format is unchanged by the stereo PCM layout (previously stored samples decode as stereo on next load).

## Memory budget and eviction

OPFS is the source of truth; the heap is a cache. `SampleStore` and `LooperArenaPool` share one budget (256 MB by default, `bespoke_set_resource_budget_mb`; `residentBytes` / `resourceBudget` in `__bespoke.getEngineStats()`).

- **Pinning.** Every publish pins the samples and looper arenas the new snapshot names (`collectSnapshotResources`, from each adapter's `collectResources`) and unpins the rest as of that snapshot's generation. A freshly decoded sample stays pinned until a later snapshot leaves it out.
- **Deferred reclamation.** After a publish the bridge calls `collectUnusedResources(generation)`: while the budget is exceeded it frees the least recently referenced unpinned buffer that was unpinned at or before the snapshot the engine will process next. A buffer is never freed while a snapshot that could still be processed names it. Deleting a sampler or looper therefore frees nothing at once; its buffers become candidates.
- **Generations.** Reloading an evicted hash reuses its id under a new generation, so a stale `SampleHandle` resolves to no buffer (silence) instead of to other PCM.
- **Undo after eviction.** Restoring a sampler whose sample was evicted looks it up by hash. `findSampleOrBundled` records the miss (`SampleStore::noteMissing`), the bridge calls `window.__bespoke_on_samples_missing`, and the host reads the hashes (`bespoke_take_missing_samples`), reloads them from OPFS and calls `bespoke_samples_restored`, which republishes. A looper's arena is reallocated empty.
- **Worklet engine.** The engine instance adopts each sample under the UI's id and generation and drops it when the UI evicts it (`bespoke_audio_evict_sample`, relayed after the next snapshot post). A sample travels in chunks of 64K floats (256 KB): the host posts `sampleChunk` messages one at a time, and the processor acknowledges each (`sampleAck` with the floats still expected) before the host sends the next, so a long sample never holds the audio thread for more than one chunk's copy. The first chunk reserves the whole buffer (`bespoke_audio_begin_sample`), the rest only copy (`bespoke_audio_append_sample`), and the last adopts it; until then a sampler that names it plays silence. An eviction stops a transfer in flight. Its looper arenas follow its own snapshots.

## Bundled drum kit

Four one-shots (kick, snare, hat, tom; 16-bit mono WAV, ~100 KB together) ship in `wasm/resource-pack/kits/basic/`. They are synthesized by `scripts/gen_drum_kit.py` (pure Python, fixed seed, so regenerating is bit-identical and the kit carries no third-party licence). A sampler reaches one through `extras.sampleHash` like any user sample: when `findSampleOrBundled` misses the store it decodes the matching kit file at the current device rate, once, on first use. A patch that never uses the kit decodes nothing. `?patch=drumkit` loads `savestate/wasm-drumkit.bsk` (transport → drumseq → four samplers rooted on the drum lanes' pitches → mixer → compressor → output). `?renderTest=2` stays the synth drum bus its e2e test measures. If you regenerate the kit, update the hashes in `wasm/src/BundledKit.cpp`; `test_bundled_drum_kit` fails when they drift.

## Sampler

Note-triggered, 8-voice, allocation-free callback. Modes: one-shot, loop, gate. A stereo file plays stereo (the module's output is 2 channels); a mono file stays a mono source. Waveform is a min/max peak cache over both channels, computed at load.

- **Note-off.** Loop and Gate voices fade over `release` (15 ms by default) and end; the loop keeps running underneath. A one-shot plays to the end of its region. An ADSR after the sampler lengthens the fade to its own release ([Voices and releases](audio.md#voices-and-releases)).
- **Loop crossfade.** `loopCrossfade` (ms, 0 by default) blends the end of the loop into its start. When the file has that much sound before the loop, the blend uses it and the loop keeps its length. Otherwise it uses the loop's own first part, at most half the loop, and each pass is shorter by the fade. A crossfade longer than the loop is clamped to it (`dsp::SampleLoop`).
- **Pitch.** `dsp::SampleReader` interpolates with a 4-point cubic at or below the file's own pitch, and plays the file bit for bit at it. Above it, a Lanczos kernel stretched by the speed (up to 16 times) removes what would fold back below Nyquist. Both read across the loop point.

## Input module

`input` puts the mic bus on the graph as a regular Audio source (mono; `gain` 0–2, `mute`), so a mic can run through a filter, EQ or reverb to the output, or into a looper, with ordinary cables. It sits on the same `InputAudioBus` as below and shows the level once the header **Mic** button has started capture (`bespoke_set_input_capture_active`). It outputs only where it is cabled: Input → Filter → Output is audible, an Input with no cable is not, and monitoring through speakers (and the feedback that can come with it) is a cable you draw on purpose.

## Looper

Record / overdub / play, length quantized to bars from transport BPM. The record arena is preallocated on the UI thread (`LooperArenaPool`). Live input arrives through `bespoke_push_input_audio` (header **Mic** button): `src/audio/inputCapture.ts` runs `src/audio/processors/micCapture.worklet.js` as an AudioWorklet, which batches 512-frame mono chunks and posts them to the main thread, which pushes them into `InputAudioBus`. No SharedArrayBuffer is needed, so it works without cross-origin isolation. With the worklet engine (the cross-origin-isolated default) the capture worklet writes samples straight into the engine's shared input ring instead, and the main thread never sees them.

The arena is planar stereo (2 × 16 s at 48 kHz, ~6 MB per looper). A loop records at the width of its audio input (the mic bus is mono); overdubbing a stereo input onto a mono loop widens it by copying L to R first.

## Recording

**● Rec** in the header records a *take*: what the engine renders, for as long as it runs, into the Origin Private File System. **■ m:ss** (or header **Stop**) ends it. **Takes** lists the saved ones.

- **Files.** Each take is a directory `bespokesynth-takes/<takeId>/` holding `master.wav`, one `stem-<id>-<name>.wav` per armed module, `take.mid` when notes were played, and `take.json` (name, rate, frames, files, dropped frames, `complete`). WAVs are 32-bit float stereo at the context rate with the 58-byte IEEE-float header (RIFF, `fmt ` of 18 bytes, `fact`, `data`), so their data starts at byte 58. The WAV size field is the only length limit (4 GiB, about 3 h at 48 kHz); nothing is held in the WASM heap.
- **Rendered, not re-captured.** A take is the signal the engine rendered, so an underrun on the way to the speakers never reaches the file. Rec presses Play first. SDL2 audio cannot record (Rec says so).
- **Worklet engine (default).** `TakeRecorder` (`src/recording/takeRecorder.ts`) opens a take in `src/audio/processors/takeWriter.worker.js`, a dedicated Worker, and hands it and the engine processor one SharedArrayBuffer ring (`createRecordRing`: 4 s, a whole number of frames). After every quantum the processor copies the master and each stem into the ring as interleaved frames (`[L, R, stem0 L, stem0 R, ...]`); the worker drains it every 20 ms and writes with an OPFS sync access handle. A quantum that does not fit is dropped whole and counted (`droppedFrames`, shown in the takes list), never written in part. On Stop the processor reports the frames it wrote, and the worker finishes once all of them have arrived.
- **Main-thread players** (`?audio=ring` / `port`). The graph already renders on the main thread, so the player hands every block it renders to a `MainThreadBlockTap` (`src/recording/blockTap.ts`), which batches 8192 frames and transfers each batch to the same worker.
- **Crash safety.** The worker rewrites the WAV headers every second and `take.json` says `complete: false` until Stop, so a tab that closes mid-take leaves WAVs that open; the takes list reads their length from the file size and marks them incomplete.
- **Stems.** Right-click a module with an audio output and choose **Arm stem** (at most 8; `output` and note/control modules cannot be armed). Armed modules show a dot in the title bar, lit red while a take records. Arming is per session (it is not saved in the patch) and is read when Rec starts; arming during a take applies to the next one. A stem is the module's own output (`AudioGraphEngine::setStemTaps`: `runAudioStep` copies its channels after `processAudio`, mono to both sides), so it holds what the module made, before the cables that follow it and whatever else they mix in. A module removed mid-take leaves its stem silent from then on.
- **MIDI.** `take.mid` is a Standard MIDI File, format 1, 480 PPQ at the take's starting tempo: a tempo track, then **Performance** (QWERTY piano, MIDI in, script notes with no cable, as played) and **Graph** (what the patch played: sequencers, arpeggiator, chorder output and so on, from the same capture the MIDI output uses, `GraphNotePump.setCaptureListener`). A note still held at Stop gets its note-off there; a release whose press came before the take is left out.
- **Into a Sampler.** **→ Sampler** on a take's WAV loads it into the patch's first Sampler (made if there is none). Dragging the row onto the canvas loads it into the Sampler under the pointer, or places a new Sampler at the drop point (`bespoke_drop_target_json`, `installTakeDropTarget`). The bytes are also stored by content hash like an imported sample, so a saved patch reloads them. Takes over 128 MB stay files (download them instead).
- **API.** `__bespoke.startRecording()`, `stopRecording()`, `getRecordingState()`, `listTakes()`, `readTakeFile(takeId, file)`, `deleteTake(takeId)`, `loadTakeIntoSampler(takeId, file, x?, y?)`, `setStemArmed(id, armed)`, `getStemArmed()`. Tests: `tests/e2e/recording.spec.ts` (worklet, ring and port), `tests/unit/takeWriter.test.ts`, `takeRecorder.test.ts`, `recording.test.ts`, the recording section of `engineProcessor.test.ts`, and `test_stems` (C++).

## Offline render

`bespoke_render_offline(seconds, sampleRate)` runs the same `processBlock` plan with no device and writes a WAV (float32 default, 16- or 24-bit optional). **Export WAV** downloads it. Two renders of the same graph are bit-identical (see `test_sample_io_and_offline`).

## Share

**Share** writes `#p=` plus deflated base64url patch JSON. Opening that URL in a clean profile reloads the modules. Patches that reference samples also need those hashes in OPFS, or a `.bspk` bundle (`src/samples/bspkBundle.ts`).
