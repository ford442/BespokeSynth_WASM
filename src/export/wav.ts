/** WAV encoding for exports: 16-bit and 24-bit PCM, or 32-bit IEEE float, interleaved. */

export type WavBits = 16 | 24 | 32;

const HEADER_BYTES = 44;

function writeTag(view: DataView, offset: number, tag: string): void {
  for (let i = 0; i < 4; i += 1) view.setUint8(offset + i, tag.charCodeAt(i));
}

/** `channels` are equal-length planes. Integer formats clip to ±1, like the engine's WAV writer. */
export function encodeWav(channels: readonly Float32Array[], sampleRate: number, bits: WavBits): Uint8Array<ArrayBuffer> {
  const channelCount = channels.length;
  const frames = channels[0]?.length ?? 0;
  const bytesPerSample = bits / 8;
  const dataBytes = frames * channelCount * bytesPerSample;
  // RIFF chunks are padded to an even size (odd with 24-bit mono and an odd frame count).
  const bytes = new Uint8Array(HEADER_BYTES + dataBytes + (dataBytes & 1));
  const view = new DataView(bytes.buffer);
  writeTag(view, 0, 'RIFF');
  view.setUint32(4, bytes.length - 8, true);
  writeTag(view, 8, 'WAVE');
  writeTag(view, 12, 'fmt ');
  view.setUint32(16, 16, true);
  view.setUint16(20, bits === 32 ? 3 : 1, true); // IEEE float or PCM
  view.setUint16(22, channelCount, true);
  view.setUint32(24, sampleRate, true);
  view.setUint32(28, sampleRate * channelCount * bytesPerSample, true);
  view.setUint16(32, channelCount * bytesPerSample, true);
  view.setUint16(34, bits, true);
  writeTag(view, 36, 'data');
  view.setUint32(40, dataBytes, true);

  let offset = HEADER_BYTES;
  for (let frame = 0; frame < frames; frame += 1) {
    for (let channel = 0; channel < channelCount; channel += 1) {
      const value = channels[channel][frame];
      if (bits === 32) {
        view.setFloat32(offset, value, true);
      } else {
        const clamped = Math.max(-1, Math.min(1, value));
        if (bits === 16) {
          view.setInt16(offset, Math.round(clamped * 32767), true);
        } else {
          const sample = Math.round(clamped * 8388607);
          view.setUint8(offset, sample & 0xff);
          view.setUint8(offset + 1, (sample >> 8) & 0xff);
          view.setUint8(offset + 2, (sample >> 16) & 0xff);
        }
      }
      offset += bytesPerSample;
    }
  }
  return bytes;
}
