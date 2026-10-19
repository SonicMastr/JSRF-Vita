#!/usr/bin/env bash
# The portable check (spec M9 criterion 5, M9-D8). It proves that the portable libraries (xmem, game, xshader,
# xgraphics) and their tests depend on neither MSVC, Windows, x86 nor 32-bit pointers. Run it in WSL (or any Linux)
# from the repository root:
#
#   bash scripts/portable_check.sh
#
# Steps, stopping at the first failure:
#   1. GCC, Linux x86-64: build with warnings as errors and run the tests.
#   2. Clang, Linux x86-64: the same.
#   2b. GCC for x86-64-v3, when the CPU has FMA: the compiler could then contract a * b + c into one fused
#      multiply-add, so the tests show that the build forbids it (spec M9-D6 a).
#   2c. GCC with JSRF_FLOAT4_SCALAR: the Vita builds the game with the scalar Float4 (ARMv7 without
#      JSRF_FLOAT4_ARMV7_NEON, spec M9-D5), and its Float4Unchecked (the matrix fast path, spec M18-D8) is plain float
#      arithmetic only that backend has, so this pass runs the game tests on the scalar backend.
#   3. ARMv7: compile the libraries with VitaSDK's GCC (cmake/toolchains/armv7-gcc.cmake), when it is installed.
#   3b. ARMv7 Linux on the Vita's core: build with Ubuntu's arm-linux-gnueabihf GCC and run the tests under
#      qemu-arm -cpu cortex-a9 (cmake/toolchains/armv7-linux-gnueabihf.cmake), Float4 on VFP as the Vita runs it, when
#      both are installed. ARM's own NaN results (a positive default NaN for invalid operations) differ from SSE's, so
#      this is where a missing NaN rule shows.
#   4. AArch64: build and run under qemu-aarch64 when the cross compiler and the emulator are installed; compile only
#      when just the compiler is; otherwise say how to install them.
# Build trees go to $JSRF_PORTABLE_BUILD (default ~/.cache/jsrf-portable), outside the repository.
#
# With JSRF_RECOMP_DIR set to a translation of the XBE that tools/recomp/recomp.py wrote (its --out folder, outside the
# repository, for example a Windows build's build/win-x86-debug/recomp), every step also builds it as game_recomp
# (spec M13 criterion 2), so the translation is shown to compile with each compiler.
set -euo pipefail

repo="$(cd "$(dirname "$0")/.." && pwd)"
out="${JSRF_PORTABLE_BUILD:-$HOME/.cache/jsrf-portable}"
mkdir -p "$out"

step() {
    echo "== portable check: $*"
}

# configure <name> <cmake arguments...>: a RelWithDebInfo tree, so the optimiser runs (the x86-64-v3 tree is where a
# contraction into fused multiply-add would show, spec M9-D6 a).
configure() {
    local name="$1"
    shift
    local recomp=()
    if [ -n "${JSRF_RECOMP_DIR:-}" ]; then
        recomp=("-DJSRF_RECOMP_DIR=$JSRF_RECOMP_DIR")
    fi
    cmake -S "$repo" -B "$out/$name" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DJSRF_PORTABLE_ONLY=ON \
        "${recomp[@]}" "$@" \
        > "$out/$name.configure.log" || { cat "$out/$name.configure.log"; return 1; }
}

build_and_test() {
    local name="$1"
    shift
    step "$name"
    # Explicitly OFF: a tree configured compile-only before keeps that in its cache.
    configure "$name" -DJSRF_PORTABLE_COMPILE_ONLY=OFF "$@"
    cmake --build "$out/$name"
    ctest --test-dir "$out/$name" --output-on-failure --no-tests=error
}

build_only() {
    local name="$1"
    shift
    step "$name (compile only)"
    configure "$name" "$@"
    cmake --build "$out/$name"
}

build_and_test linux-gcc -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
build_and_test linux-clang -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
if grep -qw fma /proc/cpuinfo 2> /dev/null; then
    build_and_test linux-gcc-fma -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ \
        "-DCMAKE_C_FLAGS=-march=x86-64-v3" "-DCMAKE_CXX_FLAGS=-march=x86-64-v3"
else
    step "linux-gcc-fma skipped: this CPU has no FMA"
fi

build_and_test linux-gcc-scalar -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ \
    "-DCMAKE_CXX_FLAGS=-DJSRF_FLOAT4_SCALAR"

vitasdk="${VITASDK:-/usr/local/vitasdk}"
if [ -x "$vitasdk/bin/arm-vita-eabi-g++" ]; then
    build_only armv7 --toolchain "$repo/cmake/toolchains/armv7-gcc.cmake"
else
    step "armv7 skipped: no arm-vita-eabi-g++ under $vitasdk"
fi

if command -v arm-linux-gnueabihf-g++ > /dev/null && command -v qemu-arm > /dev/null; then
    build_and_test armv7-qemu --toolchain "$repo/cmake/toolchains/armv7-linux-gnueabihf.cmake"
else
    step "armv7-qemu skipped: no arm-linux-gnueabihf-g++ or qemu-arm (apt install g++-arm-linux-gnueabihf qemu-user to add it)"
fi

if command -v aarch64-linux-gnu-g++ > /dev/null; then
    if command -v qemu-aarch64 > /dev/null; then
        build_and_test aarch64 --toolchain "$repo/cmake/toolchains/aarch64-linux-gnu.cmake"
    else
        build_only aarch64 --toolchain "$repo/cmake/toolchains/aarch64-linux-gnu.cmake" -DJSRF_PORTABLE_COMPILE_ONLY=ON
    fi
else
    step "aarch64 skipped: no aarch64-linux-gnu-g++ (apt install g++-aarch64-linux-gnu qemu-user to add it)"
fi

echo "portable check: passed"
