# Patches, sessions and recovery

How a patch gets into the app, how the app keeps track of which patch the user is working on, and what protects that work. C++ side: `WasmJson.h`, `WasmPatchState.cpp`, `ModuleCanvas::applyStateSnapshot`. TypeScript side: `src/patch/`, `src/patchStorage.ts`, `src/samples/`.

## Loading (C++)

Every load path - patch JSON, Share link, demo, bundled layout, desktop `.bsk` / layout import - ends in `ModuleCanvas::applyStateSnapshot`. The WASM build has no C++ exceptions (only `TuningTable.cpp` is built with `-fwasm-exceptions`), so a `try/catch` around `std::stod` protects nothing: a throw escapes as an uncaught `WebAssembly.Exception`. Rules that follow:

- `WasmJson.h` validates the number grammar itself and converts with `strtod`: `-`, `1.`, `1e` and the like are `Invalid number`, and `1e999` (overflow to infinity) is `Number out of range`. Both are parse errors, never thrown. Nesting depth and node count are bounded, so a hostile file fails instead of recursing without bound.
- The writer never emits `inf`/`nan` (a non-finite value is replaced by a finite fallback; floats saturate at ±FLT_MAX) and escapes every control character, so a saved patch always parses.
- A loaded control value is clamped against its `ParamDescriptor` (`sanitizeParamValue`, `choiceIndex` in `WasmParams.h`): out-of-range, non-finite and fractional choice indexes cannot reach a module UI or DSP, which index name tables with them.
- Undo/redo covers string properties (Script code, sample assignments) and note clips as well as numeric controls (`UndoStack.h`, `ModuleCanvasUndo.cpp`).
- Desktop `.bsk` detection handles the 32-bit header; `test_desktop_import_*` covers old, new and 32-bit files end to end.

`wasm/tests/test_patch_robustness.cpp` holds the targeted cases (malformed numbers, depth, clamping, round trips). `wasm/tests/fuzz/` holds the mutation targets: see its [README](../../wasm/tests/fuzz/README.md). CI's `fuzz` job builds them with clang + libFuzzer + ASan/UBSan and runs each for 120 s; seeds are the demos, the bundled `.bsk` files and `seeds/`. Crashing inputs are uploaded as the `fuzz-findings` artifact.

A vendored JSON library (yyjson) was considered and not adopted: the reader is hardened and fuzzed instead. If it is revisited, `WasmJson.h` is the only interface the rest of the app uses.

### Note clips

A `noteclip` module saves its notes as one string, `extras.clip`: `{"length":16,"notes":[[start,length,pitch,velocity],...]}` in beats, with bend, pressure and slide after the velocity of a note that has expression. Numbers are written with as many digits as they need to read back exactly, so a saved clip renders bit for bit. The field is additive: the schema version stays 5, and an older build keeps the module as a placeholder with its clip.

