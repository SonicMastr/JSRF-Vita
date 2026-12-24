#!/usr/bin/env bash
# Builds and runs the tests of the GXM renderer's device (the game thread's half) in WSL or Linux: once optimised with
# warnings as errors, once under ThreadSanitizer. Then compiles the device's sources for the Vita.
#
# The device is built against Jet2's gpu.h with device_patches.py applied to a copy (in the build folder; the clone is
# only read). JET2 names the clone; without it nothing runs.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../../.." && pwd)"
gxm="$repo/jet2/port/gxm"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
VITASDK="${VITASDK:-/usr/local/vitasdk}"
out="$repo/build/jet2-device-tests"
mkdir -p "$out"
# The patched copies of Jet2's files are Jet2's text, which stays outside the repository (AGENTS.md, "The Jet2-based
# PS Vita port"): one folder a worktree, so that two worktrees' runs do not meet.
patched="${JET2_DEVICE_TEST_PATCHED:-$HOME/.cache/jet2-port-tests/$(printf '%s' "$repo" | md5sum | cut -c1-8)/host_patched}"
mkdir -p "$patched"

if [ ! -f "$JET2/host/gpu.h" ]; then
    echo "SKIP device tests: no Jet2 clone at $JET2 (set JET2 to run them)"
    exit 0
fi

echo "== patches"
PYTHONDONTWRITEBYTECODE=1 python3 "$gxm/check_patches.py" --jet2 "$JET2" --out "$patched"

warnings=(-Wall -Wextra -Werror)
# -isystem: Jet2's headers are not ours to keep warning-free. The patched copy first; host/posix gives <windows.h>.
includes=(-I"$gxm" -I"$repo/external/doctest/doctest" -I"$repo/jet2/port/tests/bank" -I"$repo/jet2/port/tests/mem"
    -I"$repo/jet2/port/device" -I"$repo/jet2/port/tests/device_cost"
    -isystem "$patched" -isystem "$JET2/host" -isystem "$JET2/host/posix")
sources=()
for name in ring encode decode texture_data texture_formats textures textures_convert geometry targets memory \
    frame_slots bank programs resources stats alpha alpha_rows draw_census region copy_bench create_times \
    constant_plan scans scan_queue gpu_gxm; do
    sources+=("$gxm/$name.cpp")
done
# the device layer's view cull, whose answers the device carries (jet2/port/device/view_cull.h)
for name in position_program affine_run view_cull; do
    sources+=("$repo/jet2/port/device/$name.cpp")
done
tests=("$here/doctest_main.cpp" "$here/test_device.cpp" "$here/test_copy_bench.cpp" "$here/test_scans.cpp")

echo "== optimised"
g++ -std=c++17 -O2 "${warnings[@]}" -pthread "${includes[@]}" "-DJET2_TEST_FOLDER=\"$out\"" "${tests[@]}" \
    "${sources[@]}" -o "$out/device_tests"
"$out/device_tests"

echo "== ThreadSanitizer"
g++ -std=c++17 -O1 -g -fsanitize=thread "${warnings[@]}" -pthread "${includes[@]}" "-DJET2_TEST_FOLDER=\"$out\"" \
    "${tests[@]}" "${sources[@]}" -o "$out/device_tests_tsan"
# setarch -R: ThreadSanitizer of this GCC does not start with the newest kernels' address randomisation.
TSAN_OPTIONS=halt_on_error=1 setarch "$(uname -m)" -R "$out/device_tests_tsan"

if [ -x "$VITASDK/bin/arm-vita-eabi-g++" ]; then
    echo "== Vita compile"
    for source in "${sources[@]}" "$gxm/gpu_gxm_vita.cpp"; do
        "$VITASDK/bin/arm-vita-eabi-g++" -std=gnu++17 -O2 "${warnings[@]}" -mcpu=cortex-a9 -mfpu=neon "${includes[@]}" \
            -I"$repo/jet2/port/platform/include" -c "$source" -o "$out/$(basename "$source" .cpp).vita.o"
        echo "compiled $(basename "$source")"
    done
fi
