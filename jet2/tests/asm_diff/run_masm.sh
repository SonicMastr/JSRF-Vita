#!/usr/bin/env bash
# Runs the assembly test of a MASM unit (spec M28-D6), as run.sh does for a .cpp unit: the original .asm of the
# decompilation, converted by masm_to_gas.py, against the C++ version in jet2/vita/engine, both for 32-bit x86 Linux.
# In WSL, from the repository root:
#
#   JET2DECOMP=... bash jet2/tests/asm_diff/run_masm.sh <Unit>        (MatrixStack, MatrixQuaternions)
#
# The test defines the globals the assembly uses. Needs the XDK header copy that scripts/jet2_vita_build.sh makes,
# python3, clang and gcc-multilib.
set -euo pipefail
repo="$(cd "$(dirname "$0")/../../.." && pwd)"
decomp="${JET2DECOMP:?set JET2DECOMP}"
xdk_copy="${JET2_VITA_BUILD:-$repo/build/jet2-vita}/xdk"
[ -e "$xdk_copy/xtl.h" ] || { echo "asm_diff: run scripts/jet2_vita_build.sh first ($xdk_copy is missing)" >&2; exit 1; }
unit="$1"
original="$(find "$decomp/src" -name "$unit.asm" | head -1)"
[ -n "$original" ] || { echo "asm_diff: no $unit.asm in the decompilation" >&2; exit 1; }
work="${JET2_ASM_DIFF_BUILD:-$repo/build/jet2-asm-diff}/$unit"
mkdir -p "$work"
flags=(-m32 -msse2 -mfpmath=sse -ffp-contract=off -std=gnu++17 -fms-extensions -fdeclspec -mms-bitfields -fshort-wchar
    -O1 -g -w -c -include "$repo/jet2/vita/prelude.h" -I"$decomp/src" -I"$repo/jet2/vita/engine"
    -idirafter "$repo/jet2/vita/include" -idirafter "$xdk_copy")
python3 "$repo/jet2/tests/asm_diff/masm_to_gas.py" "$original" "$work/original.s"
clang -m32 -c "$work/original.s" -o "$work/original.o"
clang++ "${flags[@]}" -O2 -DJET2_ENGINE_TEST "$repo/jet2/vita/engine/$unit.cpp" -o "$work/engine.o"
clang++ "${flags[@]}" -DJET2_ENGINE_TEST -I"$repo/jet2/tests/asm_diff" \
    "$repo/jet2/tests/asm_diff/${unit}_test.cpp" -o "$work/test.o"
clang++ -m32 "$work/original.o" "$work/engine.o" "$work/test.o" -o "$work/test" -lm
"$work/test"
