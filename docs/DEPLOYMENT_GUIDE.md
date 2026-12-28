# Deploying the web build

The app is a static site: build it, upload `dist/`, and set a few response headers. There is no
server code.

## Build

```bash
git clone https://github.com/ford442/BespokeSynth_WASM.git
cd BespokeSynth_WASM
git submodule update --init --recursive
npm ci
```

Install the Emscripten version this repository is pinned to (not `latest`):

```bash
git clone https://github.com/emscripten-core/emsdk.git ../emsdk
VERSION="$(tr -d '[:space:]' < .emscripten-version)"
../emsdk/emsdk install "$VERSION"
../emsdk/emsdk activate "$VERSION"
source ../emsdk/emsdk_env.sh
```

```bash
npm run build
```

`dist/` is the whole site. `wasm/build/` holds CMake's intermediate files and `wasm/dist/` is what
webpack copies from; don't upload either.

```
dist/
├─ index.html
├─ bundle.<hash>.js        app and export-worker chunks
├─ audio/                  AudioWorklet and recording worker scripts
└─ wasm/
   ├─ BespokeSynthWASM.js / .wasm / .data    UI module and preloaded resources
   └─ BespokeSynthWASM_audio.js / .wasm      DSP-only engine (worklet and export)
```

Upload everything, and replace it as a set: the files are built to match each other.

## Publishing the project's site

<https://test.1ink.us/modular/> is published by hand: **Actions → Publish → Run workflow**, on
`main`. The [workflow](../.github/workflows/publish.yml) takes the `dist/` that WASM CI built and
tested for that commit (CI must have passed), uploads it with `scripts/dev/deploy.py`, and runs
`scripts/check_deployment.py`, which fails if the page is not UTF-8, names another commit, has lost
its COOP/COEP headers, or a served file differs from the build. The page names its commit and build
date in **Settings**.

It needs one repository secret, `DEPLOY_TOKEN` (Settings → Secrets and variables → Actions), holding
the deploy service's token. To publish from a checkout instead:

```bash
DEPLOY_TOKEN=your-token python3 scripts/dev/deploy.py
```

The host serves `1ink.1ink` as the directory index and labels it `charset=utf-16`. `deploy.py`
writes that file as a copy of `index.html` with a UTF-8 byte order mark, which browsers follow over
the header. Setting `AddCharset utf-8 .1ink` on the host removes the warning the check prints.

## Cross-origin isolation (COOP/COEP)

The default audio engine runs inside an AudioWorklet and talks to the page through a
`SharedArrayBuffer`, which needs a cross-origin isolated page. Send these on **every** response:

```
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
Cross-Origin-Resource-Policy: same-origin
```

Without them the app still runs, on an AudioWorklet player that needs no shared memory (more
latency; the header's audio tooltip says why). Check with `crossOriginIsolated` in the console
(`true`) and `__bespoke.getAudioBackend()` (`'worklet'`). `require-corp` blocks cross-origin images,
fonts and scripts that don't opt in, so keep assets on the same origin. The headers do not enable
pthreads; the build has none.

### Hosts that cannot set headers (GitHub Pages)

```bash
BESPOKE_COI_SW=1 npm run build:web-only
```

This adds `coi-serviceworker.js` at the site root. On the first visit it registers and reloads the
page once, and from then on adds the headers itself. It needs HTTPS (or `localhost`) and service
workers; if the reload still isn't isolated the page does not reload again. Leave it off on hosts
that send the real headers.

## Compression

Compress `.wasm`, `.js`, `.data`, `.html` and `.json` with Brotli, or gzip. The two `.wasm` files are
about 2.4 MB raw and under 1 MB gzipped. Serve `.wasm` as `Content-Type: application/wasm`, or
streaming compilation is refused. Servers often leave that type out of their compression list.

## Caching and content hashes

- `bundle.<hash>.js` has its content hash in the name: cache it forever.
- Files under `wasm/` and `audio/` keep fixed names. The page requests them as `?v=<hash>`, where the
  hash covers the contents of `wasm/dist`, the worklet scripts, `package-lock.json` and the webpack
  config, so a new build asks for new URLs. They can be cached forever **if the cache key includes
  the query string**. A CDN that ignores query strings will mix old `.wasm` with new JavaScript:
  configure it to include them, or give those paths a short lifetime.
- `index.html` names the current bundle, so it must be revalidated every time.

## Server examples

**nginx**

```nginx
types { application/wasm wasm; }
gzip on;
gzip_types application/javascript application/wasm application/json application/octet-stream;

# add_header inside a location replaces the server's, so set all four in one place.
map $uri $bespoke_cache {
    default              "no-cache";
    ~/bundle\.[0-9a-f]+\.js$  "public, max-age=31536000, immutable";
    ~/(wasm|audio)/        "public, max-age=31536000, immutable";
}
server {
    # ...
    add_header Cross-Origin-Opener-Policy "same-origin" always;
    add_header Cross-Origin-Embedder-Policy "require-corp" always;
    add_header Cross-Origin-Resource-Policy "same-origin" always;
    add_header Cache-Control $bespoke_cache always;
}
```

`wasm/index.html` (an unused shell) matches the `/wasm/` rule; delete it from the upload or give it
`no-cache`.

**Apache** (`.htaccess`, with `mod_headers`, `mod_mime`, `mod_deflate`)

```apache
AddType application/wasm .wasm
AddOutputFilterByType DEFLATE text/html application/javascript application/wasm application/json application/octet-stream

Header always set Cross-Origin-Opener-Policy "same-origin"
Header always set Cross-Origin-Embedder-Policy "require-corp"
Header always set Cross-Origin-Resource-Policy "same-origin"

Header set Cache-Control "public, max-age=31536000, immutable"
<FilesMatch "\.html$">
  Header set Cache-Control "no-cache"
</FilesMatch>
```

**Netlify / Cloudflare Pages** (`_headers` at the publish root; both compress by themselves)

```
/*
  Cross-Origin-Opener-Policy: same-origin
  Cross-Origin-Embedder-Policy: require-corp
  Cross-Origin-Resource-Policy: same-origin
/bundle.*
  Cache-Control: public, max-age=31536000, immutable
```

## Check a deployment

```bash
curl -sI https://your.host/wasm/BespokeSynthWASM.wasm
```

Look for `content-type: application/wasm`, the three `cross-origin-*` headers and, with
`-H 'Accept-Encoding: br, gzip'`, a `content-encoding`. Then open the page: the footer names the
renderer, and the header chip reports audio once you press Play.

`npm run serve` serves `dist/` locally on port 8000 with the isolation headers (and no caching).

## Browser requirements

The Release build uses WASM SIMD: Chrome/Edge 91+, Firefox 89+, Safari 16.4+. For older Safari build
with `BESPOKE_WASM_SIMD=OFF`. WebGPU is the default renderer (Chrome/Edge 113+); without it the app
offers WebGL2, or load it with `?renderer=webgl`.
