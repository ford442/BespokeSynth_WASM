/**
 * BespokeSynth WASM - Audio graph snapshot types
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/NoteClip.h"
#include "BespokeWasm/PortTypes.h"
#include "BespokeWasm/TuningTable.h"
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace bespoke
{
   namespace wasm
   {

      constexpr uint32_t kAudioGraphParamAlign = 8;

      inline uint32_t alignAudioGraphOffset(uint32_t offset, uint32_t alignment = kAudioGraphParamAlign)
      {
         return (offset + (alignment - 1u)) & ~(alignment - 1u);
      }

      struct AudioGraphNode
      {
         int id = -1;
         int typeIndex = -1;
         bool enabled = true;
         uint32_t paramOffset = 0;
         uint32_t paramSize = 0;
      };

      struct AudioGraphConnection
      {
         int sourceModuleId = -1;
         int sourcePortIndex = 0;
         int destModuleId = -1;
         /** An input port, or a control: paramPort(id) (WasmParams.h), with destPortType Modulation. */
         int destPortIndex = 0;
         PortType sourcePortType = PortType::Audio;
         PortType destPortType = PortType::Audio;
         /** A cable onto a control: depth (fraction of its range, -1..1) and ModRouteFlags. */
         float modDepth = 0.0f;
         uint8_t modFlags = 0;
      };

      /** A run of entries in one of AudioProcessPlan's flat input lists. */
      struct PlanRange
      {
         uint32_t begin = 0;
         uint32_t count = 0;

         bool empty() const { return count == 0; }
      };

      /** How the engine adapts a cable's width to the destination port (PortChannels). */
      enum class PlanChannelMix : uint8_t
      {
         AsIs = 0,
         ToMono = 1, // stereo cable into a mono port: (L + R) / 2
         ToStereo = 2, // mono cable into a stereo port: L on both sides
      };

      enum class PlanStepKind : uint8_t
      {
         Audio = 0, // writes audio buffer slots (sources, processors, the Output)
         Modulation = 1, // writes one mono modulation slot (LFO, envelope, ramper)
      };

      /** A control signal: a modulation slot, or an audio buffer slot read as mono ((L + R) / 2). */
      struct PlanSignal
      {
         int32_t slot = -1; // -1: no signal (the source does not run)
         uint8_t audio = 0;
         uint8_t pad[3] = {};

         bool valid() const { return slot >= 0; }
      };

      enum PlanRouteFlags : uint8_t
      {
         kPlanRouteBipolar = 1 << 0, // the cable's polarity (kModRouteBipolar)
         kPlanRouteSourceUnipolar = 1 << 1, // the source runs 0..1 (PortDescriptor::unipolar)
         kPlanRouteAudioRate = 1 << 2, // the control is kParamAudioRate and its module is a step
         /** The destination runs before its source each piece (an event emitter): reads the held value. */
         kPlanRouteHeld = 1 << 3,
      };

      /** A modulation cable onto a control (AudioGraphConnection with a param port). */
      struct PlanParamRoute
      {
         PlanSignal source;
         int32_t destNodeIndex = -1;
         uint16_t paramId = 0;
         uint8_t flags = 0;
         uint8_t curve = 0; // ModCurve
         float depth = 0.0f; // the snapshot's depth; ParamChange kModDepthParamBase + ordinal updates it live
      };

      /** Most frames the plan delays one audio input to line it up with a slower path. */
      constexpr int kMaxLatencyCompensationFrames = 8192;

      /**
       * The engine's control period. Every block is cut into pieces that end on this grid, counted
       * from Play, so block-rate controls (an LFO's rate, a modulated knob without kParamAudioRate)
       * change at the same frames whatever the host's block size: live and offline renders match.
       */
      constexpr int kControlPeriodFrames = 128;

      /** Frames a feedback cable delays its signal: one control period (a 128-frame render quantum). */
      constexpr int kFeedbackDelayFrames = kControlPeriodFrames;

      /**
       * A cable that closes a loop: its destination already feeds its source (directly or through
       * other modules), or it runs from a module to itself. Cables are taken in connection order, so
       * the cable that closed the loop is the one delayed. The destination reads the source's output
       * kFeedbackDelayFrames late from `delayed`, a slot of its own that the engine fills from a ring
       * at the start of every piece; the ring is written right after the source step runs.
       */
      struct PlanFeedbackLine
      {
         int32_t sourceModuleId = -1;
         int32_t sourcePortIndex = 0;
         int32_t destModuleId = -1;
         int32_t destPortIndex = 0; // an input port, or paramPort(id) for a control
         PlanSignal source; // the source step's output: an audio buffer slot or a modulation slot
         PlanSignal delayed; // the dedicated slot the destination reads (same kind as `source`)
      };

      /**
       * One module in topological order: audio steps and modulation sources share one order, so a
       * modulator runs before anything it modulates (another modulator's control included). Input
       * lists are ranges into the plan's flat vectors (sized when the plan compiles), so a module
       * takes any number of cables.
       */
      struct PlanStep
      {
         int nodeIndex = -1;
         int moduleId = -1;
         int typeIndex = -1;
         WasmAudioRole audioRole = WasmAudioRole::None;
         PlanStepKind kind = PlanStepKind::Audio;
         /** Audio: the buffer slot of the first Audio output. Modulation: the first output's modulation slot. */
         int outBufferSlot = -1;
         /** Modulation outputs, in consecutive modulation slots from outBufferSlot (0 for an audio step). */
         int modulationOutputs = 0;
         PlanRange auxOutputs; // auxOutputSlots: the 2nd, 3rd... Audio outputs (send)
         PlanRange audioInputs; // audioInputSlots / audioInputPorts / audioInputMix
         PlanRange modulationSources; // modulationInputs: cables into Modulation ports, summed
         PlanRange noteSources; // noteScratchSlots / notePortFilters
         PlanRange pulseSources; // pulseScratchSlots
         /** heldRouteIndices: routes from this step into event emitters, sampled once it has run. */
         PlanRange heldRoutes;
         /** feedbackLineIndices: feedback cables from this step, written to their rings once it has run. */
         PlanRange feedbackWrites;
         /** releaseEnvelopeNodes: the voice envelopes this note-driven source plays through. */
         PlanRange releaseEnvelopes;
         /** Identifies the note cables into this step (0 = none): WasmAudioProcessContext::noteSourceKey. */
         uint32_t noteSourceKey = 0;
         /** Frames the step's audio output lags the graph's sources (its slowest input plus its own latency). */
         int32_t latency = 0;
         bool hasNoteCable = false;
         bool hasPulseCable = false;
      };

      struct EventSourcePlan
      {
         int nodeIndex = -1;
         PlanRange pulseSources; // upstream pulse emitters (earlier slots)
         bool hasPulseCable = false;
         // Note processors: upstream emitters, always earlier slots of the same plan.
         PlanRange noteSources;
         bool hasNoteCable = false;
         bool isProcessor = false;
         /**
          * Notes go to the selected MIDI output. False for an emitter whose every Note cable
          * ends in a processor: the processor's output is what the patch plays.
          */
         bool reportsToMidiOut = true;
         /**
          * A `snapshots` module hears this emitter, directly or through others. It runs before the
          * rest, so a recall it triggers changes the other emitters from that very frame.
          */
         bool feedsScenes = false;
         /** Processors: names the note cables that play, like PlanStep::noteSourceKey. */
         uint32_t noteSourceKey = 0;
      };

      /** The Note and Pulse cables into one `snapshots` module (parallel to AudioGraphSnapshot::sceneBanks). */
      struct SceneSourcePlan
      {
         PlanRange noteSources; // noteScratchSlots / notePortFilters
         PlanRange pulseSources; // pulseScratchSlots
         bool hasNoteCable = false;
         bool hasPulseCable = false;
         uint8_t pad[2] = {};
      };

      struct AudioProcessPlan
      {
         bool valid = false;
         /** The steps could not be ordered. Loops become feedbackLines, so this only marks a broken plan. */
         bool hasCycle = false;
         int outputNodeIndex = -1;
         int outputBufferSlot = -1;
         int bufferSlotCount = 0;
         int modulationSlotCount = 0;
         std::vector<PlanStep> steps;
         // Note emitters (sources and processors), upstream-first so a processor runs after its feeders.
         std::vector<int> noteSourceNodeIndices;
         std::vector<EventSourcePlan> noteSourcePlans; // parallel to noteSourceNodeIndices
         /** A note processor with no Note cable listens to the performance (QWERTY / MIDI in). */
         bool performanceNotesProcessed = false;
         std::vector<int> pulseSourceNodeIndices; // upstream-first (pulse processors after their sources)
         std::vector<EventSourcePlan> pulseSourcePlans; // parallel to pulseSourceNodeIndices
         std::vector<int> nodeIndexByModuleId;

         // Flat input lists that PlanStep / EventSourcePlan ranges index.
         std::vector<int> audioInputSlots; // source audio buffer slot
         std::vector<int> audioInputPorts; // destination input port, parallel
         std::vector<PlanChannelMix> audioInputMix; // parallel
         std::vector<PlanSignal> modulationInputs;
         std::vector<int> noteScratchSlots; // note emitter scratch slot
         std::vector<int> notePortFilters; // parallel; -1 = any, else WasmNoteEvent::outputPort
         std::vector<int> pulseScratchSlots;
         std::vector<int> auxOutputSlots; // audio buffer slot per extra Audio output, in port order
         /**
          * Parallel to audioInputSlots: frames the engine delays that input so it lines up with the
          * step's slowest input (latency compensation). 0 for feedback inputs and aligned ones.
          */
         std::vector<int> audioInputDelays;
         int compensationFrames = 0; // sum of audioInputDelays (sizes the engine's delay rings)
         int outputLatency = 0; // the Output step's latency: what the graph adds before the host
         /** Largest audio fan-in of any step (sizes the engine's per-step input scratch). */
         int maxAudioFanIn = 0;

         /** Every modulation cable onto a control, grouped by destination node, in connection order. */
         std::vector<PlanParamRoute> paramRoutes;
         /** By node index: that node's run of paramRoutes (the ordinal of a depth change is within it). */
         std::vector<PlanRange> paramRoutesByNode;
         std::vector<int> heldRouteIndices; // PlanStep::heldRoutes
         /** Cables that close a loop, in connection order (each has a kFeedbackDelayFrames ring). */
         std::vector<PlanFeedbackLine> feedbackLines;
         std::vector<int> feedbackLineIndices; // PlanStep::feedbackWrites
         /**
          * PlanStep::releaseEnvelopes: node indices of the modules downstream that shape a note's
          * release (WasmModuleAdapter::voiceReleaseMs). A voice keeps sounding for the longest one.
          */
         std::vector<int> releaseEnvelopeNodes;
         /** Largest param table of a modulated node, and most kParamAudioRate controls modulated on one. */
         int maxModulatedParams = 0;
         int maxAudioRateParams = 0;
         std::vector<SceneSourcePlan> sceneSources; // parallel to AudioGraphSnapshot::sceneBanks

         std::span<const int> slice(const std::vector<int>& list, PlanRange range) const
         {
            if (range.begin > list.size() || range.count > list.size() - range.begin)
               return {};
            return { list.data() + range.begin, range.count };
         }
         std::span<const int> audioInputSlotsOf(const PlanStep& step) const { return slice(audioInputSlots, step.audioInputs); }
         std::span<const int> audioInputPortsOf(const PlanStep& step) const { return slice(audioInputPorts, step.audioInputs); }
         template <typename T>
         std::span<const T> sliceOf(const std::vector<T>& list, PlanRange range) const
         {
            if (range.begin > list.size() || range.count > list.size() - range.begin)
               return {};
            return { list.data() + range.begin, range.count };
         }
         std::span<const PlanSignal> modulationInputsOf(const PlanStep& step) const
         {
            return sliceOf(modulationInputs, step.modulationSources);
         }
         PlanRange paramRoutesOfNode(int nodeIndex) const
         {
            if (nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= paramRoutesByNode.size())
               return {};
            const PlanRange range = paramRoutesByNode[static_cast<size_t>(nodeIndex)];
            return range.begin <= paramRoutes.size() && range.count <= paramRoutes.size() - range.begin ? range
                                                                                                        : PlanRange{};
         }
         std::span<const int> heldRoutesOf(const PlanStep& step) const { return slice(heldRouteIndices, step.heldRoutes); }
         std::span<const int> releaseEnvelopesOf(const PlanStep& step) const { return slice(releaseEnvelopeNodes, step.releaseEnvelopes); }
         std::span<const int> noteScratchSlotsOf(PlanRange range) const { return slice(noteScratchSlots, range); }
         std::span<const int> notePortFiltersOf(PlanRange range) const { return slice(notePortFilters, range); }
         std::span<const int> pulseScratchSlotsOf(PlanRange range) const { return slice(pulseScratchSlots, range); }
         std::span<const int> auxOutputSlotsOf(const PlanStep& step) const { return slice(auxOutputSlots, step.auxOutputs); }
      };

      struct GraphMusicScale
      {
         // Not an aggregate (the table needs filling); keeps `{ root, mode }` initialization.
         GraphMusicScale(int rootNote = 0, int scaleMode = 6)
         : root(rootNote)
         , mode(scaleMode)
         {
            fillEqualTemperament(noteFrequency);
         }

         int root = 0;
         int mode = 6; // chromatic (identity) unless Scale UI publishes another mode
         /** true when a .scl/.kbm replaced 12-TET; mode quantization is then bypassed. */
         bool customTuning = false;
         /** MIDI note → Hz, parsed on the UI thread (12-TET unless customTuning). */
         NoteFrequencyTable noteFrequency{};
      };

      /** The slots of one enabled `snapshots` module. */
      struct SceneBank
      {
         int32_t moduleId = -1;
         int32_t nodeIndex = -1;
         PlanRange targets; // sceneTargets
         /** First of targets.count * kMaxSceneSlots entries of sceneValues: a row of slots per target. */
         uint32_t valueBegin = 0;
         uint32_t filledSlots = 0; // bit per slot
      };

      /** A control a bank's slots hold a value for. Each bank's are sorted by module, then control. */
      struct SceneTarget
      {
         int32_t moduleId = -1;
         uint16_t paramId = 0;
         uint16_t pad = 0;
      };

      inline bool sceneTargetBefore(const SceneTarget& a, const SceneTarget& b)
      {
         return a.moduleId != b.moduleId ? a.moduleId < b.moduleId : a.paramId < b.paramId;
      }

      /** The clip `moduleId` plays. Its params point at it too (WasmModuleAdapter::clipSlot). */
      struct GraphNoteClip
      {
         int32_t moduleId = -1;
         std::shared_ptr<const NoteClip> clip;
      };

      struct AudioGraphSnapshot
      {
         /**
          * Topology publish counter (ModuleCanvas). The engine re-reads the param arena only when it
          * changes; 0 marks an untracked snapshot (tests), read afresh every block: no param change,
          * recall or morph applies to it.
          */
         uint64_t generation = 0;
         /**
          * Generation of the publish that built the nodes and the plan. A snapshot that only replaces
          * note clips has a new generation and this one's topology: the engine then swaps the clips
          * and keeps everything else it has.
          */
         uint64_t topology = 0;
         /** Last ParamChange::seq reflected in paramArena; later queued changes still apply. */
         uint32_t paramSeq = 0;
         bool transportPlaying = false;
         float transportBPM = 120.0f;
         GraphMusicScale musicScale;
         std::vector<AudioGraphNode> nodes;
         std::vector<AudioGraphConnection> connections;
         std::vector<uint8_t> paramArena;
         std::vector<SceneBank> sceneBanks;
         std::vector<SceneTarget> sceneTargets;
         std::vector<float> sceneValues; // NaN: the slot does not hold that control
         std::vector<GraphNoteClip> noteClips; // keeps the clips the params point at alive
         AudioProcessPlan processPlan;

         const void* paramsFor(const AudioGraphNode& node) const
         {
            if (node.paramSize == 0)
               return nullptr;
            if (static_cast<size_t>(node.paramOffset) + node.paramSize > paramArena.size())
               return nullptr;
            return paramArena.data() + node.paramOffset;
         }

         void* paramsFor(const AudioGraphNode& node)
         {
            return const_cast<void*>(static_cast<const AudioGraphSnapshot*>(this)->paramsFor(node));
         }
      };

   } // namespace wasm
} // namespace bespoke
