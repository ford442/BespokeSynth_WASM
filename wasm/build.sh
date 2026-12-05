#!/bin/bash

# BespokeSynth WASM Build Script
# This script builds the WASM version of BespokeSynth using Emscripten.
# The SDK version used by CI is pinned in ../.emscripten-version.

set -euo pipefail

BUILD_FLAVOR="${1:-Release}"
case "$BUILD_FLAVOR" in
    Release|Debug|Profile) ;;
    *)
        echo "Usage: $0 [Release|Debug|Profile]"
        exit 2
        ;;
esac

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
# tr instead of ${VAR,,}: macOS ships bash 3.2.
BUILD_FLAVOR_DIR="$(printf '%s' "$BUILD_FLAVOR" | tr '[:upper:]' '[:lower:]')"
BUILD_DIR="$SCRIPT_DIR/build/$BUILD_FLAVOR_DIR"
EMSCRIPTEN_VERSION_FILE="$PROJECT_ROOT/.emscripten-version"
# Older SDKs can still build supported non-optimized configurations; the pin is
# the version verified for the default Release build and used by CI.
MINIMUM_EMSCRIPTEN_VERSION="6.0.3"

# Colors for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

echo -e "${GREEN}=== BespokeSynth WASM ${BUILD_FLAVOR} Build ===${NC}"

