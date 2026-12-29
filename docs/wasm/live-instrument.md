# Live instrument: MIDI, keyboard, undo, tuning, touch, scripts

The browser port plays as an instrument, not only a patch editor. This page covers the input surfaces and the contracts behind them. Python/Pyodide, OSC, Ableton Link, VST, and multiplayer patches are out of scope; see [python.md](python.md).

## MIDI in, channel, and CC learn

- **Inputs:** header **MIDI** button → `requestMIDIAccess({ sysex: false })`. Every input routes through `routeMidiMessage` (`src/midi.ts`) to `_bespoke_midi_note_on/off` and `_bespoke_midi_cc`. Hot-plugged inputs attach automatically.
- **Timing:** with the AudioWorklet engine, notes carry a start time computed from the MIDI event's `timeStamp` (`NoteClock`, via `LiveInstrument.noteTime`), so they keep the spacing they were played with instead of snapping to the next 128-frame quantum. Other backends play notes at once. Details: [../wasm-audio.md](../wasm-audio.md#timed-notes).
- **Channel:** the MIDI popover's *Note channel* (`_bespoke_set_midi_note_channel`, `-1` = omni) filters note messages. It is saved as `midi.note_channel` in patch JSON. QWERTY notes follow the filter, so they are never dropped.
- **Learn:** Shift-click a control on the canvas. An orange outline and a banner show the armed control. The next CC on any channel binds that channel and CC to the control, using the control's UI range (slider-panel spec, else the fallback table in `ModuleCanvas.cpp`). Press Esc to cancel, or Delete/Backspace while armed to unmap. A CC that is already bound moves to the new control, and each control keeps one CC. Mapped modules show `CCnn name` badges.
- Learned maps are saved in patch JSON (`midi.cc[]`: channel, cc, module id, control, min, max), so they carry into share URLs. After a learn, spawning or deleting modules no longer re-seeds the default CC map.
- C ABI: `bespoke_midi_learn_arm(moduleId, control)`, `bespoke_midi_learn_arm_at(x, y)`, `bespoke_midi_learn_cancel`, `bespoke_get_midi_cc_map_json`, `bespoke_midi_cc_unbind`.

## Computer keyboard (QWERTY piano)

`src/app/qwertyPiano.ts` uses **physical key positions** (`KeyboardEvent.code`), so it works on any layout and with Shift held:

| Keys | Action |
|---|---|
| `Z S X D C V G B H N J M , L . ;` | C4 up to D#5 (bottom row + black keys) |
| `Q 2 W 3 E R 5 T 6 Y 7 U I 9 O 0` | C5 up to D#6 |
| `-` / `=` | octave down / up |
| `[` / `]` | default velocity −/+ 0.1 (starts at 0.8) |
| Shift + note | accent (velocity 1.0) |

