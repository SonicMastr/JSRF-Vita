#!/usr/bin/env bash
# Runs one assembly test (spec M28-D6): the original unit of the decompilation, with its x86 assembly, against the
# C++ version in jet2/vita/engine, both built for 32-bit x86 Linux with clang. In WSL, from the repository root:
#
#   JET2DECOMP=... XDK_INCLUDE=... bash jet2/tests/asm_diff/run.sh <Unit> [more units to link, e.g. MUSASHI/MMath.cpp]
#
# <Unit> is the name without folder or suffix (SseHelpers): the original is found under the decompilation's src/, the
# C++ is jet2/vita/engine/<Unit>.cpp and the test jet2/tests/asm_diff/<Unit>_test.cpp. Extra units give the original
# the variables and functions it needs from other units; what is still undefined and never called is ignored.
# Needs the XDK header copy that scripts/jet2_vita_build.sh makes (run that once first), clang and gcc-multilib.
set -euo pipefail
repo="$(cd "$(dirname "$0")/../../.." && pwd)"
decomp="${JET2DECOMP:?set JET2DECOMP}"
xdk_copy="${JET2_VITA_BUILD:-$repo/build/jet2-vita}/xdk"
[ -e "$xdk_copy/xtl.h" ] || { echo "asm_diff: run scripts/jet2_vita_build.sh first ($xdk_copy is missing)" >&2; exit 1; }
unit="$1"; shift
original="$(find "$decomp/src/MUSASHI" "$decomp/src" -name "$unit.cpp" -not -name 'fold_*' | head -1)"
[ -n "$original" ] || { echo "asm_diff: no $unit.cpp in the decompilation" >&2; exit 1; }
work="${JET2_ASM_DIFF_BUILD:-$repo/build/jet2-asm-diff}/$unit"
mkdir -p "$work"
# -mfpmath=sse and no contraction: a float expression is computed in single precision, one rounded operation at a
# time, as the assembly's scalar SSE does. The x87 is still used where the original's assembly uses it.
# -fno-pic and -no-pie: position-independent code gives a naked function that reads a global a prologue that
# overwrites ECX, the first fastcall argument.
flags=(-m32 -fno-pic -msse2 -mfpmath=sse -ffp-contract=off -std=gnu++17 -fms-extensions -fdeclspec -mms-bitfields -fshort-wchar
    -O1 -g -w -c -include "$repo/jet2/vita/prelude.h" -I"$decomp/src" -I"$repo/jet2/vita/engine"
    -idirafter "$repo/jet2/vita/include" -idirafter "$xdk_copy")
objects=()
for source in "$original" "$@"; do
    case "$source" in /*) ;; *) source="$decomp/src/$source" ;; esac
    object="$work/original_$(basename "$source").o"
    # (_gcvt: Microsoft's name for gcvt, which MGameGL.cpp's debug text calls)
    clang++ "${flags[@]}" -D_gcvt=gcvt "$source" -o "$object"
    objects+=("$object")
done
clang++ "${flags[@]}" -O2 -DJET2_ENGINE_TEST "$repo/jet2/vita/engine/$unit.cpp" -o "$work/engine.o"
clang++ "${flags[@]}" -DJET2_ENGINE_TEST -I"$repo/jet2/tests/asm_diff" "$repo/jet2/tests/asm_diff/${unit}_test.cpp" -o "$work/test.o"
clang++ -m32 -no-pie "${objects[@]}" "$work/engine.o" "$work/test.o" -o "$work/test" -Wl,--unresolved-symbols=ignore-all -lm
"$work/test"
