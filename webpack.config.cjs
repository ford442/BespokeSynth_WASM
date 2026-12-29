const path = require('path');
const HtmlShellPlugin = require('./scripts/html-shell-plugin.cjs');
const { wasmPreloads } = require('./scripts/wasm-preloads.cjs');
const CopyWebpackPlugin = require('copy-webpack-plugin');
const { execFileSync } = require('child_process');
const { createHash } = require('crypto');
const fs = require('fs');
const webpack = require('webpack');

// Hash the shipped assets, not just HEAD: local and repeated builds at the same
// revision may contain different WASM binaries or worklet sources.
function assetVersion(mode) {
  const hash = createHash('sha256');
  hash.update(mode || 'production');
  for (const file of ['package-lock.json', 'webpack.config.cjs']) {
    hash.update(fs.readFileSync(path.join(__dirname, file)));
  }
  for (const dir of ['wasm/dist', 'src/audio/processors']) {
    const visit = (relative) => {
      const location = path.join(__dirname, dir, relative);
      if (!fs.existsSync(location)) return;
      if (fs.statSync(location).isDirectory()) {
        for (const entry of fs.readdirSync(location).sort()) visit(path.join(relative, entry));
      } else {
        hash.update(`${dir}/${relative}\0`);
        hash.update(fs.readFileSync(location));
      }
    };
    visit('');
  }
  return hash.digest('hex').slice(0, 16);
}

function buildRevision() {
  let revision = process.env.GITHUB_SHA || '';
  if (!/^[0-9a-f]{7,40}$/i.test(revision)) {
    try {
      revision = execFileSync('git', ['rev-parse', 'HEAD'], { cwd: __dirname, encoding: 'utf8' }).trim();
    } catch {
      return 'build unknown';
    }
  }
  return /^[0-9a-f]{7,40}$/i.test(revision) ? `build ${revision.slice(0, 12)}` : 'build unknown';
}

module.exports = (env, argv) => {
  const isDevelopment = argv.mode === 'development';
  // Opt-in COOP/COEP service worker for hosts that cannot send the headers (src/coi/).
  const coiServiceWorker = process.env.BESPOKE_COI_SW === '1' || Boolean(env && env.coiServiceWorker);

  return {
    entry: './src/index.ts',
    
    output: {
      path: path.resolve(__dirname, 'dist'),
      filename: 'bundle.[contenthash].js',
      clean: true,
    },

    resolve: {
      extensions: ['.ts', '.tsx', '.js', '.jsx'],
    },

    module: {
      rules: [
        {
          test: /\.tsx?$/,
          use: 'ts-loader',
          exclude: /node_modules/,
        },
        {
          test: /\.css$/,
          use: ['style-loader', 'css-loader'],
        },
      ],
    },

    plugins: [
      new webpack.DefinePlugin({
        __BESPOKE_ASSET_VERSION__: webpack.DefinePlugin.runtimeValue(
          () => JSON.stringify(assetVersion(argv.mode)),
          {
            contextDependencies: [
              path.resolve(__dirname, 'wasm/dist'),
              path.resolve(__dirname, 'src/audio/processors'),
            ],
            fileDependencies: [
              path.resolve(__dirname, 'package-lock.json'),
              path.resolve(__dirname, 'webpack.config.cjs'),
            ],
          },
        ),
      }),
      new HtmlShellPlugin({
        template: path.resolve(__dirname, 'src/index.html'),
        values: {
          // The same version as __BESPOKE_ASSET_VERSION__, which the loader puts on these addresses.
          wasmPreloads: () => wasmPreloads(path.resolve(__dirname, 'wasm/dist'), assetVersion(argv.mode)),
          coiScript: coiServiceWorker ? '<script src="coi-serviceworker.js"></script>' : '',
          buildRevision: buildRevision(),
          buildDate: new Date().toISOString().slice(0, 10),
        },
      }),
      new CopyWebpackPlugin({
        patterns: [
          {
            from: 'wasm/dist',
            to: 'wasm',
            noErrorOnMissing: true,
          },
          {
            from: 'src/audio/processors',
            to: 'audio',
            noErrorOnMissing: true,
          },
          ...(coiServiceWorker ? [{ from: 'src/coi/coi-serviceworker.js', to: 'coi-serviceworker.js' }] : []),
        ],
      }),
    ],

    devServer: {
      static: {
        directory: path.join(__dirname, 'dist'),
      },
      compress: true,
      port: 8080,
      hot: true,
      open: true,
      headers: {
        // Cross-origin isolation enables SharedArrayBuffer, which both AudioWorklet
        // backends need: the worklet engine (BespokeSynthWASM_audio, the default
        // whenever the page is isolated) and the SAB ring fallback (?audio=ring).
        // See src/audio/audioMode.ts. Non-isolated pages and ?audio=sdl get SDL2.
        // Production hosts must send the same COOP/COEP pair or they get SDL2.
        // `npm run serve` (scripts/e2e-static-server.js) sends them too.
        // BESPOKE_WASM_THREADS stays OFF: these headers do not enable pthreads.
        'Cross-Origin-Opener-Policy': 'same-origin',
        'Cross-Origin-Embedder-Policy': 'require-corp',
        // Worklet scripts loaded via addModule need CORP when COEP is require-corp.
        'Cross-Origin-Resource-Policy': 'same-origin',
      },
    },

    devtool: isDevelopment ? 'source-map' : false,

    performance: {
      hints: false,
      maxAssetSize: 10485760, // 10MB - WASM files can be large
      maxEntrypointSize: 10485760,
    },
  };
};
