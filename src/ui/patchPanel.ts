import {
  PATCH_DEFAULT_AUTOSAVE_NAME,
  PATCH_EMPTY_PLACEHOLDER,
  type PatchStore,
  type StoredPatch,
} from '../patchStorage';
import { DEFAULT_PATCH_NAME, type PatchSessionController } from '../patch/patchSession';

export interface PatchPanelBindings {
  refreshPatchList: () => Promise<StoredPatch[]>;
}

/**
 * The header's saved-patch controls. Everything that changes the working patch goes through the
 * controller, which owns the session (which stored patch the work belongs to, and whether it has
 * unsaved changes); this file only draws buttons and asks for names.
 */
export function setupPatchPanel(
  controls: Element,
  patches: PatchSessionController,
  storage: PatchStore,
  showPatchStatus: (message: string, durationMs?: number) => void,
): PatchPanelBindings {
  const session = patches.session;

  const label = document.createElement('span');
  label.id = 'patchSessionLabel';
  label.className = 'patch-session-label';

  const select = document.createElement('select');
  select.id = 'patchSelect';
  select.className = 'renderer-select';
  select.title = 'Saved browser patches';
  const button = (id: string, text: string, title: string): HTMLButtonElement => {
    const element = document.createElement('button');
    element.id = id;
    element.className = 'btn';
    element.textContent = text;
    element.title = title;
    return element;
  };
  const newPatch = button('newPatchBtn', 'New', 'Start over with an empty patch');
  const save = button('saveBrowserBtn', 'Save browser', 'Save to this browser (back to the same patch when it has one)');
  const saveAs = button('saveAsBtn', 'Save as', 'Save a copy under a new name');
  const load = button('loadBrowserBtn', 'Load browser', 'Load the selected saved patch');
  const rename = button('renamePatchBtn', 'Rename', 'Rename the selected saved patch');
  const remove = button('deletePatchBtn', 'Delete', 'Delete the selected saved patch');
  const auto = document.createElement('label');
  auto.className = 'autosave-toggle';
  const checkbox = document.createElement('input');
  checkbox.type = 'checkbox';
  checkbox.id = 'autosaveToggle';
  auto.append(checkbox, document.createTextNode(' Auto-save'));

  const refresh = async (): Promise<StoredPatch[]> => {
    const stored = await storage.list();
    select.replaceChildren();
    if (stored.length === 0) {
      const placeholder = new Option(PATCH_EMPTY_PLACEHOLDER, '');
      placeholder.disabled = true;
      placeholder.selected = true;
      select.add(placeholder);
      select.value = '';
    } else {
      for (const patch of stored) select.add(new Option(patch.name, patch.id));
      select.value = session.id && stored.some((patch) => patch.id === session.id) ? session.id : '';
    }
    return stored;
  };

  session.subscribe((state) => {
    label.textContent = state.name;
    label.classList.toggle('unsaved', state.unsaved);
    label.title = state.unsaved
      ? `${state.name}: unsaved changes`
      : state.id
        ? `${state.name}: saved in this browser`
        : `${state.name}: not saved in this browser`;
    if (state.id && select.value !== state.id && [...select.options].some((o) => o.value === state.id)) {
      select.value = state.id;
    }
  });

  newPatch.addEventListener('click', () => void patches.newPatch());

  save.addEventListener('click', async () => {
    const name = window.prompt('Patch name', session.name);
    if (name === null) return;
    await patches.save(name);
    await refresh();
  });

  saveAs.addEventListener('click', async () => {
    const suggestion = session.id ? `${session.name} copy` : session.name;
    const name = window.prompt('Save a copy as', suggestion);
    if (name === null) return;
    await patches.saveAs(name);
    await refresh();
  });

  load.addEventListener('click', async () => {
    if (!select.value) {
      showPatchStatus('Select a saved patch to load');
      return;
    }
    await patches.loadStored(select.value);
    await refresh();
  });

  rename.addEventListener('click', async () => {
    const stored = (await storage.list()).find((item) => item.id === select.value);
    if (!stored) {
      showPatchStatus('Select a saved patch to rename');
      return;
    }
    const name = window.prompt('Patch name', stored.name);
    if (name === null) return;
    await patches.rename(stored.id, name);
    await refresh();
  });

  remove.addEventListener('click', async () => {
    if (!select.value) {
      showPatchStatus('Select a saved patch to delete');
      return;
    }
    const name = select.selectedOptions.item(0)?.textContent ?? 'patch';
    await patches.remove(select.value, name);
    await refresh();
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

  controls.append(label, select, newPatch, save, saveAs, load, rename, remove, auto);
  void refresh();

  return { refreshPatchList: refresh };
}

export function createPatchStatusHelpers(): {
  showPatchStatus: (message: string, durationMs?: number) => void;
  patchStatusTimerRef: { current: number | null };
} {
  const patchStatusTimerRef: { current: number | null } = { current: null };

  const showPatchStatus = (message: string, durationMs = 3200): void => {
    let toast = document.getElementById('patch-status-toast');
    if (!toast) {
      toast = document.createElement('div');
      toast.id = 'patch-status-toast';
      toast.className = 'patch-status-toast';
      toast.setAttribute('role', 'status');
      toast.setAttribute('aria-live', 'polite');
      document.body.appendChild(toast);
    }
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
