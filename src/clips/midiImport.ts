/**
 * Brings a .mid file into the patch: read it, ask about its tempo, add its clips to the canvas as
 * one undo step and say what was left out.
 */

import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { withCStrings } from '../app/wasmStrings';
import { MAX_CLIP_NOTES, MAX_IMPORTED_CLIPS, MAX_MIDI_BYTES, clipsToPatchJson, readMidiFile, type MidiFileContents } from './midiReader';

/** The Transport's own range (TransportModuleAdapter.cpp). */
const MIN_BPM = 20;
const MAX_BPM = 400;

export function isMidiFile(name: string): boolean {
  return /\.(mid|midi|smf)$/i.test(name);
}

/** What the tempo question is asked about. */
export interface TempoQuestion {
  fileName: string;
  clips: number;
  notes: number;
  /** The file's tempo and the patch's. */
  bpm: number;
  current: number;
  changesTempo: boolean;
}

/** Take the file's tempo, keep the patch's, or import nothing. */
export type TempoAnswer = 'file' | 'keep' | 'cancel';

export interface MidiImportOptions {
  getModule: () => BespokeSynthModule | null;
  notify: (message: string, durationMs?: number) => void;
  askTempo: (question: TempoQuestion) => Promise<TempoAnswer>;
}

/** A tempo for people: at most two decimals. */
export function formatBpm(bpm: number): string {
  return String(Math.round(bpm * 100) / 100);
}

const count = (n: number, one: string): string => `${n.toLocaleString('en-US')} ${one}${n === 1 ? '' : 's'}`;

/** What to tell the user after an import of `added` clips. */
export function importMessage(fileName: string, file: MidiFileContents, added: number): string {
  const parts = [`Imported ${count(added, 'clip')} from ${fileName}. Cable ${added === 1 ? 'it' : 'them'} to a synth to hear ${added === 1 ? 'it' : 'them'}.`];
  if (file.droppedClips > 0) parts.push(`${count(file.droppedClips, 'more track')} did not fit (at most ${MAX_IMPORTED_CLIPS} clips).`);
  if (file.droppedNotes > 0) {
    parts.push(`${count(file.droppedNotes, 'note')} left out: a clip holds ${MAX_CLIP_NOTES.toLocaleString('en-US')}.`);
  }
  if (file.damaged) parts.push('The file is damaged; what could be read was imported.');
  return parts.join(' ');
}

/**
 * Imports `file` with its clips centred on `at` (canvas CSS pixels; the middle of the view without
 * it). Resolves to the number of clips added. Never rejects: whatever is wrong with the file is told
 * to the user.
 */
export async function importMidiFile(
  file: Pick<File, 'name' | 'size' | 'arrayBuffer'>,
  options: MidiImportOptions,
  at: { x: number; y: number } = { x: -1, y: -1 },
): Promise<number> {
  const refuse = (error: string): number => {
    options.notify(`Could not import ${file.name}: ${error}`, 6000);
    return 0;
  };
  if (file.size > MAX_MIDI_BYTES) return refuse('the file is too large');
  let bytes: Uint8Array;
  try {
    bytes = new Uint8Array(await file.arrayBuffer());
  } catch {
    return refuse('it could not be read');
  }
  const read = readMidiFile(bytes, file.name.replace(/\.[^.]*$/, '') || 'MIDI');
  if (!read.ok) return refuse(read.error);

  const contents = read.file;
  let bpm = 0; // keeps the patch's tempo
  if (contents.bpm !== null) {
    const wanted = Math.min(MAX_BPM, Math.max(MIN_BPM, contents.bpm));
    const current = options.getModule()?._bespoke_get_tempo() ?? 120;
    // A MIDI tempo is whole microseconds per beat: 120.0001 is 120.
    if (Math.abs(wanted - current) > 0.005) {
      const answer = await options.askTempo({
        fileName: file.name,
        clips: contents.clips.length,
        notes: contents.clips.reduce((sum, clip) => sum + clip.notes.length, 0),
        bpm: wanted,
        current,
        changesTempo: contents.changesTempo,
      });
      if (answer === 'cancel') return 0;
      if (answer === 'file') bpm = wanted;
    }
  }

  // The question may have been open for a while: the module can be a new one.
  const module = options.getModule();
  if (!module) return 0;
  const added = withCStrings(module, [clipsToPatchJson(contents.clips)], (ptr) =>
    module._bespoke_import_note_clips(ptr, at.x, at.y, bpm),
  );
  if (added === 0) return refuse('its notes could not be used');
  const partial = contents.droppedClips > 0 || contents.droppedNotes > 0 || contents.damaged;
  options.notify(importMessage(file.name, contents, added), partial ? 10000 : 6000);
  return added;
}
