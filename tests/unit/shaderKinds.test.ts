import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';

// An instance carries its kind as a number: the C++ enums and the shader's KIND_* have to agree.
const read = (path: string) => readFileSync(new URL(`../../wasm/${path}`, import.meta.url), 'utf8');

const constantName = (name: string) =>
  name
    .replace(/([a-z])([A-Z])/g, '$1_$2')
    .replace(/([A-Z]+)([A-Z][a-z])/g, '$1_$2')
    .toUpperCase();

function enumerators(source: string, name: string): string[] {
  const body = new RegExp(`enum class ${name} : \\w+\\s*\\{([^}]*)\\}`).exec(source);
  assert.ok(body, `no enum ${name}`);
  return body[1]
    .replace(/\/\/.*$/gm, '')
    .split(',')
    .map((entry) => entry.split('=')[0].trim())
    .filter(Boolean);
}

void test('ShaderKind and QuadKind are the KIND_* constants of render2d.wgsl', () => {
  const shader = new Map(
    [...read('shaders/render2d.wgsl').matchAll(/^const KIND_(\w+): u32 = (\d+)u;/gm)].map((m) => [m[1], Number(m[2])]),
  );

  const widgets = enumerators(read('include/BespokeWasm/Renderer2D.h'), 'ShaderKind');
  assert.equal(widgets.pop(), 'Count');
  const [solid, ...shapes] = enumerators(read('include/BespokeWasm/BatchedRenderer2D.h'), 'QuadKind');
  assert.equal(solid, widgets[0], 'both count from the flat rect');

  const expected = new Map([...widgets, ...shapes].map((name, value) => [constantName(name), value]));
  assert.deepEqual([...shader], [...expected]);
});

void test('every kind is shaded by the pipeline it is recorded for', () => {
  const wgsl = read('shaders/render2d.wgsl');
  const shaded = (entryPoint: string) => {
    const body = new RegExp(`^fn ${entryPoint}\\(.*?^\\}`, 'ms').exec(wgsl);
    assert.ok(body, `no ${entryPoint}`);
    return [...body[0].matchAll(/case KIND_(\w+):/g)].map((m) => m[1]).sort();
  };

  const recorder = /batchPipelineFor\(ShaderKind kind\)\s*\{(.*?)return BatchPipeline::Quad;/s.exec(
    read('src/BatchedRenderer2D.cpp'),
  );
  assert.ok(recorder, 'no batchPipelineFor');
  // The flat rect is each switch's default.
  const quads = [...recorder[1].matchAll(/ShaderKind::(\w+)/g)].map((m) => m[1]).filter((kind) => kind !== 'Solid');
  const shapes = enumerators(read('include/BespokeWasm/BatchedRenderer2D.h'), 'QuadKind').slice(1);
  const widgets = enumerators(read('include/BespokeWasm/Renderer2D.h'), 'ShaderKind').filter(
    (kind) => kind !== 'Solid' && kind !== 'Count' && !quads.includes(kind),
  );

  assert.deepEqual(shaded('fs_quad'), [...quads, ...shapes].map(constantName).sort());
  assert.deepEqual(shaded('fs_widget'), widgets.map(constantName).sort());
});
