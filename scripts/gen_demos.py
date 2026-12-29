#!/usr/bin/env python3
"""Write the demo gallery patches (wasm/resource-pack/demos/*.json + index.json).

Each demo is a WASM patch-state file the gallery (src/ui/demoGallery.ts) loads in one click,
and an OfflineRender golden test (test_golden_demos in wasm/tests/test_golden.cpp, golden values in
wasm/tests/golden/demos.json). Sample references use the content hashes of the bundled kit
and tonal pad, which scripts/gen_drum_kit.py and scripts/gen_tonal_samples.py synthesize
deterministically, so this output is deterministic too.

Modules are placed from the panel sizes in wasm/tests/golden/panels.json, so that none overlap
(test_demo_layouts). Each demo names its `layout` as bands, top to bottom, of columns, left to
right, of modules, top to bottom. After a panel changes size:
  BESPOKE_UPDATE_GOLDEN=1 npm run test:unit   # records panels.json
  scripts/gen_demos.py

Usage: scripts/gen_demos.py [output_dir]
"""

import hashlib
import json
import os
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
PACK = os.path.join(ROOT, 'wasm', 'resource-pack')
SCHEMA_VERSION = 5  # kPatchSchemaVersion (wasm/include/BespokeWasm/WasmPatchState.h)
PANELS = os.path.join(ROOT, 'wasm', 'tests', 'golden', 'panels.json')

LEFT, TOP = 30, 20
COLUMN_GAP, ROW_GAP, BAND_GAP = 40, 30, 50
UNKNOWN_SIZE = (260, 320)  # a module panels.json does not name yet


def sample_hash(relative):
    with open(os.path.join(PACK, relative), 'rb') as f:
        return hashlib.sha256(f.read()).hexdigest()


def seq_steps(tones, vels=None, lens=None):
    """notesequencer per-step controls; a velocity of 0 is a rest."""
    controls = {'steps': len(tones)}
    for i, tone in enumerate(tones):
        controls['tone%d' % i] = tone
        controls['vel%d' % i] = (vels[i] if vels else 0.8)
        controls['len%d' % i] = (lens[i] if lens else 0.5)
    return controls


def note_clip(length, notes):
    """The `clip` string of a noteclip (noteClipToText): notes are (start, length, pitch, velocity) in beats."""
    text = json.dumps({'length': length, 'notes': [list(note) for note in sorted(notes)]}, separators=(',', ':'))
    return {'clip': text}


def kit_samplers():
    kit = [('kick', 36, 0.95), ('snare', 38, 0.8), ('hat', 42, 0.5), ('tom', 45, 0.7)]
    return [('s_' + name, 'sampler', {'volume': volume, 'root': pitch, 'mode': 0},
             {'sampleHash': sample_hash('kits/basic/%s.wav' % name)})
            for name, pitch, volume in kit]


# The drum sequencer and its kit, as columns of a layout.
DRUM_COLUMNS = [['drums'], ['s_kick', 's_snare'], ['s_hat', 's_tom']]


def drums(pattern):
    modules = [('drums', 'drumseq', dict(pattern, steps=16, gate=0.4), {})]
    modules += kit_samplers()
    cables = [('transport', 0, 'drums', 0)]
    cables += [('drums', i, 's_' + name, 0) for i, name in enumerate(['kick', 'snare', 'hat', 'tom'])]
    return modules, cables


def demo_fm_arp():
    return {
        'title': 'FM arpeggio, ping-pong',
        'description': 'Held chords arpeggiated into the 8-voice FM synth, shaped by the EQ and bounced '
                       'left and right by a tempo-synced ping-pong delay.',
        'bpm': 118,
        'layout': [[['seq'], ['chord', 'arp'], ['fm'], ['eq'], ['pp', 'out']]],
        'modules': [
            ('seq', 'notesequencer',
             dict(seq_steps([0, 0, 5, 3], lens=[1.0] * 4), interval=0, octave=3), {}),
            ('chord', 'chorder', {'chord': 1}, {}),  # Minor
            ('arp', 'arpeggiator', {'rate': 2, 'mode': 2, 'octaves': 2, 'gate': 0.5}, {}),
            ('fm', 'fmsynth', {'vol': 1.6, 'harmratio': 6, 'mod': 3.5, 'decay': 220, 'sustain': 0.3,
                                          'release': 260, 'modDecay': 250, 'voices': 8}, {}),
            ('eq', 'eq', {'lowGain': -3, 'midFreq': 900, 'midGain': 2.5, 'highGain': -4}, {}),
            ('pp', 'pingpongdelay', {'interval': 3, 'feedback': 0.5, 'mix': 0.35}, {}),
            ('out', 'output', {}, {}),
        ],
        'cables': [('seq', 0, 'chord', 0), ('chord', 0, 'arp', 0), ('arp', 0, 'fm', 0), ('fm', 0, 'eq', 0),
                   ('eq', 0, 'pp', 0), ('pp', 0, 'out', 0)],
    }


