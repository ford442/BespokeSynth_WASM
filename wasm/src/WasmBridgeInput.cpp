/**
 * BespokeSynth WASM - Input / MIDI C ABI
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/WasmBridge.h"
#include "BespokeWasm/WasmBridgeInternal.h"
#include "BespokeWasm/WasmInputRouter.h"
#include "BespokeWasm/AudioGraphEngine.h"
#include "BespokeWasm/AudioRemote.h"
#include "BespokeWasm/WasmRuntimeState.h"

#include <algorithm>
#include <emscripten.h>

using namespace bespoke::wasm;

extern "C" {

EMSCRIPTEN_KEEPALIVE void bespoke_mouse_move(int x, int y)
{
   routeMouseMove(x, y);
}

EMSCRIPTEN_KEEPALIVE void bespoke_mouse_down(int x, int y, int button)
{
   gHostMouseDownCallCount.fetch_add(1, std::memory_order_relaxed);
   routeMouseDown(x, y, button);
}

EMSCRIPTEN_KEEPALIVE void bespoke_mouse_up(int x, int y, int button)
{
   routeMouseUp(x, y, button);
}

EMSCRIPTEN_KEEPALIVE void bespoke_mouse_wheel(float deltaX, float deltaY)
{
   routeMouseWheel(deltaX, deltaY);
}

EMSCRIPTEN_KEEPALIVE void bespoke_key_down(int keyCode, int modifiers)
{
   routeKeyDown(keyCode, modifiers);
}

EMSCRIPTEN_KEEPALIVE void bespoke_key_up(int keyCode, int modifiers)
{
   routeKeyUp(keyCode, modifiers);
}

/**
 * A performance note (MIDI in, QWERTY, the on-screen piano). `time` is when it should start, in
 * AudioContext seconds (0 = now): the AudioWorklet engine starts it on that frame; SDL and the
 * main-thread ring play it at their next block.
 */
EMSCRIPTEN_KEEPALIVE void bespoke_midi_note_on(int channel, int pitch, float velocity, double time)
{
   auto& state = runtimeState();
   if (!state.audioGraphEngine)
      return;
   if (state.canvas)
   {
      const int listenChannel = state.canvas->midiNoteChannel();
      if (listenChannel >= 0 && channel != listenChannel)
         return;
   }
   queuePerformanceNote({ pitch, std::max(0.0f, std::min(1.0f, velocity)), true, time > 0.0 ? time : 0.0, channel });
}

EMSCRIPTEN_KEEPALIVE void bespoke_midi_note_off(int channel, int pitch, double time)
{
   auto& state = runtimeState();
   if (!state.audioGraphEngine)
      return;
   if (state.canvas)
   {
      const int listenChannel = state.canvas->midiNoteChannel();
      if (listenChannel >= 0 && channel != listenChannel)
         return;
   }
   queuePerformanceNote({ pitch, 0.0f, false, time > 0.0 ? time : 0.0, channel });
}

/**
 * A note that carries its own expression (an MPE controller, the on-screen keyboard): `noteId` is
 * the finger's, 1..kMaxNoteId and new for every note-on, and names the note in the calls below.
 * bend is in semitones, pressure and slide are 0..1. `channel` is only the note's label for MIDI
 * out and channel filters inside the graph: whoever calls this picked the note's zone already, so
 * the listen-channel filter does not apply.
 */
EMSCRIPTEN_KEEPALIVE void bespoke_expressive_note_on(int noteId, int channel, int pitch, float velocity,
                                                     float bend, float pressure, float slide, double time)
{
   if (!runtimeState().audioGraphEngine || pitch < 0 || pitch > 127)
      return;
   AudioGraphEngine::NoteMessage note;
   note.pitch = pitch;
   note.velocity = std::max(0.0f, std::min(1.0f, velocity));
   note.isNoteOn = true;
   note.timestamp = time > 0.0 ? time : 0.0;
   note.channel = channel & 0x0f;
   note.noteId = sanitizeNoteId(noteId);
   note.expression = sanitizeExpression({ bend, pressure, slide });
   queuePerformanceNote(note);
}

EMSCRIPTEN_KEEPALIVE void bespoke_expressive_note_off(int noteId, int channel, int pitch, double time)
{
   if (!runtimeState().audioGraphEngine || pitch < 0 || pitch > 127)
      return;
   AudioGraphEngine::NoteMessage note;
   note.pitch = pitch;
   note.timestamp = time > 0.0 ? time : 0.0;
   note.channel = channel & 0x0f;
   note.noteId = sanitizeNoteId(noteId);
   queuePerformanceNote(note);
}

/** The new bend, pressure and slide of the note started with `noteId`; no other note moves. */
EMSCRIPTEN_KEEPALIVE void bespoke_note_expression(int noteId, float bend, float pressure, float slide, double time)
{
   if (!runtimeState().audioGraphEngine || sanitizeNoteId(noteId) == 0)
      return;
   AudioGraphEngine::NoteMessage note;
   note.timestamp = time > 0.0 ? time : 0.0;
   note.noteId = noteId;
   note.expression = sanitizeExpression({ bend, pressure, slide });
   note.isExpression = true;
   queuePerformanceNote(note);
}

EMSCRIPTEN_KEEPALIVE void bespoke_midi_cc(int channel, int cc, float value)
{
   auto& state = runtimeState();
   if (!state.canvas)
      return;
   state.canvas->applyMidiCc(channel, cc, std::max(0.0f, std::min(1.0f, value)));
}

} // extern "C"
