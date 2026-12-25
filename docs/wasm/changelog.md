# Historical WASM investigations

The early fix reports (WebGPU and renderer fixes, Emscripten initialization investigations,
point-in-time agent reports) used to sit in `docs/archive/`, with setup notes in
`docs/README_NPM.md`. They were removed once superseded. To read one:

```bash
git log --diff-filter=D --oneline -- docs/archive docs/README_NPM.md
git show <commit>^:docs/archive/WEBGPU_HEADER_FIX.md
```

New fixes update the canonical guide or the issue/PR; add an entry here only when a decision needs
historical context.