def demo_fm_pad():
    return {
        'title': 'FM chord pad',
        'description': 'Slow chords on the FM synth with a soft attack, widened by the chorus and '
                       'washed in reverb.',
        'bpm': 84,
        'layout': [[['seq'], ['chord'], ['fm'], ['chorus', 'verb', 'out']]],
        'modules': [
            ('seq', 'notesequencer',
             dict(seq_steps([0, 3, 5, 4], lens=[1.0] * 4), interval=0, octave=3), {}),
            ('chord', 'chorder', {'chord': 6}, {}),  # Maj7
            ('fm', 'fmsynth', {'harmratio': 7, 'mod': 1.2, 'attack': 400, 'decay': 900,
                                          'sustain': 0.7, 'release': 1200, 'modSustain': 0.5}, {}),
            ('chorus', 'chorus', {'rate': 0.4, 'depth': 0.6, 'mix': 0.5}, {}),
            ('verb', 'reverb', {'room': 0.85, 'mix': 0.45}, {}),
            ('out', 'output', {}, {}),
        ],
        'cables': [('seq', 0, 'chord', 0), ('chord', 0, 'fm', 0), ('fm', 0, 'chorus', 0), ('chorus', 0, 'verb', 0),
                   ('verb', 0, 'out', 0)],
    }


def demo_strings():
    return {
        'title': 'Plucked strings',
        'description': 'A sixteenth-note line on the Karplus-Strong string, thinned out by Note chance '
                       '(repeatable seed) and spread with the Haas widener.',
        'bpm': 104,
        'layout': [[['seq'], ['chance'], ['ks'], ['wide', 'verb', 'out']]],
        'modules': [
            ('seq', 'notesequencer',
             dict(seq_steps([0, 4, 7, 4, 9, 7, 4, 2, 0, 4, 7, 11, 9, 7, 4, 2]), interval=2, octave=4,
                  rows=12), {}),
            ('chance', 'notechance', {'chance': 0.75, 'deterministic': 1, 'length': 16, 'seed': 7}, {}),
            ('ks', 'karplusstrong', {'feedback': 0.985, 'filter': 1.4, 'source': 2}, {}),
            ('wide', 'stereowidth', {'width': 1.4, 'widen': 12}, {}),
            ('verb', 'reverb', {'room': 0.6, 'mix': 0.3}, {}),
            ('out', 'output', {}, {}),
        ],
        'cables': [('seq', 0, 'chance', 0), ('chance', 0, 'ks', 0), ('ks', 0, 'wide', 0), ('wide', 0, 'verb', 0),
                   ('verb', 0, 'out', 0)],
    }


def demo_granular():
    return {
        'title': 'Granular pad',
        'description': 'Sea of Grain sprays grains of the bundled pad sample at each note\'s pitch, '
                       'with octave grains and a long release into the reverb.',
        'bpm': 72,
        'layout': [[['seq'], ['grain'], ['verb', 'out']]],
        'modules': [
            ('seq', 'notesequencer',
             dict(seq_steps([0, 2, 4, 1], vels=[0.8] * 4, lens=[1.0] * 4), interval=0, octave=3), {}),
            ('grain', 'seaofgrain',
             {'mode': 1, 'pos': 0.4, 'overlap': 8, 'lenMs': 120, 'posRandom': 40, 'octaves': 1,
              'attack': 300, 'release': 1500, 'volume': 0.7},
             {'sampleHash': sample_hash('samples/tonal/pad.wav')}),
            ('verb', 'reverb', {'room': 0.9, 'damping': 0.5, 'mix': 0.5}, {}),
            ('out', 'output', {}, {}),
        ],
        'cables': [('seq', 0, 'grain', 0), ('grain', 0, 'verb', 0), ('verb', 0, 'out', 0)],
    }


def demo_drum_bus():
    modules, cables = drums({'kick': 0x1111 | 0x0100, 'snare': 0x1010, 'hat': 0x5555, 'tom': 0x8008})
    modules += [
        ('mix', 'mixer', {'level1': 0.9, 'level2': 0.8, 'level3': 0.6, 'level4': 0.7,
                                     'pan3': 0.35, 'pan4': 0.65}, {}),
        ('comp', 'compressor', {'threshold': -20, 'ratio': 4, 'makeup': 4}, {}),
        ('crush', 'bitcrush', {'crush': 10, 'downsamp': 2, 'mix': 0.35}, {}),
        ('out', 'output', {}, {}),
    ]
    cables += [('s_kick', 0, 'mix', 0), ('s_snare', 0, 'mix', 1), ('s_hat', 0, 'mix', 2), ('s_tom', 0, 'mix', 3),
               ('mix', 0, 'comp', 0), ('comp', 0, 'crush', 0), ('crush', 0, 'out', 0)]
    return {
        'title': 'Drum bus',
        'description': 'Drum sequencer into the bundled kit, panned on the mixer, glued by the '
                       'compressor and roughened with a little bitcrush.',
        'bpm': 112,
        'layout': [DRUM_COLUMNS + [['mix'], ['comp', 'crush', 'out']]],
        'modules': modules,
        'cables': cables,
    }


