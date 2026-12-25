/**
 * BespokeSynth WASM - Expression of one voice: smoothing, and where pressure and slide go
 *
 * VoiceExpression holds the gesture a voice plays (NoteExpression.h) and glides to each new value,
 * as the desktop MPESmoother does with a Ramp per voice: a note-on snaps to what the gesture starts
 * at, an update starts a linear ramp from where the voice is now. A synth advances it by each chunk
 * it renders and reads value() (block rate) or from()..value() for a per-sample ramp over the
 * chunk, which is what an audio-rate consumer builds on.
 *
 * ExpressionRouting is the four controls every expressive synth declares (kParams rows named
 * pressureTarget, pressureAmount, slideTarget, slideAmount). A voice without a gesture (note id 0:
 * sequencers, QWERTY, plain MIDI) ignores them, so a patch set up for an MPE controller still
 * plays from anything else.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/NoteExpression.h"
#include <algorithm>
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      namespace dsp
      {

         /** Ramp to a new value: a few control periods, so 7-bit controllers don't step audibly. */
         constexpr float kExpressionSmoothingMs = 10.0f;

         /** What pressure or slide moves; the value of a `...Target` control. */
         enum class ExpressionTarget
         {
            Off = 0,
            Volume = 1,
            Cutoff = 2, // a lowpass on the voice
            Timbre = 3, // the synth's own: FM index, grain position
         };

         constexpr const char* kExpressionTargets[] = { "Off", "Volume", "Cutoff" };

         struct ExpressionRouting
         {
            int pressureTarget = 0;
            float pressureAmount = 1.0f;
            int slideTarget = 0;
            float slideAmount = 1.0f;

            bool has(ExpressionTarget target) const
            {
               return pressureTarget == static_cast<int>(target) || slideTarget == static_cast<int>(target);
            }
         };

         class VoiceExpression
         {
         public:
            /** A note-on: the voice starts exactly at the gesture's expression. */
            void start(const NoteGesture& gesture)
            {
               mNoteId = gesture.noteId;
               mTarget = gesture.expression;
               mFrom = mTarget;
               mValue = mTarget;
               mFramesLeft = 0.0f;
            }

            void moveTo(const NoteExpression& target, float sampleRate)
            {
               mTarget = target;
               mFramesLeft = std::max(1.0f, kExpressionSmoothingMs * 0.001f * sampleRate);
            }

            /** Moves over the next `frames`; from() is then where they start and value() where they end. */
            void advance(int frames)
            {
               mFrom = mValue;
               if (mFramesLeft <= 0.0f)
                  return;
               const auto count = static_cast<float>(frames);
               if (count >= mFramesLeft)
               {
                  mValue = mTarget;
                  mFramesLeft = 0.0f;
                  return;
               }
               const float t = count / mFramesLeft;
               mValue.pitchBend += (mTarget.pitchBend - mValue.pitchBend) * t;
               mValue.pressure += (mTarget.pressure - mValue.pressure) * t;
               mValue.slide += (mTarget.slide - mValue.slide) * t;
               mFramesLeft -= count;
            }

            /** False for a voice playing a note without expression. */
            bool active() const { return mNoteId != 0; }
            int noteId() const { return mNoteId; }
            const NoteExpression& value() const { return mValue; }
            const NoteExpression& from() const { return mFrom; }

         private:
            int mNoteId = 0;
            float mFramesLeft = 0.0f;
            NoteExpression mTarget;
            NoteExpression mFrom;
            NoteExpression mValue;
         };

         /** Level of the Volume targets: full at 1, down to 1 - amount at 0. */
         inline float expressionGain(const ExpressionRouting& routing, const NoteExpression& value)
         {
            float gain = 1.0f;
            if (routing.pressureTarget == static_cast<int>(ExpressionTarget::Volume))
               gain *= 1.0f - routing.pressureAmount * (1.0f - value.pressure);
            if (routing.slideTarget == static_cast<int>(ExpressionTarget::Volume))
               gain *= 1.0f - routing.slideAmount * (1.0f - value.slide);
            return gain;
         }

         /** Cutoff of the Cutoff targets: open at 1, up to seven octaves lower (156 Hz) at 0. */
         inline float expressionCutoff(const ExpressionRouting& routing, const NoteExpression& value)
         {
            constexpr float kOpenHz = 20000.0f;
            constexpr float kOctaves = 7.0f;
            float closed = 0.0f;
            if (routing.pressureTarget == static_cast<int>(ExpressionTarget::Cutoff))
               closed += routing.pressureAmount * (1.0f - value.pressure);
            if (routing.slideTarget == static_cast<int>(ExpressionTarget::Cutoff))
               closed += routing.slideAmount * (1.0f - value.slide);
            return kOpenHz * std::exp2(-kOctaves * closed);
         }

         /** Sum of the Timbre targets, 0 at rest: the synth adds it to its own control. */
         inline float expressionTimbre(const ExpressionRouting& routing, const NoteExpression& value)
         {
            float timbre = 0.0f;
            if (routing.pressureTarget == static_cast<int>(ExpressionTarget::Timbre))
               timbre += routing.pressureAmount * value.pressure;
            if (routing.slideTarget == static_cast<int>(ExpressionTarget::Timbre))
               timbre += routing.slideAmount * value.slide;
            return timbre;
         }

         /** The voice lowpass a Cutoff target sweeps: 12 dB/octave, no resonance (a TPT state variable filter). */
         class VoiceToneFilter
         {
         public:
            void reset() { *this = VoiceToneFilter{}; }

            void process(float* const* channels, int numChannels, int count, float cutoffHz, float sampleRate)
            {
               constexpr float kPi = 3.14159265358979323846f;
               constexpr float kDamping = 1.41421356f;
               const float hz = std::clamp(cutoffHz, 20.0f, sampleRate * 0.45f);
               const float g = std::tan(kPi * hz / sampleRate);
               const float a1 = 1.0f / (1.0f + g * (g + kDamping));
               const float a2 = g * a1;
               const float a3 = g * a2;
               for (int ch = 0; ch < numChannels && ch < 2; ++ch)
               {
                  float band = mBand[ch];
                  float low = mLow[ch];
                  for (int i = 0; i < count; ++i)
                  {
                     const float v3 = channels[ch][i] - low;
                     const float v1 = a1 * band + a2 * v3;
                     const float v2 = low + a2 * band + a3 * v3;
                     band = 2.0f * v1 - band;
                     low = 2.0f * v2 - low;
                     channels[ch][i] = v2;
                  }
                  mBand[ch] = band;
                  mLow[ch] = low;
               }
            }

         private:
            float mBand[2] = { 0.0f, 0.0f };
            float mLow[2] = { 0.0f, 0.0f };
         };

         /**
          * Volume and Cutoff targets over one rendered chunk of a voice (after expression.advance).
          * The gain ramps per sample; the cutoff is the chunk's end value.
          */
         inline void applyExpression(const ExpressionRouting& routing,
                                     const VoiceExpression& expression,
                                     VoiceToneFilter& tone,
                                     float* const* channels,
                                     int numChannels,
                                     int count,
                                     float sampleRate)
         {
            if (!expression.active() || count <= 0)
               return;
            if (routing.has(ExpressionTarget::Cutoff))
               tone.process(channels, numChannels, count, expressionCutoff(routing, expression.value()), sampleRate);
            if (routing.has(ExpressionTarget::Volume))
            {
               const float from = expressionGain(routing, expression.from());
               const float step = (expressionGain(routing, expression.value()) - from) / static_cast<float>(count);
               for (int ch = 0; ch < numChannels; ++ch)
               {
                  for (int i = 0; i < count; ++i)
                     channels[ch][i] *= from + step * static_cast<float>(i + 1);
               }
            }
         }

      } // namespace dsp
   } // namespace wasm
} // namespace bespoke
