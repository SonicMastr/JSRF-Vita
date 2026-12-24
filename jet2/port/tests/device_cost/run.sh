#!/usr/bin/env bash
# Builds and runs the PC tests of the Jet2 device-layer cost code (jet2/port/device: change tracking, verification,
# hashing, counters, options, the parts Prepare makes again, the position program), compares the position program with Jet2's own run of a vertex
# program, then checks that the patch list matches the Jet2 clone. Run in WSL:
#   bash jet2/port/tests/device_cost/run.sh
#
# JET2 names the user's Jet2 clone (read only). Without it the region proof's cost, the comparison and the patch check
# are skipped with a message.
set -eu

tests_dir="$(cd "$(dirname "$0")" && pwd)"
port_dir="$(cd "$tests_dir/../.." && pwd)"
device="$port_dir/device"
doctest="$(cd "$port_dir/../../external/doctest/doctest" && pwd)"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
# The worktree's own ignored build folder: a folder in /tmp would be shared by every worktree, and two of them
# testing at once could run each other's binaries. Nothing in it is ever deleted by this script.
out="$(cd "$port_dir/../.." && pwd)/build/jet2-device-cost-tests"
mkdir -p "$out"

# The portable sources; hooks.cpp (the glue to Jet2 and the Vita) and verify_thread.cpp (the worker's thread on the
# platform layer) are compiled only by the port build.
pure=()
for source in "$device"/*.cpp; do
    case "$source" in
        */hooks.cpp | */verify_thread.cpp) ;;
        *) pure+=("$source") ;;
    esac
done
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$device" -I "$doctest" "$tests_dir"/test_*.cpp "${pure[@]}" \
    -o "$out/tests" -pthread
"$out/tests"

# The cost of the region proof's walk over a geometry's triangles (gxm/region.cpp), in a binary of its own: region.h
# takes gpu.h from the Jet2 clone (its headers only, as the sink tests do).
if [ -f "$JET2/host/gpu.h" ]; then
    g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$port_dir/gxm" -I "$doctest" -isystem "$JET2/host" \
        -isystem "$JET2/host/posix" "$tests_dir/region_cost.cpp" "$port_dir/gxm/region.cpp" "$port_dir/gxm/alpha.cpp" \
        "$port_dir/gxm/alpha_rows.cpp" -o "$out/region_cost"
    "$out/region_cost"
else
    echo "SKIP: $JET2/host/gpu.h not found; the region proof's cost is not measured"
fi

if [ -f "$JET2/host/shaders.cpp" ]; then
    # Jet2's own CPU run of a vertex program beside position_program.cpp, on programs made by chance. Its text is
    # taken from the clone, and compiled, in a folder outside the repository (one for each worktree): nothing of Jet2
    # is kept in the repository, also not in an ignored folder.
    reference="${XDG_CACHE_HOME:-$HOME/.cache}/jet2-device-cost-tests/$(printf %s "$port_dir" | sha1sum | cut -c1-12)"
    python3 "$tests_dir/reference/extract_run_vertex_program.py" "$JET2" "$reference/run_vertex_program.cpp"
    g++ -std=c++17 -O2 -w -c "$reference/run_vertex_program.cpp" -o "$reference/run_vertex_program.o"
    g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$device" "$tests_dir/reference/compare_with_jet2.cpp" \
        "$device/position_program.cpp" "$reference/run_vertex_program.o" -o "$reference/compare_with_jet2"
    "$reference/compare_with_jet2"

    # Jet2's generator and its run of a vertex program (patched to keep every output, in the same folder outside the
    # repository) beside gxm/constant_plan.cpp's claim of which constant rows a draw reads.
    python3 "$tests_dir/reference/capture_outputs.py" "$JET2" "$reference/shaders_outputs.cpp"
    g++ -std=c++17 -O2 -w -isystem "$JET2/host" -isystem "$JET2/host/posix" -c "$reference/shaders_outputs.cpp" \
        -o "$reference/shaders_outputs.o"
    g++ -std=c++17 -O2 -Wall -Wextra -Werror -Wno-unknown-pragmas -isystem "$JET2/host" -isystem "$JET2/host/posix" \
        -I "$port_dir/gxm" "$tests_dir/reference/compare_rows.cpp" "$port_dir/gxm/constant_plan.cpp" \
        "$reference/shaders_outputs.o" -o "$reference/compare_rows"
    "$reference/compare_rows"
else
    echo "SKIP: $JET2/host/shaders.cpp not found; the position program is not compared with Jet2's run"
fi

if [ -f "$JET2/host/textures.cpp" ]; then
    # Jet2's unswizzle and convert beside gxm/xbox_texels.cpp, which the edit list puts in their place, on levels made
    # by chance. Its text is taken from the clone, and compiled, outside the repository, as above.
    reference="${XDG_CACHE_HOME:-$HOME/.cache}/jet2-device-cost-tests/$(printf %s "$port_dir" | sha1sum | cut -c1-12)"
    python3 "$tests_dir/reference/extract_convert.py" "$JET2" "$reference/convert.cpp"
    g++ -std=c++17 -O2 -w -c "$reference/convert.cpp" -o "$reference/convert.o"
    g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$port_dir/gxm" "$tests_dir/reference/compare_convert.cpp" \
        "$port_dir/gxm/xbox_texels.cpp" "$reference/convert.o" -o "$reference/compare_convert"
    "$reference/compare_convert"
else
    echo "SKIP: $JET2/host/textures.cpp not found; the texel conversion is not compared with Jet2's"
fi

if [ -f "$JET2/host/device.cpp" ]; then
    python3 "$device/check_patches.py" --jet2 "$JET2"
    JET2="$JET2" PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_patched_device.py"
    # the patched Prepare itself, run on the PC: by parts against in full, over random draws
    JET2="$JET2" bash "$tests_dir/prepare/run.sh"
else
    echo "SKIP: $JET2/host/device.cpp not found; the patch list is not checked"
fi
