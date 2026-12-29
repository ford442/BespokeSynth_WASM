/**
 * BespokeSynth WASM - Base module class
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/ModuleTaps.h"
#include "BespokeWasm/ModuleTypes.h"
#include "BespokeWasm/NoteClip.h"
#include "BespokeWasm/Renderer2D.h"
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

namespace bespoke
{
   namespace wasm
   {

      class Module
      {
      public:
         Module(int id, const std::string& type, const std::string& name, ModuleCategory category);
         virtual ~Module() = default;

         int getId() const { return mId; }
         const std::string& getType() const { return mType; }
         const std::string& getName() const { return mName; }
         /** What the title bar shows: the user's title (context menu > Rename), else getName(). */
         const std::string& displayName() const { return mTitle.empty() ? mName : mTitle; }
         const std::string& getTitle() const { return mTitle; }
         void setTitle(const std::string& title) { mTitle = title; }
         ModuleCategory getCategory() const { return mCategory; }

         float getX() const { return mX; }
         float getY() const { return mY; }
         float getWidth() const { return mWidth; }
         float getHeight() const { return mHeight; }
         /** Drawn and hit-tested height: just the title bar while minimized. */
         float visualHeight() const { return mMinimized ? kTitleBarHeight : mHeight; }
         /**
          * World position of a port: inputs on the left edge, outputs on the right, one row each below
          * the title bar (all on the title bar while minimized). Drawing, cables and hit tests use this.
          */
         float portWorldX(bool output) const { return output ? mX + mWidth : mX; }
         float portWorldY(int index) const
         {
            return mMinimized ? mY + kTitleBarHeight * 0.5f
                              : mY + kTitleBarHeight + kPortTopOffset + static_cast<float>(index) * kPortSpacing;
         }
         void setPosition(float x, float y)
         {
            mX = x;
            mY = y;
         }
         void setSize(float w, float h)
         {
            mWidth = w;
            mHeight = h;
         }

         bool isEnabled() const { return mEnabled; }
         void setEnabled(bool enabled) { mEnabled = enabled; }
         bool isMinimized() const { return mMinimized; }
         void setMinimized(bool minimized) { mMinimized = minimized; }
         /** Armed for stem recording (ModuleCanvas::setModuleStemArmed): a session setting, never saved. */
         bool isStemArmed() const { return mStemArmed; }
         void setStemArmed(bool armed) { mStemArmed = armed; }
         /** Whether the module has an Audio output a take can record as a stem. */
         bool hasAudioOutput() const;

         const std::vector<Port>& getInputs() const { return mInputs; }
         const std::vector<Port>& getOutputs() const { return mOutputs; }

         virtual void render(Renderer2D& renderer, float canvasOffsetX, float canvasOffsetY, float scale);
         /** A minimized module: its title bar with every port on it (the canvas draws this instead of render()). */
         void renderMinimized(Renderer2D& renderer, float canvasOffsetX, float canvasOffsetY, float scale);

         bool hitTest(float worldX, float worldY) const;
         bool hitTitleBar(float worldX, float worldY) const;

         virtual void setControlValue(const std::string& /*name*/, float /*value*/) {}
         virtual float getControlValue(const std::string& /*name*/) const { return 0.0f; }

         virtual void setStringProperty(const std::string& name, const std::string& value)
         {
            (void)name;
            (void)value;
         }
         virtual std::string getStringProperty(const std::string& name) const
         {
            (void)name;
            return {};
         }
         virtual std::vector<std::string> stringPropertyNames() const { return {}; }

         /**
          * The clip a module that plays one holds, never null then; null for every other module. The
          * canvas replaces it whole (ModuleCanvas::setModuleNoteClip) and saves it as the string
          * property kNoteClipProperty.
          */
         virtual std::shared_ptr<const NoteClip> noteClip() const { return nullptr; }
         virtual void setNoteClip(std::shared_ptr<const NoteClip> clip) { (void)clip; }

         /** A row of on / off cells the module draws from Mask16 controls, sixteen cells to each. */
         struct StepRow
         {
            std::string label; // "Kick"
            int steps = 0; // cells in use
            std::vector<std::string> words; // the controls, first steps first
            const char* cell = "step"; // what one cell is
         };
         /** Those rows, for the parameter outline: a keyboard can edit them there. */
         virtual std::vector<StepRow> stepRows() const { return {}; }

         /**
          * Serialized control under a world-space point ("" when none). Used by
          * MIDI learn; the canvas falls back to the adapter's first control.
          */
         virtual std::string controlNameAt(float worldX, float worldY) const
         {
            (void)worldX;
            (void)worldY;
            return {};
         }
         /**
          * World rect of a control (where a modulation cable lands and its range is drawn): the widget
          * as it is drawn. False when the module shows no such control.
          */
         virtual bool controlRect(const std::string& name, float& x, float& y, float& w, float& h) const;
         /**
          * The part of controlRect the value runs along (a slider's track), for marks that must not
          * cover the control's text; controlRect itself unless the widget says otherwise.
          */
         virtual bool controlTrack(const std::string& name, float& x, float& y, float& w, float& h) const
         {
            return controlRect(name, x, y, w, h);
         }
         /** 0..1 along the control where its widget shows `value`; negative when it has no scale. */
         virtual float controlPosition(const std::string& name, float value) const
         {
            (void)name;
            (void)value;
            return -1.0f;
         }
         /**
          * A control drawn as a knob: its centre and radius in world units. The canvas then draws a
          * modulation's range and live value as a ring around it, not as a bar under controlRect.
          */
         virtual bool controlKnob(const std::string& name, float& cx, float& cy, float& radius) const
         {
            (void)name;
            (void)cx;
            (void)cy;
            (void)radius;
            return false;
         }
         /** UI range for `name`; false lets the canvas use its fallback table. */
         virtual bool controlRange(const std::string& name, float& minValue, float& maxValue) const
         {
            (void)name;
            (void)minValue;
            (void)maxValue;
            return false;
         }

         /**
          * Type name written to patch JSON. Equals getType() except for a placeholder, which
          * keeps the unsupported desktop type it stands in for so a save round-trips it.
          */
         virtual std::string serializedType() const { return mType; }
         /** Controls to save beyond the adapter's descriptors (a placeholder keeps the unknown ones). */
         virtual std::vector<std::string> preservedControlNames() const { return {}; }
         virtual bool isPlaceholder() const { return false; }

         /**
          * The module draws something that moves without input (a meter, a level bar): while this is
          * true, and the module is on screen, the canvas asks for frames at the live rate.
          * `transportPlaying` is the transport state; a meter that is still falling after a stop
          * answers true on its own.
          */
         virtual bool wantsLiveFrames(bool /*transportPlaying*/) const { return false; }

         /**
          * The newest tap of a module whose adapter has a tapKind, once per host frame. True when
          * the panel changed controls from it (the canvas then sends them to the engine).
          */
         virtual bool absorbTap(const ModuleTap& /*tap*/) { return false; }

         /**
          * Where the module is in its cycle while it plays, 0..1 (WasmModuleAdapter::tapPhase), from
          * the canvas once per host frame; negative when stopped or not watched. Panels that have
          * something to move (an LFO's dot, a sequencer's step) draw from livePhase().
          */
         void setLivePhase(float phase) { mLivePhase = phase; }
         float livePhase() const { return mLivePhase; }

         virtual bool handleMouseDown(float /*worldX*/, float /*worldY*/) { return false; }
         virtual bool handleMouseDrag(float /*worldX*/, float /*worldY*/, float /*dx*/, float /*dy*/) { return false; }
         virtual void handleMouseUp() {}

      protected:
         void addInput(const std::string& name, PortType type);
         void addOutput(const std::string& name, PortType type);
         void renderTitleBar(Renderer2D& renderer, float screenX, float screenY, float scale);
         void renderPorts(Renderer2D& renderer, float screenX, float screenY, float scale);
         int mId;
         std::string mType;
         std::string mName;
         ModuleCategory mCategory;
         float mX, mY;
         float mWidth, mHeight;
         bool mEnabled;
         bool mMinimized;
         bool mStemArmed = false;
         float mLivePhase = -1.0f;
         std::vector<Port> mInputs;
         std::vector<Port> mOutputs;
         std::string mTitle;

      public:
         static constexpr float kTitleBarHeight = 18.0f;
         static constexpr float kKnobRingGap = 3.0f; // from a knob's edge to its modulation ring
         static constexpr float kPortRadius = 5.0f;
         static constexpr float kPortTopOffset = 10.0f;
         static constexpr float kPortSpacing = 15.0f;
      };

   } // namespace wasm
} // namespace bespoke
