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
#   3. ARMv7: compile the libraries with VitaSDK's GCC (cmake/toolchains/armv7-gcc.cmake), when it is installed.
#   4. AArch64: build and run under qemu-aarch64 when the cross compiler and the emulator are installed; compile only
#      when just the compiler is; otherwise say how to install them.
# Build trees go to $JSRF_PORTABLE_BUILD (default ~/.cache/jsrf-portable), outside the repository.
set -euo pipefail

repo="$(cd "$(dirname "$0")/.." && pwd)"
out="${JSRF_PORTABLE_BUILD:-$HOME/.cache/jsrf-portable}"
mkdir -p "$out"

step() {
    echo "== portable check: $*"
}

# configure <name> <cmake arguments...>: a RelWithDebInfo tree, so the optimiser runs and floating-point contraction
# would show if it were allowed (spec M9-D6 a).
configure() {
    local name="$1"
    shift
    cmake -S "$repo" -B "$out/$name" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DJSRF_PORTABLE_ONLY=ON "$@" \
        > "$out/$name.configure.log" || { cat "$out/$name.configure.log"; return 1; }
}

build_and_test() {
    local name="$1"
    shift
    step "$name"
    configure "$name" "$@"
    cmake --build "$out/$name"
    ctest --test-dir "$out/$name" --output-on-failure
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

vitasdk="${VITASDK:-/usr/local/vitasdk}"
if [ -x "$vitasdk/bin/arm-vita-eabi-g++" ]; then
    build_only armv7 --toolchain "$repo/cmake/toolchains/armv7-gcc.cmake"
else
    step "armv7 skipped: no arm-vita-eabi-g++ under $vitasdk"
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
