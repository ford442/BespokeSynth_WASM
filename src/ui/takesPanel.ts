import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { formatTakeTime, type TakeRecorder } from '../recording/takeRecorder';
import { loadTakeIntoSampler } from '../recording/takeSampler';
import {
  TAKE_DRAG_TYPE,
  TAKE_MIDI_FILE,
  deleteTake,
  listTakes,
  readTakeFile,
  takeDownloadName,
  type TakeDragPayload,
  type TakeFileInfo,
  type TakeInfo,
} from '../recording/takeStore';

export interface TakesPanelOptions {
  recorder: TakeRecorder;
  getModule: () => BespokeSynthModule | null;
  notify: (message: string, durationMs?: number) => void;
}

export interface TakesPanelHandle {
  /** Re-reads the takes when the panel is open (after a take was saved). */
  refresh(): Promise<void>;
}

function saveBlob(blob: Blob, name: string): void {
  const url = URL.createObjectURL(blob);
  const link = document.createElement('a');
  link.href = url;
  link.download = name;
  document.body.appendChild(link);
  link.click();
  link.remove();
  window.setTimeout(() => URL.revokeObjectURL(url), 10000);
}

function button(label: string, title: string, onClick: () => void): HTMLButtonElement {
  const element = document.createElement('button');
  element.type = 'button';
  element.className = 'btn takes-action';
  element.textContent = label;
  element.title = title;
  element.addEventListener('click', (event) => {
    event.stopPropagation();
    onClick();
  });
  return element;
}

function describeTake(take: TakeInfo): string {
  const parts = [formatTakeTime(take.seconds)];
  const stems = take.files.filter((file) => file.kind === 'stem').length;
  if (stems > 0) parts.push(`${stems} stem${stems === 1 ? '' : 's'}`);
  if (take.extraFiles.includes(TAKE_MIDI_FILE)) parts.push(`MIDI${take.midiNotes > 0 ? ` (${take.midiNotes} notes)` : ''}`);
  if (take.sampleRate > 0) parts.push(`${(take.sampleRate / 1000).toFixed(1)} kHz`);
  if (!take.complete) parts.push('incomplete');
  return parts.join(' · ');
}

/**
 * Header Rec button and Takes popover. Rec starts Play and a take; the button shows the time and
 * stops it again (header Stop does too). The popover lists saved takes: download a WAV or the MIDI
 * file, load a WAV into a Sampler, drag it onto the canvas, or delete the take.
 */
