/**
 * The editor of a pattern (patternModel.ts) as an ARIA grid: one page of sixteen columns at a time,
 * a window of its rows, and one tab stop that the arrow keys move. For the keyboard and screen
 * readers; it edits the steps of a sequencer and the notes of a clip in the same way.
 */

import { PAGE_COLUMNS, pageCount, type Pattern, type PatternPlace } from './patternModel';

/** Rows in the document at once: an octave of a clip, or all lanes of a step sequencer. */
const SHOWN_ROWS = 17;
const HELP =
  'Arrow keys move, Enter turns a cell on or off, N and P go to the next and previous one that is on.';
const NOTE_HELP =
  `${HELP} Shift with left and right changes a note's length, with up and down its velocity. ` +
  'Control with the arrows moves it.';

export interface PatternGrid {
  element: HTMLElement;
  /** Shows a changed pattern; focus and page stay where they are. */
  update(pattern: Pattern): void;
}

function button(text: string, onClick: () => void): HTMLButtonElement {
  const made = document.createElement('button');
  made.type = 'button';
  made.textContent = text;
  made.addEventListener('click', onClick);
  return made;
}

let grids = 0;

export function createPatternGrid(name: string, initial: Pattern, firstRow = 0): PatternGrid {
  let pattern = initial;
  let at: PatternPlace = { row: firstRow, column: 0 };
  let top = Math.max(0, Math.min(firstRow - Math.floor(SHOWN_ROWS / 2), pattern.rows - SHOWN_ROWS));

  const element = document.createElement('div');
  element.className = 'pattern-grid';
  const bar = document.createElement('div');
  bar.className = 'pattern-grid__bar';
  const pages = document.createElement('select');
  pages.setAttribute('aria-label', `Part of ${name} shown`);
  const help = document.createElement('p');
  help.id = `patternHelp${++grids}`;
  help.className = 'pattern-grid__help';
  help.textContent = pattern.adjust ? NOTE_HELP : HELP;
  const status = document.createElement('p');
  status.className = 'pattern-grid__status';
  status.setAttribute('role', 'status');
  const scroller = document.createElement('div');
  scroller.className = 'pattern-grid__scroller';
  const table = document.createElement('table');
  table.setAttribute('role', 'grid');
  table.setAttribute('aria-label', name);
  table.setAttribute('aria-describedby', help.id);
  scroller.append(table);

  const goTo = (place: PatternPlace | null, focus = true): void => {
    if (!place) {
      status.textContent = 'No more in that direction';
      return;
    }
    at = {
      row: Math.max(0, Math.min(place.row, pattern.rows - 1)),
      column: Math.max(0, Math.min(place.column, pattern.columns - 1)),
    };
    render();
    if (focus) table.querySelector<HTMLElement>('[tabindex="0"]')?.focus();
  };
  const previous = button('Previous', () => goTo(pattern.next(at.row, at.column, -1)));
  previous.setAttribute('aria-label', `Previous in ${name}`);
  const next = button('Next', () => goTo(pattern.next(at.row, at.column, 1)));
  next.setAttribute('aria-label', `Next in ${name}`);
  bar.append(pages, previous, next);
  element.append(bar, help, scroller, status);

  pages.addEventListener('change', () => goTo({ row: at.row, column: Number(pages.value) * PAGE_COLUMNS }, false));

  /** The pattern is replaced by its owner (update) once the edit has reached the canvas. */
  const tell = (text: string | null): void => {
    if (text !== null) status.textContent = text;
  };

  function render(): void {
    const page = Math.floor(at.column / PAGE_COLUMNS);
    const count = pageCount(pattern);
    if (pages.options.length !== count) {
      pages.replaceChildren(...Array.from({ length: count }, (_, i) => new Option(pattern.pageLabel(i), String(i))));
    }
    pages.value = String(page);
    pages.hidden = count === 1;

    const rows = Math.min(SHOWN_ROWS, pattern.rows);
    if (at.row < top) top = at.row;
    else if (at.row >= top + rows) top = at.row - rows + 1;
    top = Math.max(0, Math.min(top, pattern.rows - rows));
    const first = page * PAGE_COLUMNS;
    const columns = Math.min(PAGE_COLUMNS, pattern.columns - first);
    table.setAttribute('aria-rowcount', String(pattern.rows));
    table.setAttribute('aria-colcount', String(pattern.columns + 1));

    // Cells are kept and changed in place, so the focused one stays focused.
    while (table.rows.length > rows) table.deleteRow(-1);
    for (let i = 0; i < rows; ++i) {
      const line = table.rows.item(i) ?? table.insertRow();
      const row = top + i;
      line.setAttribute('aria-rowindex', String(row + 1));
      if (line.cells.length === 0) {
        const head = document.createElement('th');
        head.scope = 'row';
        line.append(head);
      }
      line.cells[0].textContent = pattern.rowLabel(row);
      while (line.cells.length > columns + 1) line.deleteCell(-1);
      for (let j = 0; j < columns; ++j) {
        let cell = line.cells.item(j + 1);
        if (!cell) {
          cell = line.insertCell();
          cell.setAttribute('role', 'gridcell');
          cell.append(document.createElement('button'));
        }
        const column = first + j;
        const state = pattern.cell(row, column);
        cell.setAttribute('aria-colindex', String(column + 2));
        const press = cell.firstElementChild as HTMLButtonElement;
        press.type = 'button';
        press.dataset.row = String(row);
        press.dataset.column = String(column);
        press.className = state.on ? 'is-on' : state.held ? 'is-held' : '';
        press.tabIndex = row === at.row && column === at.column ? 0 : -1;
        press.setAttribute('aria-pressed', String(state.on));
        press.setAttribute('aria-disabled', String(!state.enabled));
        press.setAttribute('aria-label', state.label);
      }
    }
  }

  const placeOf = (target: EventTarget | null): PatternPlace | null => {
    if (!(target instanceof HTMLElement) || target.dataset.row === undefined) return null;
    return { row: Number(target.dataset.row), column: Number(target.dataset.column) };
  };

  table.addEventListener('click', (event) => {
    const place = placeOf(event.target);
    if (!place) return;
    goTo(place);
    tell(pattern.toggle(place.row, place.column));
  });

  const arrows: Record<string, [rows: number, columns: number]> = {
    ArrowUp: [-1, 0], ArrowDown: [1, 0], ArrowLeft: [0, -1], ArrowRight: [0, 1],
  };
  const onKey = (event: KeyboardEvent): boolean => {
    const arrow = arrows[event.key] as [number, number] | undefined;
    const command = event.ctrlKey || event.metaKey;
    if (arrow) {
      const [rows, columns] = arrow;
      if (command) {
        const moved = pattern.move?.(at.row, at.column, rows, columns);
        if (moved) goTo(moved);
      } else if (event.shiftKey && pattern.adjust) {
        tell(pattern.adjust(at.row, at.column, columns, -rows));
      } else {
        goTo({ row: at.row + rows, column: at.column + columns });
      }
      return true;
    }
    if (command) return false; // undo is the outline's
    switch (event.key) {
      case 'Home': goTo({ row: at.row, column: 0 }); return true;
      case 'End': goTo({ row: at.row, column: pattern.columns - 1 }); return true;
      case 'PageUp': goTo({ row: at.row, column: at.column - PAGE_COLUMNS }); return true;
      case 'PageDown': goTo({ row: at.row, column: at.column + PAGE_COLUMNS }); return true;
      case 'n': goTo(pattern.next(at.row, at.column, 1)); return true;
      case 'p': goTo(pattern.next(at.row, at.column, -1)); return true;
      default: return false;
    }
  };
  table.addEventListener('keydown', (event) => {
    if (event.altKey || !onKey(event)) return;
    event.preventDefault();
    event.stopPropagation();
  });

  render();
  return {
    element,
    update(changed) {
      pattern = changed;
      at = { row: Math.min(at.row, pattern.rows - 1), column: Math.min(at.column, pattern.columns - 1) };
      render();
    },
  };
}
