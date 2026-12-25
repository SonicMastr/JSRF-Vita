#!/usr/bin/env bash
# The tests of how the game's sound calls reach the mixer (audio/link_patches.py, audio/voice_link.h), run by
# ../run.sh. Jet2's sound.cpp is patched under the build folder, compiled there, and removed again when the script
# ends: nothing of it is kept, and nothing goes into the repository.
#
#   JET2=<clone> bash link/run.sh <out folder>
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
port="$(cd "$here/../../.." && pwd)"
audio="$port/audio"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
out="$1/link"
mkdir -p "$out"
trap 'rm -f "$out/sound_new.cpp" "$out/sound_today.cpp" "$out/sound_before.cpp" "$out/spatial_new.cpp"' EXIT

export JET2
# new: as the port builds it; today: with Jet2's own loops (no audio/mixer_patches.py); before: without the link
python3 -B "$here/patched_sound.py" "$out/sound_new.cpp"
python3 -B "$here/patched_sound.py" "$out/spatial_new.cpp"
python3 -B "$here/patched_sound.py" "$out/sound_today.cpp" --today
python3 -B "$here/patched_sound.py" "$out/sound_before.cpp" --before

engine=(gp_decode gp_alu gp_ops gp_engine gp_dma gp_kernels gp_kernels_mix gp_kernels_delay gp_kernels_filters)
# -w: Jet2's text is in these, and is not ours to keep warning-free; the port's headers are checked by vita_check.cpp
common=(-std=c++17 -w -pthread -I"$here/shim" -I"$port/include" -I"$audio" -I"$JET2/host")

# build <name> <sound.cpp> <spatial source> <driver> <extra flags...>
build() {
    local name="$1" sound="$2" spatial="$3" driver="$4"
    shift 4
    local sources=("$driver" "$spatial")
    for part in "${engine[@]}"; do sources+=("$audio/$part.cpp"); done
    g++ "${common[@]}" "$@" -DSOUND_SOURCE="\"$sound\"" "${sources[@]}" -o "$out/$name"
}

# The calls that only set or read return while the mixer holds its lock.
build no_wait "$out/sound_new.cpp" "$out/spatial_new.cpp" "$here/test_no_wait.cpp" -O1
"$out/no_wait"

# Calls that come in the middle of a voice's mix (test_spatial.cpp's hook): none lost, none out of order.
build order "$out/sound_new.cpp" "$here/test_spatial.cpp" "$here/test_order.cpp" -O1 -I"$JET2/host"
"$out/order"

# The mixer and two callers on threads of their own, under ThreadSanitizer (which wants a fixed address layout:
# setarch) and AddressSanitizer (freed sample memory and buffers).
for sanitizer in thread address; do
    build "threads_$sanitizer" "$out/sound_new.cpp" "$out/spatial_new.cpp" "$here/test_threads.cpp" -O1 -g -fsanitize="$sanitizer"
    for xbox in 0 1; do
        TSAN_OPTIONS="halt_on_error=1 suppressions=$here/tsan.supp" setarch "$(uname -m)" -R "$out/threads_$sanitizer" 100000 "$xbox"
    done
done

# The same calls give the same samples and the same values read back with the link as without it.
build same_new "$out/sound_today.cpp" "$JET2/host/spatial.cpp" "$here/test_same_samples.cpp" -O2
build same_before "$out/sound_before.cpp" "$JET2/host/spatial.cpp" "$here/test_same_samples.cpp" -O2
for case in "0 0" "1 0" "3 0" "0 1"; do
    read -r output xbox <<<"$case"
    "$out/same_before" "$out/before.bin" 30000 "$output" "$xbox"
    "$out/same_new" "$out/new.bin" 30000 "$output" "$xbox"
    cmp "$out/before.bin" "$out/new.bin"
    echo "output $output, xboxdsp $xbox: the same $(stat -c %s "$out/new.bin") bytes"
done
rm -f "$out/before.bin" "$out/new.bin"   # the game's sound code made them

# The mixer as the port builds it against Jet2's own loops (without audio/mixer_patches.py): the same play positions and
# states, and the sound within -90 dB.
build mixer_today "$out/sound_today.cpp" "$JET2/host/spatial.cpp" "$here/test_mixer_compare.cpp" -O2
build mixer_new "$out/sound_new.cpp" "$out/spatial_new.cpp" "$here/test_mixer_compare.cpp" -O2

# compare <frames> <voice> <output> <xboxdsp>
compare() {
    "$out/mixer_today" "$out/before.bin" "$out/before.pos" "$1" "$2" "$3" "$4"
    "$out/mixer_new" "$out/new.bin" "$out/new.pos" "$1" "$2" "$3" "$4"
    cmp "$out/before.pos" "$out/new.pos"
    echo "voice $2, output $3, xboxdsp $4: the same positions"
    python3 -B "$here/compare_mixers.py" "$out/before.bin" "$out/new.bin"
}
for case in "0 0" "1 0" "3 0" "0 1"; do
    read -r output xbox <<<"$case"
    compare 12000 -1 "$output" "$xbox"
done
for voice in $(seq 0 12); do compare 4000 "$voice" 0 0; done
# loud: the limiter turns the sum down now and then
compare 8000 -2 0 0
rm -f "$out/before.bin" "$out/new.bin" "$out/before.pos" "$out/new.pos"   # the game's sound code made them
