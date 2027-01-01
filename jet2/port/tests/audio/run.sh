#!/usr/bin/env bash
# Builds and runs the tests of jet2/port/audio in WSL or Linux (GCC, -O2, warnings as errors), then compiles the
# sources for the Vita when VitaSDK is installed.
#
#   JET2=/path/to/Jet2 [JSRF_DISC=/path/to/disc] bash jet2/port/tests/audio/run.sh
#
# JET2 names the user's Jet2 clone: its interpreter is the reference, compiled from there (never copied here: Jet2 has
# no licence file). Without it the differential tests and the check of sound.cpp's edits are skipped. JSRF_DISC names
# the user's extracted disc: its effects image (Media/Sounds/dsstdfx.bin) is read at run time for the image tests, which
# are skipped without it. Nothing derived from the image is written into the repository; the build folder is outside it.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../../.." && pwd)"
audio="$repo/jet2/port/audio"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
VITASDK="${VITASDK:-/usr/local/vitasdk}"
out="${JSRF_AUDIO_BUILD:-$HOME/.cache/jet2-port-audio/tests}"
mkdir -p "$out"

warnings=(-Wall -Wextra -Werror)
includes=(-I"$audio" -I"$here" -I"$repo/external/doctest/doctest")
engine=("$audio/gp_decode.cpp" "$audio/gp_alu.cpp" "$audio/gp_ops.cpp" "$audio/gp_engine.cpp" "$audio/gp_dma.cpp"
    "$audio/gp_kernels.cpp" "$audio/gp_kernels_mix.cpp" "$audio/gp_kernels_delay.cpp" "$audio/gp_kernels_filters.cpp"
    "$audio/effects_path.cpp" "$audio/reverb_stages.cpp" "$audio/reverb_effect.cpp")
tests=("$here/test_main.cpp" "$here/test_snippets.cpp" "$here/test_timing.cpp"
    "$here/test_mixer_math.cpp" "$here/test_effects_path.cpp" "$here/test_voice_cache.cpp"
    "$here/test_word_vectors.cpp" "$here/test_resampler.cpp" "$here/test_voice_position.cpp" "$here/test_gain_ramp.cpp")
glue=("$audio/sound_timing.cpp")  # the parts of the port's sound glue that are plain C++

reference=()
if [ -f "$JET2/host/dsp56300.cpp" ]; then
    # -isystem: Jet2's headers and the parts cut from its sound.cpp are not ours to keep warning-free.
    python3 -B "$here/extract_from_jet2.py" "$JET2" "$out/image_load.inc"
    includes+=(-isystem "$JET2/host" -isystem "$out")
    reference=("$out/dsp56300.o")
    g++ -std=c++17 -O2 -w -I"$JET2/host" -c "$JET2/host/dsp56300.cpp" -o "$out/dsp56300.o"
    tests+=("$here/test_step.cpp" "$here/test_dma.cpp" "$here/test_image.cpp" "$here/test_kernels.cpp"
        "$here/test_direct_image.cpp" "$here/test_reverb_image.cpp" "$here/test_reverb_effect.cpp")
else
    echo "SKIP differential tests: no Jet2 clone at $JET2 (set JET2 to run them)"
fi

# The edits of Jet2's sound.cpp (sound_patches.py), applied to the clone's file in memory.
if [ -f "$JET2/host/sound.cpp" ]; then
    echo "== the edits of sound.cpp"
    JET2="$JET2" python3 -B "$here/test_sound_patches.py"
else
    echo "SKIP the edits of sound.cpp: no Jet2 clone at $JET2 (set JET2 to check them)"
fi

# How the game's sound calls reach the mixer without waiting for it (link_patches.py, voice_link.h), on the patched
# sound.cpp itself: no wait, the order of calls, two callers and the mixer under the sanitizers, and the same samples.
if [ -f "$JET2/host/sound.cpp" ]; then
    echo "== the game's sound calls and the mixer"
    JET2="$JET2" bash "$here/link/run.sh" "$out"
fi

echo "== 64-bit, optimised"
g++ -std=c++17 -O2 "${warnings[@]}" "${includes[@]}" "${tests[@]}" "${engine[@]}" "${glue[@]}" "${reference[@]}" \
    -o "$out/audio_tests"
"$out/audio_tests"

# A 32-bit build as well: the Vita's long and pointers are 32 bits.
if echo 'int main(){}' | g++ -m32 -x c++ - -o "$out/m32check" 2>/dev/null; then
    echo "== 32-bit, optimised"
    reference32=()
    if [ ${#reference[@]} -gt 0 ]; then
        g++ -m32 -std=c++17 -O2 -w -I"$JET2/host" -c "$JET2/host/dsp56300.cpp" -o "$out/dsp56300.m32.o"
        reference32=("$out/dsp56300.m32.o")
    fi
    # -msse2: the mixer's vector types, and float arithmetic as on the Vita rather than x87's
    g++ -m32 -msse2 -mfpmath=sse -std=c++17 -O2 "${warnings[@]}" "${includes[@]}" "${tests[@]}" "${engine[@]}" "${glue[@]}" \
        "${reference32[@]}" \
        -o "$out/audio_tests_m32"
    "$out/audio_tests_m32"
fi

# The benchmark is built only; run it with JSRF_DISC set.
if [ ${#reference[@]} -gt 0 ]; then
    g++ -std=c++17 -O2 "${warnings[@]}" "${includes[@]}" "$here/bench.cpp" "${engine[@]}" "${reference[@]}" \
        -o "$out/audio_bench"
    echo "built $out/audio_bench"
fi

if [ -x "$VITASDK/bin/arm-vita-eabi-g++" ]; then
    echo "== Vita compile"
    for source in "${engine[@]}" "${glue[@]}" "$audio/stream_watch.cpp" "$here/vita_check.cpp"; do
        "$VITASDK/bin/arm-vita-eabi-g++" -std=gnu++17 -O2 -mcpu=cortex-a9 -mfpu=neon "${warnings[@]}" -I"$audio" \
            -c "$source" -o "$out/$(basename "$source" .cpp).vita.o"
        echo "compiled $(basename "$source")"
    done
fi
