import {
  PATCH_DEFAULT_AUTOSAVE_NAME,
  PATCH_EMPTY_PLACEHOLDER,
  type PatchStore,
  type StoredPatch,
} from '../patchStorage';
import { DEFAULT_PATCH_NAME, type PatchSessionController } from '../patch/patchSession';
import { createDialog, type MenuItemSpec } from './popups';

export interface PatchPanelOptions {
  /** Where the working patch's name goes, in the header. */
  sessionContainer: Element;
  /** The File button: dialogs opened from its menu give focus back to it. */
  fileButton: HTMLElement;
  patches: PatchSessionController;
  storage: PatchStore;
  showPatchStatus: (message: string, durationMs?: number) => void;
  /** Picks a patch file from the computer and loads it; true when one was loaded. */
  onLoadFile: () => Promise<boolean>;
}

export interface PatchPanelBindings {
  refreshPatchList: () => Promise<StoredPatch[]>;
  /** The File menu's patch entries: New, Open, Save, Save as, Rename, Delete. */
  menuItems: MenuItemSpec[];
  /** The auto-save checkbox, for the Settings panel. */
  autoSaveRow: HTMLElement;
}

/**
 * The saved-patch controls: the name in the header, the File menu entries and the Open dialog.
 * Everything that changes the working patch goes through the controller, which owns the session
 * (which stored patch the work belongs to, and whether it has unsaved changes); this file only
 * draws buttons and asks for names.
 */
