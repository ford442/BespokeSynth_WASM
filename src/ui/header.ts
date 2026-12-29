import type { LiveInstrument } from '../app/liveInstrument';
import type { MicController } from '../audio/micController';
import type { PatchSessionController } from '../patch/patchSession';
import type { PatchStore, StoredPatch } from '../patchStorage';
import type { TakeRecorder } from '../recording/takeRecorder';
import type { WorkletEngineBackend } from '../audio/workletEngineBackend';
import { setupDemoGallery } from './demoGallery';
import { setupMidiPanel } from './midiPanel';
import { setupPatchPanel } from './patchPanel';
import { createMenuButton, createPanel, type MenuItemSpec } from './popups';
import { createAdvancedSettings, type AdvancedSettingsOptions } from './rendererPanel';
import { createAppearanceSettings } from './appearancePanel';
import { setupScriptPanel, type ScriptPanelHandle } from './scriptPanel';
import { setupTakesPanel, type TakesPanelHandle } from './takesPanel';
import { setupTouchKeyboard } from './touchKeyboard';

export interface HeaderOptions extends AdvancedSettingsOptions {
  live: LiveInstrument;
  mic: MicController;
  patches: PatchSessionController;
  patchStorage: PatchStore;
  recorder: TakeRecorder;
  runningEngine: () => WorkletEngineBackend | null;
  notify: (message: string, durationMs?: number) => void;
  onToggleMic: () => void;
  onImportSample: () => void;
  /** Picks a MIDI file and adds its clips; `returnFocus` is where a dialog puts the focus afterwards. */
  onImportMidi: (returnFocus: HTMLElement) => void;
  onSharePatch: () => void;
  onDownloadPatch: () => void;
  onLoadPatchFile: () => Promise<boolean>;
  /** Exports the patch as audio; `returnFocus` is where a dialog puts the focus afterwards. */
  onExportAudio: (returnFocus: HTMLElement) => void;
  /** Opens the performance view; `returnFocus` is where closing it puts the focus. */
  onPerformanceView: (returnFocus: HTMLElement) => void;
}

export interface HeaderHandle {
  refreshPatchList: () => Promise<StoredPatch[]>;
  scriptPanel: ScriptPanelHandle | null;
  takesPanel: TakesPanelHandle;
}

function element(id: string): HTMLElement {
  const found = document.getElementById(id);
  if (!found) throw new Error(`The page is missing #${id}`);
  return found;
}

function headerButton(id: string, glyph: string, label: string, onClick: () => void): HTMLButtonElement {
  const button = document.createElement('button');
  button.id = id;
  button.type = 'button';
  button.className = 'btn';
  button.textContent = glyph;
  button.setAttribute('aria-label', label);
  button.addEventListener('click', onClick);
  return button;
}

function section(title: string, ...children: Element[]): HTMLElement {
  const wrap = document.createElement('section');
  wrap.className = 'settings-section';
  const heading = document.createElement('h2');
  heading.textContent = title;
  wrap.append(heading, ...children);
  return wrap;
}

function createMicButton(mic: MicController, onToggle: () => void): HTMLButtonElement {
  const button = document.createElement('button');
  button.id = 'inputCaptureBtn';
  button.type = 'button';
  button.className = 'btn';
  button.title = 'Capture microphone input for the Input module and the looper';
  button.addEventListener('click', onToggle);
  mic.onChange((state) => {
    button.setAttribute('aria-pressed', String(state === 'on'));
    button.textContent = state === 'on' ? 'Microphone: on' : state === 'starting' ? 'Microphone: starting…' : 'Microphone: off';
  });
  return button;
}

/**
 * The header: one row holding transport and Rec, the patch name and audio status, undo/redo, and
 * the File menu and Settings panel that hold everything else.
 */
