import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import {
  switchRendererPreference,
  type RendererBackend,
} from '../rendererMode';
import {
  switchAudioPreference,
  type AudioBackendChoice,
  type AudioBackendId,
} from '../audio/audioMode';
import { resolveColorMode, setStoredColorMode, supportedColorModes, type ColorMode } from '../colorMode';
import { resolveGpuPowerPreference, setStoredGpuPreference, type GpuPowerPreference } from '../gpuPower';
import type { RenderScale } from '../renderScale';

/** Asks before a deliberate reload throws away unsaved work; true means go ahead. */
export type ConfirmLeave = (reason: string) => boolean;

export interface AdvancedSettingsOptions {
  rendererBackend: RendererBackend;
  audioBackendChoice: AudioBackendChoice;
  getModule: () => BespokeSynthModule | null;
  renderScale: RenderScale;
  /** Applies at once, no reload. */
  onRenderScale: (scale: RenderScale) => void;
  onScreenshot: () => void;
  /** Called before switching the renderer, audio backend, GPU or colour range (all of them reload the page). */
  confirmLeave?: ConfirmLeave;
}

function settingsRow(text: string, control: HTMLElement): HTMLElement {
  const row = document.createElement('div');
  row.className = 'settings-row';
  const label = document.createElement('label');
  label.htmlFor = control.id;
  label.textContent = text;
  row.append(label, control);
  return row;
}

function createRendererSelect(options: AdvancedSettingsOptions): HTMLSelectElement {
  const rendererSelect = document.createElement('select');
  rendererSelect.id = 'rendererSelect';
  rendererSelect.className = 'renderer-select';
  rendererSelect.innerHTML = `
    <option value="webgpu">WebGPU</option>
    <option value="webgl">WebGL2</option>
  `;
  rendererSelect.value = options.rendererBackend;
  rendererSelect.title = 'Renderer backend (reloads page)';
  rendererSelect.addEventListener('change', () => {
    if (options.confirmLeave && !options.confirmLeave('Switching the renderer')) {
      rendererSelect.value = options.rendererBackend;
      return;
    }
    switchRendererPreference(rendererSelect.value as RendererBackend);
  });
  return rendererSelect;
}

function createScaleSelect(options: AdvancedSettingsOptions): HTMLSelectElement {
  const scaleSelect = document.createElement('select');
  scaleSelect.id = 'renderScaleSelect';
  scaleSelect.className = 'renderer-select';
  scaleSelect.innerHTML = `
    <option value="auto">Scale: Auto</option>
    <option value="1">Scale: 1x</option>
    <option value="1.5">Scale: 1.5x</option>
    <option value="2">Scale: 2x</option>
    <option value="native">Scale: Native</option>
  `;
  scaleSelect.value = options.renderScale;
  scaleSelect.title = 'Render scale: canvas pixels per CSS pixel. Auto is the display\'s own, at most 2x on phones.';
  scaleSelect.setAttribute('aria-label', 'Render scale');
  scaleSelect.addEventListener('change', () => options.onRenderScale(scaleSelect.value as RenderScale));
  return scaleSelect;
}

