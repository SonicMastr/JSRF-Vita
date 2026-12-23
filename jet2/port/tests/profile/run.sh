#!/usr/bin/env bash
# Builds and runs the PC tests of the per-class timers (jet2/port/profile), the accounting and the game's patches, and of
# the input read (jet2/port/input). Run in WSL:
#   bash jet2/port/tests/profile/run.sh
set -eu

tests_dir="$(cd "$(dirname "$0")" && pwd)"
profile="$(cd "$tests_dir/../../profile" && pwd)"
doctest="$(cd "$tests_dir/../../../../external/doctest/doctest" && pwd)"
# The worktree's own ignored build folder: a folder in /tmp would be shared by every worktree, and two of them
# testing at once could run each other's binaries. Nothing in it is ever deleted by this script.
out="$(cd "$tests_dir/../../../.." && pwd)/build/jet2-profile-tests"
mkdir -p "$out"

PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_timer_patches.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_input_patches.py"

# actor_times_vita.cpp (the clock, the log and the game's entry points) is compiled only by the port build.
# import_targets_vita.cpp (the list of imports and the log) likewise.
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$profile" -I "$doctest" "$tests_dir/test_actor_times.cpp" \
    "$tests_dir/test_import_targets.cpp" "$profile/actor_times.cpp" "$profile/import_targets.cpp" -o "$out/tests"
"$out/tests"

# The Vita's pad read (input/vita_pad.h) against what SDL gave; pads.h is Jet2's, read only.
jet2_host="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}/host"
if [ -d "$jet2_host" ]; then
    g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$tests_dir/pads_stub" -idirafter "$tests_dir/../../platform/include" \
        -I "$tests_dir/../../input" -idirafter "$jet2_host" -I "$doctest" "$tests_dir/test_vita_pad.cpp" -o "$out/vita_pad"
    "$out/vita_pad"
else
    echo "no Jet2 clone: the pad test is skipped"
fi
