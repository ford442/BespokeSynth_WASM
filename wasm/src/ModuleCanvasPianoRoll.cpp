/**
 * BespokeSynth WASM - The piano roll on the canvas
 *
 * What the canvas gives the docked editor (PianoRoll.h): the clip it edits and what is around it,
 * its share of the input, and a way to make an edit an undo step. The editor changes nothing by itself.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/ScaleQuantize.h"
#include "BespokeWasm/modules/NoteClipModule.h"
#include <utility>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr const char* kRootNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
         constexpr const char* kModeNames[] = { "Major", "Minor", "Dorian", "Mixolydian", "Pentatonic", "Blues" };
      }

      /** The editor's way out: an edit is an undo step of the clip's module, a note goes to the host. */
      class ModuleCanvas::RollHost : public PianoRoll::Host
      {
      public:
         explicit RollHost(ModuleCanvas& canvas)
         : mCanvas(canvas)
         {
         }

         std::shared_ptr<const NoteClip> editClip(NoteClip clip, bool merge) override
         {
            const int moduleId = mCanvas.mRoll->moduleId();
            mCanvas.setNoteClipLocked(moduleId, std::move(clip), true, merge);
            return mCanvas.moduleNoteClip(moduleId);
         }

         void hearNote(int pitch, float velocity, bool held) override
         {
            // As it will sound: a pitch out of the MIDI range stays silent in the clip, too.
            const NoteClipModule* module = mCanvas.clipModuleLocked(mCanvas.mRoll->moduleId());
            const int sounds = module ? pitch + static_cast<int>(module->getControlValue("transpose")) : -1;
            if (mCanvas.mNotePreviewListener && sounds >= 0 && sounds <= 127)
               mCanvas.mNotePreviewListener(mCanvas.mRoll->moduleId(), sounds, velocity, held);
         }

         void hearNothing() override
         {
            if (mCanvas.mNotePreviewListener)
               mCanvas.mNotePreviewListener(mCanvas.mRoll->moduleId(), -1, 0.0f, false);
         }

         void notice(const std::string& text) override
         {
            if (mCanvas.mNoticeListener)
               mCanvas.mNoticeListener(text);
         }

      private:
         ModuleCanvas& mCanvas;
      };

      std::unique_ptr<PianoRoll::Host> ModuleCanvas::makeRollHost()
      {
         return std::make_unique<RollHost>(*this);
      }

      void ModuleCanvas::setNotePreviewListener(NotePreviewListener listener)
      {
         Lock lock(mMutex);
         mNotePreviewListener = std::move(listener);
      }

      const NoteClipModule* ModuleCanvas::clipModuleLocked(int moduleId) const
      {
         const auto found = mModules.find(moduleId);
         return found != mModules.end() && found->second->noteClip() ? static_cast<const NoteClipModule*>(found->second.get()) : nullptr;
      }

      PianoRoll::Scene ModuleCanvas::rollSceneLocked(int moduleId, bool withGhosts) const
      {
         PianoRoll::Scene scene;
         const NoteClipModule* module = clipModuleLocked(moduleId);
         if (!module)
            return scene;
         scene.clip = module->noteClip();
         scene.region = module->region();
         scene.title = module->displayName();
         scene.playhead = isTransportPlaying() ? module->playhead() : -1.0;
         scene.recording = module->isRecording();
         if (mScaleModule && !mScaleModule->hasCustomTuning())
         {
            const int mode = static_cast<int>(mScaleModule->getControlValue("type"));
            const int root = std::clamp(static_cast<int>(mScaleModule->getControlValue("root")), 0, 11);
            if (mode >= 0 && mode < static_cast<int>(std::size(kModeNames)))
            {
               const int* degrees = nullptr;
               const int count = scaleModeDegrees(mode, degrees);
               for (int i = 0; i < count; ++i)
                  scene.scalePitches = static_cast<uint16_t>(scene.scalePitches | (1u << ((root + degrees[i]) % 12)));
               scene.scaleRoot = root;
               scene.scaleName = std::string(kRootNames[root]) + " " + kModeNames[mode];
            }
         }
         if (withGhosts)
         {
            for (const int id : mZOrder)
            {
               const NoteClipModule* other = id != moduleId ? clipModuleLocked(id) : nullptr;
               if (other)
                  scene.ghosts.push_back({ other->noteClip(), other->region(), static_cast<int>(other->getControlValue("transpose")) });
            }
         }
         return scene;
      }

      bool ModuleCanvas::syncRollLocked(bool withGhosts)
      {
         if (!mRoll->isOpen())
            return false;
         PianoRoll::Scene scene = rollSceneLocked(mRoll->moduleId(), withGhosts);
         if (!scene.clip)
         {
            mRoll->close(); // its module is gone
            return false;
         }
         mRoll->setView(static_cast<float>(mViewWidth), static_cast<float>(mViewHeight), kTitleBarHeight);
         mRoll->sync(std::move(scene));
         return true;
      }

      bool ModuleCanvas::openNoteEditor(int moduleId)
      {
         VisualLock lock(mMutex);
         const PianoRoll::Scene scene = rollSceneLocked(moduleId, false);
         if (!scene.clip)
            return false;
         closeSpawnMenu();
         closeContextMenu();
         mRoll->setView(static_cast<float>(mViewWidth), static_cast<float>(mViewHeight), kTitleBarHeight);
         mRoll->open(moduleId, scene);
         return true;
      }

      void ModuleCanvas::closeNoteEditor()
      {
         VisualLock lock(mMutex);
         mRoll->close();
      }

      int ModuleCanvas::noteEditorModule() const
      {
         ReadLock lock(mMutex);
         return mRoll->moduleId();
      }

      std::string ModuleCanvas::noteEditorJson()
      {
         ReadLock lock(mMutex);
         syncRollLocked();
         return mRoll->stateJson();
      }

      bool ModuleCanvas::noteEditorContains(float x, float y) const
      {
         ReadLock lock(mMutex);
         return !mLocked && mRoll->contains(x, y);
      }

      bool ModuleCanvas::noteEditorWheel(float deltaX, float deltaY, float x, float y, int modifiers)
      {
         VisualLock lock(mMutex);
         if (mLocked || mSpawnMenuOpen || !syncRollLocked() || !mRoll->contains(x, y))
            return false;
         mRoll->wheel(deltaX, deltaY, x, y, modifiers);
         return true;
      }

      void ModuleCanvas::noteEditorPinch(float factorX, float factorY, float x, float y, float dx, float dy)
      {
         VisualLock lock(mMutex);
         if (!mLocked && syncRollLocked())
            mRoll->pinch(factorX, factorY, x, y, dx, dy);
      }

      bool ModuleCanvas::noteEditorHasFocus() const
      {
         ReadLock lock(mMutex);
         return !mLocked && mRoll->hasFocus() && !isTextEntryActive() && mContextMenuModuleId < 0;
      }

      std::string ModuleCanvas::noteEditorCopy()
      {
         VisualLock lock(mMutex);
         return syncRollLocked() ? mRoll->copyText() : std::string();
      }

      bool ModuleCanvas::noteEditorPaste(const std::string& text)
      {
         VisualLock lock(mMutex);
         return !mLocked && syncRollLocked() && mRoll->pasteText(text);
      }

      void ModuleCanvas::noteEditorDelete()
      {
         VisualLock lock(mMutex);
         if (!mLocked && syncRollLocked())
            mRoll->deleteSelection();
      }

      bool ModuleCanvas::rollPressLocked(float x, float y, int button, int modifiers)
      {
         if (!syncRollLocked())
            return false;
         if (!mRoll->contains(x, y))
         {
            mRoll->setFocus(false); // the keyboard goes with the click
            return false;
         }
         mRoll->pointerDown(x, y, button, modifiers);
         return true;
      }

      float ModuleCanvas::dockTopLocked() const
      {
         return mRoll->isOpen() ? mRoll->layout().panel.y : static_cast<float>(mViewHeight);
      }

   } // namespace wasm
} // namespace bespoke
