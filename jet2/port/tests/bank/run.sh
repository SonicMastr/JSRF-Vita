#!/usr/bin/env bash
# Builds and runs the tests of the shader bank's run-time side (jet2/port/gxm bank) in WSL or Linux, then compiles the
# sources for the Vita when VitaSDK is installed.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../../.." && pwd)"
gxm="$repo/jet2/port/gxm"
VITASDK="${VITASDK:-/usr/local/vitasdk}"
out="$repo/build/jet2-bank-tests"
mkdir -p "$out"

warnings=(-Wall -Wextra -Werror)
includes=(-I"$gxm" -I"$here" -I"$repo/external/doctest/doctest")
tests=("$here/doctest_main.cpp" "$here/test_bank.cpp")
sources=("$gxm/bank.cpp")
vita_sources=("$gxm/bank.cpp")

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
