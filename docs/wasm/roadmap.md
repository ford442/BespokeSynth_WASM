# WASM roadmap

GitHub issues hold the acceptance criteria; this page says what is next and what is settled.

## Open

| Issue | Priority | Work |
|-------|----------|------|
| [#185](https://github.com/ford442/BespokeSynth_WASM/issues/185) | P1 | One panel system: readable sliders, correct modulation marks, demos that open tidy |
| [#186](https://github.com/ford442/BespokeSynth_WASM/issues/186) | P1 | Renderer: frame time on a real integrated GPU ([how](gpu-testing.md#draw-calls)); draw calls, small text, start-up and WebGPU recovery are done |
| [#188](https://github.com/ford442/BespokeSynth_WASM/issues/188) | P2 | Songs: timeline, automation lanes, song position, metronome, MIDI clock in |
| [#189](https://github.com/ford442/BespokeSynth_WASM/issues/189) | P2 | Keeping work: project files, offline app, presets, prefabs, browser panel |

## Known gaps

- Loops recorded under the AudioWorklet engine are not in exports ([app-shell.md](app-shell.md#export)).
- The parameter outline does not edit text properties.
- The piano roll shows a note's bend, pressure and slide nowhere, though it keeps them through an edit.
- The piano roll's frame time is measured on a software renderer only, like the rest of the renderer (#186).

## Done

The audio graph and scheduling, patches and demos, stereo, the module catalog through wave 3, MIDI,
undo/redo, samples and recording, Scala tunings, both AudioWorklet hosts, the WebGPU and WebGL2
renderers, the engine foundation (#125-#127), the app shell (#171), pixel-exact rendering (#170),
live cables, knob panels and themes (#172), snapshots, and melodies: note clips (#174), MIDI
file import, recording and the piano roll (#187). The domain documents in this directory say how each works.

## Out of scope

Unless an issue says otherwise: pthreads, `EXPORT_ES6`, juce_dsp, VST, Python. The UI module stays
`-sENVIRONMENT=web`; the worklet engine is a separate `-sENVIRONMENT=worklet` link.

Before opening a milestone, confirm it keeps the WebGL2 fallback and does not silently broaden the
desktop/WASM compatibility contract.
