/**
 * BespokeSynth WASM - Note clip player adapter
 *
 * Plays a NoteClip (NoteClip.h) against the transport: a region of it, looped or once, with
 * swing, transpose and a launch quantum. Notes from the input pass through, and a key held
 * there takes its pitch over from the clip.
 *
 * Where the clip is follows from the beat, the launch beat and the controls alone, so it stays
 * in time however the blocks fall. The state only remembers which note comes next and what
 * sounds. That is enough to end every note: at its own end, at the region's, at a stop or a
 * jump of the transport, when Play goes off, and when an edit takes the note away. An edit
 * that leaves a sounding note in place leaves it sounding.
 *
 * With Record on, the notes at the input go to the UI thread as they end (NoteClipRecorder.h),
 * which adds them to the clip.
 *
 * Reference only: Source/NoteCanvas.cpp is a drawable module and is not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include "BespokeWasm/NoteClip.h"
#include "BespokeWasm/NoteClipTiming.h"
#include "BespokeWasm/NoteScheduling.h"

namespace bespoke
{
   namespace wasm
   {
      struct NoteClipParams
      {
         bool play = true;
         bool loop = true;
         float start = 0.0f; // beats
         float length = 0.0f; // beats; 0: to the clip's end
         int transpose = 0; // semitones
         float swing = 0.0f; // 0..1
         int swingGrid = 0; // 1/8, 1/16
         int launch = 2; // kLaunchBeats
         float quantize = 0.0f; // 0..1
         int quantizeGrid = 3; // kQuantizeGrids
         bool record = false;
         int recordMode = 0; // overdub, replace
         const NoteClip* clip = nullptr;
      };

      struct NoteClipState
      {
         static constexpr double kNever = 1.0e300;

         using Region = ClipRegion;

         /** Where the transport is in the region. */
         struct Place
         {
            bool inside = false; // false before the launch and after a clip that does not loop
            long long pass = 0;
            double x = 0.0; // beats into the pass, as they sound (quantized and swung)
         };

         /** The clip note sounding at a pitch. */
         struct Voice
         {
            double start; // transport beats
            double end;
            double noteStart; // the note in the clip
            double noteEnd;
            int16_t notePitch;
            int noteId; // 0 unless the note has expression
         };

         /** A note being recorded, and then waiting until the clip would have played it. */
         struct TakeNote
         {
            double passBeat; // transport beat of the start of the pass it began in
            double start; // clip beats
            double length;
            double due; // transport beat it is sent at; kNever while the key is down
            float velocity;
            int16_t pitch; // in the clip
            int16_t key; // as it came in
            int channel;
            int noteId;
            NoteExpression expression;
         };
         static constexpr int kMaxTakeNotes = 128;

         Voice voices[128]; // by the pitch that sounds; valid where `sounding` is set
         bool sounding[128]{};
         int soundingCount = 0;
         uint8_t held[128]{}; // notes the input holds down

         bool started = false; // a piece ran since the transport started
         bool running = false; // launched, or waiting for its launch beat
         bool playSeen = false;
         double launchBeat = 0.0; // the region's start, first pass
         double stopBeat = kNever; // Play went off: the clip ends here
         double nextBeat = 0.0; // where the next piece starts unless the transport jumps
         double playedTo = 0.0; // notes before this beat are played

         Region region;
         uint32_t revision = 0; // of the clip the cursor counts in
         long long pass = 0; // the next note: this pass of the region...
         size_t note = 0; // ...and this index in the clip
         double position = 0.0; // clip beats at the end of the last piece, for the panel
         uint32_t nextNoteId = 0;

         TakeNote take[kMaxTakeNotes]; // in no order; valid below takeCount
         int takeCount = 0;
         bool recording = false; // Record is on
         bool takeOpen = false; // a take has begun and its End is not sent
         bool replacing = false;
         double eraseFrom = kNever; // Replace silences the clip's notes from this beat...
         double eraseUntil = 0.0; // ...to this one

         Place placeAt(double beat) const;
         /** Whether a note the clip plays at `beat` is one Replace takes away. */
         bool erases(double beat) const { return beat >= eraseFrom - kBeatSlack && beat < eraseUntil - kBeatSlack; }
         bool jumpedTo(double beat) const { return std::fabs(beat - nextBeat) > 1.0e-6; }
      };

      /** What the panel is told (writeTapData). */
      struct NoteClipTap
      {
         enum Phase : int32_t
         {
            None, // never written
            Stopped,
            Waiting, // for the launch beat
            Playing,
            Ending // for the beat it stops on
         };

         int32_t phase = None;
         float position = 0.0f; // clip beats
         int32_t recording = 0;
      };

      class NoteClipModuleAdapter : public AdapterStorage<NoteClipParams, NoteClipState>
      {
      public:
         const char* typeId() const override { return "noteclip"; }
         const char* displayName() const override { return "Note Clip"; }
         ModuleCategory category() const override { return ModuleCategory::Pulse; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::NoteProcessor; }
         /** A clip plays as it was written. */
         bool quantizesNotesToScale() const override { return false; }
         WasmTapKind tapKind() const override { return WasmTapKind::Data; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         /** The pointer came from another instance: bindNoteClips sets this one's. */
         void rebindParams(int moduleId, void* params) const override;
         const NoteClip** clipSlot(void* params) const override { return &paramsOf(params).clip; }

         void processNotes(void* runtimeState,
                           const void* params,
                           const WasmNoteProcessBlock& block,
                           WasmNoteEvent* outNotes,
                           int maxNotes,
                           int& outCount) const override;
         bool stopRuntimeState(void* runtimeState) const override;
         void endCapture(void* runtimeState, int moduleId, ClipCapture& capture) const override;
         void writeTapData(const void* runtimeState, const void* params, uint8_t* data) const override;
         float tapPhase(const void* runtimeState, const void* params, double beat) const override;

         /** The part of `clip` the controls choose, in clip beats (length 0: nothing); for the panel too. */
         static ClipRegion regionOf(const NoteClipParams& params, const NoteClip* clip);
      };
   } // namespace wasm
} // namespace bespoke
