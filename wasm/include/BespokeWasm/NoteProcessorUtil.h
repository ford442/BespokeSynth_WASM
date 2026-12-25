/**
 * BespokeSynth WASM - Shared helpers for NoteProcessor adapters
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/WasmModuleAdapter.h"

namespace bespoke
{
   namespace wasm
   {

      /** Appends to a processNotes output buffer; events past `max` are dropped. */
      struct NoteWriter
      {
         WasmNoteEvent* out;
         int max;
         int& count;

         NoteWriter(WasmNoteEvent* outNotes, int maxNotes, int& outCount)
         : out(outNotes)
         , max(maxNotes)
         , count(outCount)
         {
            count = 0;
         }

         /** Time given to the events pushed next (WasmNoteEvent::timeBeats / frameOffset). */
         double timeBeats = -1.0;
         int frameOffset = 0;

         bool valid() const { return out != nullptr && max > 0; }

         /** The next events happen when `source` does (a processor's output for an input note). */
         void at(const WasmNoteEvent& source)
         {
            timeBeats = source.timeBeats;
            frameOffset = source.frameOffset;
         }

         /** The next events fall on `beat` (a processor's own clock, such as an arpeggiator step). */
         void atBeat(double beat)
         {
            timeBeats = beat;
            frameOffset = 0;
         }

         /**
          * A note on / off; a note-on starts at `pitchBend` semitones. `gesture` is the input note it
          * was made from (gestureOf), so expression for that note reaches this one; a note-off needs
          * the id its note-on had.
          */
         void push(int pitch,
                   float velocity,
                   bool isNoteOn,
                   int channel = 0,
                   int outputPort = 0,
                   float pitchBend = 0.0f,
                   const NoteGesture& gesture = {})
         {
            if (!valid() || count >= max)
               return;
            // The buffer is reused every block: write every field.
            WasmNoteEvent& event = out[count++];
            event = WasmNoteEvent{};
            event.pitch = pitch;
            event.velocity = velocity;
            event.isNoteOn = isNoteOn;
            event.channel = channel;
            event.outputPort = outputPort;
            event.pitchBend = pitchBend;
            event.noteId = gesture.noteId;
            event.expression = gesture.expression;
            event.timeBeats = timeBeats;
            event.frameOffset = frameOffset;
         }

         /** Sends an event as it is (a bend, expression, or a note held back), at the writer's time. */
         void forward(const WasmNoteEvent& in)
         {
            if (!valid() || count >= max)
               return;
            WasmNoteEvent& event = out[count++];
            event = in;
            event.timeBeats = timeBeats;
            event.frameOffset = frameOffset;
         }

         void pushOff(int pitch, int channel, int noteId, int outputPort = 0)
         {
            push(pitch, 0.0f, false, channel, outputPort, 0.0f, { noteId, {} });
         }

         /** Passes an input Expression event on: its id reaches every note made from that gesture. */
         void pushExpression(const WasmNoteEvent& in)
         {
            if (!valid() || count >= max)
               return;
            WasmNoteEvent& event = out[count++];
            event = in;
            event.outputPort = 0;
         }

         /** A new bend for the note sounding at `pitch` (NoteEventKind::PitchBend). */
         void pushBend(int pitch, float semitones, int channel = 0, int outputPort = 0)
         {
            if (!valid() || count >= max)
               return;
            WasmNoteEvent& event = out[count++];
            event = WasmNoteEvent{};
            event.pitch = pitch;
            event.channel = channel;
            event.outputPort = outputPort;
            event.kind = NoteEventKind::PitchBend;
            event.pitchBend = semitones;
            event.timeBeats = timeBeats;
            event.frameOffset = frameOffset;
         }
      };

      inline int clampMidiPitch(int pitch)
      {
         return pitch < 0 ? 0 : (pitch > 127 ? 127 : pitch);
      }

   } // namespace wasm
} // namespace bespoke
