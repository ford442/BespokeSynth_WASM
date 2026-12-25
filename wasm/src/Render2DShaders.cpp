/**
 * BespokeSynth WASM - lookups into the GLSL generated from render2d.wgsl
 *
 * The sources and binding names come from wasm/shaders/glsl/ (tools/wgsl_to_glsl), embedded
 * into BespokeWasm/generated/GlslSources.inc by scripts/embed_shaders.cmake.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/Render2DShaders.h"

#include <cstring>

namespace bespoke
{
   namespace wasm
   {

      namespace
      {
// The generated tables name GlslShaderSource / GlslBindingName unqualified.
#include "BespokeWasm/generated/GlslSources.inc"
      } // namespace

      const char* render2dGlslSource(const char* entryPoint, bool vertex)
      {
         if (!entryPoint)
            return nullptr;
         for (const GlslShaderSource& shader : kGlslShaderSources)
         {
            if (shader.vertex == vertex && std::strcmp(shader.module, "render2d") == 0 &&
                std::strcmp(shader.entryPoint, entryPoint) == 0)
               return shader.source;
         }
         return nullptr;
      }

      const GlslBindingName* render2dGlslBindings(const char* entryPoint, size_t& count)
      {
         count = 0;
         if (!entryPoint)
            return nullptr;
         // The generator writes each entry point's rows together.
         const GlslBindingName* first = nullptr;
         for (const GlslBindingName& name : kRender2dGlslBindings)
         {
            if (std::strcmp(name.entryPoint, entryPoint) == 0)
            {
               if (!first)
                  first = &name;
               ++count;
            }
            else if (first)
            {
               break;
            }
         }
         return first;
      }

   } // namespace wasm
} // namespace bespoke
