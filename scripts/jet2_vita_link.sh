#!/usr/bin/env bash
# Links the program built from the decompiled game (spec M28) and packs its VPK. Run it in WSL after
# scripts/jet2_vita_build.sh (the game's library) and the Vita build of the repository's own libraries.
#
#   JET2_VITA_BUILD  output of jet2_vita_build.sh: libjet2game.a, src/, xdk/   (default build/jet2-vita; only read)
#   JET2_VITA_LIBS   a Vita CMake build tree of the libraries                  (default build/vita; only read)
#   JET2_VITA_LINK   where this script writes                                  (default $JET2_VITA_BUILD/link)
#   JET2DECOMP       the decompilation's root, for src/JSRF/aliases.asm       (default the build's copy)
#   VITASDK          default /usr/local/vitasdk
#
# Result: $JET2_VITA_LINK/jsrf_source.vpk (title JSRF00004). It holds no game data.
set -eu

repo="$(cd "$(dirname "$0")/.." && pwd)"
sdk="${VITASDK:-/usr/local/vitasdk}"
build="${JET2_VITA_BUILD:-$repo/build/jet2-vita}"
libs_tree="${JET2_VITA_LIBS:-$repo/build/vita}"
out="${JET2_VITA_LINK:-$build/link}"
bin="$sdk/bin"
export VITASDK="$sdk" PATH="$bin:$PATH"

