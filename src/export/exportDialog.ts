/**
 * File > Export audio: length, tail, format and stems, then a render in a Worker with progress and
 * Cancel. The patch keeps playing and the page stays usable meanwhile.
 */

import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { versionedAssetUrl } from '../app/assetUrl';
import { readOutline, type OutlineModule } from '../app/outline';
import { compileWorkletEngine } from '../audio/workletEngineBackend';
import { readArmedStems } from '../recording/takeRecorder';
import { toArrayBuffer } from '../samples/bytes';
import { exportSampleRate } from '../samples/exportRate';
import { createDialog } from '../ui/popups';
import { collectExportSource } from './collect';
import { exportProblem, lengthSeconds, MAX_EXPORT_STEMS, type ExportOptions, type ExportStem } from './plan';
import type { ExportPhase, ExportReply, ExportRequest } from './protocol';
import type { WavBits } from './wav';

export interface ExportDialogOptions {
  getModule: () => BespokeSynthModule | null;
  getPatchName: () => string;
  notify: (message: string) => void;
}

export interface ExportDialogHandle {
  open(returnFocus: HTMLElement): void;
}

const RATES = [44100, 48000, 88200, 96000];
const PHASE_LABEL: Record<ExportPhase, string> = {
  render: 'Rendering',
  tail: 'Rendering the tail',
  encode: 'Writing the file',
};

function element<K extends keyof HTMLElementTagNameMap>(tag: K, props: Partial<HTMLElementTagNameMap[K]> = {}): HTMLElementTagNameMap[K] {
  return Object.assign(document.createElement(tag), props);
}

function row(label: string, control: HTMLElement): HTMLDivElement {
  const wrapper = element('div', { className: 'settings-row' });
  const caption = element('label', { textContent: label, htmlFor: control.id });
  wrapper.append(caption, control);
  return wrapper;
}

function select(id: string, options: Array<[value: string, label: string]>): HTMLSelectElement {
  const node = element('select', { id, className: 'renderer-select' });
  for (const [value, label] of options) node.append(element('option', { value, textContent: label }));
  return node;
}

function checkbox(id: string, checked: boolean): HTMLInputElement {
  return element('input', { id, type: 'checkbox', checked });
}

