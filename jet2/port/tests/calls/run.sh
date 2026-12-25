#!/usr/bin/env bash
# Builds and runs the PC tests of the call engine (jet2/port/calls, spec M30): once optimised with warnings as errors,
# once under ThreadSanitizer. Then checks that the engine compiles for the Vita. Run in WSL:
#   bash jet2/port/tests/calls/run.sh
#
# JET2 names the user's Jet2 clone: only its headers are used (host/xd3d.h, host/posix/windows.h), to check the sizes
# the engine copies; Jet2 has no licence file, so nothing of it is copied here.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../../.." && pwd)"
calls="$repo/jet2/port/calls"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
VITASDK="${VITASDK:-/usr/local/vitasdk}"
vitacxx="$VITASDK/bin/arm-vita-eabi-g++"
out="$repo/build/jet2-calls-tests"
mkdir -p "$out"

warnings=(-Wall -Wextra -Werror)
includes=(-I"$calls" -I"$here" -I"$repo/external/doctest/doctest")
tests=("$here"/*.cpp)
sources=("$calls/state_words.cpp" "$calls/engine.cpp" "$calls/entry_points.cpp" "$calls/replay.cpp"
         "$calls/device_state.cpp" "$calls/device_thread.cpp" "$calls/read_check.cpp" "$calls/report.cpp"
         "$calls/entry_points_cxx.cpp" "$calls/platform_std.cpp" "$calls/option.cpp" "$repo/jet2/port/gxm/ring.cpp"
         "$calls/buffers.cpp" "$calls/entry_points_resources.cpp" "$calls/entry_points_frame.cpp"
         "$repo/jet2/port/profile/ab_switch.cpp" "$calls/repeat.cpp")

echo "== optimised"
g++ -std=c++17 -O2 "${warnings[@]}" -pthread "${includes[@]}" "${tests[@]}" "${sources[@]}" -o "$out/calls_tests"
"$out/calls_tests"

echo "== ThreadSanitizer"
g++ -std=c++17 -O1 -g -fsanitize=thread "${warnings[@]}" -pthread "${includes[@]}" "${tests[@]}" "${sources[@]}" \
    -o "$out/calls_tests_tsan"
# setarch -R: ThreadSanitizer of this GCC does not start with the newest kernels' address randomisation.
TSAN_OPTIONS=halt_on_error=1 setarch "$(uname -m)" -R "$out/calls_tests_tsan"

if [ -f "$JET2/host/xd3d.h" ]; then
    echo "== the engine's sizes against Jet2's structures"
    g++ -std=c++17 "${warnings[@]}" -fsyntax-only -I"$calls" -isystem "$JET2/host" -isystem "$JET2/host/posix" \
        "$calls/sizes_check.cpp"
    echo "sizes check: OK"
else
    echo "sizes check skipped: $JET2/host/xd3d.h not found; set JET2 to the Jet2 clone"
fi

# Every file the port build takes from calls/ (compile only). <windows.h> is the platform layer's, before Jet2's, as
# build/flags.py orders them; waiting_names.h is the tests' stand-in for the generated one.
if [ -x "$vitacxx" ] && [ -f "$JET2/host/xd3d.h" ]; then
    echo "== Vita compile"
    for source in "$calls"/*.cpp; do
        "$vitacxx" -std=gnu++17 -O2 "${warnings[@]}" -mcpu=cortex-a9 -mfpu=neon -fsyntax-only -I"$calls" -I"$here" \
            -I"$repo/jet2/port/platform/include" -isystem "$JET2/host" -isystem "$JET2/host/posix" "$source"
    done
    echo "Vita compile check: OK"
else
    echo "Vita compile check skipped: it needs $vitacxx and $JET2"
fi
