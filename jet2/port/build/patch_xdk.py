"""Patches the build's copy of the XDK 4361 headers for a compiler that is not Microsoft's x86 one.

The XDK's headers are the user's own and are never committed (AGENTS rule 3); scripts/jet2_vita_build.sh copies them
into the build folder and runs this over the copy. Every patch names the text it expects, and the build stops when a
patch no longer fits, so a different XDK cannot be patched wrongly in silence.

Usage: python patch_xdk.py <folder of the copied headers>
"""
import re
import sys
from pathlib import Path


def winnt(text):
    """winnt.h: the three 64-bit shifts are x86 inline assembly (shld/shrd). In C they are plain shifts; the
    callers pass counts under 32, the only range the assembly was written for."""
    bodies = iter(['return Value << ShiftCount;', 'return Value >> ShiftCount;', 'return Value >> ShiftCount;'])
    text, count = re.subn(r'__asm\s*\{[^}]*\}', lambda m: next(bodies), text)
    if count != 3:
        raise SystemExit(f'patch_xdk: winnt.h has {count} inline assembly blocks, expected 3')
    return text


def winbase(text):
    """winbase.h: on x86 the Interlocked functions are renamed to the compiler's intrinsics (_InterlockedIncrement
    and the rest), which clang declares itself with other types. Without the renaming they are ordinary functions,
    which the platform layer defines."""
    text, count = re.subn(r'^#define (Interlocked\w+)\s+_Interlocked\w+[ \t]*$', r'/* \g<0> */', text, flags=re.M)
    if count != 5:
        raise SystemExit(f'patch_xdk: winbase.h renames {count} Interlocked functions, expected 5')
    return text


PATCHES = {'winnt.h': winnt, 'winbase.h': winbase}


def main():
    folder = Path(sys.argv[1])
    for name, patch in PATCHES.items():
        path = folder / name
        if not path.exists():
            raise SystemExit(f'patch_xdk: {path} is missing')
        path.write_text(patch(path.read_text(encoding='latin-1')), encoding='latin-1', newline='\n')
    # `static __forceinline` (d3d8.h's D3DINLINE and others): the prelude makes the bare inline keywords weak for
    # C, which a static function cannot be, so these keep the compiler's own keyword.
    for path in sorted(folder.iterdir()):
        if path.is_symlink() or not path.is_file():
            continue
        text = path.read_text(encoding='latin-1')
        plain = re.sub(r'\bstatic\s+(?:__forceinline|__inline|_inline)\b', 'static __inline__', text)
        if plain != text:
            path.write_text(plain, encoding='latin-1', newline='\n')


if __name__ == '__main__':
    main()
