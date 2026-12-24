#!/usr/bin/env bash
# Plays looping music through CRI's ADX library for hours of simulated time on the PC, in WSL:
#
#   JET2=/path/to/Jet2 bash jet2/port/tests/music/run.sh
#
# The library is the patched copy the port builds (build/shadow.py), made from the user's Jet2 clone into
# $JSRF_MUSIC_BUILD, outside the repository (Jet2 has no licence). The console under it is faked here: a virtual clock,
# overlapped reads and DirectSound buffers. 32-bit, as on the Vita.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
export JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
out="${JSRF_MUSIC_BUILD:-$HOME/.cache/jet2-port-music}"

if [ ! -f "$JET2/build.py" ]; then
    echo "SKIP the music test: no Jet2 clone at $JET2 (set JET2 to run it)"
    exit 0
fi
mkdir -p "$out/obj"
# The patched copy goes when the script ends, however it ends: nothing of Jet2 is kept.
trap 'python3 -B "$here/prepare_cri.py" "$out" --clean' EXIT
PYTHONDONTWRITEBYTECODE=1 python3 -B "$here/prepare_cri.py" "$out" >/dev/null
src="$out/shadow/src"

cri=()
for source in "$src"/CRI/*.c; do
    object="$out/obj/$(basename "$source" .c).o"
    # -w: Jet2's code is not ours to keep warning-free.
    gcc -m32 -O1 -g -w -include "$JET2/x64/include/ptr32.h" -include "$here/shim/pre.h" -I"$here/shim" \
        -I"$src/CRI" -c "$source" -o "$object"
    cri+=("$object")
done
gcc -m32 -c "$out/cri_commons.S" -o "$out/obj/cri_commons.o"

g++ -m32 -std=c++17 -O1 -g -Wall -Wextra -Werror -I"$here" -I"$out" -I"$here/../../audio" \
    "$here/test_music.cpp" "$here/fake_console.cpp" "$here/../../audio/stream_watch.cpp" "${cri[@]}" \
    "$out/obj/cri_commons.o" -Wl,-z,noexecstack -o "$out/music_test"
"$out/music_test" "$@"