export function setupPatchPanel(options: PatchPanelOptions): PatchPanelBindings {
  const { patches, storage, showPatchStatus, fileButton } = options;
  const session = patches.session;

  const label = document.createElement('div');
  label.id = 'patchSessionLabel';
  label.className = 'patch-session-label';
  const labelName = document.createElement('span');
  labelName.className = 'patch-session-name';
  const dot = document.createElement('span');
  dot.className = 'patch-session-dot';
  dot.setAttribute('role', 'img');
  dot.setAttribute('aria-label', 'unsaved changes');
  dot.hidden = true;
  label.append(labelName, dot);
  options.sessionContainer.append(label);

  const button = (id: string, text: string, title: string): HTMLButtonElement => {
    const element = document.createElement('button');
    element.id = id;
    element.type = 'button';
    element.className = 'btn';
    element.textContent = text;
    element.title = title;
    return element;
  };

  // ---- the Open dialog ------------------------------------------------------------------------
  const dialog = createDialog('openPatchDialog', 'Open patch');
  const selectLabel = document.createElement('label');
  selectLabel.htmlFor = 'patchSelect';
  selectLabel.textContent = 'Saved in this browser';
  const select = document.createElement('select');
  select.id = 'patchSelect';
  select.className = 'renderer-select';
  select.size = 8;
  const open = button('openPatchBtn', 'Open', 'Open the selected saved patch');
  const renameSelected = button('renameSelectedPatchBtn', 'Rename…', 'Rename the selected saved patch');
  const removeSelected = button('deleteSelectedPatchBtn', 'Delete…', 'Delete the selected saved patch');
  const fromFile = button('loadPatchBtn', 'Open file from computer…', 'Load a patch file (.json, or a desktop .bsk)');
  const actions = document.createElement('div');
  actions.className = 'app-dialog-actions';
  actions.append(open, renameSelected, removeSelected);
  const fileActions = document.createElement('div');
  fileActions.className = 'app-dialog-actions app-dialog-actions--secondary';
  fileActions.append(fromFile);
  dialog.body.append(selectLabel, select, actions, fileActions);

  const auto = document.createElement('label');
  auto.className = 'autosave-toggle settings-row';
  const checkbox = document.createElement('input');
  checkbox.type = 'checkbox';
  checkbox.id = 'autosaveToggle';
  auto.append(document.createTextNode('Auto-save in this browser'), checkbox);

  const refresh = async (): Promise<StoredPatch[]> => {
    const stored = await storage.list();
    const previous = select.value;
    select.replaceChildren();
    if (stored.length === 0) {
      const placeholder = new Option(PATCH_EMPTY_PLACEHOLDER, '');
      placeholder.disabled = true;
      select.add(placeholder);
    } else {
      for (const patch of stored) select.add(new Option(patch.name, patch.id));
    }
    const wanted = [previous, session.id ?? ''].find((id) => id && stored.some((patch) => patch.id === id));
    select.value = wanted ?? stored.at(0)?.id ?? '';
    return stored;
  };

  session.subscribe((state) => {
    labelName.textContent = state.name;
    label.classList.toggle('unsaved', state.unsaved);
    dot.hidden = !state.unsaved;
    label.title = state.unsaved
      ? `${state.name}: unsaved changes`
      : state.id
        ? `${state.name}: saved in this browser`
        : `${state.name}: not saved in this browser`;
  });

  const save = async (): Promise<void> => {
    const name = window.prompt('Patch name', session.name);
    if (name === null) return;
    await patches.save(name);
    await refresh();
  };

  const saveAs = async (): Promise<void> => {
    const suggestion = session.id ? `${session.name} copy` : session.name;
    const name = window.prompt('Save a copy as', suggestion);
    if (name === null) return;
    await patches.saveAs(name);
    await refresh();
  };

  const rename = async (id: string | null): Promise<void> => {
    const stored = (await storage.list()).find((item) => item.id === id);
    if (!stored) {
      showPatchStatus('Select a saved patch to rename');
      return;
    }
    const name = window.prompt('Patch name', stored.name);
    if (name === null) return;
    await patches.rename(stored.id, name);
    await refresh();
  };

  const remove = async (id: string | null): Promise<void> => {
    const stored = (await storage.list()).find((item) => item.id === id);
    if (!stored) {
      showPatchStatus('Select a saved patch to delete');
      return;
    }
    if (!window.confirm(`Delete "${stored.name}" from this browser?`)) return;
    await patches.remove(stored.id, stored.name);
    await refresh();
  };

  const openSelected = async (): Promise<void> => {
    if (!select.value) {
      showPatchStatus('Select a saved patch to open');
      return;
    }
    if (await patches.loadStored(select.value)) dialog.close();
    await refresh();
  };

  open.addEventListener('click', () => void openSelected());
  select.addEventListener('dblclick', () => void openSelected());
  select.addEventListener('keydown', (event) => {
    if (event.key !== 'Enter') return;
    event.preventDefault();
    void openSelected();
  });
  renameSelected.addEventListener('click', () => void rename(select.value));
  removeSelected.addEventListener('click', () => void remove(select.value));
  fromFile.addEventListener('click', () => {
    void options.onLoadFile().then((loaded) => {
      if (loaded) dialog.close();
    });
  });

  checkbox.addEventListener('change', () => {
    patches.setAutoSave(checkbox.checked);
    if (!checkbox.checked) return;
    // Ask for a name here, in the click that enabled auto-save, never from the timer.
    if (!session.id && session.name === DEFAULT_PATCH_NAME) {
      const prompted = window.prompt('Name your auto-save', PATCH_DEFAULT_AUTOSAVE_NAME);
      if (prompted !== null && prompted.trim()) session.rename(prompted);
    }
    showPatchStatus('Auto-save enabled');
  });

  const menuItems: MenuItemSpec[] = [
    { id: 'newPatchBtn', label: 'New', title: 'Start over with an empty patch', onSelect: () => void patches.newPatch() },
    {
      id: 'loadBrowserBtn',
      label: 'Open…',
      title: 'Open a patch saved in this browser or a patch file',
      onSelect: () => {
        void refresh().then(() => {
          dialog.open(fileButton);
          select.focus();
        });
      },
    },
    {
      id: 'saveBrowserBtn',
      label: 'Save',
      title: 'Save in this browser (back to the same patch when it has one)',
      onSelect: () => void save(),
    },
    { id: 'saveAsBtn', label: 'Save as…', title: 'Save a copy under a new name', onSelect: () => void saveAs() },
    {
      id: 'renamePatchBtn',
      label: 'Rename…',
      title: 'Rename the open patch (once it is saved in this browser)',
      disabled: () => !session.id,
      onSelect: () => void rename(session.id),
    },
    {
      id: 'deletePatchBtn',
      label: 'Delete…',
      title: 'Delete the open patch from this browser (the open work stays)',
      disabled: () => !session.id,
      onSelect: () => void remove(session.id),
    },
  ];

  void refresh();

  return { refreshPatchList: refresh, menuItems, autoSaveRow: auto };
}

export function createPatchStatusHelpers(): {
  showPatchStatus: (message: string, durationMs?: number) => void;
  patchStatusTimerRef: { current: number | null };
} {
  const patchStatusTimerRef: { current: number | null } = { current: null };

  // In the page before the first message: a live region added with its text is often not read.
  const ensureToast = (): HTMLElement => {
    const existing = document.getElementById('patch-status-toast');
    if (existing) return existing;
    const toast = document.createElement('div');
    toast.id = 'patch-status-toast';
    toast.className = 'patch-status-toast';
    toast.setAttribute('role', 'status');
    toast.setAttribute('aria-live', 'polite');
    document.body.appendChild(toast);
    return toast;
  };
  if (typeof document !== 'undefined') ensureToast();

  const showPatchStatus = (message: string, durationMs = 3200): void => {
    const toast = ensureToast();
    toast.textContent = message;
    toast.classList.add('visible');
    if (patchStatusTimerRef.current !== null) window.clearTimeout(patchStatusTimerRef.current);
    patchStatusTimerRef.current = window.setTimeout(() => {
      toast.classList.remove('visible');
      patchStatusTimerRef.current = null;
    }, durationMs);
  };

  return { showPatchStatus, patchStatusTimerRef };
}

export { PATCH_DEFAULT_AUTOSAVE_NAME };
