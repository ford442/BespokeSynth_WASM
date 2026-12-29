/**
 * How many backing pixels the canvas gets. One place decides, and the exact size goes to C++
 * (`bespoke_resize`), so the drawing buffer, the viewport and the shaders agree on every pixel.
 */

export interface PixelSize {
  width: number;
  height: number;
}

/**
 * Whether an observed device box can be the box of this layout: the CSS size times the ratio, snapped
 * to whole pixels, so never more than a pixel away. An emulated ratio (Playwright's, in Chromium and
 * Firefox) does not reach `devicePixelContentBoxSize`, which then reports CSS pixels; drawing into
 * that box would leave the canvas at 1x. `cssSize` is the fractional content box, not the rounded
 * `clientWidth`.
 */
export function deviceBoxAgrees(box: PixelSize, cssSize: PixelSize, devicePixelRatio: number): boolean {
  return (
    Math.abs(box.width - cssSize.width * devicePixelRatio) <= 1 &&
    Math.abs(box.height - cssSize.height * devicePixelRatio) <= 1
  );
}

export interface CanvasSizeInput {
  /** The canvas's layout size in CSS pixels. */
  cssWidth: number;
  cssHeight: number;
  devicePixelRatio: number;
  /** The box in physical pixels as the browser snapped it (`devicePixelContentBoxSize`), if known. */
  deviceBox: PixelSize | null;
  /** Backing pixels per CSS pixel wanted (`resolveRenderScale`). */
  scale: number;
  /** `maxTextureDimension2D` / `GL_MAX_TEXTURE_SIZE`; 0 while unknown. */
  maxDimension: number;
}

export interface CanvasSize {
  cssWidth: number;
  cssHeight: number;
  pixelWidth: number;
  pixelHeight: number;
  /** Backing pixels per CSS pixel, after clamping. */
  pixelRatio: number;
}

export function computeCanvasSize(input: CanvasSizeInput): CanvasSize {
  const cssWidth = Math.max(1, input.cssWidth);
  const cssHeight = Math.max(1, input.cssHeight);
  // At the native scale the backing store is the box itself: at 110 % zoom the box is a fractional
  // number of CSS pixels, and css * ratio is a pixel off, which the compositor resamples into blur.
  const native = input.deviceBox !== null && input.scale === input.devicePixelRatio;
  const width = native && input.deviceBox ? input.deviceBox.width : cssWidth * input.scale;
  const height = native && input.deviceBox ? input.deviceBox.height : cssHeight * input.scale;

  const limit = input.maxDimension > 0 ? input.maxDimension : Infinity;
  // Both sides shrink together, or the picture would be stretched.
  const fit = Math.min(1, limit / width, limit / height);
  const toPixels = (value: number) => Math.min(limit, Math.max(1, Math.round(value * fit)));
  return {
    cssWidth,
    cssHeight,
    pixelWidth: toPixels(width),
    pixelHeight: toPixels(height),
    pixelRatio: input.scale * fit,
  };
}
