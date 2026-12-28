/**
 * BespokeSynth WASM - Canvas UI of each module type
 *
 * The adapters are DSP only (params, ports, runtime state, processAudio / processNotes). This
 * file, compiled into the UI module alone, says which canvas class shows each type: a custom
 * module class, or a SliderPanelModule whose rows (labels, formats, choices) are listed here.
 * A type missing from kUiFactories gets the panel generated from its ParamDescriptors.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/BundledKit.h"
#include "BespokeWasm/LooperArena.h"
#include "BespokeWasm/ModuleFactory.h"
#include "BespokeWasm/SamplePanelModule.h"
#include "BespokeWasm/SliderPanelModule.h"
#include "BespokeWasm/modules/AdapterPanels.h"
#include "BespokeWasm/modules/DrumSynthModule.h"
#include "BespokeWasm/modules/VisualizerPanels.h"
#include "BespokeWasm/modules/NoteClipModule.h"
#include "BespokeWasm/modules/NoteSequencerModule.h"
#include "BespokeWasm/modules/SequencerPanels.h"
#include "BespokeWasm/modules/SnapshotsModule.h"
#include "BespokeWasm/modules/WasmModules.h"

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         const std::vector<SliderSpec>& arpSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs =
            slidersFromParams(adapter.paramTable(),
                              {
                              { "rate", "Rate", SliderFormat::Choice, { "1/4", "1/8", "1/16", "1/32" } },
                              { "mode", "Mode", SliderFormat::Choice, { "Up", "Down", "Up/Down", "Random", "As played" } },
                              { "octaves", "Octaves", SliderFormat::Integer },
                              { "gate", "Gate", SliderFormat::Percent },
                              });
            return specs;
         }

         const std::vector<SliderSpec>& capoSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "capo", "Capo", SliderFormat::Integer },
                                                                           { "retrigger", "Retrigger", SliderFormat::Choice, { "off", "on" } },
                                                                           { "diatonic", "Diatonic", SliderFormat::Choice, { "off", "on" } },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& chorderSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs =
            slidersFromParams(adapter.paramTable(),
                              {
                              { "chord", "Chord", SliderFormat::Choice, { "Major", "Minor", "Sus2", "Sus4", "Dim", "Aug", "Maj7", "Min7", "Dom7", "Power", "Octave", "Custom" } },
                              { "inversion", "Invert", SliderFormat::Integer },
                              { "tone2", "Tone 2", SliderFormat::Integer },
                              { "tone3", "Tone 3", SliderFormat::Integer },
                              { "tone4", "Tone 4", SliderFormat::Integer },
                              { "level", "Level", SliderFormat::Percent },
                              });
            return specs;
         }

         const std::vector<SliderSpec>& chorusSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "rate", "Rate", SliderFormat::Hertz },
                                                                           { "depth", "Depth", SliderFormat::Percent },
                                                                           { "delay", "Delay", SliderFormat::Millis },
                                                                           { "feedback", "Fdbk", SliderFormat::Percent },
                                                                           { "mix", "Mix", SliderFormat::Percent },
                                                                           { "width", "Width", SliderFormat::Percent },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& clockDividerSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "divide", "Divide", SliderFormat::Integer },
                                                                           { "offset", "Offset", SliderFormat::Integer },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& compressorSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "threshold", "Thresh", SliderFormat::Decibels },
                                                                           { "ratio", "Ratio", SliderFormat::Ratio },
                                                                           { "attack", "Attack", SliderFormat::Millis },
                                                                           { "release", "Release", SliderFormat::Millis },
                                                                           { "makeup", "Makeup", SliderFormat::Decibels },
                                                                           { "knee", "Knee", SliderFormat::Decibels },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& distortionSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs =
            slidersFromParams(adapter.paramTable(),
                              {
                              { "type", "Type", SliderFormat::Choice, { "clean", "warm", "dirty", "soft", "asym", "fold", "grungy" } },
                              { "clip", "Clip", SliderFormat::Decimal },
                              { "preamp", "Preamp", SliderFormat::Decimal },
                              { "fuzz", "Fuzz", SliderFormat::Decimal },
                              { "centerInput", "Center input", SliderFormat::Choice, { "off", "on" } },
                              { "level", "Level", SliderFormat::Percent },
                              { "oversample", "Oversample", SliderFormat::Choice, { "off", "2x", "4x" } },
                              });
            return specs;
         }

         const std::vector<SliderSpec>& envelopeSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "attack", "Attack", SliderFormat::Millis, {}, true },
                                                                           { "decay", "Decay", SliderFormat::Millis, {}, true },
                                                                           { "sustain", "Sustain", SliderFormat::Percent },
                                                                           { "release", "Release", SliderFormat::Millis, {}, true },
                                                                           { "low", "Low", SliderFormat::Decimal },
                                                                           { "high", "High", SliderFormat::Decimal },
                                                                           { "useVelocity", "Velocity", SliderFormat::Choice, { "off", "on" } },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& fmSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(
            adapter.paramTable(),
            {
            { "vol", "Volume", SliderFormat::Percent },
            { "harmratio", "Harm ratio", SliderFormat::Choice, { ".125", ".2", ".25", ".333", ".5", "1", "2", "3", "4", "8", "16" } },
            { "tweak", "Tweak", SliderFormat::Decimal },
            { "mod", "Mod index", SliderFormat::Decimal },
            { "harmratio2", "Harm ratio 2", SliderFormat::Choice, { ".125", ".2", ".25", ".333", ".5", "1", "2", "3", "4", "8", "16" } },
            { "tweak2", "Tweak 2", SliderFormat::Decimal },
            { "mod2", "Mod index 2", SliderFormat::Decimal },
            { "attack", "Attack", SliderFormat::Millis, {}, true },
            { "decay", "Decay", SliderFormat::Millis, {}, true },
            { "sustain", "Sustain", SliderFormat::Percent },
            { "release", "Release", SliderFormat::Millis, {}, true },
            { "modAttack", "Mod attack", SliderFormat::Millis, {}, true },
            { "modDecay", "Mod decay", SliderFormat::Millis, {}, true },
            { "modSustain", "Mod sustain", SliderFormat::Percent },
            { "voices", "Voices", SliderFormat::Integer },
            { "oversample", "Oversample", SliderFormat::Choice, { "off", "2x", "4x" } },
            { "pressureTarget", "Pressure to", SliderFormat::Choice, { "Off", "Volume", "Cutoff", "FM index" } },
            { "pressureAmount", "Pressure amt", SliderFormat::Percent },
            { "slideTarget", "Slide to", SliderFormat::Choice, { "Off", "Volume", "Cutoff", "FM index" } },
            { "slideAmount", "Slide amt", SliderFormat::Percent },
            });
            return specs;
         }

         const std::vector<SliderSpec>& karplusSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs =
            slidersFromParams(adapter.paramTable(),
                              {
                              { "vol", "Volume", SliderFormat::Percent },
                              { "invert", "Invert", SliderFormat::Choice, { "off", "on" } },
                              { "filter", "Filter", SliderFormat::Decimal },
                              { "feedback", "Feedback", SliderFormat::Decimal },
                              { "source", "Source", SliderFormat::Choice, { "sin", "noise", "mix", "saw" } },
                              { "xfreq", "Exciter freq", SliderFormat::Hertz, {}, true },
                              { "xatt", "Exciter att", SliderFormat::Millis },
                              { "xdec", "Exciter dec", SliderFormat::Millis },
                              { "vel2vol", "Vel > vol", SliderFormat::Percent },
                              { "pitchtone", "Pitch tone", SliderFormat::Decimal },
                              { "release", "Release", SliderFormat::Millis, {}, true },
                              { "voices", "Voices", SliderFormat::Integer },
                              { "pressureTarget", "Pressure to", SliderFormat::Choice, { "Off", "Volume", "Cutoff" } },
                              { "pressureAmount", "Pressure amt", SliderFormat::Percent },
                              { "slideTarget", "Slide to", SliderFormat::Choice, { "Off", "Volume", "Cutoff" } },
                              { "slideAmount", "Slide amt", SliderFormat::Percent },
                              });
            return specs;
         }

         const std::vector<SliderSpec>& mixerSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "level1", "Ch 1", SliderFormat::Percent },
                                                                           { "level2", "Ch 2", SliderFormat::Percent },
                                                                           { "level3", "Ch 3", SliderFormat::Percent },
                                                                           { "level4", "Ch 4", SliderFormat::Percent },
                                                                           { "pan1", "Pan 1", SliderFormat::Pan },
                                                                           { "pan2", "Pan 2", SliderFormat::Pan },
                                                                           { "pan3", "Pan 3", SliderFormat::Pan },
                                                                           { "pan4", "Pan 4", SliderFormat::Pan },
                                                                           { "master", "Master", SliderFormat::Percent },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& chanceSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "chance", "Chance", SliderFormat::Percent },
                                                                           { "deterministic", "Deterministic", SliderFormat::Choice, { "off", "on" } },
                                                                           { "length", "Length", SliderFormat::Integer },
                                                                           { "seed", "Seed", SliderFormat::Integer },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& noteFilterSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "low", "Low", SliderFormat::Integer },
                                                                           { "high", "High", SliderFormat::Integer },
                                                                           { "mode", "Pass", SliderFormat::Choice, { "Inside", "Outside" } },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& noteRouterSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "outputs", "Outputs", SliderFormat::Integer },
                                                                           { "mode", "Mode", SliderFormat::Choice, { "Round robin", "Pitch split" } },
                                                                           { "split", "Split", SliderFormat::Integer },
                                                                           { "zone", "Zone", SliderFormat::Integer },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& pannerSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "pan", "Pan", SliderFormat::Pan },
                                                                           { "gain", "Gain", SliderFormat::Percent },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& pingPongSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs =
            slidersFromParams(adapter.paramTable(),
                              {
                              { "interval", "Interval", SliderFormat::Choice, { "ms", "1/4", "1/8.", "1/8", "1/8T", "1/16", "1/2", "1/4." } },
                              { "delay", "Time", SliderFormat::Millis },
                              { "feedback", "Feedback", SliderFormat::Percent },
                              { "mix", "Mix", SliderFormat::Percent },
                              { "tone", "Tone", SliderFormat::Hertz, {}, true },
                              { "width", "Width", SliderFormat::Percent },
                              });
            return specs;
         }

         const std::vector<SliderSpec>& benderSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "bend", "Bend", SliderFormat::Decimal },
                                                                           { "range", "Range", SliderFormat::Decimal },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& ramperSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs =
            slidersFromParams(adapter.paramTable(),
                              {
                              { "start", "Start", SliderFormat::Decimal },
                              { "target", "Target", SliderFormat::Decimal },
                              { "length", "Length", SliderFormat::Choice, { "1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars", "8 bars" } },
                              { "mode", "Mode", SliderFormat::Choice, { "one-shot", "loop" } },
                              });
            return specs;
         }

         const std::vector<SliderSpec>& grainSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs =
            slidersFromParams(adapter.paramTable(),
                              {
                              { "volume", "Volume", SliderFormat::Percent },
                              { "mode", "Keys set", SliderFormat::Choice, { "position", "pitch" } },
                              { "pos", "Position", SliderFormat::Percent },
                              { "overlap", "Overlap", SliderFormat::Decimal },
                              { "lenMs", "Grain", SliderFormat::Millis, {}, true },
                              { "posRandom", "Pos rand", SliderFormat::Millis },
                              { "speedRandom", "Speed rand", SliderFormat::Decimal },
                              { "spacingRandom", "Spacing rand", SliderFormat::Percent },
                              { "octaves", "Octaves", SliderFormat::Choice, { "off", "on" } },
                              { "width", "Width", SliderFormat::Percent },
                              { "speed", "Speed", SliderFormat::Decimal },
                              { "root", "Root", SliderFormat::Integer },
                              { "keyboardBasePitch", "Key base", SliderFormat::Integer },
                              { "keyboardNumPitches", "Key range", SliderFormat::Integer },
                              { "attack", "Attack", SliderFormat::Millis, {}, true },
                              { "release", "Release", SliderFormat::Millis, {}, true },
                              { "voices", "Voices", SliderFormat::Integer },
                              { "pressureTarget", "Pressure to", SliderFormat::Choice, { "Off", "Volume", "Cutoff", "Position" } },
                              { "pressureAmount", "Pressure amt", SliderFormat::Percent },
                              { "slideTarget", "Slide to", SliderFormat::Choice, { "Off", "Volume", "Cutoff", "Position" } },
                              { "slideAmount", "Slide amt", SliderFormat::Percent },
                              });
            return specs;
         }

         const std::vector<SliderSpec>& sendSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "amount", "Amount", SliderFormat::Percent },
                                                                           { "crossfade", "Crossfade", SliderFormat::Choice, { "off", "on" } },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& widthSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "width", "Width", SliderFormat::Percent },
                                                                           { "widen", "Haas", SliderFormat::Millis },
                                                                           { "level", "Level", SliderFormat::Percent },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& vocoderSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "input", "Modulator", SliderFormat::Decimal },
                                                                           { "carrier", "Carrier", SliderFormat::Decimal },
                                                                           { "volume", "Volume", SliderFormat::Percent },
                                                                           { "mix", "Mix", SliderFormat::Percent },
                                                                           { "bands", "Bands", SliderFormat::Integer },
                                                                           { "smooth", "Smooth", SliderFormat::Percent },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& waveshaperSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "drive", "Drive", SliderFormat::Decimal },
                                                                           { "mode", "Mode", SliderFormat::Choice, { "Soft", "Tanh", "Fold", "Hard" } },
                                                                           { "mix", "Mix", SliderFormat::Percent },
                                                                           { "level", "Level", SliderFormat::Percent },
                                                                           { "oversample", "Oversample", SliderFormat::Choice, { "off", "2x", "4x" } },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& eqSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "lowFreq", "Low", SliderFormat::Hertz, {}, true },
                                                                           { "lowGain", "Low gain", SliderFormat::Decibels },
                                                                           { "midFreq", "Mid", SliderFormat::Hertz, {}, true },
                                                                           { "midGain", "Mid gain", SliderFormat::Decibels },
                                                                           { "midQ", "Mid Q", SliderFormat::Decimal },
                                                                           { "hiMidFreq", "Hi-mid", SliderFormat::Hertz, {}, true },
                                                                           { "hiMidGain", "Hi-mid gain", SliderFormat::Decibels },
                                                                           { "hiMidQ", "Hi-mid Q", SliderFormat::Decimal },
                                                                           { "highFreq", "High", SliderFormat::Hertz, {}, true },
                                                                           { "highGain", "High gain", SliderFormat::Decibels },
                                                                           { "output", "Output", SliderFormat::Decibels },
                                                                           });
            return specs;
         }

         const std::vector<SliderSpec>& inputSpecs(const WasmModuleAdapter& adapter)
         {
            static const std::vector<SliderSpec> specs = slidersFromParams(adapter.paramTable(),
                                                                           {
                                                                           { "gain", "Gain", SliderFormat::Percent },
                                                                           { "mute", "Mic", SliderFormat::Choice, { "Live", "Muted" } },
                                                                           });
            return specs;
         }

         std::unique_ptr<Module> createAdsrUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<AdsrModule>(id);
         }

         std::unique_ptr<Module> createArpeggiatorUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), arpSpecs(adapter));
         }

         std::unique_ptr<Module> createCapoUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), capoSpecs(adapter), 140.0f);
         }

         std::unique_ptr<Module> createChorderUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), chorderSpecs(adapter));
         }

         std::unique_ptr<Module> createChorusUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), chorusSpecs(adapter));
         }

         std::unique_ptr<Module> createClockDividerUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), clockDividerSpecs(adapter), 140.0f);
         }

         std::unique_ptr<Module> createCommentUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<CommentModule>(id);
         }

         std::unique_ptr<Module> createCompressorUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), compressorSpecs(adapter));
         }

         std::unique_ptr<Module> createDelayUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<DelayModule>(id);
         }

         std::unique_ptr<Module> createDistortionUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), distortionSpecs(adapter), 170.0f);
         }

         std::unique_ptr<Module> createEnvelopeUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), envelopeSpecs(adapter), 160.0f);
         }

         std::unique_ptr<Module> createFilterUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<FilterModule>(id);
         }

         std::unique_ptr<Module> createFmSynthUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), fmSpecs(adapter), 180.0f);
         }

         std::unique_ptr<Module> createGainUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<GainModule>(id);
         }

         std::unique_ptr<Module> createKarplusStrongUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), karplusSpecs(adapter), 180.0f);
         }

         std::unique_ptr<Module> createLfoUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<LFOModule>(id);
         }

         std::unique_ptr<Module> createLooperUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            LooperArenaPool::instance().ensure(id);
            return std::make_unique<LooperModule>(id);
         }

         std::unique_ptr<Module> createMixerUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), mixerSpecs(adapter), 150.0f);
         }

         std::unique_ptr<Module> createNoiseUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<NoiseModule>(id);
         }

         std::unique_ptr<Module> createNoteChanceUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), chanceSpecs(adapter), 150.0f);
         }

         std::unique_ptr<Module> createNoteFilterUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), noteFilterSpecs(adapter), 150.0f);
         }

         std::unique_ptr<Module> createNoteRouterUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), noteRouterSpecs(adapter), 160.0f);
         }

         std::unique_ptr<Module> createNoteSequencerUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<NoteSequencerModule>(id, adapter.paramTable());
         }

         template <typename TPanel>
         std::unique_ptr<Module> createGridUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<TPanel>(id, adapter);
         }

         std::unique_ptr<Module> createOscillatorUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<OscillatorModule>(id);
         }

         std::unique_ptr<Module> createOutputUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<OutputModule>(id);
         }

         std::unique_ptr<Module> createPannerUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), pannerSpecs(adapter), 150.0f);
         }

         std::unique_ptr<Module> createPingPongDelayUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), pingPongSpecs(adapter), 170.0f);
         }

         std::unique_ptr<Module> createPitchBenderUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), benderSpecs(adapter), 140.0f);
         }

         std::unique_ptr<Module> createPulseToNoteUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<PulseToNoteModule>(id);
         }

         std::unique_ptr<Module> createRamperUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), ramperSpecs(adapter), 150.0f);
         }

         std::unique_ptr<Module> createSamplerUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<SamplerModule>(id);
         }

         std::unique_ptr<Module> createScaleUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<ScaleModule>(id);
         }

         std::unique_ptr<Module> createScriptUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<ScriptModule>(id);
         }

         std::unique_ptr<Module> createSeaOfGrainUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SamplePanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), grainSpecs(adapter), 190.0f, "pos",
                                                       bundledTonalSamples()[0].sha256);
         }

         std::unique_ptr<Module> createSendUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), sendSpecs(adapter), 140.0f);
         }

         std::unique_ptr<Module> createStepSequencerUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<StepSequencerModule>(id);
         }

         std::unique_ptr<Module> createStereoWidthUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), widthSpecs(adapter), 150.0f);
         }

         std::unique_ptr<Module> createTransportUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<TransportModule>(id);
         }

         std::unique_ptr<Module> createVocoderUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), vocoderSpecs(adapter), 160.0f);
         }

         std::unique_ptr<Module> createWaveshaperUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(), waveshaperSpecs(adapter));
         }

         std::unique_ptr<Module> createDrumSeqUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<DrumSeqModule>(id);
         }

         std::unique_ptr<Module> createReverbUi(const WasmModuleAdapter& /*adapter*/, int id)
         {
            return std::make_unique<ReverbModule>(id);
         }

         std::unique_ptr<Module> createInputUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<InputModule>(id, inputSpecs(adapter));
         }

         std::unique_ptr<Module> createEqUi(const WasmModuleAdapter& adapter, int id)
         {
            return std::make_unique<EqModule>(id, eqSpecs(adapter), adapter.paramTable());
         }
      }

      std::span<const UiModuleFactoryEntry> builtInUiFactories()
      {
         static constexpr UiModuleFactoryEntry kUiFactories[] = {
            { "arpeggiator", createArpeggiatorUi },
            { "audiometer", createGridUi<AudioMeterModule> },
            { "capo", createCapoUi },
            { "chorddisplayer", createGridUi<ChordDisplayerModule> },
            { "chorder", createChorderUi },
            { "chorus", createChorusUi },
            { "circlesequencer", createGridUi<CircleSequencerModule> },
            { "clockdivider", createClockDividerUi },
            { "comment", createCommentUi },
            { "compressor", createCompressorUi },
            { "delay", createDelayUi },
            { "distortion", createDistortionUi },
            { "drumseq", createDrumSeqUi },
            { "drumsynth", createGridUi<DrumSynthModule> },
            { "envelope", createEnvelopeUi },
            { "eq", createEqUi },
            { "euclideansequencer", createGridUi<EuclideanSequencerModule> },
            { "filter", createFilterUi },
            { "fmsynth", createFmSynthUi },
            { "gain", createGainUi },
            { "input", createInputUi },
            { "karplusstrong", createKarplusStrongUi },
            { "keyboarddisplay", createGridUi<KeyboardDisplayModule> },
            { "lfo", createLfoUi },
            { "lissajous", createGridUi<LissajousModule> },
            { "looper", createLooperUi },
            { "mixer", createMixerUi },
            { "noise", createNoiseUi },
            { "notechance", createNoteChanceUi },
            { "noteclip", createGridUi<NoteClipModule> },
            { "notefilter", createNoteFilterUi },
            { "notelooper", createGridUi<NoteLooperModule> },
            { "noterouter", createNoteRouterUi },
            { "notesequencer", createNoteSequencerUi },
            { "oscillator", createOscillatorUi },
            { "output", createOutputUi },
            { "panner", createPannerUi },
            { "pingpongdelay", createPingPongDelayUi },
            { "pitchbender", createPitchBenderUi },
            { "playsequencer", createGridUi<PlaySequencerModule> },
            { "polyrhythms", createGridUi<PolyrhythmsModule> },
            { "pulsetonote", createPulseToNoteUi },
            { "ramper", createRamperUi },
            { "reverb", createReverbUi },
            { "sampler", createSamplerUi },
            { "scale", createScaleUi },
            { "script", createScriptUi },
            { "seaofgrain", createSeaOfGrainUi },
            { "send", createSendUi },
            { "snapshots", createGridUi<SnapshotsModule> },
            { "spectraldisplay", createGridUi<SpectralDisplayModule> },
            { "stepsequencer", createStepSequencerUi },
            { "stereowidth", createStereoWidthUi },
            { "transport", createTransportUi },
            { "vocoder", createVocoderUi },
            { "waveformviewer", createGridUi<WaveformViewerModule> },
            { "waveshaper", createWaveshaperUi },
            { "adsr", createAdsrUi },
         };
         return kUiFactories;
      }

   } // namespace wasm
} // namespace bespoke
