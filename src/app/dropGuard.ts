/**
 * Dropping a file anywhere but the canvas makes the browser navigate to it: the page, the patch
 * and everything unsaved in it are replaced by a file viewer. This claims every file drag over the
 * document; the canvas keeps its own handlers (sample and tuning import) and reads the same event
 * first, since it sits lower in the tree.
 */
export interface DropGuardOptions {
  /** The element that accepts drops; drops elsewhere are refused with a hint. */
  getDropTarget: () => Node | null;
  onStrayDrop?: () => void;
}

function carriesFiles(event: Event): boolean {
  const types = (event as DragEvent).dataTransfer?.types;
  return types ? Array.from(types).includes('Files') : false;
}

function isInside(target: EventTarget | null, container: Node | null): boolean {
  return !!container && target !== null && (target === container || container.contains(target as Node));
}

/** Returns a function that removes the guard. */
export function installStrayDropGuard(root: EventTarget, options: DropGuardOptions): () => void {
  const onDragOver = (event: Event) => {
    if (!carriesFiles(event)) return;
    event.preventDefault();
    const transfer = (event as DragEvent).dataTransfer;
    if (transfer && !isInside(event.target, options.getDropTarget())) transfer.dropEffect = 'none';
  };
  const onDrop = (event: Event) => {
    if (!carriesFiles(event)) return;
    event.preventDefault();
    if (!isInside(event.target, options.getDropTarget())) options.onStrayDrop?.();
  };
  root.addEventListener('dragover', onDragOver);
  root.addEventListener('drop', onDrop);
  return () => {
    root.removeEventListener('dragover', onDragOver);
    root.removeEventListener('drop', onDrop);
  };
}