def demo_vocoder():
    modules, cables = drums({'kick': 0x1111, 'snare': 0x1010, 'hat': 0x5555, 'tom': 0x0000}, )
    modules += [
        ('mix', 'mixer', {'level1': 0.9, 'level2': 0.9, 'level3': 0.8, 'level4': 0.0}, {}),
        ('seq', 'notesequencer',
         dict(seq_steps([0, 0, 3, 4], lens=[1.0] * 4), interval=0, octave=3), {}),
        ('chord', 'chorder', {'chord': 7}, {}),  # Min7
        ('fm', 'fmsynth', {'harmratio': 6, 'mod': 6, 'sustain': 0.9, 'modSustain': 0.8,
                                     'release': 200}, {}),
        ('voc', 'vocoder', {'bands': 24, 'smooth': 0.4, 'mix': 1.0, 'volume': 1.4}, {}),
        ('out', 'output', {}, {}),
    ]
    cables += [('s_kick', 0, 'mix', 0), ('s_snare', 0, 'mix', 1), ('s_hat', 0, 'mix', 2),
               ('seq', 0, 'chord', 0), ('chord', 0, 'fm', 0),
               ('fm', 0, 'voc', 0), ('mix', 0, 'voc', 1), ('voc', 0, 'out', 0)]
    return {
        'title': 'Robot drums (vocoder)',
        'description': 'The vocoder\'s carrier is an FM chord; its modulator is the drum kit, so the '
                       'chords speak in the rhythm of the beat.',
        'bpm': 100,
        'layout': [[['seq'], ['chord'], ['fm'], ['voc', 'out']], DRUM_COLUMNS + [['mix']]],
        'modules': modules,
        'cables': cables,
    }


def demo_send_bus():
    return {
        'title': 'Send to an effects bus',
        'description': 'A pluck runs dry to the output while Send taps half of it into a reverb and '
                       'ping-pong delay bus.',
        'bpm': 96,
        'layout': [[['seq'], ['ks'], ['send'], ['verb', 'pp'], ['out']]],
        'modules': [
            ('seq', 'notesequencer',
             dict(seq_steps([0, 4, 2, 7, 0, 4, 9, 7], vels=[0.9, 0, 0.7, 0, 0.9, 0.6, 0, 0.7]), interval=2,
                  octave=4), {}),
            ('ks', 'karplusstrong', {'vol': 1.8, 'feedback': 0.97, 'source': 1, 'filter': 2}, {}),
            ('send', 'send', {'amount': 0.5}, {}),
            ('verb', 'reverb', {'room': 0.92, 'mix': 1.0}, {}),
            ('pp', 'pingpongdelay', {'interval': 2, 'feedback': 0.55, 'mix': 1.0}, {}),
            ('out', 'output', {}, {}),
        ],
        'cables': [('seq', 0, 'ks', 0), ('ks', 0, 'send', 0), ('send', 0, 'out', 0), ('send', 1, 'verb', 0),
                   ('verb', 0, 'pp', 0), ('pp', 0, 'out', 0)],
    }


def demo_unison_pad():
    # Each bar is one beat of chord and three beats (three seconds) of rest, for the release to be heard in.
    chords = [0, 5, 3, 4]
    tones = [tone for chord in chords for tone in (chord, 0, 0, 0)]
    return {
        'title': 'Unison pad, long release',
        'description': 'Seven detuned saws a note, spread across the stereo field and faded by one ADSR with a '
                       'three-second release: lift the chord and it rings out in full.',
        'bpm': 60,
        'layout': [[['seq'], ['chord'], ['osc'], ['adsr'], ['filt', 'chorus'], ['verb', 'out']]],
        'modules': [
            ('seq', 'notesequencer',
             dict(seq_steps(tones, vels=[0.8, 0, 0, 0] * 4, lens=[1.0] * 16), interval=0, octave=3), {}),
            ('chord', 'chorder', {'chord': 7}, {}),  # Min7
            ('osc', 'oscillator', {'waveform': 1, 'volume': 0.22, 'unison': 7, 'detune': 14, 'spread': 0.9}, {}),
            ('adsr', 'adsr', {'attack': 350, 'decay': 600, 'sustain': 0.75, 'release': 3000}, {}),
            ('filt', 'filter', {'cutoff': 1800, 'resonance': 0.2, 'type': 0}, {}),
            ('chorus', 'chorus', {'rate': 0.3, 'depth': 0.4, 'mix': 0.35}, {}),
            ('verb', 'reverb', {'room': 0.8, 'damping': 0.5, 'mix': 0.3}, {}),
            ('out', 'output', {}, {}),
        ],
        # The chord plays the oscillator and opens the envelope, so the plan rings the voices for its release.
        'cables': [('seq', 0, 'chord', 0), ('chord', 0, 'osc', 0), ('chord', 0, 'adsr', 1), ('osc', 0, 'adsr', 0),
                   ('adsr', 0, 'filt', 0), ('filt', 0, 'chorus', 0), ('chorus', 0, 'verb', 0), ('verb', 0, 'out', 0)],
    }


