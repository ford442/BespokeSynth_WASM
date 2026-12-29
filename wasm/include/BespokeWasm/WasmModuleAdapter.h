/**
 * BespokeSynth WASM - Module adapter boundary (ADR: docs/wasm/module-porting.md)
 *
 * An adapter is the DSP side of a module type: its parameter table, ports, POD parameter
 * block, runtime state and processAudio / processNotes. It knows nothing of the canvas: the
 * UI module maps type ids to canvas classes (ModuleFactory), and the AudioWorklet engine
 * links the adapters without any UI code.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AudioGraphTypes.h"
#include "BespokeWasm/ClipCapture.h"
#include "BespokeWasm/DspSimd.h"
#include "BespokeWasm/ModuleTaps.h"
#include "BespokeWasm/NoteExpression.h"
#include "BespokeWasm/PortTypes.h"
#include "BespokeWasm/ResourceLifetime.h"
#include "BespokeWasm/WasmParams.h"
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bespoke
{
   namespace wasm
   {

      using WasmControlMap = std::map<std::string, float>;
      using WasmStringMap = std::map<std::string, std::string>;

      struct WasmControlDescriptor
      {
         std::string name;
         float defaultValue = 0.0f;
      };

      /** Audio width a port accepts; the plan adapts each cable (PlanChannelMix), not the adapter. */
      enum class PortChannels : uint8_t
      {
         Any, // cables arrive as they are (mono or stereo)
         Mono, // stereo cables are summed to (L + R) / 2
         Stereo, // mono cables feed both sides
      };

      struct PortDescriptor
      {
         PortType type = PortType::Audio;
         const char* name = "";
         PortChannels channels = PortChannels::Any;
         /**
          * A Modulation output whose signal runs 0..1 (envelope, ramper) rather than -1..1. A cable
          * from it onto a control is unipolar by default; a bipolar one is mapped to -1..1.
          */
         bool unipolar = false;
      };

      enum class NoteEventKind : uint8_t
      {
         Note = 0, // note on / off
         /** New bend for the sounding note at `pitch` (pitchBend; velocity and isNoteOn unused). */
         PitchBend = 1,
         /** New expression for every note of gesture `noteId` (pitch and velocity unused). */
         Expression = 2,
      };

      struct WasmNoteEvent
      {
         int pitch = 60;
         float velocity = 0.0f;
         bool isNoteOn = false;
         int channel = 0;
         /** Ordinal among the source's Note outputs (multi-output sources like drumseq). */
         int outputPort = 0;
         NoteEventKind kind = NoteEventKind::Note;
         /** Semitones: the bend a note-on starts with, or the new bend of a PitchBend event. */
         float pitchBend = 0.0f;
         /**
          * The beat the event falls on, inside the emitter's beat range. Negative: no beat (the
          * frameOffset it already has, 0 for a new event). The engine sets frameOffset from it.
          */
         double timeBeats = -1.0;
         /**
          * Frame the event starts on, within the range the receiving module processes. The engine
          * runs modules in pieces split at these frames, so a receiver may treat every event as
          * starting at frame 0 of its call.
          */
         int frameOffset = 0;
         /**
          * The gesture this event belongs to (NoteExpression.h), 0 for a note without expression. A
          * processor copies it to the notes it generates, and gives a note-off the id of its note-on.
          */
         int noteId = 0;
         /** What a note-on with an id starts at, or the new values of an Expression event. */
         NoteExpression expression{};
      };

      /** A note on / off at `beat` (the engine places it on its frame). */
      inline WasmNoteEvent noteAtBeat(int pitch, float velocity, bool isNoteOn, double beat)
      {
         WasmNoteEvent event;
         event.pitch = pitch;
         event.velocity = velocity;
         event.isNoteOn = isNoteOn;
         event.timeBeats = beat;
         return event;
      }

      /**
       * Whether a pulse at `beat` belongs to the call for [beatStart, beatEnd). The engine sums block
       * lengths into the beat position, so a pulse on a block boundary (beat 0.25 exactly) can sit a
       * rounding error below beatStart: the tolerance keeps that pulse instead of losing it.
       */
      inline bool pulseInBeatRange(double beat, double beatStart, double beatEnd)
      {
         constexpr double kTolerance = 1.0e-9;
         return beat >= beatStart - kTolerance && beat < beatEnd;
      }

      inline bool isPitchBendEvent(const WasmNoteEvent& event)
      {
         return event.kind == NoteEventKind::PitchBend;
      }

      inline NoteGesture gestureOf(const WasmNoteEvent& event)
      {
         return { event.noteId, event.expression };
      }

      inline bool isExpressionEvent(const WasmNoteEvent& event)
      {
         return event.kind == NoteEventKind::Expression;
      }

      /** A note on or off: the only events isNoteOn and velocity mean anything for. */
      inline bool isNoteEvent(const WasmNoteEvent& event)
      {
         return event.kind == NoteEventKind::Note;
      }

      struct WasmPulseEvent
      {
         double timeBeats = 0.0;
         float strength = 1.0f;
         /** Frame of timeBeats within the range the receiver processes (set by the engine). */
         int frameOffset = 0;
      };

      /**
       * One incoming audio cable, tagged with the destination input port index.
       * Planar channels; a mono source has numChannels == 1 and channels[1] == channels[0].
       */
      struct WasmAudioInput
      {
         const float* channels[2] = { nullptr, nullptr };
         int numChannels = 1;
         int port = 0;
      };

      /** Audio outputs an adapter may declare beyond its first (WasmAudioProcessContext::auxOutputs). */
      constexpr int kMaxAuxAudioOutputs = 3;
      /** Modulation outputs an adapter may declare beyond its first (WasmAudioProcessContext::auxModulation). */
      constexpr int kMaxAuxModulationOutputs = 7;

      struct WasmAudioProcessContext
      {
         float sampleRate = 44100.0f;
         int numSamples = 0;
         /** Channels the adapter writes (1 or 2); always 1 for modulation sources. */
         int numChannels = 1;
         /** Widest audio cable into this module (1 when it has none). */
         int inputChannels = 1;
         double blockStartTimeSeconds = 0.0;
         double beatStart = 0.0;
         double beatEnd = 0.0;
         float bpm = 120.0f;
         const float* modulationBuffer = nullptr;
         const float* inputAudio = nullptr;
         const WasmAudioInput* audioInputs = nullptr;
         int audioInputCount = 0;
         const WasmNoteEvent* notes = nullptr;
         int noteCount = 0;
         const WasmPulseEvent* pulses = nullptr;
         int pulseCount = 0;
         /** MIDI note → Hz from the Scale module (128 entries); null means 12-TET. */
         const float* noteFrequencies = nullptr;
         /**
          * Audio outputs after the first (a send's "Send"), zeroed and numChannels wide:
          * auxOutputs[i * 2 + ch], channel 1 null for a mono block. Null when the adapter has one.
          */
         float* const* auxOutputs = nullptr;
         int auxOutputCount = 0;
         /**
          * Modulation outputs after the first (a macro's knobs 2 to 8), zeroed; the first is the buffer
          * processMono is given. Null when the adapter has one.
          */
         float* const* auxModulation = nullptr;
         int auxModulationCount = 0;
         bool hasNoteCable = false;
         bool hasPulseCable = false;
         bool hasAudioInput = false;
         /**
          * Changes when the module's Note cables do (0 = none). Notes from the old cables get no
          * note-off any more, so a module that holds notes releases them.
          */
         uint32_t noteSourceKey = 0;
         /**
          * Longest release of the voice envelopes (voiceReleaseMs) this source plays through, or 0:
          * a voice sounds that long after the last note-off, and the envelope fades it.
          */
         float downstreamReleaseMs = 0.0f;
         /**
          * Per-sample values of modulated kParamAudioRate controls, by ParamId (null entries, and
          * every entry past paramSignalCount, are unmodulated). Read with paramSignal().
          */
         const float* const* paramSignals = nullptr;
         int paramSignalCount = 0;
      };

      /**
       * The modulated per-sample value of a kParamAudioRate control, or null when no cable modulates
       * it (then the Params block holds its value). Sample 0 equals the Params block value.
       */
      inline const float* paramSignal(const WasmAudioProcessContext& context, ParamId id)
      {
         return context.paramSignals && id < context.paramSignalCount ? context.paramSignals[id] : nullptr;
      }

      /**
       * One block of Note input for a NoteProcessor. `notes` are the merged events of
       * the upstream Note cables (earlier emitters in the same block), or the global
       * MIDI / QWERTY performance notes when the module has no Note cable.
       */
      struct WasmNoteProcessBlock
      {
         double beatStart = 0.0;
         double beatEnd = 0.0;
         float bpm = 120.0f;
         float sampleRate = 44100.0f;
         int numSamples = 0;
         const WasmNoteEvent* notes = nullptr;
         int noteCount = 0;
         bool hasNoteCable = false;
         /** The graph Scale (capo "diatonic"); null outside the engine. */
         const GraphMusicScale* scale = nullptr;
         int moduleId = -1;
         /** Where a module that records notes for the UI puts them; null when nothing collects them. */
         ClipCapture* capture = nullptr;
         /** What is being played right now belongs in this block; false in an offline render. */
         bool liveInput = false;
      };

      inline float wasmControlValue(const WasmControlMap& controls, const char* name, float fallback)
      {
         auto it = controls.find(name);
         return it != controls.end() ? it->second : fallback;
      }

      /**
       * dst[ch] += one cable, matched to `numChannels`: a mono cable feeds both
       * channels, a stereo cable into one channel is summed to mid (L + R) / 2.
       */
      inline void accumulateAudioInput(const WasmAudioInput& input, float* const* dst, int numChannels, int numSamples)
      {
         if (numChannels == 1 && input.numChannels == 2)
         {
            dsp::accumulateScaled(dst[0], input.channels[0], numSamples, 0.5f);
            dsp::accumulateScaled(dst[0], input.channels[1], numSamples, 0.5f);
            return;
         }
         for (int ch = 0; ch < numChannels; ++ch)
            dsp::accumulateScaled(dst[ch], input.channels[ch], numSamples, 1.0f);
      }

      /** dst[ch] += every cable into input `port`. Returns false when that port has no cable. */
      inline bool accumulateAudioInputPort(const WasmAudioProcessContext& context,
                                           int port,
                                           float* const* dst,
                                           int numChannels)
      {
         bool any = false;
         for (int c = 0; c < context.audioInputCount; ++c)
         {
            const WasmAudioInput& input = context.audioInputs[c];
            if (input.port != port || !input.channels[0])
               continue;
            accumulateAudioInput(input, dst, numChannels, context.numSamples);
            any = true;
         }
         return any;
      }

      /** Widest cable into input `port`, or 0 when it has none. */
      inline int audioInputPortChannels(const WasmAudioProcessContext& context, int port)
      {
         int channels = 0;
         for (int c = 0; c < context.audioInputCount; ++c)
         {
            const WasmAudioInput& input = context.audioInputs[c];
            if (input.port == port && input.channels[0] && input.numChannels > channels)
               channels = input.numChannels;
         }
         return channels;
      }

      class WasmModuleAdapter
      {
      public:
         virtual ~WasmModuleAdapter() = default;

         virtual const char* typeId() const = 0;
         virtual const char* displayName() const = 0;
         virtual ModuleCategory category() const = 0;
         virtual bool isSingleton() const { return false; }
         virtual WasmAudioRole audioRole() const { return WasmAudioRole::None; }
         /**
          * true: the engine sums every audio cable into `channels` before processAudio.
          * false: `channels` arrive zeroed and the adapter reads context.audioInputs per port.
          */
         virtual bool sumsAudioInputs() const { return true; }
         /**
          * Frames this module's audio output lags its input (an FFT frame, oversampling filters).
          * The plan adds it up along each path and delays the faster inputs of any module where
          * paths meet, so they arrive together (AudioProcessPlan::audioInputDelays). `params` is
          * the node's params block (null for a module without one); a control it reads must be
          * flagged kParamRepublish so a change recompiles the plan.
          */
         virtual int latencySamples(const void* params) const
         {
            (void)params;
            return 0;
         }
         /**
          * An audio effect that shapes a note's release, as adsr does: its release time in ms. The
          * note-driven sources feeding it keep their voices sounding that long after the last
          * note-off (WasmAudioProcessContext::downstreamReleaseMs). 0: not such a module.
          */
         virtual float voiceReleaseMs(const void* params) const
         {
            (void)params;
            return 0.0f;
         }
         /**
          * Channels this module writes this block (1 or 2). Called on the audio
          * thread with audioInputs/inputChannels filled; numChannels is not set
          * yet. The default follows the widest input, so mono chains stay mono
          * and a stereo source keeps its width through per-channel effects.
          */
         virtual int outputChannelCount(const void* params, const WasmAudioProcessContext& context) const
         {
            (void)params;
            return context.inputChannels;
         }
         /** NoteSource output is snapped to the graph Scale unless this returns false. */
         virtual bool quantizesNotesToScale() const { return true; }
         /**
          * What the engine records for this module's panel to draw (ModuleTaps.h): the Audio
          * output of an audio module, or the notes held by a note module.
          */
         virtual WasmTapKind tapKind() const { return WasmTapKind::None; }
         /**
          * Signal taps (SignalTaps.h): where the module is in its cycle, 0..1, for its panel to show
          * (an LFO's phase, a sequencer's step, an envelope's stage); negative when it has none.
          * `beat` is the transport at the end of the piece just rendered. Read after the module ran;
          * must not allocate or change `runtimeState`.
          */
         virtual float tapPhase(const void* runtimeState, const void* params, double beat) const
         {
            (void)runtimeState;
            (void)params;
            (void)beat;
            return -1.0f;
         }
         /**
          * Data and Audio taps: fill `data` (kTapDataBytes) after processNotes / processAudio.
          * Must not allocate.
          */
         virtual void writeTapData(const void* runtimeState, const void* params, uint8_t* data) const
         {
            (void)runtimeState;
            (void)params;
            (void)data;
         }
         /**
          * Note outputs: true when the first one carries every event and each later output N
          * only the events with outputPort N (rather than the first being outputPort 0).
          */
         virtual bool firstNoteOutputCarriesAll() const { return false; }
         /**
          * The transport stops: a module that records into `capture` hands over what it still holds.
          * Called before stopRuntimeState, on the audio thread.
          */
         virtual void endCapture(void* runtimeState, int moduleId, ClipCapture& capture) const
         {
            (void)runtimeState;
            (void)moduleId;
            (void)capture;
         }
         /**
          * The transport stopped: forget what is sounding and start sequences over. A module
          * that records into its state keeps the recording. True when a note module still knows
          * the notes it has sounding and ends them itself; false when it forgot them, and the
          * engine sends their note-offs as the transport starts again.
          */
         virtual bool stopRuntimeState(void* runtimeState) const
         {
            destroyRuntimeState(runtimeState);
            initRuntimeState(runtimeState);
            return false;
         }

         /**
          * Every control, in serialization order; ParamId is the index (WasmParams.h). Descriptors
          * with an offset are the audio parameters: fillParams writes them, and a ParamChange
          * addresses them without a snapshot rebuild. Return a static constexpr table.
          */
         virtual ParamTable paramTable() const = 0;
         /** Names and defaults from paramTable() (UI thread; allocates). */
         std::vector<WasmControlDescriptor> controlDescriptors() const;
         /** Static tables: the plan and canvas read these per cable without allocating. */
         virtual std::span<const PortDescriptor> inputPorts() const { return {}; }
         virtual std::span<const PortDescriptor> outputPorts() const { return {}; }

         virtual size_t paramsSize() const { return 0; }
         /** Default-construct a Params block (AdapterStorage does this). */
         virtual void initParams(void* params) const { (void)params; }
         /**
          * UI thread, after the table's values are written: resolve resources a Params block points
          * at (a sample by hash, a looper arena or script queue by module id). May allocate.
          */
         virtual void bindParams(int moduleId, const WasmStringMap& extras, void* params) const
         {
            (void)moduleId;
            (void)extras;
            (void)params;
         }
         /**
          * Recompute fields derived from several controls after any of them changed (a sampler's
          * end kept after its start). Also runs on the audio thread after a ParamChange: must not
          * allocate or touch pointer fields.
          */
         virtual void finalizeParams(void* params) const { (void)params; }

         /**
          * Builds the Params block at `dst` (paramsSize() bytes): defaults, then every audio
          * descriptor from `controls` (its default when absent), bindParams, finalizeParams.
          */
         void fillParams(int moduleId, const WasmControlMap& controls, const WasmStringMap& extras, void* dst) const;
         void fillParams(const WasmControlMap& controls, void* dst) const { fillParams(-1, controls, {}, dst); }

         /**
          * `params` were filled by another WASM instance (the UI module) and copied into
          * this one's heap: replace any pointer they carry with this instance's own
          * object (a sample by id, a looper arena by module id). Runs when a snapshot is
          * applied in the AudioWorklet engine, never inside processAudio; may allocate.
          */
         virtual void rebindParams(int moduleId, void* params) const
         {
            (void)moduleId;
            (void)params;
         }

         /**
          * Where `params` keeps the clip this module plays, or null for a module that plays none.
          * Set from AudioGraphSnapshot::noteClips (bindNoteClips); an adapter with a slot clears it
          * in rebindParams.
          */
         virtual const NoteClip** clipSlot(void* params) const
         {
            (void)params;
            return nullptr;
         }

         /**
          * Adds the store memory `params` point at (sample ids, looper arenas by module id).
          * Publishing pins exactly what the snapshot names; see ResourceLifetime.h.
          */
         virtual void collectResources(int moduleId, const void* params, WasmResourceRefs& refs) const
         {
            (void)moduleId;
            (void)params;
            (void)refs;
         }

         virtual size_t runtimeStateSize() const { return 0; }
         virtual void initRuntimeState(void* runtimeState) const { (void)runtimeState; }
         virtual void destroyRuntimeState(void* runtimeState) const { (void)runtimeState; }

         /**
          * `channels` holds context.numChannels planar buffers of
          * context.numSamples each (channels[1] is null for a mono block).
          */
         virtual void processAudio(void* runtimeState,
                                   const void* params,
                                   float* const* channels,
                                   const WasmAudioProcessContext& context) const
         {
            (void)runtimeState;
            (void)params;
            (void)channels;
            (void)context;
         }

         /** One-channel processAudio (modulation sources, unit tests). */
         void processMono(void* runtimeState,
                          const void* params,
                          float* buffer,
                          const WasmAudioProcessContext& context) const
         {
            WasmAudioProcessContext mono = context;
            mono.numChannels = 1;
            float* channels[2] = { buffer, nullptr };
            processAudio(runtimeState, params, channels, mono);
         }

         /** `pulses` is non-null when a Pulse cable is connected, even with no pulses in the range. */
         virtual void emitNotesForBeatRange(void* runtimeState,
                                            const void* params,
                                            double beatStart,
                                            double beatEnd,
                                            WasmNoteEvent* outNotes,
                                            int maxNotes,
                                            int& outCount,
                                            const WasmPulseEvent* pulses = nullptr,
                                            int pulseCount = 0) const
         {
            (void)runtimeState;
            (void)params;
            (void)beatStart;
            (void)beatEnd;
            (void)outNotes;
            (void)maxNotes;
            (void)pulses;
            (void)pulseCount;
            outCount = 0;
         }

         /**
          * NoteProcessor only: turn `block.notes` into output notes for this block.
          * Runs upstream-first, so a processor sees what the emitters cabled into it
          * produced this block. Must not allocate. Output order is delivery order.
          */
         virtual void processNotes(void* runtimeState,
                                   const void* params,
                                   const WasmNoteProcessBlock& block,
                                   WasmNoteEvent* outNotes,
                                   int maxNotes,
                                   int& outCount) const
         {
            (void)runtimeState;
            (void)params;
            (void)block;
            (void)outNotes;
            (void)maxNotes;
            outCount = 0;
         }

         virtual void emitPulsesForBeatRange(void* runtimeState,
                                             const void* params,
                                             double beatStart,
                                             double beatEnd,
                                             WasmPulseEvent* outPulses,
                                             int maxPulses,
                                             int& outCount,
                                             const WasmPulseEvent* inputPulses = nullptr,
                                             int inputPulseCount = 0) const
         {
            (void)runtimeState;
            (void)params;
            (void)beatStart;
            (void)beatEnd;
            (void)outPulses;
            (void)maxPulses;
            (void)inputPulses;
            (void)inputPulseCount;
            outCount = 0;
         }
      };

      class WasmModuleAdapterRegistry
      {
      public:
         static WasmModuleAdapterRegistry& instance();

         void registerAdapter(std::unique_ptr<WasmModuleAdapter> adapter);
         // Lookups take a string_view: bridge callers pass C strings without building a std::string.
         [[nodiscard]] const WasmModuleAdapter* find(std::string_view type) const;
         [[nodiscard]] const WasmModuleAdapter* adapterAt(int typeIndex) const;
         [[nodiscard]] int typeIndexFor(std::string_view type) const;
         const std::vector<ModuleTypeInfo>& registeredTypes() const { return mTypes; }
         std::vector<ModuleTypeInfo> typesByCategory(ModuleCategory category) const;
         std::vector<std::string> serializableControlNames(std::string_view type) const;

      private:
         WasmModuleAdapterRegistry() = default;

         std::vector<std::unique_ptr<WasmModuleAdapter>> mAdapters;
         std::vector<ModuleTypeInfo> mTypes;
         /** Keys view the adapters' static typeId() literals. */
         std::unordered_map<std::string_view, int> mIndexByType;
      };

      class WasmModuleAdapterRegistrar
      {
      public:
         using Factory = std::unique_ptr<WasmModuleAdapter> (*)();

         explicit WasmModuleAdapterRegistrar(Factory factory)
         {
            if (factory)
               WasmModuleAdapterRegistry::instance().registerAdapter(factory());
         }
      };

      bool appendAudioGraphNode(AudioGraphSnapshot& snapshot,
                                int moduleId,
                                const std::string& type,
                                bool enabled,
                                const WasmControlMap& controls,
                                const WasmStringMap& extras = {});

      /** Points every node that plays a clip at its entry of `graph.noteClips`, or at nothing. */
      void bindNoteClips(AudioGraphSnapshot& graph);
      /**
       * Swaps the clip `moduleId` plays, in the list and in its params. False when the graph has no
       * such module or it plays no clips.
       */
      bool replaceNoteClip(AudioGraphSnapshot& graph, int moduleId, std::shared_ptr<const NoteClip> clip);

#define BESPOKE_REGISTER_MODULE(AdapterClass)                                          \
   static bespoke::wasm::WasmModuleAdapterRegistrar g_bespoke_register_##AdapterClass( \
   []() -> std::unique_ptr<bespoke::wasm::WasmModuleAdapter>                           \
   {                                                                                   \
      return std::make_unique<AdapterClass>();                                         \
   })

   } // namespace wasm
} // namespace bespoke
