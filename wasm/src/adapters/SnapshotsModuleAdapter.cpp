/**
 * BespokeSynth WASM - Snapshots adapter implementation
 */

#include "BespokeWasm/adapters/SnapshotsModuleAdapter.h"
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr const char* kUnits[] = { "ms", "Beats" };
         constexpr const char* kCurves[] = { "Linear", "Ease in", "Ease out", "Smooth" };
         constexpr const char* kQuantize[] = { "Now", "Beat", "Bar" };
         constexpr const char* kMidi[] = { "Off", "Any", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" };

         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "quantize", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(SnapshotsParams, quantize), .flags = kParamClamp, .label = "Recall", .choices = kQuantize },
            { .id = 1, .name = "units", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(SnapshotsParams, units), .flags = kParamClamp, .label = "Morph in", .choices = kUnits },
            { .id = 2, .name = "ms", .minValue = 0.0f, .maxValue = 10000.0f, .defaultValue = 0.0f, .offset = offsetof(SnapshotsParams, ms), .flags = kParamClamp, .label = "Time", .display = ParamDisplay::Millis },
            { .id = 3, .name = "beats", .minValue = 0.0f, .maxValue = 64.0f, .defaultValue = 4.0f, .offset = offsetof(SnapshotsParams, beats), .flags = kParamClamp, .label = "Beats", .display = ParamDisplay::Decimal },
            { .id = 4, .name = "curve", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(SnapshotsParams, curve), .flags = kParamClamp, .label = "Curve", .choices = kCurves },
            { .id = 5, .name = "switchat", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(SnapshotsParams, switchAt), .flags = kParamClamp, .label = "Switch at" },
            { .id = 6, .name = "midi", .minValue = 0.0f, .maxValue = 17.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(SnapshotsParams, midi), .flags = kParamClamp, .label = "MIDI", .choices = kMidi },
            { .id = 7, .name = "basenote", .minValue = 0.0f, .maxValue = 112.0f, .defaultValue = 36.0f, .kind = ParamKind::IntRound, .offset = offsetof(SnapshotsParams, baseNote), .flags = kParamClamp, .label = "First note" },
            { .id = 8, .name = "pad", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Bool, .offset = offsetof(SnapshotsParams, pad), .flags = kParamClamp, .label = "XY pad", .widget = ParamWidget::Toggle },
            { .id = 9, .name = "x", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.5f, .offset = offsetof(SnapshotsParams, x), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp, .label = "X", .widget = ParamWidget::XY },
            { .id = 10, .name = "y", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.5f, .offset = offsetof(SnapshotsParams, y), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp, .label = "Y" },
            { .id = 11, .name = "corner1", .minValue = 1.0f, .maxValue = 16.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(SnapshotsParams, corner[0]), .flags = kParamClamp, .label = "Bottom left" },
            { .id = 12, .name = "corner2", .minValue = 1.0f, .maxValue = 16.0f, .defaultValue = 2.0f, .kind = ParamKind::IntRound, .offset = offsetof(SnapshotsParams, corner[1]), .flags = kParamClamp, .label = "Bottom right" },
            { .id = 13, .name = "corner3", .minValue = 1.0f, .maxValue = 16.0f, .defaultValue = 3.0f, .kind = ParamKind::IntRound, .offset = offsetof(SnapshotsParams, corner[2]), .flags = kParamClamp, .label = "Top left" },
            { .id = 14, .name = "corner4", .minValue = 1.0f, .maxValue = 16.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(SnapshotsParams, corner[3]), .flags = kParamClamp, .label = "Top right" },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Recall" }, { PortType::Pulse, "Next" } };
      }

      ParamTable SnapshotsModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> SnapshotsModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      BESPOKE_REGISTER_MODULE(SnapshotsModuleAdapter);

   } // namespace wasm
} // namespace bespoke