def demo_mod_sweep():
    return {
        'title': 'Modulated bass',
        'description': 'A step-sequenced saw bass transposed by Capo and Pitch bender; a looping Ramper '
                       'sweeps the filter and a note-triggered Envelope pumps the gain.',
        'bpm': 124,
        'layout': [[['steps', 'env'], ['capo', 'bend', 'ramp'], ['osc'], ['filt'], ['dist'], ['gain', 'out']]],
        'modules': [
            ('steps', 'stepsequencer', {'pattern': 0xB6DB, 'pitch': 48, 'gate': 0.6, 'steps': 16}, {}),
            ('capo', 'capo', {'capo': -12}, {}),
            ('bend', 'pitchbender', {'bend': 0.25, 'range': 2}, {}),
            ('osc', 'oscillator', {'waveform': 1, 'volume': 0.6}, {}),
            ('ramp', 'ramper', {'start': -0.6, 'target': 0.8, 'length': 5, 'mode': 1}, {}),
            ('filt', 'filter', {'cutoff': 700, 'resonance': 0.65, 'type': 0}, {}),
            ('dist', 'distortion', {'type': 1, 'preamp': 2.5, 'level': 0.6}, {}),
            ('env', 'envelope', {'attack': 2, 'decay': 160, 'sustain': 0.2, 'release': 120,
                                            'low': 0.0, 'high': 0.3}, {}),
            ('gain', 'gain', {'gain': 0.5}, {}),
            ('out', 'output', {}, {}),
        ],
        'cables': [('steps', 0, 'capo', 0), ('capo', 0, 'bend', 0), ('bend', 0, 'osc', 0), ('osc', 0, 'filt', 0),
                   ('ramp', 0, 'filt', 1), ('filt', 0, 'dist', 0), ('dist', 0, 'gain', 0), ('steps', 0, 'env', 0),
                   ('env', 0, 'gain', 1), ('gain', 0, 'out', 0)],
    }


def demo_feedback_loop():
    """The signal engine acceptance patch (#148): wasm/tests/test_engine_acceptance.cpp renders it
    live and offline and checks the two are identical."""
    return {
        'title': 'Modulated feedback loop',
        'description': 'A slow LFO sweeps the rate of a second LFO, which moves the filter on a saw line; '
                       'each note\'s envelope stretches the delay time, and the delay feeds itself back '
                       'through a dark filter.',
        'bpm': 110,
        'layout': [[['seq'], ['osc', 'slow'], ['filt', 'wobble'], ['delay', 'env'], ['dark', 'loop'], ['out']]],
        'modules': [
            ('seq', 'notesequencer',
             dict(seq_steps([0, 4, 7, 4, 9, 7, 4, 2], lens=[0.4] * 8), interval=2, octave=3), {}),
            ('osc', 'oscillator', {'waveform': 1, 'volume': 0.5}, {}),
            ('slow', 'lfo', {'rate': 0.3, 'depth': 1.0}, {}),
            ('wobble', 'lfo', {'rate': 3.0, 'depth': 1.0}, {}),
            ('filt', 'filter', {'cutoff': 1400, 'resonance': 0.6, 'type': 0}, {}),
            ('env', 'envelope', {'attack': 40, 'decay': 300, 'sustain': 0.3, 'release': 400}, {}),
            ('delay', 'delay', {'time': 0.18, 'feedback': 0.0, 'mix': 0.5}, {}),
            ('dark', 'filter', {'cutoff': 1200, 'resonance': 0.2, 'type': 0}, {}),
            ('loop', 'gain', {'gain': 0.45}, {}),
            ('out', 'output', {}, {}),
        ],
        # The last cable closes delay -> dark -> loop -> delay: it is the loop's feedback cable.
        'cables': [('seq', 0, 'osc', 0), ('seq', 0, 'env', 0), ('osc', 0, 'filt', 0), ('filt', 0, 'delay', 0),
                   ('delay', 0, 'out', 0), ('delay', 0, 'dark', 0), ('dark', 0, 'loop', 0), ('loop', 0, 'delay', 0)],
        # (source, port, destination, control, depth, bipolar): cables onto controls.
        'mods': [('slow', 0, 'wobble', 'rate', 0.1, True), ('wobble', 0, 'filt', 'cutoff', 0.05, True),
                 ('env', 0, 'delay', 'time', 0.1, False)],
    }


