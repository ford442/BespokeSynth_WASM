/**
 * Which GPU the WebGPU adapter (and the WebGL2 context) is asked for.
 *
 * The canvas redraws only when something changed, so the low-power GPU is the default: a laptop's
 * discrete GPU stays asleep while the patch sits. High performance is a choice (`?gpu=high`, or the
 * stored preference) and is suggested once when measured draw times are too slow (`frameTime.ts`).
 */

export type GpuPowerPreference = 'low' | 'high';

const STORAGE_KEY = 'bespokesynth.gpu';

export function getStoredGpuPreference(storage: Pick<Storage, 'getItem'> | null = safeStorage()): GpuPowerPreference | null {
  try {
    const value = storage?.getItem(STORAGE_KEY);
    return value === 'high' || value === 'low' ? value : null;
  } catch {
    return null;
  }
}

export function setStoredGpuPreference(
  preference: GpuPowerPreference,
  storage: Pick<Storage, 'setItem'> | null = safeStorage(),
): void {
  try {
    storage?.setItem(STORAGE_KEY, preference);
  } catch {
    // Storage may be disabled in hardened browsers.
  }
}

/** `?gpu=high|low` wins over the stored choice; the default is low power. */
export function resolveGpuPowerPreference(
  search: string = typeof window === 'undefined' ? '' : window.location.search,
  storage: Pick<Storage, 'getItem'> | null = safeStorage(),
): GpuPowerPreference {
  const explicit = new URLSearchParams(search).get('gpu')?.toLowerCase();
  if (explicit === 'high' || explicit === 'performance' || explicit === 'discrete') return 'high';
  if (explicit === 'low' || explicit === 'power' || explicit === 'integrated') return 'low';
  return getStoredGpuPreference(storage) ?? 'low';
}

function safeStorage(): Storage | null {
  try {
    return typeof window === 'undefined' ? null : window.localStorage;
  } catch {
    return null;
  }
}
