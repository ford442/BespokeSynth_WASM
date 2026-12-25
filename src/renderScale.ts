/**
 * How sharp the canvas is drawn: backing pixels per CSS pixel. The footer's Scale picker stores the
 * choice; `?scale=` overrides it for one page.
 *
 * Auto follows the display, except on phones with three or more physical pixels per CSS pixel:
 * there a third of the resolution is invisible and costs more than half of the fill rate.
 */

export const RENDER_SCALES = ['auto', '1', '1.5', '2', 'native'] as const;
export type RenderScale = (typeof RENDER_SCALES)[number];

const STORAGE_KEY = 'bespokesynth.renderScale';
const AUTO_PHONE_RATIO = 3;
const AUTO_PHONE_SCALE = 2;

function parseRenderScale(value: string | null | undefined): RenderScale | null {
  const name = value?.toLowerCase().replace(/x$/, '');
  return RENDER_SCALES.find((scale) => scale === name) ?? null;
}

/** `?scale=auto|1|1.5|2|native` wins over the stored choice; the default is Auto. */
export function resolveRenderScalePreference(
  search: string = typeof window === 'undefined' ? '' : window.location.search,
  storage: Pick<Storage, 'getItem'> | null = safeStorage(),
): RenderScale {
  const explicit = parseRenderScale(new URLSearchParams(search).get('scale'));
  if (explicit) return explicit;
  try {
    return parseRenderScale(storage?.getItem(STORAGE_KEY)) ?? 'auto';
  } catch {
    return 'auto';
  }
}

export function setStoredRenderScale(
  scale: RenderScale,
  storage: Pick<Storage, 'setItem'> | null = safeStorage(),
): void {
  try {
    storage?.setItem(STORAGE_KEY, scale);
  } catch {
    // Storage may be disabled in hardened browsers.
  }
}

/** Backing pixels per CSS pixel. `coarsePointer`: the main pointer is a finger (a phone or tablet). */
export function resolveRenderScale(scale: RenderScale, devicePixelRatio: number, coarsePointer: boolean): number {
  const ratio = devicePixelRatio > 0 ? devicePixelRatio : 1;
  if (scale === 'native') return ratio;
  if (scale === 'auto') return coarsePointer && ratio >= AUTO_PHONE_RATIO ? AUTO_PHONE_SCALE : ratio;
  return Number(scale);
}

function safeStorage(): Storage | null {
  try {
    return typeof window === 'undefined' ? null : window.localStorage;
  } catch {
    return null;
  }
}