read_required_emscripten_version() {
    local version
    if [ ! -f "$EMSCRIPTEN_VERSION_FILE" ]; then
        echo -e "${RED}Error: $EMSCRIPTEN_VERSION_FILE is missing${NC}" >&2
        echo "It pins the Emscripten SDK this tree builds with; there is no safe default." >&2
        exit 1
    fi
    version="$(tr -d '[:space:]' < "$EMSCRIPTEN_VERSION_FILE")"
    if ! [[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
        echo -e "${RED}Error: $EMSCRIPTEN_VERSION_FILE must contain a MAJOR.MINOR.PATCH version (got '$version')${NC}" >&2
        exit 1
    fi
    echo "$version"
}

PINNED_EMSCRIPTEN_VERSION="$(read_required_emscripten_version)"

version_ge() {
    # True when $1 >= $2 (semantic version).
    [ "$(printf '%s\n%s\n' "$2" "$1" | sort -V | head -n1)" = "$2" ]
}

source_emsdk_env() {
    local candidate
    for candidate in \
        "${EMSDK:+$EMSDK/emsdk_env.sh}" \
        "$PROJECT_ROOT/emsdk/emsdk_env.sh" \
        "$HOME/emsdk/emsdk_env.sh" \
        "$SCRIPT_DIR/../../emsdk/emsdk_env.sh"
    do
        if [ -n "$candidate" ] && [ -f "$candidate" ]; then
            # shellcheck disable=SC1090
            source "$candidate"
            return 0
        fi
    done
    return 1
}

# Source emsdk environment if available (support multiple layouts).
# emsdk_env.sh clears EM_CACHE, so restore an explicit caller override afterwards.
REQUESTED_EM_CACHE="${EM_CACHE:-}"
if source_emsdk_env; then
    :
else
    echo -e "${YELLOW}Warning: emsdk_env.sh not found; assume Emscripten is already on PATH${NC}"
    echo "Set EMSDK, install emsdk under the repo, \$HOME/emsdk, or source emsdk_env.sh manually."
fi
if [ -n "$REQUESTED_EM_CACHE" ]; then
    export EM_CACHE="$REQUESTED_EM_CACHE"
fi

# Check for Emscripten
if ! command -v emcc &> /dev/null; then
    echo -e "${RED}Error: Emscripten (emcc) not found${NC}"
    echo "Install and activate the version in .emscripten-version, then source emsdk_env.sh:"
    echo "  git clone https://github.com/emscripten-core/emsdk.git"
    echo "  cd emsdk"
    echo "  ./emsdk install \$(cat .emscripten-version)"
    echo "  ./emsdk activate \$(cat .emscripten-version)"
    echo "  source ./emsdk_env.sh"
    echo "See: https://emscripten.org/docs/getting_started/downloads.html"
    exit 1
fi

EMCC_VERSION="$(emcc --version | head -n 1 | grep -oE '[0-9]+\.[0-9]+\.[0-9]+' | head -n 1)"
echo -e "${GREEN}Using Emscripten:${NC} $(emcc --version | head -n 1)"

if ! version_ge "$EMCC_VERSION" "$MINIMUM_EMSCRIPTEN_VERSION"; then
    echo -e "${RED}Error: Emscripten $EMCC_VERSION is too old for this repository${NC}"
    echo "Required: Emscripten $MINIMUM_EMSCRIPTEN_VERSION or newer (emdawnwebgpu / modern WebGPU API)."
    echo "Install and activate the pinned SDK:"
    echo "  ./emsdk install $PINNED_EMSCRIPTEN_VERSION"
    echo "  ./emsdk activate $PINNED_EMSCRIPTEN_VERSION"
    echo "  source ./emsdk_env.sh"
    exit 1
fi

if ! version_ge "$EMCC_VERSION" "$PINNED_EMSCRIPTEN_VERSION"; then
    echo -e "${YELLOW}Warning: Emscripten $EMCC_VERSION is older than the CI pin $PINNED_EMSCRIPTEN_VERSION.${NC}"
    echo "Emscripten 6.0.3 can crash compiling the SIMD-enabled Release build; use the pinned SDK for Release."
fi

if ! emcc --use-port=emdawnwebgpu:help >/dev/null 2>&1; then
    echo -e "${RED}Error: this Emscripten build does not provide the emdawnwebgpu port${NC}"
    echo "Upgrade to Emscripten $PINNED_EMSCRIPTEN_VERSION or newer."
    exit 1
fi

# Scala tunings compile against the vendored tuning-library submodule.
if [ ! -f "$PROJECT_ROOT/libs/tuning-library/include/Tunings.h" ]; then
    echo -e "${YELLOW}Initializing libs/tuning-library submodule...${NC}"
    if ! git -C "$PROJECT_ROOT" submodule update --init libs/tuning-library; then
        echo -e "${RED}Error: libs/tuning-library is missing.${NC} Run: git submodule update --init libs/tuning-library"
        exit 1
    fi
fi

echo -e "${YELLOW}Syncing pixel font shader data...${NC}"
python3 "$SCRIPT_DIR/../scripts/sync_pixel_font_shader.py"

# Create build directory
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"

# Configure with CMake. Keep jobs bounded by default: the prior fixed 55-job
# build exhausted memory on small CI runners. BESPOKE_WASM_JOBS can override it.
CPU_COUNT="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"
DEFAULT_JOBS=$(( CPU_COUNT < 8 ? CPU_COUNT : 8 ))
BUILD_JOBS="${BESPOKE_WASM_JOBS:-$DEFAULT_JOBS}"

# wasm/CMakeLists.txt derives every optimization/debug flag from the flavor:
# Release -O3 (+LTO) with a symbol map; Profile -O2 --profiling-funcs plus
# BESPOKE_WASM_FRAME_INSTRUMENTATION; Debug -O0 -g, ASSERTIONS=2 and SAFE_HEAP.
CMAKE_BUILD_TYPE="$BUILD_FLAVOR"

# Configure with CMake
echo -e "${YELLOW}Configuring with CMake...${NC}"
emcmake cmake "$SCRIPT_DIR" \
    -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE="$CMAKE_BUILD_TYPE" \
    -DBESPOKE_WASM_BUILD_FLAVOR="$BUILD_FLAVOR" \
    -DBESPOKE_WASM_LTO="${BESPOKE_WASM_LTO:-ON}" \
    -DBESPOKE_WASM_CLOSURE="${BESPOKE_WASM_CLOSURE:-ON}" \
    -DBESPOKE_WASM_SIMD="${BESPOKE_WASM_SIMD:-ON}"

# Build
echo -e "${YELLOW}Building...${NC}"
cmake --build "$BUILD_DIR" --parallel "$BUILD_JOBS"

# Copy output files. set -e means we only get here after a successful build.
# wasm/dist is regenerated from scratch so a Debug/Profile build can never mix
# with stale outputs of another flavor.
echo -e "${YELLOW}Copying output files...${NC}"
OUTPUT_DIR="$SCRIPT_DIR/dist"
# BespokeSynthWASM_audio.*: DSP-only engine for the AudioWorklet (docs/wasm-audio.md, Option A).
REQUIRED_OUTPUTS="BespokeSynthWASM.js BespokeSynthWASM.wasm BespokeSynthWASM_audio.js BespokeSynthWASM_audio.wasm"
for f in $REQUIRED_OUTPUTS; do
    if [ ! -f "$BUILD_DIR/$f" ]; then
        echo -e "${RED}Error: build did not produce $BUILD_DIR/$f; leaving $OUTPUT_DIR untouched${NC}"
        exit 1
    fi
done

rm -rf "$OUTPUT_DIR"
mkdir -p "$OUTPUT_DIR"
for f in $REQUIRED_OUTPUTS; do
    cp "$BUILD_DIR/$f" "$OUTPUT_DIR/"
done
# Preloaded resource pack (docs/wasm/resources.md). The loose $BUILD_DIR/resource
# copy is not shipped: nothing fetches resource/ over HTTP.
if [ -f "$BUILD_DIR/BespokeSynthWASM.data" ]; then
    cp "$BUILD_DIR/BespokeSynthWASM.data" "$OUTPUT_DIR/"
fi
# Bare Emscripten shell (SDL2 audio only); the app shell comes from webpack.
if [ -f "$BUILD_DIR/BespokeSynthWASM.html" ]; then
    cp "$BUILD_DIR/BespokeSynthWASM.html" "$OUTPUT_DIR/index.html"
fi

echo -e "${GREEN}Build complete!${NC}"
echo "Output files are in: $OUTPUT_DIR"
for f in BespokeSynthWASM.wasm BespokeSynthWASM_audio.wasm; do
    if [ -f "$OUTPUT_DIR/$f" ]; then
        echo "  $f: $(wc -c < "$OUTPUT_DIR/$f") bytes"
    fi
done
echo ""
echo "To run the full app (cross-origin isolated, AudioWorklet audio):"
echo "  npm run build:web-only && npm run serve"
echo "Then open: http://localhost:8000/"
echo "(A plain 'python -m http.server' in $OUTPUT_DIR serves only the bare Emscripten shell, SDL2 audio.)"
