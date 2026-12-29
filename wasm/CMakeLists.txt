# CMakeLists.txt for BespokeSynth WASM build with WebGPU and SDL2 audio
# This file configures the Emscripten build for WebAssembly target

cmake_minimum_required(VERSION 3.16)

project(BespokeSynthWASM VERSION 1.0.0 LANGUAGES C CXX)

# Ensure we're building with Emscripten
if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "This CMakeLists.txt is intended for Emscripten builds only. Use emcmake cmake to configure.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Define source directories FIRST (before include_directories that use them)
set(BESPOKE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../Source")
set(BESPOKE_LIBS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../libs")
set(BESPOKE_WASM_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

# --- CRITICAL FIX START ---

# 1. Force Emscripten to make SDL2 available
# SDL2 is unconditional: SDL2AudioBackend is always compiled (the audio fallback
# without cross-origin isolation), and so are both renderers (WebGPU with a
# runtime WebGL2 fallback). There are no backend on/off build options.
add_compile_options(
    "-sUSE_SDL=2"
    "-Wno-deprecated-literal-operator"  # Suppress JUCE warnings
    "-Wno-#pragma-messages"              # Suppress Projucer warnings
)

# 2. Linker options
# WebGL2Context/WebGL2Renderer are always compiled as the selectable fallback.
# NOTE: -sENVIRONMENT=web is intentionally NOT set here (directory-wide) — it
# would also apply to BespokeSynthWASM_test, which `npm run test:unit` runs
# under Node. It's added to BespokeSynthWASM's own EMSCRIPTEN_LINK_FLAGS below.
# ALLOW_MEMORY_GROWTH is set here only (both targets inherit it); the browser
# target caps it with MAXIMUM_MEMORY in EMSCRIPTEN_LINK_FLAGS below.
add_link_options(
    "-sALLOW_MEMORY_GROWTH=1"
    "-sMIN_WEBGL_VERSION=2"
    "-sMAX_WEBGL_VERSION=2"
)

# JUCE Configuration (Fixes "No global header" error)
add_compile_definitions(
    JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_USE_PTHREAD=0
    DONT_SET_USING_JUCE_NAMESPACE=1
)

# Include Paths. Everything outside wasm/ is SYSTEM, so the warnings enabled for
# wasm/src (below) report our code, not JUCE or the desktop Source/ headers.
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/include")
include_directories(SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/../Source")
include_directories(SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/../libs/JUCE/modules")
include_directories(SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/../libs/JUCE/include")
include_directories(SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/../libs/nanovg/src") # NanoVG
include_directories(SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/../libs")             # For 'leathers'
include_directories(SYSTEM "${BESPOKE_LIBS_DIR}/leathers")                      # ensure nested leathers headers are visible
include_directories(SYSTEM "${BESPOKE_LIBS_DIR}/nanovg")                        # allow includes like "nanovg/nanovg.h"
include_directories(SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/../libs/nanovg_fix")
include_directories(SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pffft")    # vendored FFT (dsp/Fft.cpp)
include_directories(SYSTEM "${BESPOKE_LIBS_DIR}/freeverb/freeverb")          # revmodel.hpp (reverb adapter)

# Note: WebGPU headers are provided by Emscripten's emdawnwebgpu port
# They are automatically included when using --use-port=emdawnwebgpu
# Include path: <webgpu/webgpu.h>

# WASM-specific options. No pthreads: audio runs in an AudioWorklet (docs/wasm-audio.md).
option(BESPOKE_WASM_ASYNCIFY "Enable Asyncify support (off unless an async C++ stack is required)" OFF)
option(BESPOKE_WASM_LTO "Link-time optimization for the Release flavor (slow link; disable for quick CI iteration)" ON)
option(BESPOKE_WASM_CLOSURE "Minify the Release JS glue with Closure (--closure=1)" ON)
option(BESPOKE_WASM_SIMD "Compile with -msimd128 and enable wasm_simd128.h DSP kernels (scalar fallback when OFF)" ON)
option(BESPOKE_WASM_UI_OS "Release: compile bespoke_ui (canvas, panels, fonts) with -Os" ON)
option(BESPOKE_WASM_RENDER_TESTS "Compile the ?renderTest=1 / =2 / =3 regression scenes (src/test_scenes)" ON)
option(BESPOKE_WASM_SANITIZERS "Enable address and undefined behavior sanitizers" OFF)
set(BESPOKE_WASM_BUILD_FLAVOR "Release" CACHE STRING "Release, Debug, or Profile WASM build")
set_property(CACHE BESPOKE_WASM_BUILD_FLAVOR PROPERTY STRINGS Release Debug Profile)

if(NOT BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Release" AND
   NOT BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Debug" AND
   NOT BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Profile")
    message(FATAL_ERROR "BESPOKE_WASM_BUILD_FLAVOR must be Release, Debug, or Profile")
endif()

message(STATUS "Building BespokeSynth for WebAssembly")
message(STATUS "  Asyncify: ${BESPOKE_WASM_ASYNCIFY}")
message(STATUS "  LTO (Release only): ${BESPOKE_WASM_LTO}")
message(STATUS "  SIMD128: ${BESPOKE_WASM_SIMD}")
message(STATUS "  Build flavor: ${BESPOKE_WASM_BUILD_FLAVOR}")

# Optimization, assertions and debug info come from BESPOKE_WASM_BUILD_FLAVOR alone.
# CMake's per-configuration defaults would add a second -O3, and give Profile the
# Release type's -DNDEBUG plus the target's -g.
foreach(lang C CXX)
    foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL PROFILE)
        set(CMAKE_${lang}_FLAGS_${config} "")
    endforeach()
endforeach()
foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL PROFILE)
    set(CMAKE_EXE_LINKER_FLAGS_${config} "")
endforeach()

# Shared compilation settings; link options remain target-specific.
add_library(bespoke_wasm_compile_flags INTERFACE)
if(BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Debug")
    target_compile_options(bespoke_wasm_compile_flags INTERFACE -O0 -g)
    set(BESPOKE_WASM_FLAVOR_LINK_FLAGS "-O0" "-g" "-sASSERTIONS=2")
    # SAFE_HEAP and ASan both instrument memory accesses and cannot be combined.
    if(NOT BESPOKE_WASM_SANITIZERS)
        list(APPEND BESPOKE_WASM_FLAVOR_LINK_FLAGS "-sSAFE_HEAP=1")
    endif()
elseif(BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Profile")
    # Release-like code with readable function names in profiles and stacks.
    target_compile_options(bespoke_wasm_compile_flags INTERFACE -O2)
    target_compile_definitions(bespoke_wasm_compile_flags INTERFACE NDEBUG)
    set(BESPOKE_WASM_FLAVOR_LINK_FLAGS "-O2" "--profiling-funcs" "-sASSERTIONS=0")
else()
    # The panels and the canvas draw a few widgets a frame; the engine and the renderer stay -O3.
    target_compile_options(bespoke_wasm_compile_flags INTERFACE
        $<IF:$<BOOL:$<TARGET_PROPERTY:BESPOKE_OPTIMIZE_FOR_SIZE>>,-Os,-O3>)
    target_compile_definitions(bespoke_wasm_compile_flags INTERFACE NDEBUG)
    # The symbol map turns wasm-function[N] in crash reports back into names.
    set(BESPOKE_WASM_FLAVOR_LINK_FLAGS "-O3" "-sASSERTIONS=0" "--emit-symbol-map")
    if(BESPOKE_WASM_LTO)
        list(APPEND BESPOKE_WASM_FLAVOR_LINK_FLAGS "-flto")
    endif()
    # Closure renames every JS property it sees with dot access. EM_JS code reads host
    # hooks as window['__bespoke_...'] and Module['bespokeAudioRemote'] for that reason;
    # the TS shell only touches exported functions and EXPORTED_RUNTIME_METHODS.
    if(BESPOKE_WASM_CLOSURE)
        list(APPEND BESPOKE_WASM_FLAVOR_LINK_FLAGS "--closure=1")
    endif()
endif()

if(BESPOKE_WASM_SIMD)
    target_compile_options(bespoke_wasm_compile_flags INTERFACE -msimd128)
    target_compile_definitions(bespoke_wasm_compile_flags INTERFACE BESPOKE_WASM_SIMD=1)
endif()
if(BESPOKE_WASM_SANITIZERS)
    target_compile_options(bespoke_wasm_compile_flags INTERFACE -fsanitize=address,undefined -fno-sanitize-recover=all)
    target_link_options(bespoke_wasm_compile_flags INTERFACE -fsanitize=address,undefined -fno-sanitize-recover=all)
endif()

# Native wasm exceptions are only used by TuningTable.cpp (see below). Pin the
# legacy encoding: a future emcc default flip to exnref would break older Safari.
set(BESPOKE_WASM_EH_FLAGS "-fwasm-exceptions" "-sWASM_LEGACY_EXCEPTIONS=1")

# Warnings, as errors, for our own code only (wasm/src), not JUCE or the desktop Source/ files.
# Clang's -Wconversion includes -Wsign-conversion, which flags every size_t/int index
# (~180 sites) without catching real bugs here; the int<->float and narrowing checks stay on.
set(BESPOKE_WASM_WARNING_FLAGS -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -Werror)

# Each adapter is one header + one source + one line here.
set(BESPOKE_WASM_ADAPTER_SOURCES
    ${BESPOKE_WASM_DIR}/src/adapters/OscillatorModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/GainModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/OutputModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/FilterModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/LfoModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/AdsrModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/DelayModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoiseModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/StepSequencerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/TransportModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/ScaleModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/ReverbModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/SamplerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/LooperModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/PulseToNoteModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/MixerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/CompressorModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/ChorusModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/WaveshaperModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/ClockDividerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/DrumSeqModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/ScriptModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/InputModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/EqModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/ChorderModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/ArpeggiatorModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoteFilterModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoteRouterModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/PannerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/BitcrushModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/DistortionModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/PingPongDelayModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/StereoWidthModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/SendModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/CapoModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoteChanceModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/PitchBenderModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/EnvelopeModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/RamperModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/ExpressionCvAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/PressureToCvModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/SlideToCvModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/FmSynthModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/KarplusStrongModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/SeaOfGrainModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/CommentModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/VocoderModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoteSequencerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoteHumanizerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoteDelayerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoteLatchModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoteStrummerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/VelocityScalerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/UnstablePitchModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/EuclideanSequencerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/CircleSequencerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/PolyrhythmsModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoteClipModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoteClipRecorder.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/NoteLooperModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/M185SequencerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/SliderSequencerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/PlaySequencerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/MultitapDelayModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/MultibandCompressorModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/DrumSynthModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/SingleOscillatorModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/AudioMeterModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/WaveformViewerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/SpectralDisplayModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/LissajousModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/KeyboardDisplayModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/ChordDisplayerModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/SnapshotsModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/adapters/MacroModuleAdapter.cpp
    ${BESPOKE_WASM_DIR}/src/ScriptNoteQueue.cpp
    ${BESPOKE_WASM_DIR}/src/BundledKit.cpp
    ${BESPOKE_WASM_DIR}/src/SampleSource.cpp
    # Public-domain Freeverb (reverb adapter), BSD-licensed PFFFT (vocoder and the CPU
    # analyzer, via dsp/Fft.h).
    ${BESPOKE_WASM_DIR}/third_party/pffft/pffft.c
    ${BESPOKE_LIBS_DIR}/freeverb/src/allpass.cpp
    ${BESPOKE_LIBS_DIR}/freeverb/src/comb.cpp
    ${BESPOKE_LIBS_DIR}/freeverb/src/revmodel.cpp
)

# DSP: the graph engine and everything it runs, shared by all three targets. No UI code:
# the AudioWorklet engine is this plus AudioWorkletEngine.cpp. Target-specific macros
# (BESPOKE_WASM_RT_ASSERT / _RT_COUNT) only reach AudioRtGuard.cpp, RtAllocGuard.cpp and
# AudioWorkletEngine.cpp, which each target compiles itself.
set(BESPOKE_WASM_DSP_SOURCES
    ${BESPOKE_WASM_ADAPTER_SOURCES}
    ${BESPOKE_WASM_DIR}/src/dsp/Fft.cpp
    ${BESPOKE_WASM_DIR}/src/AudioProcessPlan.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphEngine.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphEngineParams.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphScheduler.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphEvents.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphNodes.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphModulation.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphScenes.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphFeedback.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphLatency.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphSignalTaps.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphStems.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphTaps.cpp
    ${BESPOKE_WASM_DIR}/src/AudioGraphSnapshotCodec.cpp
    ${BESPOKE_WASM_DIR}/src/NoteClip.cpp
    ${BESPOKE_WASM_DIR}/src/WasmParams.cpp
    ${BESPOKE_WASM_DIR}/src/AudioHealth.cpp
    ${BESPOKE_WASM_DIR}/src/SampleBuffer.cpp
    ${BESPOKE_WASM_DIR}/src/SampleStore.cpp
    ${BESPOKE_WASM_DIR}/src/InputAudioBus.cpp
    ${BESPOKE_WASM_DIR}/src/LooperArena.cpp
    ${BESPOKE_WASM_DIR}/src/ResourceLifetime.cpp
    ${BESPOKE_WASM_DIR}/src/WasmModuleAdapterRegistry.cpp
    ${BESPOKE_WASM_DIR}/src/TuningTable.cpp
    ${BESPOKE_SOURCE_DIR}/BiquadFilter.cpp
    ${BESPOKE_SOURCE_DIR}/Oscillator.cpp
    ${BESPOKE_SOURCE_DIR}/PerlinNoise.cpp
)

# UI: modules on the canvas, their panels, the canvas itself, patch JSON and the 2D
# geometry both renderers draw with. Shared by the app and the unit tests.
set(BESPOKE_WASM_UI_SOURCES
    ${BESPOKE_WASM_DIR}/src/Module.cpp
    ${BESPOKE_WASM_DIR}/src/PlaceholderModule.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleFactory.cpp
    ${BESPOKE_WASM_DIR}/src/UiModuleFactories.cpp
    ${BESPOKE_WASM_DIR}/src/SliderPanelModule.cpp
    ${BESPOKE_WASM_DIR}/src/SamplePanelModule.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvas.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasRender.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasInput.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasSnapshot.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasClips.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasPianoRoll.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasScenes.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasPerformance.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasLive.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasModulation.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasUndo.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasMidi.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasTransport.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasSpawnMenu.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasEdit.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleCanvasHelpers.cpp
    ${BESPOKE_WASM_DIR}/src/ModuleHelp.cpp
    ${BESPOKE_WASM_DIR}/src/DesktopSavestate.cpp
    ${BESPOKE_WASM_DIR}/src/NoteClipText.cpp
    ${BESPOKE_WASM_DIR}/src/PianoRoll.cpp
    ${BESPOKE_WASM_DIR}/src/PianoRollInput.cpp
    ${BESPOKE_WASM_DIR}/src/PianoRollRender.cpp
    ${BESPOKE_WASM_DIR}/src/WasmPatchState.cpp
    ${BESPOKE_WASM_DIR}/src/PixelFont.cpp
    ${BESPOKE_WASM_DIR}/src/SdfFont.cpp
    ${BESPOKE_WASM_DIR}/src/Theme.cpp
    ${BESPOKE_WASM_DIR}/src/WidgetPainter.cpp
    ${BESPOKE_WASM_DIR}/src/BatchedRenderer2D.cpp
    ${BESPOKE_WASM_DIR}/src/modules/OscillatorModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/GainModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/OutputModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/FilterModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/LFOModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/AdsrModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/DelayModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/NoiseModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/StepSequencerModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/TransportModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/ScaleModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/SamplerModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/LooperModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/PulseToNoteModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/ScriptModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/CommentModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/NoteSequencerModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/SequencerPanels.cpp
    ${BESPOKE_WASM_DIR}/src/modules/NoteClipModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/SnapshotsModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/DrumSynthModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/VisualizerPanels.cpp
    ${BESPOKE_WASM_DIR}/src/modules/DrumSeqModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/ReverbModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/InputModule.cpp
    ${BESPOKE_WASM_DIR}/src/modules/EqModule.cpp
)

# Collect WASM-specific sources
set(WASM_SOURCES
    ${BESPOKE_WASM_DIR}/src/WasmMain.cpp
    ${BESPOKE_WASM_DIR}/src/WebGPUContext.cpp
    ${BESPOKE_WASM_DIR}/src/GpuPassTimer.cpp
    ${BESPOKE_WASM_DIR}/src/WebGPURenderer.cpp
    ${BESPOKE_WASM_DIR}/src/WebGPURendererPipelines.cpp
    ${BESPOKE_WASM_DIR}/src/WebGL2Context.cpp
    ${BESPOKE_WASM_DIR}/src/WebGL2Renderer.cpp
    ${BESPOKE_WASM_DIR}/src/Render2DShaders.cpp
    ${BESPOKE_WASM_DIR}/src/SDL2AudioBackend.cpp
    ${BESPOKE_WASM_DIR}/src/AudioAnalysis.cpp
    ${BESPOKE_WASM_DIR}/src/AudioRemote.cpp
    ${BESPOKE_WASM_DIR}/src/WasmAudioEngine.cpp
    ${BESPOKE_WASM_DIR}/src/AudioRtGuard.cpp
    ${BESPOKE_WASM_DIR}/src/OfflineRender.cpp
    ${BESPOKE_WASM_DIR}/src/WasmInputRouter.cpp
    ${BESPOKE_WASM_DIR}/src/WasmRuntimeState.cpp
    ${BESPOKE_WASM_DIR}/src/WasmBridgeInit.cpp
    ${BESPOKE_WASM_DIR}/src/WasmBridgeRender.cpp
    ${BESPOKE_WASM_DIR}/src/WasmBridgeAudio.cpp
    ${BESPOKE_WASM_DIR}/src/WasmBridgePatch.cpp
    ${BESPOKE_WASM_DIR}/src/WasmBridgeInput.cpp
    ${BESPOKE_WASM_DIR}/src/WasmBridgeLive.cpp
    ${BESPOKE_WASM_DIR}/src/WasmBridgePerformance.cpp
    $<$<BOOL:${BESPOKE_WASM_RENDER_TESTS}>:${BESPOKE_WASM_DIR}/src/test_scenes/RenderTestScenes.cpp>

    # --- JUCE module wrappers ---
    # WASM audio/core only. juce_graphics / juce_events are not compiled: nothing
    # under wasm/src includes them. CORE (OpenFrameworksPort, Scale, SynthGlobals)
    # still parse GUI/OpenGL headers; LTO should GC unused symbols. Required:
    # juce_core, juce_audio_basics. juce_data_structures is kept while CORE still
    # pulls those headers transitively. juce_colour_stub.cpp satisfies juce::Colour
    # without compiling juce_graphics.cpp.
    ${BESPOKE_LIBS_DIR}/JUCE/modules/juce_core/juce_core.cpp
    ${BESPOKE_LIBS_DIR}/JUCE/modules/juce_audio_basics/juce_audio_basics.cpp
    ${BESPOKE_LIBS_DIR}/JUCE/modules/juce_data_structures/juce_data_structures.cpp
    ${BESPOKE_WASM_DIR}/src/juce_colour_stub.cpp
)

# Collect core synth sources (subset for WASM - audio processing core)
# Note: Full source integration would require significant porting work
set(CORE_SOURCES
    # Core audio processing
    ${BESPOKE_SOURCE_DIR}/SynthGlobals.cpp
    ${BESPOKE_SOURCE_DIR}/OpenFrameworksPort.cpp
    ${BESPOKE_SOURCE_DIR}/ChannelBuffer.cpp
    ${BESPOKE_SOURCE_DIR}/RollingBuffer.cpp
    ${BESPOKE_SOURCE_DIR}/ADSR.cpp
    ${BESPOKE_SOURCE_DIR}/LFO.cpp
    ${BESPOKE_SOURCE_DIR}/Scale.cpp
    ${BESPOKE_SOURCE_DIR}/Transport.cpp
    ${BESPOKE_SOURCE_DIR}/MathUtils.cpp
    ${BESPOKE_SOURCE_DIR}/Ramp.cpp
    ${BESPOKE_SOURCE_DIR}/PeakTracker.cpp
    ${BESPOKE_SOURCE_DIR}/JumpBlender.cpp
    ${BESPOKE_SOURCE_DIR}/Curve.cpp
    ${BESPOKE_SOURCE_DIR}/FileStream.cpp
    ${BESPOKE_SOURCE_DIR}/ModulationChain.cpp
)

# WGSL shaders live in wasm/shaders/*.wgsl and are embedded as string constants
# at build time (WebGPURendererPipelines.cpp includes the generated header).
set(BESPOKE_WASM_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
set(BESPOKE_WASM_WGSL_HEADER "${BESPOKE_WASM_GENERATED_DIR}/BespokeWasm/generated/WgslSources.inc")
set(BESPOKE_WASM_WGSL_SHADERS
    "kRender2DWgsl=${BESPOKE_WASM_DIR}/shaders/render2d.wgsl"
    "kAnalyzerFftWgsl=${BESPOKE_WASM_DIR}/shaders/analyzer_fft.wgsl"
)
set(BESPOKE_WASM_WGSL_FILES
    ${BESPOKE_WASM_DIR}/shaders/render2d.wgsl
    ${BESPOKE_WASM_DIR}/shaders/analyzer_fft.wgsl
)
add_custom_command(
    OUTPUT ${BESPOKE_WASM_WGSL_HEADER}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${BESPOKE_WASM_GENERATED_DIR}/BespokeWasm/generated
    COMMAND ${CMAKE_COMMAND}
        -DOUTPUT=${BESPOKE_WASM_WGSL_HEADER}
        "-DSHADERS=${BESPOKE_WASM_WGSL_SHADERS}"
        -P ${BESPOKE_WASM_DIR}/../scripts/embed_shaders.cmake
    DEPENDS ${BESPOKE_WASM_WGSL_FILES} ${BESPOKE_WASM_DIR}/../scripts/embed_shaders.cmake
    COMMENT "Embedding WGSL shaders"
    VERBATIM
)

# WebGL2 runs GLSL ES 3.00 generated from the WGSL by tools/wgsl_to_glsl (npm run gen:glsl).
# The generated files are checked in under wasm/shaders/glsl, so the build never needs the
# translator; CI regenerates them and fails on a diff (npm run test:glsl).
set(BESPOKE_WASM_GLSL_DIR "${BESPOKE_WASM_DIR}/shaders/glsl")
set(BESPOKE_WASM_GLSL_HEADER "${BESPOKE_WASM_GENERATED_DIR}/BespokeWasm/generated/GlslSources.inc")
file(GLOB BESPOKE_WASM_GLSL_FILES CONFIGURE_DEPENDS
    "${BESPOKE_WASM_GLSL_DIR}/*.vert" "${BESPOKE_WASM_GLSL_DIR}/*.frag")
add_custom_command(
    OUTPUT ${BESPOKE_WASM_GLSL_HEADER}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${BESPOKE_WASM_GENERATED_DIR}/BespokeWasm/generated
    COMMAND ${CMAKE_COMMAND}
        -DOUTPUT=${BESPOKE_WASM_GLSL_HEADER}
        -DGLSL_DIR=${BESPOKE_WASM_GLSL_DIR}
        -P ${BESPOKE_WASM_DIR}/../scripts/embed_shaders.cmake
    DEPENDS ${BESPOKE_WASM_GLSL_FILES} ${BESPOKE_WASM_GLSL_DIR}/GlslReflection.inc
        ${BESPOKE_WASM_DIR}/../scripts/embed_shaders.cmake
    COMMENT "Embedding generated GLSL shaders"
    VERBATIM
)

# Both libraries are OBJECT libraries: adapters register themselves from static initializers,
# which a static archive would drop. Compiled once, linked into every target that lists them.
foreach(lib bespoke_dsp bespoke_ui)
    if(lib STREQUAL "bespoke_dsp")
        add_library(${lib} OBJECT ${BESPOKE_WASM_DSP_SOURCES})
    else()
        add_library(${lib} OBJECT ${BESPOKE_WASM_UI_SOURCES})
    endif()
    target_include_directories(${lib} PRIVATE
        ${BESPOKE_WASM_DIR}/src ${BESPOKE_WASM_DIR}/third_party/dr_libs)
    target_compile_definitions(${lib} PRIVATE BESPOKE_WASM=1)
    target_link_libraries(${lib} PRIVATE bespoke_wasm_compile_flags)
    if(lib STREQUAL "bespoke_ui")
        set_target_properties(${lib} PROPERTIES BESPOKE_OPTIMIZE_FOR_SIZE ${BESPOKE_WASM_UI_OS})
    endif()
    if(BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Release" AND BESPOKE_WASM_LTO)
        target_compile_options(${lib} PRIVATE -flto)
    endif()
endforeach()

# Create the main WASM executable
add_executable(BespokeSynthWASM
    ${WASM_SOURCES}
    ${CORE_SOURCES}
    ${BESPOKE_WASM_WGSL_HEADER}
    ${BESPOKE_WASM_GLSL_HEADER}
)
target_link_libraries(BespokeSynthWASM PRIVATE bespoke_wasm_compile_flags bespoke_dsp bespoke_ui)

# Only paths not already covered by the global include_directories() calls
# above (wasm/include, ../Source, ../libs, ../libs/nanovg[/src], ../libs/leathers)
# belong here — duplicating them just repeats identical -I flags on every TU.
target_include_directories(BespokeSynthWASM PRIVATE
    ${BESPOKE_WASM_DIR}/src
    ${BESPOKE_WASM_GENERATED_DIR}
    ${BESPOKE_WASM_DIR}/third_party/dr_libs
    ${BESPOKE_LIBS_DIR}/json/jsoncpp/include
)

# WASM compile definitions
target_compile_definitions(BespokeSynthWASM PRIVATE
    BESPOKE_WASM=1
    $<$<BOOL:${BESPOKE_WASM_RENDER_TESTS}>:BESPOKE_WASM_RENDER_TESTS=1>
)

# Debug: heap calls and RtMutex locks inside the audio path are counted (health JSON, the
# engine's status block) rather than fatal as in the unit tests (BESPOKE_WASM_RT_ASSERT).
if(BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Debug")
    target_sources(BespokeSynthWASM PRIVATE ${BESPOKE_WASM_DIR}/src/RtAllocGuard.cpp)
    target_compile_definitions(BespokeSynthWASM PRIVATE BESPOKE_WASM_RT_COUNT=1)
endif()

if(BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Profile")
    target_compile_definitions(BespokeSynthWASM PRIVATE BESPOKE_WASM_FRAME_INSTRUMENTATION=1)
elseif(BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Release" AND BESPOKE_WASM_LTO)
    # -flto enables cross-TU inlining/dead-code elimination at link time; only
    # worth its extra build time for the optimized production build.
    target_compile_options(BespokeSynthWASM PRIVATE -flto)
endif()

# WASM SIMD (fixed-width 128-bit). Supported by every browser that ships
# AudioWorklet + SharedArrayBuffer; Safari < 16.4 cannot instantiate the module.
# BESPOKE_WASM_SIMD=1 selects the wasm_simd128.h kernels in DspSimd.h.
# Scala parsing (libs/tuning-library) reports bad user files by throwing
# Tunings::TuningError. Only TuningTable.cpp catches, so only it pays for native
# wasm exception handling; both targets must link the wasm-EH runtime.
set_property(SOURCE ${BESPOKE_WASM_DIR}/src/TuningTable.cpp APPEND PROPERTY COMPILE_OPTIONS ${BESPOKE_WASM_EH_FLAGS})
target_link_options(BespokeSynthWASM PRIVATE ${BESPOKE_WASM_EH_FLAGS})

# PFFFT's SSE1 path compiles to wasm SIMD128 through Emscripten's xmmintrin.h; scalar otherwise.
if(BESPOKE_WASM_SIMD)
    set_property(SOURCE ${BESPOKE_WASM_DIR}/third_party/pffft/pffft.c APPEND PROPERTY COMPILE_OPTIONS -msse)
endif()

# Source properties are per directory, so this covers every target that compiles them.
set(BESPOKE_WASM_OWN_SOURCES ${WASM_SOURCES} ${BESPOKE_WASM_DSP_SOURCES} ${BESPOKE_WASM_UI_SOURCES})
list(FILTER BESPOKE_WASM_OWN_SOURCES INCLUDE REGEX "^${BESPOKE_WASM_DIR}/src/")
# The sources listed elsewhere: per flavor, per target, or behind a generator expression.
list(APPEND BESPOKE_WASM_OWN_SOURCES
    ${BESPOKE_WASM_DIR}/src/AudioWorkletEngine.cpp
    ${BESPOKE_WASM_DIR}/src/AudioSynthGlobals.cpp
    ${BESPOKE_WASM_DIR}/src/RtAllocGuard.cpp
    ${BESPOKE_WASM_DIR}/src/test_scenes/RenderTestScenes.cpp)
set_property(SOURCE ${BESPOKE_WASM_OWN_SOURCES} APPEND PROPERTY COMPILE_OPTIONS ${BESPOKE_WASM_WARNING_FLAGS})

# Build EXPORTED_FUNCTIONS from wasm/exports.txt (single manifest; see scripts/check-wasm-exports.sh).
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${BESPOKE_WASM_DIR}/exports.txt" "${BESPOKE_WASM_DIR}/exports_audio.txt")
set(BESPOKE_WASM_EXPORT_SYMBOLS "")
if(EXISTS "${BESPOKE_WASM_DIR}/exports.txt")
    file(STRINGS "${BESPOKE_WASM_DIR}/exports.txt" BESPOKE_WASM_EXPORT_LINES)
    foreach(line IN LISTS BESPOKE_WASM_EXPORT_LINES)
        string(STRIP "${line}" line)
        if(line STREQUAL "" OR line MATCHES "^#")
            continue()
        endif()
        list(APPEND BESPOKE_WASM_EXPORT_SYMBOLS "_${line}")
    endforeach()
else()
    message(FATAL_ERROR "Missing ${BESPOKE_WASM_DIR}/exports.txt")
endif()
list(JOIN BESPOKE_WASM_EXPORT_SYMBOLS "','" BESPOKE_WASM_EXPORTED_FUNCTIONS_JOINED)
set(BESPOKE_WASM_EXPORTED_FUNCTIONS "'${BESPOKE_WASM_EXPORTED_FUNCTIONS_JOINED}'")

# Emscripten linker flags
set(EMSCRIPTEN_LINK_FLAGS
    "-sINVOKE_RUN=0"
    "-sENVIRONMENT=web" # Browser-only deliverable; trims Node/worker glue from the JS runtime.
    "-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','UTF8ToString','stringToNewUTF8','stringToUTF8','lengthBytesUTF8','HEAPF32','HEAPU8','HEAP8','wasmMemory']"
    "-sEXPORTED_FUNCTIONS=[${BESPOKE_WASM_EXPORTED_FUNCTIONS}]"
    # The .wasm is under 2 MB (budget: size-budget.json) and the preload bundle
    # under 1 MB; 32MB covers static init and the canonical patch graph (peak
    # heap is heapBytes in the audio health HUD). add_link_options() above lets
    # sample-heavy patches grow past it; a growth step detaches HEAP views, which
    # the TS host re-reads after calls.
    "-sINITIAL_MEMORY=33554432"  # 32MB initial
    # Growth is capped so a runaway patch fails its allocation instead of
    # taking the tab's whole address space. 2GiB is also the largest heap where
    # heap pointers stay below 2^31, so the TS host's `ptr >> 2` view indexing
    # cannot go negative.
    "-sMAXIMUM_MEMORY=2147483648"
    "-sSTACK_SIZE=1048576"  # 1MB stack
    "--shell-file=${BESPOKE_WASM_DIR}/shell.html"
    "--preload-file=${BESPOKE_WASM_DIR}/resource-pack@/resource"
    "-sMODULARIZE=1"
    "-sEXPORT_NAME='createBespokeSynth'"
    # Measured one by one; sizes in docs/wasm/module-porting.md.
    "-sEVAL_CTORS=1"
    "-sTEXTDECODER=2" # Every browser with WebGL2 has TextDecoder (an AudioWorklet does not).
    "-sGL_TRACK_ERRORS=0"
    "-sGL_SUPPORT_AUTOMATIC_ENABLE_EXTENSIONS=0" # WebGL2Context asks for none.
    # What src/app/wasmLoader.ts and shell.html pass to the factory. Closure drops the rest.
    "-sINCOMING_MODULE_JS_API=['canvas','locateFile','onRuntimeInitialized','postRun','preRun','print','printErr','setStatus']"
)

# For the UI thread only: the AudioWorklet engine keeps dlmalloc, and ASan brings its own.
if(NOT BESPOKE_WASM_SANITIZERS)
    list(APPEND EMSCRIPTEN_LINK_FLAGS "-sMALLOC=emmalloc")
endif()

# WebGPU initialization is callback-driven and no source uses emscripten_sleep(),
# so Asyncify is opt-in rather than a production binary-size cost.
if(BESPOKE_WASM_ASYNCIFY)
    list(APPEND EMSCRIPTEN_LINK_FLAGS
        "-sASYNCIFY=1"
        "-sASYNCIFY_STACK_SIZE=2097152"
    )
endif()

list(APPEND EMSCRIPTEN_LINK_FLAGS ${BESPOKE_WASM_FLAVOR_LINK_FLAGS})
if(BESPOKE_WASM_SIMD)
    list(APPEND EMSCRIPTEN_LINK_FLAGS "-msimd128")
endif()

# WebGPU headers and bindings (emdawnwebgpu port) and SDL2 audio.
target_compile_options(BespokeSynthWASM PRIVATE "SHELL:--use-port=emdawnwebgpu")
list(APPEND EMSCRIPTEN_LINK_FLAGS "--use-port=emdawnwebgpu" "-sUSE_SDL=2")

target_link_options(BespokeSynthWASM PRIVATE ${EMSCRIPTEN_LINK_FLAGS})

# --preload-file packages resource-pack/ at link time; relink when it changes
# (e.g. a re-baked fonts/ui_font.bsdf) so BespokeSynthWASM.data never goes stale.
file(GLOB_RECURSE BESPOKE_WASM_RESOURCE_PACK_FILES CONFIGURE_DEPENDS "${BESPOKE_WASM_DIR}/resource-pack/*")

set_target_properties(BespokeSynthWASM PROPERTIES
    SUFFIX ".html"
    LINK_DEPENDS "${BESPOKE_WASM_RESOURCE_PACK_FILES};${BESPOKE_WASM_DIR}/shell.html"
)

# The resource pack ships only inside BespokeSynthWASM.data (--preload-file).

# --- AudioWorklet engine module (Option A, docs/wasm-audio.md) ---------------
# A second, DSP-only link of the same adapters, instantiated inside the
# AudioWorklet so processBlock never runs on the main thread. No Dawn, no
# WebGL, no SDL, no preload bundle: the worklet has no fetch, so the host
# compiles the .wasm on the main thread and hands it over in processorOptions.
# The UI module keeps its own engine for the SDL2 path, the SAB-ring fallback,
# and offline bounce. Adapters are DSP only (their canvas UI lives in bespoke_ui),
# so this links no Module, font, painter or panel code.
set(BESPOKE_WASM_AUDIO_SOURCES
    ${BESPOKE_WASM_DIR}/src/AudioWorkletEngine.cpp
    ${BESPOKE_WASM_DIR}/src/AudioRtGuard.cpp
    ${BESPOKE_WASM_DIR}/src/AudioSynthGlobals.cpp
)

add_executable(BespokeSynthWASM_audio ${BESPOKE_WASM_AUDIO_SOURCES})
target_link_libraries(BespokeSynthWASM_audio PRIVATE bespoke_wasm_compile_flags bespoke_dsp)

target_include_directories(BespokeSynthWASM_audio PRIVATE
    ${BESPOKE_WASM_DIR}/src
    ${BESPOKE_WASM_DIR}/third_party/dr_libs
)

target_compile_definitions(BespokeSynthWASM_audio PRIVATE BESPOKE_WASM=1 BESPOKE_WASM_AUDIO_ONLY=1)
if(BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Debug")
    # As for the app; also aborts if blocks ever render outside AudioWorkletGlobalScope.
    target_sources(BespokeSynthWASM_audio PRIVATE ${BESPOKE_WASM_DIR}/src/RtAllocGuard.cpp)
    target_compile_definitions(BespokeSynthWASM_audio PRIVATE BESPOKE_WASM_RT_COUNT=1)
endif()

if(BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Release" AND BESPOKE_WASM_LTO)
    target_compile_options(BespokeSynthWASM_audio PRIVATE -flto)
endif()
target_link_options(BespokeSynthWASM_audio PRIVATE ${BESPOKE_WASM_EH_FLAGS})

set(BESPOKE_WASM_AUDIO_EXPORT_SYMBOLS "")
file(STRINGS "${BESPOKE_WASM_DIR}/exports_audio.txt" BESPOKE_WASM_AUDIO_EXPORT_LINES)
foreach(line IN LISTS BESPOKE_WASM_AUDIO_EXPORT_LINES)
    string(STRIP "${line}" line)
    if(line STREQUAL "" OR line MATCHES "^#")
        continue()
    endif()
    list(APPEND BESPOKE_WASM_AUDIO_EXPORT_SYMBOLS "_${line}")
endforeach()
list(JOIN BESPOKE_WASM_AUDIO_EXPORT_SYMBOLS "','" BESPOKE_WASM_AUDIO_EXPORTED_FUNCTIONS_JOINED)

set(BESPOKE_WASM_AUDIO_PROCESSOR_JS "${BESPOKE_WASM_DIR}/audio_worklet/engineProcessor.js")
set(BESPOKE_WASM_AUDIO_LINK_FLAGS
    # AudioWorkletGlobalScope: no fetch, window or WorkerGlobalScope (Emscripten >= 4.0.23).
    "-sENVIRONMENT=worklet"
    "-sMODULARIZE=1"
    "-sEXPORT_NAME='createBespokeAudioEngine'"
    "-sEXPORTED_RUNTIME_METHODS=['HEAPF32','HEAPU8','HEAP8','UTF8ToString']"
    "-sEXPORTED_FUNCTIONS=['${BESPOKE_WASM_AUDIO_EXPORTED_FUNCTIONS_JOINED}']"
    # Engine arenas plus loopers and delay lines; samples copied in grow it.
    "-sINITIAL_MEMORY=33554432"
    "-sMAXIMUM_MEMORY=2147483648"
    "-sSTACK_SIZE=262144"
    # A worklet-only ENVIRONMENT marks every MIN_*_VERSION unsupported, so emcc
    # would assume Memory.toResizableBuffer (Chrome 144, Safari 26.2). Keep the
    # main module's browser floor; the processor re-views the heap on growth.
    "-sGROWABLE_ARRAYBUFFERS=0"
    # The processor class is appended to the glue so one addModule() loads both.
    "--extern-post-js=${BESPOKE_WASM_AUDIO_PROCESSOR_JS}"
)
list(APPEND BESPOKE_WASM_AUDIO_LINK_FLAGS ${BESPOKE_WASM_FLAVOR_LINK_FLAGS})
if(BESPOKE_WASM_SIMD)
    list(APPEND BESPOKE_WASM_AUDIO_LINK_FLAGS "-msimd128")
endif()
target_link_options(BespokeSynthWASM_audio PRIVATE ${BESPOKE_WASM_AUDIO_LINK_FLAGS})

set_target_properties(BespokeSynthWASM_audio PROPERTIES
    SUFFIX ".js"
    LINK_DEPENDS "${BESPOKE_WASM_AUDIO_PROCESSOR_JS};${BESPOKE_WASM_DIR}/exports_audio.txt"
)

file(GLOB BESPOKE_WASM_GOLDEN_FILES CONFIGURE_DEPENDS ${BESPOKE_WASM_DIR}/tests/golden/*)

# Create a simple test target
add_executable(BespokeSynthWASM_test
    ${BESPOKE_WASM_DIR}/tests/test_main.cpp
    ${BESPOKE_WASM_DIR}/tests/test_basic.cpp
    ${BESPOKE_WASM_DIR}/tests/test_graph_engine.cpp
    ${BESPOKE_WASM_DIR}/tests/test_modulation.cpp
    ${BESPOKE_WASM_DIR}/tests/test_feedback.cpp
    ${BESPOKE_WASM_DIR}/tests/test_signal_taps.cpp
    ${BESPOKE_WASM_DIR}/tests/test_stems.cpp
    ${BESPOKE_WASM_DIR}/tests/test_param_ramps.cpp
    ${BESPOKE_WASM_DIR}/tests/test_note_clip.cpp
    ${BESPOKE_WASM_DIR}/tests/test_note_clip_graph.cpp
    ${BESPOKE_WASM_DIR}/tests/test_clip_import.cpp
    ${BESPOKE_WASM_DIR}/tests/test_piano_roll.cpp
    ${BESPOKE_WASM_DIR}/tests/test_clip_record.cpp
    ${BESPOKE_WASM_DIR}/tests/test_snapshots.cpp
    ${BESPOKE_WASM_DIR}/tests/test_latency.cpp
    ${BESPOKE_WASM_DIR}/tests/test_sound_quality.cpp
    ${BESPOKE_WASM_DIR}/tests/test_runtime_states.cpp
    ${BESPOKE_WASM_DIR}/tests/test_engine_acceptance.cpp
    ${BESPOKE_WASM_DIR}/tests/test_expression.cpp
    ${BESPOKE_WASM_DIR}/tests/test_adapters.cpp
    ${BESPOKE_WASM_DIR}/tests/test_audio_correctness.cpp
    ${BESPOKE_WASM_DIR}/tests/test_patch_io.cpp
    ${BESPOKE_WASM_DIR}/tests/test_graph_contract.cpp
    ${BESPOKE_WASM_DIR}/tests/test_catalog_wave2.cpp
    ${BESPOKE_WASM_DIR}/tests/test_dsp_tuning.cpp
    ${BESPOKE_WASM_DIR}/tests/test_canvas.cpp
    ${BESPOKE_WASM_DIR}/tests/test_canvas_editor.cpp
    ${BESPOKE_WASM_DIR}/tests/test_redraw.cpp
    ${BESPOKE_WASM_DIR}/tests/test_stereo.cpp
    ${BESPOKE_WASM_DIR}/tests/test_note_graph.cpp
    ${BESPOKE_WASM_DIR}/tests/test_audio_worklet.cpp
    ${BESPOKE_WASM_DIR}/tests/test_timed_notes.cpp
    ${BESPOKE_WASM_DIR}/tests/test_offline_export.cpp
    ${BESPOKE_WASM_DIR}/tests/test_voice_clicks.cpp
    ${BESPOKE_WASM_DIR}/tests/test_runtime_safety.cpp
    ${BESPOKE_WASM_DIR}/tests/test_golden.cpp
    ${BESPOKE_WASM_DIR}/tests/test_engine_foundation.cpp
    ${BESPOKE_WASM_DIR}/tests/test_live_cables.cpp
    ${BESPOKE_WASM_DIR}/tests/test_panel_widgets.cpp
    ${BESPOKE_WASM_DIR}/tests/test_widget_painter.cpp
    ${BESPOKE_WASM_DIR}/tests/test_fft.cpp
    ${BESPOKE_WASM_DIR}/tests/test_catalog_wave4.cpp
    ${BESPOKE_WASM_DIR}/tests/test_catalog_wave5.cpp
    ${BESPOKE_WASM_DIR}/tests/test_module_help.cpp
    ${BESPOKE_WASM_DIR}/tests/test_desktop_import.cpp
    ${BESPOKE_WASM_DIR}/tests/test_patch_robustness.cpp
    ${BESPOKE_WASM_DIR}/tests/synth_globals_stub.cpp
    ${BESPOKE_WASM_DIR}/src/AudioWorkletEngine.cpp
    ${BESPOKE_WASM_DIR}/src/AudioAnalysis.cpp
    ${BESPOKE_WASM_DIR}/src/OfflineRender.cpp
    # Only for test_fft_benchmark (the PFFFT decision); not shipped.
    ${BESPOKE_SOURCE_DIR}/FFT.cpp
)
target_link_libraries(BespokeSynthWASM_test PRIVATE bespoke_wasm_compile_flags bespoke_dsp bespoke_ui)

target_include_directories(BespokeSynthWASM_test PRIVATE
    ${BESPOKE_WASM_DIR}/include
    ${BESPOKE_WASM_DIR}/src
    ${BESPOKE_WASM_DIR}/third_party/dr_libs
    ${BESPOKE_SOURCE_DIR}
)

target_compile_definitions(BespokeSynthWASM_test PRIVATE BESPOKE_WASM_RT_ASSERT=1)
if(BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Debug")
    set_property(SOURCE
        ${BESPOKE_WASM_DIR}/tests/test_graph_engine.cpp
        ${BESPOKE_WASM_DIR}/tests/test_fft.cpp
        ${BESPOKE_WASM_DIR}/tests/test_engine_acceptance.cpp
        ${BESPOKE_WASM_DIR}/tests/test_expression.cpp
        ${BESPOKE_WASM_DIR}/tests/test_note_clip_graph.cpp
        APPEND PROPERTY COMPILE_DEFINITIONS BESPOKE_WASM_INSTRUMENTED_TESTS=1)
endif()
target_link_options(BespokeSynthWASM_test PRIVATE ${BESPOKE_WASM_EH_FLAGS})

# Unit tests exercise the same DSP kernels the app ships (SIMD vs scalar parity).
if(BESPOKE_WASM_SIMD)
    target_link_options(BespokeSynthWASM_test PRIVATE -msimd128)
endif()

target_sources(BespokeSynthWASM_test PRIVATE
    ${BESPOKE_WASM_DIR}/src/RtAllocGuard.cpp
    ${BESPOKE_WASM_DIR}/src/AudioRtGuard.cpp
)

if(BESPOKE_WASM_BUILD_FLAVOR STREQUAL "Debug")
    target_link_options(BespokeSynthWASM_test PRIVATE ${BESPOKE_WASM_FLAVOR_LINK_FLAGS})
    # Binaryen in the pinned SDK can assert while finalizing this large test's
    # DWARF. Keep function names while omitting DWARF from the linked binary.
    target_link_options(BespokeSynthWASM_test PRIVATE -g1)
endif()
target_link_options(BespokeSynthWASM_test PRIVATE
    "-sINITIAL_MEMORY=67108864"
    "-sSTACK_SIZE=1048576"
    "-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap']"
    "--embed-file=${BESPOKE_WASM_DIR}/resource-pack@/resource"
    "--embed-file=${BESPOKE_WASM_DIR}/tests/golden@/golden"
    "--embed-file=${BESPOKE_WASM_DIR}/../resource/userdata_original/savestate/example__sequencing_sequencers.bsk@/desktop/example__sequencing_sequencers.bsk"
)
set_target_properties(BespokeSynthWASM_test PROPERTIES
    SUFFIX ".js"
    # The bundled drum kit and patches are read from /resource like the app does. Embedded rather than
    # preloaded: a .data sidecar is resolved against the cwd under node, which breaks `npm run test:unit`.
    # tests/golden holds the patches and recorded WAVs of test_golden.cpp.
    LINK_DEPENDS "${BESPOKE_WASM_RESOURCE_PACK_FILES};${BESPOKE_WASM_GOLDEN_FILES};${BESPOKE_WASM_DIR}/../resource/userdata_original/savestate/example__sequencing_sequencers.bsk"
)
