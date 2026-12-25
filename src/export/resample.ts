/**
 * Sample-rate conversion for exports: a Kaiser-windowed sinc. The patch always renders at the
 * engine's rate (samples are decoded at it and samplers do not convert), then this converts.
 */

/** Zero crossings of the sinc on each side. */
const HALF_WIDTH = 32;
const TABLE_STEPS = 512;
const KAISER_BETA = 9;
/** Passband edge as a fraction of the lower Nyquist, leaving room for the transition band. */
const ROLL_OFF = 0.95;

function besselI0(x: number): number {
  let sum = 1;
  let term = 1;
  for (let k = 1; term > sum * 1e-12; k += 1) {
    term *= (x / (2 * k)) ** 2;
    sum += term;
  }
  return sum;
}

let table: Float64Array | null = null;

/** sinc(x) * window(x / HALF_WIDTH) for x in [0, HALF_WIDTH]. */
function kernelTable(): Float64Array {
  if (table) return table;
  const size = HALF_WIDTH * TABLE_STEPS;
  table = new Float64Array(size + 2);
  const norm = besselI0(KAISER_BETA);
  for (let i = 0; i <= size; i += 1) {
    const x = i / TABLE_STEPS;
    const sinc = x === 0 ? 1 : Math.sin(Math.PI * x) / (Math.PI * x);
    const window = besselI0(KAISER_BETA * Math.sqrt(Math.max(0, 1 - (x / HALF_WIDTH) ** 2))) / norm;
    table[i] = sinc * window;
  }
  return table;
}

export function resampledLength(frames: number, fromRate: number, toRate: number): number {
  return Math.round((frames * toRate) / fromRate);
}

/** `input` itself when the rates match. */
export function resample(input: Float32Array, fromRate: number, toRate: number): Float32Array {
  if (fromRate === toRate) return input;
  const kernel = kernelTable();
  const cutoff = Math.min(1, toRate / fromRate) * ROLL_OFF;
  const reach = HALF_WIDTH / cutoff;
  const output = new Float32Array(resampledLength(input.length, fromRate, toRate));
  const step = fromRate / toRate;
  for (let j = 0; j < output.length; j += 1) {
    const at = j * step;
    const first = Math.max(0, Math.ceil(at - reach));
    const last = Math.min(input.length - 1, Math.floor(at + reach));
    let sum = 0;
    for (let k = first; k <= last; k += 1) {
      const position = Math.abs(at - k) * cutoff * TABLE_STEPS;
      const index = Math.floor(position);
      if (index >= HALF_WIDTH * TABLE_STEPS) continue;
      const fraction = position - index;
      sum += input[k] * (kernel[index] + (kernel[index + 1] - kernel[index]) * fraction);
    }
    output[j] = sum * cutoff;
  }
  return output;
}