export function createExportDialog(options: ExportDialogOptions): ExportDialogHandle {
  const dialog = createDialog('exportDialog', 'Export audio');

  const length = element('input', { id: 'exportLength', type: 'number', min: '0.1', step: 'any', value: '8' });
  length.className = 'renderer-select export-number';
  const unit = select('exportUnit', [['bars', 'bars'], ['seconds', 'seconds']]);
  const lengthGroup = element('div', { className: 'export-length' });
  unit.setAttribute('aria-label', 'Length unit');
  lengthGroup.append(length, unit);
  const lengthRow = element('div', { className: 'settings-row' });
  lengthRow.append(element('label', { textContent: 'Length', htmlFor: length.id }), lengthGroup);
  const summary = element('p', { id: 'exportSummary', className: 'export-note' });

  const tail = checkbox('exportTail', true);
  const bits = select('exportBits', [['16', '16-bit'], ['24', '24-bit'], ['32', '32-bit float']]);
  bits.value = '32';
  const rate = select('exportRate', []);
  const normalize = checkbox('exportNormalize', false);
  const content = select('exportContent', [['master', 'Master mix'], ['stems', 'Master and stems (.zip)']]);
  const stemSet = element('fieldset', { id: 'exportStems', className: 'export-stems', hidden: true });

  const progress = element('progress', { id: 'exportProgress', max: 1, value: 0, hidden: true });
  progress.setAttribute('aria-label', 'Export progress');
  const status = element('p', { id: 'exportStatus', className: 'export-note' });
  status.setAttribute('role', 'status');

  const start = element('button', { id: 'exportStartBtn', type: 'button', className: 'btn', textContent: 'Export' });
  const cancel = element('button', { id: 'exportCancelBtn', type: 'button', className: 'btn', textContent: 'Cancel', hidden: true });
  const actions = element('div', { className: 'app-dialog-actions' });
  actions.append(start, cancel);

  const form = element('div', { className: 'export-form' });
  form.append(
    lengthRow,
    summary,
    row('Add the tail until silent', tail),
    row('Format', bits),
    row('Sample rate', rate),
    row('Normalize to -1 dBFS', normalize),
    row('Contents', content),
    stemSet,
  );
  dialog.body.append(form, progress, status, actions);

  let worker: Worker | null = null;
  /** Bumped by every start and cancel, so a cancelled export that is still preparing gives up. */
  let generation = 0;
  let engineRate = 48000;
  let bpm = 120;
  let stems: OutlineModule[] = [];
  const chosenStems = new Set<number>();

  const readOptions = (): ExportOptions => ({
    length: { unit: unit.value === 'seconds' ? 'seconds' : 'bars', value: Number(length.value) },
    tail: tail.checked,
    bits: Number(bits.value) as WavBits,
    sampleRate: Number(rate.value) || engineRate,
    normalize: normalize.checked,
    stems:
      content.value === 'stems'
        ? stems.filter((stem) => chosenStems.has(stem.id)).map(({ id, name }): ExportStem => ({ id, name }))
        : [],
  });

  const refresh = (): void => {
    const request = readOptions();
    stemSet.hidden = content.value !== 'stems';
    const problem =
      content.value === 'stems' && request.stems.length === 0
        ? 'Choose at least one stem.'
        : exportProblem(request, bpm, engineRate);
    const seconds = lengthSeconds(request.length, bpm);
    summary.textContent =
      problem ?? (request.length.unit === 'bars' ? `${seconds.toFixed(1)} s at ${Math.round(bpm)} BPM` : '');
    start.disabled = worker !== null || problem !== null;
    for (const box of stemSet.querySelectorAll('input')) {
      box.disabled = !box.checked && chosenStems.size >= MAX_EXPORT_STEMS;
    }
  };

  const fillStems = (): void => {
    const legend = element('legend', { textContent: `Stems (up to ${MAX_EXPORT_STEMS})` });
    stemSet.replaceChildren(legend);
    for (const stem of stems) {
      const box = checkbox(`exportStem${stem.id}`, chosenStems.has(stem.id));
      box.addEventListener('change', () => {
        if (box.checked) chosenStems.add(stem.id);
        else chosenStems.delete(stem.id);
        refresh();
      });
      stemSet.append(row(`${stem.name} (#${stem.id})`, box));
    }
  };

  const setBusy = (busy: boolean): void => {
    for (const control of form.querySelectorAll<HTMLInputElement | HTMLSelectElement>('input, select')) {
      control.disabled = busy;
    }
    progress.hidden = !busy;
    cancel.hidden = !busy;
    if (!busy) progress.value = 0;
    refresh();
  };

  const stop = (): void => {
    generation += 1;
    worker?.terminate();
    worker = null;
  };

  const finish = (message: string): void => {
    stop();
    setBusy(false);
    status.textContent = message;
  };

  const download = (bytes: Uint8Array, fileName: string): void => {
    const type = fileName.endsWith('.zip') ? 'application/zip' : 'audio/wav';
    const url = URL.createObjectURL(new Blob([toArrayBuffer(bytes)], { type }));
    const link = element('a', { href: url, download: fileName });
    link.click();
    // Revoked later: some browsers read the URL after click() returns.
    window.setTimeout(() => URL.revokeObjectURL(url), 30_000);
  };

  const run = async (): Promise<void> => {
    const module = options.getModule();
    if (!module) return;
    const request = readOptions();
    stop();
    const mine = generation;
    start.disabled = true;
    status.textContent = 'Preparing…';
    try {
      // Busy before the first await, so a second press cannot start a second export.
      const pending = new Worker(new URL('./exportWorker.ts', import.meta.url));
      worker = pending;
      setBusy(true);
      cancel.focus();
      const wasmModule = await compileWorkletEngine();
      if (mine !== generation) return;
      // Copied now, so edits made while the engine compiled are in the file.
      const source = collectExportSource(module, readOutline(module));
      pending.onmessage = (event: MessageEvent<ExportReply>) => {
        if (mine !== generation) return;
        const reply = event.data;
        if (reply.type === 'progress') {
          progress.value = Math.max(0, Math.min(1, reply.fraction));
          const text = `${PHASE_LABEL[reply.phase]}…`;
          // Only on a change: the status is a live region.
          if (status.textContent !== text) status.textContent = text;
        } else if (reply.type === 'done') {
          download(reply.bytes, reply.fileName);
          const faded = reply.stillSounding ? ' The patch was still sounding, so the end fades out.' : '';
          finish(`Exported ${reply.fileName} (${reply.seconds.toFixed(1)} s).${faded}`);
          options.notify(`Exported ${reply.fileName}`);
          start.focus();
        } else {
          finish(`Export failed: ${reply.message}`);
        }
      };
      pending.onerror = (event) => {
        if (mine === generation) finish(`Export failed: ${event.message || 'the render worker stopped'}`);
      };
      const message: ExportRequest = {
        type: 'render',
        wasmModule,
        glueUrl: versionedAssetUrl('wasm/BespokeSynthWASM_audio.js', window.location.href),
        wireAbi: module._bespoke_get_audio_wire_abi(),
        engineRate,
        bpm,
        snapshot: source.snapshot,
        samples: source.samples,
        loops: source.loops,
        name: options.getPatchName(),
        options: request,
      };
      pending.postMessage(message, [
        source.snapshot.buffer,
        ...source.samples.map((sample) => sample.pcm.buffer),
        ...source.loops.map((loop) => loop.pcm.buffer),
      ]);
    } catch (error) {
      if (mine === generation) finish(`Export failed: ${error instanceof Error ? error.message : String(error)}`);
    }
  };

  length.addEventListener('input', refresh);
  for (const control of [unit, tail, bits, rate, normalize, content]) control.addEventListener('change', refresh);
  start.addEventListener('click', () => void run());
  cancel.addEventListener('click', () => {
    finish('Export cancelled.');
    start.focus();
  });
  // Closing the dialog abandons the export: there would be nothing to show its progress or stop it.
  dialog.element.addEventListener('close', () => {
    if (worker) finish('Export cancelled.');
  });

  return {
    open: (returnFocus) => {
      const module = options.getModule();
      if (!module) return;
      engineRate = exportSampleRate(module);
      bpm = module._bespoke_get_tempo() || 120;
      const previousRate = rate.value;
      rate.replaceChildren(
        element('option', { value: String(engineRate), textContent: `${engineRate} Hz (engine)` }),
        ...RATES.filter((value) => value !== engineRate).map((value) =>
          element('option', { value: String(value), textContent: `${value} Hz` }),
        ),
      );
      if (RATES.includes(Number(previousRate))) rate.value = previousRate;

      stems = readOutline(module).filter((entry) => entry.audioOut);
      const armed = readArmedStems(module).map((stem) => stem.id);
      const present = new Set(stems.map((stem) => stem.id));
      for (const id of chosenStems) if (!present.has(id)) chosenStems.delete(id);
      if (chosenStems.size === 0) {
        const initial = armed.length > 0 ? armed : stems.map((stem) => stem.id);
        for (const id of initial.slice(0, MAX_EXPORT_STEMS)) if (present.has(id)) chosenStems.add(id);
      }
      fillStems();
      status.textContent = '';
      refresh();
      dialog.open(returnFocus);
    },
  };
}
