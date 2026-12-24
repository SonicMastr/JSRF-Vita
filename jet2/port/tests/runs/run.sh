#!/usr/bin/env bash
# Builds and runs the PC tests of the runs of kept meshes (gxm/runs.h, gxm/position_form.h): the triangles of a run
# that is left out against a brute force check, also with the test of four runs at a time (NEON on the Vita) on the
# plain C++ model of its intrinsics in neon_shim/. Run in WSL: bash jet2/port/tests/runs/run.sh
#
# JET2 names the user's Jet2 clone (only its headers are used, host/gpu.h and host/posix/windows.h). Without it the
# tests are skipped with a message.
set -eu

tests_dir="$(cd "$(dirname "$0")" && pwd)"
port_dir="$(cd "$tests_dir/../.." && pwd)"
gxm="$port_dir/gxm"
doctest="$(cd "$port_dir/../../external/doctest/doctest" && pwd)"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
out="$(cd "$port_dir/../.." && pwd)/build/jet2-runs-tests"
vita_cxx=/usr/local/vitasdk/bin/arm-vita-eabi-g++

if [ ! -f "$JET2/host/gpu.h" ]; then
    echo "SKIP: $JET2/host/gpu.h not found; set JET2 to the Jet2 clone"
    exit 0
fi
mkdir -p "$out"

jet2_includes=(-isystem "$JET2/host" -isystem "$JET2/host/posix")
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -I "$gxm" -I "$doctest" "${jet2_includes[@]}")
g++ "${flags[@]}" "$tests_dir"/*.cpp "$gxm/runs.cpp" "$gxm/position_form.cpp" -o "$out/tests"
"$out/tests"

# The same with the address and undefined-behaviour checks.
g++ -g -fsanitize=address,undefined -fno-sanitize-recover=all "${flags[@]}" "$tests_dir"/*.cpp "$gxm/runs.cpp" \
    "$gxm/position_form.cpp" -o "$out/tests_asan"
"$out/tests_asan"

# And with the test of four runs at a time (NEON on the Vita), on the plain C++ model of its intrinsics.
g++ "${flags[@]}" -D__ARM_NEON=1 -I "$tests_dir/neon_shim" "$tests_dir"/*.cpp "$gxm/runs.cpp" "$gxm/position_form.cpp" \
    -o "$out/tests_neon"
"$out/tests_neon"

if [ -x "$vita_cxx" ]; then
    for source in "$gxm/runs.cpp" "$gxm/position_form.cpp"; do
        "$vita_cxx" -std=gnu++17 -O2 -Wall -Wextra -Werror -Wframe-larger-than=16384 -mcpu=cortex-a9 -mfpu=neon \
            -I "$gxm" -I "$port_dir/platform/include" "${jet2_includes[@]}" -c "$source" \
            -o "$out/$(basename "$source" .cpp).vita.o"
    done
    echo "Vita compile check: OK"
else
    echo "Vita compile check skipped: $vita_cxx not found"
fi
