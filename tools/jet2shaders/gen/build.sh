#!/usr/bin/env bash
# Builds jet2gen (run in WSL or on Linux): the clone's host/shaders.cpp compiled where it is, with its own POSIX
# <windows.h>, and linked with jet2gen.cpp. Nothing of the clone is copied.
#   build.sh <Jet2 clone> <out dir outside the repository>
set -euo pipefail
jet2=$1
out=$2
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
case "$(mkdir -p "$out" && cd "$out" && pwd)/" in
  "$repo"/*) echo "build.sh: the output folder is inside the repository: $out" >&2; exit 2 ;;
esac
# -isystem: the clone's headers and shaders.cpp are Jet2's, so their warnings are not ours to fix.
flags="-std=c++17 -O1 -isystem $jet2/host/posix -isystem $jet2/host"
g++ $flags -w -c "$jet2/host/shaders.cpp" -o "$out/shaders.o"
g++ $flags -Wall -Wextra -Werror -Wno-unknown-pragmas -c "$here/jet2gen.cpp" -o "$out/jet2gen.o"
g++ "$out/jet2gen.o" "$out/shaders.o" -o "$out/jet2gen"
