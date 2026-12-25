/**
 * BespokeSynth WASM - Sampler adapter
 */

#include "BespokeWasm/adapters/SamplerModuleAdapter.h"
#include "BespokeWasm/BundledKit.h"
#include "BespokeWasm/DspSimd.h"
#include "BespokeWasm/SampleSource.h"
#include "BespokeWasm/SampleStore.h"
#include "BespokeWasm/TuningTable.h"
#include "BespokeWasm/VoiceAllocator.h"
#include "BespokeWasm/dsp/SampleReader.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "volume", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.85f, .offset = offsetof(SamplerParams, volume), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp },
            { .id = 1, .name = "start", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(SamplerParams, start), .flags = kParamClamp },
            { .id = 2, .name = "end", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(SamplerParams, end), .flags = kParamClamp },
            { .id = 3, .name = "loopStart", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(SamplerParams, loopStart), .flags = kParamClamp },
            { .id = 4, .name = "loopEnd", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(SamplerParams, loopEnd), .flags = kParamClamp },
            { .id = 5, .name = "mode", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::Int, .offset = offsetof(SamplerParams, mode) },
            { .id = 6, .name = "root", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 60.0f, .kind = ParamKind::IntRound, .offset = offsetof(SamplerParams, rootPitch) },
            { .id = 7, .name = "pressureTarget", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(SamplerParams, expression.pressureTarget), .flags = kParamClamp, .label = "Pressure to", .choices = dsp::kExpressionTargets },
            { .id = 8, .name = "pressureAmount", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(SamplerParams, expression.pressureAmount), .flags = kParamClamp, .label = "Pressure amt" },
            { .id = 9, .name = "slideTarget", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(SamplerParams, expression.slideTarget), .flags = kParamClamp, .label = "Slide to", .choices = dsp::kExpressionTargets },
            { .id = 10, .name = "slideAmount", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(SamplerParams, expression.slideAmount), .flags = kParamClamp, .label = "Slide amt" },
            { .id = 11, .name = "release", .minValue = 5.0f, .maxValue = 4000.0f, .defaultValue = kDeclickReleaseMs, .offset = offsetof(SamplerParams, release), .flags = kParamClamp, .label = "Release", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 12, .name = "loopCrossfade", .minValue = 0.0f, .maxValue = 500.0f, .defaultValue = 0.0f, .offset = offsetof(SamplerParams, loopCrossfade), .flags = kParamClamp, .label = "Loop xfade", .display = ParamDisplay::Millis },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };

         float midiRate(const float* noteFrequencies, int pitch, int root)
         {
            const float rootHz = noteFrequency(noteFrequencies, root);
            return rootHz > 0.0f ? noteFrequency(noteFrequencies, pitch) / rootHz : 1.0f;
         }

         constexpr int kVoiceChunk = 64;
         /** Fade where playback starts or ends inside the file, which may be anywhere in a wave. */
         constexpr float kEdgeFadeMs = 1.0f;

         bool isOneShot(const SamplerParams& params)
         {
            return params.mode != static_cast<int>(SamplerPlayMode::Loop) && params.mode != static_cast<int>(SamplerPlayMode::Gate);
         }

         /** One block's sample and region, for the voices and for the tails of the ones being replaced. */
         class SamplerRender
         {
         public:
            SamplerRender(const SamplerParams& params, float sampleRate, int outChannels)
            : mParams(params)
            , mSampleRate(sampleRate)
            , mOutChannels(outChannels)
            , mFrames(params.sample ? params.sample->frameCount() : 0)
            , mLeft(params.sample ? params.sample->channelData(0) : nullptr)
            , mRight(params.sample && params.sample->channelCount() == 2 ? params.sample->channelData(1) : mLeft)
            , mEnd(std::min(1.0, static_cast<double>(params.end)) * mFrames)
            {
               if (isOneShot(params) || !ready())
                  return;
               // Gate repeats from loopStart to the end of the region, Loop from loopStart to loopEnd.
               const double end = params.mode == static_cast<int>(SamplerPlayMode::Loop)
                                  ? std::min(mEnd, static_cast<double>(params.loopEnd) * mFrames)
                                  : mEnd;
               mLoop = dsp::SampleLoop::make(static_cast<int>(std::lround(static_cast<double>(params.loopStart) * mFrames)),
                                             std::min(mFrames, static_cast<int>(std::lround(end))),
                                             static_cast<int>(params.loopCrossfade * 0.001f * sampleRate));
            }

            bool ready() const { return mLeft && mFrames > 0; }
            double startPosition() const { return static_cast<double>(mParams.start) * mFrames; }
            dsp::EnvelopeSettings envelope() const
            {
               // A file played from its beginning keeps its own attack.
               return gateEnvelope(mParams.start > 0.0f ? kEdgeFadeMs : 0.0f, mParams.release);
            }

            /** Up to `count` samples of one voice, at its level. Fewer when the sample ends, which also ends the voice. */
            int operator()(SamplerVoice& voice, float* const* out, int count) const
            {
               float rate = voice.rate;
               if (voice.expression.active())
               {
                  voice.expression.advance(count);
                  rate *= pitchBendRatio(voice.expression.value().pitchBend);
               }
               const bool loops = mLoop.on && !voice.oneShot;
               const dsp::SampleReader reader(mLeft, mRight, mFrames, loops ? mLoop : dsp::SampleLoop{});
               const double fadeFrames = std::max(1.0, static_cast<double>(kEdgeFadeMs * 0.001f * mSampleRate * rate));
               int rendered = 0;
               bool ended = false;
               for (; rendered < count; ++rendered)
               {
                  float edge = 1.0f;
                  if (loops)
                  {
                     if (voice.position >= mLoop.end)
                     {
                        voice.position = mLoop.start() + std::fmod(voice.position - mLoop.end, static_cast<double>(mLoop.period));
                        voice.looped = true;
                     }
                  }
                  else if (voice.position >= mEnd)
                  {
                     ended = true;
                     break;
                  }
                  else
                  {
                     edge = static_cast<float>(std::min(1.0, (mEnd - voice.position) / fadeFrames));
                  }
                  float left = 0.0f;
                  float right = 0.0f;
                  reader.read(voice.position, rate, voice.looped, left, right);
                  if (mOutChannels == 2)
                  {
                     out[0][rendered] = left * edge;
                     out[1][rendered] = right * edge;
                  }
                  else
                  {
                     // A stereo file into a one-channel block (processMono) plays its mid.
                     out[0][rendered] = (mRight != mLeft ? (left + right) * 0.5f : left) * edge;
                  }
                  voice.position += rate;
               }
               for (int ch = 0; ch < mOutChannels; ++ch)
                  dsp::scale(out[ch], rendered, voice.velocity * mParams.volume);
               dsp::applyExpression(mParams.expression, voice.expression, voice.tone, out, mOutChannels, rendered, mSampleRate);
               voice.amp.apply(out, mOutChannels, rendered);
               if (ended)
                  voice.amp.reset();
               return rendered;
            }

         private:
            const SamplerParams& mParams;
            float mSampleRate;
            int mOutChannels;
            int mFrames;
            const float* mLeft;
            const float* mRight;
            double mEnd;
            dsp::SampleLoop mLoop;
         };
      }

      ParamTable SamplerModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> SamplerModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> SamplerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void SamplerModuleAdapter::bindParams(int moduleId, const WasmStringMap& extras, void* paramsPtr) const
      {
         (void)moduleId;
         auto& params = paramsOf(paramsPtr);
         bindSampleFromExtras(extras, params.sample, params.handle);
      }

      void SamplerModuleAdapter::finalizeParams(void* paramsPtr) const
      {
         auto& params = paramsOf(paramsPtr);
         if (params.end <= params.start)
            params.end = std::min(1.0f, params.start + 0.01f);
         if (params.loopEnd <= params.loopStart)
            params.loopEnd = std::min(1.0f, params.loopStart + 0.01f);
      }

      void SamplerModuleAdapter::rebindParams(int moduleId, void* paramsPtr) const
      {
         (void)moduleId;
         auto* params = static_cast<SamplerParams*>(paramsPtr);
         // The UI module copied the buffer to this heap under the same id and generation before the snapshot.
         rebindSample(params->sample, params->handle);
      }

      void SamplerModuleAdapter::collectResources(int moduleId, const void* paramsPtr, WasmResourceRefs& refs) const
      {
         (void)moduleId;
         if (const auto* params = static_cast<const SamplerParams*>(paramsPtr))
            collectSample(params->sample, params->handle, refs);
      }

      int SamplerModuleAdapter::outputChannelCount(const void* paramsPtr, const WasmAudioProcessContext& context) const
      {
         (void)context;
         const auto* params = static_cast<const SamplerParams*>(paramsPtr);
         return params && params->sample ? params->sample->channelCount() : 1;
      }

      void SamplerModuleAdapter::processAudio(void* runtimeState,
                                              const void* paramsPtr,
                                              float* const* channels,
                                              const WasmAudioProcessContext& context) const
      {
         if (!runtimeState || !paramsPtr || !channels)
            return;

         auto& state = stateOf(runtimeState);
         const auto& params = paramsOf(paramsPtr);
         const int outChannels = std::min(2, context.numChannels);
         const SamplerRender render(params, context.sampleRate, outChannels);
         const bool oneShot = isOneShot(params);

         if (context.noteSourceKey != state.noteSourceKey)
         {
            state.noteSourceKey = context.noteSourceKey;
            releaseHeldVoices(state.voices, kSamplerVoiceCount);
         }
         for (int i = 0; context.notes && i < context.noteCount; ++i)
         {
            const auto& note = context.notes[i];
            if (isExpressionEvent(note))
            {
               for (SamplerVoice& voice : state.voices)
               {
                  if (!voice.amp.idle() && voice.expression.noteId() == note.noteId)
                     voice.expression.moveTo(note.expression, context.sampleRate);
               }
            }
            else if (isPitchBendEvent(note))
            {
               for (SamplerVoice& voice : state.voices)
               {
                  if (!voice.amp.idle() && voice.pitch == note.pitch)
                     voice.rate = midiRate(context.noteFrequencies, note.pitch, params.rootPitch) * pitchBendRatio(note.pitchBend);
               }
            }
            else if (!note.isNoteOn)
            {
               liftVoices(state.voices, kSamplerVoiceCount, note.pitch, note.noteId, context.downstreamReleaseMs, context.sampleRate);
            }
            else if (render.ready())
            {
               if (!oneShot)
                  endRingingVoices(state.voices, kSamplerVoiceCount);
               SamplerVoice& voice = pickVoice(state.voices, kSamplerVoiceCount, note.pitch, note.noteId);
               if (!voice.amp.idle())
               {
                  // Its last note (a stolen voice, or this key again) fades out under the new one.
                  voice.amp.prepare(render.envelope(), context.sampleRate);
                  state.tail.add(outChannels == 2, [&](float* const* out, int count)
                                 {
                                    return render(voice, out, count);
                                 });
               }
               voice.gated = !oneShot;
               voice.oneShot = oneShot;
               voice.looped = false;
               voice.pitch = note.pitch;
               voice.velocity = std::max(0.0f, std::min(1.0f, note.velocity));
               voice.position = render.startPosition();
               voice.rate = midiRate(context.noteFrequencies, note.pitch, params.rootPitch) * pitchBendRatio(note.pitchBend);
               voice.age = ++state.ageCounter;
               voice.expression.start(gestureOf(note));
               voice.tone.reset();
               voice.amp.reset();
               voice.amp.start();
            }
         }

         for (int ch = 0; ch < outChannels; ++ch)
            std::fill(channels[ch], channels[ch] + context.numSamples, 0.0f);
         if (render.ready())
         {
            float scratch[2][kVoiceChunk];
            float* voiceOut[2] = { scratch[0], scratch[1] };
            for (SamplerVoice& voice : state.voices)
            {
               if (voice.amp.idle())
                  continue;
               voice.amp.prepare(render.envelope(), context.sampleRate);
               for (int start = 0; start < context.numSamples && !voice.amp.idle(); start += kVoiceChunk)
               {
                  const int rendered = render(voice, voiceOut, std::min(kVoiceChunk, context.numSamples - start));
                  for (int ch = 0; ch < outChannels; ++ch)
                     dsp::accumulateScaled(channels[ch] + start, scratch[ch], rendered, 1.0f);
               }
            }
         }
         state.tail.mixInto(channels, outChannels, context.numSamples);
      }

      BESPOKE_REGISTER_MODULE(SamplerModuleAdapter);

   } // namespace wasm
} // namespace bespoke