`noteClipFromText` reads it. Text that is no clip leaves the module as it is; a note that makes no sense is dropped, and the rest is clamped and limited (`normalizeNoteClip`, [audio.md](audio.md#note-clips)). `ModuleCanvas::setModuleStringProperty(id, "clip", ...)` is the same path with undo. The fuzz seeds and dictionary cover it (`seeds/patch/note-clips.json`), and the target also checks that the worklet engine accepts what the app sends it.

## The session (TypeScript)

`src/patch/patchSession.ts` holds two things:

- **`PatchSession`**: the identity of the patch being edited: `id` (the stored copy, or `null`), `name`, `origin` (`new`, `browser`, `file`, `desktop`, `demo`, `share`, `bundled`, `recovery`, `api`), and three JSON strings:
  - `baseline`: the module's own serialization right after the load (not the loaded text, which the module normalizes and clamps). `null` means "always dirty".
  - `exported`: what was last downloaded.
  - `current`: the latest state seen by `observe`.
  - `dirty = current !== baseline`; `unsaved = dirty && current !== exported`. The leave guard and the header dot use `unsaved`.
- **`PatchSessionController`**: the single load funnel. Every way of replacing the patch (`loadStored`, `loadDemo`, `loadFile`, `loadShared`, `loadBundled`, `loadJson`, `newPatch`, `restoreRecovery`, and the public API's `adoptLoaded`) goes through it, resets the session, and asks `confirmReplace` first when there is unsaved work. A `loadSeq` guard drops a load that was overtaken by a newer one. Opening a patch fits it to the view (`PatchHost.fitView`) before the session takes its clean copy, since the view is saved in the patch; a new patch, recovery and `adoptLoaded` keep the view.

Saving always goes through the session:

- **Save** writes to `session.id`; with no id it creates a stored patch named after the session.
- **Save as** always creates a new stored patch and continues as that copy.
- **Auto-save** writes to `session.id`, or creates one for an unsaved session. It never touches another patch. A failure (quota, storage disabled) is reported once, not every tick.

`src/patchStorage.ts` resolves its promises on transaction **commit** (`oncomplete`), not request `onsuccess`: quota errors abort the transaction after the request has already succeeded. It asks for `navigator.storage.persist()` (memoized) so the browser does not evict saved patches. Database version 2 added the `recovery` store (key `current`); the `patches` store keeps `keyPath: 'id'`.

## Recovery

An always-on snapshot of the current state is written to the `recovery` store on a 1.5 s tick (and on `visibilitychange`/`pagehide` via `flush`). At startup it is restored, unless:

- a Share link (`#p=`) or `?patch=` is present (a link the user opened wins),
- `?renderTest` is set,
- `?recover=0` (also `false`, `off`) disables both writing and restoring. Use it for tests that reload and expect a fresh patch.

A snapshot is restored only if the session was `dirty` or attached to a stored patch; a pristine default is not "work". While the starting patch is being chosen, the tick and recovery writes are paused (`pauseBackground`/`resumeBackground`) so the old snapshot is not overwritten before it is read.

`window.__bespoke.flushRecovery()` writes it synchronously, `discardRecovery()` deletes it, `getPatchSession()` returns the session state plus `recoverySavedAt`.

## Leaving the page

`shouldBlockUnload()` is true when `unsaved`. It drives the native `beforeunload` prompt and `confirmLeave(reason)`, which the renderer switch, audio backend switch and Ctrl+Shift+R call before they reload. A "yes" suppresses the native prompt for 5 s. Shutdown is on `pagehide` (not `beforeunload`, which fires even when the user cancels); a page entering the back/forward cache (`persisted`) is kept alive.

## Share links

`parsePatchFragment` (`src/samples/patchShare.ts`) never throws; it returns `none`, `ok` or `invalid` with a reason shown to the user. The fragment is base64url + deflate (or plain JSON when the first byte is `{`). Limits: fragment 3 MiB, inflated size 5 MB (inflation is streamed and stops at the cap, so a zip bomb costs bounded memory), strict UTF-8, format `bespokesynth-wasm-state` or absent. After a load (or a failure) the fragment is cleared from the address bar so a reload does not load it again. Samples the recipient does not have are listed in the toast (`missingSamplesNotice`).

## Samples

Hashes are 64-char lowercase SHA-256 (`SAMPLE_HASH_PATTERN`); anything else in a patch is ignored. OPFS blobs are checked against the stored size. `importAudioFileDetailed` loads the file into the sampler **first** and persists best-effort: a full disk or disabled OPFS still leaves the user with a working sample for this session and a message saying it will not survive a reload. Undecodable bytes are never persisted.

## Audio and microphone

- `AudioController.play()` calls `resumeContext()` synchronously inside every Play gesture (and again once the backend is up), since a context created or suspended after an `await` can no longer be resumed.
- A worklet `processorerror` is surfaced in the status chip (`AudioStatusInput.processorError`, verdict `failed`) and the dead backend is disposed so the next Play rebuilds it.
- `MicController` ignores toggles while a request is in flight and stops a stream that arrives after disposal. `describeMicError` turns the browser's error into a cause (permission, no device, device busy, constraints, insecure origin).

## Tests

- C++ (`npm run test:unit`): `test_patch_robustness`, `test_desktop_import_*`, undo of string properties.
- Fuzz: `wasm/tests/fuzz/` (see its README), the CI `fuzz` job.
- TS (`npm run test:unit:js`, which loads `tests/unit/support/ts-resolve.mjs` so Node's strip-types mode can resolve the extensionless imports in `src/`): `patchSession`, `patchStorage` (against `tests/unit/support/fakeIndexedDb.ts`), `patchShare`, `sampleIo`, `micController`, `dropGuard`, `patchStartup`, `audioStatus`. Strip-only mode rejects TypeScript parameter properties and enums; write explicit fields.
- Playwright (`tests/e2e/patch-session.spec.ts`): reload in the middle of an edit gets the patch back; the periodic snapshot; `recover=0`; auto-save never overwrites another patch; Save as; the unsaved dot; the leave guard; share-link clearing and a damaged link; a stray file drop. Tests that reload and expect a fresh patch open the page with `gotoApp(page, 'recover=0')`.
