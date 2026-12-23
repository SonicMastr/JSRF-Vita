#!/usr/bin/env bash
# Builds and runs the PC tests of the call engine (jet2/port/calls, spec M30): once optimised with warnings as errors,
# once under ThreadSanitizer. Run in WSL:
#   bash jet2/port/tests/calls/run.sh
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../../.." && pwd)"
calls="$repo/jet2/port/calls"
out="$repo/build/jet2-calls-tests"
mkdir -p "$out"

warnings=(-Wall -Wextra -Werror)
includes=(-I"$calls" -I"$here" -I"$repo/external/doctest/doctest")
tests=("$here"/*.cpp)
sources=("$calls/state_words.cpp")

echo "== optimised"
g++ -std=c++17 -O2 "${warnings[@]}" -pthread "${includes[@]}" "${tests[@]}" "${sources[@]}" -o "$out/calls_tests"
"$out/calls_tests"

echo "== ThreadSanitizer"
g++ -std=c++17 -O1 -g -fsanitize=thread "${warnings[@]}" -pthread "${includes[@]}" "${tests[@]}" "${sources[@]}" \
    -o "$out/calls_tests_tsan"
# setarch -R: ThreadSanitizer of this GCC does not start with the newest kernels' address randomisation.
TSAN_OPTIONS=halt_on_error=1 setarch "$(uname -m)" -R "$out/calls_tests_tsan"
