/**
 * BespokeSynth WASM - Canvas live cables: what each cable carries, drawn on it
 *
 * render() lists the outputs whose cables are on screen (signalWatches); the host hands that
 * list to the playing engine and feeds back its taps once a frame (feedSignals). An audio cable
 * then draws its waveform, a modulation cable a dot at its value, a note cable a dot per note.
 * A stopped transport, activity Off or an unfed tap leaves the plain cable, and asks for no
 * frames. See SignalTaps.h and docs/wasm/audio.md#signal-taps.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         /** Below this peak (-80 dB) a cable carries nothing worth showing. */
         constexpr float kSilentPeak = 1.0e-4f;
         /** Frames searched for a rising zero crossing, so a steady tone stands still. */
         constexpr int kTriggerSlack = 40;

         SignalTapKind kindOf(const SignalTap& tap)
         {
            return static_cast<SignalTapKind>(tap.kind);
         }

         float midOf(const SignalTap& tap, int back)
         {
            const int at = signalTapIndex(tap, back);
            return (tap.low[at] + tap.high[at]) * 0.5f;
         }

         /** Whether output `port` of the module runs 0..1 (PortDescriptor::unipolar). */
         bool outputIsUnipolar(const Module& module, int port)
         {
            const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(module.getType());
            if (!adapter)
               return false;
            const auto outputs = adapter->outputPorts();
            return port >= 0 && static_cast<size_t>(port) < outputs.size() && outputs[static_cast<size_t>(port)].unipolar;
         }

         /** One colour per pitch class, so a melody reads as a run of colours. */
         Color pitchColor(int pitch)
         {
            const float hue = static_cast<float>(((pitch % 12) + 12) % 12) / 12.0f * 6.0f;
            const float x = 1.0f - std::fabs(std::fmod(hue, 2.0f) - 1.0f);
            const float low = 0.35f;
            float r = low, g = low, b = low;
            const float span = 1.0f - low;
            switch (static_cast<int>(hue))
            {
               case 0:
                  r += span;
                  g += span * x;
                  break;
               case 1:
                  r += span * x;
                  g += span;
                  break;
               case 2:
                  g += span;
                  b += span * x;
                  break;
               case 3:
                  g += span * x;
                  b += span;
                  break;
               case 4:
                  r += span * x;
                  b += span;
                  break;
               default:
                  r += span;
                  b += span * x;
                  break;
            }
            return Color(r, g, b, 1.0f);
         }

         Color mix(const Color& a, const Color& b, float t)
         {
            return Color(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
         }

         void formatDb(float linear, char* buf, size_t len)
         {
            if (linear < 3.2e-5f) // under -90 dB
               snprintf(buf, len, "-inf");
            else
               snprintf(buf, len, "%.1f", 20.0f * std::log10(linear));
         }

         const char* const kNoteNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
      }

      void ModuleCanvas::setCableActivity(CableActivity activity)
      {
         Lock lock(mMutex);
         mCableActivity = activity;
      }

      ModuleCanvas::CableActivity ModuleCanvas::cableActivity() const
      {
         ReadLock lock(mMutex);
         return mCableActivity;
      }

      std::vector<SignalWatch> ModuleCanvas::signalWatches() const
      {
         ReadLock lock(mMutex);
         return mSignalWatches;
      }

      uint32_t ModuleCanvas::signalWatchGeneration() const
      {
         ReadLock lock(mMutex);
         return mSignalWatchGeneration;
      }

      ModuleCanvas::CableSignal ModuleCanvas::cableSignal(int sourceId, int sourcePort) const
      {
         ReadLock lock(mMutex);
         for (size_t i = 0; i < mSignalWatches.size() && i < mWatchStates.size(); ++i)
         {
            if (mSignalWatches[i].moduleId == sourceId && mSignalWatches[i].port == sourcePort)
               return static_cast<CableSignal>(mWatchStates[i]);
         }
         return CableSignal::Plain;
      }

      bool ModuleCanvas::liveCablesLocked() const
      {
         return mCableActivity != CableActivity::Off && mTransport && mTransport->isPlaying();
      }

      void ModuleCanvas::feedSignals(const SignalTapBus* bus, double nowSeconds)
      {
         ReadLock lock(mMutex);
         mLiveNow = nowSeconds;
         // Panels show where their module is only while a tap says so.
         for (const int id : mPhasedModules)
         {
            const auto it = mModules.find(id);
            if (it != mModules.end())
               it->second->setLivePhase(-1.0f);
         }
         mPhasedModules.clear();
         if (!bus || bus->count == 0 || !liveCablesLocked())
         {
            if (mSignals)
               mSignals->count = 0;
            mPulseTracks.clear();
            return;
         }
         if (!mSignals)
            mSignals = std::make_unique<SignalTapBus>();
         std::memcpy(mSignals.get(), bus, static_cast<size_t>(signalTapBusBytes(bus->count)));
         mSignals->count = std::min<uint32_t>(bus->count, static_cast<uint32_t>(kMaxSignalTaps));
         for (uint32_t slot = 0; slot < mSignals->count; ++slot)
         {
            const SignalTap& tap = mSignals->taps[slot];
            const auto it = tap.phase >= 0.0f ? mModules.find(tap.moduleId) : mModules.end();
            if (it == mModules.end())
               continue;
            it->second->setLivePhase(std::min(tap.phase, 1.0f));
            mPhasedModules.push_back(tap.moduleId);
         }

         // New notes and pulses start travelling now; the ones already on their way keep going.
         mPulseScratch.clear();
         for (uint32_t slot = 0; slot < mSignals->count; ++slot)
         {
            const SignalTap& tap = mSignals->taps[slot];
            const SignalTapKind kind = kindOf(tap);
            if (kind != SignalTapKind::Note && kind != SignalTapKind::Pulse)
               continue;
            PulseTrack track;
            bool known = false;
            for (const PulseTrack& old : mPulseTracks)
            {
               if (old.moduleId == tap.moduleId && old.port == tap.port)
               {
                  track = old;
                  known = true;
                  break;
               }
            }
            track.moduleId = tap.moduleId;
            track.port = tap.port;
            track.pulse = kind == SignalTapKind::Pulse;
            if (known)
            {
               uint32_t fresh = tap.events - track.seen;
               if (fresh > 4)
                  fresh = 4;
               for (uint32_t i = 0; i < fresh; ++i)
               {
                  const uint32_t event = (tap.events - fresh + i) % kSignalTapEvents;
                  const int at = track.next++ % 4;
                  track.start[at] = nowSeconds;
                  track.pitch[at] = tap.eventPitch[event];
                  track.velocity[at] = tap.eventVelocity[event];
               }
            }
            track.seen = tap.events;
            mPulseScratch.push_back(track);
         }
         mPulseTracks.swap(mPulseScratch);
      }

      const SignalTap* ModuleCanvas::signalTapLocked(int moduleId, int port) const
      {
         if (!mSignals || !liveCablesLocked())
            return nullptr;
         for (uint32_t slot = 0; slot < mSignals->count; ++slot)
         {
            const SignalTap& tap = mSignals->taps[slot];
            if (tap.moduleId == moduleId && tap.port == port)
               return &tap;
         }
         return nullptr;
      }

      int ModuleCanvas::watchSlotLocked(int moduleId, int port)
      {
         for (size_t i = 0; i < mWatchScratch.size(); ++i)
         {
            if (mWatchScratch[i].moduleId == moduleId && mWatchScratch[i].port == port)
               return static_cast<int>(i);
         }
         if (mWatchScratch.size() >= static_cast<size_t>(kMaxSignalTaps))
            return -1;
         mWatchScratch.push_back({ moduleId, port });
         mWatchStateScratch.push_back(static_cast<uint8_t>(CableSignal::Plain));
         return static_cast<int>(mWatchScratch.size()) - 1;
      }

      void ModuleCanvas::styleLiveCableLocked(const Connection& conn, Cable& cable)
      {
         const int slot = watchSlotLocked(conn.sourceModuleId, conn.sourcePortIndex);
         const SignalTap* tap = slot >= 0 ? signalTapLocked(conn.sourceModuleId, conn.sourcePortIndex) : nullptr;
         if (!tap)
            return; // not fed yet: the plain cable
         const SignalTapKind kind = kindOf(*tap);
         const Color grey(0.42f, 0.42f, 0.46f, 1.0f);
         const auto silent = [&]()
         {
            cable.color = mix(cable.color, grey, 0.55f);
            cable.color.a *= 0.42f;
            cable.thickness *= 0.45f;
            mWatchStateScratch[static_cast<size_t>(slot)] = static_cast<uint8_t>(CableSignal::Silent);
         };
         const auto active = [&]()
         {
            mWatchStateScratch[static_cast<size_t>(slot)] = static_cast<uint8_t>(CableSignal::Active);
         };

         if (kind == SignalTapKind::None)
         {
            silent(); // the source does not run
            return;
         }

         if (kind == SignalTapKind::Audio)
         {
            float peak = 0.0f, meanSquare = 0.0f;
            signalTapLevel(*tap, kSignalTapFrames, peak, meanSquare);
            if (!(peak > kSilentPeak))
            {
               silent();
               return;
            }
            active();
            const float level = std::min(1.0f, std::sqrt(peak));
            cable.thickness *= 0.6f + 0.6f * level;
            cable.color.a *= 0.55f + 0.45f * level;
            if (mCableActivity != CableActivity::Full)
               return;

            // The newest frames run from the source end; quiet signals are drawn taller than they are.
            const float length = std::hypot(cable.curve.x2 - cable.curve.x1, cable.curve.y2 - cable.curve.y1);
            const int available = signalTapAvailable(*tap);
            const int frames = std::min({ static_cast<int>(length / 4.0f), CableCurve::kMaxSegments / 2, available });
            if (frames < 4)
               return;
            int anchor = 0;
            const int slack = std::min(available - frames - 1, kTriggerSlack);
            for (int back = 0; back < slack; ++back)
            {
               if (midOf(*tap, back + 1) < 0.0f && midOf(*tap, back) >= 0.0f)
               {
                  anchor = back;
                  break;
               }
            }
            const size_t cableIndex = static_cast<size_t>(&cable - mCableScratch.data());
            if ((cableIndex + 1) * static_cast<size_t>(kMaxWavePoints) > mWaveScratch.size())
               return;
            float* wave = mWaveScratch.data() + cableIndex * static_cast<size_t>(kMaxWavePoints);
            const float gain = std::min(4.0f, 1.0f / std::sqrt(peak));
            const auto lowOf = [&](int frame)
            {
               return std::clamp(tap->low[signalTapIndex(*tap, anchor + frame)] * gain, -1.0f, 1.0f);
            };
            const auto highOf = [&](int frame)
            {
               return std::clamp(tap->high[signalTapIndex(*tap, anchor + frame)] * gain, -1.0f, 1.0f);
            };
            // The value where frame `f - 1` meets frame `f`: inside both ranges when they overlap,
            // in the gap between them when they do not.
            const auto boundary = [&](int f)
            {
               if (f <= 0)
                  return (lowOf(0) + highOf(0)) * 0.5f;
               if (f >= frames)
                  return (lowOf(frames - 1) + highOf(frames - 1)) * 0.5f;
               const float low = std::max(lowOf(f - 1), lowOf(f));
               const float high = std::min(highOf(f - 1), highOf(f));
               const float mid = (lowOf(f - 1) + highOf(f - 1) + lowOf(f) + highOf(f)) * 0.25f;
               return low <= high ? std::clamp(mid, low, high) : (low + high) * 0.5f;
            };
            // Two points a frame: where it starts, and its turning point when it has one. A slow
            // wave comes out as its own line, a fast one as the band between its min and max.
            int count = 0;
            float start = boundary(0);
            for (int f = 0; f < frames; ++f)
            {
               const float end = boundary(f + 1);
               const float low = lowOf(f);
               const float high = highOf(f);
               const float above = high - std::max(start, end);
               const float below = std::min(start, end) - low;
               constexpr float kTurn = 0.02f;
               float inside = (start + end) * 0.5f;
               if (above > kTurn || below > kTurn)
                  inside = above >= below ? high : low;
               wave[count++] = start;
               wave[count++] = inside;
               start = end;
            }
            wave[count++] = start;
            cable.wave = wave;
            cable.waveCount = count;
            cable.waveHeight = 9.0f * mScale;
            return;
         }

         if (kind == SignalTapKind::Modulation)
         {
            active();
            const auto source = mModules.find(conn.sourceModuleId);
            const bool unipolar = source != mModules.end() && outputIsUnipolar(*source->second, conn.sourcePortIndex);
            const float t = std::clamp(unipolar ? tap->value : (tap->value + 1.0f) * 0.5f, 0.0f, 1.0f);
            cable.thickness *= 0.8f;
            cable.color.a *= 0.8f;
            float x = 0.0f, y = 0.0f;
            cable.curve.point(0.04f + 0.92f * t, x, y);
            Color halo = cable.color;
            halo.a = 0.35f;
            mCableDots.push_back({ x, y, std::max(2.5f, 5.0f * mScale), halo });
            mCableDots.push_back({ x, y, std::max(1.5f, 2.8f * mScale), mix(cable.color, Color(1.0f, 1.0f, 1.0f, 1.0f), 0.6f) });
            return;
         }

         // Notes and pulses: quiet until one comes, then a dot travels the cable.
         active();
         cable.thickness *= 0.7f;
         cable.color.a *= 0.6f;
         for (const PulseTrack& track : mPulseTracks)
         {
            if (track.moduleId != conn.sourceModuleId || track.port != conn.sourcePortIndex)
               continue;
            for (int i = 0; i < 4; ++i)
            {
               const double age = mLiveNow - track.start[i];
               if (age < 0.0 || age >= kPulseSeconds)
                  continue;
               const float t = static_cast<float>(age / kPulseSeconds);
               float x = 0.0f, y = 0.0f;
               cable.curve.point(t, x, y);
               Color color = track.pulse ? mix(conn.color, Color(1.0f, 1.0f, 1.0f, 1.0f), 0.5f) : pitchColor(track.pitch[i]);
               color.a = 1.0f - 0.5f * t;
               const float size = 0.6f + 0.4f * static_cast<float>(track.velocity[i]) / 127.0f;
               Color halo = color;
               halo.a *= 0.35f;
               mCableDots.push_back({ x, y, std::max(3.0f, 6.5f * mScale) * size, halo });
               mCableDots.push_back({ x, y, std::max(1.8f, 3.6f * mScale) * size, color });
            }
            break;
         }
      }

      void ModuleCanvas::renderCableDots(Renderer2D& renderer)
      {
         for (const CableDot& dot : mCableDots)
         {
            renderer.fillColor(dot.color);
            renderer.circle(dot.x, dot.y, dot.radius);
            renderer.fill();
         }
      }

      bool ModuleCanvas::liveModulationAmountLocked(int moduleId, int destPort, float& amount) const
      {
         amount = 0.0f;
         bool fed = false;
         for (const Connection& conn : mConnections)
         {
            if (conn.destModuleId != moduleId || conn.destPortIndex != destPort)
               continue;
            const SignalTap* tap = signalTapLocked(conn.sourceModuleId, conn.sourcePortIndex);
            if (!tap || kindOf(*tap) == SignalTapKind::None)
               continue;
            fed = true;
            const auto source = mModules.find(conn.sourceModuleId);
            const bool sourceUnipolar = source != mModules.end() && outputIsUnipolar(*source->second, conn.sourcePortIndex);
            // As the engine's routeMapping: the signal in the cable's polarity.
            float signal = tap->value;
            if (conn.modBipolar && sourceUnipolar)
               signal = signal * 2.0f - 1.0f;
            else if (!conn.modBipolar && !sourceUnipolar)
               signal = signal * 0.5f + 0.5f;
            amount += conn.modDepth * signal;
         }
         return fed;
      }

      void ModuleCanvas::renderCableScope(Renderer2D& renderer, int viewWidth, int viewHeight)
      {
         if (mHoverCable < 0 || static_cast<size_t>(mHoverCable) >= mConnections.size() || mHoverModuleId >= 0)
            return;
         const Connection& conn = mConnections[static_cast<size_t>(mHoverCable)];
         const SignalTap* tap = signalTapLocked(conn.sourceModuleId, conn.sourcePortIndex);
         if (!tap)
            return;
         const SignalTapKind kind = kindOf(*tap);
         constexpr float kWidth = 150.0f;
         constexpr float kHeight = 68.0f;
         constexpr float kPad = 6.0f;
         constexpr float kFont = 9.5f;
         float boxX = mLastMouseX + 14.0f;
         float boxY = mLastMouseY + 16.0f;
         if (boxX + kWidth > static_cast<float>(viewWidth) - 4.0f)
            boxX = std::max(4.0f, mLastMouseX - kWidth - 8.0f);
         if (boxY + kHeight > static_cast<float>(viewHeight) - 4.0f)
            boxY = std::max(kTitleBarHeight, mLastMouseY - kHeight - 8.0f);

         renderer.fillColor(Color(0.07f, 0.07f, 0.09f, 0.96f));
         renderer.roundedRect(boxX, boxY, kWidth, kHeight, 3.0f);
         renderer.fill();
         renderer.strokeColor(conn.color);
         renderer.strokeWidth(1.0f);
         renderer.roundedRect(boxX, boxY, kWidth, kHeight, 3.0f);
         renderer.stroke();

         char text[64];
         const float plotX = boxX + kPad;
         const float plotY = boxY + kPad;
         const float plotW = kWidth - 2.0f * kPad;
         const float plotH = kHeight - 2.0f * kPad - 14.0f;
         const float textY = textBaselineFromTop(boxY + kHeight - kPad - 10.0f, kFont);
         if (kind == SignalTapKind::Note || kind == SignalTapKind::Pulse)
         {
            if (tap->events == 0)
               snprintf(text, sizeof(text), kind == SignalTapKind::Note ? "no notes yet" : "no pulses yet");
            else if (kind == SignalTapKind::Pulse)
               snprintf(text, sizeof(text), "%u pulses", tap->events);
            else
            {
               const uint32_t last = (tap->events - 1u) % kSignalTapEvents;
               const int pitch = tap->eventPitch[last];
               snprintf(text, sizeof(text), "%s%d  vel %d  (%u notes)", kNoteNames[pitch % 12], pitch / 12 - 1,
                        tap->eventVelocity[last], tap->events);
            }
            drawText(renderer, plotX, textBaselineCentered(boxY + kHeight * 0.5f, kFont), text, UITheme::kTextPrimary, kFont);
            return;
         }

         // The whole ring as a min / max band, oldest on the left.
         float peak = 0.0f, meanSquare = 0.0f;
         signalTapLevel(*tap, kSignalTapFrames, peak, meanSquare);
         const float full = kind == SignalTapKind::Audio ? std::max(1.0f, peak) : 1.0f;
         renderer.strokeColor(Color(0.3f, 0.3f, 0.34f, 1.0f));
         renderer.strokeWidth(1.0f);
         renderer.line(plotX, plotY + plotH * 0.5f, plotX + plotW, plotY + plotH * 0.5f);
         const int available = signalTapAvailable(*tap);
         renderer.strokeColor(conn.color);
         renderer.strokeWidth(std::max(1.0f, plotW / static_cast<float>(kSignalTapFrames)));
         for (int back = 0; back < available; ++back)
         {
            const int at = signalTapIndex(*tap, back);
            const float x = plotX + plotW * (1.0f - (static_cast<float>(back) + 0.5f) / static_cast<float>(kSignalTapFrames));
            const float top = plotY + plotH * 0.5f * (1.0f - std::clamp(tap->high[at] / full, -1.0f, 1.0f));
            const float bottom = plotY + plotH * 0.5f * (1.0f - std::clamp(tap->low[at] / full, -1.0f, 1.0f));
            renderer.line(x, top - 0.5f, x, bottom + 0.5f);
         }
         if (kind == SignalTapKind::Audio)
         {
            char peakText[16], rmsText[16];
            formatDb(peak, peakText, sizeof(peakText));
            formatDb(std::sqrt(meanSquare), rmsText, sizeof(rmsText));
            snprintf(text, sizeof(text), "peak %s dB  rms %s dB", peakText, rmsText);
         }
         else
         {
            snprintf(text, sizeof(text), "value %.2f", tap->value);
         }
         drawText(renderer, plotX, textY, text, UITheme::kTextPrimary, kFont);
      }

   } // namespace wasm
} // namespace bespoke
