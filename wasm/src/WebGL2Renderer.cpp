/**
 * BespokeSynth WASM - WebGL2 Renderer Implementation
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/WebGL2Renderer.h"
#include "BespokeWasm/GpuContextUtils.h"
#include "BespokeWasm/SdfFont.h"
#include <algorithm>
#include <array>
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

      GLuint WebGL2Renderer::compileShader(GLenum type, const char* source)
      {
         GLuint shader = glCreateShader(type);
         glShaderSource(shader, 1, &source, nullptr);
         glCompileShader(shader);
         return shader;
      }

      bool WebGL2Renderer::checkShader(GLuint shader, const char* entryPoint)
      {
         GLint ok = 0;
         glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
         if (!ok)
         {
            char log[1024];
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            printf("WebGL2Renderer: %s compile error: %s\n", entryPoint, log);
         }
         return ok != 0;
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

      bool WebGL2Renderer::finishProgram(BatchPipeline kind, GLuint program, GLuint fragmentShader)
      {
         const char* entryPoint = batchPipelineEntryPoint(kind);
         GLint ok = 0;
         glGetProgramiv(program, GL_LINK_STATUS, &ok);
         if (!ok)
         {
            if (checkShader(mSharedVertexShader, kRender2DVertexEntryPoint) && checkShader(fragmentShader, entryPoint))
            {
               char log[1024];
               glGetProgramInfoLog(program, sizeof(log), nullptr, log);
               printf("WebGL2Renderer: %s link error: %s\n", entryPoint, log);
            }
            glDeleteProgram(program);
            return false;
         }
         bindProgramResources(program, entryPoint);
         mPrograms[static_cast<size_t>(kind)].program = program;
         return true;
      }

      void WebGL2Renderer::createPrograms()
      {
         const char* vertexSrc = render2dGlslSource(kRender2DVertexEntryPoint, true);
         if (!vertexSrc)
            return;
         mSharedVertexShader = compileShader(GL_VERTEX_SHADER, vertexSrc);

         // Everything is handed to the driver before the first status query: a query waits for its
         // program, so asking after each one would make the driver compile them one at a time.
         struct Pending
         {
            GLuint program = 0;
            GLuint fragmentShader = 0;
         };
         std::array<Pending, static_cast<size_t>(BatchPipeline::Count)> pending{};
         for (size_t i = 0; i < pending.size(); ++i)
         {
            const char* source = render2dGlslSource(batchPipelineEntryPoint(static_cast<BatchPipeline>(i)), false);
            if (!source)
               continue; // WebGPU-only entry point (reads var<storage>); the caller falls back.
            pending[i].fragmentShader = compileShader(GL_FRAGMENT_SHADER, source);
            pending[i].program = glCreateProgram();
            glAttachShader(pending[i].program, mSharedVertexShader);
            glAttachShader(pending[i].program, pending[i].fragmentShader);
            glLinkProgram(pending[i].program);
         }
         for (size_t i = 0; i < pending.size(); ++i)
         {
            if (!pending[i].program)
               continue;
            finishProgram(static_cast<BatchPipeline>(i), pending[i].program, pending[i].fragmentShader);
            glDeleteShader(pending[i].fragmentShader);
         }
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
         mUniforms.viewSize[0] = static_cast<float>(mContext.width()) / mPixelRatio;
         mUniforms.viewSize[1] = static_cast<float>(mContext.height()) / mPixelRatio;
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

         glDisable(GL_SCISSOR_TEST); // default for the frame
         for (const BatchDrawCall& dc : frameDrawCalls())
         {
            if (dc.vertexCount == 0)
               continue;

            if (dc.hasScissor)
            {
               const PixelRect clip = scissorToPixels(dc.scissor, mPixelRatio, mContext.width(), mContext.height());
               if (clip.empty())
                  continue;
               // glScissor counts rows from the bottom.
               glEnable(GL_SCISSOR_TEST);
               glScissor(clip.x, mContext.height() - clip.y - clip.height, clip.width, clip.height);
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
