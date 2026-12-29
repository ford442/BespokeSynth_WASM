# App shell: header, export and accessibility

The page around the canvas (`src/ui/`, `src/export/`).

## Header

One row at every width: Play/Stop, Rec, the patch name with its unsaved dot, the audio status,
undo/redo, **File** and **Settings** (`src/ui/header.ts`).

- **File**: New, Open, Save, Save as, Rename, Delete, Import sample, Import MIDI, Share, Demos, Takes,
  Performance view, Download patch file, Export audio.
- **Settings**: MIDI, microphone, auto-save, *Appearance*, and under *Advanced* the renderer, audio
  backend, GPU power, colour range (where the display has more than sRGB), debug mode and screenshot.

**Appearance** (`src/appearance.ts`, `src/ui/appearancePanel.ts`) applies at once and is stored:

- **Theme** (`?theme=dark|classic|contrast`): Dark, Classic Bespoke (the desktop app's greys and
  category colours) and High contrast (black and white, saturated accents, 2 px borders). A theme
  is a table of `ThemeColorId` slots (`wasm/src/Theme.cpp`) written into `UITheme`, which every
  panel draws from; `bespoke_set_theme_color` still overrides single slots on top. The Dark and High
  contrast category colours follow Okabe and Ito's palette: `test_panel_widgets` simulates
  protanopia, deuteranopia and tritanopia and requires every pair to stay 15 CIE76 units apart
  (the colours used before came as close as 10.5). Module titles are centred in their bar and
  drawn in black or white, whichever contrasts with the category colour. The signal-type colours of
  ports and cables are not part of a theme.
- **Cable activity**: Off / Subtle / Full; see [live-instrument.md](live-instrument.md#live-cables).

`src/ui/popups.ts` has the menu button (arrows, Home/End, Escape, focus return), the non-modal panel
and the modal `<dialog>`. Each keeps its keys from reaching canvas commands; a panel lets letter keys
through, so the QWERTY piano keeps playing while it is open.

The [performance view](live-instrument.md#performance-view) covers the header and the canvas while it is
open; `P` toggles it.

## Export

**File > Export audio** (`src/export/`): length in bars or seconds, a tail, 16/24-bit or 32-bit float
WAV, sample rate, normalize, and the master alone or with up to eight stems (a zip).

- A Worker (`exportWorker.ts`) runs its own instance of the DSP-only module, so the page stays
  responsive and Cancel is `terminate()`. The dialog copies in the graph
  (`bespoke_encode_offline_graph`), every resident sample and any looper's loop.
- The render is silent-input: the live `InputAudioBus` belongs to what is playing.
- The patch renders at the engine's rate, because samplers do not rate-convert, and `resample.ts`
  converts afterwards.
- **Tail**: after the length, note sources and sequencers keep running so held notes get their
  note-offs, but no new note or pulse goes out (`AudioGraphEngine::setTailMode`). It ends after 6 s of
  silence, trimmed to the last audible frame and never shorter than the length. A patch still
  sounding after 30 s (a drone, a looper) is faded out.
- **Normalize** puts the loudest peak of all tracks at -1 dBFS with one gain, so stems still sum.
- With the AudioWorklet engine a looper's recording lives in the worklet's memory, which the page
  cannot read, so such loops are silent in an export.

`window.__bespoke.renderOfflineWav` (`src/samples/offlineExport.ts`) is the synchronous bounce on the
main thread, kept for scripts and tests.

## Accessibility

- The canvas has a name, a tab stop and fallback text.
- `src/ui/paramOutline.ts` lists every module with a `range` or `select` per `ParamDescriptor`
  (`bespoke_get_outline_json`). It is out of sight until focus is inside it. Values are written with
  `setModuleControlValue`, so undo (Ctrl+Z works inside it) and saving behave as for a knob. It
  rebuilds only when the edit generation moves, and keeps focus across rebuilds. Text properties
  (comments, names, scripts) are not in it.
- Step patterns and notes are edited there as one kind of grid (`src/ui/patternGrid.ts`, opened by
  **Edit steps** or **Edit notes**): 16 columns a page, a row per lane or pitch. Arrows move, Enter
  or Space switches a step or a note, `N` and `P` go to the next and previous one, Page Up and Down
  turn the page. On a note, Shift+arrows change its length and velocity and Ctrl+arrows move it. A
  sequencer gets it by implementing `Module::stepRows()`; what a cell says and does is in
  `patternModel.ts`.
- The piano roll itself works from the keyboard and says what it did in the live region
  `#noteEditorStatus` (`src/app/noteEditor.ts`).
- Save status goes to a live region; audio problems are an alert banner. On a narrow or short
  screen the banner has its own row, so that it covers no canvas button.
- `prefers-reduced-motion` holds the shader time still (cable pulses, glows) and stops CSS
  animation. Meters and scopes still follow the sound.
- `tests/e2e/accessibility.spec.ts` runs axe over the page, menus, dialogs and the pattern grids.
