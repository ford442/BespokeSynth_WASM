import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import {
  getPatchStateJson,
  importDesktopSavestate,
  loadBundledLayout,
  loadPatchStateJson,
  placeholderNotice,
} from '../patchState';
import { restorePatchSamples } from '../samples/sampleIo';
import type { PatchHost } from './patchSession';

/** The live WASM module as a `PatchHost`; every call is a no-op or failure while there is none. */
export function createModulePatchHost(getModule: () => BespokeSynthModule | null): PatchHost {
  return {
    getJson: () => getPatchStateJson(getModule()),
    editGeneration: () => getModule()?._bespoke_get_edit_generation() ?? null,
    loadJson: (json) => loadPatchStateJson(getModule(), json),
    loadBundled: (path) => loadBundledLayout(getModule(), path),
    importDesktop: (bytes) => importDesktopSavestate(getModule(), bytes),
    fitView: () => getModule()?._bespoke_fit_on_open(),
    restoreSamples: async (hashes) => {
      const module = getModule();
      if (!module) return { restored: [], missing: hashes };
      return restorePatchSamples(module, hashes);
    },
    placeholderNotice: () => placeholderNotice(getModule()),
  };
}
