'use strict';

const fs = require('fs');
const path = require('path');

// What the UI module needs before it can start, in the order it asks for them, and how it does:
// the glue is a plain <script>, the other two are fetch()ed by it. `as` and `crossorigin` have to
// match that request, and the address has to match versionedAssetUrl() (src/app/assetUrl.ts), or the
// browser downloads the file a second time.
const PRELOADS = [
  { file: 'BespokeSynthWASM.js', attributes: 'as="script"' },
  { file: 'BespokeSynthWASM.wasm', attributes: 'as="fetch" type="application/wasm" crossorigin' },
  { file: 'BespokeSynthWASM.data', attributes: 'as="fetch" crossorigin' },
];

/**
 * `<link rel="preload">` for the UI module's files, so they download beside the bundle instead of one
 * after the other. `directory` is where the WASM build put them; a web-only build has none.
 */
function wasmPreloads(directory, version) {
  return PRELOADS.filter(({ file }) => fs.existsSync(path.join(directory, file)))
    .map(({ file, attributes }) => `<link rel="preload" href="wasm/${file}?v=${version}" ${attributes}>`)
    .join('\n    ');
}

module.exports = { wasmPreloads };
