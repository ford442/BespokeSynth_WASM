/**
 * BespokeSynth WASM - Modular Canvas System
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AudioGraphTypes.h"
#include "BespokeWasm/AudioRtGuard.h"
#include "BespokeWasm/MidiMap.h"
#include "BespokeWasm/ModuleTypes.h"
#include "BespokeWasm/Module.h"
#include "BespokeWasm/modules/SnapshotsModule.h"
#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/PianoRoll.h"
#include "BespokeWasm/Renderer2D.h"
#include "BespokeWasm/SignalTaps.h"
#include "BespokeWasm/UndoStack.h"
#include "BespokeWasm/WasmParams.h"
#include "BespokeWasm/WidgetPainter.h"
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace bespoke
{
   namespace wasm
   {
      class NoteClipModule;

      class ModuleCanvas
      {
      public:
         using AudioGraphNode = bespoke::wasm::AudioGraphNode;
         using AudioGraphConnection = bespoke::wasm::AudioGraphConnection;
         using AudioGraphSnapshot = bespoke::wasm::AudioGraphSnapshot;

         struct StateModule
         {
            int id = -1;
            std::string type;
            float x = 0.0f;
            float y = 0.0f;
            bool minimized = false;
            bool enabled = true;
            std::string title; ///< user title from Rename ("" = the type's display name)
            std::map<std::string, float> controls;
            std::map<std::string, std::string> extras;
         };

         using StateConnection = UndoConnection;

         struct StateSnapshot
         {
            int schemaVersion = 5; // kPatchSchemaVersion (WasmPatchState.h)
            float transportBPM = 120.0f;
            bool transportPlaying = false;
            float offsetX = 0.0f;
            float offsetY = 0.0f;
            float scale = 1.0f;
            std::vector<StateModule> modules;
            std::vector<StateConnection> connections;
            std::vector<MidiCcBinding> midiCcMap;
            int midiNoteChannel = -1;
            std::vector<PerformancePin> pins;
         };

         ModuleCanvas();
         ~ModuleCanvas() = default;

         int createModule(const std::string& type, float x, float y);
         void deleteModule(int moduleId);
         /** For edits: takes the mutating lock, so it redraws and dirties the patch. */
         Module* getModule(int moduleId);
         /** For lookups. From non-const code use std::as_const(canvas).getModule(id). */
         const Module* getModule(int moduleId) const;
         /** A control's box in canvas pixels (the pointer-input space); false when it shows none. */
         bool controlScreenRect(int moduleId, const std::string& name, float& x, float& y, float& w,
                                float& h) const;
         int findFirstModuleOfType(const std::string& type) const;
         /** Every module of a type, by ascending id. */
         std::vector<int> moduleIdsOfType(const std::string& type) const;
         int getModuleCount() const { return static_cast<int>(mModules.size()); }
         /** recordUndo=false for MIDI CC / script automation (not user edits). */
         bool setModuleControlValue(int moduleId, const std::string& name, float value, bool recordUndo = true);
         bool getModuleControlValue(int moduleId, const std::string& name, float& value) const;
         /**
          * Sets a string property (Script code, a sample hash) and republishes the graph. A change is an
          * undo step unless `recordUndo` is false (Scala tunings, which carry a second property).
          */
         bool setModuleStringProperty(int moduleId, const std::string& name, const std::string& value,
                                      bool recordUndo = true);
         bool getModuleStringProperty(int moduleId, const std::string& name, std::string& value) const;
         /**
          * Replaces the notes a clip module plays, as one undo step (none when nothing changes). The
          * audio graph is not rebuilt: the engine takes over the clip alone, and notes that sound on
          * in the new one are not cut. False for a module that plays no clip.
          */
         bool setModuleNoteClip(int moduleId, NoteClip clip, bool recordUndo = true);
         /**
          * What recording clip players captured (ClipCapture.h): builds each module's new clip. All of
          * a take is one undo step, made when the take ends or when another edit follows.
          */
         void applyClipRecords(const ClipRecord* records, int count);
         /** The clip of a clip module, else null. */
         std::shared_ptr<const NoteClip> moduleNoteClip(int moduleId) const;
         bool applyMidiCc(int channel, int cc, float value);
         int midiNoteChannel() const;
         void setMidiNoteChannel(int channel);

         /**
          * MIDI learn: the next CC (any channel) binds to this control. Arming
          * with an empty name picks the module's first serialized control.
          */
         bool armMidiLearn(int moduleId, const std::string& controlName);
         /** Shift-click entry point: arms the control under a screen point. */
         bool armMidiLearnAt(float screenX, float screenY);
         void cancelMidiLearn();
         bool isMidiLearnArmed() const;
         int midiLearnModuleId() const;
         std::string midiLearnControl() const;
         bool removeMidiCcBinding(int moduleId, const std::string& controlName);
         std::vector<MidiCcBinding> midiCcMap() const;
         /** UI range of a control (module override, else a name-based fallback, else 0..1). */
         void controlRangeFor(int moduleId, const std::string& name, float& minValue, float& maxValue) const;

         // Undo / redo: structured commands (UndoStack.h), 50 steps.
         bool undo();
         bool redo();
         int undoDepth() const;
         int redoDepth() const;
         void clearUndoHistory();

         /** Placeholders on the canvas (patch modules of a type this build lacks). */
         int placeholderCount() const;

         /** Script modules are hidden from the spawn menu unless ?script=1 enabled them. */
         void setScriptingEnabled(bool enabled);
         bool isScriptingEnabled() const;
         bool hasOutgoingConnection(int moduleId) const;

         /**
          * Called on the UI thread after every snapshot publish, before audio can
          * observe it. The runtime uses it to pre-size engine state so structural
          * edits (spawn, undo) never allocate inside the audio callback.
          */
         using SnapshotListener = std::function<void(const AudioGraphSnapshot&)>;
         void setSnapshotListener(SnapshotListener listener);

         /**
          * Called instead of the snapshot listener when only the clip of `moduleId` changed. The
          * graph has a new generation and the topology of the last publish, so the state prepared
          * for that one still fits.
          */
         using NoteClipListener = std::function<void(const AudioGraphSnapshot&, int moduleId)>;
         void setNoteClipListener(NoteClipListener listener);

         /**
          * Called (on the thread that changed it, with the canvas locked: do not block) whenever the
          * transport's play state differs from the last one the engine was told, whatever caused it:
          * the play button, Space, MIDI start/stop, a script, undo or a patch load. The runtime
          * follows it with the SDL output instead of polling from the render loop (which stops in
          * a hidden tab).
          */
         using TransportListener = std::function<void(bool playing)>;
         void setTransportListener(TransportListener listener);

         /**
          * Control changes that need no topology publish (knob drags, MIDI CC, undo of a control,
          * transport play / tempo) go to the sink as ParamChange { moduleId, paramId, value, seq }:
          * the runtime queues them on the local engine or the worklet's event ring. A false return
          * (queue full) falls back to a full publish, as does every change while no sink is set.
          */
         using ParamSink = std::function<bool(const ParamChange&)>;
         void setParamSink(ParamSink sink);

         struct Stats
         {
            uint64_t publishCount = 0; // topology snapshots built and compiled
            uint64_t clipPublishCount = 0; // snapshots that only replaced a note clip
            uint64_t paramChangesSent = 0; // control changes that went to the sink instead
            uint64_t generation = 0;
            uint32_t paramSeq = 0;
         };
         Stats stats() const;

         /** User-facing messages from the canvas; the host shows them as a toast. */
         using NoticeListener = std::function<void(const std::string&)>;
         void setNoticeListener(NoticeListener listener);

         /**
          * Adds the cable unless it is incompatible or a duplicate. A port takes any number of
          * cables (the process plan sizes its input lists). Returns whether the cable was added.
          */
         bool connectModules(int sourceId, int sourcePort, int destId, int destPort);
         void disconnectModules(int sourceId, int destId);

         // Per-parameter modulation: a cable from a Modulation or Audio output onto a control.
         /** Adds one at `depth` (-1..1), with the source's polarity (PortDescriptor::unipolar). */
         bool connectModulation(int sourceId, int sourcePort, int destId, const std::string& control,
                                float depth = kDefaultModDepth);
         /**
          * Depth of an existing cable; takes the control fast path (no republish). A drag records one
          * undo step per gesture when `recordUndo`, like a control.
          */
         bool setModulationDepth(int sourceId, int sourcePort, int destId, const std::string& control, float depth,
                                 bool recordUndo = true);
         bool setModulationBipolar(int sourceId, int sourcePort, int destId, const std::string& control, bool bipolar);
         /** The response of the cable: how its signal is shaped before the depth scales it. */
         bool setModulationCurve(int sourceId, int sourcePort, int destId, const std::string& control, ModCurve curve);
         struct ModulationInfo
         {
            int sourceId = -1;
            int sourcePort = 0;
            float depth = 0.0f;
            bool bipolar = true;
            ModCurve curve = ModCurve::Linear;
         };
         /** The cables onto one control, oldest first. */
         std::vector<ModulationInfo> modulationsOf(int moduleId, const std::string& control) const;
         const std::vector<Connection>& getConnections() const { return mConnections; }
         /**
          * The last topology publish. Its params predate later fast-path control changes; use
          * liveAudioGraphSnapshot() for a copy that includes them.
          */
         std::shared_ptr<const AudioGraphSnapshot> getAudioGraphSnapshot() const;
         /** The published snapshot with every control change since (what the worklet engine is sent). */
         AudioGraphSnapshot liveAudioGraphSnapshot() const;
         /** Rebuilds and publishes the snapshot (a new generation) without any edit. */
         void republishAudioGraph();
         /** A fresh, untracked snapshot (generation 0) of the canvas as it is now. */
         AudioGraphSnapshot createAudioGraphSnapshot() const;
         StateSnapshot createStateSnapshot() const;
         bool applyStateSnapshot(const StateSnapshot& snapshot);

         float getOffsetX() const { return mOffsetX; }
         float getOffsetY() const { return mOffsetY; }
         float getScale() const { return mScale; }
         void setOffset(float x, float y)
         {
            mOffsetX = x;
            mOffsetY = y;
         }
         void pan(float dx, float dy)
         {
            mOffsetX += dx;
            mOffsetY += dy;
            mViewMoveFrames = kViewSettleFrames;
         }
         void zoom(float factor, float centerX, float centerY);
         /** Drawn frames after the last pan or zoom before text snaps to device pixels again. */
         static constexpr int kViewSettleFrames = 6;

         void render(Renderer2D& renderer, int viewWidth, int viewHeight);
         void renderTitleBar(Renderer2D& renderer, int viewWidth);
         void renderSpawnMenu(Renderer2D& renderer, int viewWidth, int viewHeight);
         void renderHoverHelp(Renderer2D& renderer, int viewWidth, int viewHeight);

         /** What the last render() drew: modules and cables after culling. */
         struct RenderStats
         {
            int modulesDrawn = 0;
            int modulesCulled = 0;
            int cablesDrawn = 0;
            int cablesCulled = 0;
         };
         RenderStats lastRenderStats() const;

         // --- Selection and z-order (ModuleCanvasEdit.cpp) ---------------------------------------
         /** Selected module ids, in the order they were selected. */
         std::vector<int> selection() const;
         bool isSelected(int moduleId) const;
         void setSelection(const std::vector<int>& moduleIds);
         void selectAll();
         void clearSelection();
         /** Deletes every selected module that can be deleted (not Transport / Scale) as one undo step. */
         void deleteSelection();
         /** Drawing order, bottom first. Hit tests walk it top first; clicking a module raises it. */
         std::vector<int> zOrder() const;
         void bringToFront(int moduleId);
         /** Topmost module under a screen point, or -1. */
         int moduleAtScreen(float screenX, float screenY) const;
         /**
          * Where something dropped at a screen point lands: the topmost module there (or -1) and
          * the world position under the point (to place a new module). False above the canvas.
          */
         bool dropTarget(float screenX, float screenY, int& moduleId, float& worldX, float& worldY) const;

         // --- Clipboard (patch JSON, so it also works across tabs) --------------------------------
         /** The selected modules, the cables between them and their CC bindings as patch JSON ("" if none). */
         std::string copySelectionJson() const;
         /**
          * Adds the modules of a patch JSON (a copySelectionJson() result or any saved patch) with
          * fresh ids, centred on the screen point, as one undo step, and selects them. Transport and
          * Scale are skipped. Returns the new ids (empty when the text is not a patch).
          */
         std::vector<int> pasteJson(const std::string& json, float screenX, float screenY);
         /**
          * Adds the `noteclip` modules of a patch JSON (what src/clips/midiReader.ts makes of a MIDI
          * file) in columns centred on the screen point and, when `bpm` is above 0, sets the tempo:
          * one undo step. Anything else in the text is ignored, and so are clips past
          * kMaxImportedClips. Returns the new ids.
          */
         std::vector<int> importNoteClips(const std::string& json, float screenX, float screenY, float bpm);
         static constexpr size_t kMaxImportedClips = 32;
         /** Copy + paste of the selection, offset by a grid step. */
         std::vector<int> duplicateSelection();

         // --- Module attributes (undoable) --------------------------------------------------------
         bool setModuleEnabled(int moduleId, bool enabled);
         bool setModuleMinimized(int moduleId, bool minimized);
         bool setModuleTitle(int moduleId, const std::string& title);

         // --- Snapshots modules (ModuleCanvasScenes.cpp) ------------------------------------------
         /** Stores the controls as they are into a slot; the number captured, -1 when there is no such slot. */
         int captureScene(int moduleId, int slot);
         /** Recalls a filled slot: one undo step, morphed and quantized as the module is set. */
         bool recallScene(int moduleId, int slot);
         bool clearScene(int moduleId, int slot);
         bool copyScene(int moduleId, int from, int to);
         bool setSceneName(int moduleId, int slot, const std::string& name);
         bool setSceneColor(int moduleId, int slot, int color);
         /** The modules later captures read; empty: all of them. */
         bool setSceneScope(int moduleId, const std::vector<int>& moduleIds);
         struct SceneInfo
         {
            bool valid = false;
            SceneStore store;
            int active = -1;
            int pending = -1;
            float progress = 1.0f; // of the morph to `active`
            std::vector<std::string> leftOut; // controls a slot cannot hold (kParamRepublish)
         };
         SceneInfo sceneInfo(int moduleId) const;

         // --- Performance page (ModuleCanvasPerformance.cpp) --------------------------------------
         bool setPinned(int moduleId, const std::string& control, bool pinned);
         bool isPinned(int moduleId, const std::string& control) const;
         /** The pinned controls that exist, in the order shown. */
         std::vector<PerformancePin> pins() const;
         bool movePin(int from, int to);
         bool setPinWide(int index, bool wide);
         /** While locked the canvas takes no pointer, wheel or key input but Space. */
         void setLocked(bool locked);
         bool isLocked() const;

         // --- Stem recording (session only: not saved, not undoable) ------------------------------
         /** At most this many modules are armed at once (AudioGraphEngine::kMaxStemTaps). */
         static constexpr int kMaxStemArmed = 8;
         /**
          * Arms a module's main Audio output for stem recording (the context menu's "Arm stem").
          * False for modules with no Audio output, the Output module, or when kMaxStemArmed are
          * armed already. Takes started afterwards record it next to the master.
          */
         bool setModuleStemArmed(int moduleId, bool armed);
         /** Armed module ids, ascending. */
         std::vector<int> stemArmedModules() const;
         /** A take is recording: armed modules show a lit record dot instead of a dim one. */
         void setRecordingActive(bool active);
         bool isRecordingActive() const;

         // --- Note editor (ModuleCanvasPianoRoll.cpp) ---------------------------------------------
         /** Opens the piano roll on a `noteclip` and gives it the keyboard; false for any other module. */
         bool openNoteEditor(int moduleId);
         void closeNoteEditor();
         /** The module whose notes are being edited, or -1. */
         int noteEditorModule() const;
         /** The editor's view, selection, cursor and layout, for the host and tests. */
         std::string noteEditorJson();
         bool noteEditorContains(float x, float y) const;
         /** Wheel over the editor: scrolls or (with Ctrl / Cmd) zooms it. False when it is elsewhere. */
         bool noteEditorWheel(float deltaX, float deltaY, float x, float y, int modifiers);
         /** Two fingers that landed on the editor: a zoom of each axis about (x, y), and a scroll. */
         void noteEditorPinch(float factorX, float factorY, float x, float y, float dx, float dy);
         /** The keyboard and the clipboard are the editor's, not the canvas's. */
         bool noteEditorHasFocus() const;
         /** The selected notes as clip text ("" without any), and such text pasted at the cursor. */
         std::string noteEditorCopy();
         bool noteEditorPaste(const std::string& text);
         void noteEditorDelete();
         /**
          * A note to be heard while editing, as the module plays it (transposed): until the next call
          * when `held`, else briefly. A pitch of -1 ends the one that is held.
          */
         using NotePreviewListener = std::function<void(int moduleId, int pitch, float velocity, bool held)>;
         void setNotePreviewListener(NotePreviewListener listener);

         // --- View --------------------------------------------------------------------------------
         /** Frames every module (or the selection, when there is one) in the last rendered view. */
         void zoomToFit();
         /** Frames a patch just opened in a view of this size, never enlarged past 100 %. */
         void fitOpenedPatch(int viewWidth, int viewHeight);
         /** 100% zoom, keeping the view's centre. */
         void resetZoom();
         /** Centres the view on a module and selects it ("find module"). */
         bool focusModule(int moduleId);

         // --- Menus and text entry ----------------------------------------------------------------
         /** The module context menu (right-click / long-press on a module). */
         void openContextMenu(int moduleId, float screenX, float screenY);
         bool isContextMenuOpen() const;
         void closeContextMenu();
         /** Labels of the open context menu's items ([] when closed). */
         std::vector<std::string> contextMenuItems() const;
         /** Runs a context menu item by label (as a click would). */
         bool runContextMenuItem(const std::string& label);
         /** "Find module": the spawn menu's search over modules already on the canvas. */
         void openFindMenu();
         bool isFindMenuOpen() const;
         /** Rename (title) or comment text editing in place; Enter commits, Escape cancels. */
         void beginRename(int moduleId);
         void beginCommentEdit(int moduleId);
         bool isEditingText() const;
         /** Any canvas text field has the keyboard: spawn / find search, rename, comment text. */
         bool isTextEntryActive() const;
         /** Typed text (UTF-8) for the active text field; the host sends it instead of key codes. */
         void onTextInput(const std::string& text);

         void onMouseDown(float x, float y, int button) { onMouseDown(x, y, button, 0); }
         /** modifiers: 1 shift, 2 alt, 4 ctrl, 8 meta (same bits as key events). */
         void onMouseDown(float x, float y, int button, int modifiers);
         void onMouseUp(float x, float y, int button);
         /** Touch long-press: opens the spawn menu on empty canvas. */
         void onLongPress(float x, float y);
         /** Abandon the active drag/cable/pan without committing (e.g. a second finger landed). */
         void cancelPointerInteraction();
         void onMouseMove(float x, float y, float prevX, float prevY);
         void onMouseWheel(float deltaX, float deltaY, float mouseX, float mouseY);
         void onKeyDown(int keyCode, int modifiers);

         /** Per-channel pre-limit peaks for the Output VU (UI thread, once per frame). */
         void setOutputMeter(float peakLeft, float peakRight);
         /**
          * Hands each watched module its tap (UI thread, once per host frame; `bus` may be null).
          * A panel that changed controls from one has them sent to the engine; not undoable.
          */
         void feedTaps(const TapBus* bus);

         // --- Live cables (ModuleCanvasLive.cpp) --------------------------------------------------
         /** How much of the signal the cables show while the transport plays. */
         enum class CableActivity
         {
            Off, // the plain cable, always
            Subtle, // width and brightness from level, values and notes as dots
            Full // and the waveform along every audio cable
         };
         void setCableActivity(CableActivity activity);
         CableActivity cableActivity() const;
         /**
          * The outputs whose cables the last render() drew (at most kMaxSignalTaps, none while
          * stopped or with activity Off): what the engine should watch. The generation changes with
          * the list.
          */
         std::vector<SignalWatch> signalWatches() const;
         uint32_t signalWatchGeneration() const;
         /**
          * The playing engine's signal taps (UI thread, once per host frame; `bus` may be null) and
          * the time the frame is drawn at. The canvas keeps a copy, so the bus may change afterwards.
          */
         void feedSignals(const SignalTapBus* bus, double nowSeconds);
         /** How the last frame drew the cables from output `sourcePort` of `sourceId`. */
         enum class CableSignal
         {
            Plain, // no live drawing: stopped, activity Off, off screen, or not fed yet
            Silent, // thin and dim: nothing comes out
            Active
         };
         CableSignal cableSignal(int sourceId, int sourcePort) const;

         void clearUserModules();
         void setViewTransform(float offsetX, float offsetY, float scale);
         // Render-test scenes (src/test_scenes, built with BESPOKE_WASM_RENDER_TESTS).
         /** ?renderTest=1: stepsequencer → oscillator → filter → gain → output, LFO on the cutoff. */
         void setupCanonicalRenderTestScene();
         /** ?renderTest=2: transport → drumseq → kick/snare/hat → mixer → compressor → output. */
         void setupDrumRenderTestScene();
         /** ?renderTest=4: knob, selector and XY panels, playing, with frozen signal taps on the cables. */
         void setupLiveRenderTestScene();

         bool isSpawnMenuOpen() const { return mSpawnMenuOpen; }
         void openSpawnMenu(float x, float y);
         void closeSpawnMenu();
         int getSpawnMenuCategory() const { return mSpawnMenuCategory; }
         void setSpawnMenuCategory(int cat) { mSpawnMenuCategory = cat; }
         /** Help line under the spawn menu's selected row ("" when closed or undocumented). */
         std::string spawnMenuDescription() const;
         /** Tooltip for what the pointer rests on: a control's help, or the module's over its title bar. */
         std::string hoverHelpText() const;

         TransportModule* getTransport() { return mTransport; }
         ScaleModule* getScale() { return mScaleModule; }
         bool isTransportPlaying() const;
         void setTransportPlaying(bool playing);
         void toggleTransportPlaying();
         float getTransportBPM() const;
         void setTransportBPM(float bpm);

         /**
          * Redraw and edit tracking (docs/wasm/render-scheduling.md). Every locked mutation advances
          * `revision` (something a frame could show changed) and `editGeneration` (something the saved
          * patch could contain changed); a frame records the revision it drew.
          */
         uint64_t revision() const { return mMutex.revision.load(std::memory_order_relaxed); }
         uint64_t editGeneration() const { return mMutex.editGeneration.load(std::memory_order_relaxed); }
         /** Something outside the canvas changed what a frame shows (theme, resize, renderer swap). */
         void requestRedraw() { mMutex.revision.fetch_add(1, std::memory_order_relaxed); }
         /**
          * The next frame differs from the last one drawn: a mutation since it, or a time-based
          * animation (the tooltip dwell) still running.
          */
         bool needsRedraw() const;
         /**
          * What is on screen changes without input while the transport plays (a meter, the analyzer)
          * or after it stops (a meter still falling): those want frames at the live rate, not every one.
          */
         bool hasLiveContent() const;

      private:
         /** The canvas mutex and the two counters the mutating locks advance. */
         struct CanvasMutex : RtRecursiveMutex
         {
            std::atomic<uint64_t> revision{ 1 };
            // Each canvas starts in its own epoch, so a canvas recreated in the same page never
            // repeats a generation the host saw from the one before it.
            std::atomic<uint64_t> editGeneration{ nextEpoch() };

         private:
            static uint64_t nextEpoch()
            {
               static std::atomic<uint64_t> epochs{ 0 };
               return ((epochs.fetch_add(1, std::memory_order_relaxed) + 1) << 32) | 1u;
            }
         };
         /**
          * The default lock: the code under it may change what is drawn and what is saved. A missed
          * conversion to ReadLock/VisualLock costs a redraw, never a stale screen or a lost edit.
          */
         struct Lock
         {
            explicit Lock(CanvasMutex& mutex)
            : mGuard(mutex)
            {
               mutex.revision.fetch_add(1, std::memory_order_relaxed);
               mutex.editGeneration.fetch_add(1, std::memory_order_relaxed);
            }
            std::lock_guard<RtRecursiveMutex> mGuard;
         };
         /** Reads (getters, snapshots, the render itself): neither drawing nor saving changes. */
         using ReadLock = std::lock_guard<RtRecursiveMutex>;
         /** Changes what is drawn but not what is saved (menus, selection, hover). */
         struct VisualLock
         {
            explicit VisualLock(CanvasMutex& mutex)
            : mGuard(mutex)
            {
               mutex.revision.fetch_add(1, std::memory_order_relaxed);
            }
            std::lock_guard<RtRecursiveMutex> mGuard;
         };

         /** Tooltip dwell, in frames drawn on the same target. */
         static constexpr int kHoverDwellFrames = 20;
         bool moduleOnScreenLocked(const Module& module) const;

         /** Scoped: edits inside (patch load, scenes, undo itself) are not recorded. */
         struct UndoSuppressor
         {
            explicit UndoSuppressor(int& depth)
            : mDepth(depth)
            {
               ++mDepth;
            }
            ~UndoSuppressor() { --mDepth; }
            int& mDepth;
         };

         int createModuleWithIdLocked(const std::string& type, float x, float y, int id);
         int installModuleLocked(std::unique_ptr<Module> module, float x, float y, int id);
         /** Patch load / undo restore: a type the registry lacks becomes a PlaceholderModule. */
         int createModuleOrPlaceholderLocked(const std::string& type, float x, float y, int id);
         bool isPlaceholderLocked(int moduleId) const;
         void refreshPlaceholderBadgesLocked();
         bool connectLocked(int sourceId, int sourcePort, int destId, int destPort);
         bool connectLocked(const UndoConnection& cable);
         /** A new cable's settings: the default depth, and the source's polarity onto a control. */
         UndoConnection defaultCableLocked(int sourceId, int sourcePort, int destId, int destPort) const;
         static UndoConnection cableOf(const Connection& conn);
         /** Index into mConnections of the cable from that output onto that control, or -1. */
         int findModulationLocked(int sourceId, int sourcePort, int destId, const std::string& control) const;
         /** Sends a cable's depth over the control fast path; false when it needs a republish. */
         bool sendModulationDepthLocked(const Connection& conn);
         /** Sets a cable's depth (clamped) and sends it to the engine; records nothing. */
         void applyModulationDepthLocked(Connection& conn, float depth);
         /** The port of the audio control `control` of `module` (paramPort), or -1. */
         static int controlPortOf(const Module& module, const std::string& control);
         /**
          * Where a cable dragged to a world point lands: an input port, else (for a Modulation or
          * Audio output) the control under the point. `control` names the control, if any.
          */
         bool findDropTargetLocked(float worldX, float worldY, int& destId, int& destPort, std::string& control) const;
         /** Alt-drag on a modulated control: adjusts the depth of its newest cable. */
         bool beginModDepthGestureLocked(int moduleId, float worldX, float worldY);
         void updateModDepthGestureLocked(float worldX);
         void endModDepthGestureLocked();
         /** One undo step that changes the polarity of, or removes, every cable onto a control. */
         void setControlModulationBipolarLocked(int moduleId, const std::string& control, bool bipolar);
         void removeControlModulationLocked(int moduleId, const std::string& control);
         void cycleControlModulationCurveLocked(int moduleId, const std::string& control);
         /** Range bars on a module's modulated controls, and the drop highlight while connecting. */
         void renderModulationOverlay(Renderer2D& renderer, const Module& module);
         /** connectLocked, or keep the cable dangling when an end is a placeholder. */
         void restoreCableLocked(const UndoConnection& cable);
         void deleteModuleLocked(int moduleId);
         UndoModuleState captureModuleLocked(const Module& module) const;
         /** RemoveModule command for a module: its state, cables and CC bindings (for undo). */
         UndoCommand removeModuleCommandLocked(int moduleId) const;
         /** Position, flags, title and (clamped) controls / extras of a loaded or pasted module. */
         void applyStateModuleLocked(Module& module, const StateModule& state);
         void restoreModuleLocked(const UndoModuleState& state);
         void recordLocked(UndoCommand command, bool coalesce = false);
         void applyCommandLocked(const UndoCommand& command, bool forward);
         void commitGestureLocked();
         /** After undo / redo: control-only commands sync params, anything else publishes. */
         void publishUndoChangeLocked(const UndoCommand& command);
         void renderMidiOverlay(Renderer2D& renderer, int viewWidth, float canvasTop) const;

         float screenToWorldX(float screenX) const;
         float screenToWorldY(float screenY) const;
         bool findPortAt(float worldX, float worldY, bool output, int& moduleId, int& portIndex) const;
         bool portsAreCompatible(int sourceId, int sourcePort, int destId, int destPort) const;
         bool removeConnectionAt(float screenX, float screenY);
         /** Screen positions of a cable's ends (false if a module is missing). */
         bool cableScreenEnds(const Connection& conn, float& x1, float& y1, float& x2, float& y2) const;
         /** Index into mConnections of the cable drawn under a screen point, or -1. */
         int connectionAtScreenLocked(float screenX, float screenY) const;

         /** A dot drawn over the cables: a modulation value, a note on its way. */
         struct CableDot
         {
            float x, y, radius;
            Color color;
         };
         /** Notes seen on one watched output, each travelling down its cables for kPulseSeconds. */
         struct PulseTrack
         {
            int32_t moduleId = -1;
            int32_t port = 0;
            uint32_t seen = 0;
            int next = 0;
            double start[4] = { -1.0e9, -1.0e9, -1.0e9, -1.0e9 };
            uint8_t pitch[4] = {};
            uint8_t velocity[4] = {};
            bool pulse = false; // a Pulse output: drawn in the cable's colour
         };
         static constexpr double kPulseSeconds = 0.32;
         bool liveCablesLocked() const;
         /** The fed tap of an output, or nullptr (not watched yet, stopped, activity Off). */
         const SignalTap* signalTapLocked(int moduleId, int port) const;
         /** Slot of the output in this frame's watch list, added when there is room; -1 otherwise. */
         int watchSlotLocked(int moduleId, int port);
         /** Restyles `cable` from what its source plays and queues its dots. */
         void styleLiveCableLocked(const Connection& conn, Cable& cable);
         void renderCableDots(Renderer2D& renderer);
         void renderCableScope(Renderer2D& renderer, int viewWidth, int viewHeight);
         /** Sum over the control's cables of depth * signal, from the taps; false when none is fed yet. */
         bool liveModulationAmountLocked(int moduleId, int destPort, float& amount) const;
         void buildAudioGraphSnapshotLocked(AudioGraphSnapshot& snapshot) const;

         // Snapshots modules (ModuleCanvasScenes.cpp).
         SnapshotsModule* snapshotsLocked(int moduleId) const;
         /** The adapter of a module whose controls a slot can hold, else nullptr. */
         const WasmModuleAdapter* sceneAdapterLocked(int moduleId) const;
         /** The modules a capture reads, by id. */
         std::vector<int> sceneModulesLocked(const SnapshotsModule& snapshots) const;
         std::vector<std::string> sceneLeftOutLocked(const SnapshotsModule& snapshots) const;
         void appendScenesLocked(AudioGraphSnapshot& snapshot) const;
         bool storeScenesLocked(int moduleId, const SceneStore& store);
         /** False when the published graph has no such bank: the caller then syncs the params itself. */
         bool sendSceneRecallLocked(int moduleId, int slot);
         bool handleScenePressLocked(int moduleId, float worldX, float worldY);
         void appendSceneMenuItemsLocked(std::vector<std::string>& items) const;
         bool runSceneMenuItemLocked(int moduleId, const std::string& item);

         bool isPinnableLocked(int moduleId, const std::string& control) const;
         void changePinsLocked(std::vector<PerformancePin> pins);
         void publishAudioGraphSnapshotLocked();
         /** Publishes the last snapshot again with the clip of `moduleId` as it is now, without a compile. */
         void publishNoteClipLocked(int moduleId);
         /** `merge`: joins the undo step before it, when that changed the same clip moments ago. */
         bool setNoteClipLocked(int moduleId, NoteClip clip, bool recordUndo, bool merge = false);
         class RollHost;
         std::unique_ptr<PianoRoll::Host> makeRollHost();
         /** The module when it holds a clip, else null. */
         const NoteClipModule* clipModuleLocked(int moduleId) const;
         PianoRoll::Scene rollSceneLocked(int moduleId, bool withGhosts) const;
         /** Brings the open editor up to date; false when none is open (any more). */
         bool syncRollLocked(bool withGhosts = false);
         /** Gives the editor a press on it; a press elsewhere takes its keyboard focus. */
         bool rollPressLocked(float x, float y, int button, int modifiers);
         /** Where the canvas ends and the docked editor begins. */
         float dockTopLocked() const;
         /** Turns the takes under way into undo steps; what follows of them makes further ones. */
         void commitClipTakesLocked();
         void commitClipTakeLocked(int moduleId);
         /** The transport stopped: Record goes off, so the next Play does not record over the take. */
         void disarmClipsLocked();
         AudioGraphSnapshot liveAudioGraphSnapshotLocked() const;
         /**
          * Sends this module's changed audio params to the sink (diffed against the mirror of what
          * the engine holds); publishes instead when there is no sink, the module is not in the
          * published graph, its enabled state or a non-param input (Scale) changed, or a send fails.
          */
         void syncModuleParamsLocked(int moduleId);
         /** Transport play state and tempo as global ParamChanges (or a publish). */
         void syncTransportLocked();
         [[nodiscard]] bool sendParamChangeLocked(int32_t moduleId, ParamId paramId, float value);
         void handleSpawnMenuClickLocked(float x, float y);
         void handleSpawnMenuKeyLocked(int keyCode, int modifiers);
         /** Spawn-menu row under the pointer becomes the selection (its help shows). */
         void handleSpawnMenuHoverLocked(float x, float y);
         void updateHoverLocked(float x, float y);
         /** A drag of the canvas itself is under way. */
         bool gestureActiveLocked() const;
         /** Screen point (below the canvas title bar) to world. */
         float canvasToWorldX(float screenX) const { return screenToWorldX(screenX); }
         float canvasToWorldY(float screenY) const { return screenToWorldY(screenY - kTitleBarHeight); }
         float worldToScreenX(float worldX) const { return (worldX + mOffsetX) * mScale; }
         float worldToScreenY(float worldY) const { return (worldY + mOffsetY) * mScale + kTitleBarHeight; }
         int moduleAtWorldLocked(float worldX, float worldY) const;
         bool isPermanentLocked(int moduleId) const;
         void selectOnlyLocked(int moduleId);
         void deleteModulesLocked(const std::vector<int>& moduleIds);
         std::string copyModulesJsonLocked(const std::vector<int>& moduleIds) const;
         /**
          * `sameCanvas`: ids the snapshot does not hold still mean modules of this canvas (duplicate).
          * `group` holds edits already made that belong to the same undo step.
          */
         std::vector<int> pasteSnapshotLocked(const StateSnapshot& snapshot, float worldCenterX, float worldCenterY,
                                              bool sameCanvas, UndoCommand group = {});
         /** Moves a point off the canvas (a paste with no pointer yet) to the view's centre. */
         void pastePointLocked(float& screenX, float& screenY) const;
         void renderSelectionOverlay(Renderer2D& renderer);
         void renderContextMenu(Renderer2D& renderer, int viewWidth, int viewHeight);
         void renderTextEdit(Renderer2D& renderer) const;
         bool handleContextMenuClickLocked(float x, float y);
         void handleContextMenuKeyLocked(int keyCode);
         void runContextMenuItemLocked(int index);
         void handleTextEditKeyLocked(int keyCode, int modifiers);
         void commitTextEditLocked();
         /** Mouse-down on an input port with cables: lift the newest one and drag it from its source. */
         bool beginCableRedragLocked(float worldX, float worldY);
         void fitWorldRectLocked(float minX, float minY, float maxX, float maxY);
         /** Spawn menu rows in Find mode: modules matching the search, by display name. */
         std::vector<int> findMenuModulesLocked() const;
         int spawnMenuRowCountLocked() const;
         void ensureSpawnSelectionVisibleLocked();
         /** Wheel over the open spawn / find menu: scrolls its rows (true if the pointer was over it). */
         bool scrollSpawnMenuLocked(float deltaY, float mouseX, float mouseY);
         void updateHoverTargetLocked(float x, float y);
         std::map<std::string, float> moduleControlMap(const Module& module) const;
         /** The controls that are saved, copied and undone: all but the kParamTransient ones. */
         std::map<std::string, float> savedControlMap(const Module& module) const;
         std::map<std::string, std::string> moduleStringMap(const Module& module) const;
         void seedDefaultMidiCcMapLocked();

         /** The clip of a recording module before and after the notes no undo step holds yet. */
         struct ClipTake
         {
            std::shared_ptr<const NoteClip> before;
            std::shared_ptr<const NoteClip> after;
         };
         std::map<int, ClipTake> mClipTakes;
         bool mClipFullTold = false; // of the take under way
         /** A clip of this patch has recorded: until then, what arrives was played into the one before. */
         bool mClipsRecord = false;

         std::unique_ptr<PianoRoll::Host> mRollHost = makeRollHost();
         std::unique_ptr<PianoRoll> mRoll = std::make_unique<PianoRoll>(*mRollHost);
         NotePreviewListener mNotePreviewListener;

         std::unordered_map<int, std::unique_ptr<Module>> mModules;
         /** Drawing order of mModules' ids, bottom first. */
         std::vector<int> mZOrder;
         std::vector<int> mSelection;
         bool mIsMarquee = false;
         float mMarqueeStartX = 0.0f, mMarqueeStartY = 0.0f; // screen
         float mMarqueeEndX = 0.0f, mMarqueeEndY = 0.0f;
         std::vector<int> mMarqueeBaseSelection; // shift-marquee adds to this
         /** Group drag: every selected module's start position (one undo step on release). */
         std::map<int, std::pair<float, float>> mGroupDragStart;
         /** Cable lifted from an input (re-drag): restored as one undo group with its new end. */
         bool mRedragActive = false;
         UndoConnection mRedragOriginal;
         RenderStats mRenderStats;
         std::vector<Cable> mCableScratch; // this frame's cables, kept for its capacity
         CableActivity mCableActivity = CableActivity::Full;
         std::unique_ptr<SignalTapBus> mSignals; // copy of the fed bus (count 0: nothing fed)
         double mLiveNow = 0.0;
         std::vector<SignalWatch> mSignalWatches; // drawn by the last frame
         std::vector<SignalWatch> mWatchScratch; // being collected by this frame
         std::vector<uint8_t> mWatchStateScratch; // CableSignal, parallel to mWatchScratch
         std::vector<uint8_t> mWatchStates; // parallel to mSignalWatches
         uint32_t mSignalWatchGeneration = 0;
         std::vector<float> mWaveScratch; // this frame's waveforms, kMaxWavePoints per cable
         std::vector<CableDot> mCableDots;
         std::vector<PulseTrack> mPulseTracks;
         std::vector<PulseTrack> mPulseScratch;
         std::vector<int> mPhasedModules; // given a live phase by the last feedSignals
         int mHoverCable = -1; // index into mConnections while the pointer is on a live cable
         static constexpr int kMaxWavePoints = CableCurve::kMaxSegments + 1;
         int mViewHeight = 0;

         enum class MenuMode
         {
            Spawn,
            Find
         };
         MenuMode mMenuMode = MenuMode::Spawn;
         int mSpawnMenuScroll = 0; // first visible row

         int mContextMenuModuleId = -1;
         float mContextMenuX = 0.0f, mContextMenuY = 0.0f;
         float mContextMenuRenderX = 0.0f, mContextMenuRenderY = 0.0f;
         int mContextMenuSelected = 0;

         enum class TextEditKind
         {
            None,
            Title,
            Comment,
            SceneName
         };
         TextEditKind mTextEditKind = TextEditKind::None;
         int mTextEditModuleId = -1;
         int mTextEditSlot = -1; // SceneName
         std::string mTextEditBuffer;
         std::vector<Connection> mConnections;
         /** Cables that touch a placeholder: not wired into the graph, but saved back unchanged. */
         std::vector<StateConnection> mDanglingConnections;
         int mNextModuleId = 1;
         mutable CanvasMutex mMutex;

         float mOffsetX = 0.0f;
         float mOffsetY = 0.0f;
         float mScale = 1.0f;
         int mViewMoveFrames = 0; // > 0 while the user pans or zooms (kViewSettleFrames)

         int mDraggedModuleId = -1;
         int mControlModuleId = -1;
         bool mIsPanning = false;
         float mPanStartX = 0.0f, mPanStartY = 0.0f;
         bool mIsConnecting = false;
         int mConnectSourceId = -1;
         int mConnectSourcePort = -1;
         float mConnectEndX = 0.0f, mConnectEndY = 0.0f;
         bool mConnectTargetCompatible = true;
         /** The control a cable being dragged would land on (drawn highlighted), if any. */
         int mConnectTargetModuleId = -1;
         std::string mConnectTargetControl;

         // Alt-drag on a modulated control (ModuleCanvasModulation.cpp).
         int mModDepthModuleId = -1;
         std::string mModDepthControl;
         UndoConnection mModDepthCable;
         float mModDepthStart = 0.0f;
         float mModDepthStartWorldX = 0.0f;
         float mModDepthWidth = 1.0f;
         /** The control under a right-click (the menu offers its cables' settings, and pinning). */
         std::string mContextMenuControl;
         int mContextMenuSlot = -1; // the snapshots slot under it
         SceneSlot mCopiedScene;
         std::vector<PerformancePin> mPins;
         bool mLocked = false;

         bool mSpawnMenuOpen = false;
         bool mShowAnalyzer = false;
         bool mRecordingActive = false;
         int mViewWidth = 0;
         float mSpawnMenuX = 0.0f, mSpawnMenuY = 0.0f;
         int mSpawnMenuCategory = -1;
         std::string mSpawnMenuSearch;
         int mSpawnMenuSelectedIndex = 0;
         float mLastMouseX = 0.0f, mLastMouseY = 0.0f;
         float mSpawnMenuRenderX = 0.0f, mSpawnMenuRenderY = 0.0f;
         int mHoverModuleId = -1;
         std::string mHoverControl;
         bool mHoverTitleBar = false; // shows the module description
         int mHoverFrames = 0; // frames rendered on the same target (tooltip dwell)
         uint64_t mDrawnRevision = 0; // revision() when the last frame started

         TransportModule* mTransport = nullptr;
         ScaleModule* mScaleModule = nullptr;
         std::vector<MidiCcBinding> mMidiCcMap;
         int mMidiNoteChannel = -1;
         bool mMidiMapFromPatch = false;

         UndoStack mUndoStack;
         int mUndoSuppressDepth = 0;
         // Gesture capture (committed as one undo step on mouse-up).
         std::map<std::string, float> mGestureControls;

         int mMidiLearnModuleId = -1;
         std::string mMidiLearnControl;
         bool mScriptingEnabled = false;
         SnapshotListener mSnapshotListener;
         NoteClipListener mNoteClipListener;
         TransportListener mTransportListener;
         NoticeListener mNoticeListener;

         mutable std::shared_ptr<const AudioGraphSnapshot> mPublishedAudioGraph;
         // Control fast path (ModuleCanvasSnapshot.cpp): what the engine holds since the last publish.
         ParamSink mParamSink;
         std::vector<uint8_t> mParamMirror;
         /** Live depth of each route of the published plan (fast-path depth changes). */
         std::vector<float> mRouteDepthMirror;
         bool mMirrorPlaying = false;
         /** Records the play state the engine now holds and tells the transport listener on a change. */
         void setMirrorPlayingLocked(bool playing);
         float mMirrorBpm = 120.0f;
         uint64_t mGeneration = 0;
         uint32_t mParamSeq = 0;
         uint64_t mPublishCount = 0;
         uint64_t mClipPublishCount = 0;
         uint64_t mParamChangesSent = 0;

         static constexpr float kTitleBarHeight = 40.0f;
         static constexpr float kAnalyzerButtonWidth = 90.0f;
         static constexpr float kTransportBarHeight = 30.0f;

         float spawnButtonX() const { return 8.0f; }
         float analyzerButtonX() const { return spawnButtonX() + 120.0f; }
         float fitButtonX() const { return analyzerButtonX() + kAnalyzerButtonWidth + 8.0f; }
         static constexpr float kFitButtonWidth = 44.0f;
         static constexpr float kContextMenuWidth = 170.0f;
         static constexpr float kContextMenuRowHeight = 22.0f;
         static constexpr float kContextMenuPad = 4.0f;

      public:
         static constexpr float kMinScale = 0.25f;
         /** Cable sag (fraction of length), shared by drawing and the cable hit test. */
         static constexpr float kCableSag = 0.2f;
         static constexpr float kMaxScale = 4.0f;
         static Color getCategoryColor(ModuleCategory cat);
      };

   } // namespace wasm
} // namespace bespoke
