#!/usr/bin/env bash
# Builds and runs the PC tests of the per-class timers (jet2/port/profile), the accounting and the game's patches, and of
# the input fix (jet2/port/input). Run in WSL:
#   bash jet2/port/tests/profile/run.sh
set -eu

tests_dir="$(cd "$(dirname "$0")" && pwd)"
profile="$(cd "$tests_dir/../../profile" && pwd)"
doctest="$(cd "$tests_dir/../../../../external/doctest/doctest" && pwd)"
# A fixed folder, so nothing ever needs deleting by a variable path.
out=/tmp/jet2-profile-tests
mkdir -p "$out"

PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_timer_patches.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_input_patches.py"

# actor_times_vita.cpp (the clock, the log and the game's entry points) is compiled only by the port build.
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$profile" -I "$doctest" "$tests_dir/test_actor_times.cpp" \
    "$profile/actor_times.cpp" -o "$out/tests"
"$out/tests"
