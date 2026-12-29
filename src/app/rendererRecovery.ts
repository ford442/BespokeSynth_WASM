import type { RendererBackend } from '../rendererMode';

/** A second lost WebGPU device this soon after the last one means WebGPU is not staying up. */
export const REPEATED_DEVICE_LOSS_MS = 60_000;
/** A WebGPU restart that has not answered by then is given up on. */
export const WEBGPU_RESTORE_TIMEOUT_MS = 15_000;

export interface RecoveryAttempt {
  backend: RendererBackend;
  /** Wait before this attempt: a GPU process that is restarting needs a moment. */
  delayMs: number;
}

const WEBGL_ATTEMPTS: readonly RecoveryAttempt[] = [
  { backend: 'webgl', delayMs: 0 },
  { backend: 'webgl', delayMs: 500 },
  { backend: 'webgl', delayMs: 2000 },
];

/**
 * What to try after a renderer was lost, in order. A lost WebGPU device (a driver reset) usually
 * comes back, so WebGPU gets one more go; if it was already lost within the last minute, or WebGL2
 * was what went, the renderer goes to a new WebGL2 context.
 */
export function recoveryAttempts(
  lost: RendererBackend,
  now: number,
  previousDeviceLoss: number | null,
): readonly RecoveryAttempt[] {
  const repeated = previousDeviceLoss !== null && now - previousDeviceLoss < REPEATED_DEVICE_LOSS_MS;
  if (lost === 'webgl' || repeated) return WEBGL_ATTEMPTS;
  return [{ backend: 'webgpu', delayMs: 0 }, ...WEBGL_ATTEMPTS];
}

/** The status line, badge and console text after a recovery. */
export function recoveryReason(lost: RendererBackend, restoredOn: RendererBackend): string {
  if (lost === 'webgl') return 'WebGL2 context lost; restored on a new context';
  return restoredOn === 'webgpu'
    ? 'WebGPU device lost; restored on a new device'
    : 'WebGPU device lost; switched to WebGL2';
}
