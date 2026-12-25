/** Turns rendered channels into the file to download: gain, rate, WAV, and a ZIP for stems. */

import { normalizeGain, safeFileName, stemEntryName, type ExportOptions } from './plan';
import type { Rendered } from './renderJob';
import { resample } from './resample';
import { encodeWav } from './wav';
import { buildZip } from './zip';

export interface ExportFile {
  bytes: Uint8Array<ArrayBuffer>;
  fileName: string;
}

export function finishExport(
  rendered: Rendered,
  options: ExportOptions,
  engineRate: number,
  name: string,
  onProgress: (fraction: number) => void,
): ExportFile {
  const { channels } = rendered;
  if (options.normalize) {
    let peak = 0;
    for (const channel of channels) for (const value of channel) peak = Math.max(peak, Math.abs(value));
    const gain = normalizeGain(peak);
    for (const channel of channels) for (let i = 0; i < channel.length; i += 1) channel[i] *= gain;
  }

  const tracks = channels.length / 2;
  const wavs: Array<Uint8Array<ArrayBuffer>> = [];
  for (let track = 0; track < tracks; track += 1) {
    const pair = [channels[track * 2], channels[track * 2 + 1]].map((channel) =>
      resample(channel, engineRate, options.sampleRate),
    );
    wavs.push(encodeWav(pair, options.sampleRate, options.bits));
    onProgress((track + 1) / tracks);
  }

  const base = safeFileName(name, 'bespokesynth-export');
  if (options.stems.length === 0) return { bytes: wavs[0], fileName: `${base}.wav` };
  const entries = wavs.map((data, track) => ({
    name: track === 0 ? 'master.wav' : stemEntryName(track - 1, options.stems[track - 1].name),
    data,
  }));
  return { bytes: buildZip(entries), fileName: `${base}-stems.zip` };
}
