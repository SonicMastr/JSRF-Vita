#!/usr/bin/env bash
# Builds the vitaGL archive the PS Vita build links (M16; libs/rhi/CMakeLists.txt and libs/rhi/cmake/vitagl_identity.cmake,
# which recognise it). Run it in WSL (or any Linux with VitaSDK) from anywhere:
#
#   bash scripts/build_vitagl.sh <out-dir> <profile>
#
# Profiles (vitaGL Makefile variables; docs/superpowers/notes/2026-10-13-m16-vitagl-only.md):
#   production   NO_DEBUG=1 USE_SCRATCH_MEMORY=1 TEXTURE_UPLOADS_SPEEDHACK=1
#   razor-cpu    production + HAVE_DEVKIT=1 HAVE_RAZOR=1 HAVE_CPU_TRACER=1   Razor CPU captures (JSRF_VITA_RAZOR=ON)
#   razor-gpu    production + HAVE_DEVKIT=1 HAVE_RAZOR=1                     Razor GPU captures (JSRF_VITA_RAZOR=ON,
#                                                                            JSRF_VITA_RAZOR_GPU_TRACE=ON)
# TEXTURE_UPLOADS_SPEEDHACK=1 is the one flag that changes behaviour: the GPU reads a compressed level's source bytes
# after glCompressedTexImage2D returns, so the renderer owns those bytes until the upload completes
# (libs/rhi/src/gles2/vita_compressed_uploader.h). The profiling flags import Razor and ScePerf, so a razor-* archive
# cannot link into a build with JSRF_VITA_RAZOR=OFF.
#
# Steps:
#   1. fetch vitaGL at the pinned revision ed51b21 into <out-dir>/source (git and network; <out-dir> must be outside
#      the repository);
#   2. apply the two patches in tools/vitagl/:
#      - ed51b21-makefile-strict.patch: build with -Werror, keep the C-only -Wno-incompatible-pointer-types away from
#        the C++ units (it would warn there), and write the revision into VGL_GIT_HASH instead of asking git;
#      - ed51b21-gpu_utils-const.patch: six locals in source/utils/gpu_utils.c become const void*, which -Werror needs
#        once TEXTURE_UPLOADS_SPEEDHACK passes the caller's const source pointer through;
#   3. make with the profile's flags in a clean environment, archiving in ar's deterministic mode (no times, owners or
#      modes in the member headers) and recording a fixed compilation directory in the debug information
#      ($JSRF_VITAGL_COMPILATION_DIR, default /vitagl-ed51b21), so a profile gives the same bytes from any <out-dir>;
#   4. write <out-dir>/libvitaGL.a and its sidecar <out-dir>/libvitaGL.a.jsrf: the revision, each patch's SHA-256, the
#      profile, the flags and the archive's SHA-256.
#
# Then build the port with JSRF_VITAGL_LIBRARY=<out-dir>/libvitaGL.a bash scripts/vita_build.sh. vitaGL is LGPL-2.1
# driver source, not game data; the archive stays outside the repository all the same.
set -euo pipefail

if [ $# -ne 2 ]; then
    echo "usage: bash scripts/build_vitagl.sh <out-dir> production|razor-cpu|razor-gpu" >&2
    exit 1
fi
repo="$(cd "$(dirname "$0")/.." && pwd)"
out="$1"
profile="$2"
revision=ed51b21c2882724e81ec77dc053a7927266922c6
url="${JSRF_VITAGL_URL:-https://github.com/Rinnegatamante/vitaGL.git}"
patches=("$repo/tools/vitagl/ed51b21-makefile-strict.patch" "$repo/tools/vitagl/ed51b21-gpu_utils-const.patch")
compilation_dir="${JSRF_VITAGL_COMPILATION_DIR:-/vitagl-ed51b21}"

# In the order of the reference archives' make command line (2026-10-15-m16-gpu-memory-placement.md).
case "$profile" in
    production) flags=(NO_DEBUG=1 USE_SCRATCH_MEMORY=1 TEXTURE_UPLOADS_SPEEDHACK=1) ;;
    razor-cpu) flags=(NO_DEBUG=1 USE_SCRATCH_MEMORY=1 HAVE_DEVKIT=1 HAVE_RAZOR=1 TEXTURE_UPLOADS_SPEEDHACK=1
                      HAVE_CPU_TRACER=1) ;;
    razor-gpu) flags=(NO_DEBUG=1 USE_SCRATCH_MEMORY=1 HAVE_DEVKIT=1 HAVE_RAZOR=1 TEXTURE_UPLOADS_SPEEDHACK=1) ;;
    *) echo "build_vitagl: the profile must be production, razor-cpu or razor-gpu" >&2; exit 1 ;;
