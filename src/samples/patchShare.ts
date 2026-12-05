import { toArrayBuffer } from './bytes';
import { MAX_PATCH_BYTES, validatePatchJson } from '../patchStorage';

/** A share fragment longer than this is refused before any decoding (base64 of ~2 MB deflated). */
export const MAX_SHARE_FRAGMENT_CHARS = 3 * 1024 * 1024;

const STATE_FORMAT = 'bespokesynth-wasm-state';

function toBase64Url(bytes: Uint8Array): string {
  let binary = '';
  for (let i = 0; i < bytes.length; i++) binary += String.fromCharCode(bytes[i]);
  return btoa(binary).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/g, '');
}

/** Throws on anything that is not base64url: `atob` alone accepts nothing odd but throws opaquely. */
function fromBase64Url(value: string): Uint8Array {
  if (!/^[A-Za-z0-9_-]*$/.test(value) || value.length % 4 === 1) throw new Error('not valid base64');
  const padded = value.replace(/-/g, '+').replace(/_/g, '/').padEnd(Math.ceil(value.length / 4) * 4, '=');
  const binary = atob(padded);
  const out = new Uint8Array(binary.length);
  for (let i = 0; i < binary.length; i++) out[i] = binary.charCodeAt(i);
  return out;
}

async function deflateBytes(bytes: Uint8Array): Promise<Uint8Array> {
  if (typeof CompressionStream === 'undefined') return bytes;
  const stream = new Blob([toArrayBuffer(bytes)]).stream().pipeThrough(new CompressionStream('deflate'));
  return new Uint8Array(await new Response(stream).arrayBuffer());
}

/**
 * Inflates at most `maxBytes`: a few kilobytes of deflate can expand a thousandfold, and a link
 * from a stranger must not be able to exhaust memory. Throws when the limit is exceeded.
 */
async function inflateBytes(bytes: Uint8Array, maxBytes: number): Promise<Uint8Array> {
  if (typeof DecompressionStream === 'undefined') throw new Error('this browser cannot decompress share links');
  const stream = new Blob([toArrayBuffer(bytes)]).stream().pipeThrough(new DecompressionStream('deflate'));
  const reader = stream.getReader();
  const chunks: Uint8Array[] = [];
  let total = 0;
  for (;;) {
    let chunk: ReadableStreamReadResult<Uint8Array>;
    try {
      chunk = await reader.read();
    } catch {
      throw new Error('the data is not a valid compressed patch');
    }
    const { done, value } = chunk;
    if (done) break;
    total += value.byteLength;
    if (total > maxBytes) {
      await reader.cancel().catch(() => undefined);
      throw new Error(`expands past the ${Math.round(maxBytes / (1024 * 1024))} MB limit`);
    }
    chunks.push(value);
  }
  const out = new Uint8Array(total);
  let offset = 0;
  for (const chunk of chunks) {
    out.set(chunk, offset);
    offset += chunk.byteLength;
  }
  return out;
}

export async function encodePatchFragment(json: string): Promise<string> {
  const compressed = await deflateBytes(new TextEncoder().encode(json));
  return `p=${toBase64Url(compressed)}`;
}

export type ShareDecodeResult =
  | { status: 'none' }
  | { status: 'ok'; json: string }
  | { status: 'invalid'; reason: string };

/**
 * Decodes the `#p=` payload and validates it: size caps before and after inflation, UTF-8, a JSON
 * object, and the WASM state format. Never throws; a bad link is `invalid` with a reason.
 */
export async function parsePatchFragment(hash: string): Promise<ShareDecodeResult> {
  const raw = hash.startsWith('#') ? hash.slice(1) : hash;
  const payload = new URLSearchParams(raw).get('p');
  if (!payload) return { status: 'none' };
  if (payload.length > MAX_SHARE_FRAGMENT_CHARS) return { status: 'invalid', reason: 'the link is too long' };
  try {
    const bytes = fromBase64Url(payload);
    // Links written without CompressionStream carry plain JSON, which starts with '{'; a zlib stream never does.
    const plain = bytes.length > 0 && bytes[0] === 0x7b;
    const inflated = plain ? bytes : await inflateBytes(bytes, MAX_PATCH_BYTES);
    if (inflated.byteLength > MAX_PATCH_BYTES) throw new Error('exceeds the 5 MB limit');
    const json = new TextDecoder('utf-8', { fatal: true }).decode(inflated);
    validatePatchJson(json);
    const format = (JSON.parse(json) as { format?: unknown }).format;
    if (format !== undefined && format !== STATE_FORMAT) throw new Error('not a BespokeSynth WASM patch');
    return { status: 'ok', json };
  } catch (error) {
    const reason = (error instanceof Error ? error.message : String(error)) || 'the link is damaged';
    return { status: 'invalid', reason };
  }
}

/** The patch JSON of a share fragment, or null when there is none or it is invalid. */
export async function decodePatchFragment(hash: string): Promise<string | null> {
  const result = await parsePatchFragment(hash);
  return result.status === 'ok' ? result.json : null;
}

export async function writeShareUrl(json: string): Promise<string> {
  const fragment = await encodePatchFragment(json);
  const url = new URL(window.location.href);
  url.hash = fragment;
  history.replaceState(null, '', url.toString());
  return url.toString();
}

/**
 * Removes the `#p=` payload from the address bar once it has been loaded. Otherwise a reload
 * would replace whatever the user did since with the shared patch again, and a copied address
 * would carry a stale patch.
 */
export function clearShareFragment(): void {
  const url = new URL(window.location.href);
  if (!new URLSearchParams(url.hash.replace(/^#/, '')).has('p')) return;
  url.hash = '';
  history.replaceState(null, '', url.toString());
}

export function readShareFragment(searchHash = window.location.hash): string {
  return searchHash;
}
