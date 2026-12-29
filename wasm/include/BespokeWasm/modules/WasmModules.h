/**
 * BespokeSynth WASM - Concrete canvas module declarations
 *
 * Every control module is a SliderPanelModule: the rows come from the adapter's ParamDescriptor
 * table, and a module with something to show draws it in the header above them.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/Module.h"
#include "BespokeWasm/SamplePanelModule.h"
#include "BespokeWasm/SliderPanelModule.h"
#include "BespokeWasm/TuningTable.h"

namespace bespoke
{
   namespace wasm
   {

      /** A waveform preview (click: next shape) over the oscillator's controls. */
      class OscillatorModule : public SliderPanelModule
      {
      public:
         explicit OscillatorModule(int id);
         std::string controlNameAt(float worldX, float worldY) const override;
         bool handleMouseDown(float worldX, float worldY) override;

      protected:
         /** Detune and spread need unison, the pulse width a square, an amount a target. */
         bool rowShown(int row) const override;
         void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;
      };

      class GainModule : public SliderPanelModule
      {
      public:
         explicit GainModule(int id);
      };

      /** Stereo VU meters and a clip light over the limiter switch. */
      class OutputModule : public SliderPanelModule
      {
      public:
         explicit OutputModule(int id);
         /** `limit` is serialized; `meterL`/`meterR` are live pre-limit peaks fed by the canvas each frame. */
         void setControlValue(const std::string& name, float value) override;
         float getControlValue(const std::string& name) const override;
         bool wantsLiveFrames(bool transportPlaying) const override;

      protected:
         void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;

      private:
         float mLevel = 0.0f;
         float mMeter[2] = { 0.0f, 0.0f };
         int mClipHoldFrames = 0;
      };

      /** The response curve over the filter's controls; its point sets cutoff and resonance. */
      class FilterModule : public SliderPanelModule
      {
      public:
         explicit FilterModule(int id);
         std::string controlNameAt(float worldX, float worldY) const override;
         /** A press on the curve's point moves it: across is the cutoff, up the resonance. */
         bool handleMouseDown(float worldX, float worldY) override;
         bool handleMouseDrag(float worldX, float worldY, float dx, float dy) override;
         void handleMouseUp() override;

         /** The response curve's box and the point on it, in world units (drawing and hit tests share them). */
         void curveRect(float& x, float& y, float& w, float& h) const;
         void curvePoint(float& x, float& y) const;

      protected:
         void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;

      private:
         /** Response in dB at `hz` for the shape drawn (two poles; Q from the resonance). */
         float responseDb(float hz) const;
         void setFromCurve(float worldX, float worldY);

         bool mDraggingCurve = false;
      };

      /** The wave (with its phase while playing) over the LFO's controls. */
      class LFOModule : public SliderPanelModule
      {
      public:
         explicit LFOModule(int id);
         std::string controlNameAt(float worldX, float worldY) const override;

      protected:
         bool showsPhaseStrip() const override { return false; }
         void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;

      private:
         void waveRect(float& x, float& y, float& w, float& h) const;
      };

      /** The envelope editor over the ADSR's controls. */
      class AdsrModule : public SliderPanelModule
      {
      public:
         explicit AdsrModule(int id);
         bool handleMouseDown(float worldX, float worldY) override;
         bool handleMouseDrag(float worldX, float worldY, float dx, float dy) override;
         void handleMouseUp() override;
         std::string controlNameAt(float worldX, float worldY) const override;

         /** The envelope editor's box in world units. */
         void graphRect(float& x, float& y, float& w, float& h) const;
         /**
          * The envelope as drawn, in world units: start, attack peak, end of decay, end of the sustain
          * plateau, end of release. Points 1, 2 and 4 are the handles (attack; decay and sustain; release).
          */
         void graphPoints(float xs[5], float ys[5]) const;

      protected:
         bool showsPhaseStrip() const override { return false; }
         void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;

      private:
         /** Where a time sits in its control's range, 0..1 by ratio, and back. */
         static float timePosition(float ms, float maxMs);
         static float timeAt(float position, float maxMs);
         void dragHandle(float worldX, float worldY);

         int mDragHandle = -1; // 1, 2 or 4 while a handle is held
      };

      class DelayModule : public SliderPanelModule
      {
      public:
         explicit DelayModule(int id);
      };

      class NoiseModule : public SliderPanelModule
      {
      public:
         explicit NoiseModule(int id);
      };

      /** The 16-step grid over pitch, gate and length. */
      class StepSequencerModule : public SliderPanelModule
      {
      public:
         static constexpr int kStepCount = 16;

         explicit StepSequencerModule(int id);
         void setControlValue(const std::string& name, float value) override;
         float getControlValue(const std::string& name) const override;
         bool controlRange(const std::string& name, float& minValue, float& maxValue) const override;
         std::string controlNameAt(float worldX, float worldY) const override;
         bool handleMouseDown(float worldX, float worldY) override;
         std::vector<StepRow> stepRows() const override { return { { "Pattern", static_cast<int>(getControlValue("steps")), { "pattern" } } }; }

         bool isStepActive(int step) const;
         void setStepActive(int step, bool active);

      protected:
         bool showsPhaseStrip() const override { return false; }
         bool headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const override;
         void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;

      private:
         /** Cell `step` of the grid (eight to a row), in the module's own coordinates. */
         void stepRect(int step, float& x, float& y, float& size) const;

         int mPatternMask = 0x1111;
      };

      /** Play / stop over tempo and swing. */
      class TransportModule : public SliderPanelModule
      {
      public:
         explicit TransportModule(int id);
         void setControlValue(const std::string& name, float value) override;
         float getControlValue(const std::string& name) const override;

         bool isPlaying() const { return mPlaying; }
         void setPlaying(bool playing) { mPlaying = playing; }
         float getBPM() const { return SliderPanelModule::getControlValue("bpm"); }
         void setBPM(float bpm);
         /** Whether a world point is on the play / stop button. */
         bool playButtonAt(float worldX, float worldY) const;

      protected:
         void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;

      private:
         void playButtonRect(float& x, float& y, float& w, float& h) const;

         int mTimeSigTop = 4;
         int mTimeSigBottom = 4;
         bool mPlaying = false;
      };

      /** The waveform with its start, end and loop markers over the sampler's controls. */
      class SamplerModule : public SamplePanelModule
      {
      public:
         explicit SamplerModule(int id);
         std::string controlNameAt(float worldX, float worldY) const override;
         bool handleMouseDown(float worldX, float worldY) override;
         bool handleMouseDrag(float worldX, float worldY, float dx, float dy) override;
         void handleMouseUp() override;

         /** Where marker `name` ("start", "end", "loopStart", "loopEnd") is grabbed, in world units. */
         bool markerHandle(const std::string& name, float& x, float& y) const;

      protected:
         /** An amount needs a target. */
         bool rowShown(int row) const override;
         void renderMarkers(Renderer2D& renderer, float waveX, float waveY, float waveW, float waveH, float scale) override;

      private:
         /** The marker a press at (x, y) on the waveform takes, or nullptr off it. */
         const char* markerAt(float worldX, float worldY) const;
         void dragMarker(float worldX);

         const char* mDragMarker = nullptr;
      };

      /** Rec / Dub / Play over the loop's length and mix. */
      class LooperModule : public SliderPanelModule
      {
      public:
         explicit LooperModule(int id);
         void setControlValue(const std::string& name, float value) override;
         float getControlValue(const std::string& name) const override;
         bool controlRange(const std::string& name, float& minValue, float& maxValue) const override;
         std::string controlNameAt(float worldX, float worldY) const override;
         bool handleMouseDown(float worldX, float worldY) override;

      protected:
         bool headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const override;
         void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;

      private:
         /** Button 0 (Rec), 1 (Dub) or 2 (Play), in the module's own coordinates. */
         void buttonRect(int button, float& x, float& y, float& w, float& h) const;

         int mCommand = 0;
      };

      class PulseToNoteModule : public SliderPanelModule
      {
      public:
         explicit PulseToNoteModule(int id);
      };

      /** A text note on the canvas ("comment"); no ports, no audio. */
      class CommentModule : public Module
      {
      public:
         CommentModule(int id);
         void render(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;
         void setStringProperty(const std::string& name, const std::string& value) override;
         std::string getStringProperty(const std::string& name) const override;
         std::vector<std::string> stringPropertyNames() const override;

      private:
         std::string mText;
      };

      class ScriptModule : public Module
      {
      public:
         ScriptModule(int id);
         void render(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;
         void setStringProperty(const std::string& name, const std::string& value) override;
         std::string getStringProperty(const std::string& name) const override;
         std::vector<std::string> stringPropertyNames() const override;

      private:
         std::string mScript;
         std::string mStatus;
      };

      /** A mini keyboard showing the root, over the scale's root and type. */
      class ScaleModule : public SliderPanelModule
      {
      public:
         explicit ScaleModule(int id);
         std::string controlNameAt(float worldX, float worldY) const override;
         /** "scl"/"kbm" hold Scala text; "sclName"/"kbmName" the imported file names. */
         void setStringProperty(const std::string& name, const std::string& value) override;
         std::string getStringProperty(const std::string& name) const override;
         std::vector<std::string> stringPropertyNames() const override;

         bool hasCustomTuning() const { return mCustomTuning; }
         const NoteFrequencyTable& tuningTable() const { return mTuningTable; }
         const std::string& tuningError() const { return mTuningError; }

      protected:
         void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;

      private:
         void rebuildTuning();

         std::string mScl;
         std::string mSclName;
         std::string mKbm;
         std::string mKbmName;
         std::string mTuningDescription;
         std::string mTuningError;
         bool mCustomTuning = false;
         int mTuningDegrees = 12;
         NoteFrequencyTable mTuningTable{};
      };

   } // namespace wasm
} // namespace bespoke