esac

export VITASDK="${VITASDK:-/usr/local/vitasdk}"
if [ ! -x "$VITASDK/bin/arm-vita-eabi-gcc" ]; then
    echo "build_vitagl: no VitaSDK at $VITASDK (set VITASDK)" >&2
    exit 1
fi
mkdir -p "$out"
out="$(cd "$out" && pwd)"
case "$out/" in
    "$repo"/*) echo "build_vitagl: <out-dir> must be outside the repository" >&2; exit 1 ;;
esac
source_dir="$out/source"

# 1. The pinned revision, fetched by its full hash. A previous checkout is reset to it, so no local edit survives.
if [ ! -d "$source_dir/.git" ]; then
    git init -q "$source_dir"
    git -C "$source_dir" remote add origin "$url"
fi
if ! git -C "$source_dir" cat-file -e "$revision^{commit}" 2> /dev/null; then
    git -C "$source_dir" fetch -q --depth 1 origin "$revision"
fi
git -C "$source_dir" checkout -q --force --detach "$revision"
git -C "$source_dir" clean -q -fdx
if [ "$(git -C "$source_dir" rev-parse HEAD)" != "$revision" ]; then
    echo "build_vitagl: the checkout is not vitaGL $revision" >&2
    exit 1
fi

# 2. The patches.
for patch in "${patches[@]}"; do
    git -C "$source_dir" apply "$patch"
done

# 3. The build. The Makefile archives with "$(AR) -rc"; a wrapper adds ar's D modifier. -fdebug-prefix-map rewrites the
# checkout's path in the debug information (DW_AT_comp_dir and the line tables); GCC leaves the option out of the
# options it records (DW_AT_producer), so it changes no other byte.
tools="$out/tools"
mkdir -p "$tools"
cat > "$tools/deterministic-ar" << 'EOF'
#!/bin/sh
# vitaGL's Makefile calls "$(AR) -rc <archive> <objects>": add D (deterministic mode) to the modifiers.
operation="$1"
shift
exec arm-vita-eabi-gcc-ar "${operation}D" "$@"
EOF
chmod +x "$tools/deterministic-ar"
prefix_map="-fdebug-prefix-map=$source_dir=$compilation_dir"
if ! (cd "$source_dir" && env -i PATH="$VITASDK/bin:/usr/bin:/bin" VITASDK="$VITASDK" LC_ALL=C \
        make -B -j"$(nproc)" "${flags[@]}" \
        CC="arm-vita-eabi-gcc $prefix_map" CXX="arm-vita-eabi-g++ $prefix_map" AR="$tools/deterministic-ar") \
        > "$out/build.log" 2>&1; then
    tail -n 40 "$out/build.log" >&2
    echo "build_vitagl: make failed ($out/build.log)" >&2
    exit 1
fi
if grep -qi "warning:" "$out/build.log"; then
    grep -i "warning:" "$out/build.log" >&2
    echo "build_vitagl: the build has warnings ($out/build.log)" >&2
    exit 1
fi

# 4. The archive and its sidecar (read by libs/rhi/cmake/vitagl_identity.cmake).
cp "$source_dir/libvitaGL.a" "$out/libvitaGL.a.tmp"
mv "$out/libvitaGL.a.tmp" "$out/libvitaGL.a"
archive_sha="$(sha256sum "$out/libvitaGL.a" | cut -d' ' -f1)"
{
    echo "# Written by scripts/build_vitagl.sh. Describes the libvitaGL.a beside it."
    echo "revision=$revision"
    for patch in "${patches[@]}"; do
        echo "patch=$(basename "$patch") $(sha256sum "$patch" | cut -d' ' -f1)"
    done
    echo "profile=$profile"
    echo "flags=${flags[*]}"
    echo "archive_sha256=$archive_sha"
} > "$out/libvitaGL.a.jsrf"
echo "build_vitagl: $out/libvitaGL.a ($profile, SHA-256 $archive_sha)"
echo "build_vitagl: build the port with JSRF_VITAGL_LIBRARY=$out/libvitaGL.a"
