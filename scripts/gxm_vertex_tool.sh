#!/usr/bin/env bash
# Host emitter for a Vita cross build; rebuild only when source/compiler changes.
set -euo pipefail
repo="$(cd "$(dirname "$0")/.." && pwd)"
out="${1:-$repo/build/gxm-tools}"
mkdir -p "$out"
compiler="${CXX_FOR_BUILD:-g++}"
signature="$(python3 -c 'import sys; from pathlib import Path; sys.path.insert(0,sys.argv[1]+"/tools/gxm"); from vertex_bank import emitter_digest; print(emitter_digest(Path(sys.argv[1])))' "$repo")
$compiler
$($compiler --version)
-std=c++17 -O2 -Wall -Wextra -Werror -ffp-contract=off"
tool="$out/gxm_vertex_generator"
if [ ! -x "$tool" ] || [ ! -f "$out/emitter.identity" ] || [ "$(cat "$out/emitter.identity")" != "$signature" ]; then
    "$compiler" -std=c++17 -O2 -Wall -Wextra -Werror -ffp-contract=off \
        -I"$repo/libs/rhi/src" -I"$repo/libs/rhi/include" -I"$repo/libs/xshader/include" \
        "$repo/tools/gxm/vertex_bank_tool.cpp" "$repo/libs/rhi/src/gxm/vertex_bank.cpp" \
        "$repo/libs/xshader/src/decode.cpp" "$repo/libs/xshader/src/glsl_vertex.cpp" -o "$tool"
    printf '%s\n' "$signature" > "$out/emitter.identity"
fi
printf '%s\n' "$tool"
