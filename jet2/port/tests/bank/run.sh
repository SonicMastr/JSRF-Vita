#!/usr/bin/env bash
# Builds and runs the tests of the shader bank's run-time side (jet2/port/gxm bank and programs) in WSL or Linux, then
# compiles the sources for the Vita when VitaSDK is installed.
#
# programs.h includes Jet2's host/gpu.h from the user's clone (never copied here: Jet2 has no licence file). JET2 names
# the clone; without it only the bank's own tests run.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../../.." && pwd)"
gxm="$repo/jet2/port/gxm"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
VITASDK="${VITASDK:-/usr/local/vitasdk}"
out="$repo/build/jet2-bank-tests"
mkdir -p "$out"

warnings=(-Wall -Wextra -Werror)
includes=(-I"$gxm" -I"$here" -I"$repo/external/doctest/doctest")
tests=("$here/doctest_main.cpp" "$here/test_bank.cpp")
sources=("$gxm/bank.cpp" "$gxm/vertex_layout.cpp")
vita_sources=("$gxm/bank.cpp" "$gxm/vertex_layout.cpp")

if [ -f "$JET2/host/gpu.h" ]; then
    # -isystem: Jet2's headers are not ours to keep warning-free. host/posix gives them <windows.h>.
    includes+=(-isystem "$JET2/host" -isystem "$JET2/host/posix")
    tests+=("$here/test_programs.cpp")
    sources+=("$gxm/programs.cpp")
    vita_sources+=("$gxm/programs.cpp" "$gxm/programs_vita.cpp")
else
    echo "SKIP program tests: no Jet2 clone at $JET2 (set JET2 to run them)"
fi

# The bank builder's packer against this loader, with programs that are a GXP header and nothing else.
python3 "$here/pack_sample.py" "$out/packed.jet2gxm"
export JET2_PACKED_BANK="$out/packed.jet2gxm"
export JET2_TEST_FOLDER="$out"

echo "== tests"
g++ -std=c++17 -O2 "${warnings[@]}" -pthread "${includes[@]}" "${tests[@]}" "${sources[@]}" -o "$out/bank_tests"
"$out/bank_tests"

if [ -x "$VITASDK/bin/arm-vita-eabi-g++" ]; then
    echo "== Vita compile"
    for source in "${vita_sources[@]}"; do
        "$VITASDK/bin/arm-vita-eabi-g++" -std=gnu++17 -O2 "${warnings[@]}" "${includes[@]}" \
            -c "$source" -o "$out/$(basename "$source" .cpp).vita.o"
        echo "compiled $(basename "$source")"
    done
fi
