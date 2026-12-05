/** Engine rate source; structural so tests need no WASM module. */
interface SampleRateSource {
  _bespoke_get_sample_rate(): number;
}

/** The engine's rate (what samples are decoded at), or 44.1 kHz before init. */
export function exportSampleRate(module: SampleRateSource): number {
  const rate = module._bespoke_get_sample_rate();
  return Number.isFinite(rate) && rate > 0 ? rate : 44100;
}
