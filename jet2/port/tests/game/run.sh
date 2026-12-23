#!/usr/bin/env bash
# Builds and runs the PC tests of the NEON loops of jet2/vita/engine/GameLoops.cpp. Run in WSL:  bash jet2/port/tests/game/run.sh
set -eu

tests_dir="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$tests_dir/../../../.." && pwd)"
doctest="$repo/external/doctest/doctest"
out=/tmp/jet2-game-tests   # a fixed folder, so nothing ever needs deleting by a variable path
mkdir -p "$out"

# -U__x86_64__: GameLoops.cpp and engine.h take their ARM branches, over the shim
g++ -std=c++17 -O2 -Wall -Wextra -Werror -U__x86_64__ -I "$tests_dir/neon_shim" -c \
    "$repo/jet2/vita/engine/GameLoops.cpp" -o "$out/GameLoops.o"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$doctest" -DDOCTEST_CONFIG_IMPLEMENT_WITH_MAIN \
    "$tests_dir/test_game_loops.cpp" "$out/GameLoops.o" -o "$out/tests"
"$out/tests"
