/**
 * BespokeSynth WASM - Audio graph processor
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AudioGraphTypes.h"
#include "BespokeWasm/SignalTaps.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include "BespokeWasm/adapters/SnapshotsModuleAdapter.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace bespoke
{
   namespace wasm
   {

      class AudioGraphEngine
      {
      public:
         struct NoteMessage
         {
            int pitch = 60;
            float velocity = 0.0f;
            bool isNoteOn = false;
            /**
             * When the note starts, in seconds on the host clock processBlock is given (AudioContext
             * time in the AudioWorklet engine). 0, or a host that passes no clock, plays it at the
             * start of the next block; a time the engine already rendered plays there too (late).
             */
            double timestamp = 0.0;
            int channel = 0;
            /**
             * -1: a performance note (QWERTY, MIDI in, a Script module without Note cables). Otherwise
             * a note for that Script module's own Note cables, put in its queue (ScriptNoteQueue) at
             * the note's frame so the Script adapter emits it there.
             */
            int scriptModuleId = -1;
            /**
             * A performance note no host echoes to the MIDI output itself (Script notes sent straight
             * to the engine): reported there unless a Note processor owns the performance.
             */
            bool echoMidiOut = false;
            /** The gesture this note belongs to (NoteExpression.h); 0 for a note without expression. */
            int noteId = 0;
            /** What the note starts at, or for an isExpression message the gesture's new values. */
            NoteExpression expression{};
            /**
             * Not a note: new expression for the notes of gesture `noteId`. Applied at the first
             * control-period boundary at or after `timestamp`, so it never splits a block, and never
             * before the gesture's note-on.
             */
            bool isExpression = false;
         };

         /** A note the graph played, for the selected MIDI output (see setMidiOutCapture). */
         struct MidiOutNote
         {
            int pitch = 60;
            float velocity = 0.0f;
            bool isNoteOn = false;
            int channel = 0;
            /** As WasmNoteEvent: an MPE output gives the gesture a member channel and plays its expression. */
            int noteId = 0;
            NoteExpression expression{};
            /** New expression for `noteId` (pitch, velocity and channel unused). */
            bool isExpression = false;
         };

         static constexpr int kMaxNoteRingCapacity = 256;
         /** Timed notes drained from the ring and waiting for their block (the rest stay in the ring). */
         static constexpr int kMaxPendingNotes = kMaxNoteRingCapacity;
         /** Expression waiting for its frame. Bounds only a flood: untimed values for a gesture replace each other. */
         static constexpr int kMaxPendingExpressions = 256;
         /** Expression due in one block, at most one per gesture and control period. */
         static constexpr int kMaxBlockExpressions = 128;
         /** Gestures followed while the transport is stopped: more than anyone has fingers. */
         static constexpr int kMaxStoppedGestures = 64;
         /** Notes of gestures sounding on the MIDI output (a chorder plays several per gesture). */
         static constexpr int kMaxMidiOutGestureNotes = 128;
         /** A timestamp further ahead than this plays now: a host clock mix-up, not a schedule. */
         static constexpr double kMaxScheduleAheadSeconds = 1.0;
         static constexpr int kMidiOutRingCapacity = 512;
         static constexpr int kMaxNoteEventsPerBlock = 64;
         /** Most sub-pieces one piece splits into at event frames (later events start a little early). */
         static constexpr int kMaxEventSplits = 32;
         static constexpr int kMaxBlockSize = 2048;
         static constexpr int kParamQueueCapacity = 1024;
         /** Applied changes remembered for re-applying over a snapshot built before them. */
         static constexpr int kRecentParamCapacity = 256;
         static constexpr int kMaxParamSmoothers = 64;
         /**
          * What control `paramId` of a module plays: its value after the fast path, glides and
          * snapshots, before its modulation cables. False when it has none. Between blocks.
          */
         bool liveParamValue(const AudioGraphSnapshot& graph, int moduleId, ParamId paramId, float& value) const;
         /** Recalls from notes and pulses one piece takes; more in 128 frames are dropped. */
         static constexpr int kMaxSceneEvents = 64;

         struct Stats
         {
            uint64_t prepareCount = 0; // prepareRuntimeStates calls
            uint64_t adoptCount = 0; // tracked snapshots copied into the live params
            uint64_t paramChangesApplied = 0;
            uint64_t paramChangesDropped = 0; // queue full
            uint64_t paramChangesStale = 0; // older than the adopted snapshot
            uint64_t skippedNodes = 0; // processed before prepareRuntimeStates saw them
            uint64_t timedNotes = 0; // notes with a timestamp, played on a host clock
            uint64_t lateNotes = 0; // timed notes whose frame was already rendered (played at a block start)
            uint64_t splitBlocks = 0; // blocks rendered in pieces so a note starts on its frame
            uint64_t runtimeStateBytes = 0; // module runtime state held now (freed when a module leaves)
            uint64_t runtimeStates = 0; // modules holding runtime state
            uint64_t expressionsApplied = 0; // expression events handed to the graph
            uint64_t expressionsDropped = 0; // no room; the gesture's next value replaces it anyway
         };

         AudioGraphEngine();
         ~AudioGraphEngine();

         AudioGraphEngine(const AudioGraphEngine&) = delete;
         AudioGraphEngine& operator=(const AudioGraphEngine&) = delete;

         /**
          * Producer side of the SPSC note ring. A full ring drops this (the newest) note and
          * counts it in noteDropCount(); the producer never moves the consumer's read index.
          * Expression is refused from half full (Stats::expressionsDropped), so a controller's
          * stream of it never costs a note.
          */
         void queueNote(const NoteMessage& note);
         uint64_t noteDropCount() const { return mNoteDropCount.load(std::memory_order_relaxed); }
         /**
          * Pops up to `maxNotes` notes this engine has not rendered: first the final state of every
          * key touched while the transport was stopped (see absorbQueuedNotesWhileStopped), then
          * timed notes and expression waiting for their block, then the ring, oldest first. Only
          * while nothing processes the engine: the UI module hands them to the AudioWorklet engine
          * when that takes over playback (a chord held before Play).
          */
         int takeQueuedNotes(NoteMessage* dst, int maxNotes);

         /**
          * Consumer side; call only from the thread that runs processBlock, while the transport
          * is stopped. Folds queued notes into a per-key final state (held + velocity), so keys
          * played while stopped never replay as a burst on Play: the first playing block emits
          * one event per touched key instead (note-on if still held, else note-off). Notes with a
          * note id are followed per gesture, so two fingers on one key each get their own event, and
          * a held one starts at its latest expression. Timing is dropped. Notes for a Script
          * module's cables are not folded: note-offs go to its queue, note-ons are dropped (a
          * stopped Script module emits nothing). processBlock does this
          * itself while it is called stopped; a host that stops calling it with the transport
          * (SDL, main-thread ring) calls this after queueing so the ring cannot fill.
          */
         void absorbQueuedNotesWhileStopped();

         /**
          * While enabled, notes from the graph's note emitters (sequencers, drums, script, arp,
          * and any processor whose output is not itself cabled into another processor) are
          * queued for drainMidiOut. Stopping the transport queues note-offs for everything
          * still sounding on the output. Off by default so nothing queues with no consumer.
          */
         void setMidiOutCapture(bool enabled);
         /** UI thread: copy up to `maxNotes` queued notes in delivery order. */
         int drainMidiOut(MidiOutNote* dst, int maxNotes);
         /**
          * What recording clip players hand the UI thread (ClipCapture.h), oldest first; returns how
          * many. One thread at a time: the reader of the ring.
          */
         int drainClipRecords(ClipRecord* dst, int maxRecords);
         /**
          * Ends what clip players record, as a stopped transport does. For the main-thread players: they
          * stop rendering at Stop, so no block comes that could. Only on the thread that renders.
          */
         void endClipCaptures();
         uint64_t midiOutDropCount() const { return mMidiOutDropCount.load(std::memory_order_relaxed); }

         /**
          * Producer side of the SPSC param queue (the thread that queues notes). Applied at the
          * start of the next block over the adopted snapshot's params; changes with seq at or below
          * the snapshot's paramSeq are skipped. Returns false when the queue is full (the caller
          * republishes instead).
          */
         [[nodiscard]] bool queueParamChange(const ParamChange& change);
         Stats stats() const;
         /**
          * Adopts `graph` and applies the queued param changes now. For hosts that stop calling
          * processBlock with the transport (SDL, main-thread ring), on the thread that would run it,
          * so a stopped session cannot fill the queue.
          */
         void applyQueuedParams(const AudioGraphSnapshot& graph);

         /** Grow buffer arenas on the UI thread (init / buffer-size changes). */
         void prepareForBlock(int maxBlockSize, int maxAudioSlots, int maxModulationSlots);

         /**
          * Zero the transport clock, drop queued input notes and all module runtime state (offline /
          * determinism / a new patch). Queues note-offs for notes still sounding on the MIDI output.
          */
         void resetClock();

         /**
          * UI thread, after each topology publish: create runtime state for new nodes, free the
          * state of nodes that left the graph, and size the plan-dependent scratch (event
          * buffers, live params, input lists), so processBlock never allocates. Each module's
          * state is its own allocation, so adding or removing other modules neither moves nor
          * copies it; a module that comes back (undo) starts from a fresh state. A node this has
          * not seen is skipped by processBlock (counted in Stats::skippedNodes). Assumes the
          * audio graph is not running concurrently (main-thread audio, or the worklet thread
          * that also runs processBlock).
          */
         void prepareRuntimeStates(const AudioGraphSnapshot& graph);
         /** The runtime state the engine holds for `moduleId` (nullptr if none): diagnostics and tests. */
         const void* runtimeStateOf(int moduleId) const;

         /** Transport position in beats at the end of the last processed block (0 when stopped). */
         double beatPosition() const { return mPublishedBeat.load(std::memory_order_relaxed); }
         /** Tempo and play state the last processed block ran at (snapshot plus queued changes). */
         float transportBpm() const { return mPublishedBpm.load(std::memory_order_relaxed); }
         bool transportPlaying() const { return mPublishedPlaying.load(std::memory_order_relaxed); }

         /**
          * Largest |sample| reaching the Output module since the last call, per
          * channel (0 = L, 1 = R). Measured on the summed input, before the
          * Output limiter, so values above 1 mean the patch is clipping.
          * Single reader (UI thread); resets on read.
          */
         float takeOutputPeak(int channel);

         /**
          * Offline renders: the live InputAudioBus belongs to what is playing now, so an engine with
          * this off hears silence and takes no frames from the bus (on by default).
          */
         void setLiveInput(bool enabled) { mLiveInput = enabled; }
         /**
          * The end of an export: sequencers and note processors keep running, so held notes get
          * their note-offs, but no new note starts and no pulse goes out. What still sounds is the
          * patch ringing out.
          */
         void setTailMode(bool enabled) { mTailMode = enabled; }

         static constexpr int kMaxStemTaps = 8;
         /**
          * Stem recording: each block copies the main Audio output of up to kMaxStemTaps modules
          * into stemChannel(stem, 0/1), stereo (a mono output fills both channels), at the frames
          * the block rendered. Call on the thread that runs processBlock, between blocks; the first
          * call with taps allocates the buffers, so do it outside the audio callback's RT scope.
          * Duplicate and negative ids are dropped; returns the number of taps now set. With none
          * set, processBlock does no stem work at all. A tapped module that did not run in a block
          * (stopped transport, bypassed, or on no path the plan schedules) records silence there.
          */
         int setStemTaps(const int* moduleIds, int count);
         int stemTapCount() const { return mStemCount; }
         /** The module stem `stem` taps, or -1. */
         int stemTapModule(int stem) const;
         /** Stem `stem`, channel 0 or 1, for the last processBlock's frames; nullptr when not set. */
         const float* stemChannel(int stem, int channel) const;

         /**
          * What the watched modules (WasmModuleAdapter::tapKind) last played; nullptr until a
          * prepared graph has one. Slots are handed out by prepareRuntimeStates and filled by
          * processBlock, so read it on that thread, between blocks.
          */
         const TapBus* tapBus() const { return mTapBus.get(); }

         /**
          * Signal taps (SignalTaps.h): from the next block, the engine keeps a decimated history
          * of each listed output in signalTapBus()->taps, in list order. Duplicates, negative ids
          * and anything past kMaxSignalTaps are dropped; returns the number watched. An output
          * that stays on the list keeps its history. Call on the thread that runs processBlock,
          * between blocks; the first call with watches allocates the bus, so do it outside the
          * audio callback's RT scope. With none watched, processBlock does no tap work.
          */
         int setSignalWatches(const SignalWatch* watches, int count);
         int signalWatchCount() const { return mSignalBus ? static_cast<int>(mSignalBus->count) : 0; }
         /** nullptr until something was watched. Read it on the processBlock thread, between blocks. */
         const SignalTapBus* signalTapBus() const { return mSignalBus.get(); }

         /**
          * Stopped transport is a hard mute: the block is silent and nothing (delay or reverb
          * tails included) keeps rendering until Play. Sequencers reset, held MIDI-out notes get
          * note-offs, and performance notes are folded per key (absorbQueuedNotesWhileStopped).
          *
          * `hostTimeSeconds` is the block's first frame on the clock NoteMessage::timestamp uses.
          * With it, a timed note starts on its own frame: the block is rendered in pieces split
          * there (each piece runs the whole plan), and a note due in a later block waits for it.
          * A note never goes out before an earlier-queued one for the same key and destination.
          * Negative (SDL, main-thread ring, offline): every note plays at the block start.
          */
         void processBlock(const AudioGraphSnapshot& graph,
                           float* const* output,
                           int numOutputChannels,
                           int numSamples,
                           float sampleRate,
                           double hostTimeSeconds = -1.0);

      private:
         struct RuntimeSlot
         {
            int moduleId = -1; // -1: free (index on mFreeSlots)
            int typeIndex = -1;
            uint32_t size = 0;
            uint8_t* data = nullptr; // the module's own 16-byte aligned allocation
            uint32_t stamp = 0; // last prepareRuntimeStates that saw the module
         };

         /**
          * Notes that wait for their note-off. When it will not come any more (orphanAll), the engine
          * sends one itself (endOrphans).
          */
         struct OpenNotes
         {
            static constexpr int kMaxNotes = 160; // every pitch at once, plus a few doubled by gestures

            struct Note
            {
               int noteId = 0;
               int16_t pitch = 0;
               int8_t channel = 0;
               int8_t port = 0;
               bool orphaned = false;
            };

            void follow(const WasmNoteEvent& event, int port);
            void orphanAll();
            /** Writes note-offs at `beat` for up to `room` orphans to `out`; returns how many. */
            int endOrphans(WasmNoteEvent* out, int room, double beat);

            Note notes[kMaxNotes]{};
            int count = 0;
         };

         /** The open notes of a note emitter. */
         struct EmitterNotes
         {
            /** What a processor's input holds; orphaned when the cables it came through change. */
            OpenNotes input;
            uint32_t inputKey = 0; // those cables (EventSourcePlan::noteSourceKey)
            /** What the emitter plays; orphaned when a stop makes the module forget it. */
            OpenNotes output;
            uint32_t stamp = 0; // last prepareRuntimeStates that saw the emitter
         };

         struct NodeRuntime
         {
            int moduleId = -1;
            int typeIndex = -1;
            int slotIndex = -1; // into mRuntimeSlots; -1 when the adapter has no state
            int tapSlot = -1; // into mTapBus->taps; -1 when the module is not watched
            int signalHead = -1; // first of the node's signal taps (mSignalNext chains the rest)
            EmitterNotes* emitterNotes = nullptr; // into mEmitterNotes; note emitters in the plan only
         };

         struct ParamSmoother
         {
            uint32_t liveOffset = 0; // byte offset of the float in mLiveParams
            int nodeIndex = -1;
            float current = 0.0f;
            float target = 0.0f;
            float smoothingMs = 0.0f;
            bool active = false;
         };

         /** A smoothed control's move over the current piece: a kParamAudioRate control ramps per sample. */
         struct PieceRamp
         {
            int nodeIndex = -1;
            uint32_t paramOffset = 0; // byte offset of the float in the node's Params
            float from = 0.0f; // the value the previous piece ended on
            float to = 0.0f; // the value this piece ends on (the live param)
         };

         /** The slot holding `node`'s runtime state, created if new; -1 for a stateless adapter. */
         int slotFor(const AudioGraphNode& node);
         /** Prepared runtime state of `node` (no allocation); false when it was never prepared. */
         bool preparedState(int nodeIndex, const AudioGraphNode& node, void*& state);
         void adoptSnapshot(const AudioGraphSnapshot& graph);
         /** True when `graph` is the adopted one with other note clips: only those are taken over. */
         bool adoptNoteClips(const AudioGraphSnapshot& graph);
         void drainParamQueue(const AudioGraphSnapshot& graph);
         void applyParamChange(const AudioGraphSnapshot& graph, const ParamChange& change, bool smooth);
         void advanceSmoothers(const AudioGraphSnapshot& graph, int numSamples, float sampleRate);
         /** Play starts: controls turned while it was stopped are where they were left, as in an export. */
         void settleSmoothers(const AudioGraphSnapshot& graph);
         const void* liveParamsFor(const AudioGraphSnapshot& graph, const AudioGraphNode& node) const;
         /** Live params to apply a change to; nullptr for an untracked snapshot (read-only). */
         void* writableLiveParamsFor(const AudioGraphSnapshot& graph, const AudioGraphNode& node);
         /** A note due in the current block, `offset` frames after its start. */
         struct BlockNote
         {
            int offset = 0;
            NoteMessage note;
         };

         struct MidiOutGestureNote
         {
            int noteId = 0;
            int pitch = 0;
            int channel = 0;
            int moduleId = -1; // the emitter that played it; -1: the performance
         };

         void destroySlot(RuntimeSlot& slot);
         void releaseSlot(int index);
         void resetEventSourceState();
         bool popRingNote(NoteMessage& note);
         void foldNoteWhileStopped(const NoteMessage& note);
         /**
          * Moves ring notes into the pending list, then picks the ones due in this block (all of
          * them without a host clock) into mBlockNotes, sorted by offset.
          */
         void collectBlockNotes(double hostTimeSeconds, int numSamples, float sampleRate);
         /** Expression from the ring: into the pending list, over an untimed value of the same gesture. */
         void holdExpression(const NoteMessage& message);
         /**
          * Picks the pending expression due in this block: each goes to the first control-period
          * boundary at or after its frame (the same frame at any host block size).
          */
         void collectBlockExpressions(double hostTimeSeconds, int numSamples, float sampleRate);
         /** Adds the expression due `offset` frames into the block to the piece's performance events. */
         void deliverExpressions(const AudioGraphSnapshot& graph, int offset);
         void foldGestureWhileStopped(const NoteMessage& note);
         void dropStoppedGestures(int first, int count);
         /** Writes up to the per-block limit of collapsed stopped-transport notes; true when all went out. */
         bool emitStoppedNotes();
         /** Hands a due note to the performance list of the piece that starts at it, or its Script queue. */
         void deliverNote(const AudioGraphSnapshot& graph, const NoteMessage& note);
         /** Renders frames [offset, offset + numSamples) of the block with the notes delivered so far. */
         void processPiece(const AudioGraphSnapshot& graph,
                           float* const* output,
                           int hostChannels,
                           int offset,
                           int numSamples,
                           float sampleRate);

         // One piece, in order (AudioGraphEvents.cpp, AudioGraphNodes.cpp).
         struct Piece;
         /**
          * Runs the emitters whose EventSourcePlan::feedsScenes is `feeders` over `piece`, a part of
          * `whole` that starts at frame piece.eventFrom. Event frames are relative to `whole`.
          */
         void runPulseSources(const Piece& whole, const Piece& piece, bool feeders);
         void runNoteSources(const Piece& whole, const Piece& piece, bool feeders);
         /** Modulation and audio steps over `piece`, receiving the events that start in it. */
         void runSteps(const Piece& piece);
         /** Frames (sorted, unique, inside the piece) where an emitted event starts; at most `max`. */
         int eventSplitFrames(const Piece& piece, int from, int to, int* frames, int max) const;
         void runModulationStep(const Piece& piece, const PlanStep& step);
         void runAudioStep(const Piece& piece, const PlanStep& step);
         /** Longest live release of the step's releaseEnvelopes, in ms (0 without one). */
         float downstreamReleaseMs(const Piece& piece, const PlanStep& step) const;
         void writeHostOutput(const Piece& piece, float* const* output, int hostChannels);

         WasmAudioProcessContext pieceContext(const Piece& piece) const;
         WasmNoteEvent* noteSourceEvents(int slot);
         WasmPulseEvent* pulseSourceEvents(int slot);
         static void quantizeNotes(const AudioGraphSnapshot& graph, WasmNoteEvent* notes, int count);
         /**
          * Pulses of the emitters in `sources` with a scratch slot below `limit` (those already ran)
          * that start inside the piece's event window, with frameOffset relative to the window.
          */
         void mergePulses(const Piece& piece,
                          PlanRange sources,
                          int limit,
                          const WasmPulseEvent*& merged,
                          int& mergedCount);
         void mergeNotes(const Piece& piece,
                         PlanRange sources,
                         int limit,
                         const WasmNoteEvent*& merged,
                         int& mergedCount);
         /** Sets frameOffset from timeBeats (pulses always, notes that carry a beat). */
         static void stampPulseFrames(const Piece& whole, const Piece& piece, WasmPulseEvent* pulses, int count);
         static void stampNoteFrames(const Piece& whole, const Piece& piece, WasmNoteEvent* notes, int count);
         /** The cabled notes, or the performance notes when the module has no Note cable. */
         void notesFor(const Piece& piece,
                       bool hasNoteCable,
                       PlanRange sources,
                       int limit,
                       const WasmNoteEvent*& notes,
                       int& count);
         /** Fills the step's audio input scratch; returns the input count and the widest input. */
         int gatherAudioInputs(const Piece& piece, const PlanStep& step, int& inputChannels);
         /** Zeroes the step's extra Audio outputs; returns how many it handed out in `auxChannels`. */
         int prepareAuxOutputs(const Piece& piece, const PlanStep& step, int numChannels, float** auxChannels);
         /** Sum of the step's cables into Modulation ports, or null without any. */
         const float* sumModulation(const Piece& piece, const PlanStep& step);
         /** Silences the outputs of a step that cannot run. */
         void silenceStep(const Piece& piece, const PlanStep& step);

         // Module taps (AudioGraphTaps.cpp).
         /** Gives every watched node of `graph` a slot, keeping the ones modules already had. */
         void assignTaps(const AudioGraphSnapshot& graph);
         /** The tap of the node, or nullptr when it has none. */
         ModuleTap* tapFor(int nodeIndex, int moduleId);
         void captureNoteTap(int nodeIndex, int moduleId, const WasmNoteEvent* notes, int count);
         /** Releases every held note on the taps (transport stop, clock reset). */
         void clearTapNotes();

         // Signal taps (AudioGraphSignalTaps.cpp).
         /** Ties each watched output to its node of the prepared graph. */
         void resolveSignalTaps();
         int signalHeadOf(int nodeIndex, int moduleId) const;
         bool signalsWatched() const { return mSignalBus && mSignalBus->count > 0; }
         /** `ordinal`: which Audio output of the node (0 = main); 0 for Modulation. `right` may be null. */
         void captureSignal(int nodeIndex,
                            int moduleId,
                            SignalTapKind kind,
                            int ordinal,
                            const float* left,
                            const float* right,
                            int numSamples);
         void captureSignalNotes(int nodeIndex, int moduleId, const WasmNoteEvent* notes, int count);
         void captureSignalPulses(int nodeIndex, int moduleId, int count);
         /** WasmModuleAdapter::tapPhase of the node, onto each of its taps. */
         void captureSignalPhase(int nodeIndex, int moduleId, float phase);
         /** Forgets every tap's history (transport stop, clock reset). */
         void clearSignalTaps();

         // Snapshots and morphs (AudioGraphScenes.cpp).
         enum class SceneMode : uint8_t
         {
            Free, // the control plays its own value (the patch's, or the user's)
            Held, // the module holds it at `current`
            Gliding, // on its way from `from` to `goal`
            Switching, // changes to `goal` at the bank's switchBeat
            Pad, // follows the XY pad
         };

         /** One control of one bank (parallel to AudioGraphSnapshot::sceneTargets). */
         struct SceneTargetState
         {
            SceneTarget id{};
            const ParamDescriptor* param = nullptr; // null: the control does not exist in this graph
            int nodeIndex = -1;
            uint32_t liveOffset = 0; // byte offset of the value in mLiveParams
            SceneMode mode = SceneMode::Free;
            bool toBase = false; // the way back: Free once it arrives
            bool userTouched = false; // changed by the user while a recall made in the UI waits for its beat
            uint8_t curve = 0; // MorphCurve
            bool durationInBeats = false;
            float duration = 0.0f; // ms or beats
            float base = 0.0f; // the control's own value: what it plays when nothing holds it
            float current = 0.0f; // what it plays now
            float from = 0.0f;
            float goal = 0.0f;
            float spanFrom = 0.0f; // the control period being rendered
            float spanTo = 0.0f;
            double progress = 0.0;
         };

         struct SceneBankState
         {
            int moduleId = -1;
            int nodeIndex = -1;
            uint32_t begin = 0; // mSceneTargets
            uint32_t count = 0;
            SnapshotsParams settings{}; // the module's controls this piece, cables applied
            bool padOn = false;
            bool moving = false; // some target glides or follows the pad
            int active = -1; // slot last recalled
            int position = -1; // slot the next pulse steps on from
            int requested = -1; // recall made in the UI, taken up by the next piece
            int pending = -1; // slot waiting for pendingBeat
            bool pendingFromUi = false;
            double pendingBeat = 0.0;
            bool switchPending = false; // targets in SceneMode::Switching wait for switchBeat
            double switchBeat = 0.0;
            double morphStart = 0.0; // beats, of the recall to `active`
            double morphBeats = 0.0;
         };

         /** A recall asked for inside a piece. */
         struct SceneEvent
         {
            int frame = 0;
            double beat = -1.0;
            int bank = 0;
            int slot = -1; // -1: the next filled one
            bool fromUi = false;
         };

         void prepareScenes(const AudioGraphSnapshot& graph);
         /**
          * Ties the prepared targets to `graph`. `paramsReset`: the live params were just copied from
          * it, so what the modules hold is put back over them.
          */
         void adoptScenes(const AudioGraphSnapshot& graph, bool paramsReset);
         void forgetScenes();
         /** Transport stop: every control plays its own value again, and stepping starts over. */
         void releaseScenes(const AudioGraphSnapshot& graph);
         /** True when a module still holds the control: the change only moved its base. */
         bool applySceneParamChange(const ParamChange& change, float value, bool live);
         void applySceneRecall(const AudioGraphSnapshot& graph, const ParamChange& change, bool live, bool stale);
         SceneTargetState* sceneTargetOf(const SceneBankState& bank, const SceneTarget& id);
         void beginScenePiece(const Piece& piece);
         void collectSceneEvents(const Piece& piece);
         void addSceneNote(int bank, const WasmNoteEvent& note);
         void addSceneEvent(const SceneEvent& event);
         /** Applies what is due at `frame` (beat `beat`) of the piece. */
         void runSceneEvents(const Piece& piece, int frame, double beat);
         /** The next frame in (frame, piece.numSamples] where a recall or switch falls, and its beat. */
         int nextSceneFrame(const Piece& piece, int frame, double& beat) const;
         void requestScene(const Piece& piece, const SceneEvent& event, double beat);
         void startScene(const Piece& piece, size_t bankIndex, int slot, double beat);
         static double morphBeats(const Piece& piece, const SceneBankState& bank);
         void startPad(const Piece& piece, size_t bankIndex, bool immediately);
         void stopPad(const Piece& piece, SceneBankState& bank);
         /** Sends a control the bank holds to `goal` with its morph settings (`toBase`: and lets it go there). */
         void setSceneTargetGoal(const Piece& piece, SceneBankState& bank, SceneTargetState& target, float goal, bool toBase);
         /** Makes the bank hold a control that was free, or that another bank held. */
         void takeSceneTarget(const SceneBankState& bank, SceneTargetState& target);
         void switchSceneTargets(const AudioGraphSnapshot& graph, SceneBankState& bank);
         /** The control's value at the pad's position; false when no corner slot has one. */
         bool padGoal(const AudioGraphSnapshot& graph, size_t bankIndex, uint32_t targetIndex, float& goal) const;
         void writeSceneValue(SceneTargetState& target, float value);
         void finalizeSceneNode(const AudioGraphSnapshot& graph, int nodeIndex);
         void beginSceneSpan(const Piece& piece, int frames);
         /** Moves gliding controls over the next `numSamples` frames, up to `gridFrames` from the control grid. */
         void advanceScenes(const Piece& piece, int numSamples, int gridFrames);
         void publishSceneTaps(const Piece& piece);

         // Per-parameter modulation (AudioGraphModulation.cpp).
         /**
          * The Params `node` runs with this piece: its live params, or a copy with its modulation
          * cables applied (finalized). With `context`, kParamAudioRate controls also get per-sample
          * values there (paramSignals) until clearParamSignals.
          */
         const void* paramsForPiece(const Piece& piece,
                                    int nodeIndex,
                                    const AudioGraphNode& node,
                                    const WasmModuleAdapter& adapter,
                                    WasmAudioProcessContext* context);
         void clearParamSignals(const Piece& piece, int nodeIndex);
         const PieceRamp* pieceRampFor(int nodeIndex, uint32_t paramOffset) const;
         /** Stores the last value of each route from `step` into an event emitter (read next piece). */
         void sampleHeldRoutes(const Piece& piece, const PlanStep& step);
         float routeDepth(const AudioProcessPlan& plan, uint32_t routeIndex) const;
         /** dst[i] += scale * signal[i] + offset over the piece (an audio slot is read as mono). */
         void accumulateSignal(float* dst, PlanSignal signal, float scale, float offset, int numSamples);
         float signalSample(PlanSignal signal, int index, int numSamples);
         /** dst[i] += depth * the route's signal in its polarity and through its curve. */
         void accumulateRoute(float* dst, const PlanParamRoute& route, float depth, int numSamples);

         // Feedback cables (AudioGraphFeedback.cpp): a kFeedbackDelayFrames ring per line.
         /** Zeroes the rings when the plan's set of feedback cables differs from the last one played. */
         void syncFeedbackLines(const AudioProcessPlan& plan);
         void clearFeedbackLines();
         /** Copies each line's signal from kFeedbackDelayFrames ago into its delayed slot. */
         void loadFeedbackLines(const Piece& piece);
         /** Writes `step`'s output into the rings of the feedback cables leaving it. */
         void storeFeedbackLines(const Piece& piece, const PlanStep& step);
         /** Lays out (and clears) the compensation rings when the plan's input delays differ from the last. */
         void syncCompensation(const AudioProcessPlan& plan);
         /** `input` read `delay` frames late through the ring of plan input `inputIndex`. */
         void delayAudioInput(const Piece& piece, size_t inputIndex, int delay, int scratchIndex, WasmAudioInput& input);

         /** `moduleId`: the emitter whose notes they are (-1: the performance). */
         void pushMidiOut(const WasmNoteEvent* notes, int count, int moduleId = -1);
         void flushMidiOutHeld();
         void endMidiOutNote(const MidiOutGestureNote& note);
         /** Ends the MIDI-out notes of emitters that `graph` no longer plays out. */
         void releaseOrphanedMidiOut(const AudioGraphSnapshot& graph);
         /** The open notes of the emitter at `nodeIndex`; null when it was never prepared. */
         EmitterNotes* emitterNotes(int nodeIndex, int moduleId);
         /** Puts the note-offs of notes whose cables are gone in front of a processor's input. */
         void followInputNotes(const Piece& piece, EmitterNotes& open, uint32_t sourceKey,
                               const WasmNoteEvent*& notes, int& count);
         /** Puts the note-offs of notes the emitter forgot at a stop in front of what it plays now. */
         void followOutputNotes(const Piece& piece, EmitterNotes& open, WasmNoteEvent* emitted, int& count);
         /** Planar slot: channel 0 at slot * 2 * block, channel 1 one block later. */
         float* audioSlotBuffer(int slot, int channel, int numSamples);
         int audioSlotChannels(int slot) const;
         float* modulationSlotBuffer(int slot, int numSamples);
         void publishOutputPeaks(const float* const* channels, int numChannels, int numSamples);
         /** Copies a step's main output into the stem that taps `moduleId`, if one does. */
         void captureStem(const Piece& piece, int moduleId, float* const* channels, int numChannels);
         float* stemBuffer(int stem, int channel);

         struct ProcessScratch;

         bool mLiveInput = true;
         bool mTailMode = false;

         // Stem taps (setStemTaps): planar stereo, kMaxBlockSize frames per channel and stem.
         int mStemModules[kMaxStemTaps] = { -1, -1, -1, -1, -1, -1, -1, -1 };
         int mStemCount = 0;
         std::vector<float> mStemArena;

         std::vector<RuntimeSlot> mRuntimeSlots;
         std::vector<int> mFreeSlots; // released mRuntimeSlots indices, reused first
         std::unordered_map<int, int> mSlotIndexByModuleId;
         std::unordered_map<int, std::unique_ptr<EmitterNotes>> mEmitterNotes; // by module id
         uint32_t mPrepareStamp = 0;
         size_t mRuntimeStateBytes = 0;
         std::vector<float> mAudioArena;
         /** Channels written to each audio slot this block (1 = mono, read R as L). */
         std::vector<uint8_t> mSlotChannels;
         std::vector<float> mModulationArena;
         std::vector<float> mSummedModulation;
         std::vector<float> mInputScratch;
         int mPreparedBlockSize = 0;
         int mPreparedAudioSlots = 0;
         int mPreparedModulationSlots = 0;

         std::vector<NodeRuntime> mNodeRuntime; // by node index of the last prepared snapshot
         std::unique_ptr<TapBus> mTapBus; // allocated by the first prepare that needs it
         std::unique_ptr<SignalTapBus> mSignalBus; // allocated by the first setSignalWatches with watches
         std::unique_ptr<SignalTapBus> mSignalScratch; // setSignalWatches reorders through it
         int16_t mSignalNext[kMaxSignalTaps] = {}; // the node's next tap, -1 at the end
         int16_t mSignalOrdinal[kMaxSignalTaps] = {}; // Audio output ordinal, or the Note port filter (-1 = any)
         // Plan-sized event scratch (prepareRuntimeStates): kMaxNoteEventsPerBlock per emitter.
         std::vector<WasmNoteEvent> mNoteSourceScratch;
         std::vector<int> mNoteSourceCounts;
         std::vector<WasmPulseEvent> mPulseSourceScratch;
         std::vector<int> mPulseSourceCounts;
         std::vector<WasmAudioInput> mAudioInputScratch;
         std::vector<float> mDownmixScratch; // one block per audio input summed to a Mono port

         // Per-parameter modulation scratch (prepareRuntimeStates sizes it for the plan).
         std::vector<float> mRouteDepth; // live depth per plan route (kModDepthParamBase changes)
         bool mRouteDepthsLive = false; // false: read the plan's depths (untracked snapshot)
         std::vector<float> mRouteHeld; // last raw value of each held route's source
         std::vector<uint8_t> mModulatedParams; // one node's Params with its cables applied
         std::vector<const float*> mParamSignalPtrs; // by ParamId, for the step being run
         std::vector<float> mParamSignalArena; // maxAudioRateParams blocks
         bool mParamSignalsSet = false; // mParamSignalPtrs holds a signal (clearParamSignals resets)
         int mPieceRampCount = 0; // ProcessScratch::pieceRamps filled by advanceSmoothers this piece

         // Feedback rings (prepareRuntimeStates sizes them): 2 x kFeedbackDelayFrames per line.
         std::vector<float> mFeedbackRing;
         std::vector<uint8_t> mFeedbackChannels; // channels last written per line (1 = mono)
         int mFeedbackPos = 0; // frame of the rings the next piece reads, then writes

         // Latency compensation (prepareRuntimeStates sizes it): a 2-channel ring per delayed input.
         std::vector<float> mCompensationArena; // 2 x compensationFrames
         std::vector<int> mCompensationOffset; // parallel to audioInputSlots: ring start, -1 for none
         std::vector<int> mCompensationPos;
         std::vector<float> mCompensationScratch; // maxAudioFanIn x 2 blocks: the delayed inputs
         uint64_t mCompensationSignature = 0;
         uint64_t mFeedbackSignature = 0;

         // Snapshots modules (prepareScenes sizes these).
         std::vector<SceneBankState> mSceneBanks; // parallel to the prepared graph's sceneBanks
         std::vector<SceneTargetState> mSceneTargets; // parallel to its sceneTargets
         std::vector<uint32_t> mSceneMoving; // targets that move in the current span
         bool mScenesReady = false; // the two match the adopted graph
         bool mSceneSpanDue = false; // something changed: the next frames start a new span
         bool mScenesStarting = true; // no piece played since the transport started
         int mSceneSpanLength = 0; // frames from the span's start to the next control-period boundary
         int mSceneSpanPos = 0;
         int mSceneEventCount = 0;
         int mSceneEventNext = 0; // first event not applied yet

         // Live parameters: the adopted snapshot's arena with queued changes applied.
         std::vector<uint8_t> mLiveParams;
         bool mLiveParamsValid = false;
         const AudioGraphSnapshot* mAdoptedGraph = nullptr;
         uint64_t mAdoptedGeneration = 0;
         uint64_t mAdoptedTopology = 0;
         uint32_t mAdoptedParamSeq = 0;
         bool mLivePlaying = false;
         float mLiveBpm = 120.0f;
         std::atomic<uint32_t> mParamWriteIndex{ 0 };
         std::atomic<uint32_t> mParamReadIndex{ 0 };
         int mRecentParamNext = 0;
         int mRecentParamCount = 0;
         std::atomic<uint64_t> mPrepareCount{ 0 };
         std::atomic<uint64_t> mAdoptCount{ 0 };
         std::atomic<uint64_t> mParamChangesApplied{ 0 };
         std::atomic<uint64_t> mParamChangesDropped{ 0 };
         std::atomic<uint64_t> mParamChangesStale{ 0 };
         std::atomic<uint64_t> mSkippedNodes{ 0 };

         std::unique_ptr<ProcessScratch> mScratch;
         std::atomic<uint32_t> mNoteWriteIndex{ 0 };
         std::atomic<uint32_t> mNoteReadIndex{ 0 };
         std::atomic<uint64_t> mNoteDropCount{ 0 };
         std::atomic<bool> mMidiOutCapture{ false };
         std::atomic<uint32_t> mMidiOutWriteIndex{ 0 };
         std::atomic<uint32_t> mMidiOutReadIndex{ 0 };
         std::atomic<uint64_t> mMidiOutDropCount{ 0 };

         int mMidiNoteCount = 0;
         int mPendingCount = 0;
         int mBlockNoteCount = 0;
         int mPendingExpressionCount = 0;
         int mBlockExpressionCount = 0;
         int mStoppedGestureCount = 0;
         int mMidiOutGestureCount = 0;
         std::atomic<uint64_t> mExpressionsApplied{ 0 };
         std::atomic<uint64_t> mExpressionsDropped{ 0 };
         std::atomic<uint64_t> mTimedNotes{ 0 };
         std::atomic<uint64_t> mLateNotes{ 0 };
         std::atomic<uint64_t> mSplitBlocks{ 0 };
         /** False until the first playing block (and again after a stopped one): absorb, then emit. */
         bool mTransportWasPlaying = false;
         /** Keys whose final stopped-transport state is still to be emitted. */
         int mStoppedTouchedCount = 0;
         /** Frames since the last kControlPeriodFrames boundary (counted from Play). */
         int mControlPhase = 0;

         double mAudioTimeSeconds = 0.0;
         double mBeatPosition = 0.0;
         std::atomic<double> mPublishedBeat{ 0.0 };
         std::atomic<float> mPublishedBpm{ 120.0f };
         std::atomic<bool> mPublishedPlaying{ false };
         std::atomic<float> mOutputPeak[2]{ { 0.0f }, { 0.0f } };
      };

      /**
       * Turns a live snapshot into one a fresh offline engine renders from beat 0: tracked, so
       * recalls and morphs run as they do live, playing, and with loopers that were about to record set to leave
       * their loop alone. Returns false, with `error` set, when the graph cannot be rendered.
       */
      [[nodiscard]] bool prepareSnapshotForOffline(AudioGraphSnapshot& graph, std::string& error);

   } // namespace wasm
} // namespace bespoke