def demo_generative():
    return {
        'title': 'Generative',
        'description': 'Four Euclidean rings of different lengths play a single-oscillator synth through a '
                       'humanizer and a wandering pitch, so the line keeps shifting against a synthesized beat. '
                       'Watch the notes on the keyboard and the sound on the two scopes.',
        'bpm': 104,
        'layout': [[['beat', 'kit'], ['rings'], ['human', 'wander', 'keys'], ['synth', 'echo'], ['scope', 'wave', 'out']]],
        'modules': [
            ('beat', 'euclideansequencer',
             {'steps0': 16, 'onsets0': 4, 'note0': 0, 'steps1': 16, 'onsets1': 2, 'rotation1': 4, 'note1': 1,
              'steps2': 16, 'onsets2': 11, 'note2': 2, 'steps3': 24, 'onsets3': 5, 'note3': 6,
              'shortnotes': 1, 'velocity': 0.7}, {}),
            ('rings', 'euclideansequencer',
             {'steps0': 16, 'onsets0': 5, 'note0': 50, 'steps1': 13, 'onsets1': 4, 'note1': 57,
              'steps2': 11, 'onsets2': 3, 'note2': 62, 'steps3': 9, 'onsets3': 2, 'note3': 65,
              'shortnotes': 0, 'velocity': 0.8}, {}),
            ('human', 'notehumanizer', {'time': 18, 'velocity': 0.3}, {}),
            ('wander', 'unstablepitch', {'amount': 0.12, 'warble': 0.35, 'noise': 0.05}, {}),
            ('keys', 'keyboarddisplay', {'root': 3, 'octaves': 3}, {}),
            ('kit', 'drumsynth', {'vol': 0.6, 'vol2': 0.35}, {}),
            ('synth', 'singleoscillator',
             {'vol': 0.45, 'osc': 2, 'unison': 3, 'detune': 0.006, 'width': 0.8, 'attack': 4, 'decay': 250,
              'sustain': 0.3, 'release': 300, 'fmax': 3200, 'fmin': 300, 'q': 1.4, 'fattack': 2, 'fdecay': 320,
              'fsustain': 0.15, 'frelease': 300, 'vel2env': 0.6, 'voices': 8}, {}),
            ('echo', 'multitapdelay',
             {'dry': 0.9, 'delay1': 433, 'gain1': 0.45, 'feedback1': 0.35, 'pan1': -0.7,
              'delay2': 577, 'gain2': 0.3, 'feedback2': 0.25, 'pan2': 0.7, 'gain3': 0, 'gain4': 0}, {}),
            ('scope', 'lissajous', {'scale': 2.5, 'autocorrelation': 1}, {}),
            ('wave', 'waveformviewer', {'freq': 110, 'length': 1400, 'drawgain': 2.5}, {}),
            ('out', 'output', {}, {}),
        ],
        'cables': [('rings', 0, 'human', 0), ('human', 0, 'wander', 0), ('wander', 0, 'keys', 0),
                   ('keys', 0, 'synth', 0), ('synth', 0, 'echo', 0), ('echo', 0, 'scope', 0),
                   ('beat', 0, 'kit', 0), ('scope', 0, 'wave', 0), ('kit', 0, 'wave', 0),
                   ('wave', 0, 'out', 0)],
    }


