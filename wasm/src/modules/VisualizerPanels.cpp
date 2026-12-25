/**
 * BespokeSynth WASM - Canvas UI of the visualizers
 */

#include "BespokeWasm/modules/VisualizerPanels.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WidgetPainter.h"
#include "BespokeWasm/adapters/ChordDisplayerModuleAdapter.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kMeterBar = 9.0f;
         constexpr float kMeterGap = 3.0f;
         constexpr int kMeterSegments = 20;
         constexpr float kMeterHeader = 2.0f * (kMeterBar + kMeterGap) + 12.0f;
         constexpr int kMeterFrames = 1024; // about one screen frame of audio
         constexpr float kHoldFall = 1.0f / 180.0f; // per host frame: three seconds from the top
         constexpr int kClipFrames = 60;

         constexpr float kScopeHeight = 90.0f;
         constexpr float kSpectrumHeight = 90.0f;
         constexpr float kLissajousSize = 160.0f;
         constexpr float kKeysHeight = 50.0f;
         constexpr float kChordHeight = 44.0f;

         const Color kScreen(0.08f, 0.08f, 0.1f, 1.0f);
         const Color kViewerTrace(245.0f / 255.0f, 58.0f / 255.0f, 135.0f / 255.0f, 1.0f); // the desktop's

         void fillRect(Renderer2D& renderer, float x, float y, float w, float h, const Color& color)
         {
            renderer.fillColor(color);
            renderer.beginPath();
            renderer.rect(x, y, w, h);
            renderer.fill();
         }

         /** The newest `count` frames as one channel, (L + R) / 2. */
         void copyMono(const ModuleTap& tap, float* out, int count)
         {
            float right[kTapFrames];
            copyTap(tap, 0, out, count);
            copyTap(tap, 1, right, count);
            for (int i = 0; i < count; ++i)
               out[i] = (out[i] + right[i]) * 0.5f;
         }

         bool isBlackKey(int pitch)
         {
            const int pc = pitch % 12;
            return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
         }
      }

      // --- Audio meter ---

      AudioMeterModule::AudioMeterModule(int id, const WasmModuleAdapter& adapter)
      : GridPanelModule(id, adapter, 170.0f, kMeterHeader)
      {
      }

      bool AudioMeterModule::absorbTap(const ModuleTap& tap)
      {
         const float fullScale = std::max(0.01f, getControlValue("maxlevel"));
         float samples[kMeterFrames];
         for (int channel = 0; channel < 2; ++channel)
         {
            copyTap(tap, channel, samples, kMeterFrames);
            float peak = 0.0f;
            for (const float sample : samples)
               peak = std::max(peak, std::fabs(sample));
            if (peak >= 1.0f)
               mClipFrames = kClipFrames + 1;
            // Square root, as on the desktop: quiet signals stay visible.
            mLevel[channel] = std::sqrt(std::min(1.0f, peak / fullScale));
            mHold[channel] = std::max(mLevel[channel], mHold[channel] - kHoldFall);
         }
         if (mClipFrames > 0)
            --mClipFrames;
         return false;
      }

      bool AudioMeterModule::wantsLiveFrames(bool transportPlaying) const
      {
         return transportPlaying || mHold[0] > 0.0f || mHold[1] > 0.0f || mClipFrames > 0;
      }

      void AudioMeterModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         const float width = headerWidth() * scale;
         const float cell = width / kMeterSegments;
         for (int channel = 0; channel < 2; ++channel)
         {
            const float y = originY + static_cast<float>(channel) * (kMeterBar + kMeterGap) * scale;
            const int lit = static_cast<int>(mLevel[channel] * kMeterSegments + 0.5f);
            const int held = static_cast<int>(mHold[channel] * kMeterSegments + 0.5f) - 1;
            for (int segment = 0; segment < kMeterSegments; ++segment)
            {
               Color color = segment >= 18 ? Color(0.9f, 0.2f, 0.2f, 1.0f)
                                           : (segment >= 15 ? Color(0.9f, 0.8f, 0.2f, 1.0f) : Color(0.2f, 0.8f, 0.35f, 1.0f));
               if (segment >= lit && segment != held)
                  color.a = 0.16f;
               fillRect(renderer, originX + static_cast<float>(segment) * cell, y, cell - 1.0f * scale, kMeterBar * scale,
                        color);
            }
         }
         if (clipped())
         {
            const float font = UITheme::kValueFontSize * scale;
            const float y = originY + (2.0f * (kMeterBar + kMeterGap) + 5.0f) * scale;
            drawText(renderer, originX, textBaselineCentered(y, font), "clipped", Color(0.95f, 0.3f, 0.3f, 1.0f), font);
         }
      }

      // --- Waveform viewer ---

      WaveformViewerModule::WaveformViewerModule(int id, const WasmModuleAdapter& adapter)
      : GridPanelModule(id, adapter, 220.0f, kScopeHeight + 4.0f)
      {
      }

      bool WaveformViewerModule::absorbTap(const ModuleTap& tap)
      {
         constexpr int kPoints = AudioAnalysis::kFftSize;
         const int length = std::max(128, std::min(kTapFrames, intValue("length")));
         float samples[kTapFrames];
         copyMono(tap, samples, length);

         // Two cycles of the trigger frequency (the desktop locks to half of it), if they fit.
         float period = 0.0f;
         std::memcpy(&period, tap.data, sizeof(period));
         const int search = period > 1.0f ? std::min(length / 2, static_cast<int>(period)) : 0;
         int start = 0;
         for (int i = 1; i <= search; ++i)
         {
            if (samples[i - 1] <= 0.0f && samples[i] > 0.0f)
            {
               start = i;
               break;
            }
         }

         // Fit the shown frames to the window, keeping each stretch's peak.
         const int shown = length - search;
         const float gain = getControlValue("drawgain");
         for (int point = 0; point < kPoints; ++point)
         {
            const int from = start + static_cast<int>(static_cast<int64_t>(point) * shown / kPoints);
            const int to = start + static_cast<int>(static_cast<int64_t>(point + 1) * shown / kPoints);
            float value = samples[std::min(from, length - 1)];
            for (int i = from + 1; i < std::min(to, length); ++i)
            {
               if (std::fabs(samples[i]) > std::fabs(value))
                  value = samples[i];
            }
            mWindow[point] = std::max(-1.0f, std::min(1.0f, value * gain));
         }
         return false;
      }

      void WaveformViewerModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         WidgetPainter(renderer).drawLiveScope(originX, originY, headerWidth() * scale, kScopeHeight * scale, mWindow,
                                               kViewerTrace);
      }

      // --- Spectral display ---

      SpectralDisplayModule::SpectralDisplayModule(int id, const WasmModuleAdapter& adapter)
      : GridPanelModule(id, adapter, 220.0f, kSpectrumHeight + 4.0f)
      {
      }

      bool SpectralDisplayModule::absorbTap(const ModuleTap& tap)
      {
         copyMono(tap, mWindow, AudioAnalysis::kFftSize);
         return false;
      }

      void SpectralDisplayModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         const float width = headerWidth() * scale;
         const float height = kSpectrumHeight * scale;
         fillRect(renderer, originX, originY, width, height, kScreen);
         WidgetPainter(renderer).drawLiveSpectrumOf(originX, originY, width, height, mWindow);
      }

      // --- Lissajous ---

      LissajousModule::LissajousModule(int id, const WasmModuleAdapter& adapter)
      : GridPanelModule(id, adapter, kLissajousSize + 2.0f * kSidePad, kLissajousSize + 4.0f)
      {
      }

      bool LissajousModule::absorbTap(const ModuleTap& tap)
      {
         copyTap(tap, 0, mLeft, kPoints + kDelay);
         copyTap(tap, 1, mRight, kPoints + kDelay);
         mSounding = false;
         for (int i = 0; i < kPoints && !mSounding; ++i)
            mSounding = mLeft[i] != 0.0f || mRight[i] != 0.0f;
         return false;
      }

      void LissajousModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         const float size = kLissajousSize * scale;
         fillRect(renderer, originX, originY, size, size, kScreen);
         if (!mSounding)
            return;
         const float zoom = getControlValue("scale");
         const bool oneChannel = getControlValue("autocorrelation") >= 0.5f;
         const float half = size * 0.5f;
         auto place = [&](float value)
         {
            return half + std::max(-1.0f, std::min(1.0f, value * zoom)) * half;
         };
         renderer.strokeColor(Color(0.1f, 1.0f, 0.3f, 0.45f));
         renderer.strokeWidth(1.0f * scale);
         renderer.beginPath();
         for (int i = 0; i < kPoints; ++i)
         {
            const float x = originX + place(mLeft[i]);
            const float y = originY + place(oneChannel ? mLeft[i + kDelay] : mRight[i]);
            if (i == 0)
               renderer.moveTo(x, y);
            else
               renderer.lineTo(x, y);
         }
         renderer.stroke();
      }

      // --- Keyboard display ---

      KeyboardDisplayModule::KeyboardDisplayModule(int id, const WasmModuleAdapter& adapter)
      : GridPanelModule(id, adapter, 240.0f, kKeysHeight + 4.0f)
      {
      }

      bool KeyboardDisplayModule::absorbTap(const ModuleTap& tap)
      {
         std::memcpy(mHeld, tap.data, sizeof(mHeld));
         return false;
      }

      void KeyboardDisplayModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         const int first = std::max(0, std::min(10, intValue("root"))) * 12;
         const int octaves = std::max(1, std::min(6, intValue("octaves")));
         const int last = std::min(127, first + octaves * 12); // and the C on top
         int whites = 0;
         for (int pitch = first; pitch <= last; ++pitch)
            whites += isBlackKey(pitch) ? 0 : 1;
         const float white = headerWidth() * scale / static_cast<float>(std::max(1, whites));
         const float height = kKeysHeight * scale;
         auto keyColor = [this](int pitch, const Color& idle)
         {
            if (!lit(pitch))
               return idle;
            const float strength = 0.45f + 0.55f * static_cast<float>(mHeld[pitch]) / 127.0f;
            return Color(1.0f * strength, 0.6f * strength, 0.15f, 1.0f);
         };

         int index = 0;
         for (int pitch = first; pitch <= last; ++pitch)
         {
            if (isBlackKey(pitch))
               continue;
            fillRect(renderer, originX + static_cast<float>(index) * white, originY, white - 1.0f * scale, height,
                     keyColor(pitch, Color(0.88f, 0.88f, 0.86f, 1.0f)));
            ++index;
         }
         index = 0;
         for (int pitch = first; pitch <= last; ++pitch)
         {
            if (!isBlackKey(pitch))
            {
               ++index;
               continue;
            }
            fillRect(renderer, originX + (static_cast<float>(index) - 0.3f) * white, originY, white * 0.6f,
                     height * 0.6f, keyColor(pitch, Color(0.12f, 0.12f, 0.14f, 1.0f)));
         }
      }

      // --- Chord displayer ---

      ChordDisplayerModule::ChordDisplayerModule(int id, const WasmModuleAdapter& adapter)
      : GridPanelModule(id, adapter, 200.0f, kChordHeight)
      {
      }

      bool ChordDisplayerModule::absorbTap(const ModuleTap& tap)
      {
         const int count = std::min<int>(tap.data[0], kChordMaxNotes);
         const std::vector<uint8_t> seen(tap.data, tap.data + 3 + count);
         if (seen == mSeen)
            return false;
         mSeen = seen;
         mChord.clear();
         if (count == 0)
            return false;
         int pitches[kChordMaxNotes];
         for (int i = 0; i < count; ++i)
            pitches[i] = tap.data[3 + i];
         mChord = ChordDisplayerModuleAdapter::chordName(pitches, count, tap.data[1], tap.data[2]);
         return false;
      }

      void ChordDisplayerModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         const float width = headerWidth() * scale;
         fillRect(renderer, originX, originY, width, (kChordHeight - 4.0f) * scale, kScreen);
         const float font = UITheme::kValueFontSize * 1.2f * scale;
         // One line per matching name, the first two.
         size_t from = 0;
         for (int line = 0; line < 2 && from < mChord.size(); ++line)
         {
            const size_t end = mChord.find("; ", from);
            const std::string name = mChord.substr(from, end == std::string::npos ? std::string::npos : end - from);
            const float y = originY + (12.0f + 17.0f * static_cast<float>(line)) * scale;
            drawText(renderer, originX + 6.0f * scale, textBaselineCentered(y, font), name.c_str(), UITheme::kTextPrimary,
                     font);
            if (end == std::string::npos)
               break;
            from = end + 2;
         }
      }

   } // namespace wasm
} // namespace bespoke
