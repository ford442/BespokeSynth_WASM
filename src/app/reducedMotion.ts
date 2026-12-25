/** Follows the system's reduced-motion setting: cable pulses and glows hold still. */

import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';

export function followReducedMotion(module: BespokeSynthModule): void {
  const query = window.matchMedia('(prefers-reduced-motion: reduce)');
  const apply = () => module._bespoke_set_reduced_motion(query.matches ? 1 : 0);
  query.addEventListener('change', apply);
  apply();
}
