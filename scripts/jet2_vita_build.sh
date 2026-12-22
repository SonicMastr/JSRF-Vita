#!/usr/bin/env bash
# Compiles the decompiled game (Jet2Decomp: the game, MUSASHI, CRI and the XDK's Win32 layer, XAPI; CC0,
# github.com/2Jet2Set/Jet2Decomp) natively for the PS Vita, in place of the static translation of the XBE. Run it in
# WSL from the repository root:
#
#   JET2DECOMP=/path/to/Jet2Decomp [XDK_INCLUDE=/path/to/xdk/include] bash scripts/jet2_vita_build.sh
#
# What it does today: copies the decompilation's src/ to a shadow tree, compiles every unit clang takes into
# build/jet2-vita/obj, archives them as libjet2game.a, and reports the units that fail with the first error of each
# kind. It does not link a program yet: the platform side (xd3d8, xdsound, xapi) is still bound to XBE addresses.
#
# Needs: VitaSDK (default /usr/local/vitasdk, or $VITASDK), clang 18 or newer, rsync. The decompilation and the XDK's
# headers are the user's own copies and are never committed (AGENTS rule 3); neither is anything under build/.
#
# Why clang and not VitaSDK's GCC: the source is written for Microsoft's 2002 compiler (__declspec, __int64,
# anonymous structures, MS bit-field layout), which clang takes with -fms-extensions and -mms-bitfields. Its ARMv7
# hard-float objects link with VitaSDK's ld and libraries (checked 2026-12-22).
set -euo pipefail

repo="$(cd "$(dirname "$0")/.." && pwd)"
decomp="${JET2DECOMP:?set JET2DECOMP to a checkout of Jet2Decomp}"
xdk="${XDK_INCLUDE:-}"
sdk="${VITASDK:-/usr/local/vitasdk}"
out="${JET2_VITA_BUILD:-$repo/build/jet2-vita}"
jobs="${JET2_JOBS:-$(nproc)}"
[ -d "$decomp/src/JSRF" ] || { echo "jet2 build: $decomp/src/JSRF is missing" >&2; exit 1; }
[ -x "$sdk/bin/arm-vita-eabi-ar" ] || { echo "jet2 build: VitaSDK is not at $sdk" >&2; exit 1; }
if [ -n "$xdk" ] && [ ! -e "$xdk/xtl.h" ] && [ ! -e "$xdk/XTL.h" ]; then
    echo "jet2 build: XDK_INCLUDE has no xtl.h" >&2; exit 1
fi

src="$out/src"; obj="$out/obj"; log="$out/log"
mkdir -p "$src" "$obj" "$log"
rsync -a --delete "$decomp/src/" "$src/"

# The fold stand-ins (Jet2Decomp docs/layout.md, "The fold") are naked x86 functions that only steer the 2002
# linker's sort of identical functions. Nothing calls them, so here each is an empty static function, and the
# fold_* and unwind_* units, which hold nothing else, are not compiled at all.
cat > "$src/fold.h" <<'FOLD'
#define UNUSED(n) static void fold_##n(void) {
#define RAW(n) static void fold_##n(void) {
#define REL(n)
#define BYTE(b)
#define NOP1
#define NOP2
#define NOP4
#define NOP8
#define NOP16
#define NOP32
#define NOP64
#define NOP128
#define NOP256
#define NOP512
#define END }
#define STOP }
#define FOLD_C
FOLD

python3 "$repo/jet2/vita/patch_source.py" "$src"

gcc_version="$(ls "$sdk/arm-vita-eabi/include/c++" | sort -V | tail -1)"
flags=(--target=armv7a-none-eabi -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -D__vita__ -D_XBOX
    --sysroot="$sdk/arm-vita-eabi"
    -isystem "$sdk/arm-vita-eabi/include/c++/$gcc_version"
    -isystem "$sdk/arm-vita-eabi/include/c++/$gcc_version/arm-vita-eabi"
    -isystem "$sdk/arm-vita-eabi/include"
    -fms-extensions -fdeclspec -mms-bitfields
    # wchar_t is 16 bits and an enum an int, as the Xbox's compiler had them: the game's structures hold both
    -fshort-wchar -fno-short-enums
    # __declspec(thread) variables (XAPI's last error) go through libgcc's __emutls_get_address, as our libraries'
    # thread-locals do: VitaSDK has no __aeabi_read_tp, which clang's default access calls
    -femulated-tls
    # The game reads structures in place from file data at any address (a ProgressNode at 0x8A392E2A on the device),
    # which x86 allows. On ARM the paired, multiple and VFP loads (LDRD, LDM, VLDR) fault off a word boundary, so no
    # pointer is assumed aligned: clang then loads through single words and NEON byte loads. Layouts do not change.
    -fmax-type-align=1
    # What the Xbox's compiler did and the ARM defaults do not: plain char is signed (unsigned in the ARM ABI), signed
    # arithmetic wraps, and an object may be read through a pointer of another type (the game reads floats as dwords
    # everywhere, CCubicCurve::Initialize for one). A float out of an integer's range converts as the ARM instruction
    # does instead of being undefined, and no multiply-add is fused.
    -fsigned-char -fwrapv -fno-strict-aliasing -fno-delete-null-pointer-checks
    -fno-strict-float-cast-overflow -ffp-contract=off
    -O2 -g -w -c -ferror-limit=40 -I"$src")