function createAudioSelect(options: AdvancedSettingsOptions): HTMLSelectElement {
  const audioSelect = document.createElement('select');
  audioSelect.id = 'audioSelect';
  audioSelect.className = 'renderer-select';
  // The tone POC (?audioWorkletPoc=1) is a diagnostic and deliberately not listed here.
  audioSelect.innerHTML = `
    <option value="worklet">Audio: Worklet</option>
    <option value="ring">Audio: Worklet ring (main-thread DSP)</option>
    <option value="port">Audio: Worklet port (no shared memory)</option>
    <option value="sdl">Audio: SDL2</option>
  `;
  const choice = options.audioBackendChoice;
  audioSelect.value = choice.backend;
  const optionFor = (value: string) => audioSelect.querySelector<HTMLOptionElement>(`option[value="${value}"]`);
  if (choice.fallbackReason) {
    // The shared-memory backends are what is unavailable; the port player (or SDL2) plays instead.
    const sharedMemoryOnly = choice.backend === 'port' || choice.backend === 'sdl';
    for (const value of sharedMemoryOnly ? ['worklet', 'ring'] : []) {
      const option = optionFor(value);
      if (option) {
        option.disabled = true;
        option.textContent += ' (unavailable)';
      }
    }
    if (choice.backend === 'sdl') {
      // No AudioWorklet at all: SDL2's ScriptProcessorNode is all there is.
      const portOption = optionFor('port');
      if (portOption) {
        portOption.disabled = true;
        portOption.textContent += ' (unavailable)';
      }
      const sdlOption = optionFor('sdl');
      if (sdlOption) sdlOption.textContent = 'Audio: SDL2 (fallback)';
      audioSelect.title = `AudioWorklet unavailable: ${choice.fallbackReason}. Using SDL2.`;
    } else {
      const portOption = optionFor('port');
      if (portOption) portOption.textContent = 'Audio: Worklet port (fallback)';
      audioSelect.title =
        `The shared-memory AudioWorklet backends are unavailable: ${choice.fallbackReason}. ` +
        'Using the AudioWorklet message-port player.';
    }
  } else {
    audioSelect.title =
      'Audio backend (reloads page). Worklet (the graph runs in the AudioWorklet) is the default when the page ' +
      'is cross-origin isolated; the ring keeps the graph on the main thread; the port player needs no ' +
      'cross-origin isolation.';
  }
  audioSelect.addEventListener('change', () => {
    if (options.confirmLeave && !options.confirmLeave('Switching the audio backend')) {
      audioSelect.value = choice.backend;
      return;
    }
    switchAudioPreference(audioSelect.value as AudioBackendId);
  });
  return audioSelect;
}

interface ReloadChoice<T extends string> {
  id: string;
  title: string;
  choices: ReadonlyArray<{ value: T; text: string }>;
  current: T;
  /** The query parameter that would otherwise keep winning over the stored choice. */
  param: string;
  store: (value: T) => void;
  /** For the "unsaved work" question. */
  action: string;
}

/** A select whose choice is stored and read when the page starts, so changing it reloads. */
function createReloadSelect<T extends string>(choice: ReloadChoice<T>, confirmLeave?: ConfirmLeave): HTMLSelectElement {
  const select = document.createElement('select');
  select.id = choice.id;
  select.className = 'renderer-select';
  select.title = choice.title;
  select.append(...choice.choices.map(({ value, text }) => new Option(text, value)));
  select.value = choice.current;
  select.addEventListener('change', () => {
    const chosen = choice.choices.find(({ value }) => value === select.value);
    if (!chosen || (confirmLeave && !confirmLeave(choice.action))) {
      select.value = choice.current;
      return;
    }
    choice.store(chosen.value);
    const url = new URL(window.location.href);
    url.searchParams.delete(choice.param);
    window.history.replaceState(window.history.state, '', url);
    window.location.reload();
  });
  return select;
}

function createGpuPowerSelect(options: AdvancedSettingsOptions): HTMLSelectElement {
  return createReloadSelect<GpuPowerPreference>(
    {
      id: 'gpuPowerSelect',
      title: 'Which GPU draws the patch (reloads page)',
      choices: [
        { value: 'low', text: 'Low power' },
        { value: 'high', text: 'High performance' },
      ],
      current: resolveGpuPowerPreference(),
      param: 'gpu',
      store: setStoredGpuPreference,
      action: 'Switching the GPU',
    },
    options.confirmLeave,
  );
}

const COLOR_MODE_TEXT: Record<ColorMode, string> = {
  srgb: 'Standard (sRGB)',
  p3: 'Wide colour (P3)',
  hdr: 'HDR',
};

