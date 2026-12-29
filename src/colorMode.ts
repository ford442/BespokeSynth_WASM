/**
 * The canvas's colour range on WebGPU. sRGB unless chosen in Settings > Advanced (or with `?color=`):
 * `p3` puts glow, meters and clip lights on display-p3 primaries, `hdr` also lets them go brighter
 * than white where the display can. Everything else, screenshots included, keeps its sRGB colours.
 */

export type ColorMode = 'srgb' | 'p3' | 'hdr';

/** The codes of `bespoke_set_color_mode`. */
const COLOR_MODE_CODES: Record<ColorMode, number> = { srgb: 0, p3: 1, hdr: 2 };

const STORAGE_KEY = 'bespokesynth.color';

function parseColorMode(value: string | null | undefined): ColorMode | null {
  const mode = value?.toLowerCase();
  return mode === 'srgb' || mode === 'p3' || mode === 'hdr' ? mode : null;
}

/** `?color=srgb|p3|hdr` wins over the stored choice; the default is sRGB. */
export function resolveColorMode(
  search: string = typeof window === 'undefined' ? '' : window.location.search,
  storage: Pick<Storage, 'getItem'> | null = safeStorage(),
): ColorMode {
  return parseColorMode(new URLSearchParams(search).get('color')) ?? storedColorMode(storage) ?? 'srgb';
}

function storedColorMode(storage: Pick<Storage, 'getItem'> | null): ColorMode | null {
  try {
    return parseColorMode(storage?.getItem(STORAGE_KEY));
  } catch {
    return null;
  }
}

export function setStoredColorMode(mode: ColorMode, storage: Pick<Storage, 'setItem'> | null = safeStorage()): void {
  try {
    storage?.setItem(STORAGE_KEY, mode);
  } catch {
    // Storage may be disabled in hardened browsers.
  }
}

/** The modes this display can show more in than sRGB does, sRGB first. */
export function supportedColorModes(matches: (query: string) => boolean = matchesMedia): ColorMode[] {
  const modes: ColorMode[] = ['srgb'];
  if (matches('(color-gamut: p3)')) modes.push('p3');
  if (matches('(dynamic-range: high)')) modes.push('hdr');
  return modes;
}

export function colorModeCode(mode: ColorMode): number {
  return COLOR_MODE_CODES[mode];
}

export function colorModeFromCode(code: number): ColorMode {
  return code === 1 ? 'p3' : code === 2 ? 'hdr' : 'srgb';
}

function matchesMedia(query: string): boolean {
  return typeof window !== 'undefined' && typeof window.matchMedia === 'function' && window.matchMedia(query).matches;
}

function safeStorage(): Storage | null {
  try {
    return typeof window === 'undefined' ? null : window.localStorage;
  } catch {
    return null;
  }
}
