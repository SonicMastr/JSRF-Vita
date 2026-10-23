#!/usr/bin/env bash
# The PS Vita build (spec M13 §3, M15). Run it in WSL (or any Linux with VitaSDK) from the repository root:
#
#   bash scripts/vita_build.sh [Release|Debug]
#
# It configures build/vita with cmake/toolchains/vita.cmake, builds the platform libraries (xmem, xplat, rhi with the
# GLES2 backend on vitaGL and the native GXM renderer on libgxm, xshader, xgraphics), jsrf-native's core (xkrnl, game, the
# native runtime) and the smoke app,
# and packs build/vita/jsrf_smoke.vpk (title ID
# JSRF00001). Needs VitaSDK (default /usr/local/vitasdk, or $VITASDK) with its static SDL3 and vitaGL, CMake 3.28,
# Ninja and Python 3. The VPK holds no game data; never commit it (it is under build/).
set -euo pipefail

repo="$(cd "$(dirname "$0")/.." && pwd)"
config="${1:-Release}"
build_target="${JSRF_VITA_BUILD_TARGET:-all}"
case "$build_target" in
    all) ;;
    native-self)
        if [ -z "${JSRF_RECOMP_DIR:-}" ]; then
            echo "vita build: native-self needs JSRF_RECOMP_DIR" >&2; exit 1
        fi ;;
    gxm-smoke) ;;   # the device fixtures of the native GXM renderer: a bank at run time, nothing at build time
    *) echo "vita build: JSRF_VITA_BUILD_TARGET must be all, native-self or gxm-smoke" >&2; exit 1 ;;
esac
seed_dir="${JSRF_VITA_SHADER_SEED_DIR:-}"
if [[ -n "$seed_dir" && ( ${#seed_dir} -gt 128 || ! "$seed_dir" =~ ^host0:[A-Za-z0-9_-]+(/[A-Za-z0-9_-]+)*$ ) ]]; then
    echo "vita build: invalid JSRF_VITA_SHADER_SEED_DIR; use a bounded host0 directory without traversal" >&2
    exit 1
fi
export VITASDK="${VITASDK:-/usr/local/vitasdk}"
export PATH="$VITASDK/bin:$PATH"
razor="${JSRF_VITA_RAZOR:-OFF}"
case "$razor" in
    1|ON) default_out="$repo/build/vita-razor" ;;
    0|OFF) default_out="$repo/build/vita" ;;
    *) echo "vita build: JSRF_VITA_RAZOR must be ON/OFF or 1/0" >&2; exit 1 ;;
esac
# The GLES2 state cache is on by default for the Vita (libs/rhi/CMakeLists.txt); OFF restores every original GL call.
state_cache="${JSRF_GLES2_STATE_CACHE:-ON}"
case "$state_cache" in
    1|0|ON|OFF) ;;
    *) echo "vita build: JSRF_GLES2_STATE_CACHE must be ON/OFF or 1/0" >&2; exit 1 ;;
esac
nondependent_reads="${JSRF_GLES2_NONDEPENDENT_READS:-OFF}"
case "$nondependent_reads" in
    1|0|ON|OFF) ;;
    *) echo "vita build: JSRF_GLES2_NONDEPENDENT_READS must be ON/OFF or 1/0" >&2; exit 1 ;;
esac
# JSRF_GLES2_FAST_VERTEX_LOWERING is the option's deprecated first name (renamed for M17); the new name wins when both
# are set.
if [ -n "${JSRF_GLES2_FAST_VERTEX_LOWERING:-}" ]; then
    echo "vita build: warning: JSRF_GLES2_FAST_VERTEX_LOWERING is deprecated; use JSRF_FAST_VERTEX_LOWERING" >&2
fi
# The bounded lowering is ON by default on the Vita (spec M16-D3a); OFF builds the strict-only program set.
fast_vertex="${JSRF_FAST_VERTEX_LOWERING:-${JSRF_GLES2_FAST_VERTEX_LOWERING:-ON}}"
case "$fast_vertex" in
    1|0|ON|OFF) ;;
    *) echo "vita build: JSRF_FAST_VERTEX_LOWERING must be ON/OFF or 1/0" >&2; exit 1 ;;
esac
out="${JSRF_VITA_BUILD_DIR:-$default_out}"
# The native NV2A vertex kernels (M16-D6; README, "native vertex path") are generated from the user's XBE into a private
# build folder. When JSRF_NATIVE_VERTEX_SOURCE is unset and the translation's build folder holds them (the parent of
# JSRF_RECOMP_DIR, where a Windows build keeps its recomp/ folder), use them; an explicit value, even empty, wins.
native_vertex_source="${JSRF_NATIVE_VERTEX_SOURCE-}"
if [ -z "${JSRF_NATIVE_VERTEX_SOURCE+set}" ] && [ -n "${JSRF_RECOMP_DIR:-}" ] &&
   [ -f "$JSRF_RECOMP_DIR/../native_vertex_kernels.cpp" ]; then
    native_vertex_source="$(cd "$JSRF_RECOMP_DIR/.." && pwd)/native_vertex_kernels.cpp"
    echo "vita build: native vertex kernels from $native_vertex_source"
fi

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

# The cross build cannot execute an ARM tool. Build a current host emitter
# when embedding a private bank; its output is compared to each compiled Cg.
vertex_tool=""
if [ -n "${JSRF_GXM_VERTEX_DIR:-}" ]; then
    vertex_tool="$(bash "$repo/scripts/gxm_vertex_tool.sh" "$out/gxm-tools")"
fi

