# WASM audio

Detailed architecture (SDL vs AudioWorklet, block API, CPU load) lives in [../wasm-audio.md](../wasm-audio.md). This page covers the modular graph contract used by the browser canvas.

## Graph roles

`WasmModuleAdapter::audioRole()` classifies modules for `AudioGraphEngine`:

| Role | Examples | Graph behavior |
| --- | --- | --- |
| `AudioSource` | oscillator, noise, sampler, input | Produce audio buffers; participate in audio topology |
| `AudioProcessor` | filter, gain, delay, adsr, looper, mixer, compressor, chorus, waveshaper, reverb, eq | Process incoming audio |
| `Sink` | output | Terminal audio node |
| `ModulationSource` | lfo | Emit per-sample modulation for CV ports |
| `NoteSource` | stepsequencer, pulsetonote, drumseq | Emit note on/off from beat position and/or Pulse cables |
| `NoteProcessor` | chorder, arpeggiator, notefilter, noterouter, noteclip | Take Note events in and emit Note events out, in the same block (see [Note processors](#note-processors)) |
| `PulseSource` | transport, clockdivider | Emit clock pulses; may also consume Pulse (clockdivider) |
| `SceneController` | snapshots | Sets other modules' controls on the engine's clock (see [Snapshots and morphs](#snapshots-and-morphs)); no buffers |

## Port types

Compatible cables require matching `PortType` on source output and destination input:

| Port | Meaning |
| --- | --- |
| `Audio` | Sample stream |
| `Modulation` | Bipolar CV (e.g. LFO → filter cutoff) |
| `Note` | Discrete note on/off (`WasmNoteEvent`: pitch, velocity, isNoteOn, channel, outputPort) |
| `Pulse` | Clock/trigger (`WasmPulseEvent`: timeBeats, strength), delivered only along Pulse cables |

Notes follow **connections only**: events from a `Note` output are delivered to modules whose `Note` inputs are cabled to that source. Web MIDI still fills a global note queue for modules that have **no** note cable (legacy free-play path). An oscillator with a note cable stays silent until gated (no free-run fallback).

Pulses follow the same cable rule. Transport exposes a `Clock` Pulse output. `pulsetonote` converts Pulse to Note (pitch/gate).

### Per-port routing

- **Audio inputs.** By default the engine sums every audio cable into the module's channels. An adapter that returns `sumsAudioInputs() == false` (mixer, compressor) gets zeroed channels plus `context.audioInputs[]`, one `{ channels[2], numChannels, port }` per cable, where `port` is the destination input index. `accumulateAudioInputPort(context, port, dst, numChannels)` sums one port; `audioInputPortChannels(context, port)` reports its width. There is no cable limit: plan steps hold ranges into flat input vectors owned by the plan, sized when it compiles.
- **Note outputs.** A source with more than one `Note` output (drumseq) tags each event with `WasmNoteEvent::outputPort` (its ordinal among the Note outputs). The plan stores a per-cable filter (`PlanStep::noteSourcePortFilters`), so a cable from drumseq *Hat* only delivers hat notes. Single-output sources are unfiltered.
- **Pulse processors.** A `PulseSource` may take Pulse inputs. The plan orders pulse sources upstream-first (`pulseSourceNodeIndices` + `pulseSourcePlans`) and the engine passes the upstream pulses of the same block to `emitPulsesForBeatRange(..., inputPulses, inputPulseCount)`. A pulse cycle is cut: a source only reads slots evaluated before it.
- **Scale.** `quantizesNotesToScale()` defaults to true; drumseq returns false because its pitches are trigger ids.

The oscillator and the sampler play 8 voices each through `VoiceAllocator.h`; the wave-4 and wave-5 synths use `PolyVoiceAdapter`. See [Voices and releases](#voices-and-releases).

## Params and the control fast path

Each adapter declares a `constexpr ParamDescriptor` table (`WasmParams.h`): `{ .id, .name, .minValue, .maxValue, .defaultValue, .kind, .offset, .smoothingMs, .flags }`. The id is the row index (`paramTableIdsAreIndices`) and is stable across builds; `.offset` places the value in the adapter's POD params struct, and `.kind` says how a float is stored there (`Float`, `Int`, `Bool`, ...). A row with no offset is UI-only (serialized, never read by audio). Adapters derive from `AdapterStorage<TParams, TState>` (`AdapterStorage.h`), which generates the block sizes, placement-new and destruction. Port lists are `constexpr PortDescriptor` spans too, so compatibility checks don't allocate.

- **Topology republishes.** Spawn, delete, connect, disconnect, enable and type changes rebuild the snapshot and compile a new plan (`publishAudioGraphSnapshotLocked`).
- **Values don't.** A control change sends `{moduleId, paramId, value, seq}` through the canvas param sink (`ModuleCanvas::setParamSink`): an SPSC queue into the UI module's engine, or the event ring into the worklet engine. `AudioGraphEngine` applies queued changes at block start; params with `smoothingMs > 0` glide with a one-pole smoother that steps once a piece. A `kParamAudioRate` control also gets that glide [sample by sample](#per-sample-ramps-and-delay-time). A full queue falls back to a republish.
- **Adoption.** Each snapshot carries `generation` and the `paramSeq` it already contains. The engine keeps a short history of applied changes and re-applies any newer than the snapshot after adopting it, so a knob value is never rolled back by a publish that crossed it in flight.
- **Counters.** `__bespoke.getEngineStats()` reports plan compiles, publishes, `prepareRuntimeStates` calls, param changes sent/applied/dropped/stale, and resident resource bytes. A knob drag compiles no plans.

### Per-parameter modulation

Any control with an `.offset` (an audio control) takes modulation cables (`ModuleCanvas::connectModulation`). A cable onto a control is an ordinary connection whose destination port is `paramPort(id)` (`kParamPortBase + id`, `WasmParams.h`), with a **depth** (−1..1, a fraction of the control's range) and a **polarity**.

- **Value.** Each piece, the engine sums `depth × signal` over a control's cables and applies it with `modulateParamValue`: `base + amount × (max − min)`, or `base × (max / min)^amount` for a `.logarithmic` control, clamped to the range. The knob value stays the base; the panel and saved patch never see the modulated value.
- **Polarity.** A bipolar cable maps its signal to −1..1, a unipolar one to 0..1. Sources declare their range with `PortDescriptor::unipolar` (envelope and ramper are 0..1, LFOs and audio −1..1). A new cable takes its source's polarity; `setModulationBipolar` changes it.
- **Rate.** Every control follows at block rate: the node runs on a copy of its params where the modulated values are written at the piece's first sample (then `finalizeParams`). A control flagged `kParamAudioRate` also gets the value per sample through `paramSignal(context, id)` (`gain.gain`, `filter.cutoff`, `panner.pan`, `delay.time`). Add the flag only where `processAudio` reads that buffer.
- **Order.** Modulation sources are plan steps in the same topological order as audio steps (`PlanStepKind::Modulation`), so an LFO on another LFO's rate runs first. An Audio output can drive a control or a Modulation port; a stereo slot is read as (L + R) / 2.
- **Event emitters** (note and pulse sources) run before every step, so a cable onto one of their controls reads the value its source held at the end of the previous piece (`kPlanRouteHeld`).
- **Curve.** A cable shapes its signal before the depth (`ModCurve`: linear, exponential, logarithmic, s-curve; both ends stay put, and a bipolar signal is shaped on each side of zero). Right-click the control to change it (`setModulationCurve`).
- **Several outputs.** A modulation source may have up to eight Modulation outputs: the first is its audio slot, the rest are `context.auxModulation` (`macro`).
- **Depth fast path.** A depth change is a `ParamChange` with `paramId = kModDepthParamBase + ordinal`, where the ordinal counts the cables onto that module's controls in connection order. It compiles no plan. Polarity changes and new cables republish.
- **Patch JSON.** A cable onto a control saves `"param"` (the control name, which wins on load), `"depth"`, `"bipolar"` and, unless it is linear, `"curve"`. A cable saved without `"bipolar"` takes its source's polarity.
- **Loops.** A modulation loop (A modulates B, B modulates A) is a [feedback cable](#feedback-cables): the cable that closed it reads its source one 128-frame quantum late.

### Snapshots and morphs

A `snapshots` module holds up to 16 slots of control values. They are recalled, and morphed, by the engine (`AudioGraphScenes.cpp`), not by a stream of `ParamChange` records from the UI thread, so a morph is the same at any host block size, survives a stalled page and exports bit for bit.

- **What crosses to the engine.** `ModuleCanvas::appendScenesLocked` publishes each module as a `SceneBank` (its filled slots) with `SceneTarget`s: one per control that any slot holds, with its value in each slot. The codec (wire version 9) carries them; `planIsWellFormed` checks their ranges. A click sends one `ParamChange` with `paramId = kSceneRecallParam` and the slot as its value.
- **What can be captured.** Every audio control except the slots modules' own, the transport and scale, commands (`kParamCommand`: a looper's Record) and controls that rebuild the sound (`kParamRepublish`: `oversample`). The last kind is left out of slots; the panel counts them and the performance view lists them. A slot stores values by module id and control name: what no longer exists is skipped.
- **When.** `quantize` starts a recall now, on the next beat or on the next bar, to the frame: a piece is cut there (`beginScenePiece`). A Note cable, or MIDI when `midi` is on and nothing is cabled, recalls slot `pitch - basenote`; a pulse at **Next** steps to the next filled slot. Both land on the event's own beat, so a clock divider steps scenes on bar lines.
- **How.** Continuous controls glide over `ms` or `beats` along `curve`, one linear ramp per 128-frame control period; `kParamAudioRate` controls follow it sample by sample. Even a morph of 0 glides for the control's `smoothingMs`, so nothing clicks. Frequencies and times (`.logarithmic`, or a range over 100:1) move in log space. Choices, switches and whole numbers change over at `switchat`.
- **Who wins.** The user, for that control only: a control turned during a morph (or while a recall waits for its bar) leaves the morph and keeps the user's value; the others carry on. The next recall takes it back. Between two snapshots modules, the last recall wins.
- **The pad.** With `pad` on, the four corner slots are blended by `x` and `y` every control period; both take modulation cables. Recalling a slot in the panel turns the pad off. Discrete controls follow the nearest corner.
- **What the patch keeps.** A slot chosen in the panel (or the performance view) is an edit: the controls show the slot's values, and it is one undo step. Recalls from cables, keys and the pad are playback: the knobs keep their own values, and Stop gives those back and rewinds the stepping.
- Tests: `test_snapshots.cpp`. The "Intro, build, drop" demo is the acceptance patch: rendered live and exported over all four sections, the two are bit-identical.

### Feedback cables

A cable whose destination already feeds its source (or a module cabled into itself) closes a loop. It used to make the plan a cycle and silence the patch; now it is a **feedback line** with a fixed delay of `kFeedbackDelayFrames` (128 frames, one render quantum).

- **Which cable.** The compiler takes cables in connection order and makes a cable a feedback line when its destination already reaches its source (`compileAudioProcessPlan`, `reaches`). The cable you connect last to close a loop is the delayed one, so the rest of the loop keeps its order and its zero delay. Audio cables, cables into Modulation ports and cables onto controls can all close a loop.
- **Plan.** `AudioProcessPlan::feedbackLines` holds each line's ends (module, port), the source's output slot and a dedicated `delayed` slot (an audio buffer slot for an Audio source, a modulation slot for a Mod one). The destination reads `delayed` like any other input, so no adapter knows about feedback. `PlanStep::feedbackWrites` names the lines a step feeds.
- **Engine** (`AudioGraphFeedback.cpp`). Each line has a ring of exactly 128 frames per channel. At the start of every piece the engine copies the ring's next frames into `delayed`, and right after the source step runs it writes the source's output over them. No piece is longer than the [control period](#control-period-live-and-offline) of 128 frames, so the delay is exact at any host block size (`test_feedback` checks 64 to 1024 and odd sizes).
- **Lifetime.** Rings are sized by `prepareRuntimeStates`. They are cleared when the transport starts and when the set of feedback cables changes, and kept across a republish that leaves the loops as they were, so an echo tail survives adding a module elsewhere.
- **Canvas.** Every publish marks `Connection::feedback` from the plan; such a cable is drawn dashed with an amber bead at its middle. The flag is not saved: it follows from the cables and their order.
- **Codec.** Wire version 5 carries `feedbackLines` and `feedbackLineIndices`; `planIsWellFormed` checks their slots and indices.

### Control period: live and offline

`processBlock` cuts every block into pieces that end on a grid of `kControlPeriodFrames` (128 frames) counted from Play, as well as at timed notes. Block-rate controls (an LFO's rate, any modulated control without `kParamAudioRate`) and smoothers therefore change at the same frames whatever the host's block size, and a feedback line's ring is never outrun. Every host the app uses renders a multiple of 128 frames per call (the worklet engine and the ring and port backends 128, SDL 512 or 1024), so a patch renders the same live as offline, sample for sample.

`test_engine_acceptance` checks this on the `feedback-loop` demo, the issue #148 acceptance patch: an LFO sweeps a second LFO's rate, the second LFO moves a filter's cutoff, each note's envelope stretches the delay time, and the delay feeds itself back through a lowpass filter and a gain. Rendered by `OfflineRender`, by the worklet engine (snapshot codec, 128-frame quanta) and by the UI module's engine at 128, 512 and 1024 frames a block, the output is bit-identical; a 441-frame host block (not a multiple of the period) stays within 0.008 of it. The demo's golden is in `golden/demos.json`. The same test times a 64-node patch (seven copies of that voice: seven feedback loops and 21 modulation cables) at 128 frames a block: p99 measured 4 to 11% of the block period in Node, and the test fails at half of it.

### Per-sample ramps and delay time

A smoothed control moves once a piece: the smoother advances by the piece's length and the node sees the new value from the piece's first sample. For most controls that is inaudible; for gain, cutoff, pan and delay time a step every 128 frames is a zipper.

- **Ramps.** `advanceSmoothers` records each moving smoother's start and end value for the piece (`PieceRamp`). A `kParamAudioRate` control then gets a linear ramp between them through `paramSignal(context, id)`, `from + (to − from) × (k + 1) / n` at sample `k`, whether or not a cable modulates it. Under a cable the ramp is the base the cable's signal is added to. A control that is not audio rate, or not moving, costs nothing (`test_param_ramps`).
- **Delay time.** `delay.time` is audio rate. A knob change (or patch automation) crossfades from the old read head to the new one over 30 ms instead of sliding the head, so a jump neither clicks nor bends the pitch of the echo. A cable on `time` moves the head every sample through a 2 ms smoother, which bends the pitch like a tape delay; that is the effect a modulated delay is for.

### Runtime state

Each module's runtime state (`WasmModuleAdapter::runtimeStateSize`) is its own zeroed, 16-byte aligned allocation, made by `prepareRuntimeStates` on the thread that publishes. Adding or removing other modules neither moves nor copies it, so a publish costs the new modules' init and nothing per playing module. A module that leaves the graph frees its state at the next prepare; one that comes back under its id (undo) starts fresh, and an id that changes type gets the new type's state. `getEngineStats()` reports `runtimeStateBytes`. `test_runtime_states` checks that forty modules added one publish at a time leave a playing path bit-identical and its state where it was, and that add / remove cycles do not grow the engine.

### Latency compensation

An adapter that delays its output reports it with `WasmModuleAdapter::latencySamples()` (the vocoder: one FFT frame, 1024 samples, and its dry signal is delayed by the same frame so the mix knob blends aligned signals).

- **Plan.** `compileAudioProcessPlan` gives every audio step a `latency`: its slowest audio input plus its own `latencySamples()`. Each audio input that arrives sooner than the slowest one gets a delay of the difference in `audioInputDelays` (parallel to `audioInputSlots`, at most `kMaxLatencyCompensationFrames` = 8192); `compensationFrames` is their sum and `outputLatency` the Output step's latency. A feedback input is neither delayed nor counted: its delay is the loop's.
- **Engine** (`AudioGraphLatency.cpp`). `prepareRuntimeStates` sizes one two-channel ring per delayed input from `compensationFrames`; `gatherAudioInputs` passes a delayed input through its ring before the destination reads it, so a dry path beside a vocoder meets the wet path aligned at any block size (`test_latency`). Rings are cleared when the delays change. Latency carried by modulation and event cables is not compensated.
- **Params.** `latencySamples(params)` gets the node's params block, so latency can follow a control (oversampling). Such a control is flagged `kParamRepublish`: a change republishes and recompiles the plan instead of taking the control fast path, and it takes no modulation cable (`ParamDescriptor::isModulatable`).
- **Reporting.** `__bespoke.getEngineStats().graphLatencyFrames` is the published plan's `outputLatency`. The codec (wire version 6) carries the delays; `planIsWellFormed` checks they are in range and add up to `compensationFrames`.

## Voices and releases

No note-driven module starts, stops, retriggers or loses a voice in one sample. `test_voice_clicks` plays each of them through on / off / retrigger / steal and fails when a step between two samples is larger than the notes' own waveforms can make.

- **Declick ramps.** Every `oscillator` and `sampler` voice has a `dsp::Envelope`: 2 ms up, and 15 ms down (to -60 dB) at note-off (`kDeclickAttackMs`, `kDeclickReleaseMs` in `VoiceAllocator.h`). The sampler's `release` control replaces the 15 ms in Loop and Gate modes; a one-shot plays to its end whatever the key does. A region that starts or ends inside the file also gets a 1 ms edge fade.
- **Phase.** A note-on starts the waveform at phase 0, so a note sounds the same every time.
- **Stolen and retriggered voices.** What the voice was playing is rendered 256 frames further into a `dsp::StealTail` and fades out there while the new note starts. The tail is a fixed ring in the module's runtime state, so stealing allocates nothing and any number of steals share it. A held Karplus string struck again keeps ringing instead, as a real one does.
- **Which voice.** A free one, then the oldest released one, then the oldest held one.
- **The ADSR** keeps its held keys in `HeldNotes` (shared with the `envelope` modulator) and releases when the last one is lifted. An attack starts from the current level. With `legato` on, a key pressed while another is down does not retrigger.
- **Recabling.** `PlanStep::noteSourceKey` names a module's note cables. When it changes, the notes held through the old cables are released, since their note-offs can no longer arrive.

### Who shapes the release

Design decision: **the plan tells a voice source how long the envelopes after it take to release**, and the source keeps sounding for that long. The other option was an attack and release control on the oscillator. It is simpler, but every saved oscillator → ADSR patch would have stayed without a tail until someone set the same time in two places. So the oscillator has no release control; put an ADSR after it.

- **In the plan.** `AudioProcessPlan.cpp` (`planReleaseEnvelopes`) gives each note-driven source the ADSRs downstream of it (`PlanStep::releaseEnvelopes`, codec wire version 8): through any effects, and through modulation cables. An adapter is such an envelope when it returns its release from `voiceReleaseMs(params)`. At note-off the engine passes the longest of their current releases as `context.downstreamReleaseMs`, so turning the knob needs no new plan. Feedback cables do not count.
- **Only when the envelope closes with the note.** An ADSR counts if it hears the same notes as the source (the same sequencer, possibly through note effects, or both the keyboard). It does not count if the source also reaches the Output around its envelopes, because the dry path would drone on.
- **Chords.** The last note-off lets its voice ring at full level for the envelope to fade. While another key is down the envelope stays open, so a lifted voice only waits 30 ms before fading. Keys of one chord lifted within that time ring together.
- **The next note.** Ringing voices fade in 15 ms when a new note starts, because the envelope opens again.

Limits: the length is the ADSR's knob value, without modulation, read at note-off. An `envelope` modulator on a gain is not counted; use an ADSR. `fmsynth`, `singleoscillator`, `karplusstrong`, `seaofgrain` and `drumsynth` end their notes with their own release controls. Two output ports of one drum sequencer count as the same notes.

### Pulse width and unison

`oscillator` has `pulseWidth` (the part of the cycle a square is high, 5 to 95%), `unison` (1 to 7 oscillators a note), `detune` (cents from the centre to the outermost one) and `spread` (their panning). The defaults are one oscillator at 50%, which is the sound of earlier patches; the output is stereo only with `unison` above 1 and some `spread`. Unison is scaled by one over the square root of the count, and its start phases are fixed, so renders repeat. On the panel, `detune`, `spread` and `pulseWidth` appear when they have something to act on (`OscillatorModule::rowShown`).

## Band limiting and oversampling

- **Oscillator.** The `oscillator` adapter draws its shapes with `dsp/BlepOscillator.h`, owned by the WASM build (desktop `Source/Oscillator` is unchanged and still drives the LFO). Sine and triangle are the desktop shapes sample for sample. Saw and square subtract a two-sample PolyBLEP at each jump, which cuts what folds back below Nyquist by 14 to 17 dB at A6 and A7 (`test_sound_quality`); away from a jump the samples are the naive ones. A voice that starts from silence plays its first sample unsmoothed, so a note still starts on its frame.
- **Oversampling.** `waveshaper`, `distortion` and `fmsynth` have an `oversample` control: off, 2x or 4x (`dsp/Oversampler.h`). Linear-phase halfband FIR stages: 63 taps between the host rate and 2x (about −80 dB above 0.29 fs, so aliases land above 20 kHz at 48 kHz) and 19 taps between 2x and 4x. The effects run their curve at the high rate on upsampled input; the FM synth runs its operators at the high rate and decimates. A tanh waveshaper on a 4.5 kHz sine drops from −21 dB of aliasing to −46 dB at 2x and −98 dB at 4x.
- **Latency.** Up and down delays an effect by 31 samples at 2x and 36 at 4x; the FM synth's decimation by 16 and 19. The adapters report it (`latencySamples(params)`), the control is `kParamRepublish`, and the plan delays parallel paths to match ([latency compensation](#latency-compensation)). The waveshaper's dry signal goes through the same filters, so its mix knob stays aligned.

## Stereo bus

Audio buffers are **planar stereo**. Each `AudioProcessPlan` slot owns `2 × blockSize` floats in `AudioGraphEngine::mAudioArena` (L, then R), sized in `prepareForBlock` on the UI thread. Modulation slots stay mono.

- **Channel count per block.** Before `processAudio` the engine fills `context.audioInputs` / `context.inputChannels` and asks `outputChannelCount(params, context)`. The default follows the widest input, so a mono chain (osc → filter → gain → output) stays mono and costs what it did before. The adapter then writes `context.numChannels` buffers in `processAudio(state, params, float* const* channels, context)`; `channels[1]` is null for a mono block.
- **Up/downmix at cable boundaries.** Ports declare `PortChannels::Any | Mono | Stereo`. The plan, not the adapter, picks a `PlanChannelMix` per cable: a stereo cable into a mono port is summed to mid, (L + R) / 2, and a mono cable into a stereo port is L on both sides. A mono slot hands out its L buffer as R (`WasmAudioInput::channels[1] == channels[0]`), so upmixing is free.
- **Who widens.** `panner` (test module: one stereo output, equal-power `pan`), `mixer` (pan), `delay` (`pingpong` > 0 cross-couples the feedback paths), `chorus` (voice A → L, voice B → R, scaled by `width`), `reverb` (Freeverb's L/R tails), and `sampler`/`looper` with stereo material. `gain`, `filter`, `waveshaper`, `adsr`, `delay` process each channel; `compressor` is linked (one detector on max |L|,|R|, one gain) and follows the width of its main input.
- **Output.** The Output sink copies L/R to the device independently. `bespoke_process_audio_block` and offline render still write interleaved stereo; the worklet ring is unchanged.
- **Tests / helpers.** `WasmModuleAdapter::processMono` runs one channel (modulation sources, unit tests). `DspSimd.h` adds `accumulatePanned`, `midDownmix` and `peakAbs` next to the mono kernels; `test_stereo.cpp` checks them against scalar loops.

### Mixer pan

`pan1..4` are in `[0, 1]`, `0.5` = centre (UI shows `L100 … C … R100`). The law is equal-power, normalised to unity at centre: `gL = √2·cos(θ)`, `gR = √2·sin(θ)`, `θ = pan·π/2`. A mono input is therefore +3 dB on the near side when panned hard. A stereo input is balanced instead: each side's gain is capped at 1, so hard-left keeps L at unity and fades R out. Saved v4 patches without `pan*` load centred (see below).

### Output limiter and meter

The Output module has a built-in peak limiter, `limit` on by default (click **LIMIT** to toggle). It is linked across L/R, with instant attack, an 80 ms exponential release, no lookahead and a −0.3 dBFS ceiling (`OutputModuleAdapter::kLimiterCeiling`), so the output never exceeds the ceiling. A non-finite sample is replaced by silence before it reaches the device. With `limit` off, the engine's final ±1 clamp is the only protection (desktop's `OutputChannel` `limit` is that clamp). A patch that stays under the ceiling, such as `?renderTest=1`, passes through unchanged.

The Output VU shows **pre-limit** true peaks per channel: `AudioGraphEngine::takeOutputPeak(ch)` measures the summed Output input before the limiter, on every backend (it no longer reads the SDL backend's post-clip level). The **CLIP** LED lights for about a second whenever a pre-limit peak exceeds 1.0, so it warns even while the limiter is protecting the output.

### Analyzer

`AudioAnalysis::pushStereo` feeds the scope ring with the mid collapse (L + R) / 2 of the device output. Both spectrum paths (`analyzer_fft.wgsl` on WebGPU, `computeSpectrum` on WebGL2) read that ring.

The visualizer modules do not read this ring: each draws its own [module tap](#module-taps).

## Scale snapshot

The Scale module stays a singleton UI editor (`WasmAudioRole::None`). `AudioGraphSnapshot::musicScale` copies `{ root, mode }` at publish time. `quantizeMidiPitch` snaps note events when the engine fills `context.notes`. Chromatic mode is identity. A loaded Scala `.scl`/`.kbm` replaces the mode quantizer with a 128-entry note → Hz table (`GraphMusicScale::noteFrequency`); see [live-instrument.md](live-instrument.md#scala-tunings-scl--kbm).

## Missing controls on load

`migratePatchState` fills every control a saved patch lacks with its descriptor default, for current-version patches too. Additive controls (mixer `pan1..4` → 0.5, output `limit` → on, chorus `width` → 1) therefore did not need a schema bump; `kPatchSchemaVersion` stays 4.

## MIDI map (patch schema 4)

Top-level patch JSON:

```json
"midi": { "note_channel": -1, "cc": [
  { "channel": -1, "cc": 7, "module_id": 3, "control": "gain", "min": 0, "max": 1 }
]}
```

- `note_channel` ≥ 0 filters `bespoke_midi_note_on/off`; `-1` is omni.
- Empty `"cc": []` is a no-op (CC does nothing).
- Schema v3 patches without `midi` migrate to CC7 → first gain, CC74 → first filter cutoff (20–20000 Hz), CC1 → first LFO depth.

CC is applied on the UI thread via `ModuleCanvas::applyMidiCc`. Shift-click a control to arm MIDI learn; learned maps are saved in this schema (see [live-instrument.md](live-instrument.md)).

## Step sequencer (`stepsequencer`)

Canvas module under the **Pulse** spawn category. Adapter: `StepSequencerModuleAdapter`.

| Control | Default | Semantics |
| --- | --- | --- |
| `pattern` | `0x1111` | 16-bit mask; bit *i* = step *i* active |
| `pitch` | 60 | MIDI note for active steps |
| `gate` | 0.75 | Gate length as a fraction of one 16th-note step |
| `steps` | 16 | Pattern length (1–16) |

Timing syncs to `AudioGraphSnapshot` transport BPM / beat position (16th notes). UI is a clickable 16-step grid; pattern is serialized like any other control via `WasmPatchState`.

Canonical demo: `?renderTest=1` (sequencer → oscillator Pitch → filter → gain → output, plus LFO CV).

## Catalog wave 2 (FX / Pulse)

| Type id | Spawn category | Ports (in → out) | Controls | DSP |
| --- | --- | --- | --- | --- |
| `mixer` | FX | 4× Audio → Audio | `level1..4`, `pan1..4`, `master` | Stereo out. SIMD `accumulatePanned` (mono in) / `accumulateScaled` (stereo in) per port; equal-power pan (see [Stereo bus](#mixer-pan)) |
| `compressor` | FX | Audio In, Audio Sidechain → Audio | `threshold` dB, `ratio`, `attack`/`release` ms, `makeup` dB, `knee` dB | In-adapter feed-forward, soft knee, log-domain ballistics |
| `chorus` | FX | Audio, Mod → Audio | `rate`, `depth`, `delay` ms, `feedback`, `mix`, `width` | 2-voice modulated delay, one 4096-sample ring per channel in runtime state. Voice A → L, voice B → R, blended by `width` (0 = old mono sum; a mono input at width 0 stays mono). Mod CV adds up to ±6 ms |
| `waveshaper` | FX | Audio, Mod (drive) → Audio | `drive`, `mode` (Soft/Tanh/Fold/Hard), `mix`, `level` | Stateless per-sample. Drive CV scales drive by (1 + cv) |
| `reverb` | FX | Audio → Audio | `room`, `damping`, `mix` | `libs/freeverb` `revmodel` (see below). Always stereo out |
| `clockdivider` | Pulse | Pulse → Pulse | `divide` 1–32, `offset` | Passes every Nth pulse |
| `drumseq` | Pulse | Pulse → 4× Note (Kick/Snare/Hat/Tom) | `kick`/`snare`/`hat`/`tom` 16-bit masks, `*pitch`, `steps`, `gate` | Each pulse advances one step. Silent without a Pulse cable |

Sliders use the shared `SliderPanelModule` (one spec table per adapter drives controls, defaults, clamping and UI).

**Reverb / Freeverb.** The `reverb` type keeps its id and controls (saved patches load unchanged) but its kernel is now Jezar's Freeverb from `libs/freeverb` (public domain), the same code the desktop `FreeverbEffect` wraps. The desktop effect class is not compiled. `revmodel` holds pointers into its own buffers, so the adapter detects a runtime-arena move (`boundTo != this`) and rebuilds the model in place. The tail restarts; nothing dangles. It uses 44.1 kHz tunings at every rate.

**juce_dsp spike.** `juce_dsp.h` does compile for wasm (`JUCE_USE_SIMD` resolves to 0, so the SIMD `#error` never fires). It is not header-only, though: `Compressor`/`Chorus`/`DelayLine`/`WaveShaper` bodies and their explicit instantiations live in `juce_dsp.cpp`, which pulls FFT/convolution/oversampling. The compressor and chorus kernels are therefore in-adapter scalar code, and `BESPOKE_WASM_JUCE_DSP` was not added.

Second fixture: `?renderTest=2`. Transport → drumseq; Kick → sine osc (55 Hz), Snare/Hat → ADSRs on one noise source → mixer ch 1–3 → compressor → output. It plays a four-on-the-floor loop with no MIDI (`tests/e2e/drum-bus.spec.ts`).

## Catalog wave 3 (Input / EQ / Note processors)

| Type id | Spawn category | Ports (in → out) | Controls | Behavior |
| --- | --- | --- | --- | --- |
| `input` | Synth | → Audio | `gain` 0–2, `mute` | The mic bus (`context.inputAudio`, mono, see [samples.md](samples.md#looper)) as an Audio source. Only goes where it is cabled, so feedback needs an explicit Input → … → Output cable; there is no separate monitor switch. Shows "Mic off" until the header **Mic** button starts capture, then a level bar |
| `eq` | FX | Audio → Audio | `lowFreq`/`lowGain`, `midFreq`/`midGain`/`midQ`, `hiMidFreq`/`hiMidGain`/`hiMidQ`, `highFreq`/`highGain` (gains ±18 dB), `output` dB | Low shelf, two peaks, high shelf on `Source/BiquadFilter` (the desktop `EQ.cpp` is not compiled). Coefficients are rebuilt only when a control moves; a band within 0.01 dB of flat is skipped, so a flat EQ is a bit-exact bypass. Frequencies slide logarithmically |
| `chorder` | Note | Note → Note | `chord` (Major … Octave, Custom), `inversion`, `tone2..4` (Custom), `level` | One chord per input note. A tone shared by two held chords is not retriggered and stays on until its last key goes |
| `arpeggiator` | Note | Note → Note | `rate` (1/4 … 1/32), `mode` (Up/Down/Up-Down/Random/As played), `octaves` 1–4, `gate` | Walks the held notes on transport beats; silent while the transport is stopped |
| `notefilter` | Note | Note → Note | `low`, `high`, `mode` (Inside/Outside) | Pitch-range gate. A note-off always follows its note-on, so editing the range mid-hold cannot hang a voice |
| `noterouter` | Note | Note → 4× Note | `outputs` 2–4, `mode` (Round robin / Pitch split), `split`, `zone` | Deals notes to outputs; the off follows its on to the same output |

### Note processors

A `NoteProcessor` implements `processNotes(runtime, params, block, out, max, count)`. The engine hands it the merged Note events of its upstream cables **from the same block** and collects what it emits, exactly like pulse processors.

- **Order.** `AudioProcessPlan::noteSourceNodeIndices` holds note sources and processors together, topologically ordered upstream-first (`orderEventSources`, shared with the pulse plan). An `EventSourcePlan` lists the earlier scratch slots it reads (`noteSourceScratchSlots`, with `noteSourcePortFilters` for multi-output sources such as `drumseq` and `noterouter`). A cycle is rejected like any other.
- **Consumers.** Oscillator and sampler read `step.noteSourceScratchSlots` as before, so they work behind any chain without knowing a processor exists. `WasmNoteEvent::outputPort` is how a multi-output source tells its cables apart.
- **No Note cable.** A processor with no incoming Note cable listens to the *performance* (QWERTY and MIDI in). `AudioProcessPlan::performanceNotesProcessed` records that, so MIDI in → chorder → oscillator needs no sequencer. Performance notes are Scale-quantized once, before any processor runs; processors emit exact intervals (`quantizesNotesToScale()` is false).
- **Allocation.** Processor state is a fixed-size runtime block (held-note tables, bitsets), pre-sized with every other module's by `prepareRuntimeStates`. Nothing allocates in `processBlock`; the tests run the whole chain under the allocation trap.
- **Transport stop.** Processor state resets with the transport (`resetEventSourceState`), and the engine ends every note it reported to MIDI out. Synth voices are not reset, so a note that sounds at the stop still needs its note-off when the transport starts again. `stopRuntimeState` says who sends it: a module that returns true still knows its notes and ends them (or keeps them, like `notelatch`); for one that forgot them the engine puts the note-offs in front of what it plays next (`followOutputNotes`).
- **Unplugging.** A processor waits for the note-offs of what it heard. When its Note cables change, the engine sends them itself (`followInputNotes`). Both keep up to `OpenNotes::kMaxNotes` (160) open notes per emitter.

### Graph notes to MIDI out

`AudioGraphEngine::setMidiOutCapture(true)` makes `processBlock` copy the notes of every note source and processor into a 512-entry SPSC ring (`drainMidiOut`). Only *reporting* emitters are captured: a source whose Note cables all end in processors is silent here (`EventSourcePlan::reportsToMidiOut`), because the processor's output is what the patch plays. Without that rule a sequencer into a chorder would send both the raw note and the chord. Capture is off unless the host asks, so a patch with no MIDI port pays nothing.

The host side is `GraphNotePump` (`src/app/graphMidiOut.ts`): every 8 ms it follows the port selection (`bespoke_set_graph_note_capture`), drains `bespoke_drain_graph_notes` (four int32 words per event, `MidiOutWire.h`), and sends the bytes with a Web MIDI timestamp of `now +` the audio still queued in the worklet ring (or, with the worklet engine, the device latency), so MIDI lands with the sound. With the worklet engine the notes come from the engine's capture through a SharedArrayBuffer ring (`GraphNotePump.setSource`) instead of `bespoke_drain_graph_notes`. Details and the dedup rules: [live-instrument.md](live-instrument.md#midi-out-and-clock).

### Unknown module types

`ModuleCanvas::applyStateSnapshot` (and undo's restore) creates a `PlaceholderModule` for a saved `type` this build lacks, instead of failing or aliasing another module. It has no ports and no DSP; its title is the original type name. Its controls and string extras are kept and written back under the original `type`, and every cable that touched it is kept in `mDanglingConnections` and saved back unchanged (the badge reads "N cables kept, not connected"). The audio graph never sees it. `createModule("vocoder", ...)` from the UI or the C API still fails: placeholders only come from loading. `bespoke_get_placeholder_count()` reports how many a patch loaded.

### Loading a patch

`bespoke_load_state_json` calls `resetAudioGraphEngineForPatch()` (`WasmRuntimeState.cpp`): the live engine is reset in place (`resetClock`: transport clock, queued input notes, every module's runtime state, plus note-offs for anything still sounding on the MIDI output) and its state is re-sized for the new graph. It keeps the block size set at init and its MIDI-out capture setting. Before this, a load swapped in a brand-new `AudioGraphEngine` that was never `prepareForBlock`'d, so `processBlock` returned early and a loaded patch stayed silent (and reported no graph notes) until something else re-prepared the engine.

## Catalog wave 4 (#127: voices, note FX, stereo FX, vocoder, send, modulators)

The issue calls this "catalogue wave 3"; the code and tests call it wave 4 (`test_catalog_wave4.cpp`), after the Input/EQ wave above. Every module has a graph test, a slot in the saved-state fixture, a spawn-menu entry with a description, and hover help ([live-instrument.md](live-instrument.md#module-help)).

| Type id | Spawn category | Ports (in → out) | Behavior |
| --- | --- | --- | --- |
| `fmsynth` | Synth | Note → Audio | Desktop `FMVoice` kernel: carrier, harmonic ratio + tweak, two modulators with their own index envelope. Up to 8 voices (`voices`), oldest stolen |
| `karplusstrong` | Synth | Note → Audio | Plucked string: sine/noise/mix/saw excitation, loop filter with group-delay compensation (pitch within 10 cents), `release` damps after the note-off |
| `seaofgrain` | Synth | Note → Audio (stereo) | Granular voices (16 grains each) over a `SampleStore` buffer; keys set grain pitch (`mode` 1) or position (`mode` 0). Defaults to the bundled tonal pad; drop a file on it to replace |
| `notechance` | Note | Note → Note | Passes each note with probability `chance`; `deterministic` repeats a `length`-step pattern from `seed` |
| `capo` | Note | Note → Note | Transposes by `capo` semitones, or scale degrees with `diatonic`; `retrigger` re-sounds held notes when it moves |
| `pitchbender` | Note | Note → Note | Adds `bend` × `range` semitones to every note, as bend events while notes sound |
| `notesequencer` | Pulse | → Note | 16-step pitch grid with velocity and length lanes; rows walk the Scale (`mode` 0) or semitones |
| `bitcrush` | FX | Audio → Audio | Bit depth (`crush`) and sample-and-hold (`downsamp`) |
| `distortion` | FX | Audio → Audio | Desktop distortion types (clean … grungy), preamp, fuzz, optional input DC removal |
| `stereowidth` | FX | Audio (stereo) → Audio | Mid/side `width` 0–2 plus a Haas delay (`widen`) that widens a mono source |
| `pingpongdelay` | FX | Audio (stereo) → Audio | Tempo-synced (or ms) delay whose echoes alternate left/right; the first echo is left |
| `vocoder` | FX | Carrier + Modulator → Audio | STFT (1024 / hop 256, PFFFT) with log-spaced bands; the carrier takes the modulator's smoothed band envelope |
| `send` | FX | Audio → Out + Send | Splits a signal: `amount` goes to the Send output, `crossfade` dips the main output |
| `envelope` | Mod | Note + Pulse → Mod | ADSR between `low` and `high`. A note-on starts it, the last note-off releases it; a pulse fires a one-shot on its frame |
| `ramper` | Mod | Note + Pulse → Mod | `start` → `target` over `length` beats when triggered, or a transport-locked sawtooth (`mode` 1) |

`eq` now draws its combined response curve (`EqModuleAdapter::responseDb`, `WidgetPainter::drawResponseCurve`).

### Engine additions

- **Pitch bend events.** `WasmNoteEvent::kind == NoteEventKind::PitchBend` re-bends the sounding note at `pitch` (semitones in `pitchBend`); a note-on carries its starting bend. Note processors forward them, and voices fold them into `PolyVoiceSlot::frequency`.
- **Aux outputs.** An adapter may declare up to `kMaxAuxAudioOutputs` (3) audio outputs past its first. The plan gives each a slot (`AudioProcessPlan::auxOutputSlots`) and the adapter writes `context.auxOutputs`. `send` is the first user.
- **Modulation sources with events.** `modulationSourcePlans` (parallel to `modulationSourceNodeIndices`) lists the Note/Pulse cables into each modulation source, so `envelope` and `ramper` see notes and pulses from the same block, upstream-first. Uncabled, they follow the performance notes like note processors do.
- **`gain` Mod input** is additive: `clamp(gain + mod, 0, 1)` per sample (the every-dsp golden was re-recorded once for it).
- The snapshot wire format went to version 3 (aux slots and modulation event plans).

### Shared infrastructure

| Piece | File | Used by |
| --- | --- | --- |
| `PolyVoiceAdapter<Derived, Params, Voice>` | `PolyVoiceAdapter.h` | fmsynth, karplusstrong, seaofgrain: allocation and stealing, per-voice amp `dsp::Envelope`, Scale pitch + bend |
| `NoteTransformAdapter<Derived, Params, Extra>` | `NoteTransformAdapter.h` | capo, notechance, pitchbender: one note out per key, note-offs and bends follow the pitch actually sounding |
| Sample source helpers | `SampleSource.h` | sampler, seaofgrain: bind `extras.sampleHash`, rebind in the worklet, report resources, interpolated reads |
| `dsp::RealFft` (PFFFT) | `dsp/Fft.h`, `third_party/pffft` | vocoder and `AudioAnalysis::computeSpectrum` (decision: [module-porting.md](module-porting.md#catalog-wave-4-127)) |
| `dsp::Envelope`, `dsp::SineTable` | `dsp/Envelope.h`, `dsp/SineTable.h` | voices, envelope modulator, FM operators |

## Catalog wave 5 (sequencers, note FX, audio, visualizers)

Every module has a golden render (`wasm/tests/golden/wave5.json`, `test_golden_wave5`), behaviour tests in `test_catalog_wave5.cpp`, hover help and a desktop `.bsk` mapping. The "Generative" demo chains the Euclidean sequencer, note effects and two visualizers.

| Type id | Spawn category | Ports (in → out) | Behavior |
| --- | --- | --- | --- |
| `euclideansequencer` | Pulse | → Note + one per ring | Four rings, each with its own steps, hits, rotation, pitch and offset |
| `circlesequencer` | Pulse | → Note | Four rings of hand-set steps with their own lengths, over one measure |
| `polyrhythms` | Pulse | → Note | Eight rows that each divide the measure into their own number of steps |
| `notelooper` | Note | Note → Note | Passes notes through; while `write` is on, records them into a loop of `bars` measures |
| `m185sequencer` | Pulse | Pulse → Note | Eight steps with pitch, pulse count and gate mode |
| `slidersequencer` | Pulse | → Note | Eight notes at free positions along a loop |
| `playsequencer` | Pulse | Note → Note | 16 lanes; records notes 0–15 as they are played and repeats them |
| `notehumanizer` | Note | Note → Note | Random delay and velocity spread |
| `notedelayer` | Note | Note → Note | Delays notes by a fraction of a measure or milliseconds |
| `notelatch` | Note | Note → Note | Press to hold, press again to release |
| `notestrummer` | Note | Note → Note | Held notes sound as the `strum` position sweeps across them |
| `velocityscaler` | Note | Note → Note | Multiplies note-on velocity |
| `unstablepitch` | Note | Note → Note | Wandering per-note pitch bend |
| `multitapdelay` | FX | Audio → Audio | Four taps with time, gain, feedback and feedback pan |
| `multibandcompressor` | FX | Audio → Audio | Crossovers from the shared `BiquadFilter`; each band is normalized by its peak follower |
| `drumsynth` | Synth | Note → Audio | Eight synthesized pads on notes 0–7; no samples |
| `singleoscillator` | Synth | Note → Audio (stereo) | The desktop polyphonic synth: unison, hard sync, filter envelope, per-note expression |
| `audiometer` | Other | Audio → Audio | Level meter |
| `waveformviewer` | Other | Audio + Note → Audio | Triggered scope |
| `spectraldisplay` | Other | Audio → Audio | Spectrum |
| `lissajous` | Other | Audio → Audio | X/Y figure |
| `keyboarddisplay` | Other | Note → Note | Lights the held notes |
| `chorddisplayer` | Other | Note → Note | Names the held chord in the graph Scale |

As with every module, nothing runs until the patch has an Output module (the plan is invalid without one).

Differences from the desktop: the drum synth has its own fixed pads (no kit presets or multi-out), and the oscillator has no `Mod` input, so a desktop control cable onto it is reported as a dropped target on import.

### Engine additions

- **Module taps** (below).
- **Beat-time helpers** (`NoteScheduling.h`): a step grid that visits each step once however the blocks fall, pending note-offs and a hold queue for late notes, all in fixed storage.
- **`stopRuntimeState`** runs while the transport is stopped. Synth voices are not reset by Stop, so the wave-5 modules that owe a note-off keep it (due at beat 0) or keep the held key, and keep what they recorded. The older sequencers and note processors forget theirs, and the engine ends them ([Note processors](#note-processors)).
- **A cabled Clock** is visible to a note source even when it is quiet: `emitNotesForBeatRange` gets a non-null `pulses`.
- **`firstNoteOutputCarriesAll`** for a sequencer whose first note output carries every note and the later ones one ring each.

### Module taps

A visualizer's adapter returns a `tapKind()`; the engine then gives the node one of `kMaxTaps` (16) slots in a `TapBus` (`ModuleTaps.h`) when the runtime states are prepared. Further visualizers stay blank.

| Kind | What the engine writes | Used by |
| --- | --- | --- |
| `Audio` | The newest `kTapFrames` (2048) stereo frames of the module's output, plus `writeTapData` | audiometer, waveformviewer, spectraldisplay, lissajous |
| `Notes` | The velocity of each held pitch | keyboarddisplay |
| `Data` | Whatever `writeTapData` fills (`kTapDataBytes`) | chorddisplayer, notelooper, noteclip, playsequencer, snapshots |

Taps are read-only: nothing feeds back into the graph, and nothing allocates in `processBlock`. On the main-thread backends the panel reads the engine's bus directly; the worklet engine copies it into a SharedArrayBuffer (`createTapShare`, guarded by a sequence counter) that the UI module reads. While the transport is stopped, panels get an empty tap, so no trace freezes on screen. The scope and spectrum widgets draw through `WidgetPainter`: WebGPU uses the live waveform and spectrum shaders, with up to eight module windows beside the docked analyzer; WebGL2 draws the same data on the CPU.

### Signal taps

The cables show what they carry, so the engine also keeps a short history of each output that has a cable on screen (`SignalTaps.h`, `AudioGraphSignalTaps.cpp`). It is separate from the module taps above: those record one visualizer module each in full, these record up to `kMaxSignalTaps` (64) outputs, decimated.

- **What is watched.** `ModuleCanvas::render` lists the outputs whose cables it drew (`signalWatches()`, with a generation that changes with the list): none while the transport is stopped, with Cable activity Off, or for cables off screen. The host hands the list to the engine that plays (`AudioGraphEngine::setSignalWatches`). With an empty list `processBlock` does one `count > 0` test per step and nothing else.
- **What a slot holds.** For an Audio or Modulation output: `kSignalTapFrames` (128) frames of min, max and mean square over `kSignalTapDecimation` (8) samples each (about 21 ms at 48 kHz; stereo is read as its mid), and the newest sample. For a Note or Pulse output: a count and the last `kSignalTapEvents` (8) note-ons. Every slot also carries `phase`, from `WasmModuleAdapter::tapPhase`: where the module is in its cycle (an LFO's phase, a sequencer's step, an envelope's stage), which its panel draws.
- **Rules.** Slots are in watch-list order and an output that stays listed keeps its history. `prepareRuntimeStates` ties each slot to its node; capture is a loop over the node's own slots, with no allocation and no lock. The engine never reads a tap, and a watched patch renders bit-identical audio (`test_signal_taps`). A stop clears the history.
- **Transport to the UI.** The main-thread players (`ring`, `port`, SDL) run the engine in the UI module, so the canvas reads its bus directly (`port` posts audio blocks to its worklet, but the graph and its taps stay on the main thread). The worklet engine gets the watch list as a `signalWatches` message and copies the used slots into a SharedArrayBuffer every `TAP_QUANTA` quanta (`_publishSignals`; word 0 of the header is a sequence number, word 1 the bytes published); `syncToMain` mirrors them into the UI module (`bespoke_signal_mirror_ptr`). `ModuleCanvas::feedSignals` copies the bus once per host frame, so drawing never reads memory the engine is writing.
- **Cost.** On the 64-node acceptance patch (`test_engine_acceptance_cpu_budget`, 128-frame blocks at 44.1 kHz, Release): p50 0.108 ms unwatched, 0.125 ms with all 64 slots watched, against a 2.9 ms period. The run prints both and CI collects them (`engine_64_node_block_tapped`).

How the canvas draws from the taps is in [live-instrument.md](live-instrument.md#live-cables).

## Note clips

A clip (`NoteClip.h`) is a list of notes on a beat axis: start and length in double beats, pitch, velocity, and an optional expression per note (one bend, pressure and slide). It is data, not controls. The `noteclip` module (`NoteClipModuleAdapter`, spawn category Pulse, Note → Note) plays one in time with the transport.

**Data**

- **Immutable and shared.** A module holds a `shared_ptr<const NoteClip>`; an edit makes a new clip with a new `revision`. The canvas, the undo stack, the audio thread and an offline render read the same object without a lock.
- **Limits.** 16,384 notes and 16,384 beats. `normalizeNoteClip` puts every clip in one form: notes that are not finite, start before 0, are silent or lie outside the MIDI range are dropped, the rest are clamped and sorted by start, then pitch. Everything that makes a clip goes through it (`makeNoteClip`); the codec checks received bytes with `noteClipIsNormal`.
- **Lifetime.** `AudioGraphSnapshot::noteClips` owns the clips of a snapshot, and the params hold a plain pointer (`WasmModuleAdapter::clipSlot`, set by `bindNoteClips`). A clip therefore lives as long as a snapshot or an undo step names it, and needs no pinning in `ResourceLifetime.h`. The engine never drops the last reference inside `processBlock`: old snapshots are freed on the UI side.

**Edits do not republish.** `ModuleCanvas::setModuleNoteClip` publishes a copy of the current snapshot with the one clip replaced: a new `generation`, the same `topology`. The engine sees that the topology is the one it plays, so it keeps runtime states, live params and running morphs; no plan is compiled (`Stats::clipPublishCount` counts these publishes). An AudioWorklet engine gets only the clip: `bespoke_encode_note_clip` → a `noteClip` message → `bespoke_audio_apply_note_clip` (wire version 10). The engine ignores a clip for a topology it does not play, and the host sends none while a full snapshot, which has every clip, is on its way.

**Playback**

| Control | Semantics |
| --- | --- |
| `play`, `launch` | Switches the clip on and off at the next launch point: now, or the next beat, bar, two or four bars. Starting the transport starts a clip whose Play is on |
| `loop`, `start`, `length` | The part that plays, in beats; `length` 0 runs to the end of the clip. A part longer than the clip loops with silence. With `loop` off it plays once |
| `transpose` | Semitones; notes that leave 0–127 are not played |
| `swing`, `swingGrid` | Stretches the first and shortens the second of each pair of eighths or sixteenths, note-offs included. 1 is 3:1 |
| `quantize`, `quantizeGrid` | Pulls note starts to the nearest line of the grid, from 0 (as played) to 1 (on it), before the swing. The clip keeps its timing, so the amount can be changed or taken back at any time |
| `record`, `recordMode` | See [Recording](#recording) |

- Quantize and swing are one map from clip beats to played beats (`NoteClipTiming.h`), which never changes the order of two notes. A note keeps its length. One that quantize puts on the end of a loop sounds at its beginning.
- A note with expression is played as a gesture of its own: the note-on has an id (from `0x400000` up, where no live gesture's id is) and starts at the bend, pressure and slide of the note.
- Notes carry exact beats and start on their own frame, so a clip renders the same at any host block size.
- **Every note-on gets its note-off.** The player keeps, per pitch, the beat its note ends on. At the end of the loop or a stop of Play a sounding note is cut there. When the clip, the region or the transport position changes, a note that is still under the playhead in the new clip sounds on to its new end, and the others end at once. Deleting, bypassing or unplugging the module is the cable rule of [Note processors](#note-processors).
- One pitch sounds once: a repeated note ends the one before it, on the same frame. A key at the input takes its pitch over from the clip until it is lifted.
- A piece that has more events than the buffer (`kMaxNoteEventsPerBlock`) carries the rest into the next piece, up to 128 frames late; none is lost.
- **Cost.** `test_note_clip_graph` plays 5,000 notes at 128-frame blocks and 48 kHz: p99 0.006 ms a block, 0.02 ms with the clip replaced before every block, against a 2.67 ms period. Replacing the clip takes about 1 ms on the UI thread.

### Recording

With `record` on, a `noteclip` that plays takes the notes at its input into its clip: from a cable, or from MIDI and the computer keyboard when nothing is cabled.

- **The engine never touches the clip.** `ClipRecorder` (`adapters/NoteClipRecorder.cpp`) pairs each key with its release and puts whole notes on a ring (`ClipCapture.h`), so half a note can never arrive. The host polls it every 16 ms (`src/app/clipRecording.ts`; the worklet engine's records cross a SharedArrayBuffer ring first), and `ModuleCanvas::applyClipRecords` makes the new clip on the UI thread. A full ring drops notes and reports how many.
- **Where a note lands** is where the clip would play it: `transpose` and `swing` are taken out of what was heard, `quantize` stays an amount. Notes are not moved for the audio latency.
- **Ends.** A key still down at the loop point, at Stop, when `record` goes off, or when the loop or the position changes ends its note there. One struck less than half a `quantizeGrid` step before the loop point keeps its length, because quantized it is the first note of the next pass.
- **Heard once.** A note is sent when the clip would have finished playing it, so a key is not played back at you in the same pass.
- **`recordMode`**: overdub adds. Replace silences and removes the old notes it passes, for one time round the loop, and then adds.
- With `loop` off and `length` 0 the clip grows by whole bars as it is played.
- **Expression** from an MPE controller or the on-screen keyboard is kept as one value a note: bend and slide as it was struck, and its highest pressure.
- **One undo step per take.** Undo during a take removes what was recorded so far, and recording goes on.
- `record` is a `kParamTransient` control: it is not saved, copied, undone or captured in snapshots, and it goes off with the transport. An export never records.

Tests: `test_clip_record.cpp` (all of the above, random keys, edits, undo and transport, and a recorded clip exported against live at 128/512/1024 frames), `clipRecording.test.ts`, `clip-record.spec.ts`.

### Tests

`test_note_clip.cpp` (data, text form, player with random controls, edits and seeks), `test_note_clip_graph.cpp` (engine, canvas, undo, worklet, export against live at 128/512/1024 frames, random patch edits), and the golden render `note-clip`. The "Written in clips" demo uses three. How clips are saved is in [patches-and-sessions.md](patches-and-sessions.md#note-clips).

## Per-note expression

A note can belong to a **gesture**: one finger on an MPE controller, one pointer on the on-screen keyboard. The gesture has a note id, and its pitch bend, pressure and slide are the note's own (`NoteExpression.h`). Id 0 is a note without expression (sequencers, QWERTY, plain MIDI), which plays exactly as it did before.

| Value | Range | From |
| --- | --- | --- |
| `pitchBend` | semitones, up to ±96 | MPE pitch bend × the zone's bend range; sideways drag on the on-screen keyboard |
| `pressure` | 0–1 | channel pressure; pointer pressure |
| `slide` | 0–1 | CC74; how far up its key a pointer is |

- **Events.** A note-on carries its id and the expression it starts at. New values are an `isExpression` `NoteMessage` addressed to the id, never to a pitch or a channel, so two fingers on one key are two voices and each note-off ends its own. In the graph they are `NoteEventKind::Expression` events.
- **Timing.** A timestamp puts an expression event on the first control-period boundary (128 frames, counted from Play) at or after its time. It never splits a block, lands on the same frame at any host block size, and never goes ahead of its gesture's note-on. Notes keep their exact frame.
- **Overload.** Expression is refused once the note ring is half full, and untimed values of one gesture replace each other, so a controller's stream can never cost a note (`Stats::expressionsDropped`).
- **Voices.** `dsp::VoiceExpression` glides to each new value over 10 ms, as the desktop `MPESmoother` does, and starts a note exactly at its first values. A synth advances it once per 64-frame chunk and reads `value()`, or `from()` to `value()` for a per-sample ramp over the chunk. Bend applies to all five expressive synths: `oscillator`, `fmsynth`, `karplusstrong`, `sampler` and `seaofgrain` (whose grains take it as they start).
- **Targets.** Those synths have four controls: `pressureTarget`, `pressureAmount`, `slideTarget`, `slideAmount`. A target is Off, Volume or Cutoff (a lowpass on the voice), plus FM index on `fmsynth` and Position on `seaofgrain`. Volume and Cutoff are fully open at 1 and close by the amount at 0. Only notes with a gesture respond, so a patch set up for an MPE controller still plays from a sequencer.
- **Modulators.** `pressuretocv` and `slidetocv` (desktop `pressuretocv` and `modwheeltocv`) put one dimension out as modulation between `min` and `max`. They follow the newest held note, go back to an older one that is still held, and keep the last value after the last release. A note without expression reads as pressure 0.5 and slide 0. Uncabled, they follow the performance.
- **Processors** copy the id to every note they make from a gesture (`gestureOf`, `NoteWriter::push`), pass Expression events on (`pushExpression`), and release under the same id (`pushOff`). An arpeggiator step starts at the latest expression of the key it comes from.
- **While stopped**, gestures are followed one by one: a finger still down on Play starts at its latest values, and every lifted one is released, even two on the same key.
- **Not patch data.** A gesture's expression never reaches the patch, undo or the snapshot: the patch saves only the targets and amounts. The one exception is a recorded [note clip](#recording), which keeps one set of values a note.

`test_expression.cpp` covers all of this. The golden `mpe-gesture` is a recorded MPE performance: `tests/fixtures/mpe-gesture.midi.json` holds the raw MIDI, `mpeGesture.test.ts` checks that the decoder turns it into `wasm/tests/golden/mpe-gesture.notes`, and the C++ side renders that. Live at 128, 512 and 1024-frame blocks it is bit-identical to the offline render. The worklet engine is within 1e-5, because pressure and slide cross its event ring as 16-bit fractions. With ten fingers moving every block on all five synths, the p99 block took 8 to 14% of its period in Node, and the test fails at half of it.

### Bend and Scala tunings

A bend is in semitones (100 cents) from the note's tuned pitch, not in scale steps. The bend range a controller announces is in semitones, so a slide of an octave is an octave in any tuning, and a bend is the same interval from every key. A slide between two neighbouring keys of a non-12-tone scale therefore does not land exactly on the second key. Bending by scale steps would need the scale's shape at every bend position and could be a mode of its own later.

### MIDI 2.0

Web MIDI only delivers MIDI 1.0 messages today. The engine's side is ready for MIDI 2.0 (UMP): expression is floating point and addressed to a note rather than a channel. Per-note pitch bend maps to `pitchBend`, poly pressure to `pressure`, and registered per-note controller 74 to `slide`. Only a second decoder beside `src/mpe/mpeInput.ts` would be needed.

## Audio backends (playback)

| Backend | How to select | Notes |
| --- | --- | --- |
| Worklet engine (default) | automatic when `crossOriginIsolated`, or `?audio=worklet` | The graph runs in `BespokeSynthWASM_audio` inside the AudioWorklet; the UI module sends it snapshots and notes. One quantum of buffering |
| Worklet + SAB ring | `?audio=ring`, or automatic if the engine fails to start | UI module renders via `bespoke_process_audio_block` on the main thread; adaptive lookahead |
| Worklet + message port | `?audio=port`, or automatic without isolation (hosts without COOP/COEP) | Same main-thread rendering and lookahead as the ring, but blocks travel to `portPlayer.worklet.js` as transferred `Float32Array`s, so no `SharedArrayBuffer` is needed. The producer's queue depth comes from the player's stats messages (~11 ms behind), so its lookahead starts at 80 ms |
| SDL2 | `?audio=sdl`, or automatic only when `AudioWorkletNode` does not exist | Last resort: Emscripten's SDL2 driver uses a deprecated `ScriptProcessorNode`. Opened on Play (`bespoke_enable_sdl_audio`), never at load |
| Tone POC | `?audioWorkletPoc=1` | Isolation demo only; not in the header dropdown |

Resolution order: `?audio=` (persisted to `localStorage` `bespokesynth.audio`) → stored preference → auto. A worklet or ring request on a page that is not cross-origin isolated resolves to the message-port player; the header shows *Audio: Worklet port (fallback)* with the reason in its tooltip. Play tries the engine, then the ring, then the port player, then SDL2, so a worklet that fails to load only costs a step. `window.__bespoke.getAudioBackendChoice()` returns `{ backend, requested, source, fallbackReason? }`.

Once SDL2 opens, an `EM_JS` accessor exposes its current context to the host without depending on Closure-renamed SDL internals. The host uses it for status and attempts to resume a suspended context on Play.

### Audio status (what the browser really says)

Neither SDL2 nor a connected `AudioWorkletNode` proves a device is playing: SDL2's driver reports success without a device, and an `AudioContext` runs with nothing behind it. `src/audio/audioStatus.ts` combines what is observable, and the header shows it (*Audio idle / on / suspended / No audio output*; the tooltip lists the details) plus a dismissible banner when sound cannot come out:

| Signal | Meaning |
| --- | --- |
| `AudioContext.state` | `suspended` after Play = blocked by autoplay policy; `interrupted` = system took the device; `closed` |
| Clock check | A `running` context whose `currentTime` advances under a quarter of real time for ~1 s is `stalled`: no device is pulling samples |
| `enumerateDevices()` | Zero `audiooutput` entries, trusted only where the browser lists outputs without permission (Chromium, detected by `AudioContext.prototype.setSinkId`). Other browsers report `null` (unknown), never "none" |
| `error` event / start failure | The context's own error, or the backend throwing while starting |

`window.__bespoke.getAudioStatus()` returns `{ level: 'idle'|'ok'|'warn'|'error', state, message, backend, contextState, clockAdvancing, outputDevices, sampleRate, latencyMs }`. Before Play there is no context, so the state is `idle`, not `running`.

Nothing opens an audio device at load, and any start path reaches the same backend chain: the header Play button calls it directly, and a transport started on the canvas (Space, the play button) with no output open makes C++ call `window.__bespoke_on_playback_requested`, once per play.

### One AudioContext

`SharedAudioContext` (`src/audio/sharedAudioContext.ts`) owns the page's only `AudioContext`. It is created on the first `acquire()`, which happens in the Play or microphone gesture; every backend (engine, ring, port) and `inputCapture` reuse it, and none of them closes it (`AudioController.dispose` does). There is no probe context at load any more (`deviceProbe.ts` is gone), so a page that never gets a gesture never creates one (asserted in `tests/e2e/perf.spec.ts`).

Before the context exists `bespoke_init` is given `ASSUMED_SAMPLE_RATE` (48000). When a backend starts it calls `bespoke_set_external_sample_rate(ctx.sampleRate)`; if that differs from what samples were decoded at, `syncSampleStoreRate()` resamples every resident buffer (`SampleStore::convertResidentTo`, Catmull-Rom, same id/hash/name, new generation) and republishes the graph. The SDL2 fallback still opens its own internal context, but only on Play.

Health: `window.__bespoke.getAudioHealth()` (includes `heapBytes`; with the engine also `audioHeapBytes`, `snapshotCount`, `mainThreadBlocks`), `window.__bespoke.getAudioRingStats()` (lookahead), and the `?debug=1` HUD. Offline bounce (Export WAV, `renderOfflineWav`) always renders with the UI module's engine on the main thread. Full design: [../wasm-audio.md](../wasm-audio.md#option-a--audioworklet-engine).

## Production headers (required for the worklet)

The worklet backend needs `SharedArrayBuffer`, which browsers only expose on cross-origin isolated pages. Serve **every** response (HTML, JS, `.wasm`, `.data`, `audio/*.worklet.js`) with:

```
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
Cross-Origin-Resource-Policy: same-origin
```

`COEP: require-corp` blocks cross-origin subresources that do not send CORP/CORS headers. Keep assets same-origin, or have the other origin send `Cross-Origin-Resource-Policy: cross-origin`. Without these headers the app still works on SDL2. Server snippets: [../DEPLOYMENT_GUIDE.md](../DEPLOYMENT_GUIDE.md#cross-origin-isolation-coopcoep). Pthreads stay off; these headers are only for SAB.

## Adding note-driven modules

Prefer a new `WasmModuleAdapter` with `WasmAudioRole::NoteSource`, `NoteProcessor` or `PulseSource` (or consume notes/pulses in `processAudio` via `WasmAudioProcessContext`). Do not special-case types inside `ModuleCanvas`. See [module-porting.md](module-porting.md).

Give every note you emit its beat (`noteAtBeat`, or `NoteWriter::atBeat` / `NoteWriter::at` in a processor) so the engine starts it on its own frame rather than at the block start; see [Graph events on their frame](../wasm-audio.md#timed-notes).
