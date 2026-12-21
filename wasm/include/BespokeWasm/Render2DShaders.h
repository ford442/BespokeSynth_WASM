/**
 * BespokeSynth WASM - render2d.wgsl interface shared by both GPU backends
 *
 * wasm/shaders/render2d.wgsl is the only hand-written 2D shader source. WebGPU compiles it
 * directly; WebGL2 compiles the GLSL ES 3.00 that tools/wgsl_to_glsl generates from it
 * (wasm/shaders/glsl/, checked in, embedded by scripts/embed_shaders.cmake). This header is the
 * one place that says
 *   - which WGSL entry point draws each BatchPipeline (kBatchPipelineEntryPoints),
 *   - what each @group/@binding holds and where WebGL2 binds it (kRender2DBindings), and
 *   - the CPU layout of `struct Uniforms` (FrameUniforms).
 * WebGPURendererPipelines.cpp builds its bind group layout from kRender2DBindings, and
 * WebGL2Renderer.cpp uses the same rows to bind uniform blocks and texture units.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/BatchedRenderer2D.h"
#include <cstddef>
#include <cstdint>

namespace bespoke
{
   namespace wasm
   {

      // Mirrors `struct Uniforms` in render2d.wgsl (@group(0) @binding(0)). The WGSL uniform
      // layout and GLSL std140 agree for this struct (vec2 at 0 and 16, scalars packed after).
      struct FrameUniforms
      {
         float viewSize[2] = { 0.0f, 0.0f };
         float time = 0.0f;
         float padding = 0.0f;
         float atlasSize[2] = { 1.0f, 1.0f };
         float sdfPxRange = 1.0f;
         float analyzerBins = 0.0f;
      };
      static_assert(sizeof(FrameUniforms) == 32, "FrameUniforms must match struct Uniforms in render2d.wgsl");
      static_assert(offsetof(FrameUniforms, atlasSize) == 16, "std140 places atlasSize at 16");

      enum class ShaderResourceKind : uint8_t
      {
         UniformBuffer,
         FilteringSampler,
         Texture2D,
         ReadOnlyStorage,
      };

      enum ShaderStageBits : uint8_t
      {
         kShaderStageVertex = 1u << 0,
         kShaderStageFragment = 1u << 1,
      };

      /**
       * One @group/@binding of render2d.wgsl.
       *
       * glSlot is the WebGL2 binding: the uniform block binding point for a uniform buffer, the
       * texture unit for a texture (GLSL ES 3.00 combines texture and sampler into one
       * sampler2D, so a sampler row shares its texture's unit and has no GL object of its own).
       * -1 marks a WebGPU-only resource: entry points that read it are not generated for GLSL.
       */
      struct ShaderBindingSlot
      {
         uint32_t group;
         uint32_t binding;
         ShaderResourceKind kind;
         uint8_t stages;
         int glSlot;
         const char* name;
      };

      inline constexpr ShaderBindingSlot kRender2DBindings[] = {
         { 0, 0, ShaderResourceKind::UniformBuffer, kShaderStageVertex | kShaderStageFragment, 0, "uniforms" },
         { 0, 1, ShaderResourceKind::FilteringSampler, kShaderStageFragment, 0, "textureSampler" },
         { 0, 2, ShaderResourceKind::Texture2D, kShaderStageFragment, 0, "textureData" },
         { 0, 3, ShaderResourceKind::ReadOnlyStorage, kShaderStageFragment, -1, "analysisSamples" },
         { 0, 4, ShaderResourceKind::ReadOnlyStorage, kShaderStageFragment, -1, "analysisSpectrum" },
      };
      inline constexpr size_t kRender2DBindingCount = sizeof(kRender2DBindings) / sizeof(kRender2DBindings[0]);

      constexpr const ShaderBindingSlot* findRender2DBinding(uint32_t group, uint32_t binding)
      {
         for (const ShaderBindingSlot& slot : kRender2DBindings)
            if (slot.group == group && slot.binding == binding)
               return &slot;
         return nullptr;
      }

      inline constexpr const char* kRender2DVertexEntryPoint = "vs_main";

      // render2d.wgsl fragment entry point for each BatchPipeline, indexed by the enum.
      inline constexpr const char* kBatchPipelineEntryPoints[] = {
         "fs_solid", // Solid
         "fs_pixel_text", // PixelText
         "fs_sdf_text", // SdfText
         "fs_sdf_shape", // SdfShape
         "fs_dot_grid", // DotGrid
         "fs_knob_highlight", // KnobHighlight
         "fs_dial_ticks", // DialTicks
         "fs_wire_glow", // WireGlow
         "fs_connection_pulse", // ConnectionPulse
         "fs_slider_track", // SliderTrack
         "fs_slider_fill", // SliderFill
         "fs_slider_handle", // SliderHandle
         "fs_button", // Button
         "fs_button_hover", // ButtonHover
         "fs_toggle_switch", // ToggleSwitch
         "fs_toggle_thumb", // ToggleThumb
         "fs_vu_meter", // VUMeter
         "fs_adsr_grid", // ADSRGrid
         "fs_panel_background", // PanelBackground
         "fs_panel_bordered", // PanelBordered
         "fs_led_indicator", // LEDOn
         "fs_led_off", // LEDOff
         "fs_spectrum_bar", // SpectrumBar
         "fs_spectrum_peak", // SpectrumPeak
         "fs_progress_bar", // ProgressBar
         "fs_mod_wheel", // ModWheel
         "fs_scope_grid", // ScopeGrid
         "fs_fader_groove", // FaderGroove
         "fs_fader_cap", // FaderCap
         "fs_live_waveform", // LiveWaveform (WebGPU only: reads var<storage>)
         "fs_live_spectrum", // LiveSpectrum (WebGPU only: reads var<storage>)
         "fs_aa_stroke", // AaStroke
      };
      static_assert(sizeof(kBatchPipelineEntryPoints) / sizeof(kBatchPipelineEntryPoints[0]) ==
                    static_cast<size_t>(BatchPipeline::Count),
                    "one entry point per BatchPipeline");

      constexpr const char* batchPipelineEntryPoint(BatchPipeline pipeline)
      {
         return kBatchPipelineEntryPoints[static_cast<size_t>(pipeline)];
      }

      // --- Generated GLSL (tools/wgsl_to_glsl -> wasm/shaders/glsl/) ---------------------------

      enum class GlslBindingKind : uint8_t
      {
         UniformBlock, ///< glName is the uniform block name
         CombinedSampler, ///< glName is the sampler2D uniform; (group, binding) is the texture's
      };

      /** The GLSL identifier naga gave one @group/@binding in one entry point. */
      struct GlslBindingName
      {
         const char* entryPoint;
         uint32_t group;
         uint32_t binding;
         GlslBindingKind kind;
         const char* glName;
      };

      /** One generated GLSL ES 3.00 shader: `module` is the WGSL file's stem. */
      struct GlslShaderSource
      {
         const char* module;
         const char* entryPoint;
         bool vertex;
         const char* source;
      };

      /** Generated GLSL for a render2d.wgsl entry point, or nullptr (not generated: WebGPU-only). */
      const char* render2dGlslSource(const char* entryPoint, bool vertex);

      /** GLSL names of the bindings `entryPoint` uses; `count` receives how many. */
      const GlslBindingName* render2dGlslBindings(const char* entryPoint, size_t& count);

   } // namespace wasm
} // namespace bespoke
