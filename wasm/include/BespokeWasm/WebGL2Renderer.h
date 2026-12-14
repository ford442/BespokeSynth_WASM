/**
 * BespokeSynth WASM - WebGL2 Renderer
 *
 * Geometry comes from BatchedRenderer2D; this backend compiles one GLSL program per
 * BatchPipeline, keeps a vertex buffer that grows to the frame's size and draws the batches.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/BatchedRenderer2D.h"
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
            GLint uViewSize = -1;
            GLint uTime = -1;
         };

         GLuint compileShader(GLenum type, const char* source);
         GLuint linkProgram(GLuint vertexShader, GLuint fragmentShader);
         bool buildProgram(BatchPipeline kind, const char* fragmentSrc, bool needsTime);
         void createPrograms();
         void createBuffers();
         void createTextAtlas();
         /** Grows the GL vertex buffer (power of two) so `vertices` fit. */
         void ensureVertexCapacity(uint32_t vertices);
         const GL2Program& programFor(BatchPipeline kind) const;

         WebGL2Context& mContext;

         GLuint mSharedVertexShader = 0;
         std::array<GL2Program, static_cast<size_t>(BatchPipeline::Count)> mPrograms{};

         GLuint mVertexBuffer = 0;
         GLuint mVertexArray = 0;
         uint32_t mVertexCapacity = 0;
         GLuint mAtlasTexture = 0; ///< SdfFont atlas (R8), bound to unit 0 for SdfText
      };

   } // namespace wasm
} // namespace bespoke
