/** Copies what a render needs out of the UI module: the graph, its samples and its loops. */

import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { wasmMalloc } from '../app/wasmStrings';
import type { OutlineModule } from '../app/outline';
import type { ExportLoop, ExportSample } from './protocol';

export interface ExportSource {
  snapshot: Uint8Array;
  samples: ExportSample[];
  loops: ExportLoop[];
}

export function collectExportSource(module: BespokeSynthModule, outline: readonly OutlineModule[]): ExportSource {
  const scratch = wasmMalloc(module, 16);
  try {
    const graph = module._bespoke_encode_offline_graph(scratch);
    const length = new Int32Array(module.HEAPU8.buffer, scratch, 1)[0];
    if (!graph || length <= 0) throw new Error('There is no patch to export');
    const snapshot = module.HEAPU8.slice(graph, graph + length);

    const samples: ExportSample[] = [];
    const count = module._bespoke_get_sample_count();
    for (let id = 0; id < count; id += 1) {
      const generation = module._bespoke_get_sample_generation(id);
      if (generation === 0 || !module._bespoke_get_sample_info(id, scratch)) continue;
      const [channels, frames, sampleRate, planar] = new Int32Array(module.HEAPU8.buffer, scratch, 4);
      const pcm = new Float32Array(module.HEAPU8.buffer, planar, channels * frames).slice();
      samples.push({ id, generation, channels, sampleRate, pcm });
    }

    const loops: ExportLoop[] = [];
    for (const { id, type } of outline) {
      if (type !== 'looper' || !module._bespoke_get_looper_info(id, scratch)) continue;
      const [channels, frames, left, right] = new Int32Array(module.HEAPU8.buffer, scratch, 4);
      const pcm = new Float32Array(channels * frames);
      [left, right].slice(0, channels).forEach((plane, channel) => {
        pcm.set(new Float32Array(module.HEAPU8.buffer, plane, frames), channel * frames);
      });
      loops.push({ moduleId: id, channels, pcm });
    }
    return { snapshot, samples, loops };
  } finally {
    module._free(scratch);
  }
}
