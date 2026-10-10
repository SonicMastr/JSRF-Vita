#!/usr/bin/env bash
# The PS Vita build (spec M13 §3, M15). Run it in WSL (or any Linux with VitaSDK) from the repository root:
#
#   bash scripts/vita_build.sh [Release|Debug]
#
# It configures build/vita with cmake/toolchains/vita.cmake, builds the platform libraries (xmem, xplat, rhi with the
# GLES2 backend on vitaGL, xshader, xgraphics), jsrf-native's core (xkrnl, game, the native runtime) and the smoke app,
# and packs build/vita/jsrf_smoke.vpk (title ID
# JSRF00001). Needs VitaSDK (default /usr/local/vitasdk, or $VITASDK) with its static SDL3 and vitaGL, CMake 3.28,
# Ninja and Python 3. The VPK holds no game data; never commit it (it is under build/).
set -euo pipefail

repo="$(cd "$(dirname "$0")/.." && pwd)"
config="${1:-Release}"
export VITASDK="${VITASDK:-/usr/local/vitasdk}"
export PATH="$VITASDK/bin:$PATH"
razor="${JSRF_VITA_RAZOR:-OFF}"
case "$razor" in
    1|ON) default_out="$repo/build/vita-razor" ;;
    0|OFF) default_out="$repo/build/vita" ;;
    *) echo "vita build: JSRF_VITA_RAZOR must be ON/OFF or 1/0" >&2; exit 1 ;;
esac
out="${JSRF_VITA_BUILD_DIR:-$default_out}"

if [ ! -x "$VITASDK/bin/arm-vita-eabi-g++" ]; then
    echo "vita build: no VitaSDK at $VITASDK (set VITASDK)" >&2
    exit 1
fi

# The GLES2 programs against GLSL ES 1.00, when glslang is installed (apt install glslang-tools): each program as the
# backend assembles it (libs/rhi/src/gles2/programs.cpp: "#version 100", common.glsl, ...), and each pair linked. The
# Vita compiles them only at run time, so this is the build's only check of what it will be given.
if command -v glslangValidator > /dev/null; then
    shaders="$repo/libs/rhi/src/gles2/shaders"
    glsl="$out/glsl_check"
    mkdir -p "$glsl"
    assemble() {
        local name="$1"
        shift
        { echo "#version 100"; for part in "$@"; do cat "$shaders/$part"; done; } > "$glsl/$name"
    }
    assemble fixed.vert common.glsl fixed.vert.glsl
    assemble stages.frag common.glsl alpha_test.glsl stages.frag.glsl
    assemble combiners.frag common.glsl alpha_test.glsl combiners.frag.glsl
    assemble present.vert present.vert.glsl
    assemble present.frag present.frag.glsl
    # Each pair's output goes to log.txt; a failing pair prints the log and stops the build (under set -e a bare
    # failure would end the script without saying why).
    : > "$glsl/log.txt"
    for pair in "fixed.vert stages.frag" "fixed.vert combiners.frag" "present.vert present.frag"; do
        read -r vertex fragment <<< "$pair"
        if ! glslangValidator -l "$glsl/$vertex" "$glsl/$fragment" >> "$glsl/log.txt" 2>&1; then
            cat "$glsl/log.txt" >&2
            echo "vita build: glslangValidator rejects $vertex with $fragment (log above, $glsl/log.txt)" >&2
            exit 1
        fi
    done
    echo "vita build: the GLES2 programs are valid GLSL ES 1.00"
else
    echo "vita build: glslangValidator not found; the GLES2 programs are not checked (apt install glslang-tools)"
fi

# Capture and exhaustively check the host CPU's SSE estimates before cross-compiling. A CPU whose estimates do
# not fit this representation is refused, never silently replaced by exact division or an ARM estimate (M15-D12).
# An explicitly supplied profile comes from a previous capture on the PC used to produce the hash reference.
profile="${JSRF_SSE_ESTIMATE_PROFILE:-}"
if [ -n "${JSRF_RECOMP_DIR:-}" ] && [ -z "$profile" ]; then
    mkdir -p "$out/sse_estimates"
    "${CXX_FOR_BUILD:-g++}" -std=c++17 -O2 -msse2 -Wall -Wextra -Werror \
        -I"$repo/game/include" "$repo/tools/sse_estimates/capture.cpp" -o "$out/sse_estimates/capture"
    profile="$out/sse_estimates/profile.h"
    "$out/sse_estimates/capture" "$profile"
fi

cmake -S "$repo" -B "$out" -G Ninja -DCMAKE_BUILD_TYPE="$config" --toolchain "$repo/cmake/toolchains/vita.cmake" \
    -DJSRF_RECOMP_DIR="${JSRF_RECOMP_DIR:-}" -DJSRF_SSE_ESTIMATE_PROFILE="$profile" \
    -DJSRF_VITA_RAZOR="$razor" -DJSRF_RAZOR_GPU_FRAME="${JSRF_RAZOR_GPU_FRAME:-0}" \
    -DJSRF_NATIVE_VERTEX_SOURCE="${JSRF_NATIVE_VERTEX_SOURCE:-}"
cmake --build "$out"
cp "$out/apps/vita_smoke/jsrf_smoke.vpk" "$out/jsrf_smoke.vpk"
echo "vita build: $out/jsrf_smoke.vpk"
if [ -n "${JSRF_RECOMP_DIR:-}" ]; then
    cp "$out/host_native/jsrf.vpk" "$out/jsrf.vpk"
    echo "vita build: $out/jsrf.vpk (contains your translation; never commit or distribute it)"
    if [ "$razor" = ON ] || [ "$razor" = 1 ]; then
        cp "$out/host_native/jsrf_razor.vpk" "$out/jsrf_razor.vpk"
        echo "vita build: $out/jsrf_razor.vpk (devkit CPU/GPU capture; never commit or distribute it)"
    fi
fi
