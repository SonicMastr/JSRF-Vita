#!/usr/bin/env bash
# Builds and runs the PC tests of the frame digest (jet2/port/digest) and of the tool that compares two runs' digest
# lines (digest/compare_runs.py), then compiles the digest for the Vita. Run in WSL:
#   bash jet2/port/tests/digest/run.sh
#
# JET2 names the user's Jet2 clone: only its headers are used (host/gpu.h, host/posix/windows.h); Jet2 has no licence
# file, so nothing of it is copied here.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../../.." && pwd)"
digest="$repo/jet2/port/digest"
gxm="$repo/jet2/port/gxm"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
VITASDK="${VITASDK:-/usr/local/vitasdk}"
# The worktree's own ignored build folder: a folder in /tmp would be shared by every worktree, and two of them
# testing at once could run each other's binaries. Nothing in it is ever deleted by this script.
out="$repo/build/jet2-digest-tests"

echo "== compare_runs.py"
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s "$here" -p 'test_*.py'

if [ ! -f "$JET2/host/gpu.h" ]; then
    echo "SKIP: $JET2/host/gpu.h not found; set JET2 to the Jet2 clone"
    exit 0
fi
mkdir -p "$out"

warnings=(-Wall -Wextra -Werror)
# -isystem: Jet2's headers are not ours to keep warning-free. host/posix gives them <windows.h>.
includes=(-I"$digest" -I"$gxm" -I"$here" -I"$repo/external/doctest/doctest"
          -isystem "$JET2/host" -isystem "$JET2/host/posix")

# texture_data.cpp: the layout of the data CreateTexture is given, which the digest walks as the renderer does.
g++ -std=c++17 -O2 "${warnings[@]}" "${includes[@]}" "$here"/*.cpp "$digest"/*.cpp "$gxm/texture_data.cpp" \
    -o "$out/digest_tests"
"$out/digest_tests" "$@"

if [ -x "$VITASDK/bin/arm-vita-eabi-g++" ]; then
    echo "== Vita compile"
    # As the port builds its host units, the Vita's <windows.h> stands before Jet2's POSIX one.
    for source in "$digest"/*.cpp; do
        "$VITASDK/bin/arm-vita-eabi-g++" -std=gnu++17 -O2 "${warnings[@]}" -Wframe-larger-than=16384 \
            -mcpu=cortex-a9 -mfpu=neon -I"$repo/jet2/port/platform/include" "${includes[@]}" \
            -c "$source" -o "$out/$(basename "$source" .cpp).vita.o"
    done
    echo "Vita compile check: OK"
else
    echo "Vita compile check skipped: no VitaSDK at $VITASDK"
fi
