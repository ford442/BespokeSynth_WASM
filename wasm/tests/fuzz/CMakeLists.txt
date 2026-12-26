# Native (non-Emscripten) fuzz targets for the patch load path. See README.md.
#
#   cmake -S wasm/tests/fuzz -B wasm/build/fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang
#   cmake --build wasm/build/fuzz
#
# The code under test is the app's own sources (wasm/src, the adapters and modules, and the desktop DSP files the
# unit tests also use), compiled for the host with address + undefined-behavior sanitizers. Browser-only files
# (WebGPU/WebGL2 backends, the C ABI bridge, SDL audio, the AudioWorklet entry point) are left out.
cmake_minimum_required(VERSION 3.16)
project(bespoke_wasm_fuzz C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(BESPOKE_FUZZ_LIBFUZZER "Link libFuzzer's main (clang); OFF links standalone_driver.cpp (any compiler)" ON)
option(BESPOKE_FUZZ_SANITIZE "Build with address and undefined-behavior sanitizers" ON)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(WASM "${REPO}/wasm")

file(GLOB CORE_SRC CONFIGURE_DEPENDS "${WASM}/src/*.cpp")
file(GLOB ADAPTER_SRC CONFIGURE_DEPENDS "${WASM}/src/adapters/*.cpp")
file(GLOB MODULE_SRC CONFIGURE_DEPENDS "${WASM}/src/modules/*.cpp")
file(GLOB DSP_SRC CONFIGURE_DEPENDS "${WASM}/src/dsp/*.cpp")

# The synth globals (sample rate, ofRandom, ...) come from src/AudioSynthGlobals.cpp, as in the worklet engine.
# Browser/Emscripten-only translation units, and the test allocator that replaces operator new.
set(BROWSER_ONLY
    AudioRemote.cpp AudioWorkletEngine.cpp SDL2AudioBackend.cpp WasmAudioEngine.cpp WasmBridgeAudio.cpp
    WasmBridgeInit.cpp WasmBridgeInput.cpp WasmBridgeLive.cpp WasmBridgePatch.cpp WasmBridgePerformance.cpp
    WasmBridgeRender.cpp WasmInputRouter.cpp WasmMain.cpp WasmRuntimeState.cpp WebGL2Context.cpp
    WebGL2Renderer.cpp Render2DShaders.cpp WebGPUContext.cpp GpuPassTimer.cpp WebGPURenderer.cpp
    WebGPURendererPipelines.cpp juce_colour_stub.cpp RtAllocGuard.cpp)
foreach(name IN LISTS BROWSER_ONLY)
    list(REMOVE_ITEM CORE_SRC "${WASM}/src/${name}")
endforeach()

set(SOURCES
    ${CORE_SRC} ${ADAPTER_SRC} ${MODULE_SRC} ${DSP_SRC}
    "${REPO}/Source/BiquadFilter.cpp"
    "${REPO}/Source/Oscillator.cpp"
    "${REPO}/Source/PerlinNoise.cpp"
    "${REPO}/libs/freeverb/src/allpass.cpp"
    "${REPO}/libs/freeverb/src/comb.cpp"
    "${REPO}/libs/freeverb/src/revmodel.cpp")

add_library(bespoke_fuzz_pffft OBJECT "${WASM}/third_party/pffft/pffft.c")
target_include_directories(bespoke_fuzz_pffft PRIVATE "${WASM}/third_party/pffft")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|i[3-6]86")
    target_compile_options(bespoke_fuzz_pffft PRIVATE -msse)
else()
    target_compile_definitions(bespoke_fuzz_pffft PRIVATE PFFFT_SIMD_DISABLE=1)
endif()

add_library(bespoke_fuzz_core OBJECT ${SOURCES})
target_compile_definitions(bespoke_fuzz_core PUBLIC
    BESPOKE_WASM=1 JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_PTHREAD=0
    DONT_SET_USING_JUCE_NAMESPACE=1)
target_include_directories(bespoke_fuzz_core PUBLIC
    "${WASM}/include" "${WASM}/src" "${WASM}/tests" "${WASM}/third_party/dr_libs" "${WASM}/third_party/pffft")
target_include_directories(bespoke_fuzz_core SYSTEM PUBLIC
    "${REPO}/Source" "${REPO}/libs" "${REPO}/libs/JUCE/modules" "${REPO}/libs/freeverb/freeverb"
    "${REPO}/libs/freeverb/src")
target_compile_options(bespoke_fuzz_core PRIVATE -w)

set(SANITIZE_COMPILE "")
set(SANITIZE_LINK "")
if(BESPOKE_FUZZ_SANITIZE)
    # Undefined behavior aborts instead of printing and carrying on, so the fuzzer sees it as a crash.
    list(APPEND SANITIZE_COMPILE -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
    list(APPEND SANITIZE_LINK -fsanitize=address,undefined)
endif()
if(BESPOKE_FUZZ_LIBFUZZER)
    # fuzzer-no-link: coverage instrumentation everywhere, libFuzzer's main only in the executables.
    list(APPEND SANITIZE_COMPILE -fsanitize=fuzzer-no-link)
endif()
foreach(target bespoke_fuzz_core bespoke_fuzz_pffft)
    target_compile_options(${target} PRIVATE ${SANITIZE_COMPILE})
endforeach()

function(add_fuzz_target name)
    add_executable(${name} "${CMAKE_CURRENT_LIST_DIR}/fuzz_patch_load.cpp")
    # Linking an OBJECT library adds its objects and its PUBLIC include paths and definitions.
    target_link_libraries(${name} PRIVATE bespoke_fuzz_core bespoke_fuzz_pffft)
    target_compile_options(${name} PRIVATE ${SANITIZE_COMPILE})
    target_link_options(${name} PRIVATE ${SANITIZE_LINK})
    if(BESPOKE_FUZZ_LIBFUZZER)
        target_link_options(${name} PRIVATE -fsanitize=fuzzer)
    else()
        target_sources(${name} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/standalone_driver.cpp")
    endif()
endfunction()

add_fuzz_target(fuzz_patch_json)
add_fuzz_target(fuzz_desktop_bsk)
target_compile_definitions(fuzz_desktop_bsk PRIVATE FUZZ_DESKTOP_BSK=1)
