#!/usr/bin/env bash
# Builds Jet2 (the Jet Set Radio Future source port: game and host layer) for the PS Vita and tries the link. Run it in
# WSL from the repository root:
#
#   JET2=/path/to/Jet2 [XDK_INCLUDE=/path/to/xdk/include] bash scripts/jet2_port_build.sh [--no-link]
#
#   JET2             a clone of Jet2 with its Jet2Decomp submodule. Only read: every change is made on a shadow copy.
#   XDK_INCLUDE      the XDK 4361's headers (default: xdk/include beside the clone). Never committed.
#   JET2_PORT_BUILD  where everything is written (default $HOME/.cache/jet2-port; not inside the repository or clone)
#   JET2_JOBS        compilers at a time (default: the processors less four)
#   JET2_MIRROR      where the sources are copied to when they are on a Windows drive (default $HOME/.cache/jet2-tree),
#                    because WSL reads that drive slowly; 0 builds from where they are. Only what changed is copied, and
#                    the sources may be worked on again as soon as the "mirror:" lines are out. A build waits for another
#                    that uses the same mirror; two at a time need a mirror each.
#   JET2_LTO         0 builds the game's units without cross-unit inlining (jet2/port/build/thinlto.py), to compare
#   JET2_GAME_FLAGS  flags added to every game unit, for diagnostic builds (jet2/port/build/check_waits.py)
#   JET2_SAMPLE_PROFILE  a sample profile for clang, written by tools/razor/sample_profile.py from a Razor CPU capture
#                    of an earlier build; a file outside the repository. The units are laid out and inlined by it.
#   JET2_SHADER_BANK the shader bank (tools/jet2shaders/build_bank.py) that goes into the package; a file outside the
#                    repository. Without it only eboot.bin is made: the program does not draw without a bank.
#   JET2_LIVEAREA    a folder with a sce_sys folder of your own icon0.png, pic0.png and livearea/contents, for the package
#                    in place of the drawn ones; outside the repository
#   VITASDK          default /usr/local/vitasdk
#
# Needs: VitaSDK with SDL3, clang 18, LLVM 18's libLTO (/usr/lib/llvm-18/lib), python3. Results in the output folder:
# eboot.bin, bank.jet2gxm (which eboot.bin reads beside it), JSRF-Vita.vpk (both, to install), link/jet2.elf,
# compile-failures.txt, undefined.txt (empty when the link succeeds), duplicates.txt, link/link.log. Exit 2 when the
# link fails. Nothing is run.
set -eu

repo="$(cd "$(dirname "$0")/.." && pwd)"
export PYTHONDONTWRITEBYTECODE=1

out="${JET2_PORT_BUILD:-$HOME/.cache/jet2-port}"
mkdir -p "$out"
exec 9> "$out/build.lock"
flock 9   # one build at a time in an output folder

case "$repo:${JET2_MIRROR:-}" in
*:0) ;;
/mnt/?/*)
    : "${JET2:?set JET2 to the Jet2 clone}"
    clone="$(cd "$JET2" && pwd)"
    export XDK_INCLUDE="${XDK_INCLUDE:-$(dirname "$clone")/xdk/include}"
    mirror="${JET2_MIRROR:-$HOME/.cache/jet2-tree}"
    export JET2_REAL_REPO="$repo" JET2_REAL_CLONE="$clone"   # config.py: nothing is written into these
    case "$(realpath -m "$mirror")/" in
    "$repo"/* | "$clone"/*) echo "jet2 port: the mirror $mirror must not be inside the repository or the clone" >&2; exit 2 ;;
    esac
    mkdir -p "$mirror"
    exec 8> "$mirror/build.lock"
    flock 8   # held until the build ends: the compilers read the mirror
    copy="$repo/jet2/port/build/mirror.py"
    python3 "$copy" "$repo" "$mirror/port" jet2/port
    python3 "$copy" "$clone" "$mirror/clone" src host x64 tools Jet2Decomp/src build.py VERSION
    python3 "$copy" "$XDK_INCLUDE" "$mirror/xdk" .
    repo="$mirror/port"
    export JET2="$mirror/clone" XDK_INCLUDE="$mirror/xdk"
    ;;
esac
exec python3 "$repo/jet2/port/build/vita_build.py" "$@"