export function setupHeader(options: HeaderOptions): HeaderHandle {
  const header = element('header');
  const transport = element('headerTransport');
  const sessionContainer = element('headerSession');
  const history = element('headerHistory');
  const menus = element('headerMenus');
  const fileButton = element('fileMenuBtn') as HTMLButtonElement;
  const settingsButton = element('settingsBtn');
  const canvasContainer = document.getElementById('canvas-container');

  // Undo/redo mirror Ctrl+Z / Ctrl+Shift+Z for touch and mouse users.
  const undo = headerButton('undoBtn', '↶', 'Undo', () => options.getModule()?._bespoke_undo());
  undo.title = 'Undo (Ctrl+Z)';
  const redo = headerButton('redoBtn', '↷', 'Redo', () => options.getModule()?._bespoke_redo());
  redo.title = 'Redo (Ctrl+Shift+Z)';
  history.append(undo, redo);

  const patchPanel = setupPatchPanel({
    sessionContainer,
    fileButton,
    patches: options.patches,
    storage: options.patchStorage,
    showPatchStatus: options.notify,
    onLoadFile: options.onLoadPatchFile,
  });
  const takesPanel = setupTakesPanel(
    { transport, header, fileButton },
    { recorder: options.recorder, getModule: options.getModule, notify: options.notify },
  );
  const demos = setupDemoGallery(options.getModule, {
    showPatchStatus: options.notify,
    loadDemo: (title, json) => options.patches.loadDemo(title, json),
  });

  const fileItems: MenuItemSpec[] = [
    ...patchPanel.menuItems,
    {
      id: 'sampleBtn',
      label: 'Import sample or tuning…',
      title: 'Import WAV/FLAC/MP3, or a .scl/.kbm tuning for the Scale module',
      separatorBefore: true,
      onSelect: options.onImportSample,
    },
    {
      id: 'importMidiBtn',
      label: 'Import MIDI…',
      title: 'Add the tracks of a .mid file as note clips',
      onSelect: () => options.onImportMidi(fileButton),
    },
    { id: 'sharePatchBtn', label: 'Copy share link', title: 'Copy a URL that reloads this patch', onSelect: options.onSharePatch },
    { id: 'demoGalleryBtn', label: 'Demos…', title: 'Example patches', onSelect: () => demos.open(fileButton) },
    { id: 'takesBtn', label: 'Takes…', title: 'Recorded takes', onSelect: () => takesPanel.open() },
    {
      id: 'performanceViewBtn',
      label: 'Performance view (P)',
      title: 'Pinned controls, macros and snapshots on a full page for playing live',
      onSelect: () => options.onPerformanceView(fileButton),
    },
    {
      id: 'savePatchBtn',
      label: 'Download patch file',
      title: 'Save the patch as a JSON file',
      separatorBefore: true,
      onSelect: options.onDownloadPatch,
    },
    {
      id: 'exportWavBtn',
      label: 'Export audio…',
      title: 'Render the patch to WAV files',
      onSelect: () => options.onExportAudio(fileButton),
    },
  ];
  settingsButton.before(createMenuButton(fileButton, 'fileMenu', fileItems));

  const settings = document.createElement('div');
  settings.id = 'settingsPanel';
  settings.setAttribute('role', 'dialog');
  settings.setAttribute('aria-label', 'Settings');

  const midi = section('MIDI');
  setupMidiPanel(
    midi,
    options.getModule,
    options.live,
    canvasContainer ? setupTouchKeyboard(canvasContainer, options.live) : undefined,
  );

  const advanced = document.createElement('details');
  advanced.id = 'advancedSettings';
  advanced.className = 'settings-section';
  const summary = document.createElement('summary');
  summary.textContent = 'Advanced';
  advanced.append(summary, ...createAdvancedSettings(options));

  // The commit and date webpack wrote into the page (the header hides them on narrow windows).
  const version = document.createElement('div');
  version.id = 'buildInfo';
  version.className = 'midi-popover-hint';
  const label = header.querySelector<HTMLElement>('.version');
  const built = label?.dataset.buildDate;
  version.textContent = [label?.textContent.trim(), built && `built ${built}`].filter(Boolean).join(', ');

  settings.append(
    midi,
    section('Audio input', createMicButton(options.mic, options.onToggleMic)),
    section('Patches', patchPanel.autoSaveRow),
    section('Appearance', ...createAppearanceSettings(options.getModule)),
    advanced,
    version,
  );
  header.append(settings);
  createPanel(settings, { trigger: settingsButton, returnFocus: settingsButton });

  const scriptPanel = setupScriptPanel(menus, options.getModule, options.live, options.runningEngine);

  return { refreshPatchList: patchPanel.refreshPatchList, scriptPanel, takesPanel };
}
