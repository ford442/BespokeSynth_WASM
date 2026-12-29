/**
 * BespokeSynth WASM - WebGL2 Renderer
 *
 * Geometry comes from BatchedRenderer2D; this backend links one program per BatchPipeline from
 * the GLSL ES 3.00 generated out of render2d.wgsl (Render2DShaders.h), binds its uniform block
 * and sampler through kRender2DBindings, keeps a vertex buffer that grows to the frame's size
 * and draws the batches.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/BatchedRenderer2D.h"
#include "BespokeWasm/Render2DShaders.h"
#include "BespokeWasm/WebGL2Context.h"
#include <GLES3/gl3.h>
#include <array>

namespace bespoke
{
   namespace wasm
   {

      class WebGL2Renderer : public BatchedRenderer2D
      {
      public:
         explicit WebGL2Renderer(WebGL2Context& context);
         ~WebGL2Renderer() override;

         RendererBackendType getBackendType() const override { return RendererBackendType::WebGL2; }

         bool initialize() override;

      protected:
         bool hasPipeline(BatchPipeline pipeline) const override;
         bool sdfTextAvailable() const override;
         void onBeginFrame() override;
         void submitFrame() override;

      private:
         struct GL2Program
         {
            GLuint program = 0;
         };

         GLuint compileShader(GLenum type, const char* source);
         /** Reports a shader that did not compile. */
         bool checkShader(GLuint shader, const char* entryPoint);
         /** Waits for the link and keeps the program, or reports why there is none. */
         bool finishProgram(BatchPipeline kind, GLuint program, GLuint vertexShader, GLuint fragmentShader);
         /** Points the program's uniform blocks and samplers at their kRender2DBindings slots. */
         void bindProgramResources(GLuint program, const BatchPipelineShaders& shaders);
         void createPrograms();
         void createBuffers();
         void createTextAtlas();
         /** Points the stream's attributes at the element `byteOffset` bytes into the frame's buffer. */
         void bindStream(VertexStream stream, uint32_t byteOffset);
         const GL2Program& programFor(BatchPipeline kind) const;

         WebGL2Context& mContext;

         std::array<GL2Program, static_cast<size_t>(BatchPipeline::Count)> mPrograms{};

         /**
          * What a frame writes. Each frame takes the next set, so writing one never waits for the GPU
          * to finish drawing the frame before from it.
          */
         struct FrameBuffers
         {
            GLuint vertices = 0;
            uint32_t capacity = 0; ///< bytes
            GLuint uniforms = 0; ///< FrameUniforms, at the uniforms row's binding point
         };
         std::array<FrameBuffers, 3> mFrames{};
         size_t mFrameIndex = 0;
         std::array<GLuint, static_cast<size_t>(VertexStream::Count)> mVertexArrays{};
         FrameUniforms mUniforms;
         GLuint mAtlasTexture = 0; ///< SdfFont atlas (R8), at the textureData row's unit
      };

   } // namespace wasm
} // namespace bespoke
