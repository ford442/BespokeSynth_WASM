/**
 * The canvas's colour space on WebGPU. sRGB unless asked for: `?color=p3` puts glow, meters and clip
 * lights on display-p3 primaries, `?color=hdr` also lets them go brighter than white where the
 * display can. Everything else, screenshots included, keeps its sRGB colours.
 */

export type ColorMode = 'srgb' | 'p3' | 'hdr';

/** The codes of `bespoke_set_color_mode`. */
const COLOR_MODE_CODES: Record<ColorMode, number> = { srgb: 0, p3: 1, hdr: 2 };

export function resolveColorMode(search: string = typeof window === 'undefined' ? '' : window.location.search): ColorMode {
  const value = new URLSearchParams(search).get('color')?.toLowerCase();
  return value === 'p3' || value === 'hdr' ? value : 'srgb';
}

export function colorModeCode(mode: ColorMode): number {
  return COLOR_MODE_CODES[mode];
}

export function colorModeFromCode(code: number): ColorMode {
  return code === 1 ? 'p3' : code === 2 ? 'hdr' : 'srgb';
}
