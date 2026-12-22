"""The choice among Jet2's source changes for a 32-bit target, in one table each.

Jet2 builds its game for 64-bit systems only. Its changes are of two kinds: fixes that any native build needs, and
what a pointer of 8 bytes forces. The rule here:

  KEEP  x64/edits.py (EDITS and HOOKS), x64/ptr32_fixes.py and x64/wide.py. ptr32.h makes __ptr32 nothing, so the
        entries that only spell it change nothing on this target; wide.py's structures are the ones its data loaders
        (src/JSRF/Files/Wide*.cpp) and the src/ overlays are written against, and with 4-byte pointers they have the
        Xbox's layout again. Dropping wide.py would leave overlay code relocating file blocks that the game's own
        loaders also relocate.
  DROP  an entry of those lists that writes an 8-byte pointer into a number (LP64_ONLY below).
  DROP  the automatic pointer-member rewrites (tools/x64rewrite.py: ptr32_members, deref_casts, out_arguments, ...):
        they exist to make 64-bit pointers 32-bit ones.
  KEEP  X64_REWRITES of build.py except the one that comments out the game's layout checks (the x86 sizes hold here,
        so the checks are this build's proof of the layouts).
  KEEP  enum_int (clang gives an enumeration with a value like 0xFFFFFFFF an unsigned type; MSVC's was an int).

Not Jet2's: the fixes for the single x86 instructions inside C++ functions, and the all-assembly functions of the
engine, which Jet2 replaces with SSE intrinsics (x64/MUSASHI) that need sse2neon. sse2neon is not on this machine,
so the NEON versions of jet2/vita/engine are used, through jet2/vita/patch_source.py's tables.
"""

# (file, text of Jet2's entry, why it is not for this target)
LP64_ONLY = [
    ('MUSASHI/DirectInputWrapper.hpp', 'BYTE pad_0x04[0x24]; int offset;',
     'moves `offset` 4 bytes on for an 8-byte vtable pointer; with a 4-byte one 0x24 is right'),
]

# The pattern of build.py's X64_REWRITES that must not run: it comments out `typedef char x[cond ? 1 : -1]`.
LAYOUT_CHECK_REWRITE = r'^[ \t]*typedef char \w+\[.*\? 1 : -1\];.*$'

# Jet2's overlays of the two assembly files of the matrix library are SSE code; jet2/vita/engine has NEON versions.
DROPPED_OVERLAYS = ['MUSASHI/MatrixStack.cpp', 'MUSASHI/MatrixQuaternions.cpp']

# Files of jet2/vita/engine that are not used here: Jet2's own mechanisms (src/ and virtual_aliases()) already define
# what they define, and both in one link would be two definitions of each.
UNUSED_ENGINE = ['FoldedFunctions.cpp']

# Entries of jet2/vita/patch_source.py's EDITS (by file) that this build also needs: the x86 instructions inside C++
# functions, which Jet2 handles in x64/MUSASHI (not used here).
# And the three files where the wide text of a 16-bit wchar_t type of its own, a `throw()` and a goto over an
# initialisation need the same words as in the earlier Vita build.
VITA_EDIT_FILES = ['MUSASHI/MMath.cpp', 'MUSASHI/MGameGL.cpp', 'MUSASHI/SmoothNormals.cpp',
                   'JSRF/Files/DemoInitializer.cpp', 'JSRF/Files/FileManager.cpp', 'JSRF/Graffiti/GraffitiTagSave.cpp',
                   'JSRF/Actor/ThrownPickup.cpp']

# This build's own edits of the shadow tree: (file, text, replacement, occurrences, why)
PORT_EDITS = [
    ('JSRF/Files/WideFiles.cpp', 'InterlockedExchange(&s_lock, ', '_InterlockedExchange(&s_lock, ', 2,
     "the XDK's x86 InterlockedExchange takes a LONG * that is not volatile; the intrinsic does (Jet2's x64 XDK "
     'headers declare it so)'),
]

# Edits of host files, made on a copy in the output folder: (file of host/, text, replacement, occurrences, why)
HOST_EDITS = [
    ('log.cpp', 'static void Crash(int signal, siginfo_t * info, void * context) {',
     '#ifndef __vita__   // the Vita has no signals: a fault ends in a system core dump\n'
     'static void Crash(int signal, siginfo_t * info, void * context) {', 1, 'no POSIX signals'),
    ('log.cpp', "// A line, and the caller's frames: here the line alone",
     "#endif\n\n// A line, and the caller's frames: here the line alone", 1, 'no POSIX signals'),
]
