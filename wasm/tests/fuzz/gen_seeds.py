#!/usr/bin/env python3
"""Writes the small seed corpus for the fuzz targets into seeds/ (run once; the output is committed).

seeds/patch/  WASM patch JSON and desktop layout JSON (hostile and ordinary)
seeds/bsk/    desktop .bsk files: old (layout first) and new ("bskfile" header) format, 64- and 32-bit
"""
import json
import pathlib
import struct

root = pathlib.Path(__file__).resolve().parent / "seeds"
(root / "patch").mkdir(parents=True, exist_ok=True)
(root / "bsk").mkdir(parents=True, exist_ok=True)

layout = {
    "modules": [
        {"name": "transport", "type": "transport", "position": [10.0, 90.0]},
        {"name": "scale", "type": "scale", "position": [160.0, 90.0]},
        {"name": "notesequencer", "type": "notesequencer", "position": [450.0, 360.0], "gridsteps": 16,
         "gridrows": 12, "target": "karplusstrong,notewrap"},
        {"name": "notewrap", "type": "notewrap", "position": [700.0, 360.0], "target": "karplusstrong"},
        {"name": "karplusstrong", "type": "karplusstrong", "position": [470.0, 660.0], "voicelimit": 4,
         "target": "gain"},
        {"name": "osc", "type": "oscillator", "position": [200.0, 660.0], "vol": 0.5, "osc": 3, "target": "gain"},
        {"name": "gain", "type": "gain", "position": [530.0, 830.0], "target": "output 1"},
        {"name": "my chain", "type": "effectchain", "position": [800.0, 700.0], "target": "output 1~gain"},
        {"name": "output 1", "type": "output", "position": [560.0, 920.0], "target": ""},
        {"name": "snapshots", "type": "snapshots", "position": [800.0, 90.0], "display_mode": "list",
         "defaultsnapshot": -1},
        {"name": "macroslider", "type": "macroslider", "position": [800.0, 200.0], "num_mappings": 3,
         "mappings": [{"target": "gain~gain"}, {"target": "osc~vol"}, {"target": ""}]},
    ]
}
layout_text = json.dumps(layout, indent=3)


def u32(value):
    return struct.pack("<I", value)


def u64(value):
    return struct.pack("<Q", value)


def string(text, mode32):
    data = text.encode()
    return (u32(len(data)) if mode32 else u64(len(data))) + data


module_state = bytes((i * 7) & 0xFF for i in range(64))
png = b"\x89PNG\r\n\x1a\n" + bytes(range(16))
for mode32 in (False, True):
    tag = "32" if mode32 else "64"
    (root / "bsk" / f"old{tag}.bsk").write_bytes(string(layout_text, mode32) + u32(12345) + module_state)
    (root / "bsk" / f"new{tag}.bsk").write_bytes(
        string("bskfile", mode32) + u32(427) + u32(len(png)) + png + string(layout_text, mode32) + module_state)

(root / "patch" / "desktop-layout.json").write_text(layout_text)

# Values a hand-edited or corrupted patch can hold. Every one of these used to break loading or drawing.
(root / "patch" / "hostile-controls.json").write_text(json.dumps({
    "filetype": "bespokesynth", "format": "bespokesynth-wasm-state", "version": 5,
    "transport": {"bpm": 1e30, "playing": True},
    "modules": [
        {"id": 1, "type": "oscillator", "position": {"x": 10, "y": 80},
         "controls": {"waveform": -1, "volume": 1e300, "frequency": -5}},
        {"id": 2, "type": "filter", "position": {"x": 300, "y": 80},
         "controls": {"type": -7, "cutoff": 1e38, "resonance": -3}},
        {"id": 3, "type": "lfo", "position": {"x": 10, "y": 300}, "controls": {"shape": -2, "rate": 1e30}},
        {"id": 4, "type": "scale", "position": {"x": 300, "y": 300}, "controls": {"root": -3, "type": 1000}},
        {"id": 5, "type": "delay", "position": {"x": 10, "y": 500}, "controls": {"time": -1, "feedback": 50}},
        {"id": 6, "type": "mystery", "position": {"x": 300, "y": 500}, "controls": {"x": -4.5}},
    ],
    "connections": [{"source_module_id": 1, "dest_module_id": 2}, {"source_module_id": 2, "dest_module_id": 5}],
}, indent=2))

(root / "patch" / "script-and-escapes.json").write_text(
    '{"filetype":"bespokesynth","version":5,"modules":[{"id":1,"type":"script","position":{"x":0,"y":0},'
    '"controls":{},"extras":{"script":"note(60)\\n\\u00e9\\ud83d\\ude00 \\u0001 \\b \\f"}},'
    '{"id":2,"type":"sampler","position":{"x":300,"y":0},"controls":{"mode":2,"root":200},'
    '"extras":{"sampleHash":"deadbeef"}}],"connections":[]}')

# Snapshot slots are JSON inside a JSON string, so mutations reach both parsers: slots out of range, gone
# modules and controls, values far outside their controls; cable curves and pins that do not exist.
scenes = {"slots": [
    {"slot": 0, "name": "Intro \\ud83d\\ude00", "color": 3, "values": {"1": {"gain": 0.25}, "2": {"cutoff": 200, "type": 1}}},
    {"slot": 1, "name": "x" * 80, "color": -9, "values": {"1": {"gain": 1e38, "nope": 1}, "2": {"cutoff": -5, "type": 99}}},
    {"slot": 99, "values": {"1": {"gain": 1}}}, {"slot": -1}, {"slot": 1e300, "values": {"-4": {}, "77": {"a": 0}}}, 7],
    "scope": [1, 2, 77, -1, 1e30, "a"]}
