/**
 * BespokeSynth WASM - render2d.wgsl interface shared by both GPU backends
 *
 * wasm/shaders/render2d.wgsl is the only hand-written 2D shader source. WebGPU compiles it
 * directly; WebGL2 compiles the GLSL ES 3.00 that tools/wgsl_to_glsl generates from it
 * (wasm/shaders/glsl/, checked in, embedded by scripts/embed_shaders.cmake). This header is the
 * one place that says
 *   - which WGSL entry points draw each BatchPipeline (kBatchPipelineShaders),
 *   - how each VertexStream is laid out (kVertexStreams),
 *   - what each @group/@binding holds and where WebGL2 binds it (kRender2DBindings), and
 *   - the CPU layout of `struct Uniforms` (FrameUniforms).
 * WebGPURendererPipelines.cpp builds its bind group and vertex buffer layouts from these tables, and
 * WebGL2Renderer.cpp binds uniform blocks, texture units and vertex attributes from the same rows.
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
         { 0, 5, ShaderResourceKind::ReadOnlyStorage, kShaderStageVertex, -1, "quadRecords" },
         { 0, 6, ShaderResourceKind::ReadOnlyStorage, kShaderStageVertex, -1, "cableRecords" },
      };
      inline constexpr size_t kRender2DBindingCount = sizeof(kRender2DBindings) / sizeof(kRender2DBindings[0]);

      constexpr const ShaderBindingSlot* findRender2DBinding(uint32_t group, uint32_t binding)
      {
         for (const ShaderBindingSlot& slot : kRender2DBindings)
            if (slot.group == group && slot.binding == binding)
               return &slot;
         return nullptr;
      }

      /** render2d.wgsl's entry points for one BatchPipeline. */
      struct BatchPipelineShaders
      {
         const char* vertex;
         const char* fragment;
         /** WebGPU's vertex shader where the device allows it: reads the stream by vertex_index. */
         const char* vertexFetch;
      };

      // Indexed by BatchPipeline.
      inline constexpr BatchPipelineShaders kBatchPipelineShaders[] = {
         { "vs_quad", "fs_quad", "vs_quad_fetch" }, // Quad
         { "vs_quad", "fs_widget", "vs_quad_fetch" }, // Widget
         { "vs_fill", "fs_fill", nullptr }, // Solid
         { "vs_cable_glow", "fs_cable_glow", "vs_cable_glow_fetch" }, // CableGlow
         { "vs_cable_core", "fs_cable_core", "vs_cable_core_fetch" }, // CableCore
         { "vs_quad", "fs_dot_grid", "vs_quad_fetch" }, // DotGrid
         { "vs_quad", "fs_pixel_text", "vs_quad_fetch" }, // PixelText
         { "vs_quad", "fs_live_waveform", "vs_quad_fetch" }, // LiveWaveform (WebGPU only: reads var<storage>)
         { "vs_quad", "fs_live_spectrum", "vs_quad_fetch" }, // LiveSpectrum (WebGPU only: reads var<storage>)
      };
      static_assert(sizeof(kBatchPipelineShaders) / sizeof(kBatchPipelineShaders[0]) ==
                    static_cast<size_t>(BatchPipeline::Count),
                    "one row per BatchPipeline");

      constexpr const BatchPipelineShaders& batchPipelineShaders(BatchPipeline pipeline)
      {
         return kBatchPipelineShaders[static_cast<size_t>(pipeline)];
      }

      enum class VertexFormat : uint8_t
      {
         Float2,
         Float3,
         Float4,
         Unorm8x4,
         Uint32,
      };

      struct VertexAttribute
      {
         VertexFormat format;
         uint32_t offset;
      };

      // struct QuadInstance, CableInstance and FillVertex in render2d.wgsl; a row's index is its @location.
      // QuadRecord and CableRecord there are the same bytes, for the vertexFetch entry points.
      inline constexpr VertexAttribute kQuadAttributes[] = {
         { VertexFormat::Float4, offsetof(QuadInstance, rect) },
         { VertexFormat::Float4, offsetof(QuadInstance, params) },
         { VertexFormat::Unorm8x4, offsetof(QuadInstance, color) },
         { VertexFormat::Uint32, offsetof(QuadInstance, kind) }, // and turn
      };
      inline constexpr VertexAttribute kCableAttributes[] = {
         { VertexFormat::Float4, offsetof(CableSegment, ends) },
         { VertexFormat::Float4, offsetof(CableSegment, normals) },
         { VertexFormat::Float2, offsetof(CableSegment, along) },
         { VertexFormat::Float3, offsetof(CableSegment, shape) },
         { VertexFormat::Unorm8x4, offsetof(CableSegment, color) },
      };
      inline constexpr VertexAttribute kTriangleAttributes[] = {
         { VertexFormat::Float2, offsetof(Vertex2D, x) },
         { VertexFormat::Unorm8x4, offsetof(Vertex2D, color) },
      };
      inline constexpr size_t kMaxVertexAttributes = 5;

      struct VertexStreamLayout
      {
         uint32_t stride;
         /**
          * An element is four corners, drawn as an instance (a strip of four vertices) or fetched by
          * the six vertices of two triangles; otherwise it is one vertex of a triangle list.
          */
         bool quads;
         uint32_t attributeCount;
         const VertexAttribute* attributes;
      };

      // Indexed by VertexStream.
      inline constexpr VertexStreamLayout kVertexStreams[] = {
         { sizeof(QuadInstance), true, 4, kQuadAttributes },
         { sizeof(CableSegment), true, 5, kCableAttributes },
         { sizeof(Vertex2D), false, 2, kTriangleAttributes },
      };
      static_assert(sizeof(kVertexStreams) / sizeof(kVertexStreams[0]) == static_cast<size_t>(VertexStream::Count),
                    "one row per VertexStream");
      static_assert(offsetof(QuadInstance, turn) == offsetof(QuadInstance, kind) + 2,
                    "vs_quad reads kind and turn as one u32");

      constexpr const VertexStreamLayout& vertexStreamLayout(VertexStream stream)
      {
         return kVertexStreams[static_cast<size_t>(stream)];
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
