#!/usr/bin/env bash
# Builds and runs the PC tests of the Jet2 gxm memory, texture, frame-slot and target code, then compiles every source
# for the Vita. Run in WSL: bash jet2/port/tests/mem/run.sh
#
# JET2 names the user's Jet2 clone (only its headers are used, host/gpu.h and host/posix/windows.h). Without it the
# tests are skipped with a message.
set -eu

tests_dir="$(cd "$(dirname "$0")" && pwd)"
port_dir="$(cd "$tests_dir/../.." && pwd)"
gxm="$port_dir/gxm"
doctest="$(cd "$port_dir/../../external/doctest/doctest" && pwd)"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
# The worktree's own ignored build folder: a folder in /tmp would be shared by every worktree, and two of them
# testing at once could run each other's binaries. Nothing in it is ever deleted by this script.
out="$(cd "$port_dir/../.." && pwd)/build/jet2-mem-tests"
vita_cxx=/usr/local/vitasdk/bin/arm-vita-eabi-g++

if [ ! -f "$JET2/host/gpu.h" ]; then
    echo "SKIP: $JET2/host/gpu.h not found; set JET2 to the Jet2 clone"
    exit 0
fi
mkdir -p "$out"

jet2_includes=(-isystem "$JET2/host" -isystem "$JET2/host/posix")
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -I "$gxm" -I "$tests_dir" -I "$doctest" "${jet2_includes[@]}")
pure=()
for source in "$gxm"/*.cpp; do
    case "$source" in
        *_vita.cpp | *_neon.cpp) ;;
        *) pure+=("$source") ;;
    esac
done

# The tests, with the portable conversion. The sources go through a library, so that only what the tests use is linked:
# gxm/ also holds the render thread's sink, whose libgxm calls only tests/sink provides (its recording fake).
objects=()
for source in "${pure[@]}"; do
    object="$out/$(basename "$source" .cpp).host.o"
    g++ "${flags[@]}" -c "$source" -o "$object"
    objects+=("$object")
done
ar rcs "$out/libgxm_pure.a" "${objects[@]}"
g++ "${flags[@]}" "$tests_dir"/test_*.cpp "$out/libgxm_pure.a" -o "$out/tests"
"$out/tests"

# The NEON loops built against a small software model of their intrinsics (tests/mem/neon_shim). This checks the
# index arithmetic of the NEON form on the PC. It is not a check of the real intrinsics on ARM.
if [ -f "$gxm/textures_convert_neon.cpp" ]; then
    g++ "${flags[@]}" -DJET2GXM_NEON_SHIM -I "$tests_dir/neon_shim" "$tests_dir/test_main.cpp" \
        "$tests_dir/neon_equivalence.cpp" "$tests_dir/neon_alpha_texels.cpp" \
        "$gxm/textures_convert_neon.cpp" "$gxm/textures_convert.cpp" "$gxm/texture_formats.cpp" \
        "$gxm/alpha_rows_neon.cpp" "$gxm/alpha_rows.cpp" "$gxm/xbox_texels_neon.cpp" "$gxm/xbox_texels.cpp" \
        "$tests_dir/neon_vertices.cpp" "$gxm/vertex_layout_neon.cpp" "$gxm/vertex_layout.cpp" \
        -o "$out/neon_tests"
    "$out/neon_tests"
fi

# The Vita compile check: every source, the Vita files included, with the SDK headers. Link is not checked.
if [ -x "$vita_cxx" ]; then
    for source in "$gxm"/*.cpp; do
        "$vita_cxx" -std=gnu++17 -O2 -Wall -Wextra -Werror -mcpu=cortex-a9 -mfpu=neon -I "$gxm" -I "$port_dir/platform/include" "${jet2_includes[@]}" \
            -c "$source" -o "$out/$(basename "$source" .cpp).vita.o"
    done
    echo "Vita compile check: OK"
else
    echo "Vita compile check skipped: $vita_cxx not found"
fi
