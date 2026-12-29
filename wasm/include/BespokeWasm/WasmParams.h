/**
 * BespokeSynth WASM - Adapter parameter tables (ADR: docs/wasm/module-porting.md)
 *
 * Every adapter declares its controls once, as a constexpr ParamDescriptor table. The
 * table is the serialized control list (patch JSON, MIDI learn, scripts address controls
 * by name) and the audio parameter layout: a descriptor with an offset says where and how
 * the value lands in the adapter's POD Params block. ParamId is the index into the table,
 * so a control change reaches the engine as { moduleId, paramId, value } without a
 * snapshot rebuild (ParamChange, AudioGraphEngine::queueParamChange).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace bespoke
{
   namespace wasm
   {

      using ParamId = uint16_t;

      /** How a control's float value is stored in the Params block. */
      enum class ParamKind : uint8_t
      {
         Float, // float as is
         Int, // int, truncated toward zero
         IntRound, // int, rounded to nearest
         Bool, // bool, value >= 0.5
         Choice1, // bool, rounded value == 1 (two-way choice controls)
         Mask16, // int, truncated and masked to 16 bits (step patterns)
      };

      enum ParamFlags : uint8_t
      {
         kParamNoFlags = 0,
         /** Clamp to [minValue, maxValue] before conversion. */
         kParamClamp = 1 << 0,
         /**
          * A modulation cable on this control reaches the adapter per sample: the engine fills
          * paramSignal(context, id) with the modulated value. Without the flag a modulated control
          * changes once per block (the Params block the adapter reads), which every control gets.
          */
         kParamAudioRate = 1 << 1,
         /**
          * The plan depends on this control (an adapter's latency, WasmModuleAdapter::latencySamples):
          * a change republishes the graph instead of taking the control fast path, and no
          * modulation cable lands on it.
          */
         kParamRepublish = 1 << 2,
         /**
          * A momentary command (a looper's Record, an overwrite switch), not a setting: snapshots
          * neither capture nor recall it.
          */
         kParamCommand = 1 << 3,
         /**
          * State of this session only (a clip's Record): not saved with a patch, not copied with a
          * module, no undo step, and off in whatever is loaded.
          */
         kParamTransient = 1 << 4,
      };

      /**
       * How the generated panel shows a control (SliderPanelModule rows; see slidersFromParams).
       * Auto picks Choice for a control with choices, Integer for integer kinds, Percent for a 0..1
       * float and Decimal otherwise. Hidden keeps it out of the panel (still saved, learnable).
       */
      enum class ParamDisplay : uint8_t
      {
         Auto,
         Percent,
         Decimal,
         Integer,
         Decibels,
         Hertz,
         Millis,
         Ratio,
         Choice,
         Pan,
         Hidden,
      };

      /**
       * Which widget the generated panel draws a control as (SliderPanelModule). Auto picks a
       * Toggle for a Bool, a Selector for a control with choices and a Slider otherwise.
       */
      enum class ParamWidget : uint8_t
      {
         Auto,
         /** A full-width bar: the value is where the pointer is. */
         Slider,
         /** A knob with its label and value under it; consecutive knobs fill a grid. Drag up and down. */
         Knob,
         /** A switch: a click flips it. */
         Toggle,
         /** A row cut into one segment per whole value (a choice): the value is where the pointer is. */
         Selector,
         /** A pad over this control (across) and the next one in the table (up); the next gets no widget of its own. */
         XY,
      };

      /** Offset of a serialized control the audio side never reads (transport bpm, scale root). */
      constexpr uint32_t kUiOnlyParam = 0xFFFFFFFFu;

      struct ParamDescriptor
      {
         ParamId id = 0;
         const char* name = "";
         float minValue = 0.0f;
         float maxValue = 1.0f;
         float defaultValue = 0.0f;
         ParamKind kind = ParamKind::Float;
         uint32_t offset = kUiOnlyParam;
         /** One-pole glide for queued changes (0 = jump). Float params only. */
         float smoothingMs = 0.0f;
         uint8_t flags = kParamNoFlags;

         // --- Presentation: what the generated panel, tooltips and MIDI learn show ----------------
         /** Row label ("" = the name). */
         const char* label = "";
         ParamDisplay display = ParamDisplay::Auto;
         /** Labels of a choice control's values minValue, minValue + 1, ... */
         std::span<const char* const> choices = {};
         /** Equal drag distance per octave / decade (frequencies). Requires minValue > 0. */
         bool logarithmic = false;
         ParamWidget widget = ParamWidget::Auto;

         constexpr bool isAudio() const { return offset != kUiOnlyParam; }
         /** Takes modulation cables: an audio control the plan does not depend on. */
         constexpr bool isModulatable() const { return isAudio() && (flags & kParamRepublish) == 0; }
         /**
          * Snapshots can capture and recall it: an audio control that is neither part of the plan
          * (kParamRepublish cannot change without a republish) nor a command.
          */
         constexpr bool isSceneParam() const
         {
            return isAudio() && (flags & (kParamRepublish | kParamCommand)) == 0;
         }
         /** A morph glides it; everything else (choices, integers, switches, step masks) switches. */
         constexpr bool isContinuous() const
         {
            return kind == ParamKind::Float && choices.empty() && display != ParamDisplay::Integer &&
                   display != ParamDisplay::Choice;
         }
         /**
          * A morph moves it by ratio (octaves), not by difference: a control marked logarithmic, or any
          * positive range of a decade or more (envelope times, rates, frequencies on a linear slider).
          */
         constexpr bool morphsInLogSpace() const
         {
            return isContinuous() && minValue > 0.0f && (logarithmic || maxValue >= minValue * 10.0f);
         }
         constexpr const char* displayLabel() const { return label && *label ? label : name; }
      };

      using ParamTable = std::span<const ParamDescriptor>;

      /** Glide time for level-like controls (gain, mix, pan, cutoff). */
      constexpr float kParamSmoothingMs = 20.0f;

      /** The table's ids must equal their index; checked by test_param_tables. */
      constexpr bool paramTableIdsAreIndices(ParamTable table)
      {
         for (size_t i = 0; i < table.size(); ++i)
         {
            if (table[i].id != i)
               return false;
         }
         return true;
      }

      [[nodiscard]] constexpr const ParamDescriptor* findParam(ParamTable table, std::string_view name)
      {
         for (const auto& param : table)
         {
            if (name == param.name)
               return &param;
         }
         return nullptr;
      }

      /**
       * A control value read from a saved patch: non-finite takes the descriptor default, anything
       * else is clamped to [minValue, maxValue]. Applies to every control, not only the kParamClamp
       * ones: that flag is about the audio write, while a loaded value also feeds UI code that
       * indexes tables with it.
       */
      [[nodiscard]] inline float sanitizeParamValue(const ParamDescriptor& param, float value)
      {
         if (!std::isfinite(value))
            return param.defaultValue;
         return std::clamp(value, param.minValue, param.maxValue);
      }

      /**
       * A choice control (waveform, filter type, scale root) as a table index in [0, count): truncated
       * toward zero, non-finite and out-of-range values land on the nearest valid index. `x % count`
       * of a negative int is negative, which would index before the table.
       */
      [[nodiscard]] inline int choiceIndex(float value, int count)
      {
         if (count <= 0 || !std::isfinite(value))
            return 0;
         const float clamped = std::clamp(value, 0.0f, static_cast<float>(count - 1));
         return static_cast<int>(clamped);
      }

      /** Converts `value` per the descriptor and stores it in `params` (no-op for UI-only ones). */
      void writeParam(void* params, const ParamDescriptor& param, float value);
      /** The stored value as a float (what writeParam would compare against). */
      [[nodiscard]] float readParam(const void* params, const ParamDescriptor& param);
      /** True when writeParam(value) would leave the stored bytes unchanged. */
      [[nodiscard]] bool paramMatches(const void* params, const ParamDescriptor& param, float value);

      /** A control change for the audio side. moduleId < 0 addresses a GlobalParam. */
      struct ParamChange
      {
         int32_t moduleId = -1;
         ParamId paramId = 0;
         float value = 0.0f;
         /** Publish order (ModuleCanvas's counter); a snapshot carries the last seq it reflects. */
         uint32_t seq = 0;
      };

      /** Snapshot-wide values that also travel as ParamChange (moduleId kGlobalParamModule). */
      enum class GlobalParam : ParamId
      {
         TransportPlaying = 0,
         TransportBpm = 1,
      };

      constexpr int32_t kGlobalParamModule = -1;

      // --- Per-parameter modulation ---------------------------------------------------------------
      //
      // A cable from a Modulation (or Audio) output may end on a control instead of a port. Such a
      // cable's destination "port" is kParamPortBase + ParamId, so connection lists, undo and patch
      // JSON carry it like any cable. It adds depth * signal to the control (see modulateParamValue).

      constexpr int kParamPortBase = 1 << 16;

      [[nodiscard]] constexpr bool isParamPort(int port)
      {
         return port >= kParamPortBase && port < kParamPortBase + 0x10000;
      }
      [[nodiscard]] constexpr ParamId paramIdOfPort(int port)
      {
         return static_cast<ParamId>(port - kParamPortBase);
      }
      [[nodiscard]] constexpr int paramPort(ParamId id)
      {
         return kParamPortBase + static_cast<int>(id);
      }

      /**
       * ParamChange::paramId of a modulation cable's depth: base + the cable's ordinal among the cables
       * into the same module's controls, in connection order. Depth drags take the control fast path.
       */
      constexpr ParamId kModDepthParamBase = 0x800;
      constexpr int kMaxModRoutesPerModule = 0x800;

      enum ModRouteFlags : uint8_t
      {
         kModRouteNoFlags = 0,
         /** Bipolar: the control moves both ways around its value. Unipolar: up from it (down at depth < 0). */
         kModRouteBipolar = 1 << 0,
         /** Bits 1 and 2: the cable's ModCurve. */
         kModRouteCurveShift = 1,
         kModRouteCurveMask = 3 << kModRouteCurveShift,
      };

      /** How a modulation cable bends its signal on the way to the control (both ends stay put). */
      enum class ModCurve : uint8_t
      {
         Linear = 0,
         Exponential = 1, // slow start, fast end
         Logarithmic = 2, // fast start, slow end
         SCurve = 3, // slow at both ends
      };
      constexpr int kModCurveCount = 4;

      [[nodiscard]] constexpr const char* modCurveName(ModCurve curve)
      {
         constexpr const char* kNames[kModCurveCount] = { "linear", "exponential", "logarithmic", "s-curve" };
         return kNames[static_cast<int>(curve)];
      }

      [[nodiscard]] constexpr ModCurve modCurveOf(uint8_t modFlags)
      {
         return static_cast<ModCurve>((modFlags & kModRouteCurveMask) >> kModRouteCurveShift);
      }
      [[nodiscard]] constexpr uint8_t modRouteFlags(bool bipolar, ModCurve curve)
      {
         return static_cast<uint8_t>((bipolar ? kModRouteBipolar : 0) | (static_cast<int>(curve) << kModRouteCurveShift));
      }
      /** `signal` (0..1, or -1..1 for a bipolar cable: the same shape both ways) through `curve`. */
      [[nodiscard]] inline float shapeModulation(ModCurve curve, float signal)
      {
         const float x = std::min(1.0f, std::fabs(signal));
         float y = x;
         switch (curve)
         {
            case ModCurve::Linear:
               return signal;
            case ModCurve::Exponential:
               y = x * x * x;
               break;
            case ModCurve::Logarithmic:
               y = 1.0f - (1.0f - x) * (1.0f - x) * (1.0f - x);
               break;
            case ModCurve::SCurve:
               y = x * x * (3.0f - 2.0f * x);
               break;
         }
         return std::copysign(y, signal);
      }

      /** Depth of a new modulation cable, as a fraction of the control's range. */
      constexpr float kDefaultModDepth = 0.25f;

      /**
       * `base` moved by `amount` (sum of depth * signal over the control's cables, signal in -1..1 or
       * 0..1 per polarity): amount 1 is the whole range, linear for most controls and in octaves of
       * the range for logarithmic ones. Clamped to the range; the caller converts by kind (writeParam).
       */
      [[nodiscard]] inline float modulateParamValue(const ParamDescriptor& param, float base, float amount)
      {
         float value = base;
         if (param.logarithmic && param.minValue > 0.0f && base > 0.0f)
            value = base * std::exp2(amount * std::log2(param.maxValue / param.minValue));
         else
            value = base + amount * (param.maxValue - param.minValue);
         if (!std::isfinite(value))
            return base;
         return std::clamp(value, param.minValue, param.maxValue);
      }

      // --- Snapshots (docs/wasm/audio.md#snapshots-and-morphs) -------------------------------------

      /** Slots of one `snapshots` module. */
      constexpr int kMaxSceneSlots = 16;
      /** Most controls one `snapshots` module holds; a saved patch with more keeps the first ones. */
      constexpr int kMaxSceneTargets = 1024;
      /**
       * ParamChange::paramId, addressed to a `snapshots` module, of a recall made in the UI: the value
       * is the slot. The canvas already set every control to the slot's value, so the engine takes
       * those as the controls' own values and glides (or waits for the beat) from what it plays.
       */
      constexpr ParamId kSceneRecallParam = 0x700;

   } // namespace wasm
} // namespace bespoke
