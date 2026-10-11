#!/usr/bin/env bash
# Host emitter for strict private native combiner banks.
set -euo pipefail
repo="$(cd "$(dirname "$0")/.." && pwd)"
out="${1:-$repo/build/gxm-tools}"
mkdir -p "$out"
compiler="${CXX_FOR_BUILD:-g++}"
python3 - "$repo" "$out" <<'PY'
from pathlib import Path
import sys
repo, out = map(Path, sys.argv[1:])
sampling = (repo/'libs/rhi/src/gxm/shaders/sampling.cginc').read_text()
template = (repo/'libs/rhi/src/gxm/sampling_source.h.in').read_text()
(out/'gxm_sampling_source.h').write_text(template.replace('@JSRF_GXM_SAMPLING_CG@',sampling))
PY
signature="$(python3 -c 'import sys; from pathlib import Path; sys.path.insert(0,sys.argv[1]+"/tools/gxm"); from combiner_bank import emitter_digest; print(emitter_digest(Path(sys.argv[1])))' "$repo")
$compiler
$($compiler --version)
-std=c++17 -O2 -Wall -Wextra -Werror -ffp-contract=off"
tool="$out/gxm_combiner_generator"
if [ ! -x "$tool" ] || [ ! -f "$out/combiner-emitter.identity" ] || [ "$(cat "$out/combiner-emitter.identity")" != "$signature" ]; then
    "$compiler" -std=c++17 -O2 -Wall -Wextra -Werror -ffp-contract=off \
        -I"$out" -I"$repo/libs/rhi/src" -I"$repo/libs/rhi/include" -I"$repo/libs/xshader/include" \
        "$repo/tools/gxm/combiner_bank_tool.cpp" "$repo/libs/rhi/src/gxm/combiner_bank.cpp" \
        "$repo/libs/rhi/src/gles2/combiner_source.cpp" -o "$tool"
    printf '%s\n' "$signature" > "$out/combiner-emitter.identity"
fi
printf '%s\n' "$tool"
