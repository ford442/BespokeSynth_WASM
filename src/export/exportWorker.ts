/**
 * Renders an export off the main thread with its own instance of the DSP-only module, so the page
 * stays responsive, the playing graph is untouched and the live input is out of reach. One Worker
 * per export: Cancel terminates it.
 */

import { lengthSeconds } from './plan';
import type { ExportReply, ExportRequest } from './protocol';
import { BLOCK_FRAMES, renderChannels, type BlockEngine } from './renderJob';
import { finishExport } from './finish';

interface AudioModule {
  HEAPU8: Uint8Array;
  HEAPF32: Float32Array;
  UTF8ToString(ptr: number): string;
  _malloc(bytes: number): number;
  _free(ptr: number): void;
  _bespoke_audio_wire_abi(): number;
  _bespoke_audio_init(sampleRate: number, maxBlock: number): number;
  _bespoke_audio_adopt_sample(
    id: number,
    channels: number,
    frames: number,
    sampleRate: number,
    planar: number,
    generation: number,
  ): number;
  _bespoke_audio_load_offline(bytes: number, length: number): number;
  _bespoke_audio_adopt_looper(moduleId: number, channels: number, frames: number, planar: number): number;
  _bespoke_audio_set_stem_taps(moduleIds: number, count: number): number;
  _bespoke_audio_stem_buffer(stem: number, channel: number): number;
  _bespoke_audio_set_tail_mode(enabled: number): void;
  _bespoke_audio_process(left: number, right: number, frames: number, blockFrame: number): void;
  _bespoke_audio_last_error(): number;
}

type ModuleFactory = (options: {
  instantiateWasm: (
    imports: WebAssembly.Imports,
    receive: (instance: WebAssembly.Instance, module: WebAssembly.Module) => void,
  ) => object;
  print: (text: string) => void;
  printErr: (text: string) => void;
}) => Promise<AudioModule>;

interface WorkerScope {
  onmessage: ((event: MessageEvent<ExportRequest>) => void) | null;
  postMessage(message: ExportReply, transfer?: Transferable[]): void;
  importScripts(url: string): void;
  createBespokeAudioEngine?: ModuleFactory;
  AudioWorkletProcessor?: unknown;
  registerProcessor?: unknown;
}

const scope = self as unknown as WorkerScope;

async function loadModule(request: ExportRequest): Promise<AudioModule> {
  // The glue carries the AudioWorklet processor after the factory; give it names to define against.
  scope.AudioWorkletProcessor = class {};
  scope.registerProcessor = () => undefined;
  scope.importScripts(request.glueUrl);
  const factory = scope.createBespokeAudioEngine;
  if (!factory) throw new Error('The audio engine script did not load');
  return new Promise<AudioModule>((resolve, reject) => {
    factory({
      instantiateWasm: (imports, receive) => {
        WebAssembly.instantiate(request.wasmModule, imports).then(
          (instance) => receive(instance, request.wasmModule),
          reject,
        );
        return {};
      },
      print: (text) => console.log(text),
      printErr: (text) => console.error(text),
    }).then(resolve, reject);
  });
}

function allocate(module: AudioModule, bytes: number): number {
  const ptr = module._malloc(bytes);
  if (!ptr) throw new Error('Out of memory while preparing the export');
  return ptr;
}

/** Calls `use` with `data` copied into the module's heap. */
function withFloats(module: AudioModule, data: Float32Array, use: (ptr: number) => number): number {
  const ptr = allocate(module, data.byteLength);
  module.HEAPF32.set(data, ptr / 4);
  const result = use(ptr);
  module._free(ptr);
  return result;
}

function prepare(module: AudioModule, request: ExportRequest): BlockEngine {
  if (module._bespoke_audio_wire_abi() !== request.wireAbi) {
    throw new Error('The audio engine does not match this page. Reload and try again.');
  }
  module._bespoke_audio_init(request.engineRate, BLOCK_FRAMES);

  for (const sample of request.samples) {
    const frames = sample.pcm.length / sample.channels;
    withFloats(module, sample.pcm, (ptr) =>
      module._bespoke_audio_adopt_sample(sample.id, sample.channels, frames, sample.sampleRate, ptr, sample.generation),
    );
  }

  const graphPtr = allocate(module, request.snapshot.length);
  module.HEAPU8.set(request.snapshot, graphPtr);
  const loaded = module._bespoke_audio_load_offline(graphPtr, request.snapshot.length);
  module._free(graphPtr);
  if (loaded !== 0) throw new Error(module.UTF8ToString(module._bespoke_audio_last_error()));

  for (const loop of request.loops) {
    withFloats(module, loop.pcm, (ptr) =>
      module._bespoke_audio_adopt_looper(loop.moduleId, loop.channels, loop.pcm.length / loop.channels, ptr),
    );
  }

  const stems = request.options.stems;
  if (stems.length > 0) {
    const ids = allocate(module, stems.length * 4);
    new Int32Array(module.HEAPU8.buffer, ids, stems.length).set(stems.map((stem) => stem.id));
    const tapped = module._bespoke_audio_set_stem_taps(ids, stems.length);
    module._free(ids);
    if (tapped !== stems.length) throw new Error('The engine could not tap every chosen stem');
  }

  const left = allocate(module, BLOCK_FRAMES * 4);
  const right = allocate(module, BLOCK_FRAMES * 4);
  return {
    render: (frames) => {
      module._bespoke_audio_process(left, right, frames, -1);
      // Views are made after the call: the heap may have grown.
      const view = (ptr: number) => new Float32Array(module.HEAPU8.buffer, ptr, frames);
      const channels = [view(left), view(right)];
      for (let stem = 0; stem < stems.length; stem += 1) {
        for (let channel = 0; channel < 2; channel += 1) {
          channels.push(view(module._bespoke_audio_stem_buffer(stem, channel)));
        }
      }
      return channels;
    },
    setTailMode: (enabled) => module._bespoke_audio_set_tail_mode(enabled ? 1 : 0),
  };
}

async function run(request: ExportRequest): Promise<void> {
  const module = await loadModule(request);
  const engine = prepare(module, request);
  const { options, engineRate, bpm } = request;
  const frames = Math.max(1, Math.round(lengthSeconds(options.length, bpm) * engineRate));
  const rendered = renderChannels(engine, { frames, tail: options.tail, sampleRate: engineRate }, (fraction, tail) => {
    scope.postMessage({ type: 'progress', phase: tail ? 'tail' : 'render', fraction });
  });
  const file = finishExport(rendered, options, engineRate, request.name, (fraction) => {
    scope.postMessage({ type: 'progress', phase: 'encode', fraction });
  });
  scope.postMessage(
    {
      type: 'done',
      bytes: file.bytes,
      fileName: file.fileName,
      seconds: rendered.frames / engineRate,
      stillSounding: rendered.stillSounding,
    },
    [file.bytes.buffer],
  );
}

scope.onmessage = (event) => {
  run(event.data).catch((error: unknown) => {
    scope.postMessage({ type: 'error', message: error instanceof Error ? error.message : String(error) });
  });
};
