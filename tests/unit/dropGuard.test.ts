import assert from 'node:assert/strict';
import { installStrayDropGuard } from '../../src/app/dropGuard.ts';

class FakeNode extends EventTarget {
  children: FakeNode[] = [];
  contains(node: unknown): boolean {
    return node === this || this.children.some((child) => child.contains(node));
  }
}

function dragEvent(type: string, types: string[]): Event & { dataTransfer: { types: string[]; dropEffect: string } } {
  return Object.assign(new Event(type, { cancelable: true, bubbles: true }), {
    dataTransfer: { types, dropEffect: 'copy' },
  });
}

const root = new FakeNode();
const canvas = new FakeNode();
const toolbarButton = new FakeNode();
root.children = [canvas, toolbarButton];
let strays = 0;
const remove = installStrayDropGuard(root, {
  getDropTarget: () => canvas as unknown as Node,
  onStrayDrop: () => {
    strays++;
  },
});

// A file dropped on a toolbar button (or anywhere off the canvas) is cancelled, so the browser
// does not navigate away from the unsaved patch.
{
  const drop = dragEvent('drop', ['Files']);
  Object.defineProperty(drop, 'target', { value: toolbarButton });
  root.dispatchEvent(drop);
  assert.equal(drop.defaultPrevented, true);
  assert.equal(strays, 1, 'the user is told where files go');

  const over = dragEvent('dragover', ['Files']);
  Object.defineProperty(over, 'target', { value: toolbarButton });
  root.dispatchEvent(over);
  assert.equal(over.defaultPrevented, true);
  assert.equal(over.dataTransfer.dropEffect, 'none', 'the cursor shows "not allowed" off the canvas');
}

// On the canvas the drop is still claimed (its own handler imports the file), with no stray hint
// and a normal cursor.
{
  const over = dragEvent('dragover', ['Files']);
  Object.defineProperty(over, 'target', { value: canvas });
  root.dispatchEvent(over);
  assert.equal(over.defaultPrevented, true);
  assert.equal(over.dataTransfer.dropEffect, 'copy');
  const drop = dragEvent('drop', ['Files']);
  Object.defineProperty(drop, 'target', { value: canvas });
  root.dispatchEvent(drop);
  assert.equal(drop.defaultPrevented, true);
  assert.equal(strays, 1);
}

// Drags that are not files (text, links) are left to the browser.
{
  const drop = dragEvent('drop', ['text/plain']);
  Object.defineProperty(drop, 'target', { value: toolbarButton });
  root.dispatchEvent(drop);
  assert.equal(drop.defaultPrevented, false);
}

// Removing the guard restores the browser default.
{
  remove();
  const drop = dragEvent('drop', ['Files']);
  Object.defineProperty(drop, 'target', { value: toolbarButton });
  root.dispatchEvent(drop);
  assert.equal(drop.defaultPrevented, false);
}

console.log('dropGuard tests passed');