def demo_live_set():
    """The live set acceptance patch (#173): test_snapshots.cpp plays it live and exports it, and
    checks the two are identical."""
    four_floor = 0x1111
    offbeats = 0x4444
    return {
        'title': 'Intro, build, drop',
        'description': 'One patch, four sections. A pulse every four bars steps two snapshots modules: Scenes '
                       'switches the drums and levels on the bar line, Sweeps opens the filters over the whole '
                       'section. Press P for the performance view.',
        'bpm': 126,
        'layout': [
            [['two', 'four', 'energy'], ['scenes'], ['sweeps'], ['riff'], ['saw', 'bassfilt', 'bass']],
            DRUM_COLUMNS + [['drumbus', 'out'], ['hiss', 'hissfilt'], ['riser', 'risermute']],
            [['chords'], ['triad'], ['keys'], ['padfilt'], ['pad'], ['room']],
        ],
        'modules': [
            ('two', 'clockdivider', {'divide': 32, 'offset': 0}, {}),
            ('four', 'clockdivider', {'divide': 2, 'offset': 0}, {}),
            ('scenes', 'snapshots', {'quantize': 0, 'units': 0, 'ms': 0, 'switchat': 0}, {}),
            ('sweeps', 'snapshots', {'quantize': 0, 'units': 1, 'beats': 16, 'curve': 1}, {}),
            ('energy', 'macro', {'macro1': 0.0, 'macro2': 0.2}, {}),
            ('drums', 'drumseq',
             {'kick': 0, 'snare': 0, 'hat': offbeats, 'tom': 0, 'steps': 16, 'gate': 0.4}, {}),
        ] + kit_samplers() + [
            ('drumbus', 'gain', {'gain': 0.8}, {}),
            ('riff', 'notesequencer',
             dict(seq_steps([0, 0, 3, 0, 5, 0, 7, 3], lens=[0.45] * 8), interval=2, octave=2), {}),
            ('saw', 'oscillator', {'waveform': 1, 'volume': 0.6}, {}),
            ('bassfilt', 'filter', {'cutoff': 250, 'resonance': 0.45, 'type': 0}, {}),
            ('bass', 'gain', {'gain': 0.0}, {}),
            ('chords', 'notesequencer',
             dict(seq_steps([0, 5, 3, 4], lens=[1.0] * 4), interval=0, octave=3), {}),
            ('triad', 'chorder', {'chord': 1}, {}),
            ('keys', 'fmsynth', {'vol': 1.4, 'harmratio': 6, 'mod': 2.0, 'attack': 30, 'decay': 400,
                                            'sustain': 0.6, 'release': 500, 'voices': 8}, {}),
            ('padfilt', 'filter', {'cutoff': 500, 'resonance': 0.2, 'type': 0}, {}),
            ('pad', 'gain', {'gain': 0.7}, {}),
            ('hiss', 'noise', {}, {}),
            ('hissfilt', 'filter', {'cutoff': 400, 'resonance': 0.5, 'type': 1}, {}),
            ('riser', 'gain', {'gain': 0.0}, {}),
            ('risermute', 'gain', {'gain': 0.0}, {}),
            ('room', 'reverb', {'room': 0.6, 'damping': 0.4, 'mix': 0.2}, {}),
            ('out', 'output', {}, {}),
        ],
        'names': {'scenes': 'Scenes', 'sweeps': 'Sweeps', 'energy': 'Energy', 'bassfilt': 'Bass filter',
                  'padfilt': 'Chord filter', 'drumbus': 'Drums'},
        'cables': [('transport', 0, 'two', 0), ('two', 0, 'four', 0), ('four', 0, 'scenes', 1),
                   ('four', 0, 'sweeps', 1), ('transport', 0, 'drums', 0)]
                  + [('drums', i, 's_' + name, 0) for i, name in enumerate(['kick', 'snare', 'hat', 'tom'])]
                  + [('s_' + name, 0, 'drumbus', 0) for name in ['kick', 'snare', 'hat', 'tom']]
                  + [('drumbus', 0, 'out', 0),
                     ('riff', 0, 'saw', 0), ('saw', 0, 'bassfilt', 0), ('bassfilt', 0, 'bass', 0),
                     ('bass', 0, 'out', 0),
                     ('chords', 0, 'triad', 0), ('triad', 0, 'keys', 0), ('keys', 0, 'padfilt', 0),
                     ('padfilt', 0, 'pad', 0), ('pad', 0, 'room', 0), ('room', 0, 'out', 0),
                     ('hiss', 0, 'hissfilt', 0), ('hissfilt', 0, 'riser', 0), ('riser', 0, 'risermute', 0),
                     ('risermute', 0, 'room', 0)],
        'mods': [('energy', 0, 'bassfilt', 'cutoff', 0.35, False, 'exponential'),
                 ('energy', 0, 'padfilt', 'cutoff', 0.35, False, 'exponential'),
                 ('energy', 1, 'room', 'mix', 0.6, False)],
        'pins': [('bassfilt', 'cutoff'), ('padfilt', 'cutoff'), ('drumbus', 'gain'), ('transport', 'bpm')],
        # Module -> (name, colour, values) per slot; a module's slots hold only these controls.
        'scenes': {
            'scenes': [
                ('Intro', 0, {'drums': {'kick': 0, 'snare': 0, 'hat': offbeats, 'tom': 0},
                              'bass': {'gain': 0.0}, 'pad': {'gain': 0.7}, 'risermute': {'gain': 0.0}}),
                ('Build', 2, {'drums': {'kick': four_floor, 'snare': 0x5555, 'hat': offbeats, 'tom': 0},
                              'bass': {'gain': 0.35}, 'pad': {'gain': 0.7}, 'risermute': {'gain': 1.0}}),
                ('Drop', 3, {'drums': {'kick': four_floor, 'snare': 0x1010, 'hat': 0xEEEE, 'tom': 0},
                             'bass': {'gain': 0.8}, 'pad': {'gain': 0.45}, 'risermute': {'gain': 0.0}}),
                ('Drop B', 4, {'drums': {'kick': 0x9111, 'snare': 0x1010, 'hat': 0xFFFF, 'tom': 0xC008},
                               'bass': {'gain': 0.8}, 'pad': {'gain': 0.55}, 'risermute': {'gain': 0.0}}),
            ],
            'sweeps': [
                ('Closed', 0, {'bassfilt': {'cutoff': 250}, 'padfilt': {'cutoff': 500}, 'riser': {'gain': 0.0},
                               'hissfilt': {'cutoff': 400}}),
                ('Rising', 2, {'bassfilt': {'cutoff': 1800}, 'padfilt': {'cutoff': 5000}, 'riser': {'gain': 0.1},
                               'hissfilt': {'cutoff': 7000}}),
                ('Open', 3, {'bassfilt': {'cutoff': 1400}, 'padfilt': {'cutoff': 4000}, 'riser': {'gain': 0.0},
                             'hissfilt': {'cutoff': 7000}}),
                ('Open', 4, {'bassfilt': {'cutoff': 2600}, 'padfilt': {'cutoff': 6000}, 'riser': {'gain': 0.0},
                             'hissfilt': {'cutoff': 400}}),
            ],
        },
    }


