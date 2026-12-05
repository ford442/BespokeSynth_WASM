import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { versionedAssetUrl } from '../app/assetUrl';

export interface InputCaptureHandle {
  stop: () => void;
  running: () => boolean;
}

export interface InputCaptureOptions {
  /**
   * The worklet engine's input ring (src/audio/engineShared.ts). When set, the
   * mic worklet writes into it directly and the main thread never sees samples;
   * `setActive` replaces `_bespoke_set_input_capture_active`.
   */
  ring?: SharedArrayBuffer;
  setActive?: (active: boolean) => void;
  /**
   * The context that already plays the graph (worklet engine or ring). Reusing it avoids a second
   * device stream and clock; it is left open on stop. Without one, capture opens and closes its own.
   */
  context?: AudioContext | null;
}

/** Instrument input, not a call: speech processing would gate, duck and colour the signal. */
export const MIC_CONSTRAINTS: MediaTrackConstraints = {
  echoCancellation: false,
  noiseSuppression: false,
  autoGainControl: false,
};

/**
 * What went wrong opening the microphone, in words that point at the fix. getUserMedia (and the
 * worklet setup after it) fail for many reasons; calling every one "permission denied" sends
 * people to settings that are not the problem.
 */
export function describeMicError(error: unknown): string {
  const name = (error as { name?: string } | null)?.name ?? '';
  const detail = error instanceof Error ? error.message : String(error);
  switch (name) {
    case 'NotAllowedError':
    case 'PermissionDeniedError':
      return 'Mic permission denied: allow the microphone in the browser\'s site settings';
    case 'SecurityError':
      return 'Mic blocked: this page is not allowed to use the microphone (needs HTTPS and a permissive embedding policy)';
    case 'NotFoundError':
    case 'DevicesNotFoundError':
      return 'No microphone found';
    case 'NotReadableError':
    case 'TrackStartError':
      return 'Mic could not be opened: another application may be using it';
    case 'OverconstrainedError':
      return 'Mic does not support the requested settings';
    case 'AbortError':
      return 'Mic start was interrupted: try again';
    case 'TypeError':
      // navigator.mediaDevices is undefined on insecure origins, so getUserMedia throws a TypeError.
      return typeof navigator !== 'undefined' && !(navigator as { mediaDevices?: unknown }).mediaDevices
        ? 'Mic unavailable: the page must be served over HTTPS (or localhost)'
        : `Mic failed: ${detail}`;
    default:
      return `Mic failed: ${detail}`;
  }
}

/** Frames per worklet -> main-thread message; matches the 512-frame buffer the old ScriptProcessor used. */
const CHUNK_FRAMES = 512;

function micCaptureUrl(): string {
  return versionedAssetUrl('audio/micCapture.worklet.js', window.location.href);
}

/**
 * Captures the default microphone with an AudioWorklet and feeds mono frames
 * into the C++ InputAudioBus (`bespoke_push_input_audio`), or into the worklet
 * engine's input ring.
 */
export async function startInputCapture(
  module: BespokeSynthModule,
  options: InputCaptureOptions = {},
): Promise<InputCaptureHandle> {
  const stream = await navigator.mediaDevices.getUserMedia({ audio: MIC_CONSTRAINTS, video: false });
  const ownsContext = !options.context;
  const context = options.context ?? new AudioContext();
  let node: AudioWorkletNode;
  let source: MediaStreamAudioSourceNode;
  try {
    await context.audioWorklet.addModule(micCaptureUrl());
    node = new AudioWorkletNode(context, 'bespoke-mic-capture', {
      numberOfInputs: 1,
      numberOfOutputs: 1,
      channelCount: 1,
      channelCountMode: 'explicit',
      outputChannelCount: [1],
      processorOptions: { chunkFrames: CHUNK_FRAMES, ring: options.ring },
    });
    source = context.createMediaStreamSource(stream);
    if (context.state === 'suspended') await context.resume();
  } catch (error) {
    stream.getTracks().forEach((track) => track.stop());
    if (ownsContext) void context.close();
    throw error;
  }

  // One staging buffer for the capture's lifetime instead of a malloc/free per chunk.
  const stagingPtr = options.ring ? 0 : module._malloc(CHUNK_FRAMES * 4);
  if (!options.ring && !stagingPtr) {
    stream.getTracks().forEach((track) => track.stop());
    if (ownsContext) void context.close();
    throw new Error('WASM heap exhausted: no room for the mic staging buffer');
  }
  let running = true;
  if (!options.ring) {
    node.port.onmessage = (event: MessageEvent<{ type: string; samples?: Float32Array }>) => {
      const samples = event.data.samples;
      if (!running || event.data.type !== 'chunk' || !samples || samples.length > CHUNK_FRAMES) return;
      module.HEAPF32.set(samples, stagingPtr >> 2);
      module._bespoke_push_input_audio(stagingPtr, samples.length);
    };
  }
  const setActive =
    options.setActive ?? ((active: boolean) => module._bespoke_set_input_capture_active(active ? 1 : 0));

  source.connect(node);
  // The node never writes its output (it stays silent); the connection only
  // keeps the browser pulling the graph so process() keeps being called.
  node.connect(context.destination);
  // Lets the Input module say whether the mic is open instead of just being quiet.
  setActive(true);

  return {
    running: () => running,
    stop: () => {
      if (!running) return;
      running = false;
      setActive(false);
      node.port.postMessage({ type: 'stop' });
      node.port.onmessage = null;
      source.disconnect();
      node.disconnect();
      stream.getTracks().forEach((track) => track.stop());
      if (ownsContext) void context.close();
      if (stagingPtr) module._free(stagingPtr);
    },
  };
}
