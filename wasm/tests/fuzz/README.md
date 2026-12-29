# Patch-loading fuzz targets

Everything a user can hand the app as a file goes through the code these targets exercise:

| Target | Input | Entry points |
|---|---|---|
| `fuzz_patch_json` | WASM patch JSON, a desktop layout `.json`, or the clips of a MIDI import | `deserializePatchState`, `importDesktopLayout`, `ModuleCanvas::importNoteClips` |
| `fuzz_desktop_bsk` | desktop `.bsk` bytes (old/new format, 32/64-bit) | `importDesktopSavestate` |

An input that parses is carried through the rest of the load: applied to a `ModuleCanvas` (control clamping,
placeholders), drawn through a recording renderer (module UIs index name tables with loaded values, the piano roll draws loaded notes), played for
one audio block (DSP set-up), encoded for the AudioWorklet's engine, and saved again - the engine has to accept the
bytes, and the saved text has to load. A trap, an ASan/UBSan report or something the app wrote but cannot read back
is a finding.

A `.mid` file is read in TypeScript (`src/clips/midiReader.ts`) before its clips reach the C++. Its hostile inputs
are in `tests/unit/midiReader.test.ts`: every prefix of a file, every byte set to the values that hurt, 20,000
seeded mutations, and the largest files allowed that are the most work.

The targets are plain host builds of the app's own sources (no Emscripten): `wasm/src`, the adapters and modules,
and the few desktop DSP files the unit tests also use. Browser-only files are excluded in `CMakeLists.txt`.
They need the `libs/tuning-library` submodule (`git submodule update --init --recursive`).

## Run with libFuzzer (clang, as in CI)

```bash
cmake -S wasm/tests/fuzz -B wasm/build/fuzz -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build wasm/build/fuzz
```

```bash
mkdir -p wasm/build/fuzz-corpus/patch
wasm/build/fuzz/fuzz_patch_json -max_total_time=60 -max_len=65536 -close_fd_mask=1 \
  -dict=wasm/tests/fuzz/patch.dict wasm/build/fuzz-corpus/patch wasm/tests/fuzz/seeds/patch wasm/resource-pack/demos
```

`-close_fd_mask=1` silences the canvas's `printf` logging; sanitizer reports are on stderr. A crash is written to
`crash-*` (set `-artifact_prefix=`); replay it with `wasm/build/fuzz/fuzz_patch_json crash-...`.

## Run without libFuzzer (gcc, or clang without the runtime)

```bash
cmake -S wasm/tests/fuzz -B wasm/build/fuzz -G Ninja -DBESPOKE_FUZZ_LIBFUZZER=OFF
cmake --build wasm/build/fuzz
```

```bash
wasm/build/fuzz/fuzz_patch_json --mutate=5000 --seed=1 --dict=wasm/tests/fuzz/patch.dict \
  wasm/tests/fuzz/seeds/patch wasm/resource-pack/demos >/dev/null
```

The standalone driver replays every file and derives `--mutate` random edits of each. Same entry point and
sanitizers, no coverage guidance.

## Seeds

`seeds/patch` and `seeds/bsk` are written by `gen_seeds.py` (the output is committed). They include the values
that used to break loading: negative and enormous choice controls, `\u` escapes and control characters in
strings, malformed numbers, deep nesting, note clips with impossible notes, and 32-bit `.bsk` headers. CI also seeds from the golden and demo
patches. A finding worth keeping goes into `seeds/` (minimized: `-minimize_crash=1`) and gets a unit test in
`wasm/tests/test_patch_robustness.cpp`.