[ -f "$build/libjet2game.a" ] || { echo "no $build/libjet2game.a: run scripts/jet2_vita_build.sh first"; exit 1; }
[ -f "$libs_tree/host_common/libjsrf_host_common.a" ] || { echo "no Vita libraries in $libs_tree"; exit 1; }
mkdir -p "$out/obj/game" "$out/obj/host" "$out/obj/platform" "$out/log" "$out/vpk"
# Objects are kept between runs: a host or platform file is compiled again only when it, or any header of ours, is
# newer than its object, and the game's objects are unpacked again only when the game library is newer than the copy
# made from them. JET2_LINK_CLEAN=1 starts over.
if [ -n "${JET2_LINK_CLEAN:-}" ]; then
    rm -f "$out"/obj/game/*.o "$out"/obj/host/*.o "$out"/obj/platform/*.o "$out/libjet2game.a"
fi
rm -f "$out"/log/*.err "$out/jsrf_source.vpk"
jobs="${JET2_JOBS:-$(nproc)}"
# The newest header an object of ours can depend on (the libraries' own headers change with a library rebuild).
newest_header="$(find "$repo/jet2/vita" "$repo/host_common" "$repo/host_native" "$repo/libs" \
    \( -name '*.h' -o -name '*.hpp' -o -name '*.inc' \) -printf '%T@ %p\n' | sort -n | tail -1 | cut -d' ' -f2-)"

# ---- Compilers ----

# Code against our own headers: GCC, as the libraries are built (cmake/vita_build.cmake).
gcc_flags=(-O2 -g -Wall -Wextra -Werror -fno-exceptions -ffp-contract=off -Wno-psabi -c -DJSRF_RHI_GXM_AVAILABLE
    -I"$repo/jet2/vita/platform" -I"$repo/host_common" -I"$repo/host_native"
    -I"$libs_tree/libs/rhi/generated/gxm_identity" -I"$repo/libs/xd3d8/back/include"
    -I"$repo/libs/rhi/src" -I"$repo/libs/xplat/src")
for library in xmem xkrnl xplat xapi xd3d8 xdsound rhi xshader xgraphics; do
    gcc_flags+=(-I"$repo/libs/$library/include")
done

# Code against the decompilation's headers, or with the game's 16-bit wchar_t: the game's flags
# (scripts/jet2_vita_build.sh, which this list copies).
gcc_version="$(ls "$sdk/arm-vita-eabi/include/c++" | sort -V | tail -1)"
game_flags=(--target=armv7a-none-eabi -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -D__vita__ -D_XBOX
    --sysroot="$sdk/arm-vita-eabi"
    -isystem "$sdk/arm-vita-eabi/include/c++/$gcc_version"
    -isystem "$sdk/arm-vita-eabi/include/c++/$gcc_version/arm-vita-eabi"
    -isystem "$sdk/arm-vita-eabi/include"
    -fms-extensions -fdeclspec -mms-bitfields -fshort-wchar -fno-short-enums -femulated-tls
    -O2 -g -w -c -ferror-limit=20 -I"$build/src" -I"$repo/jet2/vita/platform")
if [ -d "$build/xdk" ]; then
    game_flags+=(-include "$repo/jet2/vita/prelude.h" -idirafter "$repo/jet2/vita/include" -idirafter "$build/xdk")
fi

# compile <source> <object>: picks the compiler by what the source includes; leaves the errors in $out/log.
compile() {
    local source="$1" object="$2" log
    log="$out/log/$(basename "$source").err"
    if [ -e "$object" ] && [ "$object" -nt "$source" ] && [ "$object" -nt "$newest_header" ]; then return 0; fi
    local command
    if [[ "$source" == *.c ]]; then
        command=(clang -std=gnu89 "${game_flags[@]}")
    elif grep -qE '#include "(JSRF|MUSASHI|CRI|XDK)/' "$source"; then
        command=(clang++ -std=gnu++17 "${game_flags[@]}")
    else
        command=("$bin/arm-vita-eabi-g++" -std=gnu++20 "${gcc_flags[@]}")
    fi
    if "${command[@]}" "$source" -o "$object" 2> "$log"; then rm -f "$log"; else rm -f "$object"; return 1; fi
}

# ---- Our files (a failure stops the script) and the platform's (a failure is listed and skipped) ----

failed=()
# An object kept from an earlier run whose source is gone would still be linked: drop it.
for object in "$out"/obj/host/*.o "$out"/obj/platform/*.o; do
    [ -e "$object" ] || continue
    name="$(basename "$object" .o)"
    [ -e "$repo/jet2/vita/host/$name" ] || [ -e "$repo/jet2/vita/platform/$name" ] ||
        [ -e "$repo/host_native/vita/$name.cpp" ] || rm -f "$object"
done
# Side by side, at most $jobs at once; the checks come after all have finished.
for source in "$repo"/jet2/vita/host/*.cpp; do
    while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n; done
    compile "$source" "$out/obj/host/$(basename "$source").o" &
done
for source in "$repo"/jet2/vita/platform/*.c "$repo"/jet2/vita/platform/*.cpp; do
    [ -e "$source" ] || continue
    while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n; done
    compile "$source" "$out/obj/platform/$(basename "$source").o" &
done
wait
for source in "$repo"/jet2/vita/host/*.cpp; do
    [ -e "$out/obj/host/$(basename "$source").o" ] || { cat "$out/log/$(basename "$source").err"; exit 1; }
done
# The recompiled build's Vita helpers that do not depend on the translation. budget.cpp also sets the heap and main
# stack sizes of that build; this program sets its own (jet2/vita/host/memory_budget.cpp), so those two are renamed.
for name in budget frame_arenas; do
    object="$out/obj/host/$name.o"
    if [ -e "$object" ] && [ "$object" -nt "$repo/host_native/vita/$name.cpp" ] && [ "$object" -nt "$newest_header" ]; then
        continue
    fi
    "$bin/arm-vita-eabi-g++" -std=gnu++20 "${gcc_flags[@]}" \
        -D_newlib_heap_size_user=jet2_unused_heap_size -DsceUserMainThreadStackSize=jet2_unused_main_stack_size \
        "$repo/host_native/vita/$name.cpp" -o "$out/obj/host/$name.o"
done
for source in "$repo"/jet2/vita/platform/*.c "$repo"/jet2/vita/platform/*.cpp; do
    [ -e "$source" ] || continue
    [ -e "$out/obj/platform/$(basename "$source").o" ] || failed+=("$source")
done

# ---- The game's library, with this program's names ----

if [ ! -e "$out/libjet2game.a" ] || [ "$build/libjet2game.a" -nt "$out/libjet2game.a" ]; then
rm -f "$out"/obj/game/*.o
(cd "$out/obj/game" && "$bin/arm-vita-eabi-ar" x "$build/libjet2game.a")
# An engine unit added after the library was built.
for source in "$repo"/jet2/vita/engine/*.cpp; do
    object="$out/obj/game/ENGINE_$(basename "$source").o"
    [ -e "$object" ] || compile "$source" "$object" || failed+=("$source")
done

# main is this program's: the game's is jet2_game_main (built with -Dmain=, its definition is a mangled C++ name).
for name in JSRF_Jet2.cpp.o XDK_Xapi_xapi0.c.o; do
    # Two runs: objcopy takes one new name only once per run.
    "$bin/arm-vita-eabi-objcopy" --redefine-sym main=jet2_game_main "$out/obj/game/$name"
    "$bin/arm-vita-eabi-objcopy" --redefine-sym _Z14jet2_game_mainv=jet2_game_main "$out/obj/game/$name"
done
# The C runtime's start-up is jet2/vita/host/game_entry.cpp's, which also runs the game's C++ constructors at the
# point the Xbox ran them.
"$bin/arm-vita-eabi-objcopy" --redefine-sym _cinit=jet2_cinit --redefine-sym _rtinit=jet2_rtinit \
    "$out/obj/game/XDK_Xapi_xapi0.c.o"
printf '%s\0' "$out"/obj/game/*.o |
    xargs -0 -P "$jobs" -n 1 "$bin/arm-vita-eabi-objcopy" --rename-section .init_array=jet2_ctors
rm -f "$out/libjet2game.a"
"$bin/arm-vita-eabi-ar" rcs "$out/libjet2game.a" "$out"/obj/game/*.o
fi

# ---- Linker scripts: the folded functions' names and the platform's ----

decomp_src="${JET2DECOMP:+$JET2DECOMP/src}"   # JET2DECOMP is the decompilation's root, as for jet2_vita_build.sh
aliases_asm="${decomp_src:-$build/src}/JSRF/aliases.asm"
python3 "$repo/jet2/vita/aliases.py" "$aliases_asm" "$bin/arm-vita-eabi-nm" "$bin/arm-vita-eabi-c++filt" \
    "$out/aliases.ld" "$out"/obj/game/*.o

library() { echo "$libs_tree/libs/$1/lib$1.a"; }
shopt -s nullglob
platform_objects=("$out"/obj/platform/*.o "$out"/obj/host/*.o)
python3 "$repo/jet2/vita/platform_aliases.py" "$bin/arm-vita-eabi-nm" "$bin/arm-vita-eabi-c++filt" \
    "$out/platform.ld" "$out/unbound.txt" --game "$out"/obj/game/*.o "${platform_objects[@]}" \
    --libs "$(library xd3d8)" "$(library xdsound)" "$(library xapi)" "$(library xkrnl)"

# ---- Link ----

# Given as inputs, not with -T: -T would replace the SDK's linker script, these only add names to it.
scripts=("$out/aliases.ld" "$out/platform.ld")
mapfile -t our_libraries < <(find "$libs_tree/host_common" "$libs_tree/libs" -name '*.a' | sort)
# libs/xplat's options (its CMakeLists.txt): newlib's printf family is wrapped, and pthread is linked whole.
xplat_options=(-Wl,--wrap=_svfprintf_r -Wl,--wrap=_vfprintf_r -Wl,--wrap=vfprintf -Wl,-u,__wrap__svfprintf_r
    -Wl,-u,__wrap__vfprintf_r -Wl,-u,__wrap_vfprintf)
sdk_libraries=(SDL3 vitaGL vitashark SceShaccCgExt taihen_stub mathneon SceShaccCg_stub SceGxm_stub SceDisplay_stub
    SceCtrl_stub SceTouch_stub SceAudio_stub SceAudioIn_stub SceKernelDmacMgr_stub SceAppMgr_stub
    SceCommonDialog_stub SceSysmodule_stub SceMotion_stub SceHid_stub SceIme_stub ScePower_stub SceProcessmgr_stub
    SceAppUtil_stub SceRazorCapture_stub SceCamera_stub m)

link_status=0
# The game's objects have 16-bit wchar_t and int-sized enums on purpose; no wide string or enum of theirs crosses into
# the libraries, so ld's warnings about the mix are off.
"$bin/arm-vita-eabi-g++" -Wl,-q -Wl,-z,max-page-size=0x10000 -Wl,--no-wchar-size-warning -Wl,--no-enum-size-warning \
    -Wl,--no-warn-execstack ${JET2_LINK_OPTIONS:-} "${xplat_options[@]}" -o "$out/jsrf_source.elf" \
    "${platform_objects[@]}" -Wl,--whole-archive "$out/libjet2game.a" -Wl,--no-whole-archive "${scripts[@]}" \
    -Wl,--start-group "${our_libraries[@]}" -Wl,--end-group "${sdk_libraries[@]/#/-l}" \
    -Wl,--whole-archive -lpthread -Wl,--no-whole-archive > "$out/log/link.log" 2>&1 || link_status=$?

if [ "${#failed[@]}" -gt 0 ]; then
    echo "jet2 link: these files did not compile and were left out:"
    printf '  %s\n' "${failed[@]}"
fi
if [ "$link_status" -ne 0 ]; then
    grep -o "undefined reference to \`[^']*'" "$out/log/link.log" |
        sed -E "s/undefined reference to \`//; s/'$//" | sort -u > "$out/log/undefined.txt"
    echo "jet2 link: failed; $(wc -l < "$out/log/undefined.txt") undefined names:"
    cat "$out/log/undefined.txt"
    grep -v "undefined reference" "$out/log/link.log" | grep -iE "error|cannot|multiple definition" | head -20 || true
    exit 2
fi

# ---- The VPK, as cmake's jsrf-native target makes it (VitaSDK's vita.cmake: an unsafe, compressed SELF) ----

title="JSRF (source build)"
"$bin/vita-elf-create" "$out/jsrf_source.elf" "$out/jsrf_source.velf"
"$bin/vita-make-fself" -c "$out/jsrf_source.velf" "$out/vpk/eboot.bin"
"$bin/vita-mksfoex" -s APP_VER=01.00 -s TITLE_ID=JSRF00004 "$title" "$out/vpk/param.sfo"
# The art generator's alphabet lacks letters of the title, so the images say this instead.
python3 "$repo/apps/vita_smoke/livearea/make_placeholder_art.py" "$out/vpk" "JSRF NATIVE"
"$bin/vita-pack-vpk" -s "$out/vpk/param.sfo" -b "$out/vpk/eboot.bin" \
    -a "$out/vpk/icon0.png=sce_sys/icon0.png" \
    -a "$out/vpk/bg.png=sce_sys/livearea/contents/bg.png" \
    -a "$out/vpk/startup.png=sce_sys/livearea/contents/startup.png" \
    -a "$repo/apps/vita_smoke/livearea/template.xml=sce_sys/livearea/contents/template.xml" \
    "$out/jsrf_source.vpk"
echo "jet2 link: $out/jsrf_source.vpk"
