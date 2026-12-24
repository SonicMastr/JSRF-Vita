#!/usr/bin/env bash
# Builds and runs the tests of jet2/port/gxm's record ring in WSL or Linux: once optimised with warnings as errors, once
# under ThreadSanitizer. Then compiles each source for the Vita, when VitaSDK is installed.
#
# The record tests include Jet2's host/gpu.h from the user's clone (never copied here: Jet2 has no licence file).
# JET2 names the clone; without it only the ring's own tests run.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../../.." && pwd)"
gxm="$repo/jet2/port/gxm"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
VITASDK="${VITASDK:-/usr/local/vitasdk}"
out="$repo/build/jet2-ring-tests"
mkdir -p "$out"

warnings=(-Wall -Wextra -Werror)
includes=(-I"$gxm" -I"$repo/external/doctest/doctest")
tests=("$here/doctest_main.cpp" "$here/test_ring.cpp" "$here/test_constant_plan.cpp"
       "$here/test_constant_rows.cpp")
# The speed switches of the recorder (profile/ab_switch.h).
sources=("$gxm/ring.cpp" "$gxm/constant_plan.cpp" "$repo/jet2/port/profile/ab_switch.cpp")

if [ -f "$JET2/host/gpu.h" ]; then
    # -isystem: Jet2's headers are not ours to keep warning-free. host/posix gives them <windows.h>.
    includes+=(-isystem "$JET2/host" -isystem "$JET2/host/posix")
    tests+=("$here/test_records.cpp")
    sources+=("$gxm/texture_data.cpp" "$gxm/encode.cpp" "$gxm/decode.cpp" "$gxm/frame_slots.cpp")
else
    echo "SKIP record tests: no Jet2 clone at $JET2 (set JET2 to run them)"
fi

echo "== optimised"
g++ -std=c++17 -O2 "${warnings[@]}" -pthread "${includes[@]}" "${tests[@]}" "${sources[@]}" -o "$out/ring_tests"
"$out/ring_tests"

echo "== ThreadSanitizer"
g++ -std=c++17 -O1 -g -fsanitize=thread "${warnings[@]}" -pthread "${includes[@]}" "${tests[@]}" "${sources[@]}" \
    -o "$out/ring_tests_tsan"
# setarch -R: ThreadSanitizer of this GCC does not start with the newest kernels' address randomisation.
TSAN_OPTIONS=halt_on_error=1 RING_STRESS_RECORDS=1000000 setarch "$(uname -m)" -R "$out/ring_tests_tsan"

if [ -x "$VITASDK/bin/arm-vita-eabi-g++" ]; then
    echo "== Vita compile"
    for source in "${sources[@]}"; do
        "$VITASDK/bin/arm-vita-eabi-g++" -std=gnu++17 -O2 "${warnings[@]}" "${includes[@]}" \
            -c "$source" -o "$out/$(basename "$source" .cpp).vita.o"
        echo "compiled $(basename "$source")"
    done
fi
