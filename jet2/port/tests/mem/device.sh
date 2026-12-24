#!/usr/bin/env bash
# Builds the NEON tests of this folder (neon_*.cpp) as a program for the Vita, with the real intrinsics and the port's own
# compiler and flags (jet2/port/build/flags.py). run.sh can only run them against a model of the intrinsics
# (neon_shim); this is the check of the instructions themselves. Run in WSL:
#
#   JET2=/path/to/Jet2 bash jet2/port/tests/mem/device.sh <output folder outside the repository>
#
# It writes neon_tests.elf and eboot.bin there. Start eboot.bin on a devkit with a ux0:data/jsrf/jet2.cfg that has a
# --log line: the report goes to that file, and its last line is "neon tests on the device: exit 0" when all is equal.
set -eu

tests_dir="$(cd "$(dirname "$0")" && pwd)"
port_dir="$(cd "$tests_dir/../.." && pwd)"
gxm="$port_dir/gxm"
JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
VITASDK="${VITASDK:-/usr/local/vitasdk}"
out="${1:?name an output folder}"
mkdir -p "$out"

mapfile -t flags < <(PYTHONDONTWRITEBYTECODE=1 PYTHONPATH="$port_dir/build" python3 - "$VITASDK" <<'PYTHON'
import pathlib, sys, types
import flags
paths = types.SimpleNamespace(sdk=pathlib.Path(sys.argv[1]))
print('\n'.join([*flags.target(paths), *flags.COMMON, flags.HOST_ALIGN]))
PYTHON
)
flags+=(-std=gnu++20 -include stdlib.h -DDOCTEST_CONFIG_NO_POSIX_SIGNALS -DDOCTEST_CONFIG_NO_MULTITHREADING
        -I "$gxm" -isystem "$(cd "$port_dir/../../external/doctest/doctest" && pwd)"
        -isystem "$JET2/host" -isystem "$JET2/host/posix")

objects=()
for source in "$tests_dir/device_main.cpp" "$tests_dir"/neon_*.cpp \
              "$gxm"/{textures_convert_neon,textures_convert,texture_formats,alpha_rows_neon,alpha_rows,xbox_texels_neon,xbox_texels,vertex_layout_neon,vertex_layout}.cpp; do
    object="$out/$(basename "$source" .cpp).o"
    clang++ "${flags[@]}" -c "$source" -o "$object"
    objects+=("$object")
done
"$VITASDK/bin/arm-vita-eabi-g++" -Wl,-q -Wl,--no-wchar-size-warning -Wl,--no-enum-size-warning -Wl,--no-warn-execstack \
    "${objects[@]}" -o "$out/neon_tests.elf" -lSceProcessmgr_stub -Wl,--whole-archive -lpthread -Wl,--no-whole-archive
"$VITASDK/bin/vita-elf-create" "$out/neon_tests.elf" "$out/neon_tests.velf"
"$VITASDK/bin/vita-make-fself" -c "$out/neon_tests.velf" "$out/eboot.bin"
ls -l "$out/eboot.bin"
