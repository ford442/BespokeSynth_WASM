/**
 * BespokeSynth WASM - WebGL2 Renderer Implementation
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/WebGL2Renderer.h"
#include "BespokeWasm/SdfFont.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {

      WebGL2Renderer::WebGL2Renderer(WebGL2Context& context)
      : mContext(context)
      {
      }

      WebGL2Renderer::~WebGL2Renderer()
      {
         if (mVertexBuffer)
            glDeleteBuffers(1, &mVertexBuffer);
         if (mUniformBuffer)
            glDeleteBuffers(1, &mUniformBuffer);
         if (mVertexArray)
            glDeleteVertexArrays(1, &mVertexArray);
         if (mAtlasTexture)
            glDeleteTextures(1, &mAtlasTexture);
         for (GL2Program& prog : mPrograms)
         {
            if (prog.program)
               glDeleteProgram(prog.program);
         }
         if (mSharedVertexShader)
            glDeleteShader(mSharedVertexShader);
      }

      GLuint WebGL2Renderer::compileShader(GLenum type, const char* source, const char* entryPoint)
      {
         GLuint shader = glCreateShader(type);
         glShaderSource(shader, 1, &source, nullptr);
         glCompileShader(shader);

         GLint ok = 0;
         glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
         if (!ok)
         {
            char log[1024];
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            printf("WebGL2Renderer: %s compile error: %s\n", entryPoint, log);
            glDeleteShader(shader);
            return 0;
         }
         return shader;
      }

      GLuint WebGL2Renderer::linkProgram(GLuint vertexShader, GLuint fragmentShader, const char* entryPoint)
      {
         GLuint program = glCreateProgram();
         glAttachShader(program, vertexShader);
         glAttachShader(program, fragmentShader);
         glLinkProgram(program);

         GLint ok = 0;
         glGetProgramiv(program, GL_LINK_STATUS, &ok);
         if (!ok)
         {
            char log[1024];
            glGetProgramInfoLog(program, sizeof(log), nullptr, log);
            printf("WebGL2Renderer: %s link error: %s\n", entryPoint, log);
            glDeleteProgram(program);
            return 0;
         }
         return program;
      }

      void WebGL2Renderer::bindProgramResources(GLuint program, const char* entryPoint)
      {
         glUseProgram(program);
         for (const char* stage : { kRender2DVertexEntryPoint, entryPoint })
         {
            size_t count = 0;
            const GlslBindingName* names = render2dGlslBindings(stage, count);
            for (size_t i = 0; i < count; ++i)
            {
               const ShaderBindingSlot* slot = findRender2DBinding(names[i].group, names[i].binding);
               if (!slot || slot->glSlot < 0)
               {
                  printf("WebGL2Renderer: %s uses @group(%u) @binding(%u), which has no WebGL2 slot\n", stage,
                         names[i].group, names[i].binding);
                  continue;
               }
               if (names[i].kind == GlslBindingKind::UniformBlock)
               {
                  const GLuint index = glGetUniformBlockIndex(program, names[i].glName);
                  if (index != GL_INVALID_INDEX)
                     glUniformBlockBinding(program, index, static_cast<GLuint>(slot->glSlot));
               }
               else
               {
                  const GLint location = glGetUniformLocation(program, names[i].glName);
                  if (location >= 0)
                     glUniform1i(location, slot->glSlot);
               }
            }
         }
         glUseProgram(0);
      }

      bool WebGL2Renderer::buildProgram(BatchPipeline kind)
      {
         const char* entryPoint = batchPipelineEntryPoint(kind);
         const char* fragmentSrc = render2dGlslSource(entryPoint, false);
         if (!fragmentSrc)
            return false; // WebGPU-only entry point (reads var<storage>); the caller falls back.

         GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragmentSrc, entryPoint);
         if (!fs)
            return false;

         GLuint program = linkProgram(mSharedVertexShader, fs, entryPoint);
         glDeleteShader(fs);
         if (!program)
            return false;

         bindProgramResources(program, entryPoint);
         mPrograms[static_cast<size_t>(kind)].program = program;
         return true;
      }

      void WebGL2Renderer::createPrograms()
      {
         const char* vertexSrc = render2dGlslSource(kRender2DVertexEntryPoint, true);
         mSharedVertexShader = vertexSrc ? compileShader(GL_VERTEX_SHADER, vertexSrc, kRender2DVertexEntryPoint) : 0;
         if (!mSharedVertexShader)
            return;

         for (size_t i = 0; i < static_cast<size_t>(BatchPipeline::Count); ++i)
            buildProgram(static_cast<BatchPipeline>(i));
      }

      void WebGL2Renderer::createTextAtlas()
      {
         const SdfFont& font = uiSdfFont();
         if (!font.isLoaded() || !programFor(BatchPipeline::SdfText).program)
            return;

         glGenTextures(1, &mAtlasTexture);
         glBindTexture(GL_TEXTURE_2D, mAtlasTexture);
         glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
         glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, font.atlasWidth(), font.atlasHeight(), 0, GL_RED, GL_UNSIGNED_BYTE,
                      font.atlasPixels());
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
         glBindTexture(GL_TEXTURE_2D, 0);

         mUniforms.atlasSize[0] = static_cast<float>(font.atlasWidth());
         mUniforms.atlasSize[1] = static_cast<float>(font.atlasHeight());
         mUniforms.sdfPxRange = font.pxRange();
      }

      bool WebGL2Renderer::sdfTextAvailable() const
      {
         return mAtlasTexture != 0 && useSdfTextForFace(mFontName.c_str());
      }

      bool WebGL2Renderer::hasPipeline(BatchPipeline pipeline) const
      {
         return programFor(pipeline).program != 0;
      }

      const WebGL2Renderer::GL2Program& WebGL2Renderer::programFor(BatchPipeline kind) const
      {
         return mPrograms[static_cast<size_t>(kind)];
      }

      void WebGL2Renderer::createBuffers()
      {
         glGenVertexArrays(1, &mVertexArray);
         glGenBuffers(1, &mVertexBuffer);

         glBindVertexArray(mVertexArray);
         glBindBuffer(GL_ARRAY_BUFFER, mVertexBuffer);
         mVertexCapacity = kInitialBufferVertices;
         glBufferData(GL_ARRAY_BUFFER, sizeof(Vertex2D) * mVertexCapacity, nullptr, GL_DYNAMIC_DRAW);

         glEnableVertexAttribArray(0);
         glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex2D), reinterpret_cast<void*>(0));
         glEnableVertexAttribArray(1);
         glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex2D), reinterpret_cast<void*>(offsetof(Vertex2D, u)));
         glEnableVertexAttribArray(2);
         glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex2D), reinterpret_cast<void*>(offsetof(Vertex2D, color)));
         glEnableVertexAttribArray(3);
         glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex2D), reinterpret_cast<void*>(offsetof(Vertex2D, shape)));

         glBindVertexArray(0);

         glGenBuffers(1, &mUniformBuffer);
         glBindBuffer(GL_UNIFORM_BUFFER, mUniformBuffer);
         glBufferData(GL_UNIFORM_BUFFER, sizeof(FrameUniforms), nullptr, GL_DYNAMIC_DRAW);
         glBindBuffer(GL_UNIFORM_BUFFER, 0);
      }

      bool WebGL2Renderer::initialize()
      {
         if (!mContext.isInitialized())
            return false;

         emscripten_webgl_make_context_current(mContext.getContextHandle());
         createPrograms();
         createBuffers();
         createTextAtlas();
         return programFor(BatchPipeline::Solid).program != 0 && programFor(BatchPipeline::PixelText).program != 0;
      }

      void WebGL2Renderer::ensureVertexCapacity(uint32_t vertices)
      {
         if (vertices <= mVertexCapacity)
            return;
         mVertexCapacity = bufferCapacityFor(vertices);
         glBindBuffer(GL_ARRAY_BUFFER, mVertexBuffer);
         glBufferData(GL_ARRAY_BUFFER, sizeof(Vertex2D) * mVertexCapacity, nullptr, GL_DYNAMIC_DRAW);
      }

      void WebGL2Renderer::onBeginFrame()
      {
         mContext.beginFrame();
      }

      void WebGL2Renderer::submitFrame()
      {
         const std::vector<Vertex2D>& vertices = frameVertices();
         if (vertices.empty())
         {
            mContext.endFrame();
            return;
         }

         glBindVertexArray(mVertexArray);
         ensureVertexCapacity(static_cast<uint32_t>(vertices.size()));
         glBindBuffer(GL_ARRAY_BUFFER, mVertexBuffer);
         glBufferSubData(GL_ARRAY_BUFFER, 0, vertices.size() * sizeof(Vertex2D), vertices.data());

         // One uniform block for every program (struct Uniforms in render2d.wgsl), and the SDF atlas
         // on its unit, both at the slots kRender2DBindings gives them.
         mUniforms.viewSize[0] = static_cast<float>(mWidth);
         mUniforms.viewSize[1] = static_cast<float>(mHeight);
         mUniforms.time = mTime;
         const ShaderBindingSlot* uniformSlot = findRender2DBinding(0, 0);
         glBindBuffer(GL_UNIFORM_BUFFER, mUniformBuffer);
         glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(FrameUniforms), &mUniforms);
         glBindBuffer(GL_UNIFORM_BUFFER, 0);
         glBindBufferBase(GL_UNIFORM_BUFFER, static_cast<GLuint>(uniformSlot->glSlot), mUniformBuffer);
         if (mAtlasTexture)
         {
            glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(findRender2DBinding(0, 2)->glSlot));
            glBindTexture(GL_TEXTURE_2D, mAtlasTexture);
         }

         // dc.scissor is authored in the same logical (CSS) pixel space as mWidth/mHeight,
         // but glScissor operates on the actual (physical) framebuffer set up by
         // WebGL2Context::resize(); scale by the device pixel ratio so clipping stays
         // aligned with the higher-resolution backing store on HiDPI displays.
         const float dpr = mPixelRatio > 0.0f ? mPixelRatio : 1.0f;

         glDisable(GL_SCISSOR_TEST); // default for the frame
         for (const BatchDrawCall& dc : frameDrawCalls())
         {
            if (dc.vertexCount == 0)
               continue;

            if (dc.hasScissor)
            {
               glEnable(GL_SCISSOR_TEST);
               GLint sx = static_cast<GLint>(dc.scissor[0] * dpr);
               GLint sy = static_cast<GLint>((static_cast<float>(mHeight) - (dc.scissor[1] + dc.scissor[3])) * dpr);
               GLint sw = static_cast<GLint>(dc.scissor[2] * dpr);
               GLint sh = static_cast<GLint>(dc.scissor[3] * dpr);
               glScissor(sx, sy, std::max<GLint>(sw, 0), std::max<GLint>(sh, 0));
            }
            else
            {
               glDisable(GL_SCISSOR_TEST);
            }

            const GL2Program& prog = programFor(dc.pipeline);
            if (!prog.program)
               continue;

            glUseProgram(prog.program);
            glDrawArrays(GL_TRIANGLES, static_cast<GLint>(dc.firstVertex), static_cast<GLsizei>(dc.vertexCount));
         }

         glDisable(GL_SCISSOR_TEST);
         glBindVertexArray(0);
         mContext.endFrame();
      }

      // Factory (declared in Renderer2D.h)
      std::unique_ptr<Renderer2D> createWebGL2Renderer(WebGL2Context& context)
      {
         return std::make_unique<WebGL2Renderer>(context);
      }

   } // namespace wasm
} // namespace bespoke