export function setupTakesPanel(headerControls: Element, options: TakesPanelOptions): TakesPanelHandle {
  const { recorder, notify } = options;

  const recordButton = document.createElement('button');
  recordButton.id = 'recordBtn';
  recordButton.type = 'button';
  recordButton.className = 'btn record-btn';
  recordButton.setAttribute('aria-pressed', 'false');

  const wrap = document.createElement('div');
  wrap.className = 'midi-control takes-panel';

  const takesButton = document.createElement('button');
  takesButton.id = 'takesBtn';
  takesButton.type = 'button';
  takesButton.className = 'btn';
  takesButton.textContent = 'Takes';
  takesButton.title = 'Recorded takes: download, load into a Sampler, or delete';
  takesButton.setAttribute('aria-haspopup', 'true');
  takesButton.setAttribute('aria-expanded', 'false');

  const popover = document.createElement('div');
  popover.id = 'takesPanel';
  popover.className = 'midi-popover takes-popover';
  popover.hidden = true;
  popover.setAttribute('role', 'dialog');
  popover.setAttribute('aria-label', 'Recorded takes');

  const renderRecordButton = (): void => {
    const state = recorder.state;
    const recording = state === 'recording';
    recordButton.classList.toggle('recording', recording);
    recordButton.setAttribute('aria-pressed', String(recording));
    recordButton.disabled = state === 'starting' || state === 'stopping';
    if (state === 'recording') {
      recordButton.textContent = `■ ${formatTakeTime(recorder.elapsedSeconds())}`;
      recordButton.title = 'Stop recording and save the take';
    } else if (state === 'stopping') {
      recordButton.textContent = 'Saving…';
    } else if (state === 'starting') {
      recordButton.textContent = '● …';
    } else {
      recordButton.textContent = '● Rec';
      recordButton.title =
        'Record what plays into a take: the master, every armed stem (right-click a module, Arm stem) and the notes played as MIDI';
    }
    recordButton.dataset.state = state;
  };

  const setOpen = (open: boolean): void => {
    popover.hidden = !open;
    takesButton.setAttribute('aria-expanded', String(open));
  };

  const download = async (take: TakeInfo, file: string, label: string, extension: string): Promise<void> => {
    const blob = await readTakeFile(take.id, file);
    if (!blob) {
      notify('That take file is gone');
      return;
    }
    saveBlob(blob, takeDownloadName(take, label, extension));
  };

  const toSampler = async (take: TakeInfo, file: TakeFileInfo): Promise<void> => {
    const module = options.getModule();
    if (!module) return;
    const result = await loadTakeIntoSampler(module, take.id, file.file, takeDownloadName(take, file.label, 'wav'));
    notify(result.message, result.ok ? undefined : 6000);
  };

  const fileRow = (take: TakeInfo, file: TakeFileInfo): HTMLLIElement => {
    const row = document.createElement('li');
    row.className = 'takes-file';
    row.dataset.file = file.file;
    row.draggable = true;
    row.title = 'Drag onto the canvas: onto a Sampler to load it there, anywhere else for a new Sampler';
    row.addEventListener('dragstart', (event) => {
      const payload: TakeDragPayload = { takeId: take.id, file: file.file, label: takeDownloadName(take, file.label, 'wav') };
      event.dataTransfer?.setData(TAKE_DRAG_TYPE, JSON.stringify(payload));
      if (event.dataTransfer) event.dataTransfer.effectAllowed = 'copy';
    });
    const label = document.createElement('span');
    label.className = 'takes-file-label';
    label.textContent = file.kind === 'master' ? 'Master' : `Stem: ${file.label}`;
    row.append(
      label,
      button('WAV', `Download ${file.label} as a 32-bit float WAV`, () => void download(take, file.file, file.label, 'wav')),
      button('→ Sampler', `Load ${file.label} into a Sampler`, () => void toSampler(take, file)),
    );
    return row;
  };

  const takeItem = (take: TakeInfo): HTMLLIElement => {
    const item = document.createElement('li');
    item.className = 'takes-item';
    item.dataset.take = take.id;

    const head = document.createElement('div');
    head.className = 'takes-item-head';
    const title = document.createElement('span');
    title.className = 'takes-item-title';
    title.textContent = take.name;
    const remove = button('Delete', `Delete ${take.name}`, () => {
      if (!window.confirm(`Delete ${take.name}?`)) return;
      void deleteTake(take.id).then((ok) => {
        notify(ok ? `Deleted ${take.name}` : 'Could not delete the take');
        void render();
      });
    });
    remove.classList.add('takes-delete');
    head.append(title, remove);

    const meta = document.createElement('div');
    meta.className = 'takes-item-meta';
    meta.textContent = describeTake(take);
    if (take.droppedFrames > 0 && take.sampleRate > 0) {
      meta.textContent += ` · ${Math.round((take.droppedFrames / take.sampleRate) * 1000)} ms lost`;
    }

    const files = document.createElement('ul');
    files.className = 'takes-files';
    for (const file of take.files) files.appendChild(fileRow(take, file));
    if (take.extraFiles.includes(TAKE_MIDI_FILE)) {
      const row = document.createElement('li');
      row.className = 'takes-file takes-file--midi';
      row.dataset.file = TAKE_MIDI_FILE;
      const label = document.createElement('span');
      label.className = 'takes-file-label';
      label.textContent = 'MIDI';
      row.append(label, button('.mid', 'Download the notes played as a Standard MIDI File', () => void download(take, TAKE_MIDI_FILE, 'MIDI', 'mid')));
      files.appendChild(row);
    }
    item.append(head, meta, files);
    return item;
  };

  let renderSerial = 0;
  const render = async (): Promise<void> => {
    const serial = ++renderSerial;
    const takes = await listTakes(recorder.activeTakeId());
    if (serial !== renderSerial) return;
    const hint = document.createElement('div');
    hint.className = 'midi-popover-hint';
    hint.textContent =
      takes.length === 0
        ? 'No takes yet. Press Rec to record what plays. Right-click a module and choose Arm stem to record it on its own.'
        : 'Drag a file onto the canvas to load it into a Sampler. Right-click a module, Arm stem, to record it on its own.';
    if (takes.length === 0) {
      popover.replaceChildren(hint);
      return;
    }
    const list = document.createElement('ul');
    list.className = 'takes-list';
    for (const take of takes) list.appendChild(takeItem(take));
    popover.replaceChildren(hint, list);
  };

  recordButton.addEventListener('click', () => {
    void recorder.toggle();
  });
  recorder.onChange(renderRecordButton);
  renderRecordButton();

  takesButton.addEventListener('click', (event) => {
    event.stopPropagation();
    if (!popover.hidden) {
      setOpen(false);
      return;
    }
    setOpen(true);
    void render();
  });
  document.addEventListener('click', (event) => {
    if (!wrap.contains(event.target as Node)) setOpen(false);
  });
  popover.addEventListener('keydown', (event) => {
    if (event.key === 'Escape') {
      setOpen(false);
      takesButton.focus();
    }
  });

  wrap.append(takesButton, popover);
  headerControls.append(recordButton, wrap);

  return {
    refresh: () => (popover.hidden ? Promise.resolve() : render()),
  };
}
