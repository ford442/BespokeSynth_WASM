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
         for (FrameBuffers& frame : mFrames)
         {
            if (frame.vertices)
               glDeleteBuffers(1, &frame.vertices);
            if (frame.uniforms)
               glDeleteBuffers(1, &frame.uniforms);
         }
         for (GLuint& vertexArray : mVertexArrays)
         {
            if (vertexArray)
               glDeleteVertexArrays(1, &vertexArray);
         }
         if (mAtlasTexture)
            glDeleteTextures(1, &mAtlasTexture);
         for (GL2Program& prog : mPrograms)
         {
            if (prog.program)
               glDeleteProgram(prog.program);
         }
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

      void WebGL2Renderer::bindProgramResources(GLuint program, const BatchPipelineShaders& shaders)
      {
         glUseProgram(program);
         for (const char* stage : { shaders.vertex, shaders.fragment })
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

      bool WebGL2Renderer::finishProgram(BatchPipeline kind, GLuint program, GLuint vertexShader, GLuint fragmentShader)
      {
         const BatchPipelineShaders& shaders = batchPipelineShaders(kind);
         GLint ok = 0;
         glGetProgramiv(program, GL_LINK_STATUS, &ok);
         if (!ok)
         {
            if (checkShader(vertexShader, shaders.vertex) && checkShader(fragmentShader, shaders.fragment))
            {
               char log[1024];
               glGetProgramInfoLog(program, sizeof(log), nullptr, log);
               printf("WebGL2Renderer: %s link error: %s\n", shaders.fragment, log);
            }
            glDeleteProgram(program);
            return false;
         }
         bindProgramResources(program, shaders);
         mPrograms[static_cast<size_t>(kind)].program = program;
         return true;
      }

      void WebGL2Renderer::createPrograms()
      {
         // Everything is handed to the driver before the first status query: a query waits for its
         // program, so asking after each one would make the driver compile them one at a time.
         struct Pending
         {
            GLuint program = 0;
            GLuint vertexShader = 0;
            GLuint fragmentShader = 0;
         };
         std::array<Pending, static_cast<size_t>(BatchPipeline::Count)> pending{};
         for (size_t i = 0; i < pending.size(); ++i)
         {
            const BatchPipelineShaders& shaders = kBatchPipelineShaders[i];
            const char* vertexSource = render2dGlslSource(shaders.vertex, true);
            const char* fragmentSource = render2dGlslSource(shaders.fragment, false);
            if (!vertexSource || !fragmentSource)
               continue; // WebGPU-only entry point (reads var<storage>); the caller falls back.
            // Pipelines that draw from the same stream can share a vertex shader.
            for (size_t j = 0; j < i && !pending[i].vertexShader; ++j)
               if (std::strcmp(kBatchPipelineShaders[j].vertex, shaders.vertex) == 0)
                  pending[i].vertexShader = pending[j].vertexShader;
            if (!pending[i].vertexShader)
               pending[i].vertexShader = compileShader(GL_VERTEX_SHADER, vertexSource);
            pending[i].fragmentShader = compileShader(GL_FRAGMENT_SHADER, fragmentSource);
            pending[i].program = glCreateProgram();
            glAttachShader(pending[i].program, pending[i].vertexShader);
            glAttachShader(pending[i].program, pending[i].fragmentShader);
            glLinkProgram(pending[i].program);
         }
         for (size_t i = 0; i < pending.size(); ++i)
         {
            const Pending& p = pending[i];
            if (p.program)
               finishProgram(static_cast<BatchPipeline>(i), p.program, p.vertexShader, p.fragmentShader);
         }
         for (size_t i = 0; i < pending.size(); ++i)
         {
            if (pending[i].fragmentShader)
               glDeleteShader(pending[i].fragmentShader);
            const auto sameVertexShader = [&](const Pending& p)
            {
               return p.vertexShader == pending[i].vertexShader;
            };
            if (pending[i].vertexShader && std::none_of(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(i), sameVertexShader))
               glDeleteShader(pending[i].vertexShader);
         }
      }

      void WebGL2Renderer::createTextAtlas()
      {
         const SdfFont& font = uiSdfFont();
         if (!font.isLoaded() || !programFor(BatchPipeline::Quad).program)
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
         for (FrameBuffers& frame : mFrames)
         {
            glGenBuffers(1, &frame.vertices);
            glGenBuffers(1, &frame.uniforms);
            glBindBuffer(GL_UNIFORM_BUFFER, frame.uniforms);
            glBufferData(GL_UNIFORM_BUFFER, sizeof(FrameUniforms), nullptr, GL_DYNAMIC_DRAW);
         }
         glBindBuffer(GL_UNIFORM_BUFFER, 0);

         glGenVertexArrays(static_cast<GLsizei>(mVertexArrays.size()), mVertexArrays.data());
         for (size_t i = 0; i < mVertexArrays.size(); ++i)
         {
            const VertexStreamLayout& layout = kVertexStreams[i];
            glBindVertexArray(mVertexArrays[i]);
            for (GLuint location = 0; location < layout.attributeCount; ++location)
            {
               glEnableVertexAttribArray(location);
               glVertexAttribDivisor(location, layout.quads ? 1 : 0);
            }
         }
         glBindVertexArray(0);
      }

      void WebGL2Renderer::bindStream(VertexStream stream, uint32_t byteOffset)
      {
         const VertexStreamLayout& layout = vertexStreamLayout(stream);
         const GLsizei stride = static_cast<GLsizei>(layout.stride);
         glBindVertexArray(mVertexArrays[static_cast<size_t>(stream)]);
         for (GLuint location = 0; location < layout.attributeCount; ++location)
         {
            const VertexAttribute& attribute = layout.attributes[location];
            const void* pointer = reinterpret_cast<const void*>(static_cast<uintptr_t>(byteOffset + attribute.offset));
            switch (attribute.format)
            {
               case VertexFormat::Float2: glVertexAttribPointer(location, 2, GL_FLOAT, GL_FALSE, stride, pointer); break;
               case VertexFormat::Float3: glVertexAttribPointer(location, 3, GL_FLOAT, GL_FALSE, stride, pointer); break;
               case VertexFormat::Float4: glVertexAttribPointer(location, 4, GL_FLOAT, GL_FALSE, stride, pointer); break;
               case VertexFormat::Unorm8x4:
                  glVertexAttribPointer(location, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, pointer);
                  break;
               case VertexFormat::Uint32: glVertexAttribIPointer(location, 1, GL_UNSIGNED_INT, stride, pointer); break;
            }
         }
      }

      bool WebGL2Renderer::initialize()
      {
         if (!mContext.isInitialized())
            return false;

         emscripten_webgl_make_context_current(mContext.getContextHandle());
         createPrograms();
         createBuffers();
         createTextAtlas();
         return hasPipeline(BatchPipeline::Quad) && hasPipeline(BatchPipeline::Widget) && hasPipeline(BatchPipeline::Solid) &&
                hasPipeline(BatchPipeline::PixelText);
      }

      void WebGL2Renderer::onBeginFrame()
      {
         mContext.beginFrame();
      }

      void WebGL2Renderer::submitFrame()
      {
         const uint32_t bytes = frameStats().bytes;
         if (bytes == 0)
         {
            mContext.endFrame();
            return;
         }

         mFrameIndex = (mFrameIndex + 1) % mFrames.size();
         FrameBuffers& frame = mFrames[mFrameIndex];
         glBindBuffer(GL_ARRAY_BUFFER, frame.vertices);
         if (bytes > frame.capacity)
         {
            frame.capacity = bufferCapacityFor(bytes);
            glBufferData(GL_ARRAY_BUFFER, frame.capacity, nullptr, GL_DYNAMIC_DRAW);
         }
         const FrameUpload upload = frameUpload();
         for (const StreamUpload& stream : upload)
            if (stream.bytes > 0)
               glBufferSubData(GL_ARRAY_BUFFER, stream.offset, stream.bytes, stream.data);

         // One uniform block for every program (struct Uniforms in render2d.wgsl), and the SDF atlas
         // on its unit, both at the slots kRender2DBindings gives them.
         mUniforms.viewSize[0] = static_cast<float>(mContext.width()) / mPixelRatio;
         mUniforms.viewSize[1] = static_cast<float>(mContext.height()) / mPixelRatio;
         mUniforms.time = mTime;
         const ShaderBindingSlot* uniformSlot = findRender2DBinding(0, 0);
         glBindBuffer(GL_UNIFORM_BUFFER, frame.uniforms);
         glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(FrameUniforms), &mUniforms);
         glBindBuffer(GL_UNIFORM_BUFFER, 0);
         glBindBufferBase(GL_UNIFORM_BUFFER, static_cast<GLuint>(uniformSlot->glSlot), frame.uniforms);
         if (mAtlasTexture)
         {
            glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(findRender2DBinding(0, 2)->glSlot));
            glBindTexture(GL_TEXTURE_2D, mAtlasTexture);
         }

         glDisable(GL_SCISSOR_TEST); // default for the frame
         for (const BatchDrawCall& dc : frameDrawCalls())
         {
            const GL2Program& prog = programFor(dc.pipeline);
            if (!prog.program)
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

            // WebGL2 has no first instance: the attributes start at the batch instead.
            const VertexStream stream = batchPipelineStream(dc.pipeline);
            const VertexStreamLayout& layout = vertexStreamLayout(stream);
            bindStream(stream, upload[static_cast<size_t>(stream)].offset + dc.first * layout.stride);
            glUseProgram(prog.program);
            if (layout.quads)
               glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(dc.count));
            else
               glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(dc.count));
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