def demo_note_clips():
    # Am9, Fmaj7, C, G6: four bars that a step sequencer cannot write (chords, ties, triplets, off-grid).
    voicings = [(57, 60, 64, 71), (53, 57, 60, 64), (55, 60, 64, 67), (55, 59, 62, 64)]
    chords, bass = [], []
    for bar, voicing in enumerate(voicings):
        at = bar * 4
        for i, pitch in enumerate(voicing):
            strum = round(i * 0.02, 2)
            chords += [(at + strum, 1.4 - strum, pitch, 0.62), (at + 1.5 + strum, 2.25 - strum, pitch, 0.48)]
        root = (45, 41, 48, 43)[bar]
        bass += [(at, 1.25, root, 0.9), (at + 1.5, 0.4, root, 0.6), (at + 2.5, 0.75, root + 7, 0.7),
                 (at + 3.5, 0.45, root + 12, 0.55)]
    third = 1 / 3
    melody = [(0.5, 1.0, 76, 0.7), (1.5, 0.5, 74, 0.6), (2, 1.75, 72, 0.75),
              (4, third, 72, 0.6), (4 + third, third, 74, 0.6), (4 + 2 * third, third, 76, 0.7), (5, 2.5, 77, 0.8),
              (8, 1.5, 79, 0.8), (9.5, 0.5, 76, 0.6), (10, 1.0, 74, 0.65), (11, third, 72, 0.55),
              (11 + third, third, 74, 0.55), (11 + 2 * third, third, 76, 0.65), (12, 3.25, 74, 0.8)]
    modules, cables = drums({'kick': 0x0481, 'snare': 0x1010, 'hat': 0x5555, 'tom': 0x0000}, )
    modules += [
        ('chords', 'noteclip', {'swing': 0.15, 'swingGrid': 1}, note_clip(16, chords)),
        ('bass', 'noteclip', {'swing': 0.15, 'swingGrid': 1}, note_clip(16, bass)),
        ('melody', 'noteclip', {}, note_clip(16, melody)),
        ('keys', 'fmsynth', {'vol': 0.8, 'harmratio': 6, 'mod': 1.4, 'attack': 4, 'decay': 900,
                                      'sustain': 0.35, 'release': 400, 'voices': 8}, {}),
        ('low', 'fmsynth', {'vol': 1.1, 'harmratio': 6, 'mod': 2.2, 'decay': 260, 'sustain': 0.5,
                                      'release': 120, 'modDecay': 160, 'voices': 2}, {}),
        ('pluck', 'karplusstrong', {'feedback': 0.985, 'filter': 1.4, 'source': 2}, {}),
        ('echo', 'pingpongdelay', {'interval': 3, 'feedback': 0.35, 'mix': 0.25}, {}),
        ('verb', 'reverb', {'room': 0.6, 'mix': 0.2}, {}),
        ('out', 'output', {}, {}),
    ]
    cables += [('chords', 0, 'keys', 0), ('bass', 0, 'low', 0), ('melody', 0, 'pluck', 0), ('pluck', 0, 'echo', 0),
               ('keys', 0, 'verb', 0), ('echo', 0, 'verb', 0), ('low', 0, 'out', 0), ('verb', 0, 'out', 0)]
    cables += [('s_' + name, 0, 'out', 0) for name in ('kick', 'snare', 'hat', 'tom')]
    return {
        'title': 'Written in clips',
        'description': 'Four bars written as note clips: strummed chords, a bass line and a melody in triplets, '
                       'over the drum sequencer. Drag across a clip to loop a part of it.',
        'bpm': 92,
        'layout': [[['chords', 'keys'], ['bass', 'low'], ['melody', 'pluck'], ['echo', 'verb', 'out']], DRUM_COLUMNS],
        'modules': modules,
        'names': {'chords': 'Chords', 'bass': 'Bass', 'melody': 'Melody'},
        'cables': cables,
    }


DEMOS = [
    ('fm-arpeggio', demo_fm_arp),
    ('fm-chord-pad', demo_fm_pad),
    ('plucked-strings', demo_strings),
    ('granular-pad', demo_granular),
    ('drum-bus', demo_drum_bus),
    ('robot-vocoder', demo_vocoder),
    ('send-bus', demo_send_bus),
    ('modulated-bass', demo_mod_sweep),
    ('feedback-loop', demo_feedback_loop),
    ('generative', demo_generative),
    ('unison-pad', demo_unison_pad),
    ('live-set', demo_live_set),
    ('note-clips', demo_note_clips),
]

# Param ids (ParamDescriptor::id, stable) of the controls the demos modulate. A modulation cable's
# destination port is kParamPortBase + id; the loader also matches the "param" name.
PARAM_PORT_BASE = 1 << 16
PARAM_IDS = {('lfo', 'rate'): 0, ('filter', 'cutoff'): 0, ('delay', 'time'): 0, ('reverb', 'mix'): 2}