combiner_tool=""
if [ -n "${JSRF_GXM_COMBINER_DIR:-}" ]; then
    combiner_tool="$(bash "$repo/scripts/gxm_combiner_tool.sh" "$out/gxm-tools")"
fi
cmake -S "$repo" -B "$out" -G Ninja -DCMAKE_BUILD_TYPE="$config" --toolchain "$repo/cmake/toolchains/vita.cmake" \
    -DJSRF_RECOMP_DIR="${JSRF_RECOMP_DIR:-}" -DJSRF_SSE_ESTIMATE_PROFILE="$profile" \
    -DJSRF_RECOMP_HOT_O2="${JSRF_RECOMP_HOT_O2:-OFF}" -DJSRF_GAME_OS="${JSRF_GAME_OS:-OFF}" \
    -DJSRF_VITA_RAZOR="$razor" -DJSRF_VITA_RAZOR_GPU_TRACE="${JSRF_VITA_RAZOR_GPU_TRACE:-OFF}" \
    -DJSRF_VITA_RAZOR_SCOPES="${JSRF_VITA_RAZOR_SCOPES:-ON}" \
    -DJSRF_RAZOR_GPU_CAPTURE_FRAME="${JSRF_RAZOR_GPU_CAPTURE_FRAME:-0}" \
    -DJSRF_VITAGL_LIBRARY="${JSRF_VITAGL_LIBRARY:-}" \
    -DJSRF_VITA_SHADER_SEED_DIR="$seed_dir" \
    -DJSRF_VITA_SHADER_CACHE_DIR="${JSRF_VITA_SHADER_CACHE_DIR:-}" \
    -DJSRF_VITA_SHADER_CACHE_TAG="${JSRF_VITA_SHADER_CACHE_TAG:-}" \
    -DJSRF_GLES2_STATE_CACHE="$state_cache" \
    -DJSRF_GLES2_NONDEPENDENT_READS="$nondependent_reads" \
    -DJSRF_FAST_VERTEX_LOWERING="$fast_vertex" \
    -DJSRF_NATIVE_VERTEX_SOURCE="$native_vertex_source" \
    -DJSRF_GXM_SHADER_DIR="${JSRF_GXM_SHADER_DIR:-}" \
    -DJSRF_GXM_VERTEX_DIR="${JSRF_GXM_VERTEX_DIR:-}" -DJSRF_GXM_VERTEX_TOOL="$vertex_tool" \
    -DJSRF_GXM_COMBINER_DIR="${JSRF_GXM_COMBINER_DIR:-}" -DJSRF_GXM_COMBINER_TOOL="$combiner_tool"
if [ "$build_target" = gxm-smoke ]; then
    if [ "$razor" = ON ] || [ "$razor" = 1 ]; then
        cmake --build "$out" --target jsrf_gxm_razor_self \
          apps/gxm_smoke/jsrf_gxm_smoke.vpk_param.sfo apps/gxm_smoke/livearea/icon0.png
        echo "vita build: $out/apps/gxm_smoke/jsrf_gxm_razor.self (the native GXM renderer's device fixtures; keep matching ELF/SDB)"
    else
        cmake --build "$out" --target jsrf_gxm_smoke.self-self \
          apps/gxm_smoke/jsrf_gxm_smoke.vpk_param.sfo apps/gxm_smoke/livearea/icon0.png
        echo "vita build: $out/apps/gxm_smoke/jsrf_gxm_smoke.self (the native GXM renderer's device fixtures; needs a bank)"
    fi
    mkdir -p "$out/apps/gxm_smoke/sce_sys/livearea/contents"
    cp "$out/apps/gxm_smoke/jsrf_gxm_smoke.vpk_param.sfo" "$out/apps/gxm_smoke/sce_sys/param.sfo"
    cp "$out/apps/gxm_smoke/livearea/icon0.png" "$out/apps/gxm_smoke/sce_sys/icon0.png"
    cp "$out/apps/gxm_smoke/livearea/"{bg,startup}.png "$out/apps/gxm_smoke/sce_sys/livearea/contents/"
    cp "$repo/apps/vita_smoke/livearea/template.xml" "$out/apps/gxm_smoke/sce_sys/livearea/contents/template.xml"
    exit 0
fi
if [ "$build_target" = native-self ]; then
    if [ "$razor" = ON ] || [ "$razor" = 1 ]; then
        cmake --build "$out" --target jsrf_razor_self host_native/jsrf_razor.vpk_param.sfo host_native/livearea/icon0.png
        param_sfo="$out/host_native/jsrf_razor.vpk_param.sfo"
        echo "vita build: $out/host_native/jsrf_razor.self (host0; retain matching jsrf-native ELF)"
    else
        cmake --build "$out" --target jsrf.self-self host_native/jsrf.vpk_param.sfo host_native/livearea/icon0.png
        param_sfo="$out/host_native/jsrf.vpk_param.sfo"
        echo "vita build: $out/host_native/jsrf.self (host0; retain matching jsrf-native ELF)"
    fi
    # TMServer reads these beside the host0 SELF. Without param.sfo it uses the launcher's title identity.
    mkdir -p "$out/host_native/sce_sys/livearea/contents"
    cp "$param_sfo" "$out/host_native/sce_sys/param.sfo"
    cp "$out/host_native/livearea/icon0.png" "$out/host_native/sce_sys/icon0.png"
    cp "$out/host_native/livearea/"{bg,startup}.png "$out/host_native/sce_sys/livearea/contents/"
    cp "$repo/apps/vita_smoke/livearea/template.xml" "$out/host_native/sce_sys/livearea/contents/template.xml"
    exit 0
fi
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
