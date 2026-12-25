#!/usr/bin/env bash
# Builds and runs parts_test.cpp: the patched Prepare, on the PC, its parts against the full path. The patched Jet2
# sources are written and compiled under $HOME/.cache, outside the repository. Needs clang++ with 32-bit libraries
# (g++-multilib); without them, or without the Jet2 clone, it says so and passes. Run in WSL (device_cost/run.sh does).
#   bash jet2/port/tests/device_cost/prepare/run.sh
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
port="$(cd "$here/../../.." && pwd)"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
if [ ! -f "$JET2/host/device.cpp" ]; then
    echo "SKIP: $JET2/host/device.cpp not found; the patched Prepare is not run"
    exit 0
fi
out="${XDG_CACHE_HOME:-$HOME/.cache}/jet2-device-cost-tests/$(printf %s "$port" | sha1sum | cut -c1-12)/prepare"
mkdir -p "$out"
if ! echo 'int main() { return 0; }' | clang++ -m32 -x c++ - -o "$out/multilib" 2> /dev/null; then
    echo "SKIP: clang++ cannot build for 32 bits; the patched Prepare is not run"
    exit 0
fi

PYTHONDONTWRITEBYTECODE=1 python3 "$here/write_patched.py" "$JET2" "$out"
version="$(head -1 "$JET2/VERSION" | tr -d '\r')"
# 32 bits, as the Vita: the sources keep addresses in 32-bit words. The calling conventions mean nothing here.
flags=(-m32 -w -std=gnu++20 -O1 -fms-extensions -fdeclspec -mms-bitfields -fsigned-char -fwrapv -fno-strict-aliasing
    -ffp-contract=off -ffunction-sections -fdata-sections -D__stdcall= -D__cdecl= -D__fastcall= -DNOMINMAX
    "-DJET2_VERSION=\"$version\"" '-DMOTHER_SERVER=""' '-DMOTHER_KEY=""' '-DDISCORD_APP=""' -include stdlib.h
    -I"$out/pc" -I"$port/include" -I"$port/platform/include" -I"$JET2/host/posix" -I"$out/host" -I"$JET2/host"
    -I"$out/calls" -I"$port/calls" -I"$port/device" -include "$out/calls/rename.h")
objects=()
compile() {
    clang++ "${flags[@]}" ${3:-} -c "$1" -o "$out/$2.o"
    objects+=("$out/$2.o")
}
compile "$here/parts_test.cpp" parts_test
compile "$out/host/shaders.cpp" shaders
# textures.cpp for XDecodeTexture and the textures' epoch; its HostGetTexture gives way to the test's
compile "$out/host/textures.cpp" textures -DHostGetTexture=jet2_HostGetTexture
compile "$port/calls/device_state.cpp" device_state
compile "$port/calls/state_words.cpp" state_words
compile "$port/gxm/create_times.cpp" create_times   # ShaderFor times the writing of a source
for source in "$port"/device/*.cpp; do
    case "$source" in
        */hooks.cpp | */verify_thread.cpp) ;;
        *) compile "$source" "device_$(basename "$source" .cpp)" ;;
    esac
done
# What device.cpp names and no draw reaches (the window, the video, the game's side) stays unresolved: a call to it
# would crash the test, which is what is wanted of a stand-in that is missing.
clang++ -m32 -static "${objects[@]}" -o "$out/parts_test" -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all -pthread
for seed in 1 2 3 4 5; do
    "$out/parts_test" $seed 200000   # every draw: by parts and in full, the two compared
    # the check above makes everything again after each draw: what only builds up over draws made by parts shows when a
    # run by parts and a run in full are compared, a line a draw
    for mode in parts full; do
        "$out/parts_test" $seed 100000 $mode > "$out/$mode.txt"
    done
    if ! cmp -s "$out/parts.txt" "$out/full.txt"; then
        echo "prepare parts test: seed $seed: a run by parts and a run in full differ, first at:"
        diff "$out/parts.txt" "$out/full.txt" | head -4
        exit 1
    fi
done
echo "prepare parts test: by parts and in full, the same draws in 5 runs of 100000"
