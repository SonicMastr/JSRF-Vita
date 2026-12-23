#!/usr/bin/env bash
# Builds and runs the PC tests of the Jet2 device-layer cost code (jet2/port/device: change tracking, verification,
# hashing, counters, options, the position program), compares the position program with Jet2's own run of a vertex
# program, then checks that the patch list matches the Jet2 clone. Run in WSL:
#   bash jet2/port/tests/device_cost/run.sh
#
# JET2 names the user's Jet2 clone (read only). Without it the comparison and the patch check are skipped with a
# message.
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
else
    echo "SKIP: $JET2/host/shaders.cpp not found; the position program is not compared with Jet2's run"
fi

if [ -f "$JET2/host/device.cpp" ]; then
    python3 "$device/check_patches.py" --jet2 "$JET2"
    JET2="$JET2" PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_patched_device.py"
else
    echo "SKIP: $JET2/host/device.cpp not found; the patch list is not checked"
fi