/** Null where there is nothing to choose: WebGL2 is always sRGB, and so are most displays. */
function createColorSelect(options: AdvancedSettingsOptions): HTMLSelectElement | null {
  if (options.rendererBackend !== 'webgpu') return null;
  const current = resolveColorMode();
  const modes = supportedColorModes();
  // Chosen on another display: still listed, or there would be no way back from it here.
  if (!modes.includes(current)) modes.push(current);
  if (modes.length < 2) return null;
  return createReloadSelect<ColorMode>(
    {
      id: 'colorModeSelect',
      title: 'Colour range of glow, meters and clip lights (reloads page)',
      choices: modes.map((value) => ({ value, text: COLOR_MODE_TEXT[value] })),
      current,
      param: 'color',
      store: setStoredColorMode,
      action: 'Switching the colour range',
    },
    options.confirmLeave,
  );
}

function createDebugSelect(options: AdvancedSettingsOptions): HTMLSelectElement {
  const debugSelect = document.createElement('select');
  debugSelect.id = 'webglDebugSelect';
  debugSelect.className = 'renderer-select';
  debugSelect.title = 'WebGL2 debug mode';
  debugSelect.innerHTML = `
    <option value="0">Normal</option>
    <option value="1">Wireframe</option>
    <option value="2">Connection debug</option>
    <option value="3">Simplified modules</option>
  `;
  debugSelect.disabled = options.rendererBackend !== 'webgl';
  debugSelect.addEventListener('change', () => {
    const mode = Number(debugSelect.value);
    options.getModule()?._bespoke_set_webgl_debug_mode(mode);
  });
  return debugSelect;
}

/** The Settings panel's "Advanced" rows: rendering, audio backend, GPU, colour range, debug mode, screenshot. */
export function createAdvancedSettings(options: AdvancedSettingsOptions): HTMLElement[] {
  const screenshotBtn = document.createElement('button');
  screenshotBtn.id = 'screenshotBtn';
  screenshotBtn.type = 'button';
  screenshotBtn.className = 'btn';
  screenshotBtn.textContent = 'Screenshot';
  screenshotBtn.title = 'Capture canvas PNG (Ctrl+Shift+S)';
  screenshotBtn.addEventListener('click', () => options.onScreenshot());

  const colorSelect = createColorSelect(options);
  return [
    settingsRow('Renderer', createRendererSelect(options)),
    settingsRow('Render scale', createScaleSelect(options)),
    settingsRow('Audio backend', createAudioSelect(options)),
    settingsRow('GPU power', createGpuPowerSelect(options)),
    ...(colorSelect ? [settingsRow('Colour range', colorSelect)] : []),
    settingsRow('WebGL2 debug mode', createDebugSelect(options)),
    screenshotBtn,
  ];
}

export function setupFloatingRendererToggle(rendererBackend: RendererBackend, confirmLeave?: ConfirmLeave): void {
  const btn = document.createElement('button');
  btn.id = 'rendererFab';
  btn.className = 'renderer-fab';
  btn.textContent = rendererBackend === 'webgl' ? 'GL2' : 'GPU';
  btn.title = 'Toggle renderer backend (reloads page)';
  btn.addEventListener('click', () => {
    if (confirmLeave && !confirmLeave('Switching the renderer')) return;
    switchRendererPreference(rendererBackend === 'webgl' ? 'webgpu' : 'webgl');
  });
  document.body.appendChild(btn);
}

export function setupKeyboardShortcuts(
  rendererBackend: RendererBackend,
  onScreenshot: () => void,
  confirmLeave?: ConfirmLeave,
): void {
  window.addEventListener('keydown', (event) => {
    if (!event.ctrlKey || !event.shiftKey) return;

    if (event.code === 'KeyS') {
      event.preventDefault();
      onScreenshot();
    } else if (event.code === 'KeyR') {
      event.preventDefault();
      if (confirmLeave && !confirmLeave('Switching the renderer')) return;
      switchRendererPreference(rendererBackend === 'webgl' ? 'webgpu' : 'webgl');
    }
  });
}