The piano uses the same path as hardware MIDI (`bespoke_midi_note_on`, with a start time from the key event's `timeStamp`), so Scale quantization, Scala tunings and note timing apply. It pauses while the spawn-menu search is open (`bespoke_is_text_entry_active`), when a DOM text field has focus, and for Ctrl/Alt/Meta chords. `/` stays the spawn shortcut, and `P` opens the [performance view](#performance-view). You can turn it off in the MIDI popover.

## MPE and the on-screen keyboard

What the engine does with a note's own bend, pressure and slide is in [audio.md](audio.md#per-note-expression). The host side is `src/mpe/`.

- **MPE in** (`mpeInput.ts`, one decoder per input port). A controller announces its zone with an MPE Configuration Message (RPN 6 on channel 1 or 16), and the decoder follows it by default (*From controller*). The MIDI popover's **Input zones** can force lower, upper or both, or turn MPE off, for a controller that announces nothing. Each member channel's pitch bend, channel pressure and CC74 become the expression of the note on it. The master channel's bend (±2 semitones by default) and pressure apply to the whole zone.
- **Bend range** comes from the controller (RPN 0) and starts at the MPE default of ±48 semitones. The popover can fix it.
- **Channels.** MPE notes bypass the *Note channel* filter and reach the engine as channel 1 or 16, the zone's master. Controllers on a member channel never reach CC learn, since they belong to one finger. Those on the master channel do. Messages outside a zone take the ordinary path.
- **On-screen keyboard** (`touchKeys.ts`, `src/ui/touchKeyboard.ts`), opened from the MIDI popover. It takes fingers, pens and the mouse, one gesture per pointer. Pointer pressure is pressure, the height on the key is slide, and a sideways drag bends by the keys it crosses after a quarter-key dead zone. A pointer that cannot measure pressure plays at 0.5. It shares the QWERTY piano's octave and velocity.
- **MPE out** (`mpeOutput.ts`). With **MPE output** on, the selected port gets a lower zone of 15 member channels: the configuration message first, then one channel per note with its own bend (±48), pressure and CC74. The channel that has been silent longest is reused first. With it off, the port gets plain notes as before, without expression.
- **Settings** are kept in localStorage (`bespokesynth.mpe`), not in the patch: they describe the controller. `__bespoke.getMpeSettings()`, `setMpeSettings()` and `getMpeInputZones()` read and change them.

## MIDI out and clock

Pick an output in the MIDI popover. Two paths feed it, and they never overlap:

- **Performance notes** (QWERTY and keyboard-style script `noteOn`) are echoed as played by `LiveInstrument.echoPerformanceNote`.
- **Graph notes** (`stepsequencer`, `drumseq`, `script` with a cable, `arpeggiator`, `chorder`, ...) are the notes the audio engine plays. While an output is selected, `GraphNotePump` polls `bespoke_drain_graph_notes` every 8 ms and sends them with a Web MIDI timestamp that adds the audio still queued ahead of the speakers (worklet ring depth, or the device latency with the worklet engine), so the hardware sounds with the browser. With no output selected the engine records nothing. Stopping the transport sends note-offs for anything still sounding.

Dedup rules: the engine never reports performance notes, so a raw key and its graph note cannot both go out, with one exception handled in `PerformanceEcho` (`src/app/performanceEcho.ts`): when a `chorder`/`arpeggiator`/... has no Note cable it listens to the performance, and `bespoke_performance_notes_processed()` is 1. The raw key is then held back and the processor's output (reported by the engine) is what the port hears. A note-on already sent raw is always paired with its note-off, even if a processor is added while the key is down. `bespoke_script_note` returns 2 for the keyboard-style path (the host echoes) and 1 for notes queued on the script's own cables (the engine reports them).

With `?midiClock=1`, `MidiClock` also sends Start/Stop on transport changes and 24 PPQ `0xF8` clock ticks. Ticks are scheduled up to 100 ms ahead with Web MIDI timestamps. Every sent message goes to a 64-entry log (`__bespoke.getMidiOutLog()`).

## Undo / redo

`UndoStack.h` + `ModuleCanvas` record **structured commands**, not JSON snapshots:

| Command | Recorded when |
|---|---|
| `AddModule` | spawn menu, API `createModule` |
| `RemoveModule` | Delete key, API; stores the module plus its cables and CC bindings |
| `Connect` / `Disconnect` | cable drag, right-click cable delete, API |
| `SetControl` | end of a control drag (one step per gesture), API `setControlValue` (coalesced within 400 ms) |
| `MoveModule` | end of a title-bar drag (mouse or touch) |
| `SetModulation` | end of an Alt-drag on a modulated control, a polarity change, API `setModulationDepth` (coalesced like `SetControl`) |
| `SetClip` | a note clip replaced (`setModuleNoteClip`, the `clip` property) |
| `SetPins` | pinning, unpinning, moving or widening a control of the performance view |
| `Group` | a snapshot recall, one gesture that changed several controls, or a multi-cable disconnect |

- Ctrl/Cmd+Z undoes. Ctrl/Cmd+Shift+Z or Ctrl+Y redoes. The header **↶ ↷** buttons do the same. History holds 50 steps, and a new edit clears the redo branch.
- **Not recorded:** MIDI CC, script automation (`bespoke_script_set_control`), transport play/stop, patch load, render-test scenes. A patch load clears the history.
- Undo restores the **same module id**, so cables, CC maps, and script references stay valid.
- **Real-time safety:** undo mutates the canvas and republishes an `AudioGraphSnapshot`. The canvas `SnapshotListener` calls `AudioGraphEngine::prepareRuntimeStates` on the UI thread. That call creates state for new nodes and resets, in place, the state of nodes that left the graph, so `processBlock` never grows an arena. The unit test runs 20 undo/redo steps with `BESPOKE_WASM_RT_ASSERT` trapping any `new` inside the audio block. This depends on the graph running on the main thread (no pthreads in the build).

## Scala tunings (.scl / .kbm)

- Drop a `.scl` or `.kbm` file on the canvas (the same drop target as samples), use the **Sample** button's file picker, or call `__bespoke.loadTuning('scl', text, name)`.
- `libs/tuning-library` (git submodule, same as desktop) parses the file. `wasm/include/BespokeWasm/Tunings.h` is now a compatibility wrapper around it.
- `TuningTable.cpp` is the only translation unit built with `-fwasm-exceptions`, so a malformed file is rejected with an error string instead of aborting the module. Both targets link with `-fwasm-exceptions`.
- The Scale module stores the raw text in patch extras (`scl`, `sclName`, `kbm`, `kbmName`) and parses it on the UI thread. The published snapshot carries a 128-entry MIDI-note → Hz table (`GraphMusicScale::noteFrequency`). Oscillator and sampler voices read it through `WasmAudioProcessContext::noteFrequencies`.
- While a Scala tuning is active, 12-TET mode quantization is bypassed: the `.kbm` defines which keys play which degrees. Clearing the text restores 12-TET.

## Touch and pen

The canvas uses Pointer Events (`src/app/inputBridge.ts`) with `touch-action: none`:

- One finger or pen: the same gesture as the left mouse button (drag modules, knobs, cables; pan on empty canvas).
- Two fingers: pinch-zoom around the midpoint and pan (`bespoke_canvas_zoom`, `bespoke_canvas_pan`). The first finger's gesture is cancelled, not committed as a click.
- Long-press (500 ms, under 10 px of movement) on empty canvas opens the spawn menu (`bespoke_long_press`).
- C ABI: `bespoke_pointer_down/move/up/cancel(pointerId, …)`. The first pointer down owns the gesture until it lifts. `bespoke_mouse_*` remain as the fallback for browsers without Pointer Events.

## Script module (`?script=1`)

JavaScript livecoding in a sandboxed worker. It is off unless the URL has `?script=1`. Without the flag, the `script` type is hidden from the spawn menu, though patches that contain it still load.

- **Module:** `script` (`ScriptModuleAdapter`) has no DSP. It is a `NoteSource` with one Note output, and its source text lives in `extras.script`. Notes reach the audio side through the lock-free `ScriptNoteQueue`. An uncabled script module plays like a MIDI keyboard instead.
- **Panel:** the header **Script** button opens an editor and log. Code runs only on **Run** (or Ctrl/Cmd+Enter). Scripts restored from a patch or share URL are shown but never auto-run.
- **API** (a frozen `bespoke` object):

| Call | Notes |
|---|---|
| `onBeat(fn)` | `fn(beat)` on each beat while playing; `beat % 4 === 0` is beat 1 of a bar (max 16 handlers) |
| `schedule(beatsFromNow, fn)` | one-shot, transport-relative (max 256 pending) |
| `setControl(id, name, value)` | applied on the UI thread; not recorded for undo; from an `onBeat`/`schedule` callback that ran early (see below), held until its beat |
| `getControl(id, name)` | returns a Promise |
| `noteOn(pitch, velocity?, durationMs?)`, `noteOff(pitch)` | also echoed to MIDI out (unless a Note processor owns the performance) |
| `findModule(type)`, `modules()`, `transport`, `scriptModuleId` | read-only views |
| `setTimeout(fn, ms)`, `clearTimeout(h)` | 5 ms – 60 s, max 64 pending |
| `log(...args)` | 500 chars per line |

- **Security** (follows [python.md](python.md#security-review)):
  - The worker is built from a Blob URL.
  - Before user code runs, `fetch`, XHR, WebSocket, WebTransport, EventSource, `importScripts`, IndexedDB, Cache, nested workers, BroadcastChannel/MessageChannel, `navigator`, `WebAssembly`, raw timers, and `postMessage` are overwritten on every object in the global prototype chain.
  - Source containing `import` is refused, both in the host and in the worker, because `import()` needs no global.
  - The worker never sees the WASM heap, Emscripten FS, or DOM.
  - The host whitelists message types, requires finite numbers, `[A-Za-z0-9_]` control names, and pitches 0–127, and drops floods (more than 400 messages per 250 ms).
  - A worker that misses its ping for 2 s is terminated and recreated, twice at most, then marked `killed`.
- Nothing from a script runs in the audio callback: controls go to the canvas (UI thread), and notes go through fixed-size queues.
- **Timing with the AudioWorklet engine:** the worker gets its own SharedArrayBuffer channel to the engine. It reads beat and tempo from the engine's clock every 5 ms, runs `onBeat`/`schedule` callbacks up to 30 ms early, and writes their notes straight into the engine stamped with the beat's frame. Notes therefore start on the beat and keep coming while the main thread is busy. Notes from `setTimeout` play at once. Without the engine, the host relays 20 ms ticks and notes as before. Details: [../wasm-audio.md](../wasm-audio.md#script-workers-write-to-the-engine).

## Module help

Spawn-menu descriptions and control tooltips come from the desktop `resource/tooltips_{eng,deu,esp,ru,tr}.txt`, baked at pack time by `scripts/bake_module_help.py` into `/resource/help/module_help.json` (about 57 KB). The bake keys the table by WASM type ids and the `kParams` control names it scans from `wasm/src/adapters`. Desktop names match ignoring case and punctuation, or through desktop wildcards (`gain *`). `scripts/module_help_wasm.txt` is the English supplement, in the same file format. It covers modules that are new or behave differently here, and its `@wasmtype=desktoptype` lines borrow a desktop entry (`@filter=biquad`). Supplement lines win over desktop ones.

- **Coverage gate.** `bake_module_help.py --check` (run by `prepare_wasm_resource_pack.sh` and CI) fails unless every wave-4 module has a description and every control a tooltip, and at least 80% of the other modules' controls do. `--report` lists the gaps. Today both are at 100%.
- **Locale.** `bespoke_set_help_locale(navigator.language)` keeps the language subtag (`de-DE` → `de`). A lookup tries that locale, then English. The UI font covers Latin-1, Turkish and basic Cyrillic. A translated string with any other character is dropped at bake time, so English shows instead of gaps.
- **Spawn menu.** A two-line description of the selected row sits under the list. Hovering a row selects it.
- **Hover.** After about 20 frames resting on a control (`Module::controlNameAt`), a tooltip box draws near the pointer. Over a title bar it shows the module description. A click dismisses it until the pointer moves. `bespoke_get_hover_help()` returns the current text (e2e). Custom-drawn modules map their text lines to controls with `Module::textLineControlAt`. Hover reaches 91% of the wave-1/2 controls and all of wave 4 (`test_module_help_canvas`).

## Snapshots

The `snapshots` module stores control values in 16 slots. How recalls and morphs run is in [audio.md](audio.md#snapshots-and-morphs); `ModuleCanvasScenes.cpp` holds the edits.

- **Click** an empty slot to capture, a filled one to recall. **Store**, then a slot, overwrites. Right-click a slot to recall, overwrite, rename, recolour, copy, paste or clear it. Each is one undo step.
- **Capture only selected** (right-click, with modules selected) limits what the module captures; **Capture all modules** lifts that.
- **From a sequencer:** cable a pulse to **Next** to step through the filled slots, or notes to **Recall** (`basenote` is slot 1). With no Note cable, `midi` lets keys or pads do the same.
- Slots are saved with the module (`extras.scenes`) and follow their modules through load, paste and duplicate.

The `macro` module has eight knobs. Each output drives any number of controls through ordinary modulation cables, so every target has its own depth (Alt-drag), polarity and curve (right-click). The knobs can be CC-learned, modulated and captured in slots.

## Note clips

The `noteclip` panel shows the whole clip, with the part that plays lit and a playhead over it. How it plays is in [audio.md](audio.md#note-clips).

- **Drag** across the notes to choose the part that plays or loops (`start` and `length`), on beat lines, or bar lines in a long clip. **Click** to play the whole clip again. Each is one undo step.
- **Play** waits for the next launch point; the line under the notes says so.
- Notes at the input pass through, so a keyboard and the clip can share a synth. With nothing cabled to it, the input hears the performance, like any note effect.
- `ModuleCanvas::setModuleNoteClip` is the edit: one undo step, and it does not interrupt what plays. The clip follows its module through save, copy, paste and duplicate.

- **Quantize** pulls the notes to its grid by any amount while they play. The clip keeps its own timing, so turning it back gives the performance back.

Notes come from the [piano roll](#piano-roll), from recording, from MIDI files, from patches and from `__bespoke.setNoteClip(id, text)` in the console, in the [saved form](patches-and-sessions.md#note-clips).

### Piano roll

**Edit notes** on the `noteclip` panel, or Enter with the module selected, docks the editor over the lower part of the canvas. On a canvas lower than 420 px, such as a phone in landscape, it takes all of it. The canvas above stays usable.

| With the pointer | |
|---|---|
| **Draw** (default) | Click or drag on an empty place adds a note as long as the drag, or as the last note. Drag a note to move it, its right edge to resize it. A click on a note selects it and plays it |
| **Select** | Drag a box around notes. Shift adds to the selection in both tools |
| Velocity lane | Drag across the bars to paint; a bar of a selected note changes the whole selection together |
| Ruler | Drag the end marker to set how long the clip is |
| Keys on the left | Play a pitch without writing it |
| Wheel, trackpad | Scroll; Shift for sideways. Ctrl or pinch zooms time, Ctrl+Shift the row height |
| Two fingers | Scroll, and zoom along the axis they are spread on |
| Right click, long press | The Edit menu: delete, cut, copy, duplicate, move into scale, select all |

| Key | |
|---|---|
| Arrows | Move the cursor, or the selected notes. Shift+Up/Down moves them an octave |
| Enter | Select the note at the cursor, or write one there |
| Ctrl+Left/Right | To the previous or next note, which is read out |
| Shift+Left/Right | Shorter, longer |
| Ctrl+Up/Down | Velocity |
| Home, End, Page Up/Down | Start and end of the clip, an octave up and down |
| Ctrl+A, C, X, V, D, Delete | Select all, copy, cut, paste, duplicate, delete |
| Shift+F10 | The Edit menu |
| Escape | Closes the menu, then clears the selection, then closes the roll |

- **Snap** goes from 1/4 to 1/32 with triplets, and off. **Scale** lights the rows of the patch's `scale` module; **View** has *Snap to scale* and *Other clips* (their notes in grey, behind).
- A drag shows its result and writes it once, on release: one undo step. Arrows held down are one step too.
- **Hearing a note**: while the transport plays, a clicked note goes through the clip's own cables, so it sounds as it will in the song. It is never recorded. While the transport is stopped, or with the clip not cabled to anything, the engine makes no sound and the app plays a plain tone in the patch's tuning (`src/app/notePreview.ts`).
- The clipboard holds the notes as text (the saved form), so they can be pasted in another tab.
- Only the notes in view are drawn. `draw-budget.spec.ts` holds a scrolling 5,000-note clip to the same draw calls and uploads as the largest demo.
- Code: `PianoRoll` holds the view, the selection and the edits, and knows no canvas (`PianoRoll.cpp`, `PianoRollInput.cpp`, `PianoRollRender.cpp`). Drawing and hit tests share `BeatAxis` (`BeatGrid.h`) and the roll's layout. `ModuleCanvasPianoRoll.cpp` docks it and gives it the clip, the scale and the ghosts; its edits go through `setModuleNoteClip`. `__bespoke.openNoteEditor(id)` and `getNoteEditor()` are the script side.
- Tests: `test_piano_roll.cpp`, `piano-roll.spec.ts`. Reading and editing notes with a screen reader is in [app-shell.md](app-shell.md#accessibility).

### Recording into a clip

Switch **Record** on, then **Play** the transport, and play: MIDI in, the computer keyboard and the on-screen keyboard go into the clip when nothing is cabled to it, a cable's notes when something is. The playhead is red while it records.

- **Overdub** adds each time round. **Replace** takes out the old notes as it passes them, the first time round.
- The module's own **Play** has to be on: a note lands where the clip is. An empty clip is four bars that loop; with **Loop** off it grows with what you play.
- **Stop** ends the take and switches Record off. A take is one undo step.
- Notes keep the timing they were played with. Use **Quantize** afterwards.

What happens to held notes, and how the notes reach the clip, is in [audio.md](audio.md#recording).

### MIDI file import

Drop a `.mid` file on the canvas, or use **File > Import MIDI…**. Every track with notes becomes a `noteclip` named after it, laid out where the file was dropped (or in the middle of the view), as one undo step.

- **Files**: types 0 and 1. A track with several channels, as in every type 0 file, gives a clip per channel. An MPE recording stays one clip: its channels are voices, not instruments. Each of its notes keeps the bend and slide it was struck with and its peak pressure; on ordinary channels the pitch wheel and controllers are not read.
- **Length**: every clip of a file gets the same length, the whole bars (in the file's time signature) that hold all of it, so the clips loop together.
- **Tempo**: when the file's differs from the patch's, a dialog asks which to use; closing it imports nothing. Clips are in beats, so later tempo changes in the file have no effect. The tempo is part of the undo step.
- **Limits**: 32 clips, 16,384 notes a clip, 65,536 notes and 8 MB a file. What did not fit is counted in the message after the import, and so is a file that was cut off: what could be read is imported.
- `src/clips/midiReader.ts` reads the bytes and never throws; `src/clips/midiImport.ts` asks, imports and reports; `ModuleCanvas::importNoteClips` (`ModuleCanvasClips.cpp`) makes the modules. `__bespoke.importMidi(bytes, name)` runs the same import.
- Tests: `midiReader.test.ts` (round trip through the take's MIDI writer, a set of odd files, seeded mutations), `test_clip_import.cpp`, `midi-import.spec.ts`.

## Performance view

`P`, or **File > Performance view**, opens a full page with the snapshot slots, the pinned controls, every macro module's knobs, Play/Stop, the position and an output meter (`src/ui/performanceView.ts`). `P`, Escape or **Close** leaves it.

- **Pin** a control from its context menu on the canvas (**Pin to performance**), or with **Arrange** on the page, which also moves pins (drag, or the arrows), widens and unpins them, and edits the slots: everything there works from the keyboard. Pins are part of the patch (`performance.pins`).
- **Controls** move relative to where they are touched, one finger each. A choice also steps on a tap. Arrow, Page, Home and End keys work too.
- **Slots** act on press. **Store**, then a slot, captures. The slot in force is lit, one waiting for its bar blinks, and a bar shows how far its morph is.
- **Locked canvas.** While the page is open the canvas ignores the pointer, the wheel and every key but Space (`bespoke_set_canvas_locked`), and the rest of the app is `inert`. The QWERTY piano and MIDI keep playing.
- **Wake lock.** The screen stays on while the transport plays on this page (`src/app/wakeLock.ts`), where the browser has the Screen Wake Lock API.

## Demo gallery

The header **Demos** button (`src/ui/demoGallery.ts`) lists `/resource/demos/index.json`. A click loads that demo (`bespoke_read_resource_text` + `bespoke_load_state_json`). **Share** copies a link that opens it, using the same `#p=` fragment as Share patch (`patchShare.ts`). `scripts/gen_demos.py` writes the demos deterministically. It lays them out from the panel sizes in `wasm/tests/golden/panels.json`, and `test_demo_layouts` fails on an overlap, a stale size or a demo that does not fit a 390 px view; after a panel changes size, run `BESPOKE_UPDATE_GOLDEN=1 npm run test:unit`, relink, and run the script again. They reference the bundled kit and tonal pad by content hash, so they need no download. Each demo is a golden test (`test_golden_demos`): 3 s offline render at 44.1 kHz; the FNV-1a hash of the 16-bit render must match, and the RMS loudness must be within 0.5 dB of `wasm/tests/golden/demos.json`. Re-record after an intended change with `BESPOKE_UPDATE_GOLDEN=1 npm run test:unit`, then relink the test so it embeds the new file.

## Desktop savestate import

**Load** accepts a desktop `.bsk` (`src/patchState.ts` → `bespoke_import_desktop_savestate`, `wasm/src/DesktopSavestate.cpp`). It reads only the JSON layout: old files start with it, new ones put `"bskfile"`, the revision and a PNG first, and 32-bit saves use uint32 string lengths. Module state after the layout is not read, so supported modules start from WASM defaults. A few layout keys are aliased onto controls (`voicelimit` → `voices`, the desktop oscillator `osc`/`vol`, note-sequencer `gridsteps`/`gridrows`, and a few on the wave-5 modules).

- **Types** map through `kTypeMap` (`drumsequencer` → `drumseq`, `biquad` → `filter`, `freeverb` → `reverb`, `fftvocoder` → `vocoder`, `oscillator` → `singleoscillator`, `multiband` → `multibandcompressor`, `spectrum` → `spectraldisplay`, and same-named types). Desktop `lfo` and `script` only share a name, so they load as placeholders typed `desktop:lfo` / `desktop:script`.
- **Snapshots and macros.** A `macroslider` becomes a `macro` whose first knob drives its `mappings` over their full range. A `snapshots` module arrives with empty slots. The desktop keeps slots, and the start and end of a mapping, in the binary state that is not read.
- **Placeholders** keep the desktop name as their title (`extras.label`), their position, and every cable. A save writes them back, and reloading keeps them.
- **Cables.** `target` is output 0, `target2` output 1, and so on. Each name in the comma list lands on the first compatible input. `module~control` targets the first Mod input. A target with no such module or no compatible input is dropped and counted in the log line.
- Tests: `test_desktop_import_*`, which use synthesized old, new and 32-bit files plus the bundled `example__sequencing_sequencers.bsk` (embedded in the test binary). That example's nine modules are all supported (its two comments keep their text), and it plays.

## Canvas editing

`ModuleCanvasEdit.cpp`, `ModuleCanvasInput.cpp`; tests in `wasm/tests/test_canvas_editor.cpp`.

- **Z-order**: modules draw bottom to top (`zOrder()`), hit tests walk top first, and clicking a module raises it. The order is the patch's module order, so it survives save and load.
- **Selection**: click a title bar, Shift-click a title bar to toggle, Shift-drag on empty canvas for a marquee (Shift-click on a module body still arms MIDI learn). Dragging a selected title bar moves the group. Delete / Backspace (or the context menu, which is how touch deletes) removes the selection. Ctrl/Cmd+A selects all, Escape clears. Plain drag on empty canvas pans.
- **Clipboard**: copy, cut and paste carry the selection as patch JSON (`copySelectionJson`, `pasteJson`), through the browser's clipboard events (`src/app/canvasEditing.ts`), so they work across tabs. Paste lands under the pointer, with fresh ids and the cables between the pasted modules; Ctrl/Cmd+D duplicates.
- **Context menu** (right-click or long-press on a module): Rename (F2), Edit text (comments), Duplicate, Bypass / Enable, Minimize / Expand, Arm stem / Disarm stem (modules with an audio output; see [samples.md#recording](samples.md#recording)), Help, Delete. Renames are saved as the module's `"title"`.
- **Comments**: the `comment` type is a text note with no ports or audio.
- **View**: a demo, saved patch, file, share link or `?patch=` layout is fitted to the view as it opens, never past 100% (`bespoke_fit_on_open`). Shift+1 or the Fit button frames everything (or the selection), Shift+0 resets to 100%, Ctrl/Cmd+F finds a module by name or type. The wheel zooms around the pointer; a trackpad's two-finger scroll pans and pinch zooms (`WheelClassifier`). Over the spawn menu the wheel scrolls its rows.
- **Cables**: right-click on a cable deletes it, hit-testing the curve as drawn (`CableCurve`); drag from a connected input port to lift its newest cable and drop it elsewhere.
- **Modulation** (see [audio.md](audio.md#per-parameter-modulation)): drop a cable from a Modulation or Audio output on a control (its text or slider) to modulate that control. The control is outlined while the cable is over it. A modulated control shows the range its cables sweep as a magenta bar, with a white tick at the knob value. Alt-drag on it sets the depth of its newest cable (the full control width is a depth of 1); the value is shown while dragging. Right-click on it offers **Mod: make unipolar / bipolar** and **Mod: remove** for all of its cables. The cable ends at the control's left edge.
- **Text entry**: while a canvas text field is open (search, rename, comment), the host sends typed characters with `bespoke_text_input` instead of key codes, so the keyboard layout applies, and the QWERTY piano stays off.
- **Undo**: every one of these is undoable, and a group edit (move, delete, paste, cable re-drag) is one step.

## Tests

- C++ (`npm run test:unit`): `test_scala_tuning`, `test_undo_redo` (20 steps + RT allocation guard), `test_midi_learn_and_channel`, `test_script_note_queue`, `test_timed_notes` (±1-sample onsets).
- TS (`npm run test:unit:js`): `qwertyPiano.test.ts`, `scriptSandbox.test.ts` (including the direct channel), `noteClock.test.ts`, `demoGallery.test.ts` (index, `.bsk` detection).
- C++ (#173): `test_snapshots.cpp`; TS: `performance.test.ts`; Playwright: `performance.spec.ts`.
- C++ (#127): `test_module_help_*`, `test_desktop_import_*`, `test_golden_demos`.
- MPE (#159): `mpeInput.test.ts`, `mpeOutput.test.ts`, `touchKeys.test.ts`, `mpeGesture.test.ts`, C++ `test_expression.cpp`, and `tests/e2e/mpe.spec.ts` (a mocked controller bends one note of a held chord, pen pressure opens a filter, MPE output to a loopback port).
- Playwright (`tests/e2e/audio-engine-timing.spec.ts`): Script notes during a 2 s main-thread stall; QWERTY notes carry start frames.
- Playwright (`tests/e2e/live-instrument.spec.ts`): learn → reload (opened with `?recover=0`, see [patches-and-sessions.md](patches-and-sessions.md)); QWERTY pitch under Scale quantization; MIDI out to a stubbed loopback port; 20 undos while playing; `.scl` drop; touch drag/pinch/long-press through CDP (Chromium); script beat-1 control and blocked `fetch`; hung-script restart.

## Live cables

While the transport plays, a cable draws what its source puts out, from the engine's [signal taps](audio.md#signal-taps) (`ModuleCanvasLive.cpp`).

| Cable | Shows |
| --- | --- |
| Audio | Its waveform along the curve, newest at the source end, held still on a rising zero crossing. Width and brightness follow the level; a quiet signal is drawn taller than it is, so its shape can still be read. |
| Modulation | A dot at the current value: the source end is the bottom of the output's range, the far end the top. |
| Note, Pulse | A dot per note-on travelling the cable for `kPulseSeconds`, coloured by pitch class (a pulse in the cable's colour) and sized by velocity. |
| Any, silent | Thin, grey and dim: peak under -80 dB, or a source the engine does not run. A patch that makes no sound shows where it stops. |

- **Hover** a cable for a scope of its tap: the min / max band with peak and RMS in dB, the value of a modulation cable, or the last note.
- **A modulated control** shows three things: its set value, the range its cables sweep in the cable's colour, and its live value. On a slider row those are the slider, a bar under it and a mark on it; on a knob, the pointer, a ring around it and a dot on the ring (`Module::controlKnob`). The live value is computed from the taps with the engine's own mapping (`modulateParamValue`).
- **On their modules**: the LFO's dot rides its wave, the step and note sequencers mark the step that sounds, and a generated panel with a cycle (the envelope's four stages) moves a mark along a hairline under its title (`Module::livePhase`).
- **Cable activity** (Settings > Appearance, `?cables=off|subtle|full`): Off draws plain cables; Subtle leaves out the waveform; Full is the default. `prefers-reduced-motion` shows Off whatever is stored.
- **Stopped** means plain cables and no frames: nothing is watched, `hasLiveContent()` is false, and fed taps are ignored. More than 64 watched outputs on screen leaves the rest plain.
- The waveform is the cable's own strip with its centre line moved (`Cable::wave`, `WidgetPainter::drawCables`), so live cables are still one glow and one core batch on both backends, and hit testing keeps using the plain `CableCurve`.
