#!/usr/bin/env bash
# Builds and runs the PC tests of the Jet2 gxm render-thread half (state, scenes, sink, present) with a recording fake
# of libgxm, then compiles every source of jet2/port/gxm for the Vita. Run in WSL: bash jet2/port/tests/sink/run.sh
#
# JET2 names the user's Jet2 clone: only its headers are used (host/gpu.h, host/posix/windows.h); Jet2 has no licence
# file, so nothing of it is copied here.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../../.." && pwd)"
gxm="$repo/jet2/port/gxm"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
VITASDK="${VITASDK:-/usr/local/vitasdk}"
# The worktree's own ignored build folder: a folder in /tmp would be shared by every worktree, and two of them
# testing at once could run each other's binaries. Nothing in it is ever deleted by this script.
out="$repo/build/jet2-sink-tests"

if [ ! -f "$JET2/host/gpu.h" ]; then
    echo "SKIP: $JET2/host/gpu.h not found; set JET2 to the Jet2 clone"
    exit 0
fi
mkdir -p "$out"

warnings=(-Wall -Wextra -Werror)
# -isystem: Jet2's headers are not ours to keep warning-free. host/posix gives them <windows.h>.
includes=(-I"$gxm" -I"$here" -I"$repo/jet2/port/tests/bank" -I"$repo/jet2/port/tests/mem"
          -I"$repo/external/doctest/doctest" -isystem "$JET2/host" -isystem "$JET2/host/posix" -I"$repo/jet2/port/platform/include")

sources=("$here"/*.cpp "$repo/jet2/port/profile/ab_switch.cpp")
for source in "$gxm"/*.cpp; do
    case "$source" in
        *_vita.cpp | *_neon.cpp) ;;
        *) sources+=("$source") ;;
    esac
done

# compile <compiler> <suffix> <flags...>: every source named on stdin into $out, eight at a time.
compile() {
    local compiler="$1" suffix="$2"
    shift 2
    xargs -P 8 -I{} sh -c '"$0" "$@" -c {} -o "'"$out"'/$(basename {} .cpp).'"$suffix"'"' "$compiler" "$@"
}

printf '%s\n' "${sources[@]}" | compile g++ host.o -std=c++17 -O2 "${warnings[@]}" -pthread "${includes[@]}"
objects=()
for source in "${sources[@]}"; do objects+=("$out/$(basename "$source" .cpp).host.o"); done
g++ -pthread "${objects[@]}" -o "$out/sink_tests"
"$out/sink_tests" "$@"

if [ -x "$VITASDK/bin/arm-vita-eabi-g++" ]; then
    echo "== Vita compile"
    # A frame past 16 KB is an error: the render thread's stack held less than the sink it once built there.
    # -Wno-psabi: GCC notes at every std::sort of 64-bit values that their passing changed in GCC 7.1, and everything
    # here is built by one compiler.
    printf '%s\n' "$gxm"/*.cpp | compile "$VITASDK/bin/arm-vita-eabi-g++" vita.o -std=gnu++17 -O2 "${warnings[@]}" \
        -Wframe-larger-than=16384 -Wno-psabi \
        -mcpu=cortex-a9 -mfpu=neon "${includes[@]}"
    echo "Vita compile check: OK"

    printf '%s\n' "$repo/jet2/port/profile/ab_switch.cpp" |
        compile "$VITASDK/bin/arm-vita-eabi-g++" vita.o -std=gnu++17 -O2 "${warnings[@]}" -mcpu=cortex-a9 -mfpu=neon \
            "${includes[@]}"
    objects=("$out/main.vita.o" "$out/ab_switch.vita.o")
    printf '%s\n' "$here/vita_link/main.cpp" | compile "$VITASDK/bin/arm-vita-eabi-g++" vita.o -std=gnu++17 -O2 \
        "${warnings[@]}" -mcpu=cortex-a9 -mfpu=neon "${includes[@]}"
    # display_vita and null_device_vita are the port's, not the sink's: they need the platform layer to link
    for source in "$gxm"/*.cpp; do
        case "$source" in
            */display_vita.cpp | */null_device_vita.cpp) ;;
            *) objects+=("$out/$(basename "$source" .cpp).vita.o") ;;
        esac
    done
    "$VITASDK/bin/arm-vita-eabi-g++" "${objects[@]}" -o "$out/vita_link.elf" -Wl,--fatal-warnings -lSceGxm_stub \
        -lSceDisplay_stub -lSceSysmem_stub -lSceKernelThreadMgr_stub -lSceProcessmgr_stub -lSceSysmodule_stub -lSceRazorCapture_stub_weak \
        -lSceRazorHud_stub_weak
    echo "Vita link check: OK"
else
    echo "Vita compile check skipped: no VitaSDK at $VITASDK"
fi
