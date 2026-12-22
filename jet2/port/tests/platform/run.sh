#!/usr/bin/env bash
# Builds and runs the platform layer's tests on a PC (WSL), then compiles every file of the layer for the Vita.
#
#   bash jet2/port/tests/platform/run.sh            all of it
#   bash jet2/port/tests/platform/run.sh --no-vita  the PC runs only
#
# Passes: the native width, 32 bits (-m32: the Vita's pointer and long width) and ThreadSanitizer.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
platform="$(cd "$here/../../platform" && pwd)"
repo="$(cd "$here/../../../.." && pwd)"
out="${JET2_PLATFORM_TEST_OUT:-$repo/build/jet2-platform-tests}"
vitacxx="${VITASDK:-/usr/local/vitasdk}/bin/arm-vita-eabi-g++"

flags=(-std=c++17 -O2 -Wall -Wextra -Werror -pthread
       -I"$platform/include" -I"$platform/src" -I"$repo/external/doctest/doctest")

shopt -s nullglob
sources=("$here"/main.cpp "$here"/test_*.cpp "$platform"/src/*.cpp "$platform"/src/pc/*.cpp)

# build <name> <extra flags...>
build() {
    local name="$1"; shift
    local dir="$out/$name"
    mkdir -p "$dir"
    local objects=() pids=()
    for source in "${sources[@]}"; do
        local object="$dir/$(echo "${source#"$repo"/}" | tr '/' '_').o"
        g++ "${flags[@]}" "$@" -c "$source" -o "$object" &
        pids+=($!)
        objects+=("$object")
    done
    local failed=0
    for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
    [ "$failed" = 0 ] || return 1
    g++ "${flags[@]}" "$@" "${objects[@]}" -o "$dir/platform_tests"
}

run() {
    local name="$1"; shift
    echo "== $name"
    build "$name" "$@"
    local wrap=()
    # ThreadSanitizer refuses some of the address layouts ASLR picks on newer kernels (WSL2): run it without.
    [ "$name" = tsan ] && wrap=(setarch "$(uname -m)" -R)
    TSAN_OPTIONS="halt_on_error=1" "${wrap[@]}" "$out/$name/platform_tests" --no-version
}

run native
run ilp32 -m32
run tsan -fsanitize=thread -g

if [ "${1:-}" != "--no-vita" ]; then
    echo "== vita compile check"
    mkdir -p "$out/vita"
    for source in "$platform"/src/*.cpp "$platform"/src/vita/*.cpp; do
        "$vitacxx" -std=gnu++17 -O2 -Wall -Wextra -Werror -I"$platform/include" -I"$platform/src" \
            -c "$source" -o "$out/vita/$(basename "$source").o"
    done
    echo "vita compile check: ok"
fi
