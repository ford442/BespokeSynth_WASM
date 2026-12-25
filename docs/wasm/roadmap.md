# WASM roadmap

GitHub issues hold the acceptance criteria; this page says what is next and what is settled.

## Open

| Issue | Priority | Work |
|-------|----------|------|
| [#170](https://github.com/ford442/BespokeSynth_WASM/issues/170) | P1 | Rendering: device-pixel-exact canvas, continuous antialiased cables, `fwidth` shaders, WebGPU scissor, async pipelines, optional P3/HDR |
| [#172](https://github.com/ford442/BespokeSynth_WASM/issues/172) | P1 | Living canvas: cables that show the signal, moving modulated controls, knob panels, curve editors, themes |
| [#173](https://github.com/ford442/BespokeSynth_WASM/issues/173) | P2 | Live play: snapshots, bar-synced morphing, macro knobs, performance view |
| [#174](https://github.com/ford442/BespokeSynth_WASM/issues/174) | P2 | Songs: note clips, piano roll, MIDI file import, arrangement timeline, automation lanes |

## Known gaps

- Loops recorded under the AudioWorklet engine are not in exports ([app-shell.md](app-shell.md#export)).
- The parameter outline does not edit step patterns or text properties.

## Done

The audio graph and scheduling, patches and demos, stereo, the module catalog through wave 3, MIDI,
undo/redo, samples and recording, Scala tunings, both AudioWorklet hosts, the WebGPU and WebGL2
renderers, the engine foundation (#125-#127) and the app shell (#171). The domain documents in this
directory say how each works.

## Out of scope

Unless an issue says otherwise: pthreads, `EXPORT_ES6`, juce_dsp, VST, Python. The UI module stays
`-sENVIRONMENT=web`; the worklet engine is a separate `-sENVIRONMENT=worklet` link.

Before opening a milestone, confirm it keeps the WebGL2 fallback and does not silently broaden the
desktop/WASM compatibility contract.
