/** The question a MIDI import asks before it changes the tempo. */

import { formatBpm, type TempoAnswer, type TempoQuestion } from '../clips/midiImport';
import { createDialog, type DialogHandle } from './popups';

export interface TempoDialogHandle {
  /** Asks; closing the dialog cancels the import. */
  ask(question: TempoQuestion, returnFocus?: HTMLElement | null): Promise<TempoAnswer>;
}

function button(id: string, onClick: () => void): HTMLButtonElement {
  const node = document.createElement('button');
  node.id = id;
  node.type = 'button';
  node.className = 'btn';
  node.addEventListener('click', onClick);
  return node;
}

export function createTempoDialog(): TempoDialogHandle {
  const dialog: DialogHandle = createDialog('midiImportDialog', 'Import MIDI');
  const summary = document.createElement('p');
  summary.id = 'midiImportSummary';
  summary.className = 'export-note';
  dialog.element.setAttribute('aria-describedby', summary.id);

  let answer: TempoAnswer = 'cancel';
  let settle: ((answer: TempoAnswer) => void) | null = null;
  const choose = (chosen: TempoAnswer): void => {
    answer = chosen;
    dialog.close();
  };
  const useFile = button('midiImportFileTempo', () => choose('file'));
  const keep = button('midiImportKeepTempo', () => choose('keep'));
  const actions = document.createElement('div');
  actions.className = 'app-dialog-actions';
  actions.append(useFile, keep);
  dialog.body.append(summary, actions);
  dialog.element.addEventListener('close', () => {
    settle?.(answer);
    settle = null;
  });

  return {
    ask: (question, returnFocus) => {
      // A second file dropped while the first one waits: the first is cancelled.
      settle?.('cancel');
      answer = 'cancel';
      const clips = question.clips === 1 ? '1 clip' : `${question.clips} clips`;
      const notes = `${question.notes.toLocaleString('en-US')} ${question.notes === 1 ? 'note' : 'notes'}`;
      summary.textContent =
        `${question.fileName} has ${clips} with ${notes}, written at ${formatBpm(question.bpm)} BPM. ` +
        `This patch plays at ${formatBpm(question.current)} BPM.` +
        (question.changesTempo ? ' The file changes tempo later on; the notes keep their beats and one tempo.' : '');
      useFile.textContent = `Set tempo to ${formatBpm(question.bpm)}`;
      keep.textContent = `Keep ${formatBpm(question.current)}`;
      return new Promise((resolve) => {
        settle = resolve;
        dialog.open(returnFocus);
        useFile.focus();
      });
    },
  };
}