if [ -n "$xdk" ]; then
    # The XDK's include folder also holds Microsoft's C and C++ library headers. Here the C library is VitaSDK's, so
    # only the headers that neither VitaSDK nor clang has are copied, under lower-case names (the sources and the
    # XDK's own headers spell them in several cases, and this file system tells the cases apart).
    xdk_copy="$out/xdk"; rm -rf "$xdk_copy"; mkdir -p "$xdk_copy"
    clang_include="$(clang -print-resource-dir)/include"
    for header in "$xdk"/*; do
        base="$(basename "$header")"; lower="${base,,}"
        case "$lower" in *.h|*.inl) ;; *) continue ;; esac   # the names without a suffix are Microsoft's C++ library
        if [ -e "$sdk/arm-vita-eabi/include/$lower" ] || [ -e "$clang_include/$lower" ]; then continue; fi
        cp "$header" "$xdk_copy/$lower"
        [ "$base" = "$lower" ] || ln -sf "$lower" "$xdk_copy/$base"
        [ -e "$xdk_copy/${base^^}" ] || ln -sf "$lower" "$xdk_copy/${base^^}"
    done
    python3 "$repo/jet2/vita/patch_xdk.py" "$xdk_copy"
    flags+=(-include "$repo/jet2/vita/prelude.h" -idirafter "$repo/jet2/vita/include" -idirafter "$xdk_copy")
fi

casts="$repo/jet2/vita/x86_float_casts.py"
export obj log src casts
compile_unit() {
    local unit="$1"; shift
    local name; name="$(echo "${unit#"$src"/}" | tr '/' '_')"
    local compiler
    # CRI's C is C89: it calls functions it has not declared
    if [[ "$unit" == *.cpp ]]; then compiler=(clang++ -std=gnu++17 -Wno-c++11-narrowing); else compiler=(clang -std=gnu89); fi
    # The game's main (JSRF/Jet2.cpp) and XAPI's call of it (xapi0.c) take another name: main is the program's own
    # (jet2/vita/host), which sets up the platform and then starts XAPI's thread.
    case "$unit" in */JSRF/Jet2.cpp|*/XDK/Xapi/xapi0.c) compiler+=(-Dmain=jet2_game_main) ;; esac
    # In three steps, so that float-to-integer conversions can be made x86's between optimization and code generation
    # (jet2/vita/x86_float_casts.py): optimized IR, the rewrite, then code generation alone (no IR passes again,
    # which could fold the rewritten conversions back).
    if "${compiler[@]}" "$@" -emit-llvm -S "$unit" -o "$obj/$name.ll" 2> "$log/$name.err" &&
       python3 "$casts" "$obj/$name.ll" "$obj/$name.x86.ll" 2>> "$log/$name.err" &&
       clang "$@" -Xclang -disable-llvm-passes -x ir "$obj/$name.x86.ll" -o "$obj/$name.o" 2>> "$log/$name.err"; then
        rm -f "$log/$name.err"
    else
        rm -f "$obj/$name.o"
    fi
    rm -f "$obj/$name.ll" "$obj/$name.x86.ll"
}
export -f compile_unit

rm -f "$log"/*.err
# The engine's assembly functions in C++ (jet2/vita/engine, spec M28-D6) are units of the same library.
rm -rf "$src/ENGINE"; mkdir -p "$src/ENGINE"; cp "$repo"/jet2/vita/engine/*.cpp "$repo"/jet2/vita/engine/*.h "$src/ENGINE/"
units() {
    find "$src/JSRF" "$src/MUSASHI" "$src/CRI" "$src/ENGINE" "$src/XDK/Xapi" \
        "$src/XDK/XGraphics" "$src/XDK/Uuid" \( -name '*.cpp' -o -name '*.c' \) \
        -not -name 'fold_*' -not -name 'unwind_*' "$@"
}
units ${JET2_ONLY:+-path "*$JET2_ONLY*"} -print0 | xargs -0 -P "$jobs" -I{} bash -c 'compile_unit "$@"' _ {} "${flags[@]}"

total="$(units | wc -l)"
failed="$(find "$log" -name '*.err' | wc -l)"
rm -f "$out/libjet2game.a"
if [ "$failed" -lt "$total" ]; then
    find "$obj" -name '*.o' -print0 | xargs -0 "$sdk/bin/arm-vita-eabi-ar" rcs "$out/libjet2game.a"
fi
echo "jet2 build: $((total - failed)) of $total units compiled into $out/libjet2game.a"
# CRI's commons, as an object of the library (jet2/vita/commons.py).
python3 "$repo/jet2/vita/commons.py" "$decomp/src/CRI/data_00269A40.asm" "$out/cri_commons.S"
"$sdk/bin/arm-vita-eabi-gcc" -c "$out/cri_commons.S" -o "$obj/cri_commons.o"
"$sdk/bin/arm-vita-eabi-ar" r "$out/libjet2game.a" "$obj/cri_commons.o" 2>/dev/null
# The folded functions' aliases, for the link (jet2/vita/aliases.py).
find "$obj" -name '*.o' -print0 | xargs -0 python3 "$repo/jet2/vita/aliases.py" "$decomp/src/JSRF/aliases.asm" \
    "$sdk/bin/arm-vita-eabi-nm" "$sdk/bin/arm-vita-eabi-c++filt" "$out/aliases.ld"
if [ "$failed" -gt 0 ]; then
    echo "jet2 build: the first error of each failed unit, by kind:"
    find "$log" -name '*.err' -exec grep -h -m1 'error:' {} \; |
        sed -E 's/^[^ ]+ (fatal )?error: //' | sed -E "s/'[^']*'/'X'/g" | sort | uniq -c | sort -rn | head -30
    [ -z "$xdk" ] && echo "jet2 build: XDK_INCLUDE is not set, so every unit that includes <xtl.h> fails"
    exit 2
fi