def place(demo, ids, sizes):
    """Module id -> (x, y): the persistent modules in a top row, then the demo's layout bands."""
    size = lambda key: sizes.get(str(ids[key]), UNKNOWN_SIZE)
    positions = {}
    x = LEFT
    for key in ('transport', 'scale'):
        positions[key] = (x, TOP)
        x += size(key)[0] + COLUMN_GAP
    y = TOP + max(size('transport')[1], size('scale')[1]) + BAND_GAP
    for band in demo['layout']:
        x, height = LEFT, 0
        for column in band:
            at = y
            for key in column:
                assert key not in positions, '%s is placed twice' % key
                positions[key] = (x, at)
                at += size(key)[1] + ROW_GAP
            height = max(height, at - ROW_GAP - y)
            x += max(size(key)[0] for key in column) + COLUMN_GAP
        y += height + BAND_GAP
    assert sorted(positions) == sorted(ids), 'the layout names every module once'
    return {ids[key]: position for key, position in positions.items()}


def build_patch(demo, sizes):
    ids = {'transport': 1}
    types = {'transport': 'transport'}
    modules = [{'id': 1, 'type': 'transport', 'controls': {'bpm': float(demo['bpm']), 'swing': 0.0}}]
    # The scale is in every patch: listed last (C major), so that it has a place of its own.
    for key, type_, controls, extras in demo['modules'] + [('scale', 'scale', {'root': 0, 'type': 0}, {})]:
        ids[key] = len(modules) + 1
        types[key] = type_
        module = {'id': ids[key], 'type': type_,
                  'controls': {name: float(value) for name, value in sorted(controls.items())}}
        if extras:
            module['extras'] = extras
        modules.append(module)
    positions = place(demo, ids, sizes)
    for module in modules:
        x, y = positions[module['id']]
        module['position'] = {'x': float(x), 'y': float(y)}
    for key, name in demo.get('names', {}).items():
        modules[ids[key] - 1]['title'] = name
    for key, slots in demo.get('scenes', {}).items():
        # As SceneStore::toJson writes them; the scope is what a capture in the app reads.
        scope = sorted({ids[module] for _, _, values in slots for module in values})
        modules[ids[key] - 1]['extras'] = {'scenes': json.dumps({
            'slots': [{'slot': i, 'name': name, 'color': color,
                       'values': {str(ids[module]): controls for module, controls in values.items()}}
                      for i, (name, color, values) in enumerate(slots)],
            'scope': scope}, separators=(',', ':'))}
    connections = [{'source': {'module': ids[src], 'port': src_port},
                    'destination': {'module': ids[dst], 'port': dst_port}}
                   for src, src_port, dst, dst_port in demo['cables']]
    for src, src_port, dst, control, depth, bipolar, *curve in demo.get('mods', []):
        cable = ({'source': {'module': ids[src], 'port': src_port},
                            'destination': {'module': ids[dst],
                                            'port': PARAM_PORT_BASE + PARAM_IDS[(types[dst], control)]},
                            'param': control, 'depth': float(depth), 'bipolar': bipolar})
        if curve:
            cable['curve'] = curve[0]
        connections.append(cable)
    patch = {
        'filetype': 'bespokesynth',
        'format': 'bespokesynth-wasm-state',
        'version': SCHEMA_VERSION,
        'wasm': {'view_mode': 0, 'canvas': {'offset_x': 0.0, 'offset_y': 0.0, 'scale': 0.8}},
        'transport': {'bpm': float(demo['bpm']), 'playing': False},
        'modules': modules,
        'connections': connections,
    }
    if 'pins' in demo:
        patch['performance'] = {'pins': [{'module': ids[key], 'control': control, 'wide': False}
                                         for key, control in demo['pins']]}
    return patch


def main(argv):
    global PACK
    out_dir = argv[0] if argv else os.path.join(PACK, 'demos')
    PACK = os.path.dirname(os.path.abspath(out_dir))  # the kit and pad live next to demos/
    os.makedirs(out_dir, exist_ok=True)
    panels = {}
    if os.path.exists(PANELS):
        with open(PANELS, encoding='utf-8') as f:
            panels = json.load(f)
    index = []
    for slug, make in DEMOS:
        demo = make()
        path = os.path.join(out_dir, slug + '.json')
        with open(path, 'w', encoding='utf-8') as f:
            json.dump(build_patch(demo, panels.get(slug, {})), f, indent=1)
            f.write('\n')
        index.append({
            'id': slug,
            'file': slug + '.json',
            'title': demo['title'],
            'description': demo['description'],
            'modules': sorted({m[1] for m in demo['modules']}),
        })
    with open(os.path.join(out_dir, 'index.json'), 'w', encoding='utf-8') as f:
        json.dump({'version': 1, 'demos': index}, f, indent=1)
        f.write('\n')
    print('wrote %d demos to %s' % (len(index), out_dir))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
