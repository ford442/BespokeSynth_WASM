/**
 * BespokeSynth WASM - Render-test scenes (?renderTest=1 / =2 / =3), built with BESPOKE_WASM_RENDER_TESTS
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "RenderTestScenes.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WidgetPainter.h"
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      void ModuleCanvas::setupCanonicalRenderTestScene()
      {
         Lock lock(mMutex);
         UndoSuppressor suppress(mUndoSuppressDepth);
         mUndoStack.clear();
         clearUserModules();
         setViewTransform(0.0f, 80.0f, 1.0f);

         if (mTransport)
         {
            mTransport->setPosition(20.0f, 50.0f);
            mTransport->setBPM(128.0f);
            mTransport->setPlaying(false);
            mTransport->setControlValue("swing", 0.15f);
         }
         if (mScaleModule)
         {
            mScaleModule->setPosition(290.0f, 50.0f);
            mScaleModule->setControlValue("root", 0.0f);
            mScaleModule->setControlValue("type", 0.0f);
         }

         const int seqId = createModule("stepsequencer", 80.0f, 310.0f);
         const int oscId = createModule("oscillator", 280.0f, 160.0f);
         const int filterId = createModule("filter", 470.0f, 170.0f);
         const int gainId = createModule("gain", 650.0f, 180.0f);
         const int lfoId = createModule("lfo", 280.0f, 310.0f);
         const int outputId = createModule("output", 820.0f, 190.0f);

         if (auto* seq = getModule(seqId))
         {
            seq->setControlValue("pattern", static_cast<float>(0x1111));
            seq->setControlValue("pitch", 60.0f);
            seq->setControlValue("gate", 0.8f);
         }
         if (auto* osc = getModule(oscId))
         {
            osc->setControlValue("frequency", 440.0f);
            osc->setControlValue("volume", 0.75f);
            osc->setControlValue("waveform", 0.0f);
         }
         if (auto* filter = getModule(filterId))
         {
            filter->setControlValue("cutoff", 1800.0f);
            filter->setControlValue("resonance", 0.65f);
            filter->setControlValue("type", 0.0f);
         }
         if (auto* gain = getModule(gainId))
            gain->setControlValue("gain", 0.7f);
         if (auto* lfo = getModule(lfoId))
         {
            lfo->setControlValue("rate", 2.5f);
            lfo->setControlValue("depth", 0.6f);
            lfo->setControlValue("shape", 0.0f);
         }

         if (seqId > 0 && oscId > 0)
            connectModules(seqId, 0, oscId, 0);
         if (oscId > 0 && filterId > 0)
            connectModules(oscId, 0, filterId, 0);
         if (filterId > 0 && gainId > 0)
            connectModules(filterId, 0, gainId, 0);
         if (gainId > 0 && outputId > 0)
            connectModules(gainId, 0, outputId, 0);
         if (lfoId > 0 && filterId > 0)
            connectModules(lfoId, 0, filterId, 1);

         publishAudioGraphSnapshotLocked();
      }

      void ModuleCanvas::setupLiveRenderTestScene()
      {
         int seqId = 0, oscId = 0, compId = 0, chorusId = 0, pannerId = 0, outputId = 0, lfoId = 0;
         {
            Lock lock(mMutex);
            UndoSuppressor suppress(mUndoSuppressDepth);
            mUndoStack.clear();
            clearUserModules();
            setViewTransform(0.0f, 0.0f, 1.0f);
            mCableActivity = CableActivity::Full;

            if (mTransport)
            {
               mTransport->setPosition(20.0f, 50.0f);
               mTransport->setBPM(120.0f);
               mTransport->setControlValue("swing", 0.0f);
               // Playing, so the cables draw their taps; nothing starts audio in a render test.
               mTransport->setPlaying(true);
            }
            if (mScaleModule)
            {
               mScaleModule->setPosition(290.0f, 50.0f);
               mScaleModule->setControlValue("root", 0.0f);
               mScaleModule->setControlValue("type", 0.0f);
            }

            seqId = createModule("stepsequencer", 20.0f, 170.0f);
            oscId = createModule("oscillator", 250.0f, 160.0f);
            compId = createModule("compressor", 470.0f, 150.0f);
            chorusId = createModule("chorus", 690.0f, 150.0f);
            pannerId = createModule("panner", 910.0f, 150.0f);
            outputId = createModule("output", 1110.0f, 170.0f);
            lfoId = createModule("lfo", 250.0f, 360.0f);
            const int distortionId = createModule("distortion", 690.0f, 330.0f);
            (void)distortionId;

            connectModules(seqId, 0, oscId, 0);
            connectModules(oscId, 0, compId, 0);
            connectModules(compId, 0, chorusId, 0);
            connectModules(chorusId, 0, pannerId, 0);
            connectModules(pannerId, 0, outputId, 0);
            UndoConnection modulation = defaultCableLocked(lfoId, 0, compId, controlPortOf(*mModules.at(compId), "ratio"));
            modulation.modDepth = 0.4f;
            connectLocked(modulation);
            publishAudioGraphSnapshotLocked();
         }

         // Frozen taps: a loud tone, a quieter one, silence after the chorus, an LFO value, a note on its way.
         static SignalTapBus bus;
         bus = SignalTapBus{};
         const int sources[] = { seqId, oscId, compId, chorusId, pannerId, lfoId };
         const SignalTapKind kinds[] = { SignalTapKind::Note,  SignalTapKind::Audio, SignalTapKind::Audio,
                                         SignalTapKind::Audio, SignalTapKind::Audio, SignalTapKind::Modulation };
         bus.count = 6;
         for (int i = 0; i < 6; ++i)
            resetSignalTap(bus.taps[i], sources[i], 0, kinds[i]);
         const auto tone = [](SignalTap& tap, float amplitude, float cyclesPerFrame)
         {
            float samples[kSignalTapFrames * kSignalTapDecimation];
            for (int i = 0; i < kSignalTapFrames * kSignalTapDecimation; ++i)
            {
               const float phase = cyclesPerFrame * static_cast<float>(i) / static_cast<float>(kSignalTapDecimation);
               samples[i] = amplitude * std::sin(6.2831853f * phase) * (0.75f + 0.25f * std::sin(6.2831853f * phase * 3.0f));
            }
            writeSignalTap(tap, samples, nullptr, kSignalTapFrames * kSignalTapDecimation);
         };
         tone(bus.taps[1], 0.8f, 0.07f);
         tone(bus.taps[2], 0.25f, 0.07f);
         // The LFO's last quarter cycle, ending at 0.4, three eighths of the way through its wave.
         {
            float samples[kSignalTapFrames * kSignalTapDecimation];
            for (int i = 0; i < kSignalTapFrames * kSignalTapDecimation; ++i)
               samples[i] = 0.4f + 0.5f * (1.0f - static_cast<float>(i + 1) / static_cast<float>(kSignalTapFrames * kSignalTapDecimation));
            writeSignalTap(bus.taps[5], samples, nullptr, kSignalTapFrames * kSignalTapDecimation);
         }
         bus.taps[5].phase = 0.375f;
         bus.taps[0].phase = 4.5f / 16.0f; // the sequencer is on its fifth step
         feedSignals(&bus, 0.0);
         writeSignalTapEvent(bus.taps[0], 64, 0.9f);
         feedSignals(&bus, 0.0);
         feedSignals(&bus, kPulseSeconds * 0.45);

         // The pointer rests on the LFO's cable: its scope is part of the frame.
         Lock lock(mMutex);
         const auto lfo = mModules.find(lfoId);
         const auto comp = mModules.find(compId);
         if (lfo != mModules.end() && comp != mModules.end() && mConnections.size() == 6)
         {
            float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
            cableScreenEnds(mConnections[5], x1, y1, x2, y2);
            CableCurve(x1, y1, x2, y2, kCableSag).point(0.45f, mLastMouseX, mLastMouseY);
            mHoverModuleId = -1;
            mHoverCable = 5; // the modulation cable, connected last
         }
      }

      void ModuleCanvas::setupDrumRenderTestScene()
      {
         Lock lock(mMutex);
         UndoSuppressor suppress(mUndoSuppressDepth);
         mUndoStack.clear();
         clearUserModules();
         setViewTransform(0.0f, 80.0f, 1.0f);

         if (mTransport)
         {
            mTransport->setPosition(20.0f, 50.0f);
            mTransport->setBPM(120.0f);
            mTransport->setPlaying(false);
            mTransport->setControlValue("swing", 0.0f);
         }
         if (mScaleModule)
         {
            mScaleModule->setPosition(290.0f, 50.0f);
            mScaleModule->setControlValue("root", 0.0f);
            mScaleModule->setControlValue("type", 0.0f);
         }

         const int drumsId = createModule("drumseq", 20.0f, 170.0f);
         const int noiseId = createModule("noise", 20.0f, 340.0f);
         const int kickId = createModule("oscillator", 290.0f, 160.0f);
         const int snareId = createModule("adsr", 290.0f, 290.0f);
         const int hatId = createModule("adsr", 290.0f, 420.0f);
         const int mixerId = createModule("mixer", 500.0f, 190.0f);
         const int compId = createModule("compressor", 690.0f, 190.0f);
         const int outputId = createModule("output", 900.0f, 210.0f);

         if (auto* drums = getModule(drumsId))
         {
            drums->setControlValue("kick", static_cast<float>(0x1111)); // four on the floor
            drums->setControlValue("snare", static_cast<float>(0x1010));
            drums->setControlValue("hat", static_cast<float>(0x4444)); // off-beats
            drums->setControlValue("tom", 0.0f);
            drums->setControlValue("kickpitch", 33.0f);
            drums->setControlValue("gate", 0.4f);
         }
         if (auto* noise = getModule(noiseId))
            noise->setControlValue("volume", 0.6f);
         if (auto* kick = getModule(kickId))
         {
            kick->setControlValue("frequency", 55.0f);
            kick->setControlValue("volume", 0.9f);
            kick->setControlValue("waveform", 0.0f);
         }
         if (auto* snare = getModule(snareId))
         {
            snare->setControlValue("attack", 1.0f);
            snare->setControlValue("decay", 90.0f);
            snare->setControlValue("sustain", 0.0f);
            snare->setControlValue("release", 40.0f);
         }
         if (auto* hat = getModule(hatId))
         {
            hat->setControlValue("attack", 1.0f);
            hat->setControlValue("decay", 25.0f);
            hat->setControlValue("sustain", 0.0f);
            hat->setControlValue("release", 15.0f);
         }
         if (auto* mixer = getModule(mixerId))
         {
            mixer->setControlValue("level1", 0.9f);
            mixer->setControlValue("level2", 0.6f);
            mixer->setControlValue("level3", 0.35f);
            mixer->setControlValue("master", 0.9f);
         }
         if (auto* comp = getModule(compId))
         {
            comp->setControlValue("threshold", -18.0f);
            comp->setControlValue("ratio", 4.0f);
            comp->setControlValue("makeup", 3.0f);
         }

         if (drumsId > 0)
         {
            connectModules(drumsId, 0, kickId, 0); // Kick → oscillator Pitch
            connectModules(drumsId, 1, snareId, 1); // Snare → ADSR Gate
            connectModules(drumsId, 2, hatId, 1); // Hat → ADSR Gate
            if (mTransport)
               connectModules(mTransport->getId(), 0, drumsId, 0);
         }
         connectModules(noiseId, 0, snareId, 0);
         connectModules(noiseId, 0, hatId, 0);
         connectModules(kickId, 0, mixerId, 0);
         connectModules(snareId, 0, mixerId, 1);
         connectModules(hatId, 0, mixerId, 2);
         connectModules(mixerId, 0, compId, 0);
         connectModules(compId, 0, outputId, 0);

         publishAudioGraphSnapshotLocked();
      }

      void drawPrimitivesTestScene(Renderer2D& r, float width, float height)
      {
         r.fillColor(Color(0.09f, 0.09f, 0.1f, 1.0f));
         r.rect(0.0f, 0.0f, width, height);
         r.fill();

         // Clipping, read back by tests/e2e/pixel-exact.spec.ts: solid red outside its clip rect
         // must not show, and what follows resetScissor is whole again.
         WidgetPainter painter(r);
         r.fillColor(Color(0.0f, 0.0f, 1.0f, 1.0f));
         r.rect(20.0f, 20.0f, 100.0f, 60.0f);
         r.fill();
         r.scissor(40.0f, 30.0f, 50.0f, 20.0f);
         r.fillColor(Color(1.0f, 0.0f, 0.0f, 1.0f));
         r.rect(20.0f, 20.0f, 100.0f, 60.0f);
         r.fill();
         r.save();
         r.scissor(60.0f, 40.0f, 10.0f, 5.0f);
         r.fillColor(Color(1.0f, 1.0f, 1.0f, 1.0f));
         r.rect(20.0f, 20.0f, 100.0f, 60.0f);
         r.fill();
         r.restore();
         r.resetScissor();
         r.fillColor(Color(0.0f, 1.0f, 0.0f, 1.0f));
         r.rect(140.0f, 20.0f, 100.0f, 60.0f);
         r.fill();

         // Every widget at three sizes and at fractional positions, where a fixed edge width shows.
         const float scales[] = { 0.5f, 1.0f, 2.3f };
         float y = 100.3f;
         for (const float s : scales)
         {
            float x = 20.4f;
            const auto next = [&](float w)
            {
               const float at = x;
               x += (w + 14.0f) * s;
               return at;
            };
            painter.drawKnob(next(48.0f) + 24.0f * s, y + 24.0f * s, 24.0f * s, 0.65f, UITheme::kKnobBg, UITheme::kKnobFg);
            painter.drawSlider(next(80.0f), y, 80.0f * s, 16.0f * s, 0.6f, UITheme::kBgTrack, UITheme::kAccentAmber);
            r.fillColor(UITheme::kAccentCyan);
            painter.drawToggle(next(44.0f), y, 44.0f * s, 22.0f * s, true);
            r.fillColor(Color(1.0f, 0.2f, 0.1f, 1.0f));
            painter.drawLED(next(16.0f), y, 16.0f * s, 16.0f * s, true);
            painter.drawLED(next(16.0f), y, 16.0f * s, 16.0f * s, false);
            painter.drawVUMeter(next(15.0f), y, 15.0f * s, 48.0f * s, 0.8f, Color(0.2f, 0.8f, 0.3f, 1.0f),
                                Color(1.0f, 0.2f, 0.1f, 1.0f));
            r.fillColor(UITheme::kBgPanel);
            painter.drawPanel(next(70.0f), y, 70.0f * s, 44.0f * s, true);
            painter.drawPanel(next(70.0f), y, 70.0f * s, 44.0f * s, false);
            r.fillColor(UITheme::kAccentMagenta);
            painter.drawButton(next(50.0f), y, 50.0f * s, 18.0f * s, "", false, false);
            y += 54.0f * s;
         }

         // Cables: long, short, steep, dashed and very thin.
         const Cable cables[] = {
            { CableCurve(560.0f, 30.0f, 960.0f, 60.0f, 0.2f), UITheme::kAccentCyan, 2.5f, false },
            { CableCurve(560.0f, 60.0f, 620.0f, 75.0f, 0.2f), UITheme::kAccentAmber, 2.5f, false },
            { CableCurve(990.0f, 30.0f, 1000.0f, 330.0f, 0.2f), UITheme::kAccentGreen, 2.5f, false },
            { CableCurve(700.0f, 90.0f, 960.0f, 110.0f, 0.2f), UITheme::kAccentMagenta, 2.5f, true },
            { CableCurve(560.0f, 180.0f, 960.0f, 200.0f, 0.2f), UITheme::kAccentCyan, 0.4f, false },
         };
         painter.drawCables(cables, sizeof(cables) / sizeof(cables[0]));
      }

   } // namespace wasm
} // namespace bespoke
