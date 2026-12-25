/**
 * The three pop-up shapes the header uses: a menu button (File), a non-modal panel under the
 * header (Settings, Takes) and a modal dialog (Open, Demos, Export). Each works from the keyboard
 * and hands focus back to what opened it.
 */

/** Keys that operate controls, or that would edit the patch if the canvas saw them. */
const CONTROL_KEYS = new Set([
  'Enter', ' ', 'Escape', 'Tab', 'Delete', 'Backspace',
  'ArrowUp', 'ArrowDown', 'ArrowLeft', 'ArrowRight', 'Home', 'End', 'PageUp', 'PageDown',
]);

/**
 * Keys pressed inside a pop-up belong to it: the canvas listens on `document` and would otherwise
 * delete modules or start the transport. A menu or dialog keeps them all; a panel keeps only the
 * control keys, so the computer-keyboard piano still plays while MIDI settings are open. Ctrl / Cmd
 * shortcuts always pass through.
 */
export function keepKeysLocal(element: HTMLElement, keys: 'all' | 'controls' = 'all'): void {
  element.addEventListener('keydown', (event) => {
    if (event.ctrlKey || event.metaKey) return;
    if (keys === 'all' || CONTROL_KEYS.has(event.key)) event.stopPropagation();
  });
}

/** True when the event happened on one of `elements` (still right if the target was since removed). */
function happenedOn(event: Event, elements: readonly Element[]): boolean {
  const path = event.composedPath();
  return elements.some((element) => path.includes(element));
}

export interface MenuItemSpec {
  id: string;
  label: string;
  title?: string;
  onSelect: () => void;
  /** Draws a rule above this item. */
  separatorBefore?: boolean;
  /** Asked each time the menu opens. */
  disabled?: () => boolean;
}

/**
 * A button with a menu under it (WAI-ARIA menu button). Enter, Space or Down opens on the first
 * item, Up on the last; arrows, Home and End move; Escape closes and returns to the button; Tab
 * closes and moves on. Returns the element holding both.
 */
export function createMenuButton(button: HTMLButtonElement, menuId: string, items: readonly MenuItemSpec[]): HTMLElement {
  const wrap = document.createElement('div');
  wrap.className = 'header-menu';

  const menu = document.createElement('div');
  menu.id = menuId;
  menu.className = 'header-popup header-menu-list';
  menu.setAttribute('role', 'menu');
  menu.setAttribute('aria-labelledby', button.id);
  menu.hidden = true;

  button.type = 'button';
  button.setAttribute('aria-haspopup', 'menu');
  button.setAttribute('aria-expanded', 'false');
  button.setAttribute('aria-controls', menuId);

  const entries = items.map((spec) => {
    const item = document.createElement('button');
    item.id = spec.id;
    item.type = 'button';
    item.className = 'header-menu-item';
    item.setAttribute('role', 'menuitem');
    item.tabIndex = -1;
    item.textContent = spec.label;
    if (spec.title) item.title = spec.title;
    if (spec.separatorBefore) {
      const rule = document.createElement('div');
      rule.className = 'header-menu-separator';
      rule.setAttribute('role', 'separator');
      menu.append(rule);
    }
    menu.append(item);
    item.addEventListener('click', () => {
      if (item.getAttribute('aria-disabled') === 'true') return;
      close();
      // Focus is on the button when the action runs, so a dialog it opens returns there.
      button.focus();
      spec.onSelect();
    });
    return { spec, item };
  });

  const focusAt = (index: number): void => {
    const count = entries.length;
    entries[((index % count) + count) % count].item.focus();
  };

  const open = (focusIndex: number | null): void => {
    for (const { spec, item } of entries) {
      if (spec.disabled) item.setAttribute('aria-disabled', String(spec.disabled()));
    }
    menu.hidden = false;
    button.setAttribute('aria-expanded', 'true');
    if (focusIndex !== null) focusAt(focusIndex);
  };

  function close(): void {
    menu.hidden = true;
    button.setAttribute('aria-expanded', 'false');
  }

  button.addEventListener('click', (event) => {
    if (!menu.hidden) {
      close();
      return;
    }
    // detail is 0 for a click made with Enter or Space.
    open(event.detail === 0 ? 0 : null);
  });

  button.addEventListener('keydown', (event) => {
    if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
      event.preventDefault();
      open(event.key === 'ArrowDown' ? 0 : entries.length - 1);
    } else if (event.key === 'Escape' && !menu.hidden) {
      close();
    }
  });

  menu.addEventListener('keydown', (event) => {
    const current = entries.findIndex((entry) => entry.item === document.activeElement);
    switch (event.key) {
      case 'ArrowDown':
        focusAt(current + 1);
        break;
      case 'ArrowUp':
        focusAt(current < 0 ? entries.length - 1 : current - 1);
        break;
      case 'Home':
        focusAt(0);
        break;
      case 'End':
        focusAt(entries.length - 1);
        break;
      case 'Escape':
        close();
        button.focus();
        break;
      case 'Tab':
        // Back to the button first, so Tab continues from there.
        close();
        button.focus();
        return;
      default:
        return;
    }
    event.preventDefault();
  });

  keepKeysLocal(wrap);
  document.addEventListener('pointerdown', (event) => {
    if (!menu.hidden && !happenedOn(event, [wrap])) close();
  }, true);

  wrap.append(button, menu);
  return wrap;
}