(root / "patch" / "snapshots.json").write_text(json.dumps({
    "filetype": "bespokesynth", "format": "bespokesynth-wasm-state", "version": 5,
    "transport": {"bpm": 120, "playing": True},
    "modules": [
        {"id": 1, "type": "gain", "position": {"x": 10, "y": 80}, "controls": {"gain": 0.5}},
        {"id": 2, "type": "filter", "position": {"x": 300, "y": 80}, "controls": {"cutoff": 900}},
        {"id": 3, "type": "snapshots", "position": {"x": 10, "y": 300},
         "controls": {"quantize": 2, "units": 1, "beats": 4, "pad": 1, "x": 0.3, "y": 7, "corner1": 1, "corner4": 99,
                      "midi": -2, "basenote": 500},
         "extras": {"scenes": json.dumps(scenes)}},
        {"id": 4, "type": "macro", "position": {"x": 300, "y": 300}, "controls": {"macro1": 1, "macro8": -3}},
        {"id": 5, "type": "transport", "position": {"x": 600, "y": 80}, "controls": {"bpm": 120}},
    ],
    "connections": [
        {"source": {"module": 1, "port": 0}, "destination": {"module": 2, "port": 0}},
        {"source": {"module": 5, "port": 0}, "destination": {"module": 3, "port": 1}},
        {"source": {"module": 4, "port": 7}, "destination": {"module": 2, "port": 65536}, "param": "cutoff",
         "depth": 0.5, "bipolar": False, "curve": "exponential"},
        {"source": {"module": 4, "port": 0}, "destination": {"module": 3, "port": 65545}, "param": "x",
         "depth": 9, "bipolar": True, "curve": "wobbly"},
    ],
    "performance": {"pins": [{"module": 1, "control": "gain", "wide": True}, {"module": 1, "control": "gain"},
                             {"module": 88, "control": "gain"}, {"module": 2, "control": "nope"}, 5]},
}, indent=2))

# Note clips are JSON in a string too: notes that are not notes, off the axis, silent, endless, out of order,
# more or fewer fields than a note has, and a region outside the clip.
clip = {"length": 16, "notes": [
    [0, 1, 60, 0.8], [0, 1, 64, 0.8], [0.3333333333333333, 0.3333333333333333, 67, 0.5], [15.9, 4, 72, 1, 2, 0.5, 0.25],
    [4, 0, 60, 0.8], [3, -1, 60, 0.8], [-2, 1, 60, 0.8], [1e300, 1e300, 60, 0.8], [2, 1e300, 60, 0.8],
    [2, 1, 128, 0.8], [2, 1, -1, 0.8], [2, 1, 60.4, 1e300], [2, 1, 60, 0], [2, 1, 60], [2, 1, 60, "x"], [], 7, None,
    [5, 1, 61, 0.5, 1e300, -1e300, 9], [5, 1, 61, 0.5, 1]]}
(root / "patch" / "note-clips.json").write_text(json.dumps({
    "filetype": "bespokesynth", "format": "bespokesynth-wasm-state", "version": 5,
    "transport": {"bpm": 240, "playing": True},
    "modules": [
        {"id": 1, "type": "noteclip", "position": {"x": 10, "y": 80},
         "controls": {"play": 1, "loop": 1, "start": 0, "length": 0, "swing": 0.5, "launch": 0},
         "extras": {"clip": json.dumps(clip)}},
        {"id": 2, "type": "noteclip", "position": {"x": 10, "y": 300},
         "controls": {"start": 1e30, "length": -4, "transpose": 1e9, "swing": -3, "swingGrid": 77, "launch": -1},
         "extras": {"clip": json.dumps({"length": -1e300, "notes": [[0, 1e-300, 0, 1e-300]]})}},
        {"id": 3, "type": "noteclip", "position": {"x": 10, "y": 500}, "controls": {}, "extras": {"clip": "[[[["}},
        {"id": 4, "type": "oscillator", "position": {"x": 300, "y": 80}, "controls": {"volume": 0.3}},
        {"id": 5, "type": "output", "position": {"x": 600, "y": 80}, "controls": {}},
    ],
    "connections": [
        {"source": {"module": 1, "port": 0}, "destination": {"module": 4, "port": 0}},
        {"source": {"module": 2, "port": 0}, "destination": {"module": 1, "port": 0}},
        {"source": {"module": 4, "port": 0}, "destination": {"module": 5, "port": 0}},
    ],
}, indent=2))

# A view scrolled out of all proportion: the dot grid once cast it to an integer.
(root / "patch" / "far-view.json").write_text(json.dumps({
    "filetype": "bespokesynth", "format": "bespokesynth-wasm-state", "version": 5,
    "wasm": {"canvas": {"offset_x": -1.1e30, "offset_y": 6.8e36, "scale": 0.8}},
    "modules": [{"id": 1, "type": "gain", "position": {"x": 10, "y": 80}, "controls": {}}], "connections": [],
}, indent=2))

(root / "patch" / "number-edges.json").write_text(
    '{"version":5,"transport":{"bpm":-0},"modules":[{"id":1e0,"type":"gain","position":{"x":1E+2,"y":-1.5e-3},'
    '"controls":{"gain":0.5,"bad":-}}]}')
(root / "patch" / "deep.json").write_text("[" * 70 + "]" * 70)
