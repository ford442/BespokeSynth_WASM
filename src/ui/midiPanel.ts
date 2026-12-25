import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import type { LiveInstrument } from '../app/liveInstrument';
import { connectWebMidi, getMpeInputZones, type MidiConnectResult } from '../midi';
import type { MpeInputMode } from '../mpe/mpeSettings';
import type { TouchKeyboardHandle } from './touchKeyboard';

function heading(text: string): HTMLElement {
  const el = document.createElement('div');
  el.className = 'midi-popover-heading';
  el.textContent = text;
  return el;
}

function row(label: string, control: HTMLElement): HTMLElement {
  const wrap = document.createElement('label');
  wrap.className = 'midi-popover-row';
  const text = document.createElement('span');
  text.textContent = label;
  wrap.append(text, control);
  return wrap;
}

/**
 * The MIDI part of the Settings panel: a button that asks for access and unfolds the devices,
 * routing, MPE and keyboard options under it.
 */
export function setupMidiPanel(
  container: Element,
  getModule: () => BespokeSynthModule | null,
  live?: LiveInstrument,
  touchKeyboard?: TouchKeyboardHandle,
): void {
  const wrap = document.createElement('div');
  wrap.className = 'midi-section';

  const midiBtn = document.createElement('button');
  midiBtn.id = 'midiBtn';
  midiBtn.className = 'btn';
  midiBtn.type = 'button';
  midiBtn.textContent = 'Connect MIDI';
  midiBtn.title = 'MIDI inputs/outputs, channel, QWERTY piano, and CC learn';
  midiBtn.setAttribute('aria-expanded', 'false');

  const popover = document.createElement('div');
  popover.id = 'midiPopover';
  popover.className = 'midi-popover';
  midiBtn.setAttribute('aria-controls', popover.id);
  popover.hidden = true;
  popover.setAttribute('role', 'group');
  popover.setAttribute('aria-label', 'MIDI settings');

  const status = document.createElement('div');
  status.setAttribute('role', 'status');
  status.setAttribute('aria-live', 'polite');

  // Note channel filter (graph-wide; stored in the patch as midi.note_channel).
  const channelSelect = document.createElement('select');
  channelSelect.id = 'midiChannelSelect';
  channelSelect.className = 'renderer-select';
  channelSelect.innerHTML =
    '<option value="-1">Omni</option>' +
    Array.from({ length: 16 }, (_, i) => `<option value="${i}">Ch ${i + 1}</option>`).join('');
  channelSelect.addEventListener('change', () => {
    getModule()?._bespoke_set_midi_note_channel(Number(channelSelect.value));
  });

  const outputSelect = document.createElement('select');
  outputSelect.id = 'midiOutputSelect';
  outputSelect.className = 'renderer-select';
  outputSelect.addEventListener('change', () => {
    live?.midiOut.selectOutput(outputSelect.value || null);
  });

  // MPE describes the connected hardware, so it is kept on this computer, not in the patch.
  const mpe = live?.getMpeSettings();
  const mpeInputSelect = document.createElement('select');
  mpeInputSelect.id = 'mpeInputSelect';
  mpeInputSelect.className = 'renderer-select';
  const mpeModes: Array<[MpeInputMode, string]> = [
    ['auto', 'From controller'],
    ['off', 'Off'],
    ['lower', 'Lower zone (ch 1)'],
    ['upper', 'Upper zone (ch 16)'],
    ['both', 'Lower + upper'],
  ];
  mpeInputSelect.append(...mpeModes.map(([mode, label]) => new Option(label, mode)));
  mpeInputSelect.value = mpe?.input ?? 'auto';
  mpeInputSelect.addEventListener('change', () => {
    live?.setMpeSettings({ input: mpeInputSelect.value as MpeInputMode });
    renderMpeInfo();
  });

  const mpeBendSelect = document.createElement('select');
  mpeBendSelect.id = 'mpeBendSelect';
  mpeBendSelect.className = 'renderer-select';
  const bendRanges = new Set([2, 12, 24, 48, 96]);
  if (mpe && mpe.bendRange > 0) bendRanges.add(mpe.bendRange);
  mpeBendSelect.append(
    new Option('From controller', '0'),
    ...[...bendRanges].sort((a, b) => a - b).map((range) => new Option(`±${range} semitones`, String(range))),
  );
  mpeBendSelect.value = String(mpe?.bendRange ?? 0);
  mpeBendSelect.addEventListener('change', () => {
    live?.setMpeSettings({ bendRange: Number(mpeBendSelect.value) });
    renderMpeInfo();
  });

  const mpeOutputToggle = document.createElement('input');
  mpeOutputToggle.type = 'checkbox';
  mpeOutputToggle.id = 'mpeOutputToggle';
  mpeOutputToggle.checked = mpe?.output ?? false;
  mpeOutputToggle.addEventListener('change', () => live?.setMpeSettings({ output: mpeOutputToggle.checked }));

  const mpeInfo = document.createElement('div');
  mpeInfo.className = 'midi-popover-hint';
  const renderMpeInfo = () => {
    const zones = getMpeInputZones().filter((zone) => zone.lower > 0 || zone.upper > 0);
    const describe = ({ lower, upper, bendRange }: (typeof zones)[number]) => {
      const parts = [];
      if (lower > 0) parts.push(`lower zone, ${lower} channels`);
      if (upper > 0) parts.push(`upper zone, ${upper} channels`);
      return `${parts.join(' + ')}, bend ±${bendRange}`;
    };
    mpeInfo.textContent =
      zones.length > 0
        ? `Reading MPE: ${zones.map(describe).join('; ')}.`
        : 'Set a zone by hand if your MPE controller plays like a plain keyboard.';
  };

  const touchToggle = document.createElement('input');
  touchToggle.type = 'checkbox';
  touchToggle.id = 'touchKeyboardToggle';
  touchToggle.checked = touchKeyboard?.isOpen() ?? false;
  touchToggle.addEventListener('change', () => touchKeyboard?.setOpen(touchToggle.checked));
  touchKeyboard?.onChange((open) => {
    touchToggle.checked = open;
  });

  const pianoToggle = document.createElement('input');
  pianoToggle.type = 'checkbox';
  pianoToggle.id = 'qwertyPianoToggle';
  pianoToggle.checked = live?.piano.enabled ?? false;
  pianoToggle.addEventListener('change', () => live?.piano.setEnabled(pianoToggle.checked));

  const pianoInfo = document.createElement('div');
  pianoInfo.className = 'midi-popover-hint';
  const renderPianoInfo = () => {
    if (!live) return;
    const { octave, velocity } = live.piano.getState();
    pianoInfo.textContent = `Z–M and Q–P play from C${octave} · −/= octave · [ ] velocity (${velocity.toFixed(1)}) · Shift accents`;
  };
  live?.onPianoChange(() => {
    pianoToggle.checked = live.piano.enabled;
    renderPianoInfo();
  });
  renderPianoInfo();

  const learnHint = document.createElement('div');
  learnHint.className = 'midi-popover-hint';
  learnHint.textContent = 'CC learn: Shift-click a control, then move a hardware knob. Esc cancels, Delete unmaps.';

  const inputsList = document.createElement('ul');
  inputsList.className = 'midi-popover-inputs';

  let connecting = false;
  let lastResult: MidiConnectResult | null = null;

  const setPopoverOpen = (open: boolean): void => {
    popover.hidden = !open;
    midiBtn.setAttribute('aria-expanded', open ? 'true' : 'false');
  };

  const updateMidiButtonLabel = (result: MidiConnectResult): void => {
    switch (result.state) {
      case 'connected':
        midiBtn.textContent = `MIDI ${result.connectedCount}`;
        break;
      case 'no-devices':
        midiBtn.textContent = 'MIDI 0';
        break;
      case 'denied':
        midiBtn.textContent = 'MIDI denied';
        break;
      case 'timeout':
        midiBtn.textContent = 'MIDI timeout';
        break;
      case 'unsupported':
      case 'insecure':
        midiBtn.textContent = 'MIDI N/A';
        break;
      default:
        midiBtn.textContent = 'MIDI error';
    }
  };

  const renderStatus = (message: string, state: string): void => {
    status.className = `midi-popover-status midi-popover-status--${state}`;
    status.textContent = message;
  };

  const renderPorts = (result: MidiConnectResult | null): void => {
    inputsList.replaceChildren(
      ...(result?.inputs ?? []).map((input) => {
        const item = document.createElement('li');
        item.textContent = input.name;
        return item;
      }),
    );
    const selected = live?.midiOut.selectedOutputId() ?? '';
    const outputs = live?.midiOut.listOutputs() ?? result?.outputs ?? [];
    outputSelect.replaceChildren(new Option('None', ''), ...outputs.map((o) => new Option(o.name, o.id)));
    outputSelect.value = outputs.some((o) => o.id === selected) ? selected : '';
    outputSelect.disabled = outputs.length === 0;
  };

  const renderPopover = (): void => {
    const module = getModule();
    const channel = module?._bespoke_get_midi_note_channel() ?? -1;
    channelSelect.value = String(channel);
    renderPorts(lastResult);
    renderMpeInfo();
    const clock = live?.isClockRunning()
      ? [heading('Clock out'), Object.assign(document.createElement('div'), {
          className: 'midi-popover-hint',
          textContent: 'Sending 24 PPQ clock + start/stop to the selected output (?midiClock=1).',
        })]
      : [];
    popover.replaceChildren(
      status,
      ...(lastResult && lastResult.inputs.length > 0 ? [heading('Detected inputs'), inputsList] : []),
      heading('Routing'),
      row('Note channel', channelSelect),
      row('Output', outputSelect),
      ...clock,
      heading('MPE'),
      row('Input zones', mpeInputSelect),
      row('Bend range', mpeBendSelect),
      row('MPE output', mpeOutputToggle),
      mpeInfo,
      heading('Keyboards'),
      row('QWERTY piano', pianoToggle),
      pianoInfo,
      row('On-screen keyboard', touchToggle),
      heading('Learn'),
      learnHint,
    );
  };

  midiBtn.addEventListener('click', async () => {
    if (!popover.hidden && !connecting) {
      setPopoverOpen(false);
      return;
    }
    const module = getModule();
    if (!module) return;

    renderPopover();
    setPopoverOpen(true);
    if (connecting || lastResult?.state === 'connected') return;

    connecting = true;
    midiBtn.disabled = true;
    midiBtn.textContent = 'MIDI: connecting…';
    renderStatus('Requesting MIDI access…', 'pending');

    const result = await connectWebMidi(module, live ? (eventTime) => live.noteTime(eventTime) : undefined);
    connecting = false;
    midiBtn.disabled = false;
    lastResult = result;
    renderStatus(result.message, result.state);
    updateMidiButtonLabel(result);
    renderPopover();
    setPopoverOpen(true);
  });

  renderStatus('Click MIDI to connect devices.', 'pending');
  wrap.append(midiBtn, popover);
  container.appendChild(wrap);
}
