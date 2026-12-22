#!/usr/bin/env bash
# Builds Jet2 (the Jet Set Radio Future source port: game and host layer) for the PS Vita and tries the link. Run it in
# WSL from the repository root:
#
#   JET2=/path/to/Jet2 [XDK_INCLUDE=/path/to/xdk/include] bash scripts/jet2_port_build.sh [--no-link]
#
#   JET2             a clone of Jet2 with its Jet2Decomp submodule. Only read: every change is made on a shadow copy.
#   XDK_INCLUDE      the XDK 4361's headers (default: xdk/include beside the clone). Never committed.
#   JET2_PORT_BUILD  where everything is written (default $HOME/.cache/jet2-port; not inside the repository or clone)
#   JET2_JOBS        compilers at a time (default and maximum 8)
#   VITASDK          default /usr/local/vitasdk
#
# Needs: VitaSDK with SDL3, clang 18, python3. Results in the output folder: compile-failures.txt, undefined.txt (the
# names the platform layer still has to provide), link/link.log. The link fails until the Vita platform files exist;
# the script then exits with 2. It holds no game data.
set -eu

repo="$(cd "$(dirname "$0")/.." && pwd)"
export PYTHONDONTWRITEBYTECODE=1
exec python3 "$repo/jet2/port/build/vita_build.py" "$@"