export interface PanelHandle {
  isOpen(): boolean;
  open(): void;
  close(): void;
}

/**
 * A panel under the header that leaves the canvas usable. `trigger` toggles it (when given);
 * Escape closes it and returns focus, and pressing anywhere else closes it.
 */
export function createPanel(
  panel: HTMLElement,
  options: { trigger?: HTMLElement; returnFocus: HTMLElement; onOpen?: () => void },
): PanelHandle {
  const { trigger, returnFocus } = options;
  panel.classList.add('header-popup', 'header-panel');
  panel.hidden = true;
  if (!panel.hasAttribute('tabindex')) panel.tabIndex = -1;
  trigger?.setAttribute('aria-expanded', 'false');
  trigger?.setAttribute('aria-controls', panel.id);

  const handle: PanelHandle = {
    isOpen: () => !panel.hidden,
    open: () => {
      panel.hidden = false;
      trigger?.setAttribute('aria-expanded', 'true');
      options.onOpen?.();
      panel.focus({ preventScroll: true });
    },
    close: () => {
      panel.hidden = true;
      trigger?.setAttribute('aria-expanded', 'false');
    },
  };

  trigger?.addEventListener('click', () => (handle.isOpen() ? handle.close() : handle.open()));

  const onEscape = (event: KeyboardEvent): void => {
    if (event.key !== 'Escape' || !handle.isOpen()) return;
    event.preventDefault();
    handle.close();
    returnFocus.focus();
  };
  panel.addEventListener('keydown', onEscape);
  trigger?.addEventListener('keydown', onEscape);
  keepKeysLocal(panel, 'controls');
  document.addEventListener('pointerdown', (event) => {
    if (handle.isOpen() && !happenedOn(event, trigger ? [panel, trigger] : [panel])) handle.close();
  }, true);

  return handle;
}

export interface DialogHandle {
  element: HTMLDialogElement;
  body: HTMLElement;
  /** `returnFocus` gets the focus back when the dialog closes. */
  open(returnFocus?: HTMLElement | null): void;
  close(): void;
}

/** A modal `<dialog>` with a title bar and a Close button, added to the page closed. */
export function createDialog(id: string, title: string): DialogHandle {
  const element = document.createElement('dialog');
  element.id = id;
  element.className = 'app-dialog';

  const header = document.createElement('div');
  header.className = 'app-dialog-header';
  const heading = document.createElement('h2');
  heading.id = `${id}Title`;
  heading.textContent = title;
  element.setAttribute('aria-labelledby', heading.id);
  const closeButton = document.createElement('button');
  closeButton.type = 'button';
  closeButton.className = 'btn app-dialog-close';
  closeButton.textContent = '×';
  closeButton.setAttribute('aria-label', 'Close');
  header.append(heading, closeButton);

  const body = document.createElement('div');
  body.className = 'app-dialog-body';
  element.append(header, body);
  document.body.append(element);

  let returnTo: HTMLElement | null = null;
  const close = (): void => {
    if (element.open) element.close();
  };
  closeButton.addEventListener('click', close);
  // A press on the backdrop lands on the dialog element itself.
  element.addEventListener('click', (event) => {
    if (event.target === element) close();
  });
  element.addEventListener('close', () => returnTo?.focus());
  keepKeysLocal(element);

  return {
    element,
    body,
    open: (returnFocus) => {
      returnTo = returnFocus ?? null;
      if (!element.open) element.showModal();
    },
    close,
  };
}
